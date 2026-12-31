#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "adapters/can_uds_doip/can_uds_doip_adapters.hpp"
#include "adapters/someip_avtp/open1722_udp_adapter.hpp"
#include "core/clock_strategy.hpp"
#include "gateway/gateway_router.hpp"
#include "platform/platform_stage.hpp"
#include "profiling/metrics_aggregator.hpp"

TEST(GwBridgeTest, CanFdToOpen1722NtscfAndTscfBridge) {
  anl::core::VirtualClockStrategy clock;
  anl::adapters::can_uds_doip::CanBusAdapter can_src(&clock);
  anl::adapters::someip_avtp::Open1722UdpAdapter avtp_rx(&clock);
  anl::adapters::someip_avtp::Open1722UdpAdapter avtp_tx(&clock);

  anl::gateway::AdapterNodeConfig can_cfg;
  can_cfg.protocol_id = "can_fd_xl";
  can_cfg.nominal_bitrate_bps = 500'000ULL;
  can_cfg.data_bitrate_bps = 2'000'000ULL;
  ASSERT_TRUE(can_src.Configure(can_cfg));
  ASSERT_TRUE(can_src.Start());

  anl::adapters::someip_avtp::Open1722AdapterConfig rx_cfg;
  rx_cfg.mode = anl::adapters::someip_avtp::AvtpStreamMode::kTscf;
  rx_cfg.local_addr = {"127.0.0.20", 0};
  ASSERT_TRUE(avtp_rx.ConfigureDirect(rx_cfg));
  ASSERT_TRUE(avtp_rx.Start());

  anl::adapters::someip_avtp::Open1722AdapterConfig tx_cfg;
  tx_cfg.mode = anl::adapters::someip_avtp::AvtpStreamMode::kTscf;
  tx_cfg.tscf_batch_size = 2;
  tx_cfg.local_addr = {"127.0.0.10", 0};
  tx_cfg.remote_addr = {"127.0.0.20", avtp_rx.BoundPort()};
  ASSERT_TRUE(avtp_tx.ConfigureDirect(tx_cfg));
  ASSERT_TRUE(avtp_tx.Start());

  anl::platform::StageAConfig sa;
  sa.enabled = true;
  sa.ingress_base_us = 15.0;
  anl::platform::IngressBatchStage zcu_stage(sa);
  anl::profiling::MetricsAggregator agg(128, "gw", "bridge", "NativeBaseline");

  anl::gateway::GatewayRouter router(&clock);
  ASSERT_TRUE(router.AttachAdapter("can", &can_src));
  ASSERT_TRUE(router.AttachAdapter("avtp", &avtp_tx));
  ASSERT_TRUE(router.AddRoute({"can", "avtp", "", &zcu_stage, &agg}));

  std::vector<std::byte> payload(32, std::byte{0x77});
  for (uint64_t i = 0; i < 4; ++i) {
    anl::core::SignalEnvelope env;
    env.vss_path = "Vehicle.Powertrain.Motor.Current";
    env.vss_path_hash = 0x100 + i;
    env.trace_id = i + 1;
    env.timestamps.trace_id = i + 1;
    env.timestamps.payload_bytes = 32;
    env.timestamps.t0_proto_tx_ns = clock.NowNs();
    env.payload = payload;
    ASSERT_TRUE(can_src.Publish(env));
    clock.AdvanceByNs(200'000ULL);
  }

  EXPECT_EQ(can_src.FlushAndDispatch(), 4U);
  EXPECT_EQ(router.RoutedCount(), 4U);
  EXPECT_EQ(agg.DrainOnce(), 4U);

  std::vector<anl::adapters::someip_avtp::AvtpUdpEnvelope> pkts;
  ASSERT_GE(avtp_rx.PollReceiveAll(pkts), 2U);
  std::size_t total_frames = 0;
  for (const auto& p : pkts) {
    EXPECT_EQ(p.mode, anl::adapters::someip_avtp::AvtpStreamMode::kTscf);
    total_frames += p.can_frames.size();
  }
  EXPECT_EQ(total_frames, 4U);

  avtp_tx.Stop();
  avtp_rx.Stop();
  can_src.Stop();
}
