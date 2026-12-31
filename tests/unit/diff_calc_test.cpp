#include <gtest/gtest.h>

#include "control/metrics_diff.hpp"
#include "profiling/exporters.hpp"

namespace {

TEST(DiffCalcTest, ComputesAbsoluteAndRelativeDeltas) {
  anl::profiling::MetricsSnapshot base;
  base.run_id = "run-base";
  base.scenario_id = "canfd_zcu_1722_someip";
  base.profile_name = "NativeBaseline";
  base.messages_per_sec = 1000.0;
  base.effective_payload_mbps = 4.0;
  base.header_overhead_ratio = 0.20;
  base.loss_rate = 0.0;
  base.total_latency.p50_us = 100.0;
  base.total_latency.p95_us = 150.0;
  base.total_latency.p99_us = 200.0;
  base.total_latency.max_us = 300.0;
  base.total_latency.mean_us = 110.0;
  base.segment_latency[0].p99_us = 80.0;
  base.segment_latency[4].p99_us = 0.0;  // ゼロ除算境界

  anl::profiling::MetricsSnapshot cand = base;
  cand.run_id = "run-cand";
  cand.profile_name = "AaosVhalCarService";
  cand.messages_per_sec = 800.0;
  cand.effective_payload_mbps = 3.2;
  cand.header_overhead_ratio = 0.25;
  cand.loss_rate = 0.02;
  cand.total_latency.p50_us = 150.0;
  cand.total_latency.p95_us = 300.0;
  cand.total_latency.p99_us = 500.0;
  cand.total_latency.max_us = 900.0;
  cand.total_latency.mean_us = 220.0;
  cand.segment_latency[0].p99_us = 100.0;
  cand.segment_latency[4].p99_us = 250.0;

  const auto diff = anl::control::ComputeMetricsDiff(base, cand);
  EXPECT_EQ(diff.baseline_run_id, "run-base");
  EXPECT_EQ(diff.candidate_run_id, "run-cand");
  EXPECT_DOUBLE_EQ(diff.total_latency.p50_delta_us, 50.0);
  EXPECT_DOUBLE_EQ(diff.total_latency.p50_delta_pct, 50.0);
  EXPECT_DOUBLE_EQ(diff.total_latency.p99_delta_us, 300.0);
  EXPECT_DOUBLE_EQ(diff.total_latency.p99_delta_pct, 150.0);
  EXPECT_DOUBLE_EQ(diff.messages_per_sec_delta, -200.0);
  EXPECT_DOUBLE_EQ(diff.messages_per_sec_delta_pct, -20.0);
  EXPECT_NEAR(diff.loss_rate_delta, 0.02, 1e-9);
  EXPECT_DOUBLE_EQ(diff.segment_latency[0].p99_delta_us, 20.0);
  EXPECT_DOUBLE_EQ(diff.segment_latency[0].p99_delta_pct, 25.0);
  EXPECT_DOUBLE_EQ(diff.segment_latency[4].p99_delta_us, 250.0);
  EXPECT_DOUBLE_EQ(diff.segment_latency[4].p99_delta_pct, 0.0);

  const std::string json = anl::control::SerializeMetricsDiffJson(diff);
  EXPECT_NE(json.find("\"baseline_run_id\": \"run-base\""), std::string::npos);
  EXPECT_NE(json.find("\"p99_delta_pct\": 150"), std::string::npos);
}

TEST(DiffCalcTest, SummaryJsonRoundTrip) {
  anl::profiling::MetricsSnapshot orig;
  orig.run_id = "rt-1";
  orig.scenario_id = "doip_uds_docan";
  orig.profile_name = "Qnx8IoSockRt";
  orig.sample_count = 24;
  orig.total_latency.p99_us = 412.5;
  orig.segment_latency[3].p50_us = 31.25;

  const std::string serialized = anl::profiling::SerializeSummaryJson(orig);
  ASSERT_FALSE(serialized.empty());

  anl::profiling::MetricsSnapshot parsed;
  std::string err;
  ASSERT_TRUE(anl::control::ParseSummaryJson(serialized, parsed, &err)) << err;
  EXPECT_EQ(parsed.run_id, orig.run_id);
  EXPECT_EQ(parsed.profile_name, orig.profile_name);
  EXPECT_EQ(parsed.sample_count, 24U);
  EXPECT_DOUBLE_EQ(parsed.total_latency.p99_us, 412.5);
  EXPECT_DOUBLE_EQ(parsed.segment_latency[3].p50_us, 31.25);
}

}  // namespace
