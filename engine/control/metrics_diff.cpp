#include "control/metrics_diff.hpp"

#include <cmath>
#include <fstream>
#include <glaze/glaze.hpp>
#include <sstream>

namespace anl::control {
namespace detail {

struct JsonLatencyStats {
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

struct JsonHistogramBucket {
  double upper_bound_us = 0.0;
  uint64_t count = 0;
  double cumulative_pct = 0.0;
  double ccdf_pct = 0.0;
};

struct JsonClockDiag {
  std::string platform_name;
  uint64_t clock_frequency_hz = 0;
  uint64_t median_call_cost_ns = 0;
  uint64_t p99_call_cost_ns = 0;
  uint64_t uncertainty_tick_ns = 0;
  bool likely_tsc_backed = false;
  bool timer_period_1ms_applied = false;
  bool power_throttling_disabled = false;
  bool high_res_waitable_timer_available = false;
  std::string note;
};

struct JsonSummaryDto {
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
  JsonLatencyStats total_latency;
  std::array<JsonLatencyStats, 5> segment_latency;
  std::vector<JsonHistogramBucket> latency_histogram;
  JsonClockDiag clock_diag;
};

struct JsonDiffDto {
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
  JsonSummaryDto baseline_snapshot;
  JsonSummaryDto candidate_snapshot;
};

}  // namespace detail

namespace {

using detail::JsonClockDiag;
using detail::JsonDiffDto;
using detail::JsonHistogramBucket;
using detail::JsonLatencyStats;
using detail::JsonSummaryDto;

double SafeDeltaPct(double baseline, double candidate) noexcept {
  if (std::abs(baseline) < 1e-9) {
    return 0.0;
  }
  return ((candidate - baseline) / baseline) * 100.0;
}

LatencyDeltaUs DiffLatency(const anl::profiling::LatencyStatsUs& b,
                           const anl::profiling::LatencyStatsUs& c) noexcept {
  LatencyDeltaUs d;
  d.p50_delta_us = c.p50_us - b.p50_us;
  d.p50_delta_pct = SafeDeltaPct(b.p50_us, c.p50_us);
  d.p95_delta_us = c.p95_us - b.p95_us;
  d.p95_delta_pct = SafeDeltaPct(b.p95_us, c.p95_us);
  d.p99_delta_us = c.p99_us - b.p99_us;
  d.p99_delta_pct = SafeDeltaPct(b.p99_us, c.p99_us);
  d.max_delta_us = c.max_us - b.max_us;
  d.max_delta_pct = SafeDeltaPct(b.max_us, c.max_us);
  d.mean_delta_us = c.mean_us - b.mean_us;
  d.mean_delta_pct = SafeDeltaPct(b.mean_us, c.mean_us);
  return d;
}

anl::profiling::LatencyStatsUs FromJsonStats(const JsonLatencyStats& j) {
  return {j.count,    j.min_us, j.p50_us,  j.p90_us,    j.p95_us, j.p99_us,           j.p999_us,
          j.p9999_us, j.max_us, j.mean_us, j.stddev_us, j.iqr_us, j.rfc3550_jitter_us};
}

JsonLatencyStats ToJsonStats(const anl::profiling::LatencyStatsUs& s) {
  return {s.count,    s.min_us, s.p50_us,  s.p90_us,    s.p95_us, s.p99_us,           s.p999_us,
          s.p9999_us, s.max_us, s.mean_us, s.stddev_us, s.iqr_us, s.rfc3550_jitter_us};
}

JsonSummaryDto ToJsonSummary(const anl::profiling::MetricsSnapshot& snap) {
  JsonSummaryDto d;
  d.run_id = snap.run_id;
  d.scenario_id = snap.scenario_id;
  d.profile_name = snap.profile_name;
  d.sample_count = snap.sample_count;
  d.dropped_count = snap.dropped_count;
  d.ring_dropped_count = snap.ring_dropped_count;
  d.warmup_skipped_count = snap.warmup_skipped_count;
  d.non_monotonic_count = snap.non_monotonic_count;
  d.deadline_us = snap.deadline_us;
  d.deadline_miss_count = snap.deadline_miss_count;
  d.deadline_miss_rate = snap.deadline_miss_rate;
  d.duration_sec = snap.duration_sec;
  d.messages_per_sec = snap.messages_per_sec;
  d.effective_payload_mbps = snap.effective_payload_mbps;
  d.header_overhead_ratio = snap.header_overhead_ratio;
  d.loss_rate = snap.loss_rate;
  d.cpu_percent = snap.cpu_percent;
  d.working_set_bytes = snap.working_set_bytes;
  d.total_latency = ToJsonStats(snap.total_latency);
  for (std::size_t i = 0; i < 5; ++i) {
    d.segment_latency[i] = ToJsonStats(snap.segment_latency[i]);
  }
  d.latency_histogram.reserve(snap.latency_histogram.size());
  for (const auto& b : snap.latency_histogram) {
    d.latency_histogram.push_back(
        JsonHistogramBucket{b.upper_bound_us, b.count, b.cumulative_pct, b.ccdf_pct});
  }
  d.clock_diag = {snap.clock_diag.platform_name,
                  snap.clock_diag.clock_frequency_hz,
                  snap.clock_diag.median_call_cost_ns,
                  snap.clock_diag.p99_call_cost_ns,
                  snap.clock_diag.uncertainty_tick_ns,
                  snap.clock_diag.likely_tsc_backed,
                  snap.clock_diag.timer_period_1ms_applied,
                  snap.clock_diag.power_throttling_disabled,
                  snap.clock_diag.high_res_waitable_timer_available,
                  snap.clock_diag.note};
  return d;
}

}  // namespace

MetricsDiffResult ComputeMetricsDiff(const anl::profiling::MetricsSnapshot& baseline,
                                     const anl::profiling::MetricsSnapshot& candidate) noexcept {
  MetricsDiffResult diff;
  diff.baseline_run_id = baseline.run_id;
  diff.candidate_run_id = candidate.run_id;
  diff.scenario_id = candidate.scenario_id.empty() ? baseline.scenario_id : candidate.scenario_id;
  diff.baseline_profile = baseline.profile_name;
  diff.candidate_profile = candidate.profile_name;
  diff.messages_per_sec_delta = candidate.messages_per_sec - baseline.messages_per_sec;
  diff.messages_per_sec_delta_pct =
      SafeDeltaPct(baseline.messages_per_sec, candidate.messages_per_sec);
  diff.effective_payload_mbps_delta =
      candidate.effective_payload_mbps - baseline.effective_payload_mbps;
  diff.effective_payload_mbps_delta_pct =
      SafeDeltaPct(baseline.effective_payload_mbps, candidate.effective_payload_mbps);
  diff.header_overhead_ratio_delta =
      candidate.header_overhead_ratio - baseline.header_overhead_ratio;
  diff.loss_rate_delta = candidate.loss_rate - baseline.loss_rate;
  diff.total_latency = DiffLatency(baseline.total_latency, candidate.total_latency);
  for (std::size_t i = 0; i < 5; ++i) {
    diff.segment_latency[i] =
        DiffLatency(baseline.segment_latency[i], candidate.segment_latency[i]);
  }
  diff.baseline_snapshot = baseline;
  diff.candidate_snapshot = candidate;
  return diff;
}

bool ParseSummaryJson(std::string_view json_text, anl::profiling::MetricsSnapshot& out_snap,
                      std::string* err) {
  JsonSummaryDto dto;
  const auto ec = glz::read<glz::opts{.error_on_unknown_keys = false}>(dto, json_text);
  if (ec) {
    if (err != nullptr) {
      *err = "summary.json パースエラー: " + glz::format_error(ec, json_text);
    }
    return false;
  }
  out_snap.run_id = dto.run_id;
  out_snap.scenario_id = dto.scenario_id;
  out_snap.profile_name = dto.profile_name;
  out_snap.sample_count = dto.sample_count;
  out_snap.dropped_count = dto.dropped_count;
  out_snap.ring_dropped_count = dto.ring_dropped_count;
  out_snap.warmup_skipped_count = dto.warmup_skipped_count;
  out_snap.non_monotonic_count = dto.non_monotonic_count;
  out_snap.deadline_us = dto.deadline_us;
  out_snap.deadline_miss_count = dto.deadline_miss_count;
  out_snap.deadline_miss_rate = dto.deadline_miss_rate;
  out_snap.duration_sec = dto.duration_sec;
  out_snap.messages_per_sec = dto.messages_per_sec;
  out_snap.effective_payload_mbps = dto.effective_payload_mbps;
  out_snap.header_overhead_ratio = dto.header_overhead_ratio;
  out_snap.loss_rate = dto.loss_rate;
  out_snap.cpu_percent = dto.cpu_percent;
  out_snap.working_set_bytes = dto.working_set_bytes;
  out_snap.total_latency = FromJsonStats(dto.total_latency);
  for (std::size_t i = 0; i < 5; ++i) {
    out_snap.segment_latency[i] = FromJsonStats(dto.segment_latency[i]);
  }
  out_snap.latency_histogram.clear();
  out_snap.latency_histogram.reserve(dto.latency_histogram.size());
  for (const auto& b : dto.latency_histogram) {
    out_snap.latency_histogram.push_back(anl::profiling::LatencyHistogramBucket{
        b.upper_bound_us, b.count, b.cumulative_pct, b.ccdf_pct});
  }
  out_snap.clock_diag = {dto.clock_diag.platform_name,
                         dto.clock_diag.clock_frequency_hz,
                         dto.clock_diag.median_call_cost_ns,
                         dto.clock_diag.p99_call_cost_ns,
                         dto.clock_diag.uncertainty_tick_ns,
                         dto.clock_diag.likely_tsc_backed,
                         dto.clock_diag.timer_period_1ms_applied,
                         dto.clock_diag.power_throttling_disabled,
                         dto.clock_diag.high_res_waitable_timer_available,
                         dto.clock_diag.note};
  return true;
}

bool LoadSummaryJsonFile(const std::string& path, anl::profiling::MetricsSnapshot& out_snap,
                         std::string* err) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open()) {
    if (err != nullptr) {
      *err = "summary.json を開けません: " + path;
    }
    return false;
  }
  std::ostringstream oss;
  oss << ifs.rdbuf();
  return ParseSummaryJson(oss.str(), out_snap, err);
}

std::string SerializeMetricsDiffJson(const MetricsDiffResult& diff) {
  JsonDiffDto dto;
  dto.baseline_run_id = diff.baseline_run_id;
  dto.candidate_run_id = diff.candidate_run_id;
  dto.scenario_id = diff.scenario_id;
  dto.baseline_profile = diff.baseline_profile;
  dto.candidate_profile = diff.candidate_profile;
  dto.messages_per_sec_delta = diff.messages_per_sec_delta;
  dto.messages_per_sec_delta_pct = diff.messages_per_sec_delta_pct;
  dto.effective_payload_mbps_delta = diff.effective_payload_mbps_delta;
  dto.effective_payload_mbps_delta_pct = diff.effective_payload_mbps_delta_pct;
  dto.header_overhead_ratio_delta = diff.header_overhead_ratio_delta;
  dto.loss_rate_delta = diff.loss_rate_delta;
  dto.total_latency = diff.total_latency;
  dto.segment_latency = diff.segment_latency;
  dto.baseline_snapshot = ToJsonSummary(diff.baseline_snapshot);
  dto.candidate_snapshot = ToJsonSummary(diff.candidate_snapshot);
  std::string out;
  const auto ec = glz::write<glz::opts{.prettify = true}>(dto, out);
  if (ec) {
    return {};
  }
  return out;
}

}  // namespace anl::control
