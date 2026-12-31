#include <gtest/gtest.h>

#include "core/clock_strategy.hpp"
#include "core/signal_envelope.hpp"
#include "core/trace_timestamps.hpp"

namespace {

using anl::core::ClockMode;
using anl::core::HashVssPath;
using anl::core::TraceTimestamps;
using anl::core::VirtualClockStrategy;

TEST(CoreClockTest, VirtualClockAdvancesMonotonically) {
  VirtualClockStrategy clk(1000);
  EXPECT_EQ(clk.Mode(), ClockMode::kVirtualAttributionOnly);
  EXPECT_EQ(clk.NowNs(), 1000ULL);

  clk.WaitUntilNs(500);  // 過去方向には戻らない
  EXPECT_EQ(clk.NowNs(), 1000ULL);

  clk.WaitUntilNs(2500);
  EXPECT_EQ(clk.NowNs(), 2500ULL);

  clk.AdvanceByNs(300);
  EXPECT_EQ(clk.NowNs(), 2800ULL);
}

TEST(CoreClockTest, TraceTimestampsMonotonicAndSegments) {
  TraceTimestamps ts;
  ts.t0_proto_tx_ns = 100;
  ts.t1_bus_rx_ns = 150;
  ts.t2_hal_ingress_ns = 170;
  ts.t3_ipc_ready_ns = 200;
  ts.t4_ipc_delivered_ns = 260;
  ts.t5_app_callback_ns = 310;

  EXPECT_TRUE(ts.IsMonotonic());
  EXPECT_EQ(ts.TotalLatencyNs(), 210ULL);
  EXPECT_EQ(ts.SegmentLatencyNs(0), 50ULL);
  EXPECT_EQ(ts.SegmentLatencyNs(1), 20ULL);
  EXPECT_EQ(ts.SegmentLatencyNs(2), 30ULL);
  EXPECT_EQ(ts.SegmentLatencyNs(3), 60ULL);
  EXPECT_EQ(ts.SegmentLatencyNs(4), 50ULL);
  EXPECT_EQ(ts.SegmentLatencyNs(5), 0ULL);

  ts.t3_ipc_ready_ns = 160;
  EXPECT_FALSE(ts.IsMonotonic());
}

TEST(CoreClockTest, HashVssPathIsDeterministicAndDistinct) {
  const uint64_t h1 = HashVssPath("Vehicle.Speed");
  const uint64_t h2 = HashVssPath("Vehicle.Speed");
  const uint64_t h3 = HashVssPath("Vehicle.Powertrain.ElectricMotor.Torque");
  EXPECT_EQ(h1, h2);
  EXPECT_NE(h1, h3);
}

}  // namespace
