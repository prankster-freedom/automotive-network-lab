#include "transport/ip_transport.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <vector>

namespace anl::transport {
namespace {

constexpr uint32_t kMaxTcpFrameBytes = 1024U * 1024U;

bool FillSockAddr(const EndpointAddress& addr, sockaddr_in& out) noexcept {
  std::memset(&out, 0, sizeof(out));
  out.sin_family = AF_INET;
  out.sin_port = htons(addr.port);
  return inet_pton(AF_INET, addr.ip.c_str(), &out.sin_addr) == 1;
}

EndpointAddress ExtractSockAddr(const sockaddr_in& addr) {
  char buf[INET_ADDRSTRLEN] = {};
  inet_ntop(AF_INET, &addr.sin_addr, buf, sizeof(buf));
  return EndpointAddress{buf, ntohs(addr.sin_port)};
}

void SetNonBlocking(int fd) noexcept {
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) {
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  }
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

class PosixSocketEndpoint final : public ITransportEndpoint {
 public:
  PosixSocketEndpoint(int fd, IpProtocol proto, EndpointAddress local, EndpointAddress peer,
                      anl::core::IClockStrategy* clock, FaultInjectionQueue* fault_queue)
      : fd_(fd),
        proto_(proto),
        local_(std::move(local)),
        peer_(std::move(peer)),
        clock_(clock),
        fault_queue_(fault_queue) {}

  ~PosixSocketEndpoint() override { Close(); }

  TransportStatus Send(std::span<const std::byte> data, const EndpointAddress& to,
                       anl::core::TraceTimestamps* ts) noexcept override {
    const IoVec vec{data.data(), data.size()};
    return SendGather(std::span<const IoVec>(&vec, 1), to, ts);
  }

  TransportStatus SendGather(std::span<const IoVec> iovs, const EndpointAddress& to,
                             anl::core::TraceTimestamps* ts) noexcept override {
    if (fd_ < 0) return TransportStatus::kClosed;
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
    return (proto_ == IpProtocol::kUdp) ? SendUdpGather(iovs, to) : SendTcpFramed(iovs, total);
  }

  TransportStatus PollReceive(std::span<std::byte> out_buffer,
                              ReceiveMetadata& out_meta) noexcept override {
    if (fd_ < 0) return TransportStatus::kClosed;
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
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
  }

  [[nodiscard]] EndpointAddress LocalAddress() const override { return local_; }
  [[nodiscard]] int RawFd() const noexcept { return fd_; }

 private:
  TransportStatus SendUdpGather(std::span<const IoVec> iovs, const EndpointAddress& to) noexcept {
    sockaddr_in dst{};
    if (!FillSockAddr(to, dst)) return TransportStatus::kInvalidArgument;
    std::vector<struct iovec> sys_iovs;
    sys_iovs.reserve(iovs.size());
    for (const auto& v : iovs) {
      sys_iovs.push_back(iovec{const_cast<std::byte*>(v.data), v.size});
    }
    struct msghdr msg {};
    msg.msg_name = &dst;
    msg.msg_namelen = sizeof(dst);
    msg.msg_iov = sys_iovs.data();
    msg.msg_iovlen = sys_iovs.size();
    const ssize_t rc = sendmsg(fd_, &msg, MSG_NOSIGNAL);
    if (rc < 0) {
      return (errno == EAGAIN || errno == EWOULDBLOCK) ? TransportStatus::kWouldBlock
                                                       : TransportStatus::kError;
    }
    return TransportStatus::kOk;
  }

  TransportStatus SendTcpFramed(std::span<const IoVec> iovs, std::size_t total) noexcept {
    if (total > kMaxTcpFrameBytes) return TransportStatus::kInvalidArgument;
    uint8_t hdr[4]{};
    EncodeU32Le(hdr, static_cast<uint32_t>(total));
    std::vector<iovec> sys_iovs;
    sys_iovs.reserve(iovs.size() + 1);
    sys_iovs.push_back(iovec{hdr, 4});
    for (const auto& v : iovs) {
      sys_iovs.push_back(iovec{const_cast<std::byte*>(v.data), v.size});
    }
    struct msghdr msg {};
    msg.msg_iov = sys_iovs.data();
    msg.msg_iovlen = sys_iovs.size();
    const ssize_t rc = sendmsg(fd_, &msg, MSG_NOSIGNAL);
    if (rc < 0) {
      return (errno == EAGAIN || errno == EWOULDBLOCK) ? TransportStatus::kWouldBlock
                                                       : TransportStatus::kError;
    }
    return TransportStatus::kOk;
  }

  TransportStatus PollUdp(std::span<std::byte> out_buffer, ReceiveMetadata& out_meta) noexcept {
    sockaddr_in src{};
    socklen_t src_len = sizeof(src);
    const ssize_t rc = recvfrom(fd_, out_buffer.data(), out_buffer.size(), 0,
                                reinterpret_cast<sockaddr*>(&src), &src_len);
    if (rc < 0) {
      return (errno == EAGAIN || errno == EWOULDBLOCK) ? TransportStatus::kWouldBlock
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
    const ssize_t peek_rc = recv(fd_, hdr, 4, MSG_PEEK);
    if (peek_rc < 0) {
      return (errno == EAGAIN || errno == EWOULDBLOCK) ? TransportStatus::kWouldBlock
                                                       : TransportStatus::kError;
    }
    if (peek_rc == 0) return TransportStatus::kClosed;
    if (peek_rc < 4) return TransportStatus::kWouldBlock;
    const uint32_t frame_len = DecodeU32Le(hdr);
    if (frame_len > kMaxTcpFrameBytes) return TransportStatus::kError;
    if (frame_len > out_buffer.size()) return TransportStatus::kBufferTooSmall;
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
      const ssize_t rc = recv(fd_, dst + got, bytes - got, 0);
      if (rc > 0) {
        got += static_cast<std::size_t>(rc);
        continue;
      }
      if (rc < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
        continue;
      }
      return false;
    }
    return true;
  }

  int fd_ = -1;
  IpProtocol proto_;
  EndpointAddress local_;
  EndpointAddress peer_;
  anl::core::IClockStrategy* clock_ = nullptr;
  FaultInjectionQueue* fault_queue_ = nullptr;
};

EndpointAddress QueryLocalAddr(int fd) {
  sockaddr_in addr{};
  socklen_t len = sizeof(addr);
  if (getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
    return {};
  }
  return ExtractSockAddr(addr);
}

}  // namespace

std::unique_ptr<ITransportEndpoint> CreateIpTransportEndpoint(const IpEndpointConfig& cfg,
                                                              anl::core::IClockStrategy* clock,
                                                              FaultInjectionQueue* fault_queue) {
  const int type = (cfg.protocol == IpProtocol::kUdp) ? SOCK_DGRAM : SOCK_STREAM;
  const int fd = socket(AF_INET, type, 0);
  if (fd < 0) return nullptr;

  if (cfg.reuse_address) {
    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
  }
  sockaddr_in bind_addr{};
  if (!FillSockAddr(cfg.bind_address, bind_addr) ||
      bind(fd, reinterpret_cast<const sockaddr*>(&bind_addr), sizeof(bind_addr)) != 0) {
    close(fd);
    return nullptr;
  }
  if (cfg.protocol == IpProtocol::kTcp) {
    if (cfg.is_tcp_listener) {
      if (listen(fd, 8) != 0) {
        close(fd);
        return nullptr;
      }
    } else if (cfg.remote_address.port != 0) {
      sockaddr_in remote{};
      if (!FillSockAddr(cfg.remote_address, remote) ||
          connect(fd, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) != 0) {
        close(fd);
        return nullptr;
      }
    }
  }
  SetNonBlocking(fd);
  return std::make_unique<PosixSocketEndpoint>(fd, cfg.protocol, QueryLocalAddr(fd),
                                               cfg.remote_address, clock, fault_queue);
}

std::unique_ptr<ITransportEndpoint> AcceptTcpConnection(ITransportEndpoint& listener,
                                                        anl::core::IClockStrategy* clock,
                                                        FaultInjectionQueue* fault_queue) {
  auto* px_listener = dynamic_cast<PosixSocketEndpoint*>(&listener);
  if (px_listener == nullptr) return nullptr;
  sockaddr_in peer{};
  socklen_t peer_len = sizeof(peer);
  const int client = accept(px_listener->RawFd(), reinterpret_cast<sockaddr*>(&peer), &peer_len);
  if (client < 0) return nullptr;
  SetNonBlocking(client);
  return std::make_unique<PosixSocketEndpoint>(client, IpProtocol::kTcp, QueryLocalAddr(client),
                                               ExtractSockAddr(peer), clock, fault_queue);
}

}  // namespace anl::transport
