#pragma once

#include "gateway/protocol_adapter_registry.hpp"

namespace anl::adapters::sec_v2c {

// Tier 3 アダプタ（http3_quic / vss_mqtt）を統一レジストリへ登録する。
void RegisterSecV2cAdapters(anl::gateway::ProtocolAdapterRegistry& registry);

}  // namespace anl::adapters::sec_v2c
