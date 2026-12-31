#include "adapters/soa_diag_xcp/xcplite_adapter.hpp"

#include <xcplib.h>

#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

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

std::mutex g_xcplite_singleton_mutex;
bool g_xcplite_initialized = false;
tXcpEventId g_anl_daq_event = XCP_UNDEFINED_EVENT_ID;

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

bool SendXcpUdpCommand(
#ifdef _WIN32
    SOCKET sock,
#else
    int sock,
#endif
    const sockaddr_in& dest, uint16_t ctr, const std::vector<uint8_t>& cto,
    std::vector<uint8_t>& out_resp, uint64_t& out_tx_ns, uint64_t& out_rx_ns) {
  std::vector<uint8_t> pkt(4 + cto.size());
  const uint16_t len = static_cast<uint16_t>(cto.size());
  pkt[0] = static_cast<uint8_t>(len & 0xFF);
  pkt[1] = static_cast<uint8_t>((len >> 8) & 0xFF);
  pkt[2] = static_cast<uint8_t>(ctr & 0xFF);
  pkt[3] = static_cast<uint8_t>((ctr >> 8) & 0xFF);
  std::memcpy(pkt.data() + 4, cto.data(), cto.size());

  out_tx_ns = SteadyNowNs();
  const auto sent =
      ::sendto(sock, reinterpret_cast<const char*>(pkt.data()), static_cast<int>(pkt.size()), 0,
               reinterpret_cast<const sockaddr*>(&dest), sizeof(dest));
  if (sent <= 0) {
    return false;
  }

  uint8_t rxbuf[512] = {};
  sockaddr_in from{};
#ifdef _WIN32
  int from_len = sizeof(from);
#else
  socklen_t from_len = sizeof(from);
#endif
  const auto n = ::recvfrom(sock, reinterpret_cast<char*>(rxbuf), sizeof(rxbuf), 0,
                            reinterpret_cast<sockaddr*>(&from), &from_len);
  out_rx_ns = SteadyNowNs();
  if (n < 5) {
    return false;
  }
  out_resp.assign(rxbuf + 4, rxbuf + n);
  return true;
}

}  // namespace

bool XcpliteAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool XcpliteAdapter::Start() {
  started_ = true;
  return true;
}

void XcpliteAdapter::Stop() { started_ = false; }

bool XcpliteAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "XcpliteAdapter が未起動です";
    return false;
  }
  if (on_receive_) {
    on_receive_(env);
  }
  return true;
}

void XcpliteAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities XcpliteAdapter::GetCapabilities() const {
  return {"xcp_eth", false, false, false, false, true, 1472};
}

XcpUdpExchangeResult XcpliteAdapter::RunUdpConnectAndDaq(const XcpUdpRunConfig& run_cfg) {
  XcpUdpExchangeResult res;
  std::lock_guard<std::mutex> lock(g_xcplite_singleton_mutex);

  if (!g_xcplite_initialized) {
    XcpSetLogLevel(0);
    if (!XcpInit("anl_xcp_slave", "V2.5.0", XCP_MODE_LOCAL)) {
      res.error = "XcpInit に失敗しました";
      return res;
    }
    g_anl_daq_event = XcpCreateEvent("anl_daq_1khz", 1'000'000U, 1U);
    g_xcplite_initialized = true;
  }

  const uint8_t bind_addr[4] = {127, 0, 0, 1};
  if (XcpEthServerStatus()) {
    (void)XcpEthServerShutdown();
  }
  if (!XcpEthServerInit(bind_addr, run_cfg.server_port, false, 32 * 1024)) {
    res.error = "XcpEthServerInit に失敗しました";
    return res;
  }
  res.server_started = true;
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

#ifdef _WIN32
  WSADATA wsa{};
  (void)::WSAStartup(MAKEWORD(2, 2), &wsa);
  SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock == INVALID_SOCKET) {
    (void)XcpEthServerShutdown();
    res.error = "XCP UDP クライアントソケット生成失敗";
    return res;
  }
  DWORD tv = run_cfg.timeout_ms;
  (void)::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
  int sock = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0) {
    (void)XcpEthServerShutdown();
    res.error = "XCP UDP クライアントソケット生成失敗";
    return res;
  }
  timeval tv{};
  tv.tv_sec = static_cast<long>(run_cfg.timeout_ms / 1000);
  tv.tv_usec = static_cast<long>((run_cfg.timeout_ms % 1000) * 1000);
  (void)::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

  sockaddr_in dest{};
  dest.sin_family = AF_INET;
  dest.sin_port = htons(run_cfg.server_port);
  dest.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  uint16_t ctr = 0;
  uint64_t tx_ns = 0;
  uint64_t rx_ns = 0;
  std::vector<uint8_t> resp;

  // 1. XCP CONNECT (0xFF 0x00)
  if (SendXcpUdpCommand(sock, dest, ctr++, {0xFF, 0x00}, resp, tx_ns, rx_ns) && !resp.empty() &&
      resp[0] == 0xFF) {
    res.connect_ack = true;
    anl::core::TraceTimestamps ts{};
    ts.trace_id = 1;
    ts.msg_seq_id = 1;
    ts.payload_bytes = static_cast<uint32_t>(resp.size());
    ts.wire_bytes = static_cast<uint32_t>(resp.size() + 32);
    ts.t0_proto_tx_ns = tx_ns;
    ts.t1_bus_rx_ns = std::max(tx_ns, rx_ns);
    ts.FillRemainingFrom(ts.t0_proto_tx_ns);
    res.traces.push_back(ts);
  }

  // 2. XCP GET_STATUS (0xFD)
  if (res.connect_ack && SendXcpUdpCommand(sock, dest, ctr++, {0xFD}, resp, tx_ns, rx_ns) &&
      !resp.empty() && resp[0] == 0xFF) {
    res.status_ack = true;
    anl::core::TraceTimestamps ts{};
    ts.trace_id = 2;
    ts.msg_seq_id = 2;
    ts.payload_bytes = static_cast<uint32_t>(resp.size());
    ts.wire_bytes = static_cast<uint32_t>(resp.size() + 32);
    ts.t0_proto_tx_ns = tx_ns;
    ts.t1_bus_rx_ns = std::max(tx_ns, rx_ns);
    ts.FillRemainingFrom(ts.t0_proto_tx_ns);
    res.traces.push_back(ts);
  }

  // 3. DAQ イベント発火計測
  if (res.connect_ack && g_anl_daq_event != XCP_UNDEFINED_EVENT_ID) {
    for (uint32_t i = 0; i < run_cfg.daq_event_count; ++i) {
      const uint64_t t0 = SteadyNowNs();
      XcpEvent(g_anl_daq_event);
      const uint64_t t1 = SteadyNowNs();
      ++res.daq_triggered_count;
      anl::core::TraceTimestamps ts{};
      ts.trace_id = 10 + i;
      ts.msg_seq_id = 10 + i;
      ts.payload_bytes = 64;
      ts.wire_bytes = 96;
      ts.t0_proto_tx_ns = t0;
      ts.t1_bus_rx_ns = std::max(t0, t1);
      ts.FillRemainingFrom(ts.t0_proto_tx_ns);
      res.traces.push_back(ts);
    }
  }

  // 4. XCP DISCONNECT (0xFE)
  if (res.connect_ack && SendXcpUdpCommand(sock, dest, ctr++, {0xFE}, resp, tx_ns, rx_ns) &&
      !resp.empty() && resp[0] == 0xFF) {
    res.disconnect_ack = true;
  }

#ifdef _WIN32
  ::closesocket(sock);
#else
  ::close(sock);
#endif
  (void)XcpEthServerShutdown();
  return res;
}

}  // namespace anl::adapters::soa_diag_xcp
