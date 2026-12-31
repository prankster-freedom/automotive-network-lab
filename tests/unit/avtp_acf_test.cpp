#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <span>

#include "adapters/someip_avtp/avtp_acf_codec.hpp"

namespace avtp = anl::adapters::someip_avtp;

TEST(AvtpAcfTest, NtscfRoundTripCanFdAndCanXl) {
  avtp::AvtpUdpEnvelope env;
  env.encapsulation_seq_no = 7;
  env.mode = avtp::AvtpStreamMode::kNtscf;
  env.avtp_sequence_num = 12;
  env.stream_id = 0x0102030405060708ULL;

  anl::transport::CanFrame fd;
  fd.format = anl::transport::CanFormat::kFd;
  fd.can_id = 0x123;
  fd.brs = true;
  fd.length = 11;  // 非 4 バイト境界（パディング検証）
  for (std::size_t i = 0; i < fd.length; ++i) {
    fd.data[i] = static_cast<std::byte>(0x10 + i);
  }
  fd.timestamps.t0_proto_tx_ns = 123456ULL;

  anl::transport::CanFrame xl;
  xl.format = anl::transport::CanFormat::kXl;
  xl.can_id = 0x0AB;
  xl.vcid = 3;
  xl.sdt = 0x05;
  xl.sec = true;
  xl.acceptance_field = 0x11223344U;
  xl.length = 100;
  for (std::size_t i = 0; i < xl.length; ++i) {
    xl.data[i] = static_cast<std::byte>(0xA0 ^ i);
  }
  xl.timestamps.t0_proto_tx_ns = 789012ULL;

  env.can_frames.push_back(fd);
  env.can_frames.push_back(xl);

  std::array<std::byte, 2048> wire{};
  const std::size_t n = avtp::EncodeAvtpUdpAcfPacket(env, wire);
  ASSERT_GT(n, 0U);

  avtp::AvtpUdpEnvelope decoded;
  EXPECT_EQ(avtp::DecodeAvtpUdpAcfPacket(std::span<const std::byte>(wire.data(), n), decoded),
            avtp::AvtpDecodeStatus::kOk);
  EXPECT_EQ(decoded.encapsulation_seq_no, 7U);
  EXPECT_EQ(decoded.mode, avtp::AvtpStreamMode::kNtscf);
  EXPECT_EQ(decoded.avtp_sequence_num, 12U);
  EXPECT_EQ(decoded.stream_id, 0x0102030405060708ULL);
  ASSERT_EQ(decoded.can_frames.size(), 2U);

  EXPECT_EQ(decoded.can_frames[0].format, anl::transport::CanFormat::kFd);
  EXPECT_EQ(decoded.can_frames[0].can_id, 0x123U);
  EXPECT_TRUE(decoded.can_frames[0].brs);
  EXPECT_EQ(decoded.can_frames[0].length, 11U);
  EXPECT_EQ(decoded.can_frames[0].data[10], static_cast<std::byte>(0x1A));

  EXPECT_EQ(decoded.can_frames[1].format, anl::transport::CanFormat::kXl);
  EXPECT_EQ(decoded.can_frames[1].can_id, 0x0ABU);
  EXPECT_EQ(decoded.can_frames[1].vcid, 3U);
  EXPECT_EQ(decoded.can_frames[1].sdt, 0x05U);
  EXPECT_TRUE(decoded.can_frames[1].sec);
  EXPECT_EQ(decoded.can_frames[1].acceptance_field, 0x11223344U);
  EXPECT_EQ(decoded.can_frames[1].length, 100U);
}

TEST(AvtpAcfTest, TscfRoundTripAndErrorDetection) {
  avtp::AvtpUdpEnvelope env;
  env.mode = avtp::AvtpStreamMode::kTscf;
  env.avtp_sequence_num = 255;
  env.avtp_timestamp_ns = 0x12345678ULL;
  for (uint32_t i = 0; i < 3; ++i) {
    anl::transport::CanFrame f;
    f.format = anl::transport::CanFormat::kClassic;
    f.can_id = 0x200 + i;
    f.length = 8;
    f.data[0] = static_cast<std::byte>(i);
    env.can_frames.push_back(f);
  }
  std::array<std::byte, 512> wire{};
  const std::size_t n = avtp::EncodeAvtpUdpAcfPacket(env, wire);
  ASSERT_GT(n, 0U);

  avtp::AvtpUdpEnvelope decoded;
  EXPECT_EQ(avtp::DecodeAvtpUdpAcfPacket(std::span<const std::byte>(wire.data(), n), decoded),
            avtp::AvtpDecodeStatus::kOk);
  EXPECT_EQ(decoded.mode, avtp::AvtpStreamMode::kTscf);
  EXPECT_EQ(decoded.avtp_timestamp_ns, 0x12345678ULL);
  ASSERT_EQ(decoded.can_frames.size(), 3U);

  // 切り詰めバッファ
  EXPECT_EQ(avtp::DecodeAvtpUdpAcfPacket(std::span<const std::byte>(wire.data(), n - 2), decoded),
            avtp::AvtpDecodeStatus::kTruncated);

  // 不正 subtype
  wire[4] = static_cast<std::byte>(0x7F);
  EXPECT_EQ(avtp::DecodeAvtpUdpAcfPacket(std::span<const std::byte>(wire.data(), n), decoded),
            avtp::AvtpDecodeStatus::kInvalidSubtype);

  // シーケンス番号ラップアラウンドと欠番判定
  EXPECT_FALSE(avtp::HasSequenceGap(255, 0));
  EXPECT_TRUE(avtp::HasSequenceGap(10, 12));
}
