#include <gtest/gtest.h>

#include <string>

#include "adapters/someip_avtp/vsomeip_adapter.hpp"

namespace sip = anl::adapters::someip_avtp;

TEST(SomeipTpTest, JsonConfigMatchesOfficialSchema) {
  sip::VsomeipRunConfig cfg;
  cfg.transport_mode = sip::SomeipTransportMode::kUdpTp;
  cfg.tp_max_segment_length = 1395;  // 16 の倍数へ切り下げ検証 → 1392
  const std::string udp_tp_json = sip::BuildVsomeipJsonConfig(cfg);
  EXPECT_NE(udp_tp_json.find("\"someip-tp\""), std::string::npos);
  EXPECT_NE(udp_tp_json.find("\"max-payload-size-unreliable\""), std::string::npos);
  EXPECT_NE(udp_tp_json.find("\"1392\""), std::string::npos);

  cfg.transport_mode = sip::SomeipTransportMode::kTcp;
  const std::string tcp_json = sip::BuildVsomeipJsonConfig(cfg);
  EXPECT_NE(tcp_json.find("\"reliable\""), std::string::npos);
}

TEST(SomeipTpTest, UdpWithSomeipTpLargePayloadExchange) {
  sip::VsomeipAdapter adapter;
  sip::VsomeipRunConfig cfg;
  cfg.transport_mode = sip::SomeipTransportMode::kUdpTp;
  cfg.service_id = 0x4545;
  cfg.instance_id = 0x0001;
  cfg.method_id = 0x0421;
  cfg.service_port = 31501;
  cfg.payload_bytes = 4096;
  cfg.message_count = 2;
  cfg.timeout_ms = 8000;
  cfg.app_name = "anl_tp_test";

  const std::string dir = std::string(ANL_SOURCE_DIR) + "/work/test/someip_udp_tp";
  const auto res = adapter.RunLoopbackExchange(cfg, dir, true);
  EXPECT_TRUE(res.service_available) << res.error;
  EXPECT_EQ(res.received_count, 2U) << res.error;
  EXPECT_TRUE(res.payload_matched) << res.error;
  EXPECT_FALSE(res.timed_out);
  ASSERT_EQ(res.traces.size(), 2U);
  EXPECT_TRUE(res.traces[0].IsMonotonic());
}

TEST(SomeipTpTest, TcpLargePayloadExchangeAndTimeoutFault) {
  sip::VsomeipAdapter adapter;
  sip::VsomeipRunConfig cfg;
  cfg.transport_mode = sip::SomeipTransportMode::kTcp;
  cfg.service_id = 0x4546;
  cfg.instance_id = 0x0001;
  cfg.method_id = 0x0422;
  cfg.service_port = 31502;
  cfg.payload_bytes = 4096;
  cfg.message_count = 2;
  cfg.timeout_ms = 8000;
  cfg.app_name = "anl_tcp_test";

  const std::string tcp_dir = std::string(ANL_SOURCE_DIR) + "/work/test/someip_tcp";
  const auto tcp_res = adapter.RunLoopbackExchange(cfg, tcp_dir, true);
  EXPECT_TRUE(tcp_res.service_available) << tcp_res.error;
  EXPECT_EQ(tcp_res.received_count, 2U) << tcp_res.error;
  EXPECT_TRUE(tcp_res.payload_matched) << tcp_res.error;
  EXPECT_FALSE(tcp_res.timed_out);

  // 異常系: サービス未起動時のタイムアウト検出
  cfg.service_id = 0x4599;
  cfg.service_port = 31509;
  cfg.timeout_ms = 600;
  cfg.app_name = "anl_timeout_test";
  const std::string to_dir = std::string(ANL_SOURCE_DIR) + "/work/test/someip_timeout";
  const auto to_res = adapter.RunLoopbackExchange(cfg, to_dir, false);
  EXPECT_FALSE(to_res.service_available);
  EXPECT_TRUE(to_res.timed_out);
}
