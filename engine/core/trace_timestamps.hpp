#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace anl::core {

// 6 境界タイムスタンプ（ARC-PLAT-001 / FR-014）。
// Hot Path Ring Buffer へ値コピーするためトリビアルコピー可能を保つ。
struct TraceTimestamps {
  uint64_t trace_id = 0;
  uint64_t msg_seq_id = 0;
  uint64_t signal_id = 0;
  uint32_t payload_bytes = 0;
  uint32_t wire_bytes = 0;
  bool is_value_changed = true;
  bool dropped = false;
  uint8_t reserved[6] = {};

  uint64_t t0_proto_tx_ns = 0;
  uint64_t t1_bus_rx_ns = 0;
  uint64_t t2_hal_ingress_ns = 0;
  uint64_t t3_ipc_ready_ns = 0;
  uint64_t t4_ipc_delivered_ns = 0;
  uint64_t t5_app_callback_ns = 0;
  uint64_t sim_accumulated_delay_ns = 0;

  // T0 <= T1 <= T2 <= T3 <= T4 <= T5 の単調性を検証する。
  [[nodiscard]] constexpr bool IsMonotonic() const noexcept {
    return t0_proto_tx_ns <= t1_bus_rx_ns && t1_bus_rx_ns <= t2_hal_ingress_ns &&
           t2_hal_ingress_ns <= t3_ipc_ready_ns && t3_ipc_ready_ns <= t4_ipc_delivered_ns &&
           t4_ipc_delivered_ns <= t5_app_callback_ns;
  }

  // エンドツーエンド遅延（T5 - T0）。逆転時は 0 を返す。
  [[nodiscard]] constexpr uint64_t TotalLatencyNs() const noexcept {
    return (t5_app_callback_ns >= t0_proto_tx_ns) ? (t5_app_callback_ns - t0_proto_tx_ns) : 0;
  }

  // 区間インデックス（0: T1-T0, 1: T2-T1, 2: T3-T2, 3: T4-T3, 4: T5-T4）の遅延を返す。
  [[nodiscard]] constexpr uint64_t SegmentLatencyNs(std::size_t idx) const noexcept {
    const std::array<uint64_t, 6> pts = {
        t0_proto_tx_ns,  t1_bus_rx_ns,        t2_hal_ingress_ns,
        t3_ipc_ready_ns, t4_ipc_delivered_ns, t5_app_callback_ns,
    };
    if (idx >= 5) {
      return 0;
    }
    return (pts[idx + 1] >= pts[idx]) ? (pts[idx + 1] - pts[idx]) : 0;
  }

  // T1 以降を基準値で初期化する（未通過ステージの 0 残りを防ぐ）。
  constexpr void FillRemainingFrom(uint64_t base_ns) noexcept {
    if (t1_bus_rx_ns < base_ns) t1_bus_rx_ns = base_ns;
    if (t2_hal_ingress_ns < t1_bus_rx_ns) t2_hal_ingress_ns = t1_bus_rx_ns;
    if (t3_ipc_ready_ns < t2_hal_ingress_ns) t3_ipc_ready_ns = t2_hal_ingress_ns;
    if (t4_ipc_delivered_ns < t3_ipc_ready_ns) t4_ipc_delivered_ns = t3_ipc_ready_ns;
    if (t5_app_callback_ns < t4_ipc_delivered_ns) t5_app_callback_ns = t4_ipc_delivered_ns;
  }
};

static_assert(std::is_trivially_copyable_v<TraceTimestamps>,
              "TraceTimestamps must be trivially copyable for lock-free ring buffers.");

}  // namespace anl::core
