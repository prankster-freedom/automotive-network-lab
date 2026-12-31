#include <gtest/gtest.h>

#include "adapters/sec_v2c/http3_quic_adapter.hpp"
#include "adapters/sec_v2c/secoc_pqc_crypto.hpp"

namespace {

TEST(QuicPqcTlsTest, Tls13ClassicalVsHybridPqcHandshakeComparison) {
  const auto classic = anl::adapters::sec_v2c::RunTls13PqcHandshake(false);
  ASSERT_TRUE(classic.ok) << classic.error;
  EXPECT_TRUE(classic.app_data_matched);

  const auto hybrid = anl::adapters::sec_v2c::RunTls13PqcHandshake(true);
  ASSERT_TRUE(hybrid.ok) << hybrid.error;
  EXPECT_TRUE(hybrid.app_data_matched);
  EXPECT_NE(hybrid.negotiated_group.find("MLKEM"), std::string::npos);

  // ハイブリッド PQC (X25519MLKEM768) は鍵共有サイズ増によりハンドシェイク総バイトが増加
  EXPECT_GT(hybrid.client_to_server_bytes + hybrid.server_to_client_bytes,
            classic.client_to_server_bytes + classic.server_to_client_bytes);
}

TEST(QuicPqcTlsTest, Http3QuicV1WithHybridPqcAndPayloadExchange) {
  anl::adapters::sec_v2c::Http3QuicAdapter adapter;
  anl::adapters::sec_v2c::Http3QuicRunConfig cfg;
  cfg.use_hybrid_pqc = true;
  cfg.payload_bytes = 2420;
  cfg.request_count = 4;

  const auto res = adapter.RunLoopbackExchange(cfg);
  EXPECT_TRUE(res.handshake_completed) << res.error;
  EXPECT_EQ(res.alpn, "h3");
  EXPECT_EQ(res.http3_streams_completed, 4U);
  EXPECT_TRUE(res.payload_matched);
  EXPECT_GT(res.quic_packets_exchanged, 4U);
  for (const auto& ts : res.traces) {
    EXPECT_TRUE(ts.IsMonotonic());
  }
}

}  // namespace
