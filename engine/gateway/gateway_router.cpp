#include "gateway/gateway_router.hpp"

#include <vector>

namespace anl::gateway {

GatewayRouter::GatewayRouter(anl::core::IClockStrategy* clock) : clock_(clock) {}

bool GatewayRouter::AttachAdapter(const std::string& instance_name, IProtocolAdapter* adapter) {
  if (instance_name.empty() || adapter == nullptr) {
    return false;
  }
  adapters_[instance_name] = adapter;
  adapter->SetOnReceive([this, instance_name](const anl::core::SignalEnvelope& env) {
    OnEnvelopeReceived(instance_name, env);
  });
  return true;
}

bool GatewayRouter::AddRoute(RouteRule rule) {
  if (rule.source_instance.empty() || rule.target_instance.empty()) {
    return false;
  }
  if (adapters_.find(rule.source_instance) == adapters_.end() ||
      adapters_.find(rule.target_instance) == adapters_.end()) {
    return false;
  }
  routes_.push_back(std::move(rule));
  return true;
}

void GatewayRouter::OnEnvelopeReceived(const std::string& source_name,
                                       const anl::core::SignalEnvelope& env) {
  for (const auto& rule : routes_) {
    if (rule.source_instance != source_name) {
      continue;
    }
    if (!rule.vss_path_prefix.empty() && env.vss_path.rfind(rule.vss_path_prefix, 0) != 0) {
      continue;
    }
    const auto it = adapters_.find(rule.target_instance);
    if (it == adapters_.end() || it->second == nullptr) {
      dropped_count_.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    ForwardSingle(rule, it->second, env);
  }
}

void GatewayRouter::ForwardSingle(const RouteRule& rule, IProtocolAdapter* target,
                                  const anl::core::SignalEnvelope& env) {
  anl::core::SignalEnvelope forwarded = env;
  const uint64_t now_ns = (clock_ != nullptr) ? clock_->NowNs() : env.timestamps.t1_bus_rx_ns;
  forwarded.timestamps.FillRemainingFrom(env.timestamps.t0_proto_tx_ns);

  if (rule.impairment_stage != nullptr && rule.impairment_stage->IsEnabled()) {
    anl::platform::SimulatedPacket pkt;
    pkt.timestamps = forwarded.timestamps;
    pkt.ready_time_ns = now_ns;
    std::vector<anl::platform::SimulatedPacket> ready;
    rule.impairment_stage->ProcessStage(pkt, now_ns, ready);
    rule.impairment_stage->FlushDueBatches(now_ns, ready);
    if (ready.empty()) {
      forwarded.timestamps.dropped = true;
      dropped_count_.fetch_add(1, std::memory_order_relaxed);
      if (rule.aggregator != nullptr) {
        (void)rule.aggregator->Record(forwarded.timestamps);
      }
      return;
    }
    for (const auto& out_pkt : ready) {
      anl::core::SignalEnvelope out_env = forwarded;
      out_env.timestamps = out_pkt.timestamps;
      out_env.timestamps.FillRemainingFrom(out_env.timestamps.t0_proto_tx_ns);
      if (out_pkt.timestamps.dropped || !target->Publish(out_env)) {
        out_env.timestamps.dropped = true;
        dropped_count_.fetch_add(1, std::memory_order_relaxed);
      } else {
        routed_count_.fetch_add(1, std::memory_order_relaxed);
      }
      if (rule.aggregator != nullptr) {
        (void)rule.aggregator->Record(out_env.timestamps);
      }
    }
    return;
  }

  if (!target->Publish(forwarded)) {
    forwarded.timestamps.dropped = true;
    dropped_count_.fetch_add(1, std::memory_order_relaxed);
  } else {
    routed_count_.fetch_add(1, std::memory_order_relaxed);
  }
  if (rule.aggregator != nullptr) {
    (void)rule.aggregator->Record(forwarded.timestamps);
  }
}

}  // namespace anl::gateway
