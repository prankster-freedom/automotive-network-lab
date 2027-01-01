#include "profiling/metrics_aggregator.hpp"

#include <hdr/hdr_histogram.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

#include "profiling/etw_provider.hpp"

namespace anl::profiling {
namespace {

constexpr int64_t kLowestTrackableNs = 1;
constexpr int64_t kHighestTrackableNs = 60'000'000'000LL;  // 60 秒
constexpr int kSignificantFigures = 3;
constexpr double kNsPerUs = 1000.0;

hdr_histogram* AllocateHistogram() noexcept {
  hdr_histogram* h = nullptr;
  if (hdr_init(kLowestTrackableNs, kHighestTrackableNs, kSignificantFigures, &h) != 0) {
    return nullptr;
  }
  return h;
}

// HdrHistogram_c は最小値 1 以上の制約があるため +1 ns オフセットで記録し、
// 読み出し時に -1 ns することで 0 ns（0.0 us）を正確に保持する。
void SafeRecordNs(hdr_histogram* h, uint64_t value_ns) noexcept {
  if (h == nullptr) {
    return;
  }
  const uint64_t shifted = (value_ns < static_cast<uint64_t>(kHighestTrackableNs))
                               ? (value_ns + 1ULL)
                               : static_cast<uint64_t>(kHighestTrackableNs);
  const int64_t clamped =
      std::clamp<int64_t>(static_cast<int64_t>(shifted), kLowestTrackableNs, kHighestTrackableNs);
  hdr_record_value(h, clamped);
}

double DecodeRawNsToUs(int64_t raw_ns) noexcept {
  const int64_t decoded = (raw_ns > 0) ? (raw_ns - 1) : 0;
  return static_cast<double>(decoded) / kNsPerUs;
}

void UpdateRfc3550Jitter(double sample_us, bool& has_prev, double& prev_us,
                         double& jitter_us) noexcept {
  if (!has_prev) {
    has_prev = true;
    prev_us = sample_us;
    return;
  }
  const double d = std::fabs(sample_us - prev_us);
  jitter_us += (d - jitter_us) / 16.0;
  prev_us = sample_us;
}

}  // namespace

MetricsAggregator::MetricsAggregator(std::size_t ring_capacity, std::string run_id,
                                     std::string scenario_id, std::string profile_name)
    : run_id_(std::move(run_id)),
      scenario_id_(std::move(scenario_id)),
      profile_name_(std::move(profile_name)),
      ring_(ring_capacity) {
  total_hist_ = AllocateHistogram();
  for (auto& h : seg_hists_) {
    h = AllocateHistogram();
  }
}

MetricsAggregator::~MetricsAggregator() {
  StopBackground();
  if (total_hist_ != nullptr) {
    hdr_close(total_hist_);
    total_hist_ = nullptr;
  }
  for (auto& h : seg_hists_) {
    if (h != nullptr) {
      hdr_close(h);
      h = nullptr;
    }
  }
}

void MetricsAggregator::SetClockDiagnostics(const anl::core::ClockDiagnostics& diag) {
  std::lock_guard<std::mutex> lock(mutex_);
  clock_diag_ = diag;
}

void MetricsAggregator::SetRunDurationSec(double duration_sec) noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  explicit_duration_sec_ = duration_sec;
}

void MetricsAggregator::SetDeadlineUs(double deadline_us) noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  deadline_us_ = (deadline_us > 0.0) ? deadline_us : 0.0;
}

void MetricsAggregator::SetWarmupSamples(uint64_t warmup_samples) noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  warmup_target_samples_ = warmup_samples;
}

void MetricsAggregator::RecordSampleLocked(const anl::core::TraceTimestamps& ts) noexcept {
  if (warmup_skipped_samples_ < warmup_target_samples_) {
    ++warmup_skipped_samples_;
    return;
  }
  if (ts.dropped) {
    ++dropped_samples_;
    EtwProvider::EmitPacketDropped(ts);
    return;
  }
  if (!ts.IsMonotonic()) {
    ++non_monotonic_samples_;
  }
  ++total_samples_;
  total_payload_bytes_ += ts.payload_bytes;
  total_wire_bytes_ += (ts.wire_bytes >= ts.payload_bytes) ? ts.wire_bytes : ts.payload_bytes;

  if (min_t0_ns_ == 0 || (ts.t0_proto_tx_ns != 0 && ts.t0_proto_tx_ns < min_t0_ns_)) {
    min_t0_ns_ = ts.t0_proto_tx_ns;
  }
  if (ts.t5_app_callback_ns > max_t5_ns_) {
    max_t5_ns_ = ts.t5_app_callback_ns;
  }

  const uint64_t total_ns = ts.TotalLatencyNs();
  const double total_us = static_cast<double>(total_ns) / kNsPerUs;
  if (deadline_us_ > 0.0 && total_us > deadline_us_) {
    ++deadline_miss_samples_;
  }
  SafeRecordNs(total_hist_, total_ns);
  UpdateRfc3550Jitter(total_us, has_prev_sample_[5], prev_sample_us_[5], rfc_jitter_us_[5]);

  for (std::size_t i = 0; i < 5; ++i) {
    const uint64_t seg_ns = ts.SegmentLatencyNs(i);
    SafeRecordNs(seg_hists_[i], seg_ns);
    UpdateRfc3550Jitter(static_cast<double>(seg_ns) / kNsPerUs, has_prev_sample_[i],
                        prev_sample_us_[i], rfc_jitter_us_[i]);
  }
  EtwProvider::EmitTraceSample(ts);
}

std::size_t MetricsAggregator::DrainOnce(std::size_t max_items) {
  std::vector<anl::core::TraceTimestamps> batch;
  batch.reserve(std::min<std::size_t>(max_items, 256));
  const std::size_t n = ring_.DrainBatch(batch, max_items);
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& ts : batch) {
    RecordSampleLocked(ts);
  }
  last_resource_ = resource_sampler_.Sample();
  return n;
}

void MetricsAggregator::StartBackground(uint32_t interval_ms) {
  if (running_.exchange(true)) {
    return;
  }
  const uint32_t clamped_ms = std::clamp<uint32_t>(interval_ms, 50, 1000);
  worker_ = std::thread([this, clamped_ms]() {
    while (running_.load(std::memory_order_acquire)) {
      DrainOnce();
      std::this_thread::sleep_for(std::chrono::milliseconds(clamped_ms));
    }
    DrainOnce();
  });
}

void MetricsAggregator::StopBackground() {
  if (!running_.exchange(false)) {
    return;
  }
  if (worker_.joinable()) {
    worker_.join();
  }
}

LatencyStatsUs MetricsAggregator::BuildStats(hdr_histogram* h, double rfc_jitter_us) noexcept {
  LatencyStatsUs s;
  if (h == nullptr || h->total_count == 0) {
    return s;
  }
  s.count = static_cast<uint64_t>(h->total_count);
  s.min_us = DecodeRawNsToUs(hdr_min(h));
  s.p50_us = DecodeRawNsToUs(hdr_value_at_percentile(h, 50.0));
  s.p90_us = DecodeRawNsToUs(hdr_value_at_percentile(h, 90.0));
  s.p95_us = DecodeRawNsToUs(hdr_value_at_percentile(h, 95.0));
  s.p99_us = DecodeRawNsToUs(hdr_value_at_percentile(h, 99.0));
  s.p999_us = DecodeRawNsToUs(hdr_value_at_percentile(h, 99.9));
  s.p9999_us = DecodeRawNsToUs(hdr_value_at_percentile(h, 99.99));
  s.max_us = DecodeRawNsToUs(hdr_max(h));
  s.mean_us = std::max(0.0, hdr_mean(h) - 1.0) / kNsPerUs;
  s.stddev_us = hdr_stddev(h) / kNsPerUs;
  const double p25 = DecodeRawNsToUs(hdr_value_at_percentile(h, 25.0));
  const double p75 = DecodeRawNsToUs(hdr_value_at_percentile(h, 75.0));
  s.iqr_us = std::max(0.0, p75 - p25);
  s.rfc3550_jitter_us = rfc_jitter_us;
  return s;
}

std::vector<LatencyHistogramBucket> MetricsAggregator::BuildHistogramBuckets(
    hdr_histogram* h) noexcept {
  std::vector<LatencyHistogramBucket> buckets;
  if (h == nullptr || h->total_count == 0) {
    return buckets;
  }
  const double min_us = DecodeRawNsToUs(hdr_min(h));
  const double max_us = DecodeRawNsToUs(hdr_max(h));

  constexpr std::size_t kBucketCount = 12;
  std::vector<double> bounds;
  bounds.reserve(kBucketCount);
  if (max_us <= min_us + 1e-6) {
    bounds.push_back(std::max(max_us, 0.0));
  } else {
    const double lo = std::max(min_us, 0.1);
    const double hi = std::max(max_us, lo * 1.1);
    const bool use_log = (hi / lo) >= 4.0;
    for (std::size_t i = 1; i <= kBucketCount; ++i) {
      const double t = static_cast<double>(i) / static_cast<double>(kBucketCount);
      double upper = use_log ? (lo * std::pow(hi / lo, t)) : (min_us + (max_us - min_us) * t);
      if (i == kBucketCount) {
        upper = max_us;
      }
      bounds.push_back(upper);
    }
  }

  buckets.resize(bounds.size());
  for (std::size_t i = 0; i < bounds.size(); ++i) {
    buckets[i].upper_bound_us = bounds[i];
  }

  hdr_iter iter;
  hdr_iter_recorded_init(&iter, h);
  while (hdr_iter_next(&iter)) {
    const double val_us = DecodeRawNsToUs(iter.value);
    const uint64_t cnt =
        static_cast<uint64_t>(iter.specifics.recorded.count_added_in_this_iteration_step);
    std::size_t idx = bounds.size() - 1;
    for (std::size_t i = 0; i < bounds.size(); ++i) {
      if (val_us <= bounds[i] + 1e-9) {
        idx = i;
        break;
      }
    }
    buckets[idx].count += cnt;
  }

  const double total = static_cast<double>(h->total_count);
  uint64_t cumulative = 0;
  for (auto& b : buckets) {
    cumulative += b.count;
    const double cum_pct = (static_cast<double>(cumulative) / total) * 100.0;
    b.cumulative_pct = std::clamp(cum_pct, 0.0, 100.0);
    b.ccdf_pct = std::clamp(100.0 - b.cumulative_pct, 0.0, 100.0);
  }
  return buckets;
}

MetricsSnapshot MetricsAggregator::BuildSnapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  MetricsSnapshot snap;
  snap.run_id = run_id_;
  snap.scenario_id = scenario_id_;
  snap.profile_name = profile_name_;
  snap.sample_count = total_samples_;
  snap.dropped_count = dropped_samples_;
  snap.ring_dropped_count = ring_.DroppedCount();
  snap.warmup_skipped_count = warmup_skipped_samples_;
  snap.non_monotonic_count = non_monotonic_samples_;
  snap.deadline_us = deadline_us_;
  snap.deadline_miss_count = deadline_miss_samples_;
  if (total_samples_ > 0 && deadline_us_ > 0.0) {
    snap.deadline_miss_rate =
        static_cast<double>(deadline_miss_samples_) / static_cast<double>(total_samples_);
  }
  snap.cpu_percent = last_resource_.cpu_percent;
  snap.working_set_bytes = last_resource_.working_set_bytes;
  snap.clock_diag = clock_diag_;

  double dur_sec = explicit_duration_sec_;
  if (dur_sec <= 0.0 && max_t5_ns_ > min_t0_ns_) {
    dur_sec = static_cast<double>(max_t5_ns_ - min_t0_ns_) * 1e-9;
  }
  snap.duration_sec = dur_sec;
  if (dur_sec > 0.0) {
    snap.messages_per_sec = static_cast<double>(total_samples_) / dur_sec;
    snap.effective_payload_mbps =
        (static_cast<double>(total_payload_bytes_) * 8.0) / (dur_sec * 1'000'000.0);
  }
  if (total_wire_bytes_ > 0 && total_wire_bytes_ >= total_payload_bytes_) {
    snap.header_overhead_ratio = static_cast<double>(total_wire_bytes_ - total_payload_bytes_) /
                                 static_cast<double>(total_wire_bytes_);
  }
  const uint64_t denom = total_samples_ + dropped_samples_;
  if (denom > 0) {
    snap.loss_rate = static_cast<double>(dropped_samples_) / static_cast<double>(denom);
  }

  snap.total_latency = BuildStats(total_hist_, rfc_jitter_us_[5]);
  for (std::size_t i = 0; i < 5; ++i) {
    snap.segment_latency[i] = BuildStats(seg_hists_[i], rfc_jitter_us_[i]);
  }
  snap.latency_histogram = BuildHistogramBuckets(total_hist_);
  return snap;
}

}  // namespace anl::profiling
