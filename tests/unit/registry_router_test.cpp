#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "core/clock_strategy.hpp"
#include "gateway/gateway_router.hpp"
#include "gateway/protocol_adapter.hpp"
#include "gateway/protocol_adapter_registry.hpp"
#include "platform/platform_stage.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace {

class MockAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  explicit MockAdapter(std::string id) : id_(std::move(id)) {}

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override {
    last_cfg_ = cfg;
    return true;
  }
  bool Start() override {
    started_ = true;
    return true;
  }
  void Stop() override { started_ = false; }
  bool Publish(const anl::core::SignalEnvelope& env) override {
    published_.push_back(env);
    return accept_publish_;
  }
  void SetOnReceive(ReceiveCallback cb) override { on_rx_ = std::move(cb); }
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override {
    anl::gateway::AdapterCapabilities caps;
    caps.protocol_id = id_;
    return caps;
  }

  void InjectReceive(const anl::core::SignalEnvelope& env) {
    if (on_rx_) on_rx_(env);
  }

  std::string id_;
  anl::gateway::AdapterNodeConfig last_cfg_;
  bool started_ = false;
  bool accept_publish_ = true;
  ReceiveCallback on_rx_;
  std::vector<anl::core::SignalEnvelope> published_;
};

}  // namespace

TEST(RegistryRouterTest, RegisterCreateAndParseConfig) {
  anl::gateway::ProtocolAdapterRegistry registry;
  EXPECT_TRUE(registry.Register("mock_a", [] { return std::make_unique<MockAdapter>("mock_a"); }));
  EXPECT_FALSE(registry.Register("", [] { return std::make_unique<MockAdapter>("x"); }));
  EXPECT_TRUE(registry.Contains("mock_a"));
  EXPECT_FALSE(registry.Contains("unknown"));

  auto created = registry.Create("mock_a");
  ASSERT_NE(created, nullptr);
  EXPECT_EQ(created->GetCapabilities().protocol_id, "mock_a");
  EXPECT_EQ(registry.Create("unknown"), nullptr);

  anl::gateway::AdapterNodeConfig yaml_cfg;
  std::string err;
  const std::string yaml = R"(
protocol_id: avtp_1722
transport_mode: tscf
payload_bytes: 64
can_brs: true
tscf_batch_size: 4
)";
  EXPECT_TRUE(anl::gateway::ParseAdapterNodeConfigYamlOrJson(yaml, yaml_cfg, &err)) << err;
  EXPECT_EQ(yaml_cfg.protocol_id, "avtp_1722");
  EXPECT_EQ(yaml_cfg.transport_mode, "tscf");
  EXPECT_EQ(yaml_cfg.payload_bytes, 64U);
  EXPECT_TRUE(yaml_cfg.can_brs);
  EXPECT_EQ(yaml_cfg.extra_params["tscf_batch_size"], "4");

  anl::gateway::AdapterNodeConfig json_cfg;
  EXPECT_TRUE(anl::gateway::ParseAdapterNodeConfigYamlOrJson(
      R"({"protocol_id":"someip","mode":"udp_tp","payload_bytes":4096})", json_cfg, &err))
      << err;
  EXPECT_EQ(json_cfg.protocol_id, "someip");
  EXPECT_EQ(json_cfg.transport_mode, "udp_tp");
  EXPECT_EQ(json_cfg.payload_bytes, 4096U);
}

TEST(RegistryRouterTest, RouteWithPrefixAndPlatformStage) {
  anl::core::VirtualClockStrategy clock;
  anl::gateway::GatewayRouter router(&clock);
  MockAdapter src("src");
  MockAdapter dst("dst");
  anl::platform::StageAConfig sa;
  sa.enabled = true;
  sa.ingress_base_us = 25.0;
  anl::platform::IngressBatchStage stage(sa);
  anl::profiling::MetricsAggregator agg(64, "ut", "route", "NativeBaseline");

  EXPECT_TRUE(router.AttachAdapter("src", &src));
  EXPECT_TRUE(router.AttachAdapter("dst", &dst));
  EXPECT_TRUE(router.AddRoute({"src", "dst", "Vehicle.Powertrain", &stage, &agg}));

  const std::vector<std::byte> payload{std::byte{0x01}, std::byte{0x02}};
  anl::core::SignalEnvelope skip_env;
  skip_env.vss_path = "Vehicle.Cabin.Door";
  skip_env.payload = payload;
  src.InjectReceive(skip_env);
  EXPECT_EQ(dst.published_.size(), 0U);

  anl::core::SignalEnvelope match_env;
  match_env.vss_path = "Vehicle.Powertrain.Torque";
  match_env.trace_id = 42;
  match_env.timestamps.trace_id = 42;
  match_env.timestamps.t0_proto_tx_ns = 1'000'000ULL;
  match_env.payload = payload;
  clock.AdvanceByNs(1'000'000ULL);
  src.InjectReceive(match_env);

  ASSERT_EQ(dst.published_.size(), 1U);
  EXPECT_EQ(router.RoutedCount(), 1U);
  EXPECT_EQ(router.DroppedCount(), 0U);
  EXPECT_TRUE(dst.published_[0].timestamps.IsMonotonic());
  EXPECT_GE(dst.published_[0].timestamps.t2_hal_ingress_ns,
            dst.published_[0].timestamps.t1_bus_rx_ns + 25'000ULL);

  EXPECT_EQ(agg.DrainOnce(), 1U);
  const auto snap = agg.BuildSnapshot();
  EXPECT_EQ(snap.sample_count, 1U);
}
