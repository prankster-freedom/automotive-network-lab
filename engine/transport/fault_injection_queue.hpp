#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <random>

namespace anl::transport {

struct FaultInjectionConfig {
  bool enabled = false;
  uint64_t seed = 42;
  double loss_probability = 0.0;  // 0.0〜1.0
  uint64_t fixed_delay_ns = 0;    // 固定片道遅延
  uint64_t max_jitter_ns = 0;     // 非負一様ジッタ上限（0 以上 max_jitter_ns 以下）
  uint64_t bandwidth_limit_bps = 0;  // 0 で無制限（トークンバケット）
  std::size_t burst_capacity_bytes = 65536;
};

struct FaultDecision {
  bool dropped = false;
  uint64_t release_time_ns = 0;
  uint64_t added_delay_ns = 0;
};

// シード固定・リンク独立 RNG のアプリ層障害注入キュー（ARC-HAL-003 / FR-008）。
class FaultInjectionQueue {
 public:
  explicit FaultInjectionQueue(FaultInjectionConfig cfg = {});

  // 実行中のパラメータ動的変更（PATCH /api/v1/runs/{id}/impairment 用）。
  void UpdateConfig(const FaultInjectionConfig& cfg);
  [[nodiscard]] FaultInjectionConfig Config() const;

  // パケット到着時刻とバイト長を受け取り、ドロップ有無と解放時刻を決定論的に返す。
  [[nodiscard]] FaultDecision Evaluate(uint64_t now_ns, std::size_t packet_bytes);

  [[nodiscard]] uint64_t TotalEvaluated() const noexcept { return total_evaluated_; }
  [[nodiscard]] uint64_t TotalDropped() const noexcept { return total_dropped_; }

 private:
  void RefillTokensLocked(uint64_t now_ns) noexcept;

  mutable std::mutex mutex_;
  FaultInjectionConfig cfg_;
  std::mt19937_64 rng_;
  double tokens_bytes_ = 0.0;
  uint64_t last_refill_ns_ = 0;
  uint64_t total_evaluated_ = 0;
  uint64_t total_dropped_ = 0;
};

}  // namespace anl::transport
