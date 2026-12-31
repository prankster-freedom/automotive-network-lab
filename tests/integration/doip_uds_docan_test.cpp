#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "adapters/can_uds_doip/can_uds_doip_adapters.hpp"
#include "adapters/can_uds_doip/uds_isotp_node.hpp"
#include "core/clock_strategy.hpp"
#include "transport/virtual_can_broker.hpp"

namespace diag = anl::adapters::can_uds_doip;

namespace {

void Pump(anl::transport::VirtualCanBroker& broker, anl::core::VirtualClockStrategy& clock,
          diag::UdsClientNode& client, diag::UdsServerNode& server, int max_steps = 150) {
  for (int i = 0; i < max_steps; ++i) {
    client.Poll();
    server.Poll();
    (void)broker.FlushArbitrated();
    anl::transport::CanFrame rx;
    while (broker.Receive(2, rx)) {
      server.OnCanFrame(rx);
    }
    while (broker.Receive(1, rx)) {
      client.OnCanFrame(rx);
    }
    if (client.HasResponse()) {
      break;
    }
    clock.AdvanceByNs(1'000'000ULL);
  }
}

}  // namespace

TEST(DoipUdsDocanTest, EndToEndDiscoveryActivationAndRdbi) {
  anl::core::VirtualClockStrategy clock;
  diag::DoipUdsGatewayAdapter gw(&clock);
  anl::gateway::AdapterNodeConfig cfg;
  cfg.protocol_id = "can_uds_doip";
  cfg.output_dir = std::string(ANL_SOURCE_DIR) + "/work/test/doip_uds_docan";
  ASSERT_TRUE(gw.Configure(cfg));
  ASSERT_TRUE(gw.Start());

  // 正常系: ReadDataByIdentifier (VIN 0xF190: 17 B → ISO-TP マルチフレーム)
  const auto ok_res = gw.ExecuteScenarioTransaction({0x22, 0xF1, 0x90}, 0x0E80, 0x0100, true);
  EXPECT_TRUE(ok_res.discovery_ok);
  EXPECT_TRUE(ok_res.routing_activated);
  ASSERT_GE(ok_res.uds_response.size(), 20U);
  EXPECT_EQ(ok_res.uds_response[0], 0x62);
  EXPECT_EQ(ok_res.uds_response[1], 0xF1);
  EXPECT_EQ(ok_res.uds_response[2], 0x90);
  ASSERT_FALSE(ok_res.traces.empty());
  EXPECT_TRUE(ok_res.traces.front().IsMonotonic());

  // 異常系: ルーティング未有効化 SA による診断要求は Negative ACK (0x02)
  const auto nack_res = gw.ExecuteScenarioTransaction({0x22, 0xF1, 0x90}, 0x0E80, 0x0100, false);
  EXPECT_TRUE(nack_res.diag_neg_ack);
  EXPECT_EQ(nack_res.diag_ack_code,
            static_cast<uint8_t>(diag::DoipDiagNackCode::kInvalidSourceAddress));

  gw.Stop();
}

TEST(DoipUdsDocanTest, SecurityAccessAndProtectedDidFaultCases) {
  anl::core::VirtualClockStrategy clock;
  anl::transport::VirtualCanBroker broker(clock);
  broker.RegisterNode(1);
  broker.RegisterNode(2);

  diag::UdsServerNode server(broker, clock, 2, 0x7E0, 0x7E8, 0x7DF);
  diag::UdsClientNode client(broker, clock, 1, 0x7E0, 0x7E8, 0x7DF);

  // 未認証のまま保護 DID 0x0100 へ書込 → NRC 0x33
  ASSERT_TRUE(client.SendRawRequest({0x2E, 0x01, 0x00, 0xAA, 0xBB}));
  Pump(broker, clock, client, server);
  ASSERT_TRUE(client.HasResponse());
  ASSERT_EQ(client.LastResponse().size(), 3U);
  EXPECT_EQ(client.LastResponse()[0], 0x7F);
  EXPECT_EQ(client.LastResponse()[2], 0x33);

  // Extended Session (0x10 0x03)
  ASSERT_TRUE(client.SendRawRequest({0x10, 0x03}));
  Pump(broker, clock, client, server);
  ASSERT_TRUE(client.HasResponse());
  EXPECT_EQ(client.LastResponse()[0], 0x50);

  // Seed 取得 (0x27 0x01)
  ASSERT_TRUE(client.SendRawRequest({0x27, 0x01}));
  Pump(broker, clock, client, server);
  ASSERT_TRUE(client.HasResponse());
  EXPECT_EQ(client.LastResponse()[0], 0x67);

  // 不正鍵送信 (0x27 0x02) → NRC 0x35
  ASSERT_TRUE(client.SendRawRequest({0x27, 0x02, 0x00, 0x00, 0x00, 0x00}));
  Pump(broker, clock, client, server);
  ASSERT_TRUE(client.HasResponse());
  EXPECT_EQ(client.LastResponse()[0], 0x7F);
  EXPECT_EQ(client.LastResponse()[2], 0x35);

  // ブルートフォース対策待ち時間を進めて正当鍵送信
  clock.AdvanceByNs(1'500'000'000ULL);
  ASSERT_TRUE(client.SendRawRequest({0x27, 0x01}));
  Pump(broker, clock, client, server);
  ASSERT_TRUE(client.HasResponse());
  EXPECT_EQ(client.LastResponse()[0], 0x67);

  ASSERT_TRUE(client.SendRawRequest({0x27, 0x02, 0xED, 0xCB, 0xA9, 0x87}));
  Pump(broker, clock, client, server);
  ASSERT_TRUE(client.HasResponse());
  EXPECT_EQ(client.LastResponse()[0], 0x67);

  // 認証後は保護 DID 0x0100 へのマルチフレーム書込（80 B）成功
  std::vector<uint8_t> long_write = {0x2E, 0x01, 0x00};
  for (uint8_t i = 0; i < 80; ++i) long_write.push_back(i);
  ASSERT_TRUE(client.SendRawRequest(long_write));
  Pump(broker, clock, client, server, 300);
  ASSERT_TRUE(client.HasResponse());
  EXPECT_EQ(client.LastResponse()[0], 0x6E);
}
