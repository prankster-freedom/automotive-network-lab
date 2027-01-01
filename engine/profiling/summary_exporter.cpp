#include "profiling/exporters.hpp"

#include <fstream>
#include <glaze/glaze.hpp>
#include <iomanip>
#include <sstream>

namespace anl::profiling {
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

struct JsonSummaryPayload {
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

}  // namespace detail

namespace {

using detail::JsonClockDiag;
using detail::JsonHistogramBucket;
using detail::JsonLatencyStats;
using detail::JsonSummaryPayload;

JsonLatencyStats ConvertStats(const LatencyStatsUs& in) {
  return JsonLatencyStats{in.count,     in.min_us,  in.p50_us,           in.p90_us, in.p95_us,
                          in.p99_us,    in.p999_us, in.p9999_us,         in.max_us, in.mean_us,
                          in.stddev_us, in.iqr_us,  in.rfc3550_jitter_us};
}

void WriteCsvRow(std::ofstream& out, const char* segment_name, const LatencyStatsUs& s) {
  out << segment_name << ',' << s.count << ',' << s.min_us << ',' << s.p50_us << ',' << s.p90_us
      << ',' << s.p95_us << ',' << s.p99_us << ',' << s.p999_us << ',' << s.p9999_us << ','
      << s.max_us << ',' << s.mean_us << ',' << s.stddev_us << ',' << s.iqr_us << ','
      << s.rfc3550_jitter_us << '\n';
}

}  // namespace

std::string SerializeSummaryJson(const MetricsSnapshot& snap) {
  JsonSummaryPayload dto;
  dto.run_id = snap.run_id;
  dto.scenario_id = snap.scenario_id;
  dto.profile_name = snap.profile_name;
  dto.sample_count = snap.sample_count;
  dto.dropped_count = snap.dropped_count;
  dto.ring_dropped_count = snap.ring_dropped_count;
  dto.warmup_skipped_count = snap.warmup_skipped_count;
  dto.non_monotonic_count = snap.non_monotonic_count;
  dto.deadline_us = snap.deadline_us;
  dto.deadline_miss_count = snap.deadline_miss_count;
  dto.deadline_miss_rate = snap.deadline_miss_rate;
  dto.duration_sec = snap.duration_sec;
  dto.messages_per_sec = snap.messages_per_sec;
  dto.effective_payload_mbps = snap.effective_payload_mbps;
  dto.header_overhead_ratio = snap.header_overhead_ratio;
  dto.loss_rate = snap.loss_rate;
  dto.cpu_percent = snap.cpu_percent;
  dto.working_set_bytes = snap.working_set_bytes;
  dto.total_latency = ConvertStats(snap.total_latency);
  for (std::size_t i = 0; i < 5; ++i) {
    dto.segment_latency[i] = ConvertStats(snap.segment_latency[i]);
  }
  dto.latency_histogram.reserve(snap.latency_histogram.size());
  for (const auto& b : snap.latency_histogram) {
    dto.latency_histogram.push_back(
        JsonHistogramBucket{b.upper_bound_us, b.count, b.cumulative_pct, b.ccdf_pct});
  }
  dto.clock_diag = JsonClockDiag{
      snap.clock_diag.platform_name,
      snap.clock_diag.clock_frequency_hz,
      snap.clock_diag.median_call_cost_ns,
      snap.clock_diag.p99_call_cost_ns,
      snap.clock_diag.uncertainty_tick_ns,
      snap.clock_diag.likely_tsc_backed,
      snap.clock_diag.timer_period_1ms_applied,
      snap.clock_diag.power_throttling_disabled,
      snap.clock_diag.high_res_waitable_timer_available,
      snap.clock_diag.note,
  };

  std::string buffer;
  const auto ec = glz::write<glz::opts{.prettify = true}>(dto, buffer);
  if (ec) {
    return {};
  }
  return buffer;
}

bool WriteSummaryJsonFile(const MetricsSnapshot& snap, const std::string& path) {
  const std::string json = SerializeSummaryJson(snap);
  if (json.empty()) {
    return false;
  }
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    return false;
  }
  out.write(json.data(), static_cast<std::streamsize>(json.size()));
  out.flush();
  return out.good();
}

bool WriteMetricsCsvFile(const MetricsSnapshot& snap, const std::string& path) {
  std::ofstream out(path, std::ios::trunc);
  if (!out.is_open()) {
    return false;
  }
  out << std::fixed << std::setprecision(3);
  out << "segment,count,min_us,p50_us,p90_us,p95_us,p99_us,p999_us,p9999_us,max_us,mean_us,"
         "stddev_us,iqr_us,rfc3550_jitter_us\n";
  WriteCsvRow(out, "T5-T0_total", snap.total_latency);
  constexpr std::array<const char*, 5> kNames = {"T1-T0_transport", "T2-T1_ingress",
                                                 "T3-T2_hal_rate", "T4-T3_ipc", "T5-T4_scheduler"};
  for (std::size_t i = 0; i < 5; ++i) {
    WriteCsvRow(out, kNames[i], snap.segment_latency[i]);
  }
  out.flush();
  return out.good();
}

}  // namespace anl::profiling
