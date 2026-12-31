#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "adapters/sec_v2c/secoc_pqc_crypto.hpp"
#include "adapters/sec_v2c/vss_mqtt_uprotocol.hpp"

namespace {

using anl::adapters::sec_v2c::DecodeUMessage;
using anl::adapters::sec_v2c::EncodeUMessage;
using anl::adapters::sec_v2c::FormatUUri;
using anl::adapters::sec_v2c::ParseUUri;
using anl::adapters::sec_v2c::PqcSigAlgorithm;
using anl::adapters::sec_v2c::RunPqcSignatureBenchmark;
using anl::adapters::sec_v2c::UProtocolMessage;
using anl::adapters::sec_v2c::UProtocolUri;

TEST(PqcSizeTest, ComparesEcdsaP256AndMlDsa44SignaturesAndDocanFrames) {
  const std::vector<uint8_t> ota_digest(64, 0xAB);

  const auto p256 = RunPqcSignatureBenchmark(PqcSigAlgorithm::kEcdsaP256, ota_digest);
  ASSERT_TRUE(p256.ok) << p256.error;
  EXPECT_TRUE(p256.verified);
  EXPECT_GE(p256.signature_bytes, 64U);
  EXPECT_LE(p256.signature_bytes, 75U);

  const auto mldsa = RunPqcSignatureBenchmark(PqcSigAlgorithm::kMlDsa44, ota_digest);
  ASSERT_TRUE(mldsa.ok) << mldsa.error;
  EXPECT_TRUE(mldsa.verified);
  EXPECT_EQ(mldsa.signature_bytes, 2420U);

  // ML-DSA-44 (2,420 B) は DoCAN Classic (7 B/CF) で 340+ フレーム分割が発生することを確認
  EXPECT_GT(mldsa.docan_classic_frames, 340U);
  EXPECT_LT(p256.docan_classic_frames, 15U);
  EXPECT_GT(mldsa.docan_fd_frames, p256.docan_fd_frames);
}

TEST(PqcSizeTest, UProtocolUriAndMessageRoundTrip) {
  UProtocolUri uri{"vehicle.tcu", 0x00010002, 2, 0x800A};
  const std::string formatted = FormatUUri(uri);
  UProtocolUri parsed;
  ASSERT_TRUE(ParseUUri(formatted, parsed));
  EXPECT_EQ(parsed.authority_name, uri.authority_name);
  EXPECT_EQ(parsed.ue_id, uri.ue_id);
  EXPECT_EQ(parsed.ue_version_major, uri.ue_version_major);
  EXPECT_EQ(parsed.resource_id, uri.resource_id);
  EXPECT_FALSE(ParseUUri("http://invalid", parsed));

  UProtocolMessage msg;
  msg.id = "u-100";
  msg.source = uri;
  msg.sink = {"cloud.v2c", 0x00020001, 1, 0x0001};
  msg.vss_path = "Vehicle.Powertrain.TractionBattery.StateOfCharge.Current";
  msg.priority = 5;
  msg.payload = {0x01, 0x02, 0x03, 0x04};

  const auto wire = EncodeUMessage(msg);
  UProtocolMessage decoded;
  ASSERT_TRUE(DecodeUMessage(wire, decoded));
  EXPECT_EQ(decoded.id, msg.id);
  EXPECT_EQ(decoded.vss_path, msg.vss_path);
  EXPECT_EQ(decoded.priority, msg.priority);
  EXPECT_EQ(decoded.payload, msg.payload);
  EXPECT_FALSE(DecodeUMessage({0x00, 0x01}, decoded));
}

}  // namespace
