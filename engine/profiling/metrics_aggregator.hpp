#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include <vector>

#include "core/clock_strategy.hpp"
#include "core/process_metrics.hpp"
#include "core/trace_timestamps.hpp"
#include "profiling/lock_free_ring_buffer.hpp"

struct hdr_histogram;

namespace anl::profiling {

struct LatencyStatsUs {
  uint64_t count = 0;
  double min_us = 0.0;
  double p50_us = 0.0;
  double p90_us = 0.0;
  double p95_us = 0.0;
  double p99_us = 0.0;
  double p999_us = 0.0;
  double p9999_us = 0.0;
  double max_us = 0.0;
  double mean_us = 0.0;
  double stddev_us = 0.0;
  double iqr_us = 0.0;
  double rfc3550_jitter_us = 0.0;
};

struct LatencyHistogramBucket {
  double upper_bound_us = 0.0;
  uint64_t count = 0;
  double cumulative_pct = 0.0;
  double ccdf_pct = 0.0;
};

struct MetricsSnapshot {
  std::string run_id;
  std::string scenario_id;
  std::string profile_name;
  uint64_t sample_count = 0;
  uint64_t dropped_count = 0;
  uint64_t ring_dropped_count = 0;
  uint64_t warmup_skipped_count = 0;
  uint64_t non_monotonic_count = 0;
  double deadline_us = 0.0;
  uint64_t deadline_miss_count = 0;
  double deadline_miss_rate = 0.0;
  double duration_sec = 0.0;
  double messages_per_sec = 0.0;
  double effective_payload_mbps = 0.0;
  double header_overhead_ratio = 0.0;
  double loss_rate = 0.0;
  double cpu_percent = 0.0;
  uint64_t working_set_bytes = 0;
  LatencyStatsUs total_latency;
  std::array<LatencyStatsUs, 5> segment_latency;  // T1-T0, T2-T1, T3-T2, T4-T3, T5-T4
  std::vector<LatencyHistogramBucket> latency_histogram;
  anl::core::ClockDiagnostics clock_diag;
};

// HdrHistogram_c を用いた非干渉 Aggregator（ARC-PROF-002 / FR-015）。
// 同期 DrainOnce() と 100〜250 ms 周期バックグラウンドスレッドの双方をサポートする。
class MetricsAggregator {
 public:
  explicit MetricsAggregator(std::size_t ring_capacity = 8192, std::string run_id = "default",
                             std::string scenario_id = "unspecified",
                             std::string profile_name = "NativeBaseline");
  ~MetricsAggregator();

  MetricsAggregator(const MetricsAggregator&) = delete;
  MetricsAggregator& operator=(const MetricsAggregator&) = delete;

  // Hot Path 側からの非ブロッキング記録。
  bool Record(const anl::core::TraceTimestamps& ts) noexcept { return ring_.TryPush(ts); }

  void SetClockDiagnostics(const anl::core::ClockDiagnostics& diag);
  void SetRunDurationSec(double duration_sec) noexcept;
  void SetDeadlineUs(double deadline_us) noexcept;
  void SetWarmupSamples(uint64_t warmup_samples) noexcept;

  // Ring Buffer を排出し、統計を集計する。
  std::size_t DrainOnce(std::size_t max_items = 4096);

  // 低優先度バックグラウンド集計スレッドを開始・停止する（100〜250 ms 周期）。
  void StartBackground(uint32_t interval_ms = 100);
  void StopBackground();

  [[nodiscard]] MetricsSnapshot BuildSnapshot() const;
  [[nodiscard]] uint64_t RingDroppedCount() const noexcept { return ring_.DroppedCount(); }

 private:
  void RecordSampleLocked(const anl::core::TraceTimestamps& ts) noexcept;
  [[nodiscard]] static LatencyStatsUs BuildStats(hdr_histogram* h, double rfc_jitter_us) noexcept;
  [[nodiscard]] static std::vector<LatencyHistogramBucket> BuildHistogramBuckets(
      hdr_histogram* h) noexcept;

  std::string run_id_;
  std::string scenario_id_;
  std::string profile_name_;
  LockFreeRingBuffer<anl::core::TraceTimestamps> ring_;
  mutable std::mutex mutex_;

  hdr_histogram* total_hist_ = nullptr;
  std::array<hdr_histogram*, 5> seg_hists_{};
  std::array<double, 6> rfc_jitter_us_{};
  std::array<double, 6> prev_sample_us_{};
  std::array<bool, 6> has_prev_sample_{};

  uint64_t total_samples_ = 0;
  uint64_t dropped_samples_ = 0;
  uint64_t warmup_target_samples_ = 0;
  uint64_t warmup_skipped_samples_ = 0;
  uint64_t non_monotonic_samples_ = 0;
  double deadline_us_ = 0.0;
  uint64_t deadline_miss_samples_ = 0;
  uint64_t total_payload_bytes_ = 0;
  uint64_t total_wire_bytes_ = 0;
  uint64_t min_t0_ns_ = 0;
  uint64_t max_t5_ns_ = 0;
  double explicit_duration_sec_ = 0.0;
  anl::core::ClockDiagnostics clock_diag_;
  anl::core::ProcessResourceSampler resource_sampler_;
  anl::core::ProcessResourceSnapshot last_resource_;

  std::atomic<bool> running_{false};
  std::thread worker_;
};

}  // namespace anl::profiling
