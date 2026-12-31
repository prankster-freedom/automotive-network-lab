#include "transport/ip_transport.hpp"

#include <cstring>
#include <vector>

// clang-format off
#include <Windows.h>
#include <WinSock2.h>
#include <WS2tcpip.h>
// clang-format on

namespace anl::transport {
namespace {

constexpr uint32_t kMaxTcpFrameBytes = 1024U * 1024U;

struct WsaLifetime {
  WsaLifetime() noexcept {
    WSADATA wsa{};
    initialized = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
  }
  ~WsaLifetime() {
    if (initialized) {
      WSACleanup();
    }
  }
  bool initialized = false;
};

bool EnsureWsaReady() noexcept {
  static WsaLifetime wsa;
  return wsa.initialized;
}

bool FillSockAddr(const EndpointAddress& addr, sockaddr_in& out) noexcept {
  std::memset(&out, 0, sizeof(out));
  out.sin_family = AF_INET;
  out.sin_port = htons(addr.port);
  return inet_pton(AF_INET, addr.ip.c_str(), &out.sin_addr) == 1;
}

EndpointAddress ExtractSockAddr(const sockaddr_in& addr) {
  char buf[INET_ADDRSTRLEN] = {};
  inet_ntop(AF_INET, const_cast<in_addr*>(&addr.sin_addr), buf, sizeof(buf));
  return EndpointAddress{buf, ntohs(addr.sin_port)};
}

void SetNonBlocking(SOCKET sock) noexcept {
  u_long mode = 1;
  ioctlsocket(sock, FIONBIO, &mode);
}

void EncodeU32Le(uint8_t out[4], uint32_t val) noexcept {
  out[0] = static_cast<uint8_t>(val & 0xFFU);
  out[1] = static_cast<uint8_t>((val >> 8U) & 0xFFU);
  out[2] = static_cast<uint8_t>((val >> 16U) & 0xFFU);
  out[3] = static_cast<uint8_t>((val >> 24U) & 0xFFU);
}

uint32_t DecodeU32Le(const uint8_t in[4]) noexcept {
  return static_cast<uint32_t>(in[0]) | (static_cast<uint32_t>(in[1]) << 8U) |
         (static_cast<uint32_t>(in[2]) << 16U) | (static_cast<uint32_t>(in[3]) << 24U);
}

class WinSockEndpoint final : public ITransportEndpoint {
 public:
  WinSockEndpoint(SOCKET sock, IpProtocol proto, EndpointAddress local, EndpointAddress peer,
                  anl::core::IClockStrategy* clock, FaultInjectionQueue* fault_queue)
      : sock_(sock),
        proto_(proto),
        local_(std::move(local)),
        peer_(std::move(peer)),
        clock_(clock),
        fault_queue_(fault_queue) {}

  ~WinSockEndpoint() override { Close(); }

  TransportStatus Send(std::span<const std::byte> data, const EndpointAddress& to,
                       anl::core::TraceTimestamps* ts) noexcept override {
    const IoVec vec{data.data(), data.size()};
    return SendGather(std::span<const IoVec>(&vec, 1), to, ts);
  }

  TransportStatus SendGather(std::span<const IoVec> iovs, const EndpointAddress& to,
                             anl::core::TraceTimestamps* ts) noexcept override {
    if (sock_ == INVALID_SOCKET) return TransportStatus::kClosed;
    std::size_t total = 0;
    for (const auto& v : iovs) {
      total += v.size;
    }
    const uint64_t now_ns = (clock_ != nullptr) ? clock_->NowNs() : 0;
    if (ts != nullptr) {
      if (ts->t0_proto_tx_ns == 0) ts->t0_proto_tx_ns = now_ns;
      ts->payload_bytes = static_cast<uint32_t>(total);
      ts->wire_bytes = static_cast<uint32_t>(total + (proto_ == IpProtocol::kUdp ? 28U : 44U));
    }
    if (fault_queue_ != nullptr) {
      const auto decision = fault_queue_->Evaluate(now_ns, total);
      if (decision.dropped) {
        if (ts != nullptr) ts->dropped = true;
        return TransportStatus::kDroppedByFault;
      }
      if (ts != nullptr) ts->sim_accumulated_delay_ns += decision.added_delay_ns;
    }
    if (proto_ == IpProtocol::kUdp) {
      return SendUdpGather(iovs, to);
    }
    return SendTcpFramed(iovs, total);
  }

  TransportStatus PollReceive(std::span<std::byte> out_buffer,
                              ReceiveMetadata& out_meta) noexcept override {
    if (sock_ == INVALID_SOCKET) return TransportStatus::kClosed;
    const TransportStatus st = (proto_ == IpProtocol::kUdp) ? PollUdp(out_buffer, out_meta)
                                                            : PollTcp(out_buffer, out_meta);
    if (st == TransportStatus::kOk && clock_ != nullptr) {
      const uint64_t rx_ns = clock_->NowNs();
      out_meta.timestamps.t1_bus_rx_ns = rx_ns;
      out_meta.timestamps.FillRemainingFrom(rx_ns);
    }
    return st;
  }

  void Close() noexcept override {
    if (sock_ != INVALID_SOCKET) {
      closesocket(sock_);
      sock_ = INVALID_SOCKET;
    }
  }

  [[nodiscard]] EndpointAddress LocalAddress() const override { return local_; }
  [[nodiscard]] SOCKET RawSocket() const noexcept { return sock_; }

 private:
  TransportStatus SendUdpGather(std::span<const IoVec> iovs, const EndpointAddress& to) noexcept {
    sockaddr_in dst{};
    if (!FillSockAddr(to, dst)) return TransportStatus::kInvalidArgument;
    std::vector<WSABUF> bufs;
    bufs.reserve(iovs.size());
    for (const auto& v : iovs) {
      WSABUF wb{};
      wb.buf = const_cast<CHAR*>(reinterpret_cast<const CHAR*>(v.data));
      wb.len = static_cast<ULONG>(v.size);
      bufs.push_back(wb);
    }
    DWORD sent = 0;
    const int rc =
        WSASendTo(sock_, bufs.data(), static_cast<DWORD>(bufs.size()), &sent, 0,
                  reinterpret_cast<const sockaddr*>(&dst), sizeof(dst), nullptr, nullptr);
    if (rc == SOCKET_ERROR) {
      return (WSAGetLastError() == WSAEWOULDBLOCK) ? TransportStatus::kWouldBlock
                                                   : TransportStatus::kError;
    }
    return TransportStatus::kOk;
  }

  TransportStatus SendTcpFramed(std::span<const IoVec> iovs, std::size_t total) noexcept {
    if (total > kMaxTcpFrameBytes) return TransportStatus::kInvalidArgument;
    uint8_t hdr[4]{};
    EncodeU32Le(hdr, static_cast<uint32_t>(total));
    std::vector<WSABUF> bufs;
    bufs.reserve(iovs.size() + 1);
    bufs.push_back(WSABUF{4, reinterpret_cast<CHAR*>(hdr)});
    for (const auto& v : iovs) {
      bufs.push_back(WSABUF{static_cast<ULONG>(v.size),
                            const_cast<CHAR*>(reinterpret_cast<const CHAR*>(v.data))});
    }
    DWORD sent = 0;
    const int rc =
        WSASend(sock_, bufs.data(), static_cast<DWORD>(bufs.size()), &sent, 0, nullptr, nullptr);
    if (rc == SOCKET_ERROR) {
      return (WSAGetLastError() == WSAEWOULDBLOCK) ? TransportStatus::kWouldBlock
                                                   : TransportStatus::kError;
    }
    return TransportStatus::kOk;
  }

  TransportStatus PollUdp(std::span<std::byte> out_buffer, ReceiveMetadata& out_meta) noexcept {
    sockaddr_in src{};
    int src_len = sizeof(src);
    const int rc = recvfrom(sock_, reinterpret_cast<char*>(out_buffer.data()),
                            static_cast<int>(out_buffer.size()), 0,
                            reinterpret_cast<sockaddr*>(&src), &src_len);
    if (rc == SOCKET_ERROR) {
      return (WSAGetLastError() == WSAEWOULDBLOCK) ? TransportStatus::kWouldBlock
                                                   : TransportStatus::kError;
    }
    out_meta.from = ExtractSockAddr(src);
    out_meta.bytes_received = static_cast<std::size_t>(rc);
    out_meta.timestamps.payload_bytes = static_cast<uint32_t>(rc);
    out_meta.timestamps.wire_bytes = static_cast<uint32_t>(rc + 28);
    return TransportStatus::kOk;
  }

  TransportStatus PollTcp(std::span<std::byte> out_buffer, ReceiveMetadata& out_meta) noexcept {
    uint8_t hdr[4]{};
    const int peek_rc = recv(sock_, reinterpret_cast<char*>(hdr), 4, MSG_PEEK);
    if (peek_rc == SOCKET_ERROR) {
      return (WSAGetLastError() == WSAEWOULDBLOCK) ? TransportStatus::kWouldBlock
                                                   : TransportStatus::kError;
    }
    if (peek_rc == 0) return TransportStatus::kClosed;
    if (peek_rc < 4) return TransportStatus::kWouldBlock;
    const uint32_t frame_len = DecodeU32Le(hdr);
    if (frame_len > kMaxTcpFrameBytes) return TransportStatus::kError;
    if (frame_len > out_buffer.size()) return TransportStatus::kBufferTooSmall;
    // ヘッダ消費＋本体読み取り
    if (!RecvExact(hdr, 4)) return TransportStatus::kError;
    if (!RecvExact(reinterpret_cast<uint8_t*>(out_buffer.data()), frame_len)) {
      return TransportStatus::kError;
    }
    out_meta.from = peer_;
    out_meta.bytes_received = frame_len;
    out_meta.timestamps.payload_bytes = frame_len;
    out_meta.timestamps.wire_bytes = frame_len + 44U;
    return TransportStatus::kOk;
  }

  bool RecvExact(uint8_t* dst, std::size_t bytes) noexcept {
    std::size_t got = 0;
    while (got < bytes) {
      const int rc =
          recv(sock_, reinterpret_cast<char*>(dst + got), static_cast<int>(bytes - got), 0);
      if (rc > 0) {
        got += static_cast<std::size_t>(rc);
        continue;
      }
      if (rc == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
        continue;
      }
      return false;
    }
    return true;
  }

  SOCKET sock_ = INVALID_SOCKET;
  IpProtocol proto_;
  EndpointAddress local_;
  EndpointAddress peer_;
  anl::core::IClockStrategy* clock_ = nullptr;
  FaultInjectionQueue* fault_queue_ = nullptr;
};

EndpointAddress QueryLocalAddr(SOCKET sock) {
  sockaddr_in addr{};
  int len = sizeof(addr);
  if (getsockname(sock, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
    return {};
  }
  return ExtractSockAddr(addr);
}

}  // namespace

std::unique_ptr<ITransportEndpoint> CreateIpTransportEndpoint(const IpEndpointConfig& cfg,
                                                              anl::core::IClockStrategy* clock,
                                                              FaultInjectionQueue* fault_queue) {
  if (!EnsureWsaReady()) return nullptr;
  const int type = (cfg.protocol == IpProtocol::kUdp) ? SOCK_DGRAM : SOCK_STREAM;
  const int ip_proto = (cfg.protocol == IpProtocol::kUdp) ? IPPROTO_UDP : IPPROTO_TCP;
  SOCKET sock = socket(AF_INET, type, ip_proto);
  if (sock == INVALID_SOCKET) return nullptr;

  if (cfg.reuse_address) {
    BOOL reuse = TRUE;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse),
               sizeof(reuse));
  }
  sockaddr_in bind_addr{};
  if (!FillSockAddr(cfg.bind_address, bind_addr) ||
      bind(sock, reinterpret_cast<const sockaddr*>(&bind_addr), sizeof(bind_addr)) != 0) {
    closesocket(sock);
    return nullptr;
  }
  if (cfg.protocol == IpProtocol::kTcp) {
    if (cfg.is_tcp_listener) {
      if (listen(sock, 8) != 0) {
        closesocket(sock);
        return nullptr;
      }
    } else if (cfg.remote_address.port != 0) {
      sockaddr_in remote{};
      if (!FillSockAddr(cfg.remote_address, remote) ||
          connect(sock, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) != 0) {
        closesocket(sock);
        return nullptr;
      }
    }
  }
  SetNonBlocking(sock);
  return std::make_unique<WinSockEndpoint>(sock, cfg.protocol, QueryLocalAddr(sock),
                                           cfg.remote_address, clock, fault_queue);
}

std::unique_ptr<ITransportEndpoint> AcceptTcpConnection(ITransportEndpoint& listener,
                                                        anl::core::IClockStrategy* clock,
                                                        FaultInjectionQueue* fault_queue) {
  auto* ws_listener = dynamic_cast<WinSockEndpoint*>(&listener);
  if (ws_listener == nullptr) return nullptr;
  sockaddr_in peer{};
  int peer_len = sizeof(peer);
  SOCKET client = accept(ws_listener->RawSocket(), reinterpret_cast<sockaddr*>(&peer), &peer_len);
  if (client == INVALID_SOCKET) return nullptr;
  SetNonBlocking(client);
  return std::make_unique<WinSockEndpoint>(client, IpProtocol::kTcp, QueryLocalAddr(client),
                                           ExtractSockAddr(peer), clock, fault_queue);
}

}  // namespace anl::transport
