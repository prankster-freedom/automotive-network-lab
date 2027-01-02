#include "control/e2e_runner.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <random>

#include "adapters/can_uds_doip/can_uds_doip_adapters.hpp"
#include "adapters/grpc_vhal/grpc_vss_adapter.hpp"
#include "adapters/grpc_vhal/vhal_adapter.hpp"
#include "adapters/sec_v2c/bus_slot_models.hpp"
#include "adapters/sec_v2c/http3_quic_adapter.hpp"
#include "adapters/sec_v2c/secoc_pqc_crypto.hpp"
#include "adapters/sec_v2c/vss_mqtt_uprotocol.hpp"
#include "adapters/soa_diag_xcp/fastdds_adapter.hpp"
#include "adapters/soa_diag_xcp/xcplite_adapter.hpp"
#include "adapters/soa_diag_xcp/zenoh_adapter.hpp"
#include "adapters/someip_avtp/open1722_udp_adapter.hpp"
#include "adapters/someip_avtp/vsomeip_adapter.hpp"
#include "core/clock_strategy.hpp"
#include "gateway/gateway_router.hpp"
#include "platform/platform_presets.hpp"
#include "platform/platform_stage.hpp"
#include "profiling/exporters.hpp"
#include "transport/pcapng_writer.hpp"

namespace anl::control {
namespace {

constexpr std::array<const char*, 7> kArtifactFileNames = {
    "summary.md",  "latency_breakdown.svg", "latency_ccdf.svg", "summary.json",
    "metrics.csv", "capture.pcapng",        "trace.pftrace",
};

std::string GenerateDefaultRunId(const std::string& scenario_id) {
  const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::system_clock::now().time_since_epoch())
                          .count();
  return scenario_id + "-" + std::to_string(now_ms);
}

anl::platform::PlatformProfileConfig BuildProfileConfig(const ScenarioDefinition& scenario) {
  anl::platform::PresetId preset = anl::platform::PresetId::kNativeBaseline;
  (void)anl::platform::TryParsePresetId(scenario.profile_name, preset);
  return anl::platform::MakePresetConfig(preset, scenario.traffic.seed);
}

void ApplyStageToggles(anl::platform::PlatformPipeline& pipeline,
                       const RuntimeImpairmentConfig& imp) {
  for (std::size_t i = 0; i < 4; ++i) {
    pipeline.SetStageEnabled(i, imp.stage_enabled[i]);
  }
}

void ComputeLinkBaselineImpairment(const ScenarioDefinition& scenario, double& base_delay_us,
                                   double& jitter_us, double& loss_rate) {
  base_delay_us = 0.0;
  jitter_us = 0.0;
  loss_rate = 0.0;
  for (const auto& link : scenario.links) {
    base_delay_us += std::max(0.0, link.base_delay_us);
    jitter_us += std::max(0.0, link.jitter_us);
    loss_rate = std::max(loss_rate, std::clamp(link.loss_rate, 0.0, 1.0));
  }
}

void ApplyDynamicFaultAndProfile(anl::core::TraceTimestamps& ts, uint64_t now_ns,
                                 const ScenarioDefinition& scenario,
                                 const RuntimeImpairmentConfig& imp,
                                 anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                                 std::vector<anl::core::TraceTimestamps>& out_traces) {
  double link_delay_us = 0.0;
  double link_jitter_us = 0.0;
  double link_loss = 0.0;
  ComputeLinkBaselineImpairment(scenario, link_delay_us, link_jitter_us, link_loss);

  const double eff_loss = std::clamp(std::max(link_loss, imp.loss_rate), 0.0, 1.0);
  std::uniform_real_distribution<double> u01(0.0, 1.0);
  if (eff_loss > 0.0 && u01(rng) < eff_loss) {
    ts.dropped = true;
    ts.FillRemainingFrom(ts.t0_proto_tx_ns);
    out_traces.push_back(ts);
    return;
  }

  const double total_jitter = std::max(0.0, link_jitter_us + imp.jitter_us);
  const double jitter_sample = (total_jitter > 0.0) ? (u01(rng) * total_jitter) : 0.0;
  const uint64_t wire_delay_ns = static_cast<uint64_t>(
      std::max(0.0, link_delay_us + imp.extra_delay_us + jitter_sample) * 1000.0);
  if (ts.t1_bus_rx_ns < ts.t0_proto_tx_ns + wire_delay_ns) {
    ts.t1_bus_rx_ns = ts.t0_proto_tx_ns + wire_delay_ns;
  }
  ts.FillRemainingFrom(ts.t0_proto_tx_ns);

  anl::platform::SimulatedPacket pkt;
  pkt.timestamps = ts;
  pkt.ready_time_ns = std::max(now_ns, ts.t1_bus_rx_ns);

  std::vector<anl::platform::SimulatedPacket> ready;
  pipeline.ProcessPacket(pkt, pkt.ready_time_ns, ready);
  pipeline.FlushAllDue(pkt.ready_time_ns + 50'000'000ULL, ready);

  if (ready.empty()) {
    ts.dropped = true;
    out_traces.push_back(ts);
    return;
  }
  for (auto& rp : ready) {
    rp.timestamps.FillRemainingFrom(rp.timestamps.t0_proto_tx_ns);
    out_traces.push_back(rp.timestamps);
  }
}

bool ExecuteCanFdZcu1722Slice(const ScenarioDefinition& scenario,
                              const RuntimeImpairmentConfig& imp,
                              anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                              uint32_t frame_count, uint64_t& seq_counter,
                              const std::string& pcap_path, bool run_vsomeip_hop,
                              const std::string& vsomeip_work_dir,
                              std::vector<anl::core::TraceTimestamps>& out_traces,
                              std::string& out_error) {
  anl::core::VirtualClockStrategy clock(1'000'000ULL + seq_counter * 10'000ULL);
  anl::adapters::can_uds_doip::CanBusAdapter can_adapter(&clock);
  anl::adapters::someip_avtp::Open1722UdpAdapter avtp_tx(&clock);
  anl::adapters::someip_avtp::Open1722UdpAdapter avtp_rx(&clock);

  anl::gateway::AdapterNodeConfig can_cfg;
  can_cfg.node_id = "ecu_ctrl";
  can_cfg.protocol_id = "can_fd_xl";
  can_cfg.transport_mode = "can_fd";
  can_cfg.can_brs = true;
  can_cfg.nominal_bitrate_bps = 500'000ULL;
  can_cfg.data_bitrate_bps = 2'000'000ULL;
  can_cfg.payload_bytes = std::min<uint32_t>(scenario.traffic.payload_bytes, 64);
  if (!pcap_path.empty()) {
    can_cfg.output_dir = std::filesystem::path(pcap_path).parent_path().string();
  }
  if (!can_adapter.Configure(can_cfg) || !can_adapter.Start()) {
    out_error = "CanBusAdapter 起動失敗: " + can_adapter.LastError();
    return false;
  }

  anl::adapters::someip_avtp::Open1722AdapterConfig rx_cfg;
  rx_cfg.mode = anl::adapters::someip_avtp::AvtpStreamMode::kNtscf;
  rx_cfg.local_addr = {"127.0.0.20", 0};
  rx_cfg.remote_addr = {"127.0.0.10", 0};
  if (!avtp_rx.ConfigureDirect(rx_cfg) || !avtp_rx.Start()) {
    can_adapter.Stop();
    out_error = "Open1722 受信起動失敗: " + avtp_rx.LastError();
    return false;
  }

  anl::adapters::someip_avtp::Open1722AdapterConfig tx_cfg;
  tx_cfg.mode = anl::adapters::someip_avtp::AvtpStreamMode::kNtscf;
  tx_cfg.local_addr = {"127.0.0.10", 0};
  tx_cfg.remote_addr = {"127.0.0.20", avtp_rx.BoundPort()};
  if (!avtp_tx.ConfigureDirect(tx_cfg) || !avtp_tx.Start()) {
    avtp_rx.Stop();
    can_adapter.Stop();
    out_error = "Open1722 送信起動失敗: " + avtp_tx.LastError();
    return false;
  }

  anl::gateway::GatewayRouter router(&clock);
  (void)router.AttachAdapter("can_in", &can_adapter);
  (void)router.AttachAdapter("avtp_out", &avtp_tx);
  anl::gateway::RouteRule rule;
  rule.source_instance = "can_in";
  rule.target_instance = "avtp_out";
  rule.vss_path_prefix = "";  // CAN フレーム受信時は全信号を ZCU -> IEEE 1722 へ中継
  (void)router.AddRoute(rule);

  std::vector<anl::core::TraceTimestamps> received_raw;
  avtp_rx.SetOnReceive(
      [&](const anl::core::SignalEnvelope& env) { received_raw.push_back(env.timestamps); });

  const std::vector<std::byte> payload(can_cfg.payload_bytes, std::byte{0x42});
  for (uint32_t i = 0; i < frame_count; ++i) {
    ++seq_counter;
    anl::core::SignalEnvelope env;
    env.vss_path = "Vehicle.Chassis.WheelSpeed";
    env.vss_path_hash = 0x100 + (seq_counter % 64);
    env.trace_id = seq_counter;
    env.timestamps.trace_id = seq_counter;
    env.timestamps.msg_seq_id = seq_counter;
    env.timestamps.signal_id = env.vss_path_hash;
    env.timestamps.payload_bytes = can_cfg.payload_bytes;
    env.timestamps.wire_bytes = can_cfg.payload_bytes + 36;
    env.timestamps.t0_proto_tx_ns = clock.NowNs();
    env.payload = payload;
    (void)can_adapter.Publish(env);
    clock.AdvanceByNs(scenario.traffic.period_us * 1000ULL);
  }
  (void)can_adapter.FlushAndDispatch();
  (void)avtp_tx.FlushPendingBatch();

  std::vector<anl::adapters::someip_avtp::AvtpUdpEnvelope> pkts;
  (void)avtp_rx.PollReceiveAll(pkts);
  avtp_tx.Stop();
  avtp_rx.Stop();
  can_adapter.Stop();

  for (std::size_t idx = 0; idx < received_raw.size(); ++idx) {
    auto ts = received_raw[idx];
    if (ts.signal_id == 0) {
      ts.signal_id = 0x100ULL + idx;
    }
    const uint64_t pkt_now_ns = (ts.t1_bus_rx_ns > 0)
                                    ? ts.t1_bus_rx_ns
                                    : (1'000'000ULL + idx * scenario.traffic.period_us * 1000ULL);
    ApplyDynamicFaultAndProfile(ts, pkt_now_ns, scenario, imp, pipeline, rng, out_traces);
  }

  if (run_vsomeip_hop) {
    anl::adapters::someip_avtp::VsomeipAdapter someip_adapter;
    anl::adapters::someip_avtp::VsomeipRunConfig scfg;
    scfg.transport_mode = anl::adapters::someip_avtp::SomeipTransportMode::kUdpTp;
    scfg.payload_bytes = std::max<uint32_t>(scenario.traffic.payload_bytes, 64);
    scfg.message_count = 2;
    scfg.service_port = static_cast<uint16_t>(31200 + (scenario.traffic.seed % 1000));
    scfg.timeout_ms = 5000;
    const auto sres = someip_adapter.RunLoopbackExchange(scfg, vsomeip_work_dir, true);
    for (auto ts : sres.traces) {
      ++seq_counter;
      ts.trace_id = seq_counter;
      ts.msg_seq_id = seq_counter;
      ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
    }
  }
  return true;
}

bool ExecuteDoipUdsSlice(const ScenarioDefinition& scenario, const RuntimeImpairmentConfig& imp,
                         anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                         uint32_t tx_count, uint64_t& seq_counter, const std::string& out_dir,
                         std::vector<anl::core::TraceTimestamps>& out_traces,
                         std::string& out_error) {
  anl::core::VirtualClockStrategy clock(2'000'000ULL + seq_counter * 20'000ULL);
  anl::adapters::can_uds_doip::DoipUdsGatewayAdapter adapter(&clock);
  anl::gateway::AdapterNodeConfig cfg;
  cfg.node_id = "zcu_diag_gw";
  cfg.protocol_id = "can_uds_doip";
  cfg.output_dir = out_dir;
  if (!adapter.Configure(cfg) || !adapter.Start()) {
    out_error = "DoipUdsGatewayAdapter 起動失敗: " + adapter.LastError();
    return false;
  }
  const std::vector<uint8_t> req = {0x22, 0xF1, 0x90};
  const uint32_t iterations = std::max<uint32_t>(1, tx_count);
  for (uint32_t i = 0; i < iterations; ++i) {
    const auto res = adapter.ExecuteScenarioTransaction(req, 0x0E80, 0x0100, true);
    for (auto ts : res.traces) {
      ++seq_counter;
      ts.trace_id = seq_counter;
      ts.msg_seq_id = seq_counter;
      ApplyDynamicFaultAndProfile(ts, clock.NowNs(), scenario, imp, pipeline, rng, out_traces);
    }
    clock.AdvanceByNs(scenario.traffic.period_us * 1000ULL);
  }
  adapter.Stop();
  return true;
}

bool ExecuteA2CtrlXcpCanSlice(const ScenarioDefinition& scenario,
                              const RuntimeImpairmentConfig& imp,
                              anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                              uint32_t frame_count, uint64_t& seq_counter,
                              const std::string& out_dir,
                              std::vector<anl::core::TraceTimestamps>& out_traces,
                              std::string& out_error) {
  anl::core::VirtualClockStrategy clock(3'000'000ULL + seq_counter * 10'000ULL);
  anl::adapters::can_uds_doip::CanBusAdapter can_adapter(&clock);
  anl::gateway::AdapterNodeConfig can_cfg;
  can_cfg.node_id = "ctrl_ecu";
  can_cfg.protocol_id = "can_fd_xl";
  can_cfg.transport_mode = "can_fd";
  can_cfg.can_brs = true;
  can_cfg.payload_bytes = std::min<uint32_t>(scenario.traffic.payload_bytes, 64);
  can_cfg.output_dir = out_dir;
  if (!can_adapter.Configure(can_cfg) || !can_adapter.Start()) {
    out_error = "A-2 CAN 起動失敗: " + can_adapter.LastError();
    return false;
  }
  std::vector<anl::core::TraceTimestamps> raw_can;
  can_adapter.SetOnReceive(
      [&](const anl::core::SignalEnvelope& env) { raw_can.push_back(env.timestamps); });

  const std::vector<std::byte> payload(can_cfg.payload_bytes, std::byte{0xA2});
  for (uint32_t i = 0; i < frame_count; ++i) {
    ++seq_counter;
    // 高優先制御フレーム (ID 0x100) + 低優先背景競合フレーム (ID 0x600) を同時投入
    for (uint32_t id : {0x100U, 0x600U}) {
      anl::core::SignalEnvelope env;
      env.vss_path_hash = id + (i % 16);
      env.trace_id = seq_counter;
      env.timestamps.trace_id = seq_counter;
      env.timestamps.msg_seq_id = seq_counter;
      env.timestamps.payload_bytes = can_cfg.payload_bytes;
      env.timestamps.wire_bytes = can_cfg.payload_bytes + 24;
      env.timestamps.t0_proto_tx_ns = clock.NowNs();
      env.payload = payload;
      (void)can_adapter.Publish(env);
    }
    clock.AdvanceByNs(scenario.traffic.period_us * 1000ULL);
  }
  (void)can_adapter.FlushAndDispatch();
  can_adapter.Stop();

  for (auto ts : raw_can) {
    ApplyDynamicFaultAndProfile(ts, clock.NowNs(), scenario, imp, pipeline, rng, out_traces);
  }

  anl::adapters::soa_diag_xcp::XcpliteAdapter xcp;
  anl::adapters::soa_diag_xcp::XcpUdpRunConfig xcfg;
  xcfg.server_port = static_cast<uint16_t>(5580 + (scenario.traffic.seed % 200));
  xcfg.daq_event_count = std::min<uint32_t>(frame_count, 16);
  const auto xres = xcp.RunUdpConnectAndDaq(xcfg);
  if (!xres.connect_ack) {
    out_error = "A-2 XCPlite 疎通失敗: " + xres.error;
    return false;
  }
  for (auto ts : xres.traces) {
    ++seq_counter;
    ts.trace_id = seq_counter;
    ts.msg_seq_id = seq_counter;
    ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
  }
  return true;
}

bool ExecuteB1AdasisSlice(const ScenarioDefinition& scenario, const RuntimeImpairmentConfig& imp,
                          anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                          uint32_t msg_count, uint64_t& seq_counter,
                          std::vector<anl::core::TraceTimestamps>& out_traces,
                          std::string& out_error) {
  std::string primary_proto = "fastdds";
  if (!scenario.nodes.empty() && !scenario.nodes.front().protocol_id.empty()) {
    primary_proto = scenario.nodes.front().protocol_id;
  }

  if (primary_proto == "zenoh") {
    anl::adapters::soa_diag_xcp::ZenohAdapter zenoh;
    anl::adapters::soa_diag_xcp::ZenohRunConfig zcfg;
    zcfg.payload_bytes = scenario.traffic.payload_bytes;
    zcfg.message_count = std::max<uint32_t>(1, msg_count);
    const auto zres = zenoh.RunPeerLoopbackExchange(zcfg);
    if (!zres.connected || zres.received_count == 0) {
      out_error = "B-1 Zenoh 疎通失敗: " + zres.error;
      return false;
    }
    for (auto ts : zres.traces) {
      ++seq_counter;
      ts.trace_id = seq_counter;
      ts.msg_seq_id = seq_counter;
      ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
    }
    return true;
  }

  anl::adapters::soa_diag_xcp::FastDdsAdapter dds;
  anl::adapters::soa_diag_xcp::FastDdsRunConfig dcfg;
  dcfg.domain_id = static_cast<uint32_t>(40 + (scenario.traffic.seed % 40));
  dcfg.topic_name = "anl_b1_adasis_" + std::to_string(scenario.traffic.seed);
  dcfg.payload_bytes = scenario.traffic.payload_bytes;
  dcfg.message_count = std::max<uint32_t>(1, msg_count);
  const auto dres = dds.RunLoopbackExchange(dcfg, true);
  if (!dres.matched || dres.received_count == 0) {
    out_error = "B-1 Fast-DDS 疎通失敗: " + dres.error;
    return false;
  }
  for (auto ts : dres.traces) {
    ++seq_counter;
    ts.trace_id = seq_counter;
    ts.msg_seq_id = seq_counter;
    ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
  }
  return true;
}

bool ExecuteB2QnxVsAaosSlice(const ScenarioDefinition& scenario, const RuntimeImpairmentConfig& imp,
                             anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                             uint32_t frame_count, uint64_t& seq_counter,
                             const std::string& pcap_path,
                             std::vector<anl::core::TraceTimestamps>& out_traces,
                             std::string& out_error) {
  std::vector<anl::core::TraceTimestamps> base_traces;
  if (!ExecuteCanFdZcu1722Slice(scenario, imp, pipeline, rng, frame_count, seq_counter, pcap_path,
                                false, "", base_traces, out_error)) {
    return false;
  }

  // AAOS ゲスト経路では Type-1 Hypervisor VirtIO-net オーバーヘッドを追加合成する（B-2 対比）。
  if (scenario.profile_name == "AaosVhalCarService") {
    anl::platform::PlatformPipeline hv_pipeline(anl::platform::MakePresetConfig(
        anl::platform::PresetId::kHypervisorVirtioNet, scenario.traffic.seed + 7919ULL));
    ApplyStageToggles(hv_pipeline, imp);
    for (auto ts : base_traces) {
      if (ts.dropped) {
        out_traces.push_back(ts);
        continue;
      }
      anl::platform::SimulatedPacket pkt;
      pkt.timestamps = ts;
      pkt.ready_time_ns = ts.t5_app_callback_ns;
      std::vector<anl::platform::SimulatedPacket> ready;
      hv_pipeline.ProcessPacket(pkt, pkt.ready_time_ns, ready);
      hv_pipeline.FlushAllDue(pkt.ready_time_ns + 50'000'000ULL, ready);
      if (ready.empty()) {
        ts.dropped = true;
        out_traces.push_back(ts);
      } else {
        for (auto& rp : ready) {
          rp.timestamps.FillRemainingFrom(rp.timestamps.t0_proto_tx_ns);
          out_traces.push_back(rp.timestamps);
        }
      }
    }
    return true;
  }

  out_traces.insert(out_traces.end(), base_traces.begin(), base_traces.end());
  return true;
}

bool ExecuteC1H3SovdPqcSlice(const ScenarioDefinition& scenario, const RuntimeImpairmentConfig& imp,
                             anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                             uint32_t req_count, uint64_t& seq_counter, const std::string& out_dir,
                             std::vector<anl::core::TraceTimestamps>& out_traces,
                             std::string& out_error) {
  bool use_hybrid_pqc = true;
  anl::adapters::sec_v2c::PqcSigAlgorithm sig_alg =
      anl::adapters::sec_v2c::PqcSigAlgorithm::kMlDsa44;
  for (const auto& node : scenario.nodes) {
    if (node.transport_mode == "classical_x25519") {
      use_hybrid_pqc = false;
    } else if (node.transport_mode == "ecdsa_p256") {
      sig_alg = anl::adapters::sec_v2c::PqcSigAlgorithm::kEcdsaP256;
    }
  }

  anl::adapters::sec_v2c::Http3QuicAdapter h3;
  anl::adapters::sec_v2c::Http3QuicRunConfig h3_cfg;
  h3_cfg.use_hybrid_pqc = use_hybrid_pqc;
  h3_cfg.payload_bytes = scenario.traffic.payload_bytes;
  h3_cfg.request_count = std::clamp<uint32_t>(req_count, 1, 8);
  const auto h3_res = h3.RunLoopbackExchange(h3_cfg);
  if (!h3_res.handshake_completed || !h3_res.payload_matched) {
    out_error = "C-1 HTTP/3 QUIC 疎通失敗: " + h3_res.error;
    return false;
  }

  const std::vector<uint8_t> manifest_payload(256, 0xC1);
  const auto sig_res = anl::adapters::sec_v2c::RunPqcSignatureBenchmark(sig_alg, manifest_payload);
  if (!sig_res.ok || !sig_res.verified) {
    out_error = "C-1 PQC 署名検証失敗: " + sig_res.error;
    return false;
  }
  const uint64_t verify_ns = static_cast<uint64_t>(std::max(1.0, sig_res.verify_us) * 1000.0);
  const uint64_t period_ns = static_cast<uint64_t>(scenario.traffic.period_us) * 1000ULL;
  uint64_t vclock_ns = 1'000'000ULL + seq_counter * period_ns;

  for (auto ts : h3_res.traces) {
    ++seq_counter;
    const uint64_t measured_wire_ns =
        (ts.t1_bus_rx_ns >= ts.t0_proto_tx_ns) ? (ts.t1_bus_rx_ns - ts.t0_proto_tx_ns) : 0ULL;
    // 実時間 QUIC 計測値を仮想時刻軸へ写像し、後段 DoIP
    // トランザクションと同一タイムラインに揃える。
    ts.trace_id = seq_counter;
    ts.msg_seq_id = seq_counter;
    ts.signal_id = 0xC100ULL + seq_counter;
    ts.t0_proto_tx_ns = vclock_ns;
    ts.t1_bus_rx_ns = vclock_ns + measured_wire_ns;
    ts.t2_hal_ingress_ns = 0;
    ts.t3_ipc_ready_ns = 0;
    ts.t4_ipc_delivered_ns = 0;
    ts.t5_app_callback_ns = 0;
    ts.FillRemainingFrom(ts.t0_proto_tx_ns);
    ts.t4_ipc_delivered_ns = std::max(ts.t4_ipc_delivered_ns, ts.t3_ipc_ready_ns + verify_ns);
    ts.t5_app_callback_ns = std::max(ts.t5_app_callback_ns, ts.t4_ipc_delivered_ns + 5'000ULL);
    ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
    vclock_ns += period_ns;
  }

  // 下流の SOVD -> DoIP -> DoCAN/UDS トランザクションも連結実行する。
  const uint32_t doip_tx = std::clamp<uint32_t>(req_count / 2, 1, 4);
  return ExecuteDoipUdsSlice(scenario, imp, pipeline, rng, doip_tx, seq_counter, out_dir,
                             out_traces, out_error);
}

bool ExecuteC2VssMqttSlice(const ScenarioDefinition& scenario, const RuntimeImpairmentConfig& imp,
                           anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                           uint32_t msg_count, uint64_t& seq_counter,
                           std::vector<anl::core::TraceTimestamps>& out_traces,
                           std::string& out_error) {
  anl::adapters::sec_v2c::SecOcConfig sec_cfg;
  sec_cfg.key = {0x2B, 0x7E, 0x15, 0x16, 0x28, 0xAE, 0xD2, 0xA6,
                 0xAB, 0xF7, 0x15, 0x88, 0x09, 0xCF, 0x4F, 0x3C};
  sec_cfg.data_id = 0x2027;
  const std::vector<uint8_t> sample_body(std::min<uint32_t>(scenario.traffic.payload_bytes, 64),
                                         0x5A);
  const auto auth = anl::adapters::sec_v2c::SecOcAuthenticator::Authenticate(sec_cfg, sample_body,
                                                                             seq_counter + 1);
  if (!auth.ok) {
    out_error = "C-2 SecOC CMAC 生成失敗: " + auth.error;
    return false;
  }
  const auto ver =
      anl::adapters::sec_v2c::SecOcAuthenticator::Verify(sec_cfg, auth.secured_pdu, seq_counter);
  if (!ver.authentic) {
    out_error = "C-2 SecOC CMAC 検証失敗: " + ver.error;
    return false;
  }

  const double plca_us =
      anl::adapters::sec_v2c::ComputePlcaCycleDelayUs(1, scenario.traffic.payload_bytes, 3);
  const auto tsn =
      anl::adapters::sec_v2c::EvaluateTsnSlot(true, scenario.traffic.payload_bytes, 40);
  const uint64_t bus_sec_overhead_ns = static_cast<uint64_t>(
      (auth.compute_us + ver.verify_us + plca_us + tsn.total_delay_us) * 1000.0);

  anl::adapters::sec_v2c::VssUprotocolMqttAdapter mqtt;
  anl::adapters::sec_v2c::Mqtt5RunConfig mcfg;
  mcfg.topic = "anl/vss/Vehicle/Speed";
  mcfg.message_count = std::max<uint32_t>(1, msg_count);
  mcfg.payload_bytes = scenario.traffic.payload_bytes;
  mcfg.qos = 1;
  const auto mres = mqtt.RunMqtt5V2cExchange(mcfg);
  if (!mres.connected || !mres.payload_matched) {
    out_error = "C-2 MQTT 5.0 疎通失敗: " + mres.error;
    return false;
  }
  for (auto ts : mres.traces) {
    ++seq_counter;
    ts.trace_id = seq_counter;
    ts.msg_seq_id = seq_counter;
    ts.t1_bus_rx_ns += bus_sec_overhead_ns;
    ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
  }
  return true;
}

bool ExecuteB2CanFdVhalGrpcSlice(const ScenarioDefinition& scenario,
                                 const RuntimeImpairmentConfig& imp,
                                 anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                                 uint32_t event_count, uint64_t& seq_counter,
                                 std::vector<anl::core::TraceTimestamps>& out_traces,
                                 std::string& out_error) {
  anl::adapters::grpc_vhal::VhalTransportMode vhal_mode =
      anl::adapters::grpc_vhal::VhalTransportMode::kRemoteGrpc;
  anl::adapters::grpc_vhal::GrpcVssMode grpc_mode =
      anl::adapters::grpc_vhal::GrpcVssMode::kServerStream;
  bool has_grpc_vss_node = false;
  for (const auto& node : scenario.nodes) {
    if (node.protocol_id == "vhal" && !node.transport_mode.empty()) {
      vhal_mode = anl::adapters::grpc_vhal::VhalAdapter::ParseMode(node.transport_mode);
    } else if (node.protocol_id == "grpc_vss") {
      has_grpc_vss_node = true;
      if (!node.transport_mode.empty()) {
        grpc_mode = anl::adapters::grpc_vhal::GrpcVssAdapter::ParseMode(node.transport_mode);
      }
    }
  }

  anl::adapters::grpc_vhal::VhalAdapter vhal;
  anl::adapters::grpc_vhal::VhalRunConfig vcfg;
  vcfg.transport_mode = vhal_mode;
  vcfg.scenario_mode = "normal";
  vcfg.requested_sample_rate_hz = 100.0f;
  vcfg.event_count = std::clamp<uint32_t>(event_count, 4, 64);
  vcfg.profile_name = scenario.profile_name;
  vcfg.seed = scenario.traffic.seed;
  const auto vres = vhal.RunVhalScenario(vcfg);
  if (!vres.ok || !vres.connected) {
    out_error = "B-2 Remote VHAL 疎通失敗: " + vres.error;
    return false;
  }

  double link_delay_us = 0.0;
  double link_jitter_us = 0.0;
  double link_loss = 0.0;
  ComputeLinkBaselineImpairment(scenario, link_delay_us, link_jitter_us, link_loss);
  const double eff_loss = std::clamp(std::max(link_loss, imp.loss_rate), 0.0, 1.0);
  const double total_jitter = std::max(0.0, link_jitter_us + imp.jitter_us);
  std::uniform_real_distribution<double> u01(0.0, 1.0);

  // VhalAdapter 側で PlatformPipeline (Stage B 無効)
  // 適用済みのため、二重適用せず動的障害のみ反映する。
  for (auto ts : vres.traces) {
    ++seq_counter;
    ts.trace_id = seq_counter;
    ts.msg_seq_id = seq_counter;
    if (eff_loss > 0.0 && u01(rng) < eff_loss) {
      ts.dropped = true;
      ts.FillRemainingFrom(ts.t0_proto_tx_ns);
      out_traces.push_back(ts);
      continue;
    }
    const double jitter_sample = (total_jitter > 0.0) ? (u01(rng) * total_jitter) : 0.0;
    const uint64_t extra_ns = static_cast<uint64_t>(
        std::max(0.0, link_delay_us + imp.extra_delay_us + jitter_sample) * 1000.0);
    ts.t1_bus_rx_ns += extra_ns;
    ts.t2_hal_ingress_ns += extra_ns;
    ts.t3_ipc_ready_ns += extra_ns;
    ts.t4_ipc_delivered_ns += extra_ns;
    ts.t5_app_callback_ns += extra_ns;
    ts.FillRemainingFrom(ts.t0_proto_tx_ns);
    out_traces.push_back(ts);
  }

  if (has_grpc_vss_node) {
    anl::adapters::grpc_vhal::GrpcVssAdapter grpc_adapter;
    anl::adapters::grpc_vhal::GrpcVssRunConfig gcfg;
    gcfg.mode = grpc_mode;
    gcfg.message_count = std::clamp<uint32_t>(event_count / 2, 1, 16);
    gcfg.payload_bytes = scenario.traffic.payload_bytes;
    const auto gres = grpc_adapter.RunLoopbackExchange(gcfg);
    if (!gres.ok || !gres.connected) {
      out_error = "B-2 VSS gRPC 疎通失敗: " + gres.error;
      return false;
    }
    const uint64_t period_ns = static_cast<uint64_t>(scenario.traffic.period_us) * 1000ULL;
    uint64_t vclock_ns = 1'000'000ULL + seq_counter * period_ns;
    for (auto ts : gres.traces) {
      ++seq_counter;
      const uint64_t measured_wire_ns =
          (ts.t1_bus_rx_ns >= ts.t0_proto_tx_ns) ? (ts.t1_bus_rx_ns - ts.t0_proto_tx_ns) : 0ULL;
      ts.trace_id = seq_counter;
      ts.msg_seq_id = seq_counter;
      ts.signal_id = 0xB200ULL + seq_counter;
      ts.t0_proto_tx_ns = vclock_ns;
      ts.t1_bus_rx_ns = vclock_ns + measured_wire_ns;
      ts.t2_hal_ingress_ns = 0;
      ts.t3_ipc_ready_ns = 0;
      ts.t4_ipc_delivered_ns = 0;
      ts.t5_app_callback_ns = 0;
      ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
      vclock_ns += period_ns;
    }
  }
  return true;
}

bool ExecuteC2VssGrpcMqttSlice(const ScenarioDefinition& scenario,
                               const RuntimeImpairmentConfig& imp,
                               anl::platform::PlatformPipeline& pipeline, std::mt19937_64& rng,
                               uint32_t msg_count, uint64_t& seq_counter,
                               std::vector<anl::core::TraceTimestamps>& out_traces,
                               std::string& out_error) {
  anl::adapters::grpc_vhal::GrpcVssMode grpc_mode =
      anl::adapters::grpc_vhal::GrpcVssMode::kServerStream;
  bool has_mqtt_node = false;
  for (const auto& node : scenario.nodes) {
    if (node.protocol_id == "grpc_vss" && !node.transport_mode.empty()) {
      grpc_mode = anl::adapters::grpc_vhal::GrpcVssAdapter::ParseMode(node.transport_mode);
    } else if (node.protocol_id == "vss_mqtt") {
      has_mqtt_node = true;
    }
  }

  anl::adapters::grpc_vhal::GrpcVssAdapter grpc_adapter;
  anl::adapters::grpc_vhal::GrpcVssRunConfig gcfg;
  gcfg.mode = grpc_mode;
  gcfg.message_count = std::max<uint32_t>(1, msg_count);
  gcfg.payload_bytes = scenario.traffic.payload_bytes;
  const auto gres = grpc_adapter.RunLoopbackExchange(gcfg);
  if (!gres.ok || !gres.connected) {
    out_error = "C-2 VSS gRPC 疎通失敗: " + gres.error;
    return false;
  }

  const uint64_t period_ns = static_cast<uint64_t>(scenario.traffic.period_us) * 1000ULL;
  uint64_t vclock_ns = 1'000'000ULL + seq_counter * period_ns;
  for (auto ts : gres.traces) {
    ++seq_counter;
    const uint64_t measured_wire_ns =
        (ts.t1_bus_rx_ns >= ts.t0_proto_tx_ns) ? (ts.t1_bus_rx_ns - ts.t0_proto_tx_ns) : 0ULL;
    // 実時間 gRPC 計測値を仮想時刻軸へ写像し、後段 MQTT 5.0 経路と同一タイムラインに揃える。
    ts.trace_id = seq_counter;
    ts.msg_seq_id = seq_counter;
    ts.signal_id = 0xC200ULL + seq_counter;
    ts.t0_proto_tx_ns = vclock_ns;
    ts.t1_bus_rx_ns = vclock_ns + measured_wire_ns;
    ts.t2_hal_ingress_ns = 0;
    ts.t3_ipc_ready_ns = 0;
    ts.t4_ipc_delivered_ns = 0;
    ts.t5_app_callback_ns = 0;
    ApplyDynamicFaultAndProfile(ts, ts.t1_bus_rx_ns, scenario, imp, pipeline, rng, out_traces);
    vclock_ns += period_ns;
  }

  if (has_mqtt_node) {
    const uint32_t mqtt_count = std::clamp<uint32_t>(msg_count / 2, 1, 8);
    return ExecuteC2VssMqttSlice(scenario, imp, pipeline, rng, mqtt_count, seq_counter, out_traces,
                                 out_error);
  }
  return true;
}

void EnsurePlaceholderPcapIfMissing(const std::string& out_dir) {
  namespace fs = std::filesystem;
  const fs::path pcap_path = fs::path(out_dir) / "capture.pcapng";
  std::error_code ec;
  if (fs::exists(pcap_path, ec) && fs::file_size(pcap_path, ec) > 0) {
    return;
  }
  anl::transport::PcapngCanWriter writer;
  if (writer.Open(pcap_path.string())) {
    anl::transport::CanFrame frame{};
    frame.can_id = 0x120;
    frame.format = anl::transport::CanFormat::kFd;
    frame.length = 4;
    frame.data[0] = std::byte{0x01};
    frame.data[1] = std::byte{0x02};
    frame.data[2] = std::byte{0x03};
    frame.data[3] = std::byte{0x04};
    (void)writer.WriteFrame(frame, 1000ULL);
    writer.Close();
  }
}

anl::profiling::SummaryReportContext BuildReportContext(const ScenarioDefinition& scenario) {
  anl::profiling::SummaryReportContext ctx;
  ctx.title = scenario.title;
  ctx.description = scenario.description;
  ctx.use_case = scenario.use_case;
  ctx.topology_kind = scenario.topology_kind;
  ctx.max_loss_rate_threshold = scenario.thresholds.max_loss_rate;
  ctx.nodes.reserve(scenario.nodes.size());
  for (const auto& n : scenario.nodes) {
    ctx.nodes.push_back(anl::profiling::SummaryReportNode{
        n.id,
        n.role,
        n.protocol_id,
        n.transport_mode,
    });
  }
  ctx.links.reserve(scenario.links.size());
  for (const auto& l : scenario.links) {
    ctx.links.push_back(anl::profiling::SummaryReportLink{
        l.id,
        l.source,
        l.target,
        l.protocol_id,
    });
  }
  return ctx;
}

void ExportAllArtifacts(const std::string& out_dir, const ScenarioDefinition& scenario,
                        const anl::profiling::MetricsSnapshot& snap,
                        const std::vector<anl::core::TraceTimestamps>& traces) {
  namespace fs = std::filesystem;
  fs::create_directories(out_dir);
  (void)anl::profiling::WriteSummaryJsonFile(snap, (fs::path(out_dir) / "summary.json").string());
  (void)anl::profiling::WriteMetricsCsvFile(snap, (fs::path(out_dir) / "metrics.csv").string());
  (void)anl::profiling::WriteSummaryReportFiles(snap, out_dir, BuildReportContext(scenario));
  (void)anl::profiling::PerfettoTraceExporter::ExportEvents(
      traces, (fs::path(out_dir) / "trace.pftrace").string());
  EnsurePlaceholderPcapIfMissing(out_dir);
}

}  // namespace

std::vector<RunArtifactInfo> CollectRunArtifacts(const std::string& output_dir) {
  namespace fs = std::filesystem;
  std::vector<RunArtifactInfo> list;
  list.reserve(kArtifactFileNames.size());
  for (const char* fname : kArtifactFileNames) {
    const fs::path p = fs::path(output_dir) / fname;
    std::error_code ec;
    RunArtifactInfo info;
    info.name = fname;
    info.path = p.generic_string();
    info.exists = fs::exists(p, ec);
    info.size_bytes = info.exists ? static_cast<uint64_t>(fs::file_size(p, ec)) : 0;
    list.push_back(std::move(info));
  }
  return list;
}

E2ERunResult E2EScenarioRunner::RunBatch(const ScenarioDefinition& scenario,
                                         const std::string& output_dir, const std::string& run_id,
                                         const RuntimeImpairmentConfig& initial_impairment) {
  E2ERunResult result;
  result.run_id = run_id.empty() ? GenerateDefaultRunId(scenario.scenario_id) : run_id;
  result.scenario_id = scenario.scenario_id;
  result.output_dir = output_dir;

  std::vector<std::string> val_errors;
  if (!ValidateScenario(scenario, val_errors)) {
    result.status = "error";
    result.passed_thresholds = false;
    result.failure_reason = val_errors.empty() ? "シナリオ検証エラー" : val_errors.front();
    return result;
  }

  std::filesystem::create_directories(output_dir);
  const auto wall_start = std::chrono::steady_clock::now();
  const auto diag =
      anl::core::RunClockSelfDiagnostics(scenario.traffic.clock_strategy == "realtime");

  anl::platform::PlatformPipeline pipeline(BuildProfileConfig(scenario));
  ApplyStageToggles(pipeline, initial_impairment);
  std::mt19937_64 rng(scenario.traffic.seed);
  uint64_t seq_counter = 0;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string err;

  bool ok = false;
  if (scenario.topology_kind == "canfd_zcu_1722_someip") {
    ok = ExecuteCanFdZcu1722Slice(
        scenario, initial_impairment, pipeline, rng, scenario.traffic.message_count, seq_counter,
        (std::filesystem::path(output_dir) / "capture.pcapng").string(),
        scenario.traffic.enable_vsomeip_hop,
        (std::filesystem::path(output_dir) / "vsomeip").string(), traces, err);
  } else if (scenario.topology_kind == "doip_uds_docan") {
    ok = ExecuteDoipUdsSlice(scenario, initial_impairment, pipeline, rng,
                             scenario.traffic.message_count, seq_counter, output_dir, traces, err);
  } else if (scenario.topology_kind == "a2_ctrl_xcp_can_contention") {
    ok = ExecuteA2CtrlXcpCanSlice(scenario, initial_impairment, pipeline, rng,
                                  scenario.traffic.message_count, seq_counter, output_dir, traces,
                                  err);
  } else if (scenario.topology_kind == "b1_adasis_someip_dds_zenoh") {
    ok = ExecuteB1AdasisSlice(scenario, initial_impairment, pipeline, rng,
                              scenario.traffic.message_count, seq_counter, traces, err);
  } else if (scenario.topology_kind == "b2_qnx_meter_vs_hv_aaos_ivi") {
    ok = ExecuteB2QnxVsAaosSlice(
        scenario, initial_impairment, pipeline, rng, scenario.traffic.message_count, seq_counter,
        (std::filesystem::path(output_dir) / "capture.pcapng").string(), traces, err);
  } else if (scenario.topology_kind == "b2_canfd_vhal_grpc_aaos") {
    ok = ExecuteB2CanFdVhalGrpcSlice(scenario, initial_impairment, pipeline, rng,
                                     scenario.traffic.message_count, seq_counter, traces, err);
  } else if (scenario.topology_kind == "c1_h3_vs_tcp_sovd_pqc_diag") {
    ok = ExecuteC1H3SovdPqcSlice(scenario, initial_impairment, pipeline, rng,
                                 scenario.traffic.message_count, seq_counter, output_dir, traces,
                                 err);
  } else if (scenario.topology_kind == "c2_vss_uprotocol_mqtt_v2c") {
    ok = ExecuteC2VssMqttSlice(scenario, initial_impairment, pipeline, rng,
                               scenario.traffic.message_count, seq_counter, traces, err);
  } else if (scenario.topology_kind == "c2_vss_grpc_mqtt_v2c") {
    ok = ExecuteC2VssGrpcMqttSlice(scenario, initial_impairment, pipeline, rng,
                                   scenario.traffic.message_count, seq_counter, traces, err);
  } else {
    err = "未対応の topology_kind: " + scenario.topology_kind;
  }

  if (!ok) {
    result.status = "error";
    result.passed_thresholds = false;
    result.failure_reason = err;
    return result;
  }

  anl::profiling::MetricsAggregator agg(std::max<std::size_t>(4096, traces.size() * 2),
                                        result.run_id, scenario.scenario_id, scenario.profile_name);
  agg.SetClockDiagnostics(diag);
  agg.SetDeadlineUs(scenario.thresholds.max_p99_us);
  for (const auto& ts : traces) {
    (void)agg.Record(ts);
  }
  (void)agg.DrainOnce(traces.size() + 16);

  const double elapsed_sec = std::max(
      1e-3, std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start).count());
  agg.SetRunDurationSec(elapsed_sec);
  result.snapshot = agg.BuildSnapshot();
  result.traces_count = traces.size();

  ExportAllArtifacts(output_dir, scenario, result.snapshot, traces);
  result.artifacts = CollectRunArtifacts(output_dir);

  if (result.snapshot.total_latency.p99_us > scenario.thresholds.max_p99_us) {
    result.passed_thresholds = false;
    result.failure_reason = "p99 遅延が閾値を超過しました";
  } else if (result.snapshot.loss_rate > scenario.thresholds.max_loss_rate) {
    result.passed_thresholds = false;
    result.failure_reason = "ロス率が閾値を超過しました";
  } else {
    result.passed_thresholds = true;
  }
  result.status = "completed";
  return result;
}

ActiveRunSession::ActiveRunSession(std::string run_id, ScenarioDefinition scenario,
                                   std::string output_dir,
                                   RuntimeImpairmentConfig initial_impairment, uint32_t max_cycles)
    : run_id_(std::move(run_id)),
      scenario_(std::move(scenario)),
      output_dir_(std::move(output_dir)),
      max_cycles_(max_cycles),
      impairment_(initial_impairment) {}

ActiveRunSession::~ActiveRunSession() {
  stop_requested_.store(true, std::memory_order_release);
  if (worker_.joinable()) {
    worker_.join();
  }
}

bool ActiveRunSession::Start(TelemetryCallback on_telemetry) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (status_ == "running") {
    return false;
  }
  status_ = "running";
  stop_requested_.store(false, std::memory_order_release);
  finished_.store(false, std::memory_order_release);
  std::filesystem::create_directories(output_dir_);
  worker_ = std::thread(&ActiveRunSession::WorkerLoop, this, std::move(on_telemetry));
  return true;
}

void ActiveRunSession::UpdateImpairment(const RuntimeImpairmentConfig& cfg) {
  std::lock_guard<std::mutex> lock(mutex_);
  impairment_.extra_delay_us = std::max(0.0, cfg.extra_delay_us);
  impairment_.jitter_us = std::max(0.0, cfg.jitter_us);
  impairment_.loss_rate = std::clamp(cfg.loss_rate, 0.0, 1.0);
  impairment_.stage_enabled = cfg.stage_enabled;
}

E2ERunResult ActiveRunSession::Stop() {
  stop_requested_.store(true, std::memory_order_release);
  if (worker_.joinable()) {
    worker_.join();
  }
  return LastResult();
}

std::string ActiveRunSession::Status() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return status_;
}

RuntimeImpairmentConfig ActiveRunSession::CurrentImpairment() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return impairment_;
}

anl::profiling::MetricsSnapshot ActiveRunSession::CurrentSnapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return latest_snapshot_;
}

std::vector<RunArtifactInfo> ActiveRunSession::Artifacts() const {
  return CollectRunArtifacts(output_dir_);
}

E2ERunResult ActiveRunSession::LastResult() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return final_result_;
}

void ActiveRunSession::WorkerLoop(TelemetryCallback on_telemetry) {
  const auto diag =
      anl::core::RunClockSelfDiagnostics(scenario_.traffic.clock_strategy == "realtime");
  const auto wall_start = std::chrono::steady_clock::now();

  anl::profiling::MetricsAggregator agg(16384, run_id_, scenario_.scenario_id,
                                        scenario_.profile_name);
  agg.SetClockDiagnostics(diag);
  agg.SetDeadlineUs(scenario_.thresholds.max_p99_us);

  anl::platform::PlatformPipeline pipeline(BuildProfileConfig(scenario_));
  std::mt19937_64 rng(scenario_.traffic.seed);
  uint64_t seq_counter = 0;
  uint32_t cycle = 0;
  const uint32_t interval_ms =
      std::clamp<uint32_t>(scenario_.traffic.continuous_interval_ms, 80, 250);

  while (!stop_requested_.load(std::memory_order_acquire)) {
    RuntimeImpairmentConfig cur_imp;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      cur_imp = impairment_;
    }
    ApplyStageToggles(pipeline, cur_imp);

    std::vector<anl::core::TraceTimestamps> batch_traces;
    std::string err;
    bool ok = false;
    if (scenario_.topology_kind == "canfd_zcu_1722_someip") {
      const uint32_t batch_n = std::clamp<uint32_t>(scenario_.traffic.message_count / 4, 4, 16);
      // 初回サイクルのみ pcap 出力し、連続サイクルでは高速 1722 疎通を維持する。
      const std::string pcap_path =
          (cycle == 0) ? (std::filesystem::path(output_dir_) / "capture.pcapng").string() : "";
      ok = ExecuteCanFdZcu1722Slice(scenario_, cur_imp, pipeline, rng, batch_n, seq_counter,
                                    pcap_path, false, "", batch_traces, err);
    } else if (scenario_.topology_kind == "a2_ctrl_xcp_can_contention") {
      ok = ExecuteA2CtrlXcpCanSlice(scenario_, cur_imp, pipeline, rng, 4, seq_counter,
                                    (cycle == 0) ? output_dir_ : "", batch_traces, err);
    } else if (scenario_.topology_kind == "b1_adasis_someip_dds_zenoh") {
      ok = ExecuteB1AdasisSlice(scenario_, cur_imp, pipeline, rng, 4, seq_counter, batch_traces,
                                err);
    } else if (scenario_.topology_kind == "b2_qnx_meter_vs_hv_aaos_ivi") {
      const std::string pcap_path =
          (cycle == 0) ? (std::filesystem::path(output_dir_) / "capture.pcapng").string() : "";
      ok = ExecuteB2QnxVsAaosSlice(scenario_, cur_imp, pipeline, rng, 8, seq_counter, pcap_path,
                                   batch_traces, err);
    } else if (scenario_.topology_kind == "b2_canfd_vhal_grpc_aaos") {
      ok = ExecuteB2CanFdVhalGrpcSlice(scenario_, cur_imp, pipeline, rng, 8, seq_counter,
                                       batch_traces, err);
    } else if (scenario_.topology_kind == "c1_h3_vs_tcp_sovd_pqc_diag") {
      ok = ExecuteC1H3SovdPqcSlice(scenario_, cur_imp, pipeline, rng, 2, seq_counter,
                                   (cycle == 0) ? output_dir_ : "", batch_traces, err);
    } else if (scenario_.topology_kind == "c2_vss_uprotocol_mqtt_v2c") {
      ok = ExecuteC2VssMqttSlice(scenario_, cur_imp, pipeline, rng, 4, seq_counter, batch_traces,
                                 err);
    } else if (scenario_.topology_kind == "c2_vss_grpc_mqtt_v2c") {
      ok = ExecuteC2VssGrpcMqttSlice(scenario_, cur_imp, pipeline, rng, 4, seq_counter,
                                     batch_traces, err);
    } else {
      ok = ExecuteDoipUdsSlice(scenario_, cur_imp, pipeline, rng, 2, seq_counter,
                               (cycle == 0) ? output_dir_ : "", batch_traces, err);
    }

    if (!ok) {
      std::lock_guard<std::mutex> lock(mutex_);
      status_ = "error";
      failure_reason_ = err;
      break;
    }

    for (const auto& ts : batch_traces) {
      (void)agg.Record(ts);
    }
    (void)agg.DrainOnce(batch_traces.size() + 16);
    const double elapsed_sec = std::max(
        1e-3, std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start).count());
    agg.SetRunDurationSec(elapsed_sec);
    const auto snap = agg.BuildSnapshot();

    {
      std::lock_guard<std::mutex> lock(mutex_);
      latest_snapshot_ = snap;
      if (all_traces_.size() < 4096) {
        all_traces_.insert(all_traces_.end(), batch_traces.begin(), batch_traces.end());
      }
    }

    if (on_telemetry) {
      on_telemetry(run_id_, "running", snap, cur_imp);
    }

    ++cycle;
    if (max_cycles_ > 0 && cycle >= max_cycles_) {
      break;
    }

    const auto sleep_end =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(interval_ms);
    while (!stop_requested_.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < sleep_end) {
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
  }

  RuntimeImpairmentConfig final_imp;
  anl::profiling::MetricsSnapshot final_snap;
  std::string final_status;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_ == "running") {
      status_ = stop_requested_.load(std::memory_order_acquire) ? "stopped" : "completed";
    }
    FinalizeArtifactsLocked();
    final_imp = impairment_;
    final_snap = latest_snapshot_;
    final_status = status_;
  }

  if (on_telemetry) {
    on_telemetry(run_id_, final_status, final_snap, final_imp);
  }
  finished_.store(true, std::memory_order_release);
}

void ActiveRunSession::FinalizeArtifactsLocked() {
  ExportAllArtifacts(output_dir_, scenario_, latest_snapshot_, all_traces_);
  final_result_.run_id = run_id_;
  final_result_.scenario_id = scenario_.scenario_id;
  final_result_.status = status_;
  final_result_.failure_reason = failure_reason_;
  final_result_.output_dir = output_dir_;
  final_result_.traces_count = all_traces_.size();
  final_result_.snapshot = latest_snapshot_;
  final_result_.artifacts = CollectRunArtifacts(output_dir_);
  final_result_.passed_thresholds =
      (status_ != "error") &&
      (latest_snapshot_.total_latency.p99_us <= scenario_.thresholds.max_p99_us) &&
      (latest_snapshot_.loss_rate <= scenario_.thresholds.max_loss_rate);
}

}  // namespace anl::control
