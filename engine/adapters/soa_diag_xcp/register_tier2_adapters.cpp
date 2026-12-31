#include "adapters/soa_diag_xcp/register_tier2_adapters.hpp"

#include <memory>

#include "adapters/soa_diag_xcp/fastdds_adapter.hpp"
#include "adapters/soa_diag_xcp/sovd_uds_bridge.hpp"
#include "adapters/soa_diag_xcp/xcplite_adapter.hpp"
#include "adapters/soa_diag_xcp/zenoh_adapter.hpp"

namespace anl::adapters::soa_diag_xcp {

void RegisterSoaDiagXcpAdapters(anl::gateway::ProtocolAdapterRegistry& registry) {
  registry.Register("fastdds", []() { return std::make_unique<FastDdsAdapter>(); });
  registry.Register("zenoh", []() { return std::make_unique<ZenohAdapter>(); });
  registry.Register("sovd_uds", []() { return std::make_unique<SovdUdsBridgeAdapter>(); });
  registry.Register("xcp_eth", []() { return std::make_unique<XcpliteAdapter>(); });
}

}  // namespace anl::adapters::soa_diag_xcp
