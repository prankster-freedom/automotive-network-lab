#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "adapters/can_uds_doip/can_uds_doip_adapters.hpp"
#include "adapters/grpc_vhal/grpc_vss_adapter.hpp"
#include "adapters/grpc_vhal/register_grpc_vhal_adapters.hpp"
#include "adapters/grpc_vhal/vhal_adapter.hpp"
#include "adapters/sec_v2c/register_tier3_adapters.hpp"
#include "adapters/soa_diag_xcp/register_tier2_adapters.hpp"
#include "adapters/someip_avtp/open1722_udp_adapter.hpp"
#include "adapters/someip_avtp/vsomeip_adapter.hpp"
#include "anl_version.hpp"
#include "core/clock_strategy.hpp"
#include "gateway/protocol_adapter.hpp"
#include "gateway/protocol_adapter_registry.hpp"
#include "profiling/exporters.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace {

void PrintUsage() {
  std::cout << "使い方: anl_proto_runner [--version] [--config <yaml|json>] [--protocol <id>] "
               "[--mode <mode>] [--scenario|--scenario-mode <normal|...>] [--payload-bytes <n>] "
               "[--count <n>] [--out-dir <dir>]\n";
}

bool ParseArgs(int argc, char* argv[], anl::gateway::AdapterNodeConfig& cfg) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) return {};
      return argv[++i];
    };
    if (arg == "--help" || arg == "-h") {
      PrintUsage();
      std::exit(0);
    } else if (arg == "--version" || arg == "-V") {
      std::cout << "anl_proto_runner " << kAnlVersionString << "\n";
      std::exit(0);
    } else if (arg == "--config") {
      std::string err;
      if (!anl::gateway::LoadAdapterNodeConfigFile(next(), cfg, &err)) {
        std::cerr << "設定読込失敗: " << err << "\n";
        return false;
      }
    } else if (arg == "--protocol") {
      cfg.protocol_id = next();
    } else if (arg == "--mode") {
      cfg.transport_mode = next();
    } else if (arg == "--scenario" || arg == "--scenario-mode") {
      cfg.scenario_mode = next();
    } else if (arg == "--payload-bytes") {
      cfg.payload_bytes = static_cast<uint32_t>(std::stoul(next()));
    } else if (arg == "--count") {
      cfg.message_count = static_cast<uint32_t>(std::stoul(next()));
    } else if (arg == "--out-dir") {
      cfg.output_dir = next();
    } else {
      std::cerr << "不明な引数: " << arg << "\n";
      return false;
    }
  }
  return true;
}

void ExportResults(const anl::gateway::AdapterNodeConfig& cfg,
                   const std::vector<anl::core::TraceTimestamps>& traces) {
  if (cfg.output_dir.empty()) {
    return;
  }
  std::filesystem::create_directories(cfg.output_dir);
  anl::profiling::MetricsAggregator agg(4096, cfg.node_id, cfg.scenario_mode, cfg.profile_name);
  agg.SetClockDiagnostics(anl::core::RunClockSelfDiagnostics());
  for (const auto& ts : traces) {
    (void)agg.Record(ts);
  }
  (void)agg.DrainOnce(4096);
  const auto snap = agg.BuildSnapshot();
  (void)anl::profiling::WriteSummaryJsonFile(snap, cfg.output_dir + "/summary.json");
  (void)anl::profiling::WriteMetricsCsvFile(snap, cfg.output_dir + "/metrics.csv");
  anl::profiling::SummaryReportContext report_ctx;
  report_ctx.title = cfg.node_id + " 単体プロファイル計測サマリー";
  report_ctx.description = "単体プロトコル実行 CLI（anl_proto_runner）による計測結果です。";
  report_ctx.topology_kind = cfg.scenario_mode;
  (void)anl::profiling::WriteSummaryReportFiles(snap, cfg.output_dir, report_ctx);
  (void)anl::profiling::PerfettoTraceExporter::ExportEvents(traces,
                                                            cfg.output_dir + "/trace.pftrace");
}

int RunCanFdXl(const anl::gateway::AdapterNodeConfig& cfg) {
  anl::core::VirtualClockStrategy clock;
  anl::adapters::can_uds_doip::CanBusAdapter adapter(&clock);
  (void)adapter.Configure(cfg);
  if (!adapter.Start()) {
    std::cerr << adapter.LastError() << "\n";
    return 1;
  }
  std::vector<anl::core::TraceTimestamps> traces;
  adapter.SetOnReceive(
      [&](const anl::core::SignalEnvelope& env) { traces.push_back(env.timestamps); });
  std::vector<std::byte> payload(cfg.payload_bytes, std::byte{0x5A});
  for (uint32_t i = 0; i < cfg.message_count; ++i) {
    anl::core::SignalEnvelope env;
    env.vss_path_hash = 0x100 + i;
    env.trace_id = i + 1;
    env.timestamps.trace_id = i + 1;
    env.timestamps.payload_bytes = cfg.payload_bytes;
    env.timestamps.t0_proto_tx_ns = clock.NowNs();
    env.payload = payload;
    if (!adapter.Publish(env) && cfg.scenario_mode != "oversize_payload") {
      std::cerr << "送信失敗: " << adapter.LastError() << "\n";
      return 1;
    }
    clock.AdvanceByNs(cfg.period_us * 1000ULL);
  }
  (void)adapter.FlushAndDispatch();
  adapter.Stop();
  ExportResults(cfg, traces);
  std::cout << "CAN/FD/XL 完了: received=" << traces.size() << "\n";
  return 0;
}

int RunDoipUds(const anl::gateway::AdapterNodeConfig& cfg) {
  anl::core::VirtualClockStrategy clock;
  anl::adapters::can_uds_doip::DoipUdsGatewayAdapter adapter(&clock);
  (void)adapter.Configure(cfg);
  if (!adapter.Start()) {
    std::cerr << adapter.LastError() << "\n";
    return 1;
  }
  std::vector<uint8_t> req = {0x22, 0xF1, 0x90};
  bool activate = true;
  if (cfg.scenario_mode == "unactivated_sa") {
    activate = false;
  } else if (cfg.scenario_mode == "security_denied") {
    req = {0x2E, 0x01, 0x00, 0xAA, 0xBB};
  }
  const auto res = adapter.ExecuteScenarioTransaction(req, 0x0E80, 0x0100, activate);
  adapter.Stop();
  ExportResults(cfg, res.traces);
  std::cout << "DoIP/UDS/DoCAN 完了: discovery=" << res.discovery_ok
            << " activated=" << res.routing_activated << " resp_len=" << res.uds_response.size()
            << " neg_ack=" << res.diag_neg_ack << "\n";
  return 0;
}

int RunAvtp1722(const anl::gateway::AdapterNodeConfig& cfg) {
  anl::core::VirtualClockStrategy clock;
  anl::adapters::someip_avtp::Open1722UdpAdapter rx(&clock);
  anl::adapters::someip_avtp::Open1722UdpAdapter tx(&clock);
  auto rx_cfg = cfg;
  rx_cfg.local_ip = "127.0.0.20";
  rx_cfg.local_port = 0;
  if (!rx.Configure(rx_cfg) || !rx.Start()) {
    std::cerr << "AVTP 受信起動失敗: " << rx.LastError() << "\n";
    return 1;
  }
  auto tx_cfg = cfg;
  tx_cfg.local_ip = "127.0.0.10";
  tx_cfg.local_port = 0;
  tx_cfg.remote_ip = "127.0.0.20";
  tx_cfg.remote_port = rx.BoundPort();
  if (!tx.Configure(tx_cfg) || !tx.Start()) {
    std::cerr << "AVTP 送信起動失敗: " << tx.LastError() << "\n";
    return 1;
  }
  std::vector<anl::core::TraceTimestamps> traces;
  rx.SetOnReceive([&](const anl::core::SignalEnvelope& env) { traces.push_back(env.timestamps); });
  std::vector<std::byte> payload(cfg.payload_bytes, std::byte{0x3C});
  for (uint32_t i = 0; i < cfg.message_count; ++i) {
    anl::core::SignalEnvelope env;
    env.vss_path_hash = 0x200 + i;
    env.trace_id = i + 1;
    env.timestamps.trace_id = i + 1;
    env.timestamps.payload_bytes = cfg.payload_bytes;
    env.timestamps.t0_proto_tx_ns = clock.NowNs();
    env.payload = payload;
    (void)tx.Publish(env);
    clock.AdvanceByNs(cfg.period_us * 1000ULL);
  }
  (void)tx.FlushPendingBatch();
  std::vector<anl::adapters::someip_avtp::AvtpUdpEnvelope> pkts;
  (void)rx.PollReceiveAll(pkts);
  tx.Stop();
  rx.Stop();
  ExportResults(cfg, traces);
  std::cout << "AVTP 1722 完了: mode=" << cfg.transport_mode << " packets=" << pkts.size()
            << " frames=" << traces.size() << "\n";
  return 0;
}

int RunSomeip(const anl::gateway::AdapterNodeConfig& cfg) {
  anl::adapters::someip_avtp::VsomeipAdapter adapter;
  anl::adapters::someip_avtp::VsomeipRunConfig rcfg;
  if (cfg.transport_mode == "tcp") {
    rcfg.transport_mode = anl::adapters::someip_avtp::SomeipTransportMode::kTcp;
  } else if (cfg.transport_mode == "udp_no_tp") {
    rcfg.transport_mode = anl::adapters::someip_avtp::SomeipTransportMode::kUdpNoTp;
  } else {
    rcfg.transport_mode = anl::adapters::someip_avtp::SomeipTransportMode::kUdpTp;
  }
  rcfg.payload_bytes = cfg.payload_bytes;
  rcfg.message_count = cfg.message_count;
  rcfg.tp_max_segment_length = static_cast<uint16_t>(cfg.tp_segment_bytes);
  rcfg.service_port = (cfg.local_port != 0) ? cfg.local_port : 30509;
  const std::string work_dir =
      cfg.output_dir.empty() ? "work/runs/someip_tmp" : (cfg.output_dir + "/vsomeip");
  const bool start_service = (cfg.scenario_mode != "service_unavailable");
  if (!start_service) {
    rcfg.timeout_ms = 1200;
  }
  const auto res = adapter.RunLoopbackExchange(rcfg, work_dir, start_service);
  ExportResults(cfg, res.traces);
  std::cout << "SOME/IP 完了: mode=" << cfg.transport_mode << " avail=" << res.service_available
            << " rx=" << res.received_count << "/" << rcfg.message_count
            << " matched=" << res.payload_matched << " timeout=" << res.timed_out << "\n";
  return 0;
}

int RunGrpcVss(const anl::gateway::AdapterNodeConfig& cfg) {
  anl::adapters::grpc_vhal::GrpcVssAdapter adapter;
  anl::adapters::grpc_vhal::GrpcVssRunConfig rcfg;
  rcfg.mode = anl::adapters::grpc_vhal::GrpcVssAdapter::ParseMode(cfg.transport_mode);
  rcfg.scenario_mode = cfg.scenario_mode;
  rcfg.message_count = cfg.message_count;
  rcfg.payload_bytes = cfg.payload_bytes;
  const auto res = adapter.RunLoopbackExchange(rcfg);
  ExportResults(cfg, res.traces);
  std::cout << "gRPC VSS 完了: mode=" << cfg.transport_mode << " scenario=" << cfg.scenario_mode
            << " ok=" << res.ok << " status=" << res.grpc_status_code
            << " rx=" << res.received_count << "/" << rcfg.message_count
            << " matched=" << res.payload_matched << "\n";
  if (!res.ok) {
    std::cerr << "gRPC VSS エラー: " << res.error << "\n";
    return 1;
  }
  return 0;
}

int RunVhal(const anl::gateway::AdapterNodeConfig& cfg) {
  anl::adapters::grpc_vhal::VhalAdapter adapter;
  anl::adapters::grpc_vhal::VhalRunConfig rcfg;
  rcfg.transport_mode = anl::adapters::grpc_vhal::VhalAdapter::ParseMode(cfg.transport_mode);
  rcfg.scenario_mode = cfg.scenario_mode;
  rcfg.event_count = cfg.message_count;
  rcfg.large_payload_bytes = std::max<uint32_t>(cfg.payload_bytes, 4096);
  rcfg.profile_name = cfg.profile_name;
  const auto it_rate = cfg.extra_params.find("sample_rate_hz");
  if (it_rate != cfg.extra_params.end()) {
    rcfg.requested_sample_rate_hz = std::stof(it_rate->second);
  }
  const auto res = adapter.RunVhalScenario(rcfg);
  ExportResults(cfg, res.traces);
  std::cout << "AAOS vHAL 完了: mode=" << cfg.transport_mode << " scenario=" << cfg.scenario_mode
            << " ok=" << res.ok << " configs=" << res.config_count
            << " injected=" << res.injected_count << " delivered=" << res.delivered_count
            << " vur_filtered=" << res.vur_filtered_count
            << " rate_limited=" << res.rate_limited_count
            << " shm_large=" << res.shm_large_parcelable_count
            << " status=" << static_cast<unsigned>(res.last_status) << "\n";
  if (!res.ok) {
    std::cerr << "AAOS vHAL エラー: " << res.error << "\n";
    return 1;
  }
  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  auto& reg = anl::gateway::ProtocolAdapterRegistry::Global();
  anl::adapters::can_uds_doip::RegisterCanUdsDoipAdapters(reg);
  anl::adapters::someip_avtp::RegisterSomeipAvtpAdapters(reg);
  anl::adapters::soa_diag_xcp::RegisterSoaDiagXcpAdapters(reg);
  anl::adapters::sec_v2c::RegisterSecV2cAdapters(reg);
  anl::adapters::grpc_vhal::RegisterGrpcVhalAdapters(reg);

  anl::gateway::AdapterNodeConfig cfg;
  if (!ParseArgs(argc, argv, cfg)) {
    return 2;
  }
  if (cfg.protocol_id.empty()) {
    std::cerr << "--protocol または --config 内の protocol_id を指定してください\n";
    return 2;
  }
  if (cfg.protocol_id == "can_fd_xl") {
    return RunCanFdXl(cfg);
  }
  if (cfg.protocol_id == "can_uds_doip" || cfg.protocol_id == "doip" ||
      cfg.protocol_id == "docan_uds") {
    return RunDoipUds(cfg);
  }
  if (cfg.protocol_id == "avtp_1722") {
    return RunAvtp1722(cfg);
  }
  if (cfg.protocol_id == "someip" || cfg.protocol_id == "someip_avtp") {
    return RunSomeip(cfg);
  }
  if (cfg.protocol_id == "grpc_vss") {
    return RunGrpcVss(cfg);
  }
  if (cfg.protocol_id == "vhal") {
    return RunVhal(cfg);
  }
  std::cerr << "未対応プロトコル ID: " << cfg.protocol_id << "\n";
  return 2;
}
