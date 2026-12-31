#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "core/trace_timestamps.hpp"

namespace anl::transport {

struct IoVec {
  const std::byte* data = nullptr;
  std::size_t size = 0;
};

struct EndpointAddress {
  std::string ip = "127.0.0.1";
  uint16_t port = 0;
};

enum class TransportStatus : uint8_t {
  kOk = 0,
  kWouldBlock = 1,
  kDroppedByFault = 2,
  kInvalidArgument = 3,
  kBufferTooSmall = 4,
  kClosed = 5,
  kError = 6,
};

struct ReceiveMetadata {
  EndpointAddress from;
  std::size_t bytes_received = 0;
  anl::core::TraceTimestamps timestamps;
};

// ゼロコピー送受信と Scatter-Gather I/O を提供する共通エンドポイント契約（ARC-HAL-001）。
class ITransportEndpoint {
 public:
  virtual ~ITransportEndpoint() = default;

  virtual TransportStatus Send(std::span<const std::byte> data, const EndpointAddress& to,
                               anl::core::TraceTimestamps* ts) noexcept = 0;

  virtual TransportStatus SendGather(std::span<const IoVec> iovs, const EndpointAddress& to,
                                     anl::core::TraceTimestamps* ts) noexcept = 0;

  virtual TransportStatus PollReceive(std::span<std::byte> out_buffer,
                                      ReceiveMetadata& out_meta) noexcept = 0;

  virtual void Close() noexcept = 0;
  [[nodiscard]] virtual EndpointAddress LocalAddress() const = 0;
};

}  // namespace anl::transport
