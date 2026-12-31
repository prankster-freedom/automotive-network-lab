#include "transport/can_transport.hpp"

#include <algorithm>

namespace anl::transport {

bool ValidateCanFrame(const CanFrame& frame) noexcept {
  const uint32_t max_id = frame.is_extended_id ? 0x1FFFFFFFU : 0x7FFU;
  if (frame.format != CanFormat::kXl && frame.can_id > max_id) {
    return false;
  }
  switch (frame.format) {
    case CanFormat::kClassic:
      return frame.length <= kCanClassicMaxPayload;
    case CanFormat::kFd:
      return frame.length <= kCanFdMaxPayload;
    case CanFormat::kXl:
      return frame.can_id <= 0x7FFU && frame.length >= 1 && frame.length <= kCanXlMaxPayload;
  }
  return false;
}

uint64_t ComputeTheoreticalFrameSerializationNs(const CanFrame& frame,
                                                const CanBusConfig& cfg) noexcept {
  const uint64_t nom_bps = std::max<uint64_t>(1ULL, cfg.nominal_bitrate_bps);
  uint64_t arb_bits = 0;
  uint64_t data_bits = 0;
  uint64_t data_bps = nom_bps;

  switch (frame.format) {
    case CanFormat::kClassic:
      // SOF + ID/Ctrl + Payload + CRC + ACK + EOF + IFS
      arb_bits =
          (frame.is_extended_id ? 64ULL : 44ULL) + (static_cast<uint64_t>(frame.length) * 8ULL);
      data_bits = 0;
      break;
    case CanFormat::kFd:
      arb_bits = frame.is_extended_id ? 52ULL : 32ULL;
      data_bits = 28ULL + (static_cast<uint64_t>(frame.length) * 8ULL);
      data_bps = frame.brs ? std::max<uint64_t>(1ULL, cfg.data_bitrate_bps) : nom_bps;
      break;
    case CanFormat::kXl:
      // XL 固有ヘッダ（SDT/SEC/DLC/VCID/AF）と CRC（PCRC + FCRC）を加味
      arb_bits = 32ULL;
      data_bits = 96ULL + (static_cast<uint64_t>(frame.length) * 8ULL);
      data_bps = frame.brs ? std::max<uint64_t>(1ULL, cfg.xl_data_bitrate_bps) : nom_bps;
      break;
  }

  constexpr uint64_t kNsPerSec = 1'000'000'000ULL;
  const uint64_t arb_ns = (arb_bits * kNsPerSec + nom_bps - 1ULL) / nom_bps;
  const uint64_t data_ns = (data_bits * kNsPerSec + data_bps - 1ULL) / data_bps;
  return arb_ns + data_ns;
}

uint32_t ComputeCanWireBytes(const CanFrame& frame) noexcept {
  switch (frame.format) {
    case CanFormat::kClassic:
      return static_cast<uint32_t>((frame.is_extended_id ? 8U : 6U) + frame.length);
    case CanFormat::kFd:
      return static_cast<uint32_t>((frame.is_extended_id ? 10U : 8U) + frame.length);
    case CanFormat::kXl:
      return static_cast<uint32_t>(16U + frame.length);
  }
  return frame.length;
}

}  // namespace anl::transport
