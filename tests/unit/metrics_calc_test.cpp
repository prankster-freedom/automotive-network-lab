#include <gtest/gtest.h>

#include "core/trace_timestamps.hpp"
#include "profiling/exporters.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace {

using anl::core::TraceTimestamps;
using anl::profiling::MetricsAggregator;
using anl::profiling::SerializeSummaryJson;

TEST(MetricsCalcTest, ComputesPercentilesOverheadLossAndJitter) {
  MetricsAggregator agg(256, "run-1", "A-1", "NativeBaseline");
  agg.SetRunDurationSec(1.0);

  // 100 件（10 us 〜 1000 us の線形分布）＋ ドロップ 25 件
  for (uint64_t i = 1; i <= 100; ++i) {
    TraceTimestamps ts;
    ts.trace_id = i;
    ts.payload_bytes = 60;
    ts.wire_bytes = 100;  // ヘッダ 40 B / 100 B = 40%
    ts.t0_proto_tx_ns = i * 1'000'000ULL;
    ts.t1_bus_rx_ns = ts.t0_proto_tx_ns + (i * 2'000ULL);
    ts.t2_hal_ingress_ns = ts.t1_bus_rx_ns + (i * 1'000ULL);
    ts.t3_ipc_ready_ns = ts.t2_hal_ingress_ns + (i * 1'000ULL);
    ts.t4_ipc_delivered_ns = ts.t3_ipc_ready_ns + (i * 3'000ULL);
    ts.t5_app_callback_ns = ts.t4_ipc_delivered_ns + (i * 3'000ULL);  // 合計 i * 10 us
    ASSERT_TRUE(agg.Record(ts));
  }
  for (uint64_t i = 101; i <= 125; ++i) {
    TraceTimestamps ts;
    ts.trace_id = i;
    ts.dropped = true;
    ASSERT_TRUE(agg.Record(ts));
  }

  EXPECT_EQ(agg.DrainOnce(256), 125U);
  const auto snap = agg.BuildSnapshot();
  EXPECT_EQ(snap.sample_count, 100ULL);
  EXPECT_EQ(snap.dropped_count, 25ULL);
  EXPECT_NEAR(snap.loss_rate, 0.20, 1e-6);
  EXPECT_NEAR(snap.header_overhead_ratio, 0.40, 1e-6);
  EXPECT_NEAR(snap.messages_per_sec, 100.0, 1e-6);
  EXPECT_NEAR(snap.effective_payload_mbps, (100.0 * 60.0 * 8.0) / 1'000'000.0, 1e-9);
  EXPECT_NEAR(snap.total_latency.min_us, 10.0, 0.5);
  EXPECT_NEAR(snap.total_latency.p50_us, 500.0, 15.0);
  EXPECT_NEAR(snap.total_latency.max_us, 1000.0, 10.0);
  EXPECT_GT(snap.total_latency.iqr_us, 400.0);
  EXPECT_GT(snap.total_latency.rfc3550_jitter_us, 0.0);

  const std::string json = SerializeSummaryJson(snap);
  EXPECT_NE(json.find("\"run_id\": \"run-1\""), std::string::npos);
  EXPECT_NE(json.find("\"segment_latency\""), std::string::npos);
  EXPECT_NE(json.find("\"latency_histogram\""), std::string::npos);
  EXPECT_NE(json.find("\"p90_us\""), std::string::npos);
  EXPECT_NE(json.find("\"p9999_us\""), std::string::npos);
  EXPECT_FALSE(snap.latency_histogram.empty());
  EXPECT_NEAR(snap.latency_histogram.back().cumulative_pct, 100.0, 1e-6);
  EXPECT_NEAR(snap.latency_histogram.back().ccdf_pct, 0.0, 1e-6);
}

TEST(MetricsCalcTest, PreservesZeroLatencyAndTracksWarmupDeadlineAndMonotonicity) {
  MetricsAggregator agg(128, "run-2", "B-2", "NativeBaseline");
  agg.SetRunDurationSec(1.0);
  agg.SetWarmupSamples(2);
  agg.SetDeadlineUs(50.0);

  // ウォームアップ 2 件（除外される）
  for (uint64_t i = 1; i <= 2; ++i) {
    TraceTimestamps ts;
    ts.trace_id = i;
    ts.t0_proto_tx_ns = i * 1'000'000ULL;
    ts.t5_app_callback_ns = ts.t0_proto_tx_ns + 999'000ULL;
    ts.FillRemainingFrom(ts.t0_proto_tx_ns);
    ASSERT_TRUE(agg.Record(ts));
  }

  // ゼロ遅延サンプル 2 件（0.0 us として正確に保持される）
  for (uint64_t i = 3; i <= 4; ++i) {
    TraceTimestamps ts;
    ts.trace_id = i;
    ts.payload_bytes = 16;
    ts.wire_bytes = 24;
    const uint64_t base = i * 1'000'000ULL;
    ts.t0_proto_tx_ns = base;
    ts.t1_bus_rx_ns = base;
    ts.t2_hal_ingress_ns = base;
    ts.t3_ipc_ready_ns = base;
    ts.t4_ipc_delivered_ns = base;
    ts.t5_app_callback_ns = base;
    ASSERT_TRUE(agg.Record(ts));
  }

  // デッドライン超過サンプル 1 件（100 us > 50 us）＋ 単調性違反 1 件（T2 < T1）
  {
    TraceTimestamps ts;
    ts.trace_id = 5;
    ts.payload_bytes = 16;
    ts.wire_bytes = 24;
    const uint64_t base = 5'000'000ULL;
    ts.t0_proto_tx_ns = base;
    ts.t1_bus_rx_ns = base + 30'000ULL;
    ts.t2_hal_ingress_ns = base + 20'000ULL;  // 非単調
    ts.t3_ipc_ready_ns = base + 50'000ULL;
    ts.t4_ipc_delivered_ns = base + 75'000ULL;
    ts.t5_app_callback_ns = base + 100'000ULL;
    ASSERT_TRUE(agg.Record(ts));
  }

  EXPECT_EQ(agg.DrainOnce(128), 5U);
  const auto snap = agg.BuildSnapshot();
  EXPECT_EQ(snap.warmup_skipped_count, 2ULL);
  EXPECT_EQ(snap.sample_count, 3ULL);
  EXPECT_EQ(snap.non_monotonic_count, 1ULL);
  EXPECT_DOUBLE_EQ(snap.deadline_us, 50.0);
  EXPECT_EQ(snap.deadline_miss_count, 1ULL);
  EXPECT_NEAR(snap.deadline_miss_rate, 1.0 / 3.0, 1e-6);
  EXPECT_DOUBLE_EQ(snap.total_latency.min_us, 0.0);
  EXPECT_DOUBLE_EQ(snap.segment_latency[0].min_us, 0.0);
}

}  // namespace
