#include <gtest/gtest.h>

#include <vector>

#include "platform/platform_presets.hpp"
#include "platform/platform_stage.hpp"

namespace {

using anl::platform::AllPresetIds;
using anl::platform::CdfPoint;
using anl::platform::EvaluateEmpiricalCdfUs;
using anl::platform::JitterDistType;
using anl::platform::MakePresetConfig;
using anl::platform::PlatformPipeline;
using anl::platform::PresetId;
using anl::platform::SimulatedPacket;
using anl::platform::TryParsePresetId;
using anl::platform::ValidateEmpiricalCdf;

TEST(ProfileCdfTest, ValidatesAndInterpolatesEmpiricalCdf) {
  const std::vector<CdfPoint> valid = {{0.0, 10.0}, {0.5, 30.0}, {1.0, 110.0}};
  EXPECT_TRUE(ValidateEmpiricalCdf(valid));
  EXPECT_DOUBLE_EQ(EvaluateEmpiricalCdfUs(valid, 0.0), 10.0);
  EXPECT_DOUBLE_EQ(EvaluateEmpiricalCdfUs(valid, 0.25), 20.0);
  EXPECT_DOUBLE_EQ(EvaluateEmpiricalCdfUs(valid, 0.5), 30.0);
  EXPECT_DOUBLE_EQ(EvaluateEmpiricalCdfUs(valid, 0.75), 70.0);
  EXPECT_DOUBLE_EQ(EvaluateEmpiricalCdfUs(valid, 1.0), 110.0);

  const std::vector<CdfPoint> non_monotonic = {{0.0, 50.0}, {0.5, 20.0}, {1.0, 100.0}};
  EXPECT_FALSE(ValidateEmpiricalCdf(non_monotonic));

  const std::vector<CdfPoint> bad_bounds = {{0.1, 10.0}, {1.0, 100.0}};
  EXPECT_FALSE(ValidateEmpiricalCdf(bad_bounds));
}

TEST(ProfileCdfTest, AllSevenPresetsExistAndParse) {
  const auto ids = AllPresetIds();
  ASSERT_EQ(ids.size(), 7U);
  for (const auto id : ids) {
    const auto cfg = MakePresetConfig(id, 42);
    PresetId parsed{};
    EXPECT_TRUE(TryParsePresetId(cfg.name, parsed));
    EXPECT_EQ(parsed, id);
  }
}

TEST(ProfileCdfTest, SameSeedYieldsIdenticalStageDDistribution) {
  auto cfg = MakePresetConfig(PresetId::kHypervisorVirtioNet, 98765);
  PlatformPipeline p1(cfg);
  PlatformPipeline p2(cfg);

  for (uint64_t i = 0; i < 32; ++i) {
    SimulatedPacket pkt;
    pkt.timestamps.trace_id = i + 1;
    pkt.timestamps.signal_id = 1;
    pkt.timestamps.payload_bytes = 64;
    pkt.timestamps.t0_proto_tx_ns = i * 1'000'000ULL;
    pkt.timestamps.t1_bus_rx_ns = pkt.timestamps.t0_proto_tx_ns;
    pkt.ready_time_ns = pkt.timestamps.t0_proto_tx_ns;

    std::vector<SimulatedPacket> o1;
    std::vector<SimulatedPacket> o2;
    p1.ProcessPacket(pkt, pkt.ready_time_ns, o1);
    p2.ProcessPacket(pkt, pkt.ready_time_ns, o2);
    p1.FlushAllDue(pkt.ready_time_ns + 500'000ULL, o1);
    p2.FlushAllDue(pkt.ready_time_ns + 500'000ULL, o2);
    ASSERT_EQ(o1.size(), o2.size());
    for (std::size_t k = 0; k < o1.size(); ++k) {
      EXPECT_EQ(o1[k].timestamps.t5_app_callback_ns, o2[k].timestamps.t5_app_callback_ns);
    }
  }
}

}  // namespace
