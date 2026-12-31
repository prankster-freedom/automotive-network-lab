#pragma once

#include <cstdint>
#include <memory>

#include "core/clock_strategy.hpp"
#include "transport/fault_injection_queue.hpp"
#include "transport/transport_endpoint.hpp"

namespace anl::transport {

enum class IpProtocol : uint8_t {
  kUdp = 0,
  kTcp = 1,
};

struct IpEndpointConfig {
  IpProtocol protocol = IpProtocol::kUdp;
  EndpointAddress bind_address{"127.0.0.10", 0};
  EndpointAddress remote_address{};  // TCP クライアント接続先（任意）
  bool is_tcp_listener = false;
  bool reuse_address = true;
};

// OS 固有ソケット（win/winsock_transport.cpp または posix/posix_socket_transport.cpp）を
// ITransportEndpoint 背後へ隠蔽するファクトリ（ARC-HAL-003 / ARC-HAL-004）。
[[nodiscard]] std::unique_ptr<ITransportEndpoint> CreateIpTransportEndpoint(
    const IpEndpointConfig& cfg, anl::core::IClockStrategy* clock = nullptr,
    FaultInjectionQueue* fault_queue = nullptr);

// TCP リスナーエンドポイントから接続済みエンドポイントを 1 件受け入れる（非ブロッキング）。
[[nodiscard]] std::unique_ptr<ITransportEndpoint> AcceptTcpConnection(
    ITransportEndpoint& listener, anl::core::IClockStrategy* clock = nullptr,
    FaultInjectionQueue* fault_queue = nullptr);

}  // namespace anl::transport
