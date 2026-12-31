#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "platform/platform_presets.hpp"
#include "platform/platform_stage.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace {

using anl::platform::CompositePlatformPipeline;
using anl::platform::MakePresetConfig;
using anl::platform::PlatformPipeline;
using anl::platform::PresetId;
using anl::platform::SimulatedPacket;
using anl::profiling::MetricsAggregator;

TEST(PlatformPipelineTest, NativeBaselineAddsZeroDelayAcrossAllBoundaries) {
  PlatformPipeline pipe(MakePresetConfig(PresetId::kNativeBaseline, 1));
  std::vector<SimulatedPacket> out;
  for (uint64_t i = 0; i < 10; ++i) {
    SimulatedPacket pkt;
    pkt.timestamps.trace_id = i + 1;
    pkt.timestamps.payload_bytes = 64;
    pkt.timestamps.t0_proto_tx_ns = 1000 + i * 100;
    pkt.timestamps.t1_bus_rx_ns = pkt.timestamps.t0_proto_tx_ns;
    pkt.ready_time_ns = pkt.timestamps.t1_bus_rx_ns;
    pipe.ProcessPacket(pkt, pkt.ready_time_ns, out);
  }
  ASSERT_EQ(out.size(), 10U);
  for (const auto& p : out) {
    EXPECT_TRUE(p.timestamps.IsMonotonic());
    EXPECT_EQ(p.timestamps.TotalLatencyNs(), 0ULL);
    EXPECT_EQ(p.timestamps.sim_accumulated_delay_ns, 0ULL);
  }
}

TEST(PlatformPipelineTest, CompositePipelineChainsProfilesAndFeedsAggregator) {
  CompositePlatformPipeline composite;
  composite.AddPipeline(
      std::make_unique<PlatformPipeline>(MakePresetConfig(PresetId::kQnx8IoSockRt, 11)));
  composite.AddPipeline(
      std::make_unique<PlatformPipeline>(MakePresetConfig(PresetId::kHypervisorVirtioNet, 22)));
  composite.AddPipeline(
      std::make_unique<PlatformPipeline>(MakePresetConfig(PresetId::kAaosVhalCarService, 33)));
  EXPECT_EQ(composite.PipelineCount(), 3U);

  MetricsAggregator agg(512, "pipe-run", "B-2", "QNX+VirtIO+AAOS");
  std::vector<SimulatedPacket> out;
  for (uint64_t i = 0; i < 20; ++i) {
    SimulatedPacket pkt;
    pkt.timestamps.trace_id = i + 1;
    pkt.timestamps.signal_id = 1;
    pkt.timestamps.payload_bytes = 256;
    pkt.timestamps.wire_bytes = 300;
    pkt.timestamps.is_value_changed = true;
    // 100 Hz (= 10 ms) 間隔で送信
    pkt.timestamps.t0_proto_tx_ns = i * 15'000'000ULL;
    pkt.timestamps.t1_bus_rx_ns = pkt.timestamps.t0_proto_tx_ns + 5000ULL;
    pkt.ready_time_ns = pkt.timestamps.t1_bus_rx_ns;
    composite.ProcessPacket(pkt, pkt.ready_time_ns, out);
  }
  composite.FlushAllDue(400'000'000ULL, out);
  ASSERT_GT(out.size(), 0U);

  for (const auto& p : out) {
    EXPECT_TRUE(p.timestamps.IsMonotonic());
    EXPECT_GT(p.timestamps.TotalLatencyNs(), 0ULL);
    EXPECT_TRUE(agg.Record(p.timestamps));
  }
  agg.DrainOnce(512);
  const auto snap = agg.BuildSnapshot();
  EXPECT_EQ(snap.sample_count, out.size());
  EXPECT_GT(snap.total_latency.p50_us, 0.0);
}

}  // namespace
