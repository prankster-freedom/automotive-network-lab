#include "adapters/someip_avtp/vsomeip_adapter.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

#include "adapters/someip_avtp/open1722_udp_adapter.hpp"

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4251 4275)
#endif
#include <vsomeip/vsomeip.hpp>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace anl::adapters::someip_avtp {

namespace {

inline std::string ToHex16(uint16_t v) {
  std::ostringstream oss;
  oss << "0x" << std::hex << std::setw(4) << std::setfill('0') << v;
  return oss.str();
}

inline void SetEnvVar(const char* key, const std::string& value) {
#if defined(_WIN32)
  _putenv_s(key, value.c_str());
#else
  setenv(key, value.c_str(), 1);
#endif
}

inline uint64_t SteadyNowNs() noexcept {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

inline bool WriteTextFile(const std::string& path, const std::string& text) {
  std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
  if (!ofs.is_open()) {
    return false;
  }
  ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
  return ofs.good();
}

}  // namespace

std::string BuildVsomeipJsonConfig(const VsomeipRunConfig& cfg) {
  const uint16_t seg_len =
      static_cast<uint16_t>(cfg.tp_max_segment_length - (cfg.tp_max_segment_length % 16));
  const std::string svc_hex = ToHex16(cfg.service_id);
  const std::string inst_hex = ToHex16(cfg.instance_id);
  const std::string mth_hex = ToHex16(cfg.method_id);

  const uint16_t app_offset = static_cast<uint16_t>(cfg.service_port % 200U);
  const std::string svc_app_id = ToHex16(static_cast<uint16_t>(0x1100U + app_offset));
  const std::string cli_app_id = ToHex16(static_cast<uint16_t>(0x1200U + app_offset));

  std::ostringstream oss;
  oss << "{\n";
  oss << "  \"unicast\": \"" << cfg.unicast_ip << "\",\n";
  oss << "  \"logging\": {\n";
  oss << "    \"level\": \"warning\",\n";
  oss << "    \"console\": \"false\"\n";
  oss << "  },\n";
  oss << "  \"applications\": [\n";
  oss << "    { \"name\": \"" << cfg.app_name << "_svc\", \"id\": \"" << svc_app_id << "\" },\n";
  oss << "    { \"name\": \"" << cfg.app_name << "_cli\", \"id\": \"" << cli_app_id << "\" }\n";
  oss << "  ],\n";
  oss << "  \"services\": [\n";
  oss << "    {\n";
  oss << "      \"service\": \"" << svc_hex << "\",\n";
  oss << "      \"instance\": \"" << inst_hex << "\",\n";
  if (cfg.transport_mode == SomeipTransportMode::kTcp) {
    oss << "      \"reliable\": { \"port\": \"" << cfg.service_port
        << "\", \"enable-magic-cookies\": \"false\" }\n";
  } else {
    oss << "      \"unreliable\": \"" << cfg.service_port << "\"";
    if (cfg.transport_mode == SomeipTransportMode::kUdpTp) {
      oss << ",\n";
      oss << "      \"someip-tp\": {\n";
      oss << "        \"client-to-service\": [ { \"method\": \"" << mth_hex
          << "\", \"max-segment-length\": \"" << seg_len << "\", \"separation-time\": \"0\" } ],\n";
      oss << "        \"service-to-client\": [ { \"method\": \"" << mth_hex
          << "\", \"max-segment-length\": \"" << seg_len << "\", \"separation-time\": \"0\" } ]\n";
      oss << "      }\n";
    } else {
      oss << "\n";
    }
  }
  oss << "    }\n";
  oss << "  ],\n";
  oss << "  \"max-payload-size-unreliable\": \"" << cfg.max_payload_unreliable << "\",\n";
  oss << "  \"max-payload-size-reliable\": \"65536\",\n";
  oss << "  \"routing\": \"" << cfg.app_name << "_svc\",\n";
  oss << "  \"service-discovery\": {\n";
  oss << "    \"enable\": \"false\"\n";
  oss << "  }\n";
  oss << "}\n";
  return oss.str();
}

VsomeipAdapter::~VsomeipAdapter() { Stop(); }

bool VsomeipAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool VsomeipAdapter::Start() {
  started_ = true;
  last_error_.clear();
  return true;
}

void VsomeipAdapter::Stop() { started_ = false; }

bool VsomeipAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "VsomeipAdapter が未起動です";
    return false;
  }
  if (on_receive_) {
    on_receive_(env);
  }
  return true;
}

void VsomeipAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities VsomeipAdapter::GetCapabilities() const {
  anl::gateway::AdapterCapabilities caps;
  caps.protocol_id = "someip";
  caps.supports_can_frames = false;
  caps.supports_multiframe_tp = true;
  caps.supports_reliable_transport = true;
  caps.supports_service_discovery = true;
  caps.supports_fault_scenarios = true;
  caps.max_payload_bytes = 65536;
  return caps;
}

VsomeipExchangeResult VsomeipAdapter::RunLoopbackExchange(const VsomeipRunConfig& run_cfg,
                                                          const std::string& work_dir,
                                                          bool start_service) {
  VsomeipExchangeResult res;
  std::filesystem::create_directories(work_dir);
  const std::string cfg_path = work_dir + "/vsomeip_config.json";
  if (!WriteTextFile(cfg_path, BuildVsomeipJsonConfig(run_cfg))) {
    res.error = "vsomeip 設定 JSON の書き出しに失敗しました: " + cfg_path;
    return res;
  }

  SetEnvVar("VSOMEIP_CONFIGURATION", cfg_path);
  auto runtime = vsomeip::runtime::get();
  if (!runtime) {
    res.error = "vsomeip::runtime::get() が null を返しました";
    return res;
  }

  const bool reliable = (run_cfg.transport_mode == SomeipTransportMode::kTcp);
  std::shared_ptr<vsomeip::application> svc_app;
  std::thread svc_thread;
  std::atomic<uint64_t> last_svc_rx_ns{0};

  if (start_service) {
    svc_app = runtime->create_application(run_cfg.app_name + "_svc", cfg_path);
    if (!svc_app || !svc_app->init()) {
      res.error = "vsomeip service application の初期化に失敗しました";
      return res;
    }
    svc_app->register_message_handler(run_cfg.service_id, run_cfg.instance_id, run_cfg.method_id,
                                      [&](const std::shared_ptr<vsomeip::message>& req) {
                                        last_svc_rx_ns.store(SteadyNowNs(),
                                                             std::memory_order_release);
                                        auto resp = runtime->create_response(req);
                                        resp->set_payload(req->get_payload());
                                        svc_app->send(resp);
                                      });
    svc_app->offer_service(run_cfg.service_id, run_cfg.instance_id);
    svc_thread = std::thread([svc_app] { svc_app->start(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
  }

  auto cli_app = runtime->create_application(run_cfg.app_name + "_cli", cfg_path);
  if (!cli_app || !cli_app->init()) {
    res.error = "vsomeip client application の初期化に失敗しました";
    if (svc_app) svc_app->stop();
    if (svc_thread.joinable()) svc_thread.join();
    return res;
  }

  std::mutex mtx;
  std::condition_variable cv;
  bool avail = false;
  uint32_t rx_count = 0;
  bool all_matched = true;
  uint64_t current_t0_ns = 0;
  std::vector<vsomeip::byte_t> tx_data(run_cfg.payload_bytes);
  for (std::size_t i = 0; i < tx_data.size(); ++i) {
    tx_data[i] = static_cast<vsomeip::byte_t>((i * 31U + 7U) & 0xFFU);
  }

  cli_app->register_availability_handler(
      run_cfg.service_id, run_cfg.instance_id,
      [&](vsomeip::service_t, vsomeip::instance_t, bool is_available) {
        std::lock_guard<std::mutex> lock(mtx);
        avail = is_available;
        cv.notify_all();
      });

  cli_app->register_message_handler(
      run_cfg.service_id, run_cfg.instance_id, run_cfg.method_id,
      [&](const std::shared_ptr<vsomeip::message>& msg) {
        const uint64_t t5_ns = SteadyNowNs();
        auto pl = msg->get_payload();
        bool match = (pl && pl->get_length() == tx_data.size());
        if (match) {
          for (std::size_t i = 0; i < tx_data.size(); ++i) {
            if (pl->get_data()[i] != tx_data[i]) {
              match = false;
              break;
            }
          }
        }
        std::lock_guard<std::mutex> lock(mtx);
        if (!match) all_matched = false;
        anl::core::TraceTimestamps ts;
        ts.trace_id = rx_count + 1;
        ts.payload_bytes = static_cast<uint32_t>(tx_data.size());
        ts.wire_bytes = static_cast<uint32_t>(tx_data.size() + 16);
        ts.t0_proto_tx_ns = current_t0_ns;
        const uint64_t svc_ns = last_svc_rx_ns.load(std::memory_order_acquire);
        ts.t1_bus_rx_ns = (svc_ns >= current_t0_ns) ? svc_ns : current_t0_ns;
        ts.t2_hal_ingress_ns = ts.t1_bus_rx_ns;
        ts.t3_ipc_ready_ns = ts.t1_bus_rx_ns;
        ts.t4_ipc_delivered_ns = (t5_ns >= ts.t3_ipc_ready_ns) ? t5_ns : ts.t3_ipc_ready_ns;
        ts.t5_app_callback_ns = ts.t4_ipc_delivered_ns;
        res.traces.push_back(ts);
        ++rx_count;
        cv.notify_all();
      });

  cli_app->request_service(run_cfg.service_id, run_cfg.instance_id);
  std::thread cli_thread([cli_app] { cli_app->start(); });

  const auto deadline = std::chrono::milliseconds(run_cfg.timeout_ms);
  {
    std::unique_lock<std::mutex> lock(mtx);
    res.service_available = cv.wait_for(lock, deadline, [&] { return avail; });
  }

  if (res.service_available) {
    for (uint32_t i = 0; i < run_cfg.message_count; ++i) {
      auto req = runtime->create_request(reliable);
      req->set_service(run_cfg.service_id);
      req->set_instance(run_cfg.instance_id);
      req->set_method(run_cfg.method_id);
      auto payload = runtime->create_payload();
      payload->set_data(tx_data);
      req->set_payload(payload);
      {
        std::lock_guard<std::mutex> lock(mtx);
        current_t0_ns = SteadyNowNs();
      }
      cli_app->send(req);
      ++res.sent_count;
      std::unique_lock<std::mutex> lock(mtx);
      if (!cv.wait_for(lock, deadline, [&] { return rx_count >= i + 1; })) {
        res.timed_out = true;
        break;
      }
    }
  } else {
    res.timed_out = true;
  }

  {
    std::lock_guard<std::mutex> lock(mtx);
    res.received_count = rx_count;
    res.payload_matched = (rx_count == run_cfg.message_count && all_matched);
  }

  cli_app->stop();
  if (cli_thread.joinable()) cli_thread.join();
  runtime->remove_application(cli_app->get_name());
  if (svc_app) {
    svc_app->stop_offer_service(run_cfg.service_id, run_cfg.instance_id);
    svc_app->stop();
  }
  if (svc_thread.joinable()) svc_thread.join();
  if (svc_app) {
    runtime->remove_application(svc_app->get_name());
  }
  return res;
}

void RegisterSomeipAvtpAdapters(anl::gateway::ProtocolAdapterRegistry& registry) {
  (void)registry.Register("avtp_1722", [] { return std::make_unique<Open1722UdpAdapter>(); });
  (void)registry.Register("someip", [] { return std::make_unique<VsomeipAdapter>(); });
  (void)registry.Register("someip_avtp", [] { return std::make_unique<VsomeipAdapter>(); });
}

}  // namespace anl::adapters::someip_avtp
