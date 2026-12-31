#include "platform/platform_stage.hpp"

#include <algorithm>
#include <cmath>

namespace anl::platform {
namespace {

constexpr double kNsPerUs = 1000.0;
constexpr uint64_t kNsPerUsInt = 1000ULL;
constexpr uint64_t kNsPerMsInt = 1'000'000ULL;

uint64_t UsToNs(double us) noexcept {
  if (us <= 0.0) {
    return 0;
  }
  return static_cast<uint64_t>(std::llround(us * kNsPerUs));
}

void RunStageOverVector(IPlatformImpairmentStage& stage, const std::vector<SimulatedPacket>& in,
                        uint64_t now_ns, std::vector<SimulatedPacket>& out) {
  out.clear();
  for (const auto& pkt : in) {
    stage.ProcessStage(pkt, now_ns, out);
  }
}

void FlushStageIntoVector(IPlatformImpairmentStage& stage, const std::vector<SimulatedPacket>& in,
                          uint64_t now_ns, std::vector<SimulatedPacket>& out) {
  out.clear();
  for (const auto& pkt : in) {
    stage.ProcessStage(pkt, now_ns, out);
  }
  stage.FlushDueBatches(now_ns, out);
}

}  // namespace

bool ValidateEmpiricalCdf(const std::vector<CdfPoint>& points) noexcept {
  if (points.size() < 2) {
    return false;
  }
  for (std::size_t i = 0; i < points.size(); ++i) {
    if (points[i].probability < 0.0 || points[i].probability > 1.0 || points[i].value_us < 0.0) {
      return false;
    }
    if (i > 0) {
      if (points[i].probability < points[i - 1].probability ||
          points[i].value_us < points[i - 1].value_us) {
        return false;
      }
    }
  }
  return points.front().probability == 0.0 && points.back().probability == 1.0;
}

double EvaluateEmpiricalCdfUs(const std::vector<CdfPoint>& points, double u) noexcept {
  if (points.empty()) {
    return 0.0;
  }
  const double clamped = std::clamp(u, 0.0, 1.0);
  if (clamped <= points.front().probability) {
    return points.front().value_us;
  }
  for (std::size_t i = 1; i < points.size(); ++i) {
    if (clamped <= points[i].probability) {
      const double dp = points[i].probability - points[i - 1].probability;
      if (dp <= 0.0) {
        return points[i].value_us;
      }
      const double frac = (clamped - points[i - 1].probability) / dp;
      return points[i - 1].value_us + frac * (points[i].value_us - points[i - 1].value_us);
    }
  }
  return points.back().value_us;
}

// ---- Stage A ----
IngressBatchStage::IngressBatchStage(StageAConfig cfg) : cfg_(cfg) {}

void IngressBatchStage::ReleaseBatch(uint64_t release_ns, std::vector<SimulatedPacket>& out_ready) {
  const uint64_t base_delay_ns = UsToNs(cfg_.ingress_base_us);
  for (auto& pkt : pending_) {
    const uint64_t base_t1 = std::max(pkt.timestamps.t1_bus_rx_ns, pkt.ready_time_ns);
    const uint64_t t2 = std::max(release_ns, base_t1) + base_delay_ns;
    pkt.timestamps.t2_hal_ingress_ns = std::max(pkt.timestamps.t2_hal_ingress_ns, t2);
    pkt.timestamps.sim_accumulated_delay_ns += (t2 >= base_t1) ? (t2 - base_t1) : 0;
    pkt.ready_time_ns = t2;
    out_ready.push_back(pkt);
  }
  pending_.clear();
  batch_deadline_ns_ = 0;
}

void IngressBatchStage::ProcessStage(const SimulatedPacket& pkt, uint64_t now_ns,
                                     std::vector<SimulatedPacket>& out_ready) {
  SimulatedPacket copy = pkt;
  const uint64_t t1 = std::max(copy.timestamps.t1_bus_rx_ns, copy.ready_time_ns);
  copy.timestamps.t1_bus_rx_ns = t1;
  if (!cfg_.enabled) {
    copy.timestamps.t2_hal_ingress_ns = std::max(copy.timestamps.t2_hal_ingress_ns, t1);
    copy.ready_time_ns = copy.timestamps.t2_hal_ingress_ns;
    out_ready.push_back(copy);
    return;
  }
  if (cfg_.rx_batch_budget_pkts <= 1 && cfg_.rx_batch_timeout_us == 0) {
    const uint64_t t2 = t1 + UsToNs(cfg_.ingress_base_us);
    copy.timestamps.t2_hal_ingress_ns = std::max(copy.timestamps.t2_hal_ingress_ns, t2);
    copy.timestamps.sim_accumulated_delay_ns += UsToNs(cfg_.ingress_base_us);
    copy.ready_time_ns = t2;
    out_ready.push_back(copy);
    return;
  }
  if (pending_.empty()) {
    batch_deadline_ns_ = std::max(now_ns, t1) + (cfg_.rx_batch_timeout_us * kNsPerUsInt);
  }
  pending_.push_back(copy);
  if (pending_.size() >= std::max<std::size_t>(1, cfg_.rx_batch_budget_pkts)) {
    ReleaseBatch(std::max(now_ns, t1), out_ready);
  }
}

void IngressBatchStage::FlushDueBatches(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready) {
  if (!pending_.empty() && now_ns >= batch_deadline_ns_) {
    ReleaseBatch(now_ns, out_ready);
  }
}

// ---- Stage B ----
RateAndVurFilterStage::RateAndVurFilterStage(StageBConfig cfg) : cfg_(cfg) {}

void RateAndVurFilterStage::ProcessStage(const SimulatedPacket& pkt, uint64_t now_ns,
                                         std::vector<SimulatedPacket>& out_ready) {
  SimulatedPacket copy = pkt;
  const uint64_t t2 = std::max(copy.timestamps.t2_hal_ingress_ns, copy.ready_time_ns);
  copy.timestamps.t2_hal_ingress_ns = t2;
  if (!cfg_.enabled) {
    copy.timestamps.t3_ipc_ready_ns = std::max(copy.timestamps.t3_ipc_ready_ns, t2);
    copy.ready_time_ns = copy.timestamps.t3_ipc_ready_ns;
    out_ready.push_back(copy);
    return;
  }
  if (cfg_.enable_vur_filter && !copy.timestamps.is_value_changed) {
    ++filtered_count_;
    return;
  }
  if (cfg_.min_interval_us > 0) {
    const uint64_t min_interval_ns = cfg_.min_interval_us * kNsPerUsInt;
    auto it = last_emit_by_signal_.find(copy.timestamps.signal_id);
    if (it != last_emit_by_signal_.end() && t2 < it->second + min_interval_ns) {
      ++filtered_count_;
      return;
    }
    last_emit_by_signal_[copy.timestamps.signal_id] = t2;
  }
  if (cfg_.event_batch_window_us > 0) {
    if (pending_.empty()) {
      batch_deadline_ns_ = std::max(now_ns, t2) + (cfg_.event_batch_window_us * kNsPerUsInt);
    }
    pending_.push_back(copy);
    return;
  }
  copy.timestamps.t3_ipc_ready_ns = std::max(copy.timestamps.t3_ipc_ready_ns, t2);
  copy.ready_time_ns = copy.timestamps.t3_ipc_ready_ns;
  out_ready.push_back(copy);
}

void RateAndVurFilterStage::FlushDueBatches(uint64_t now_ns,
                                            std::vector<SimulatedPacket>& out_ready) {
  if (pending_.empty() || now_ns < batch_deadline_ns_) {
    return;
  }
  for (auto& pkt : pending_) {
    const uint64_t t2 = pkt.timestamps.t2_hal_ingress_ns;
    const uint64_t t3 = std::max(now_ns, t2);
    pkt.timestamps.t3_ipc_ready_ns = std::max(pkt.timestamps.t3_ipc_ready_ns, t3);
    pkt.timestamps.sim_accumulated_delay_ns += (t3 >= t2) ? (t3 - t2) : 0;
    pkt.ready_time_ns = t3;
    out_ready.push_back(pkt);
  }
  pending_.clear();
  batch_deadline_ns_ = 0;
}

// ---- Stage C ----
IpcSerializationStage::IpcSerializationStage(StageCConfig cfg) : cfg_(cfg) {}

void IpcSerializationStage::ProcessStage(const SimulatedPacket& pkt, uint64_t /*now_ns*/,
                                         std::vector<SimulatedPacket>& out_ready) {
  SimulatedPacket copy = pkt;
  const uint64_t t3 = std::max(copy.timestamps.t3_ipc_ready_ns, copy.ready_time_ns);
  copy.timestamps.t3_ipc_ready_ns = t3;
  if (!cfg_.enabled) {
    copy.timestamps.t4_ipc_delivered_ns = std::max(copy.timestamps.t4_ipc_delivered_ns, t3);
    copy.ready_time_ns = copy.timestamps.t4_ipc_delivered_ns;
    out_ready.push_back(copy);
    return;
  }
  const std::size_t bytes = copy.timestamps.payload_bytes;
  const std::size_t chunk_sz = cfg_.max_chunk_payload_bytes;
  const uint32_t chunks = (chunk_sz > 0 && bytes > chunk_sz)
                              ? static_cast<uint32_t>((bytes + chunk_sz - 1U) / chunk_sz)
                              : 1U;
  double ipc_us =
      static_cast<double>(std::max<uint32_t>(1, cfg_.ipc_hops)) * cfg_.ipc_base_per_hop_us;
  const bool use_shm = (cfg_.shm_threshold_bytes > 0 && bytes >= cfg_.shm_threshold_bytes);
  if (use_shm) {
    ipc_us += cfg_.shm_setup_overhead_us;
  } else if (cfg_.copy_gbps > 0.0) {
    // bytes * 8 bits / (copy_gbps * 1e9 bps) -> us = bits / (gbps * 1e3)
    const double copy_us = (static_cast<double>(bytes) * 8.0) / (cfg_.copy_gbps * 1000.0);
    ipc_us += copy_us * static_cast<double>(std::max<uint32_t>(1, cfg_.ipc_hops));
  }
  const uint64_t per_chunk_ns = UsToNs(ipc_us);
  for (uint32_t i = 0; i < chunks; ++i) {
    SimulatedPacket out_pkt = copy;
    out_pkt.chunk_index = i;
    out_pkt.chunk_count = chunks;
    if (chunk_sz > 0 && bytes > chunk_sz) {
      const std::size_t offset = static_cast<std::size_t>(i) * chunk_sz;
      out_pkt.timestamps.payload_bytes = static_cast<uint32_t>(std::min(chunk_sz, bytes - offset));
    }
    const uint64_t delay_ns = per_chunk_ns * (i + 1U);
    const uint64_t t4 = t3 + delay_ns;
    out_pkt.timestamps.t4_ipc_delivered_ns = std::max(out_pkt.timestamps.t4_ipc_delivered_ns, t4);
    out_pkt.timestamps.sim_accumulated_delay_ns += delay_ns;
    out_pkt.ready_time_ns = out_pkt.timestamps.t4_ipc_delivered_ns;
    out_ready.push_back(out_pkt);
  }
}

void IpcSerializationStage::FlushDueBatches(uint64_t /*now_ns*/,
                                            std::vector<SimulatedPacket>& /*out_ready*/) {}

// ---- Stage D ----
SchedulerQueueStage::SchedulerQueueStage(StageDConfig cfg)
    : cfg_(std::move(cfg)), rng_(cfg_.seed) {}

double SchedulerQueueStage::SampleJitterUs() {
  switch (cfg_.jitter_dist_type) {
    case JitterDistType::kNone:
      return 0.0;
    case JitterDistType::kShiftedLogNormal: {
      if (cfg_.jitter_median_us <= 0.0) return 0.0;
      const double mu = std::log(cfg_.jitter_median_us);
      std::normal_distribution<double> normal(mu, std::max(0.0, cfg_.jitter_sigma));
      return std::max(0.0, std::exp(normal(rng_)));
    }
    case JitterDistType::kGamma: {
      const double shape = std::max(0.5, cfg_.jitter_sigma);
      const double scale = (cfg_.jitter_median_us > 0.0) ? (cfg_.jitter_median_us / shape) : 1.0;
      std::gamma_distribution<double> gamma(shape, scale);
      return std::max(0.0, gamma(rng_));
    }
    case JitterDistType::kPareto: {
      const double alpha = std::max(1.1, cfg_.jitter_sigma);
      const double xm = std::max(0.0, cfg_.jitter_median_us);
      std::uniform_real_distribution<double> uni(1e-6, 1.0);
      return xm / std::pow(uni(rng_), 1.0 / alpha);
    }
    case JitterDistType::kEmpiricalCdf: {
      if (!ValidateEmpiricalCdf(cfg_.empirical_cdf_points)) return 0.0;
      std::uniform_real_distribution<double> uni(0.0, 1.0);
      return EvaluateEmpiricalCdfUs(cfg_.empirical_cdf_points, uni(rng_));
    }
  }
  return 0.0;
}

uint64_t SchedulerQueueStage::ComputeStwPenaltyNs(uint64_t arrival_ns) const noexcept {
  if (cfg_.stw_pause_interval_ms == 0 || cfg_.stw_pause_duration_ms == 0) {
    return 0;
  }
  const uint64_t interval_ns = cfg_.stw_pause_interval_ms * kNsPerMsInt;
  const uint64_t duration_ns = cfg_.stw_pause_duration_ms * kNsPerMsInt;
  const uint64_t phase_ns = arrival_ns % interval_ns;
  return (phase_ns < duration_ns) ? (duration_ns - phase_ns) : 0;
}

void SchedulerQueueStage::DrainCompletedLocked(uint64_t now_ns) {
  while (!in_flight_.empty() && in_flight_.front() <= now_ns) {
    in_flight_.pop_front();
  }
}

void SchedulerQueueStage::ProcessStage(const SimulatedPacket& pkt, uint64_t /*now_ns*/,
                                       std::vector<SimulatedPacket>& out_ready) {
  SimulatedPacket copy = pkt;
  const uint64_t t_arr = std::max(copy.timestamps.t4_ipc_delivered_ns, copy.ready_time_ns);
  copy.timestamps.t4_ipc_delivered_ns = t_arr;
  if (!cfg_.enabled) {
    copy.timestamps.t5_app_callback_ns = std::max(copy.timestamps.t5_app_callback_ns, t_arr);
    copy.ready_time_ns = copy.timestamps.t5_app_callback_ns;
    out_ready.push_back(copy);
    return;
  }

  DrainCompletedLocked(t_arr);
  uint64_t effective_arr = t_arr;
  if (cfg_.max_queue_depth > 0 && in_flight_.size() >= cfg_.max_queue_depth) {
    if (cfg_.overflow_policy == OverflowPolicy::kDropTail) {
      ++dropped_count_;
      return;
    }
    if (cfg_.overflow_policy == OverflowPolicy::kDropOldest) {
      in_flight_.pop_front();
      ++dropped_count_;
    } else {
      // kBlock: 先頭パケット完了までバックプレッシャ待機
      effective_arr = std::max(effective_arr, in_flight_.front());
      in_flight_.pop_front();
      ++blocked_count_;
    }
  }

  if (cfg_.contended_window_prob > 0.0 && cfg_.contended_window_dur_ms > 0) {
    if (t_arr >= contended_until_ns_) {
      std::uniform_real_distribution<double> uni(0.0, 1.0);
      in_contended_window_ = (uni(rng_) < std::clamp(cfg_.contended_window_prob, 0.0, 1.0));
      if (in_contended_window_) {
        contended_until_ns_ = t_arr + (cfg_.contended_window_dur_ms * kNsPerMsInt);
      }
    }
  }

  double jitter_us = SampleJitterUs();
  if (in_contended_window_ && cfg_.contended_latency_mult > 1.0) {
    jitter_us *= cfg_.contended_latency_mult;
  }
  uint64_t delay_ns = UsToNs(jitter_us) + ComputeStwPenaltyNs(effective_arr);
  if (!cold_start_done_ && cfg_.cold_start_penalty_ms > 0.0) {
    delay_ns += UsToNs(cfg_.cold_start_penalty_ms * 1000.0);
    cold_start_done_ = true;
  }

  // HoL 玉突き式: T_out = max(T_arr + d, T_prev_done + d_svc)
  const uint64_t svc_ns = UsToNs(cfg_.service_time_us);
  const uint64_t candidate_done = std::max(effective_arr + delay_ns, last_done_ns_ + svc_ns);
  const uint64_t t5 = std::max(copy.timestamps.t5_app_callback_ns, candidate_done);
  last_done_ns_ = t5;
  in_flight_.push_back(t5);

  copy.timestamps.t5_app_callback_ns = t5;
  copy.timestamps.sim_accumulated_delay_ns += (t5 >= t_arr) ? (t5 - t_arr) : 0;
  copy.ready_time_ns = t5;
  out_ready.push_back(copy);
}

void SchedulerQueueStage::FlushDueBatches(uint64_t now_ns,
                                          std::vector<SimulatedPacket>& /*out_ready*/) {
  DrainCompletedLocked(now_ns);
}

// ---- PlatformPipeline ----
PlatformPipeline::PlatformPipeline(const PlatformProfileConfig& cfg)
    : name_(cfg.name),
      stage_a_(std::make_unique<IngressBatchStage>(cfg.stage_a)),
      stage_b_(std::make_unique<RateAndVurFilterStage>(cfg.stage_b)),
      stage_c_(std::make_unique<IpcSerializationStage>(cfg.stage_c)),
      stage_d_(std::make_unique<SchedulerQueueStage>(cfg.stage_d)) {}

void PlatformPipeline::ProcessPacket(const SimulatedPacket& pkt, uint64_t now_ns,
                                     std::vector<SimulatedPacket>& out_ready) {
  std::vector<SimulatedPacket> buf_a{pkt};
  std::vector<SimulatedPacket> buf_b;
  std::vector<SimulatedPacket> buf_c;
  std::vector<SimulatedPacket> buf_d;
  RunStageOverVector(*stage_a_, buf_a, now_ns, buf_b);
  RunStageOverVector(*stage_b_, buf_b, now_ns, buf_c);
  RunStageOverVector(*stage_c_, buf_c, now_ns, buf_d);
  for (const auto& item : buf_d) {
    stage_d_->ProcessStage(item, now_ns, out_ready);
  }
}

void PlatformPipeline::FlushAllDue(uint64_t now_ns, std::vector<SimulatedPacket>& out_ready) {
  std::vector<SimulatedPacket> from_a;
  std::vector<SimulatedPacket> from_b;
  std::vector<SimulatedPacket> from_c;
  stage_a_->FlushDueBatches(now_ns, from_a);
  FlushStageIntoVector(*stage_b_, from_a, now_ns, from_b);
  FlushStageIntoVector(*stage_c_, from_b, now_ns, from_c);
  for (const auto& item : from_c) {
    stage_d_->ProcessStage(item, now_ns, out_ready);
  }
  stage_d_->FlushDueBatches(now_ns, out_ready);
}

void PlatformPipeline::SetStageEnabled(std::size_t stage_index, bool enabled) noexcept {
  switch (stage_index) {
    case 0:
      stage_a_->SetEnabled(enabled);
      break;
    case 1:
      stage_b_->SetEnabled(enabled);
      break;
    case 2:
      stage_c_->SetEnabled(enabled);
      break;
    case 3:
      stage_d_->SetEnabled(enabled);
      break;
    default:
      break;
  }
}

bool PlatformPipeline::IsStageEnabled(std::size_t stage_index) const noexcept {
  switch (stage_index) {
    case 0:
      return stage_a_->IsEnabled();
    case 1:
      return stage_b_->IsEnabled();
    case 2:
      return stage_c_->IsEnabled();
    case 3:
      return stage_d_->IsEnabled();
    default:
      return false;
  }
}

// ---- CompositePlatformPipeline ----
void CompositePlatformPipeline::AddPipeline(std::unique_ptr<PlatformPipeline> pipeline) {
  if (pipeline) {
    pipelines_.push_back(std::move(pipeline));
  }
}

void CompositePlatformPipeline::ProcessPacket(const SimulatedPacket& pkt, uint64_t now_ns,
                                              std::vector<SimulatedPacket>& out_ready) {
  std::vector<SimulatedPacket> current{pkt};
  std::vector<SimulatedPacket> next;
  for (auto& pipe : pipelines_) {
    next.clear();
    for (const auto& item : current) {
      pipe->ProcessPacket(item, now_ns, next);
    }
    current.swap(next);
    if (current.empty()) {
      return;
    }
  }
  out_ready.insert(out_ready.end(), current.begin(), current.end());
}

void CompositePlatformPipeline::FlushAllDue(uint64_t now_ns,
                                            std::vector<SimulatedPacket>& out_ready) {
  std::vector<SimulatedPacket> carried;
  std::vector<SimulatedPacket> next;
  for (auto& pipe : pipelines_) {
    next.clear();
    for (const auto& item : carried) {
      pipe->ProcessPacket(item, now_ns, next);
    }
    pipe->FlushAllDue(now_ns, next);
    carried.swap(next);
  }
  out_ready.insert(out_ready.end(), carried.begin(), carried.end());
}

}  // namespace anl::platform
