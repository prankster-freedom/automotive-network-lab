#include <gtest/gtest.h>

#include <vector>

#include "platform/platform_stage.hpp"

namespace {

using anl::platform::IngressBatchStage;
using anl::platform::IpcSerializationStage;
using anl::platform::OverflowPolicy;
using anl::platform::RateAndVurFilterStage;
using anl::platform::SchedulerQueueStage;
using anl::platform::SimulatedPacket;
using anl::platform::StageAConfig;
using anl::platform::StageBConfig;
using anl::platform::StageCConfig;
using anl::platform::StageDConfig;

SimulatedPacket MakePacket(uint64_t trace_id, uint64_t t0_ns, uint32_t payload_bytes,
                           bool changed = true) {
  SimulatedPacket pkt;
  pkt.timestamps.trace_id = trace_id;
  pkt.timestamps.signal_id = 1;
  pkt.timestamps.payload_bytes = payload_bytes;
  pkt.timestamps.wire_bytes = payload_bytes + 8;
  pkt.timestamps.is_value_changed = changed;
  pkt.timestamps.t0_proto_tx_ns = t0_ns;
  pkt.timestamps.t1_bus_rx_ns = t0_ns;
  pkt.ready_time_ns = t0_ns;
  return pkt;
}

TEST(PlatformStageTest, StageABatchesByBudgetAndTimeout) {
  StageAConfig cfg;
  cfg.enabled = true;
  cfg.ingress_base_us = 10.0;
  cfg.rx_batch_budget_pkts = 3;
  cfg.rx_batch_timeout_us = 500;
  IngressBatchStage stage(cfg);

  std::vector<SimulatedPacket> out;
  stage.ProcessStage(MakePacket(1, 0, 16), 0, out);
  stage.ProcessStage(MakePacket(2, 1000, 16), 1000, out);
  EXPECT_TRUE(out.empty());

  stage.ProcessStage(MakePacket(3, 2000, 16), 2000, out);
  ASSERT_EQ(out.size(), 3U);
  for (const auto& p : out) {
    EXPECT_GE(p.timestamps.t2_hal_ingress_ns, 12'000ULL);
  }

  out.clear();
  stage.ProcessStage(MakePacket(4, 10'000, 16), 10'000, out);
  EXPECT_TRUE(out.empty());
  stage.FlushDueBatches(600'000, out);
  ASSERT_EQ(out.size(), 1U);
  EXPECT_GE(out[0].timestamps.t2_hal_ingress_ns, 610'000ULL);
}

TEST(PlatformStageTest, StageBAppliesVurAndRateLimit) {
  StageBConfig cfg;
  cfg.enabled = true;
  cfg.min_interval_us = 10'000;  // 100 Hz
  cfg.enable_vur_filter = true;
  RateAndVurFilterStage stage(cfg);

  std::vector<SimulatedPacket> out;
  auto p1 = MakePacket(1, 0, 8, true);
  p1.timestamps.t2_hal_ingress_ns = 1'000'000ULL;
  p1.ready_time_ns = 1'000'000ULL;
  stage.ProcessStage(p1, 1'000'000ULL, out);
  EXPECT_EQ(out.size(), 1U);

  auto p2 = MakePacket(2, 0, 8, false);  // 値不変 -> VUR 間引き
  p2.timestamps.t2_hal_ingress_ns = 20'000'000ULL;
  p2.ready_time_ns = 20'000'000ULL;
  stage.ProcessStage(p2, 20'000'000ULL, out);
  EXPECT_EQ(out.size(), 1U);

  auto p3 = MakePacket(3, 0, 8, true);  // 間隔不足 -> レート制限
  p3.timestamps.t2_hal_ingress_ns = 5'000'000ULL;
  p3.ready_time_ns = 5'000'000ULL;
  stage.ProcessStage(p3, 5'000'000ULL, out);
  EXPECT_EQ(out.size(), 1U);
  EXPECT_EQ(stage.FilteredCount(), 2ULL);
}

TEST(PlatformStageTest, StageCSplitsLargePayloadIntoChunks) {
  StageCConfig cfg;
  cfg.enabled = true;
  cfg.ipc_hops = 1;
  cfg.ipc_base_per_hop_us = 10.0;
  cfg.max_chunk_payload_bytes = 496;  // Linux RPMsg 相当
  IpcSerializationStage stage(cfg);

  auto pkt = MakePacket(1, 0, 1200);
  pkt.timestamps.t3_ipc_ready_ns = 5000;
  pkt.ready_time_ns = 5000;
  std::vector<SimulatedPacket> out;
  stage.ProcessStage(pkt, 5000, out);

  ASSERT_EQ(out.size(), 3U);
  EXPECT_EQ(out[0].timestamps.payload_bytes, 496U);
  EXPECT_EQ(out[1].timestamps.payload_bytes, 496U);
  EXPECT_EQ(out[2].timestamps.payload_bytes, 208U);
  EXPECT_EQ(out[0].chunk_count, 3U);
  EXPECT_LT(out[0].timestamps.t4_ipc_delivered_ns, out[1].timestamps.t4_ipc_delivered_ns);
  EXPECT_LT(out[1].timestamps.t4_ipc_delivered_ns, out[2].timestamps.t4_ipc_delivered_ns);
}

TEST(PlatformStageTest, StageDAppliesHolQueueAndOverflowDropTail) {
  StageDConfig cfg;
  cfg.enabled = true;
  cfg.max_queue_depth = 2;
  cfg.overflow_policy = OverflowPolicy::kDropTail;
  cfg.service_time_us = 100.0;  // 100,000 ns
  SchedulerQueueStage stage(cfg);

  std::vector<SimulatedPacket> out;
  for (uint64_t i = 1; i <= 3; ++i) {
    auto pkt = MakePacket(i, 0, 32);
    pkt.timestamps.t4_ipc_delivered_ns = 1000;
    pkt.ready_time_ns = 1000;
    stage.ProcessStage(pkt, 1000, out);
  }
  EXPECT_EQ(out.size(), 2U);
  EXPECT_EQ(stage.DroppedCount(), 1ULL);
  // HoL により 2 件目は 1 件目完了 + 100 us 以上
  EXPECT_GE(out[1].timestamps.t5_app_callback_ns,
            out[0].timestamps.t5_app_callback_ns + 100'000ULL);
}

}  // namespace
