#include "transport/fault_injection_queue.hpp"

#include <algorithm>

namespace anl::transport {

FaultInjectionQueue::FaultInjectionQueue(FaultInjectionConfig cfg)
    : cfg_(cfg), rng_(cfg.seed), tokens_bytes_(static_cast<double>(cfg.burst_capacity_bytes)) {}

void FaultInjectionQueue::UpdateConfig(const FaultInjectionConfig& cfg) {
  std::lock_guard<std::mutex> lock(mutex_);
  const bool seed_changed = (cfg_.seed != cfg.seed);
  cfg_ = cfg;
  if (seed_changed) {
    rng_.seed(cfg.seed);
  }
  tokens_bytes_ = std::min(tokens_bytes_, static_cast<double>(cfg_.burst_capacity_bytes));
  if (cfg_.burst_capacity_bytes > 0 && tokens_bytes_ <= 0.0) {
    tokens_bytes_ = static_cast<double>(cfg_.burst_capacity_bytes);
  }
}

FaultInjectionConfig FaultInjectionQueue::Config() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return cfg_;
}

void FaultInjectionQueue::RefillTokensLocked(uint64_t now_ns) noexcept {
  if (cfg_.bandwidth_limit_bps == 0) {
    return;
  }
  if (last_refill_ns_ == 0 || now_ns <= last_refill_ns_) {
    last_refill_ns_ = now_ns;
    return;
  }
  const double elapsed_sec = static_cast<double>(now_ns - last_refill_ns_) * 1e-9;
  const double bytes_per_sec = static_cast<double>(cfg_.bandwidth_limit_bps) / 8.0;
  const double added = elapsed_sec * bytes_per_sec;
  tokens_bytes_ = std::min(static_cast<double>(cfg_.burst_capacity_bytes), tokens_bytes_ + added);
  last_refill_ns_ = now_ns;
}

FaultDecision FaultInjectionQueue::Evaluate(uint64_t now_ns, std::size_t packet_bytes) {
  std::lock_guard<std::mutex> lock(mutex_);
  ++total_evaluated_;
  FaultDecision decision;
  decision.release_time_ns = now_ns;
  if (!cfg_.enabled) {
    return decision;
  }

  const double clamped_loss = std::clamp(cfg_.loss_probability, 0.0, 1.0);
  if (clamped_loss > 0.0) {
    std::uniform_real_distribution<double> loss_dist(0.0, 1.0);
    if (loss_dist(rng_) < clamped_loss) {
      decision.dropped = true;
      ++total_dropped_;
      return decision;
    }
  }

  uint64_t jitter_ns = 0;
  if (cfg_.max_jitter_ns > 0) {
    std::uniform_int_distribution<uint64_t> jit_dist(0, cfg_.max_jitter_ns);
    jitter_ns = jit_dist(rng_);
  }

  uint64_t pacing_delay_ns = 0;
  if (cfg_.bandwidth_limit_bps > 0) {
    RefillTokensLocked(now_ns);
    const double need = static_cast<double>(packet_bytes);
    if (tokens_bytes_ >= need) {
      tokens_bytes_ -= need;
    } else {
      const double deficit = need - tokens_bytes_;
      const double bytes_per_sec = static_cast<double>(cfg_.bandwidth_limit_bps) / 8.0;
      pacing_delay_ns = static_cast<uint64_t>((deficit / bytes_per_sec) * 1e9);
      tokens_bytes_ = 0.0;
    }
  }

  decision.added_delay_ns = cfg_.fixed_delay_ns + jitter_ns + pacing_delay_ns;
  decision.release_time_ns = now_ns + decision.added_delay_ns;
  return decision;
}

}  // namespace anl::transport
