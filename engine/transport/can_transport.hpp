#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/trace_timestamps.hpp"

namespace anl::transport {

constexpr std::size_t kCanClassicMaxPayload = 8;
constexpr std::size_t kCanFdMaxPayload = 64;
constexpr std::size_t kCanXlMaxPayload = 2048;

enum class CanFormat : uint8_t {
  kClassic = 0,
  kFd = 1,
  kXl = 2,
};

// Classic (8 B) / FD (64 B + BRS/ESI) / XL (2,048 B + SDT/VCID/SEC) 単一構造体（ARC-HAL-002）。
struct CanFrame {
  CanFormat format = CanFormat::kClassic;
  uint32_t can_id = 0;
  bool is_extended_id = false;
  bool is_remote_request = false;
  bool brs = false;  // CAN FD / XL: Bit Rate Switch
  bool esi = false;  // CAN FD: Error State Indicator
  bool sec = false;  // CAN XL: Simple Extended Content
  uint8_t sdt = 0;   // CAN XL: SDU Type
  uint8_t vcid = 0;  // CAN XL: Virtual CAN Network ID
  uint16_t length = 0;
  uint32_t acceptance_field = 0;  // CAN XL: AF
  std::array<std::byte, kCanXlMaxPayload> data{};
  anl::core::TraceTimestamps timestamps{};
};

struct CanBusConfig {
  uint64_t nominal_bitrate_bps = 500'000ULL;
  uint64_t data_bitrate_bps = 2'000'000ULL;
  uint64_t xl_data_bitrate_bps = 10'000'000ULL;
};

// フレーム形式ごとの ID 範囲・ペイロード長上限を検証する純粋関数。
[[nodiscard]] bool ValidateCanFrame(const CanFrame& frame) noexcept;

// アービトレーション部とデータ部を分離して理論バス占有時間（ns）を算出する純粋関数。
[[nodiscard]] uint64_t ComputeTheoreticalFrameSerializationNs(const CanFrame& frame,
                                                              const CanBusConfig& cfg) noexcept;

// フレーム長とオーバーヘッドからワイヤバイト数（概算）を算出する純粋関数。
[[nodiscard]] uint32_t ComputeCanWireBytes(const CanFrame& frame) noexcept;

// 仮想/実 CAN 共通インターフェース（ARC-HAL-002 / ARC-HAL-004）。
class ICanTransport {
 public:
  virtual ~ICanTransport() = default;

  virtual bool Transmit(uint32_t node_id, const CanFrame& frame) noexcept = 0;
  virtual bool Receive(uint32_t node_id, CanFrame& out_frame) noexcept = 0;
};

}  // namespace anl::transport
