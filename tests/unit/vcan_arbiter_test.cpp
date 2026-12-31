#include <gtest/gtest.h>

#include "core/clock_strategy.hpp"
#include "transport/can_transport.hpp"
#include "transport/virtual_can_broker.hpp"

namespace {

using anl::core::VirtualClockStrategy;
using anl::transport::CanBusConfig;
using anl::transport::CanFormat;
using anl::transport::CanFrame;
using anl::transport::ComputeTheoreticalFrameSerializationNs;
using anl::transport::ValidateCanFrame;
using anl::transport::VirtualCanBroker;

TEST(VcanArbiterTest, ValidatesFrameBoundaries) {
  CanFrame classic;
  classic.format = CanFormat::kClassic;
  classic.can_id = 0x7FFU;
  classic.length = 8;
  EXPECT_TRUE(ValidateCanFrame(classic));

  classic.length = 9;
  EXPECT_FALSE(ValidateCanFrame(classic));

  CanFrame fd;
  fd.format = CanFormat::kFd;
  fd.can_id = 0x100U;
  fd.length = 64;
  fd.brs = true;
  EXPECT_TRUE(ValidateCanFrame(fd));
  fd.length = 65;
  EXPECT_FALSE(ValidateCanFrame(fd));

  CanFrame xl;
  xl.format = CanFormat::kXl;
  xl.can_id = 0x123U;
  xl.length = 2048;
  EXPECT_TRUE(ValidateCanFrame(xl));
  xl.length = 0;
  EXPECT_FALSE(ValidateCanFrame(xl));
  xl.length = 2049;
  EXPECT_FALSE(ValidateCanFrame(xl));
}

TEST(VcanArbiterTest, ArbitratesByAscendingCanIdAndAdvancesClock) {
  VirtualClockStrategy clk(1'000'000ULL);
  CanBusConfig cfg{500'000ULL, 2'000'000ULL, 10'000'000ULL};
  VirtualCanBroker broker(clk, cfg);
  broker.RegisterNode(1);
  broker.RegisterNode(2);

  CanFrame low_prio;
  low_prio.format = CanFormat::kClassic;
  low_prio.can_id = 0x300U;
  low_prio.length = 8;
  low_prio.timestamps.trace_id = 1;

  CanFrame high_prio;
  high_prio.format = CanFormat::kClassic;
  high_prio.can_id = 0x050U;
  high_prio.length = 8;
  high_prio.timestamps.trace_id = 2;

  CanFrame same_prio_second;
  same_prio_second.format = CanFormat::kFd;
  same_prio_second.can_id = 0x050U;
  same_prio_second.length = 32;
  same_prio_second.brs = true;
  same_prio_second.timestamps.trace_id = 3;

  EXPECT_TRUE(broker.Transmit(1, low_prio));
  EXPECT_TRUE(broker.Transmit(1, high_prio));
  EXPECT_TRUE(broker.Transmit(1, same_prio_second));
  EXPECT_EQ(broker.FlushArbitrated(), 3U);

  CanFrame rx1, rx2, rx3;
  ASSERT_TRUE(broker.Receive(2, rx1));
  ASSERT_TRUE(broker.Receive(2, rx2));
  ASSERT_TRUE(broker.Receive(2, rx3));
  EXPECT_EQ(rx1.timestamps.trace_id, 2U);  // 最小 ID が最先
  EXPECT_EQ(rx2.timestamps.trace_id, 3U);  // 同一 ID は FIFO
  EXPECT_EQ(rx3.timestamps.trace_id, 1U);  // 大 ID が最後

  EXPECT_TRUE(rx1.timestamps.IsMonotonic());
  EXPECT_LT(rx1.timestamps.t1_bus_rx_ns, rx2.timestamps.t1_bus_rx_ns);
  EXPECT_LT(rx2.timestamps.t1_bus_rx_ns, rx3.timestamps.t1_bus_rx_ns);
  EXPECT_FALSE(broker.Receive(1, rx1));  // 送信元へはエコーしない

  const uint64_t expected_ser = ComputeTheoreticalFrameSerializationNs(high_prio, cfg);
  EXPECT_EQ(rx1.timestamps.t1_bus_rx_ns - rx1.timestamps.t0_proto_tx_ns, expected_ser);
}

TEST(VcanArbiterTest, BrsReducesFdSerializationTime) {
  CanBusConfig cfg{500'000ULL, 4'000'000ULL, 10'000'000ULL};
  CanFrame no_brs;
  no_brs.format = CanFormat::kFd;
  no_brs.length = 64;
  no_brs.brs = false;

  CanFrame with_brs = no_brs;
  with_brs.brs = true;

  EXPECT_LT(ComputeTheoreticalFrameSerializationNs(with_brs, cfg),
            ComputeTheoreticalFrameSerializationNs(no_brs, cfg));
}

}  // namespace
