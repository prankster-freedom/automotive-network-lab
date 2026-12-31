#include <gtest/gtest.h>

#include "adapters/soa_diag_xcp/xcplite_adapter.hpp"

namespace {

TEST(XcpDaqTest, UdpConnectGetStatusAndDaqTrigger) {
  anl::adapters::soa_diag_xcp::XcpliteAdapter adapter;
  anl::adapters::soa_diag_xcp::XcpUdpRunConfig cfg;
  cfg.server_port = 5567;
  cfg.daq_event_count = 16;
  cfg.timeout_ms = 2000;

  const auto res = adapter.RunUdpConnectAndDaq(cfg);
  EXPECT_TRUE(res.server_started) << res.error;
  EXPECT_TRUE(res.connect_ack) << res.error;
  EXPECT_TRUE(res.status_ack) << res.error;
  EXPECT_TRUE(res.disconnect_ack) << res.error;
  EXPECT_EQ(res.daq_triggered_count, 16U);
  EXPECT_GE(res.traces.size(), 18U);
  for (const auto& ts : res.traces) {
    EXPECT_TRUE(ts.IsMonotonic());
  }
}

}  // namespace
