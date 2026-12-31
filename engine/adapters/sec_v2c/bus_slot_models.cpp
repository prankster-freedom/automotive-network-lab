#include "adapters/sec_v2c/bus_slot_models.hpp"

#include <algorithm>

namespace anl::adapters::sec_v2c {

double ComputeLinFrameDurationUs(uint8_t payload_bytes, const LinBusConfig& cfg) noexcept {
  const uint32_t clamped = std::min<uint32_t>(payload_bytes, 8U);
  // LIN 2.2A: Break(13+1) + Sync(10) + PID(10) + Data(10*N) + Checksum(10) + 1.4x 余裕
  const double bits = (34.0 + 10.0 * static_cast<double>(clamped) + 10.0) * 1.4;
  const double baud = static_cast<double>(std::max<uint32_t>(cfg.baudrate_bps, 1200U));
  return (bits / baud) * 1'000'000.0;
}

double ComputeLinSlotWaitUs(uint32_t target_slot_index, uint32_t current_slot_index,
                            const LinBusConfig& cfg) noexcept {
  const uint32_t total = std::max<uint32_t>(cfg.schedule_slots, 1U);
  const uint32_t delta = (target_slot_index + total - (current_slot_index % total)) % total;
  return static_cast<double>(delta) * static_cast<double>(cfg.slot_duration_us);
}

double ComputePlcaCycleDelayUs(uint32_t node_id, uint32_t frame_bytes, uint32_t active_other_nodes,
                               const Plca10BaseT1sConfig& cfg) noexcept {
  const uint32_t n = std::max<uint32_t>(cfg.node_count, 1U);
  const uint32_t others = std::min<uint32_t>(active_other_nodes, n > 0 ? n - 1 : 0);
  const double wire_bits = static_cast<double>(std::max<uint32_t>(frame_bytes, 64U) + 20U) * 8.0;
  const double tx_us =
      (wire_bits / static_cast<double>(std::max<uint64_t>(cfg.bitrate_bps, 1'000'000ULL))) *
      1'000'000.0;
  // BEACON + 自ノード順番までの他ノード送信機会待ち + 自フレーム送信時間
  const double to_wait_us = cfg.beacon_overhead_us +
                            static_cast<double>(std::min<uint32_t>(node_id, others)) * tx_us *
                                static_cast<double>(std::max<uint32_t>(cfg.max_burst_frames, 1U));
  return to_wait_us + tx_us;
}

TsnScheduleDecision EvaluateTsnSlot(bool is_high_priority, uint32_t frame_bytes,
                                    uint64_t arrival_offset_in_cycle_us,
                                    const TsnSlotConfig& cfg) noexcept {
  TsnScheduleDecision d;
  const uint64_t cycle = std::max<uint64_t>(cfg.cycle_time_us, 100ULL);
  const uint64_t gate = std::min<uint64_t>(cfg.high_prio_gate_us, cycle);
  const uint64_t off = arrival_offset_in_cycle_us % cycle;

  const double wire_bits = static_cast<double>(std::max<uint32_t>(frame_bytes, 64U) + 20U) * 8.0;
  const uint64_t eff_bps =
      is_high_priority
          ? std::max<uint64_t>(cfg.idle_slope_bps, 1'000'000ULL)
          : std::max<uint64_t>(cfg.link_speed_bps - gate * (cfg.link_speed_bps / cycle),
                               1'000'000ULL);
  d.tx_duration_us = (wire_bits / static_cast<double>(eff_bps)) * 1'000'000.0;

  if (is_high_priority) {
    if (off + static_cast<uint64_t>(d.tx_duration_us) <= gate) {
      d.admitted_in_current_window = true;
      d.wait_delay_us = 0.0;
    } else {
      d.admitted_in_current_window = false;
      d.wait_delay_us = static_cast<double>(cycle - off);
    }
  } else {
    if (off < gate) {
      // 高優先ゲート開放中は低優先フレームをガードバンド待機させる
      d.admitted_in_current_window = false;
      d.wait_delay_us = static_cast<double>(gate - off);
    } else {
      d.admitted_in_current_window = true;
      d.wait_delay_us = 0.0;
    }
  }
  d.total_delay_us = d.wait_delay_us + d.tx_duration_us;
  return d;
}

}  // namespace anl::adapters::sec_v2c
