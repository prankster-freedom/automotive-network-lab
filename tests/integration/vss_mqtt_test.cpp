#include <gtest/gtest.h>

#include "adapters/sec_v2c/vss_mqtt_uprotocol.hpp"

namespace {

TEST(VssMqttTest, PahoMqtt5ClientWithLocalLoopbackBroker) {
  anl::adapters::sec_v2c::VssUprotocolMqttAdapter adapter;
  anl::adapters::sec_v2c::Mqtt5RunConfig cfg;
  cfg.topic = "anl/vss/Vehicle/Speed";
  cfg.message_count = 10;
  cfg.payload_bytes = 128;
  cfg.qos = 1;

  const auto res = adapter.RunMqtt5V2cExchange(cfg);
  EXPECT_TRUE(res.connected) << res.error;
  EXPECT_EQ(res.published_count, 10U);
  EXPECT_EQ(res.broker_received_count, 10U);
  EXPECT_TRUE(res.payload_matched);
  ASSERT_EQ(res.traces.size(), 10U);
  for (const auto& ts : res.traces) {
    EXPECT_TRUE(ts.IsMonotonic());
  }
}

}  // namespace
