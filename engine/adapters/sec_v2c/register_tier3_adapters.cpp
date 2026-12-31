#include "adapters/sec_v2c/register_tier3_adapters.hpp"

#include <memory>

#include "adapters/sec_v2c/http3_quic_adapter.hpp"
#include "adapters/sec_v2c/vss_mqtt_uprotocol.hpp"

namespace anl::adapters::sec_v2c {

void RegisterSecV2cAdapters(anl::gateway::ProtocolAdapterRegistry& registry) {
  registry.Register("http3_quic", []() { return std::make_unique<Http3QuicAdapter>(); });
  registry.Register("vss_mqtt", []() { return std::make_unique<VssUprotocolMqttAdapter>(); });
}

}  // namespace anl::adapters::sec_v2c
