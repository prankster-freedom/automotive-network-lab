#include "adapters/grpc_vhal/register_grpc_vhal_adapters.hpp"

#include <memory>

#include "adapters/grpc_vhal/grpc_vss_adapter.hpp"
#include "adapters/grpc_vhal/vhal_adapter.hpp"

namespace anl::adapters::grpc_vhal {

void RegisterGrpcVhalAdapters(anl::gateway::ProtocolAdapterRegistry& registry) {
  registry.Register("grpc_vss", []() { return std::make_unique<GrpcVssAdapter>(); });
  registry.Register("vhal", []() { return std::make_unique<VhalAdapter>(); });
}

}  // namespace anl::adapters::grpc_vhal
