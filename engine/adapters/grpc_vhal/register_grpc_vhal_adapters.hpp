#pragma once

#include "gateway/protocol_adapter_registry.hpp"

namespace anl::adapters::grpc_vhal {

void RegisterGrpcVhalAdapters(anl::gateway::ProtocolAdapterRegistry& registry);

}  // namespace anl::adapters::grpc_vhal
