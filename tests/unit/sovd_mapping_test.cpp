#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "adapters/soa_diag_xcp/sovd_uds_bridge.hpp"

namespace {

using anl::adapters::soa_diag_xcp::AdasisHorizonMessage;
using anl::adapters::soa_diag_xcp::DecodeAdasisHorizon;
using anl::adapters::soa_diag_xcp::EncodeAdasisHorizon;
using anl::adapters::soa_diag_xcp::MapSovdDataReadToUds;
using anl::adapters::soa_diag_xcp::MapSovdDataWriteToUds;
using anl::adapters::soa_diag_xcp::MapSovdFaultsReadToUds;
using anl::adapters::soa_diag_xcp::MapSovdOperationToUds;
using anl::adapters::soa_diag_xcp::MapUdsResponseToSovd;

TEST(SovdMappingTest, MapsReadWriteFaultsAndOperationsToUds) {
  const auto r_vin = MapSovdDataReadToUds("vin");
  EXPECT_TRUE(r_vin.valid);
  EXPECT_EQ(r_vin.did, 0xF190);
  EXPECT_EQ(r_vin.uds_request, (std::vector<uint8_t>{0x22, 0xF1, 0x90}));

  const auto r_bad = MapSovdDataReadToUds("unknown_field");
  EXPECT_FALSE(r_bad.valid);
  EXPECT_EQ(r_bad.http_error_status, 404);

  const auto w_ok = MapSovdDataWriteToUds("protected_cal", {0xAA, 0xBB});
  EXPECT_TRUE(w_ok.valid);
  EXPECT_EQ(w_ok.uds_request, (std::vector<uint8_t>{0x2E, 0x01, 0x00, 0xAA, 0xBB}));

  const auto w_empty = MapSovdDataWriteToUds("protected_cal", {});
  EXPECT_FALSE(w_empty.valid);
  EXPECT_EQ(w_empty.http_error_status, 400);

  const auto faults = MapSovdFaultsReadToUds();
  EXPECT_TRUE(faults.valid);
  EXPECT_EQ(faults.uds_request, (std::vector<uint8_t>{0x19, 0x02, 0xFF}));

  const auto op_ok = MapSovdOperationToUds("self_test");
  EXPECT_TRUE(op_ok.valid);
  EXPECT_EQ(op_ok.uds_request[0], 0x31);
  EXPECT_FALSE(MapSovdOperationToUds("invalid_op").valid);
}

TEST(SovdMappingTest, MapsUdsPositiveAndNegativeResponsesToHttp) {
  const auto pos = MapUdsResponseToSovd({0x62, 0xF1, 0x90, 'A', 'N', 'L'});
  EXPECT_TRUE(pos.is_positive);
  EXPECT_EQ(pos.http_status, 200);
  EXPECT_EQ(pos.decoded_value, "ANL");

  const auto nrc33 = MapUdsResponseToSovd({0x7F, 0x2E, 0x33});
  EXPECT_FALSE(nrc33.is_positive);
  EXPECT_EQ(nrc33.http_status, 403);
  EXPECT_EQ(nrc33.sovd_error_code, "security-access-denied");

  const auto nrc31 = MapUdsResponseToSovd({0x7F, 0x22, 0x31});
  EXPECT_EQ(nrc31.http_status, 404);

  const auto empty = MapUdsResponseToSovd({});
  EXPECT_EQ(empty.http_status, 504);
}

TEST(SovdMappingTest, AdasisHorizonCodecRoundTripAndValidation) {
  AdasisHorizonMessage msg;
  msg.path_id = 42;
  msg.offset_cm = 12500;
  msg.curvature_inv_m_e6 = -3500;
  msg.slope_deg_e2 = 450;
  msg.speed_limit_kph = 100;
  msg.ego_timestamp_ns = 987654321ULL;
  msg.extension_bytes = {0x11, 0x22, 0x33, 0x44};

  const auto encoded = EncodeAdasisHorizon(msg, 1024);
  EXPECT_EQ(encoded.size(), 1024U);

  AdasisHorizonMessage decoded;
  ASSERT_TRUE(DecodeAdasisHorizon(encoded, decoded));
  EXPECT_EQ(decoded.path_id, msg.path_id);
  EXPECT_EQ(decoded.offset_cm, msg.offset_cm);
  EXPECT_EQ(decoded.curvature_inv_m_e6, msg.curvature_inv_m_e6);
  EXPECT_EQ(decoded.slope_deg_e2, msg.slope_deg_e2);
  EXPECT_EQ(decoded.speed_limit_kph, msg.speed_limit_kph);
  EXPECT_EQ(decoded.extension_bytes, msg.extension_bytes);

  EXPECT_FALSE(DecodeAdasisHorizon({0x00, 0x01}, decoded));
}

}  // namespace
