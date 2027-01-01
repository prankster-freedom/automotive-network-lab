#include <gtest/gtest.h>

#include "adapters/grpc_vhal/grpc_vss_adapter.hpp"
#include "adapters/grpc_vhal/register_grpc_vhal_adapters.hpp"
#include "adapters/grpc_vhal/vhal_adapter.hpp"
#include "gateway/protocol_adapter.hpp"

namespace {

using anl::adapters::grpc_vhal::GrpcVssAdapter;
using anl::adapters::grpc_vhal::GrpcVssMode;
using anl::adapters::grpc_vhal::GrpcVssRunConfig;
using anl::adapters::grpc_vhal::RegisterGrpcVhalAdapters;
using anl::adapters::grpc_vhal::VhalAdapter;
using anl::adapters::grpc_vhal::VhalRunConfig;
using anl::adapters::grpc_vhal::VhalStatusCode;
using anl::adapters::grpc_vhal::VhalTransportMode;

TEST(GrpcVhalIntegrationTest, RegistersBothAdaptersInRegistry) {
  anl::gateway::ProtocolAdapterRegistry registry;
  RegisterGrpcVhalAdapters(registry);
  EXPECT_NE(registry.Create("grpc_vss"), nullptr);
  EXPECT_NE(registry.Create("vhal"), nullptr);
}

TEST(GrpcVhalIntegrationTest, GrpcVssUnaryServerStreamAndClientStreamRoundTrip) {
  GrpcVssAdapter adapter;

  GrpcVssRunConfig unary_cfg;
  unary_cfg.mode = GrpcVssMode::kUnary;
  unary_cfg.message_count = 6;
  unary_cfg.payload_bytes = 96;
  const auto unary_res = adapter.RunLoopbackExchange(unary_cfg);
  EXPECT_TRUE(unary_res.ok) << unary_res.error;
  EXPECT_TRUE(unary_res.connected);
  EXPECT_TRUE(unary_res.payload_matched);
  EXPECT_EQ(unary_res.received_count, 6U);
  EXPECT_EQ(unary_res.traces.size(), 6U);

  GrpcVssRunConfig sstream_cfg;
  sstream_cfg.mode = GrpcVssMode::kServerStream;
  sstream_cfg.message_count = 10;
  sstream_cfg.payload_bytes = 128;
  const auto sstream_res = adapter.RunLoopbackExchange(sstream_cfg);
  EXPECT_TRUE(sstream_res.ok) << sstream_res.error;
  EXPECT_TRUE(sstream_res.payload_matched);
  EXPECT_EQ(sstream_res.received_count, 10U);

  GrpcVssRunConfig cstream_cfg;
  cstream_cfg.mode = GrpcVssMode::kClientStream;
  cstream_cfg.message_count = 8;
  cstream_cfg.payload_bytes = 64;
  const auto cstream_res = adapter.RunLoopbackExchange(cstream_cfg);
  EXPECT_TRUE(cstream_res.ok) << cstream_res.error;
  EXPECT_TRUE(cstream_res.payload_matched);
  EXPECT_EQ(cstream_res.received_count, 8U);
}

TEST(GrpcVhalIntegrationTest, GrpcVssHandlesErrorStatusCodes) {
  GrpcVssAdapter adapter;

  GrpcVssRunConfig dl_cfg;
  dl_cfg.scenario_mode = "deadline_exceeded";
  dl_cfg.deadline_ms = 120;
  const auto dl_res = adapter.RunLoopbackExchange(dl_cfg);
  EXPECT_TRUE(dl_res.ok) << dl_res.error;
  EXPECT_EQ(dl_res.grpc_status_code, 4);  // DEADLINE_EXCEEDED

  GrpcVssRunConfig perm_cfg;
  perm_cfg.scenario_mode = "permission_denied";
  const auto perm_res = adapter.RunLoopbackExchange(perm_cfg);
  EXPECT_TRUE(perm_res.ok) << perm_res.error;
  EXPECT_EQ(perm_res.grpc_status_code, 7);  // PERMISSION_DENIED

  GrpcVssRunConfig unavail_cfg;
  unavail_cfg.scenario_mode = "unavailable";
  const auto unavail_res = adapter.RunLoopbackExchange(unavail_cfg);
  EXPECT_TRUE(unavail_res.ok) << unavail_res.error;
  EXPECT_TRUE(unavail_res.grpc_status_code == 14 || unavail_res.grpc_status_code == 4)
      << "grpc_status_code=" << unavail_res.grpc_status_code;
}

TEST(GrpcVhalIntegrationTest, RemoteVhalAndInprocAidlCoverVurLargeParcelableAndErrors) {
  VhalAdapter adapter;

  VhalRunConfig vur_on;
  vur_on.transport_mode = VhalTransportMode::kRemoteGrpc;
  vur_on.scenario_mode = "normal";
  vur_on.event_count = 20;
  const auto on_res = adapter.RunVhalScenario(vur_on);
  EXPECT_TRUE(on_res.ok) << on_res.error;
  EXPECT_TRUE(on_res.connected);
  EXPECT_EQ(on_res.config_count, 7U);
  EXPECT_GT(on_res.vur_filtered_count, 0U);
  EXPECT_LT(on_res.delivered_count, on_res.injected_count);

  VhalRunConfig vur_off = vur_on;
  vur_off.scenario_mode = "vur_off";
  const auto off_res = adapter.RunVhalScenario(vur_off);
  EXPECT_TRUE(off_res.ok) << off_res.error;
  EXPECT_EQ(off_res.vur_filtered_count, 0U);
  EXPECT_GT(off_res.delivered_count, on_res.delivered_count);

  VhalRunConfig large_cfg = vur_on;
  large_cfg.scenario_mode = "large_parcelable";
  large_cfg.event_count = 5;
  large_cfg.large_payload_bytes = 8192;
  const auto large_res = adapter.RunVhalScenario(large_cfg);
  EXPECT_TRUE(large_res.ok) << large_res.error;
  EXPECT_GT(large_res.shm_large_parcelable_count, 0U);

  VhalRunConfig denied_cfg = vur_on;
  denied_cfg.scenario_mode = "access_denied";
  const auto denied_res = adapter.RunVhalScenario(denied_cfg);
  EXPECT_TRUE(denied_res.ok) << denied_res.error;
  EXPECT_EQ(denied_res.last_status, VhalStatusCode::kAccessDenied);

  VhalRunConfig invalid_cfg = vur_on;
  invalid_cfg.scenario_mode = "invalid_arg";
  const auto invalid_res = adapter.RunVhalScenario(invalid_cfg);
  EXPECT_TRUE(invalid_res.ok) << invalid_res.error;
  EXPECT_EQ(invalid_res.last_status, VhalStatusCode::kInvalidArg);

  VhalRunConfig inproc_cfg = vur_on;
  inproc_cfg.transport_mode = VhalTransportMode::kInprocAidl;
  inproc_cfg.scenario_mode = "normal";
  const auto inproc_res = adapter.RunVhalScenario(inproc_cfg);
  EXPECT_TRUE(inproc_res.ok) << inproc_res.error;
  EXPECT_EQ(inproc_res.config_count, 7U);
  EXPECT_GT(inproc_res.vur_filtered_count, 0U);
}

}  // namespace
