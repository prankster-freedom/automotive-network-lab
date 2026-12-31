#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/clock_strategy.hpp"
#include "gateway/protocol_adapter.hpp"
#include "platform/platform_stage.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace anl::gateway {

struct RouteRule {
  std::string source_instance;
  std::string target_instance;
  std::string vss_path_prefix;  // 空なら全信号一致
  anl::platform::IPlatformImpairmentStage* impairment_stage = nullptr;
  anl::profiling::MetricsAggregator* aggregator = nullptr;
};

// 異種プロトコルアダプタ間で SignalEnvelope を中継する宣言的ルーター（ARC-E2E-001 / FR-011）。
class GatewayRouter {
 public:
  explicit GatewayRouter(anl::core::IClockStrategy* clock = nullptr);

  bool AttachAdapter(const std::string& instance_name, IProtocolAdapter* adapter);
  bool AddRoute(RouteRule rule);

  [[nodiscard]] uint64_t RoutedCount() const noexcept {
    return routed_count_.load(std::memory_order_relaxed);
  }
  [[nodiscard]] uint64_t DroppedCount() const noexcept {
    return dropped_count_.load(std::memory_order_relaxed);
  }

 private:
  void OnEnvelopeReceived(const std::string& source_name, const anl::core::SignalEnvelope& env);
  void ForwardSingle(const RouteRule& rule, IProtocolAdapter* target,
                     const anl::core::SignalEnvelope& env);

  anl::core::IClockStrategy* clock_ = nullptr;
  std::unordered_map<std::string, IProtocolAdapter*> adapters_;
  std::vector<RouteRule> routes_;
  std::atomic<uint64_t> routed_count_{0};
  std::atomic<uint64_t> dropped_count_{0};
};

}  // namespace anl::gateway
