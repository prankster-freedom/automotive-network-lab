#include "adapters/soa_diag_xcp/zenoh_adapter.hpp"

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <zenoh.hxx>

#include "adapters/soa_diag_xcp/sovd_uds_bridge.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace anl::adapters::soa_diag_xcp {
namespace {

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

uint16_t PickFreeTcpPort() {
#ifdef _WIN32
  WSADATA wsa{};
  (void)::WSAStartup(MAKEWORD(2, 2), &wsa);
  SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) return 0;
#else
  int s = ::socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return 0;
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = 0;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  uint16_t port = 0;
  if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
    sockaddr_in bound{};
#ifdef _WIN32
    int len = sizeof(bound);
#else
    socklen_t len = sizeof(bound);
#endif
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &len) == 0) {
      port = ntohs(bound.sin_port);
    }
  }
#ifdef _WIN32
  ::closesocket(s);
#else
  ::close(s);
#endif
  return port;
}

}  // namespace

bool ZenohAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool ZenohAdapter::Start() {
  started_ = true;
  return true;
}

void ZenohAdapter::Stop() { started_ = false; }

bool ZenohAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "ZenohAdapter が未起動です";
    return false;
  }
  if (on_receive_) {
    on_receive_(env);
  }
  return true;
}

void ZenohAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities ZenohAdapter::GetCapabilities() const {
  return {"zenoh", false, true, true, true, true, 65536};
}

ZenohExchangeResult ZenohAdapter::RunPeerLoopbackExchange(const ZenohRunConfig& run_cfg) {
  ZenohExchangeResult res;
  try {
    const uint16_t port = (run_cfg.peer_tcp_port != 0) ? run_cfg.peer_tcp_port : PickFreeTcpPort();
    if (port == 0) {
      res.error = "Zenoh Peer 用の空き TCP ポート確保に失敗しました";
      return res;
    }

    const std::string sub_json =
        R"({"mode":"peer","scouting":{"multicast":{"enabled":false}},"listen":{"endpoints":["tcp/127.0.0.1:)" +
        std::to_string(port) + R"("]}})";
    const std::string pub_json =
        R"({"mode":"peer","scouting":{"multicast":{"enabled":false}},"connect":{"endpoints":["tcp/127.0.0.1:)" +
        std::to_string(port) + R"("]}})";

    auto sub_cfg = zenoh::Config::from_str(sub_json);
    auto pub_cfg = zenoh::Config::from_str(pub_json);

    auto sub_session = zenoh::Session::open(std::move(sub_cfg));
    auto pub_session = zenoh::Session::open(std::move(pub_cfg));

    AdasisHorizonMessage adasis_msg;
    adasis_msg.path_id = 7;
    adasis_msg.offset_cm = 4200;
    adasis_msg.curvature_inv_m_e6 = 1200;
    adasis_msg.speed_limit_kph = 100;
    const std::vector<uint8_t> body = EncodeAdasisHorizon(adasis_msg, run_cfg.payload_bytes);

    std::mutex mtx;
    std::condition_variable cv;
    bool all_matched = true;
    std::vector<anl::core::TraceTimestamps> rx_traces;

    auto subscriber = sub_session.declare_subscriber(
        zenoh::KeyExpr(run_cfg.key_expr),
        [&](const zenoh::Sample& sample) {
          const uint64_t rx_ns = SteadyNowNs();
          const std::vector<uint8_t> raw = sample.get_payload().as_vector();
          if (raw.size() < 16U) {
            return;
          }
          uint64_t seq = 0;
          uint64_t tx_ns = 0;
          std::memcpy(&seq, raw.data(), 8);
          std::memcpy(&tx_ns, raw.data() + 8, 8);
          const bool ok_body = (raw.size() == 16U + body.size()) &&
                               (std::memcmp(raw.data() + 16, body.data(), body.size()) == 0);

          anl::core::TraceTimestamps ts{};
          ts.trace_id = seq;
          ts.msg_seq_id = seq;
          ts.payload_bytes = static_cast<uint32_t>(body.size());
          ts.wire_bytes = static_cast<uint32_t>(raw.size() + 24U);
          ts.t0_proto_tx_ns = tx_ns;
          ts.t1_bus_rx_ns = std::max(tx_ns, rx_ns);
          ts.FillRemainingFrom(ts.t0_proto_tx_ns);

          std::lock_guard<std::mutex> lock(mtx);
          if (!ok_body) all_matched = false;
          rx_traces.push_back(ts);
          if (rx_traces.size() >= run_cfg.message_count) {
            cv.notify_all();
          }
        },
        zenoh::closures::none);

    auto publisher = pub_session.declare_publisher(zenoh::KeyExpr(run_cfg.key_expr));

    // Peer 間の Subscriber 宣言伝播を短時間待機
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    res.connected = true;

    std::vector<uint8_t> frame(16U + body.size());
    std::memcpy(frame.data() + 16, body.data(), body.size());
    for (uint32_t i = 0; i < run_cfg.message_count; ++i) {
      const uint64_t seq = i + 1;
      const uint64_t tx_ns = SteadyNowNs();
      std::memcpy(frame.data(), &seq, 8);
      std::memcpy(frame.data() + 8, &tx_ns, 8);
      publisher.put(zenoh::Bytes(frame));
      ++res.sent_count;
    }

    {
      std::unique_lock<std::mutex> lock(mtx);
      const bool done = cv.wait_for(lock, std::chrono::milliseconds(run_cfg.timeout_ms),
                                    [&]() { return rx_traces.size() >= run_cfg.message_count; });
      res.timed_out = !done;
      res.traces = std::move(rx_traces);
      res.received_count = static_cast<uint32_t>(res.traces.size());
      res.payload_matched = (res.received_count > 0) && all_matched;
    }
    (void)subscriber;
  } catch (const zenoh::ZException& ex) {
    res.error = std::string("Zenoh 例外: ") + ex.what();
  } catch (const std::exception& ex) {
    res.error = std::string("Zenoh 標準例外: ") + ex.what();
  }
  return res;
}

}  // namespace anl::adapters::soa_diag_xcp
