#include <gtest/gtest.h>
#include <httplib.h>

#include "adapters/soa_diag_xcp/fastdds_adapter.hpp"
#include "adapters/soa_diag_xcp/sovd_uds_bridge.hpp"
#include "adapters/soa_diag_xcp/zenoh_adapter.hpp"

namespace {

TEST(DdsZenohContractTest, FastDdsReliableAndBestEffortAndTimeout) {
  anl::adapters::soa_diag_xcp::FastDdsAdapter adapter;

  // 正常系: Reliable
  anl::adapters::soa_diag_xcp::FastDdsRunConfig rel_cfg;
  rel_cfg.domain_id = 31;
  rel_cfg.topic_name = "anl_adasis_rel";
  rel_cfg.reliability = anl::adapters::soa_diag_xcp::DdsReliabilityMode::kReliable;
  rel_cfg.payload_bytes = 1024;
  rel_cfg.message_count = 10;
  const auto rel_res = adapter.RunLoopbackExchange(rel_cfg, true);
  EXPECT_TRUE(rel_res.matched) << rel_res.error;
  EXPECT_FALSE(rel_res.timed_out);
  EXPECT_EQ(rel_res.received_count, 10U);
  EXPECT_TRUE(rel_res.payload_matched);
  for (const auto& ts : rel_res.traces) {
    EXPECT_TRUE(ts.IsMonotonic());
  }

  // 正常系: BestEffort
  anl::adapters::soa_diag_xcp::FastDdsRunConfig be_cfg = rel_cfg;
  be_cfg.domain_id = 32;
  be_cfg.topic_name = "anl_adasis_be";
  be_cfg.reliability = anl::adapters::soa_diag_xcp::DdsReliabilityMode::kBestEffort;
  be_cfg.message_count = 6;
  const auto be_res = adapter.RunLoopbackExchange(be_cfg, true);
  EXPECT_TRUE(be_res.matched) << be_res.error;
  EXPECT_GE(be_res.received_count, 1U);
  EXPECT_TRUE(be_res.payload_matched);

  // 異常系: Subscriber 未起動タイムアウト
  anl::adapters::soa_diag_xcp::FastDdsRunConfig to_cfg = rel_cfg;
  to_cfg.domain_id = 33;
  to_cfg.topic_name = "anl_adasis_nosub";
  const auto to_res = adapter.RunLoopbackExchange(to_cfg, false);
  EXPECT_FALSE(to_res.matched);
  EXPECT_TRUE(to_res.timed_out);
}

TEST(DdsZenohContractTest, ZenohPeerLoopbackExchange) {
  anl::adapters::soa_diag_xcp::ZenohAdapter adapter;
  anl::adapters::soa_diag_xcp::ZenohRunConfig cfg;
  cfg.key_expr = "anl/adasis/horizon";
  cfg.payload_bytes = 1024;
  cfg.message_count = 10;
  cfg.timeout_ms = 5000;

  const auto res = adapter.RunPeerLoopbackExchange(cfg);
  EXPECT_TRUE(res.connected) << res.error;
  EXPECT_FALSE(res.timed_out) << res.error;
  EXPECT_EQ(res.received_count, 10U);
  EXPECT_TRUE(res.payload_matched);
  for (const auto& ts : res.traces) {
    EXPECT_TRUE(ts.IsMonotonic());
  }
}

TEST(DdsZenohContractTest, SovdRestToUdsDoipBridgePositiveAndSecurityDenied) {
  anl::adapters::soa_diag_xcp::SovdUdsBridgeAdapter bridge;
  anl::gateway::AdapterNodeConfig cfg;
  cfg.protocol_id = "sovd_uds";
  cfg.local_ip = "127.0.0.1";
  cfg.local_port = 0;
  ASSERT_TRUE(bridge.Configure(cfg));
  ASSERT_TRUE(bridge.Start()) << bridge.LastError();

  httplib::Client cli("127.0.0.1", bridge.BoundPort());
  cli.set_read_timeout(5, 0);

  auto comps = cli.Get("/vehicle/v1/components");
  ASSERT_TRUE(comps);
  EXPECT_EQ(comps->status, 200);
  EXPECT_NE(comps->body.find("ecu1"), std::string::npos);

  // 正常系: SOVD GET data/vin -> UDS 0x22 F1 90 -> HTTP 200
  auto vin = cli.Get("/vehicle/v1/components/ecu1/data/vin");
  ASSERT_TRUE(vin);
  EXPECT_EQ(vin->status, 200) << vin->body;
  EXPECT_NE(vin->body.find("ANL"), std::string::npos);

  // 異常系: 未認証のまま保護 DID 0x0100 書込 -> UDS NRC 0x33 -> HTTP 403
  auto denied = cli.Put("/vehicle/v1/components/ecu1/data/protected_cal",
                        R"({"hex_value":"AABBCC"})", "application/json");
  ASSERT_TRUE(denied);
  EXPECT_EQ(denied->status, 403) << denied->body;
  EXPECT_NE(denied->body.find("security-access-denied"), std::string::npos);

  // 異常系: 未知 data_id -> HTTP 404
  auto not_found = cli.Get("/vehicle/v1/components/ecu1/data/nonexistent");
  ASSERT_TRUE(not_found);
  EXPECT_EQ(not_found->status, 404);

  EXPECT_GE(bridge.RecordedTraces().size(), 2U);
  bridge.Stop();
}

}  // namespace
