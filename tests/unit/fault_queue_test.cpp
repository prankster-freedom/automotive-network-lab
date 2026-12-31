#include <gtest/gtest.h>

#include <vector>

#include "transport/fault_injection_queue.hpp"

namespace {

using anl::transport::FaultInjectionConfig;
using anl::transport::FaultInjectionQueue;

TEST(FaultQueueTest, DisabledPassesWithoutDelayOrLoss) {
  FaultInjectionQueue q(FaultInjectionConfig{});
  const auto d = q.Evaluate(1000, 128);
  EXPECT_FALSE(d.dropped);
  EXPECT_EQ(d.added_delay_ns, 0ULL);
  EXPECT_EQ(d.release_time_ns, 1000ULL);
}

TEST(FaultQueueTest, SameSeedReproducesLossAndJitterSequence) {
  FaultInjectionConfig cfg;
  cfg.enabled = true;
  cfg.seed = 20261231ULL;
  cfg.loss_probability = 0.25;
  cfg.fixed_delay_ns = 50'000ULL;
  cfg.max_jitter_ns = 20'000ULL;

  FaultInjectionQueue q1(cfg);
  FaultInjectionQueue q2(cfg);
  for (int i = 0; i < 64; ++i) {
    const auto d1 = q1.Evaluate(static_cast<uint64_t>(i) * 1000ULL, 64);
    const auto d2 = q2.Evaluate(static_cast<uint64_t>(i) * 1000ULL, 64);
    EXPECT_EQ(d1.dropped, d2.dropped);
    EXPECT_EQ(d1.added_delay_ns, d2.added_delay_ns);
    if (!d1.dropped) {
      EXPECT_GE(d1.added_delay_ns, cfg.fixed_delay_ns);
      EXPECT_LE(d1.added_delay_ns, cfg.fixed_delay_ns + cfg.max_jitter_ns);
    }
  }
  EXPECT_EQ(q1.TotalEvaluated(), 64ULL);
  EXPECT_GT(q1.TotalDropped(), 0ULL);
  EXPECT_EQ(q1.TotalDropped(), q2.TotalDropped());
}

TEST(FaultQueueTest, TokenBucketAppliesPacingDelayWhenExhausted) {
  FaultInjectionConfig cfg;
  cfg.enabled = true;
  cfg.bandwidth_limit_bps = 8'000'000ULL;  // 1 MB/s = 1 B/ns? いや 1000 B/ms
  cfg.burst_capacity_bytes = 1000;

  FaultInjectionQueue q(cfg);
  const auto first = q.Evaluate(1'000'000ULL, 1000);
  EXPECT_FALSE(first.dropped);
  EXPECT_EQ(first.added_delay_ns, 0ULL);

  // 同時刻にもう 500 B 送信すると 0.5 ms (= 500,000 ns) のペーシング遅延が付与される
  const auto second = q.Evaluate(1'000'000ULL, 500);
  EXPECT_FALSE(second.dropped);
  EXPECT_EQ(second.added_delay_ns, 500'000ULL);
}

TEST(FaultQueueTest, UpdateConfigChangesBehaviorDynamically) {
  FaultInjectionQueue q(FaultInjectionConfig{});
  FaultInjectionConfig drop_all;
  drop_all.enabled = true;
  drop_all.loss_probability = 1.0;
  q.UpdateConfig(drop_all);
  EXPECT_TRUE(q.Evaluate(0, 32).dropped);
}

}  // namespace
