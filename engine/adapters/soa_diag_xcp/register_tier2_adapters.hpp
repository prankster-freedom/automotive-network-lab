#pragma once

#include "gateway/protocol_adapter_registry.hpp"

namespace anl::adapters::soa_diag_xcp {

// Tier 2 アダプタ（fastdds / zenoh / sovd_uds / xcp_eth）を統一レジストリへ登録する。
void RegisterSoaDiagXcpAdapters(anl::gateway::ProtocolAdapterRegistry& registry);

}  // namespace anl::adapters::soa_diag_xcp
