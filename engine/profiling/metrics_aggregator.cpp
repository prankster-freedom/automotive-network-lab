#include "profiling/metrics_aggregator.hpp"

#include <hdr/hdr_histogram.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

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

void SafeRecordNs(hdr_histogram* h, uint64_t value_ns) noexcept {
  if (h == nullptr) {
    return;
  }
  const int64_t clamped =
      std::clamp<int64_t>(static_cast<int64_t>(value_ns), kLowestTrackableNs, kHighestTrackableNs);
  hdr_record_value(h, clamped);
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

void MetricsAggregator::RecordSampleLocked(const anl::core::TraceTimestamps& ts) noexcept {
  if (ts.dropped) {
    ++dropped_samples_;
    return;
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
  SafeRecordNs(total_hist_, total_ns);
  UpdateRfc3550Jitter(static_cast<double>(total_ns) / kNsPerUs, has_prev_sample_[5],
                      prev_sample_us_[5], rfc_jitter_us_[5]);

  for (std::size_t i = 0; i < 5; ++i) {
    const uint64_t seg_ns = ts.SegmentLatencyNs(i);
    SafeRecordNs(seg_hists_[i], seg_ns);
    UpdateRfc3550Jitter(static_cast<double>(seg_ns) / kNsPerUs, has_prev_sample_[i],
                        prev_sample_us_[i], rfc_jitter_us_[i]);
  }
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
  s.min_us = static_cast<double>(hdr_min(h)) / kNsPerUs;
  s.p50_us = static_cast<double>(hdr_value_at_percentile(h, 50.0)) / kNsPerUs;
  s.p95_us = static_cast<double>(hdr_value_at_percentile(h, 95.0)) / kNsPerUs;
  s.p99_us = static_cast<double>(hdr_value_at_percentile(h, 99.0)) / kNsPerUs;
  s.p999_us = static_cast<double>(hdr_value_at_percentile(h, 99.9)) / kNsPerUs;
  s.max_us = static_cast<double>(hdr_max(h)) / kNsPerUs;
  s.mean_us = hdr_mean(h) / kNsPerUs;
  s.stddev_us = hdr_stddev(h) / kNsPerUs;
  const double p25 = static_cast<double>(hdr_value_at_percentile(h, 25.0)) / kNsPerUs;
  const double p75 = static_cast<double>(hdr_value_at_percentile(h, 75.0)) / kNsPerUs;
  s.iqr_us = std::max(0.0, p75 - p25);
  s.rfc3550_jitter_us = rfc_jitter_us;
  return s;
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
  return snap;
}

}  // namespace anl::profiling
