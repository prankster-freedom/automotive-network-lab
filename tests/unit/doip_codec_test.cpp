#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>

#include "adapters/can_uds_doip/doip_codec.hpp"

namespace doip = anl::adapters::can_uds_doip;

TEST(DoipCodecTest, HeaderValidationAndErrorCodes) {
  std::array<std::byte, 64> buf{};
  const std::size_t n = doip::EncodeDoipHeader(doip::kDoipVersion2025,
                                               doip::DoipPayloadType::kVehicleIdRequest, 0, buf);
  ASSERT_EQ(n, doip::kDoipHeaderSize);

  doip::DoipHeader hdr;
  EXPECT_EQ(doip::DecodeDoipHeader(std::span<const std::byte>(buf.data(), 4), hdr),
            doip::DoipDecodeStatus::kIncomplete);
  EXPECT_EQ(doip::DecodeDoipHeader(std::span<const std::byte>(buf.data(), n), hdr),
            doip::DoipDecodeStatus::kOk);
  EXPECT_EQ(hdr.protocol_version, doip::kDoipVersion2025);
  EXPECT_EQ(hdr.inverse_version, static_cast<uint8_t>(~doip::kDoipVersion2025));

  // 反転バージョン破損
  buf[1] = static_cast<std::byte>(0x00);
  EXPECT_EQ(doip::DecodeDoipHeader(std::span<const std::byte>(buf.data(), n), hdr),
            doip::DoipDecodeStatus::kInvalidHeaderPattern);

  // 未知ペイロード型
  buf[0] = static_cast<std::byte>(doip::kDoipVersion2025);
  buf[1] = static_cast<std::byte>(~doip::kDoipVersion2025);
  buf[2] = static_cast<std::byte>(0x99);
  buf[3] = static_cast<std::byte>(0x99);
  EXPECT_EQ(doip::DecodeDoipHeader(std::span<const std::byte>(buf.data(), n), hdr),
            doip::DoipDecodeStatus::kUnknownPayloadType);

  // 最大長超過
  buf[2] = static_cast<std::byte>(0x80);
  buf[3] = static_cast<std::byte>(0x01);
  buf[4] = static_cast<std::byte>(0x00);
  buf[5] = static_cast<std::byte>(0x01);
  buf[6] = static_cast<std::byte>(0x00);
  buf[7] = static_cast<std::byte>(0x00);
  EXPECT_EQ(doip::DecodeDoipHeader(std::span<const std::byte>(buf.data(), n), hdr),
            doip::DoipDecodeStatus::kMessageTooLarge);
}

TEST(DoipCodecTest, RoundTripVehicleAndRoutingMessages) {
  std::array<std::byte, 128> buf{};
  doip::VehicleAnnouncement ann;
  std::memcpy(ann.vin.data(), "ANL2026TESTVIN001", 17);
  ann.logical_address = 0x0123;
  ann.eid = {1, 2, 3, 4, 5, 6};
  ann.gid = {7, 8, 9, 10, 11, 12};
  ann.further_action = 0x10;

  const std::size_t ann_len = doip::EncodeVehicleAnnouncement(ann, buf);
  ASSERT_EQ(ann_len, doip::kDoipHeaderSize + 32);
  doip::VehicleAnnouncement ann_out;
  EXPECT_EQ(doip::DecodeVehicleAnnouncement(
                std::span<const std::byte>(buf.data() + doip::kDoipHeaderSize, 32), ann_out),
            doip::DoipDecodeStatus::kOk);
  EXPECT_EQ(ann_out.vin, ann.vin);
  EXPECT_EQ(ann_out.logical_address, 0x0123);
  EXPECT_EQ(ann_out.eid, ann.eid);
  EXPECT_EQ(ann_out.further_action, 0x10);

  doip::RoutingActivationRequest ra_req{0x0E80, 0x00, 0};
  const std::size_t ra_len = doip::EncodeRoutingActivationRequest(ra_req, buf);
  ASSERT_EQ(ra_len, doip::kDoipHeaderSize + 7);
  doip::RoutingActivationRequest ra_req_out;
  EXPECT_EQ(doip::DecodeRoutingActivationRequest(
                std::span<const std::byte>(buf.data() + doip::kDoipHeaderSize, 7), ra_req_out),
            doip::DoipDecodeStatus::kOk);
  EXPECT_EQ(ra_req_out.source_address, 0x0E80);

  doip::RoutingActivationResponse ra_resp{
      0x0E80, 0x0100, static_cast<uint8_t>(doip::DoipRoutingResponseCode::kSuccessfullyActivated),
      0};
  const std::size_t resp_len = doip::EncodeRoutingActivationResponse(ra_resp, buf);
  ASSERT_EQ(resp_len, doip::kDoipHeaderSize + 9);
  doip::RoutingActivationResponse ra_resp_out;
  EXPECT_EQ(doip::DecodeRoutingActivationResponse(
                std::span<const std::byte>(buf.data() + doip::kDoipHeaderSize, 9), ra_resp_out),
            doip::DoipDecodeStatus::kOk);
  EXPECT_EQ(ra_resp_out.response_code, 0x10);
}

TEST(DoipCodecTest, RoundTripDiagnosticAndAck) {
  std::array<std::byte, 256> buf{};
  const std::vector<std::byte> uds = {std::byte{0x22}, std::byte{0xF1}, std::byte{0x90}};
  const std::size_t len = doip::EncodeDiagnosticMessage(0x0E80, 0x0100, uds, buf);
  ASSERT_EQ(len, doip::kDoipHeaderSize + 7);

  doip::DiagnosticMessageView view;
  EXPECT_EQ(doip::DecodeDiagnosticMessage(
                std::span<const std::byte>(buf.data() + doip::kDoipHeaderSize, 7), view),
            doip::DoipDecodeStatus::kOk);
  EXPECT_EQ(view.source_address, 0x0E80);
  EXPECT_EQ(view.target_address, 0x0100);
  ASSERT_EQ(view.uds_payload.size(), 3U);
  EXPECT_EQ(view.uds_payload[0], std::byte{0x22});

  doip::DiagnosticAck ack{0x0100, 0x0E80,
                          static_cast<uint8_t>(doip::DoipDiagNackCode::kInvalidSourceAddress)};
  const std::size_t ack_len = doip::EncodeDiagnosticAck(false, ack, buf);
  ASSERT_EQ(ack_len, doip::kDoipHeaderSize + 5);
  doip::DiagnosticAck ack_out;
  EXPECT_EQ(doip::DecodeDiagnosticAck(
                std::span<const std::byte>(buf.data() + doip::kDoipHeaderSize, 5), ack_out),
            doip::DoipDecodeStatus::kOk);
  EXPECT_EQ(ack_out.ack_code, 0x02);
}
