#include <gtest/gtest.h>

#include "adapters/grpc_vhal/vhal_property_engine.hpp"

namespace {

using anl::adapters::grpc_vhal::kLargeParcelableThresholdBytes;
using anl::adapters::grpc_vhal::VhalPropertyEngine;
using anl::adapters::grpc_vhal::VhalPropertyValue;
using anl::adapters::grpc_vhal::VhalStatusCode;
using anl::adapters::grpc_vhal::VhalSubscriptionState;
namespace prop = anl::adapters::grpc_vhal::vhal_prop;
namespace area = anl::adapters::grpc_vhal::vhal_area;

TEST(VhalPropertyTest, DefaultConfigsContainRepresentativeSevenProperties) {
  VhalPropertyEngine engine;
  const auto configs = engine.GetAllPropConfigs();
  EXPECT_EQ(configs.size(), 7U);

  anl::adapters::grpc_vhal::VhalPropertyConfig cfg;
  EXPECT_TRUE(engine.FindConfig(prop::kInfoVin, cfg));
  EXPECT_TRUE(engine.FindConfig(prop::kGearSelection, cfg));
  EXPECT_TRUE(engine.FindConfig(prop::kCurrentGear, cfg));
  EXPECT_TRUE(engine.FindConfig(prop::kPerfVehicleSpeed, cfg));
  EXPECT_TRUE(engine.FindConfig(prop::kEvBatteryLevel, cfg));
  EXPECT_TRUE(engine.FindConfig(prop::kClusterNavigationState, cfg));
  EXPECT_TRUE(engine.FindConfig(prop::kHvacTemperatureSet, cfg));
}

TEST(VhalPropertyTest, RejectsReadOnlyWriteAndOutOfRangeHvacTemperature) {
  VhalPropertyEngine engine;

  VhalPropertyValue ro;
  ro.prop_id = prop::kPerfVehicleSpeed;
  ro.area_id = area::kGlobal;
  ro.float_values = {30.0f};
  const auto ro_res = engine.SetValue(ro, false);
  EXPECT_EQ(ro_res.status, VhalStatusCode::kAccessDenied);

  // bypass_read_only=true なら車両バス注入として受け入れる
  const auto inject_res = engine.SetValue(ro, true);
  EXPECT_EQ(inject_res.status, VhalStatusCode::kOk);

  VhalPropertyValue bad_hvac;
  bad_hvac.prop_id = prop::kHvacTemperatureSet;
  bad_hvac.area_id = area::kSeatRow1Left;
  bad_hvac.float_values = {45.0f};
  EXPECT_EQ(engine.SetValue(bad_hvac, false).status, VhalStatusCode::kInvalidArg);

  VhalPropertyValue ok_hvac = bad_hvac;
  ok_hvac.float_values = {22.5f};
  EXPECT_EQ(engine.SetValue(ok_hvac, false).status, VhalStatusCode::kOk);
  const auto got = engine.GetValue(prop::kHvacTemperatureSet, area::kSeatRow1Left);
  EXPECT_EQ(got.status, VhalStatusCode::kOk);
  ASSERT_EQ(got.value.float_values.size(), 1U);
  EXPECT_FLOAT_EQ(got.value.float_values[0], 22.5f);
}

TEST(VhalPropertyTest, ClampsSampleRateAndEnforcesVurSuppression) {
  VhalPropertyEngine engine;
  VhalSubscriptionState sub_vur_on;
  ASSERT_EQ(engine.ConfigureSubscription(prop::kPerfVehicleSpeed, area::kGlobal, 500.0f, true,
                                         sub_vur_on),
            VhalStatusCode::kOk);
  EXPECT_LE(sub_vur_on.clamped_rate_hz, 100.0f);
  EXPECT_GE(sub_vur_on.clamped_rate_hz, 1.0f);

  VhalPropertyValue v1;
  v1.prop_id = prop::kPerfVehicleSpeed;
  v1.area_id = area::kGlobal;
  v1.timestamp_ns = 1'000'000LL;
  v1.float_values = {16.67f};
  EXPECT_TRUE(engine.ShouldEmitEvent(sub_vur_on, v1));

  // 同一値かつ間隔経過済み → VUR により抑制
  VhalPropertyValue v2 = v1;
  v2.timestamp_ns = 25'000'000LL;
  EXPECT_FALSE(engine.ShouldEmitEvent(sub_vur_on, v2));
  EXPECT_EQ(engine.Stats().vur_filtered_count, 1U);

  // 短時間連打（初回 emit 1ms から 10ms 未満）→ レート制限により抑制
  VhalPropertyValue v3 = v1;
  v3.timestamp_ns = 5'000'000LL;
  v3.float_values = {20.0f};
  EXPECT_FALSE(engine.ShouldEmitEvent(sub_vur_on, v3));
  EXPECT_EQ(engine.Stats().rate_limited_count, 1U);

  // 十分時間経過＋値変化 → 配送
  VhalPropertyValue v4 = v1;
  v4.timestamp_ns = 20'000'000LL;
  v4.float_values = {22.0f};
  EXPECT_TRUE(engine.ShouldEmitEvent(sub_vur_on, v4));

  // VUR 無効時は同一値でも時間間隔を満たせば配送
  VhalSubscriptionState sub_vur_off;
  ASSERT_EQ(engine.ConfigureSubscription(prop::kPerfVehicleSpeed, area::kGlobal, 100.0f, false,
                                         sub_vur_off),
            VhalStatusCode::kOk);
  EXPECT_TRUE(engine.ShouldEmitEvent(sub_vur_off, v1));
  EXPECT_TRUE(engine.ShouldEmitEvent(sub_vur_off, v2));
}

TEST(VhalPropertyTest, MarksLargeParcelableAtOrAboveThreshold) {
  VhalPropertyEngine engine;
  VhalSubscriptionState sub;
  ASSERT_EQ(
      engine.ConfigureSubscription(prop::kClusterNavigationState, area::kGlobal, 10.0f, true, sub),
      VhalStatusCode::kOk);

  VhalPropertyValue small_val;
  small_val.prop_id = prop::kClusterNavigationState;
  small_val.area_id = area::kGlobal;
  small_val.timestamp_ns = 1'000'000LL;
  small_val.byte_values.assign(512, 0x11);
  EXPECT_LT(VhalPropertyEngine::EstimateParcelBytes(small_val), kLargeParcelableThresholdBytes);
  EXPECT_TRUE(engine.ShouldEmitEvent(sub, small_val));
  EXPECT_EQ(engine.Stats().shm_large_parcelable_count, 0U);

  VhalPropertyValue big_val;
  big_val.prop_id = prop::kClusterNavigationState;
  big_val.area_id = area::kGlobal;
  big_val.timestamp_ns = 200'000'000LL;
  big_val.byte_values.assign(8192, 0xAA);
  EXPECT_GE(VhalPropertyEngine::EstimateParcelBytes(big_val), kLargeParcelableThresholdBytes);
  EXPECT_TRUE(engine.ShouldEmitEvent(sub, big_val));
  EXPECT_EQ(engine.Stats().shm_large_parcelable_count, 1U);
}

}  // namespace
