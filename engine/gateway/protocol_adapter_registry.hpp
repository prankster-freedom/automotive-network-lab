#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "gateway/protocol_adapter.hpp"

namespace anl::gateway {

// プロトコル ID 文字列で IProtocolAdapter 生成器を登録・解決するレジストリ（ARC-CORE-004）。
class ProtocolAdapterRegistry {
 public:
  using Factory = std::function<std::unique_ptr<IProtocolAdapter>()>;

  bool Register(std::string protocol_id, Factory factory);
  [[nodiscard]] bool Contains(const std::string& protocol_id) const;
  [[nodiscard]] std::unique_ptr<IProtocolAdapter> Create(const std::string& protocol_id) const;
  [[nodiscard]] std::vector<std::string> RegisteredIds() const;

  static ProtocolAdapterRegistry& Global();

 private:
  mutable std::mutex mutex_;
  std::unordered_map<std::string, Factory> factories_;
};

}  // namespace anl::gateway
