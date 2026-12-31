#pragma once

#include <cstdint>
#include <vector>

namespace anl::adapters::sec_v2c {

// LIN 2.2A 論理スケジュールモデル（19.2 kbps / ARC-CORE-003）。
struct LinBusConfig {
  uint32_t baudrate_bps = 19'200;
  uint32_t slot_duration_us = 10'000;
  uint32_t schedule_slots = 8;
};

// 10BASE-T1S (IEEE 802.3cg / 802.3da PLCA) 共有 10 Mbps ラウンドロビン送信機会モデル。
struct Plca10BaseT1sConfig {
  uint64_t bitrate_bps = 10'000'000ULL;
  uint32_t node_count = 8;
  uint32_t max_burst_frames = 1;
  double beacon_overhead_us = 2.0;
};

// TSN (IEEE 802.1Qav CBS + 802.1Qbv 時間ゲート) 論理スロット保護モデル。
struct TsnSlotConfig {
  uint64_t link_speed_bps = 1'000'000'000ULL;
  uint64_t idle_slope_bps = 250'000'000ULL;  // SR Class A 確保帯域
  uint64_t cycle_time_us = 1'000;            // Qbv サイクル 1 ms
  uint64_t high_prio_gate_us = 200;          // 優先ゲート開放窓 200 µs
};

struct TsnScheduleDecision {
  bool admitted_in_current_window = false;
  double wait_delay_us = 0.0;
  double tx_duration_us = 0.0;
  double total_delay_us = 0.0;
};

[[nodiscard]] double ComputeLinFrameDurationUs(uint8_t payload_bytes,
                                               const LinBusConfig& cfg = {}) noexcept;
[[nodiscard]] double ComputeLinSlotWaitUs(uint32_t target_slot_index, uint32_t current_slot_index,
                                          const LinBusConfig& cfg = {}) noexcept;

[[nodiscard]] double ComputePlcaCycleDelayUs(uint32_t node_id, uint32_t frame_bytes,
                                             uint32_t active_other_nodes,
                                             const Plca10BaseT1sConfig& cfg = {}) noexcept;

[[nodiscard]] TsnScheduleDecision EvaluateTsnSlot(bool is_high_priority, uint32_t frame_bytes,
                                                  uint64_t arrival_offset_in_cycle_us,
                                                  const TsnSlotConfig& cfg = {}) noexcept;

}  // namespace anl::adapters::sec_v2c
