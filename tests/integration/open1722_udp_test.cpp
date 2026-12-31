#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "adapters/someip_avtp/open1722_udp_adapter.hpp"
#include "core/clock_strategy.hpp"

namespace avtp = anl::adapters::someip_avtp;

TEST(Open1722UdpTest, NtscfImmediateAndTscfBatchTransfer) {
  anl::core::VirtualClockStrategy clock;

  // NTSCF 即時転送
  avtp::Open1722UdpAdapter rx_nt(&clock);
  avtp::Open1722UdpAdapter tx_nt(&clock);
  avtp::Open1722AdapterConfig rx_cfg;
  rx_cfg.mode = avtp::AvtpStreamMode::kNtscf;
  rx_cfg.local_addr = {"127.0.0.20", 0};
  ASSERT_TRUE(rx_nt.ConfigureDirect(rx_cfg));
  ASSERT_TRUE(rx_nt.Start());

  avtp::Open1722AdapterConfig tx_cfg;
  tx_cfg.mode = avtp::AvtpStreamMode::kNtscf;
  tx_cfg.local_addr = {"127.0.0.10", 0};
  tx_cfg.remote_addr = {"127.0.0.20", rx_nt.BoundPort()};
  ASSERT_TRUE(tx_nt.ConfigureDirect(tx_cfg));
  ASSERT_TRUE(tx_nt.Start());

  anl::transport::CanFrame f;
  f.format = anl::transport::CanFormat::kFd;
  f.can_id = 0x321;
  f.brs = true;
  f.length = 16;
  f.data[0] = std::byte{0x42};
  f.timestamps.t0_proto_tx_ns = clock.NowNs();
  ASSERT_TRUE(tx_nt.SendCanFrame(f));

  std::vector<avtp::AvtpUdpEnvelope> nt_pkts;
  ASSERT_EQ(rx_nt.PollReceiveAll(nt_pkts), 1U);
  EXPECT_EQ(nt_pkts[0].mode, avtp::AvtpStreamMode::kNtscf);
  ASSERT_EQ(nt_pkts[0].can_frames.size(), 1U);
  EXPECT_EQ(nt_pkts[0].can_frames[0].can_id, 0x321U);
  EXPECT_TRUE(nt_pkts[0].can_frames[0].timestamps.IsMonotonic());

  tx_nt.Stop();
  rx_nt.Stop();

  // TSCF バッチ集約転送（4 フレーム → 1 UDP パケット）
  avtp::Open1722UdpAdapter rx_ts(&clock);
  avtp::Open1722UdpAdapter tx_ts(&clock);
  rx_cfg.mode = avtp::AvtpStreamMode::kTscf;
  ASSERT_TRUE(rx_ts.ConfigureDirect(rx_cfg));
  ASSERT_TRUE(rx_ts.Start());

  tx_cfg.mode = avtp::AvtpStreamMode::kTscf;
  tx_cfg.tscf_batch_size = 4;
  tx_cfg.remote_addr = {"127.0.0.20", rx_ts.BoundPort()};
  ASSERT_TRUE(tx_ts.ConfigureDirect(tx_cfg));
  ASSERT_TRUE(tx_ts.Start());

  for (uint32_t i = 0; i < 4; ++i) {
    anl::transport::CanFrame bf;
    bf.format = anl::transport::CanFormat::kXl;
    bf.can_id = 0x100 + i;
    bf.sdt = 0x05;
    bf.length = 128;
    bf.data[0] = static_cast<std::byte>(i + 1);
    bf.timestamps.t0_proto_tx_ns = clock.NowNs();
    ASSERT_TRUE(tx_ts.SendCanFrame(bf));
  }

  std::vector<avtp::AvtpUdpEnvelope> ts_pkts;
  ASSERT_EQ(rx_ts.PollReceiveAll(ts_pkts), 1U);
  EXPECT_EQ(ts_pkts[0].mode, avtp::AvtpStreamMode::kTscf);
  ASSERT_EQ(ts_pkts[0].can_frames.size(), 4U);
  EXPECT_EQ(rx_ts.SequenceGapCount(), 0U);

  tx_ts.Stop();
  rx_ts.Stop();
}
