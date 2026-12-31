#include <gtest/gtest.h>

#include "core/clock_strategy.hpp"
#include "core/process_metrics.hpp"

namespace {

using anl::core::ProcessResourceSampler;
using anl::core::RealTimeHybridSpinClock;
using anl::core::RunClockSelfDiagnostics;

TEST(ClockDiagTest, SelfDiagnosticsReturnsValidMetadata) {
  const auto diag = RunClockSelfDiagnostics(false);
  EXPECT_FALSE(diag.platform_name.empty());
  EXPECT_GT(diag.clock_frequency_hz, 0ULL);
  EXPECT_GT(diag.uncertainty_tick_ns, 0ULL);
  EXPECT_GE(diag.p99_call_cost_ns, diag.median_call_cost_ns);
}

TEST(ClockDiagTest, HybridSpinClockAdvancesRealTime) {
  RealTimeHybridSpinClock clk;
  EXPECT_GT(clk.Diagnostics().clock_frequency_hz, 0ULL);
  const uint64_t t0 = clk.NowNs();
  clk.AdvanceByNs(2'000'000ULL);  // 2 ms
  const uint64_t t1 = clk.NowNs();
  EXPECT_GE(t1 - t0, 1'800'000ULL);
}

TEST(ClockDiagTest, ProcessResourceSamplerReportsMemoryAndNonNegativeCpu) {
  ProcessResourceSampler sampler;
  const auto snap = sampler.Sample();
  EXPECT_GE(snap.cpu_percent, 0.0);
  EXPECT_GT(snap.working_set_bytes, 0ULL);
}

}  // namespace
