#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "transport/can_transport.hpp"

namespace anl::adapters::someip_avtp {

enum class AvtpStreamMode : uint8_t {
  kNtscf = 0,  // Non-Time-Synchronous Control Format（即時送出）
  kTscf = 1,   // Time-Synchronous Control Format（バッチ集約＋presentation timestamp）
};

struct AvtpUdpEnvelope {
  uint32_t encapsulation_seq_no = 0;
  AvtpStreamMode mode = AvtpStreamMode::kNtscf;
  uint8_t avtp_sequence_num = 0;
  uint64_t stream_id = 0x0011223344556677ULL;
  uint64_t avtp_timestamp_ns = 0;  // TSCF 用
  std::vector<anl::transport::CanFrame> can_frames;
};

enum class AvtpDecodeStatus : uint8_t {
  kOk = 0,
  kTruncated = 1,
  kInvalidSubtype = 2,
  kUnsupportedAcfType = 3,
  kInvalidLength = 4,
};

// Open1722 v0.9.8 公式 API を用いた AVTP-UDP + NTSCF/TSCF + ACF-CAN/CAN-XL エンコーダ（純粋関数）。
[[nodiscard]] std::size_t EncodeAvtpUdpAcfPacket(const AvtpUdpEnvelope& env,
                                                 std::span<std::byte> out_buf) noexcept;

// AVTP-UDP + NTSCF/TSCF + ACF-CAN/CAN-XL デコーダ（純粋関数）。
[[nodiscard]] AvtpDecodeStatus DecodeAvtpUdpAcfPacket(std::span<const std::byte> in_buf,
                                                      AvtpUdpEnvelope& out_env);

// シーケンス番号欠番判定（8-bit modulo 256）。
[[nodiscard]] constexpr bool HasSequenceGap(uint8_t prev_seq, uint8_t curr_seq) noexcept {
  return static_cast<uint8_t>(prev_seq + 1U) != curr_seq;
}

}  // namespace anl::adapters::someip_avtp
