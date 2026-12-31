#include "gateway/protocol_adapter_registry.hpp"

#include <algorithm>

namespace anl::gateway {

bool ProtocolAdapterRegistry::Register(std::string protocol_id, Factory factory) {
  if (protocol_id.empty() || !factory) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  factories_[std::move(protocol_id)] = std::move(factory);
  return true;
}

bool ProtocolAdapterRegistry::Contains(const std::string& protocol_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return factories_.find(protocol_id) != factories_.end();
}

std::unique_ptr<IProtocolAdapter> ProtocolAdapterRegistry::Create(
    const std::string& protocol_id) const {
  Factory factory;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = factories_.find(protocol_id);
    if (it == factories_.end()) {
      return nullptr;
    }
    factory = it->second;
  }
  return factory();
}

std::vector<std::string> ProtocolAdapterRegistry::RegisteredIds() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<std::string> ids;
  ids.reserve(factories_.size());
  for (const auto& [id, _] : factories_) {
    ids.push_back(id);
  }
  std::sort(ids.begin(), ids.end());
  return ids;
}

ProtocolAdapterRegistry& ProtocolAdapterRegistry::Global() {
  static ProtocolAdapterRegistry instance;
  return instance;
}

}  // namespace anl::gateway
