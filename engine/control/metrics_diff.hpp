#pragma once

#include <array>
#include <string>
#include <string_view>

#include "profiling/metrics_aggregator.hpp"

namespace anl::control {

struct LatencyDeltaUs {
  double p50_delta_us = 0.0;
  double p50_delta_pct = 0.0;
  double p95_delta_us = 0.0;
  double p95_delta_pct = 0.0;
  double p99_delta_us = 0.0;
  double p99_delta_pct = 0.0;
  double max_delta_us = 0.0;
  double max_delta_pct = 0.0;
  double mean_delta_us = 0.0;
  double mean_delta_pct = 0.0;
};

// 2 つの MetricsSnapshot（Baseline vs Candidate）の差分比較結果（ARC-E2E-002 / FR-013）。
struct MetricsDiffResult {
  std::string baseline_run_id;
  std::string candidate_run_id;
  std::string scenario_id;
  std::string baseline_profile;
  std::string candidate_profile;
  double messages_per_sec_delta = 0.0;
  double messages_per_sec_delta_pct = 0.0;
  double effective_payload_mbps_delta = 0.0;
  double effective_payload_mbps_delta_pct = 0.0;
  double header_overhead_ratio_delta = 0.0;
  double loss_rate_delta = 0.0;
  LatencyDeltaUs total_latency;
  std::array<LatencyDeltaUs, 5> segment_latency;
  anl::profiling::MetricsSnapshot baseline_snapshot;
  anl::profiling::MetricsSnapshot candidate_snapshot;
};

// 2 ラン間の絶対値差（candidate - baseline）および変化率（%）を算出する純粋関数。
[[nodiscard]] MetricsDiffResult ComputeMetricsDiff(
    const anl::profiling::MetricsSnapshot& baseline,
    const anl::profiling::MetricsSnapshot& candidate) noexcept;

// summary.json 文字列 / ファイルから MetricsSnapshot を復元する。
[[nodiscard]] bool ParseSummaryJson(std::string_view json_text,
                                    anl::profiling::MetricsSnapshot& out_snap,
                                    std::string* err = nullptr);
[[nodiscard]] bool LoadSummaryJsonFile(const std::string& path,
                                       anl::profiling::MetricsSnapshot& out_snap,
                                       std::string* err = nullptr);

[[nodiscard]] std::string SerializeMetricsDiffJson(const MetricsDiffResult& diff);

}  // namespace anl::control
