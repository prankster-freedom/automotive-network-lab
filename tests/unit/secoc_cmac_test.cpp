#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "adapters/sec_v2c/bus_slot_models.hpp"
#include "adapters/sec_v2c/secoc_pqc_crypto.hpp"

namespace {

using anl::adapters::sec_v2c::CanAuthMode;
using anl::adapters::sec_v2c::ComputeLinFrameDurationUs;
using anl::adapters::sec_v2c::ComputeLinSlotWaitUs;
using anl::adapters::sec_v2c::ComputePlcaCycleDelayUs;
using anl::adapters::sec_v2c::EvaluateTsnSlot;
using anl::adapters::sec_v2c::SecOcAuthenticator;
using anl::adapters::sec_v2c::SecOcConfig;

TEST(SecOcCmacTest, AuthenticateVerifyAndDetectTamperAndReplay) {
  SecOcConfig cfg;
  cfg.key = {0x2B, 0x7E, 0x15, 0x16, 0x28, 0xAE, 0xD2, 0xA6,
             0xAB, 0xF7, 0x15, 0x88, 0x09, 0xCF, 0x4F, 0x3C};
  cfg.data_id = 0x0240;
  cfg.freshness_trunc_bytes = 2;
  cfg.mac_trunc_bytes = 4;
  cfg.mode = CanAuthMode::kSecOc;

  const std::vector<uint8_t> payload = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
  const auto auth = SecOcAuthenticator::Authenticate(cfg, payload, 100);
  ASSERT_TRUE(auth.ok) << auth.error;
  EXPECT_EQ(auth.auth_overhead_bytes, 6U);
  EXPECT_EQ(auth.secured_pdu.size(), payload.size() + 6U);

  // 正常検証
  const auto ok_res = SecOcAuthenticator::Verify(cfg, auth.secured_pdu, 99);
  EXPECT_TRUE(ok_res.authentic) << ok_res.error;
  EXPECT_EQ(ok_res.extracted_freshness, 100U);
  EXPECT_EQ(ok_res.payload, payload);

  // リプレイ検出（同一または旧 Freshness Value）
  const auto replay_res = SecOcAuthenticator::Verify(cfg, auth.secured_pdu, 100);
  EXPECT_FALSE(replay_res.authentic);
  EXPECT_TRUE(replay_res.replay_detected);

  // ペイロード 1 bit 改ざん検出
  auto tampered = auth.secured_pdu;
  tampered[0] ^= 0x01;
  const auto tamper_res = SecOcAuthenticator::Verify(cfg, tampered, 99);
  EXPECT_FALSE(tamper_res.authentic);
  EXPECT_TRUE(tamper_res.mac_mismatch);

  // CANsec L2 モード（32 B 級オーバーヘッド）との比較
  SecOcConfig cansec_cfg = cfg;
  cansec_cfg.mode = CanAuthMode::kCanSec;
  const auto cs_auth = SecOcAuthenticator::Authenticate(cansec_cfg, payload, 101);
  ASSERT_TRUE(cs_auth.ok) << cs_auth.error;
  EXPECT_GT(cs_auth.auth_overhead_bytes, auth.auth_overhead_bytes);
  const auto cs_ver = SecOcAuthenticator::Verify(cansec_cfg, cs_auth.secured_pdu, 100);
  EXPECT_TRUE(cs_ver.authentic);
  EXPECT_EQ(cs_ver.payload, payload);
}

TEST(SecOcCmacTest, LinPlcaAndTsnLogicalSlotModels) {
  const double lin_dur = ComputeLinFrameDurationUs(8);
  EXPECT_GT(lin_dur, 8000.0);
  EXPECT_DOUBLE_EQ(ComputeLinSlotWaitUs(3, 1), 20'000.0);

  const double plca_n0 = ComputePlcaCycleDelayUs(0, 128, 7);
  const double plca_n4 = ComputePlcaCycleDelayUs(4, 128, 7);
  EXPECT_GT(plca_n4, plca_n0);

  // TSN Qbv: 優先ゲート開放窓内 (50 us < 200 us) で高優先は即時送信、低優先はゲート終了まで待機
  const auto hi = EvaluateTsnSlot(true, 256, 50);
  const auto lo = EvaluateTsnSlot(false, 256, 50);
  EXPECT_TRUE(hi.admitted_in_current_window);
  EXPECT_DOUBLE_EQ(hi.wait_delay_us, 0.0);
  EXPECT_FALSE(lo.admitted_in_current_window);
  EXPECT_DOUBLE_EQ(lo.wait_delay_us, 150.0);
}

}  // namespace
