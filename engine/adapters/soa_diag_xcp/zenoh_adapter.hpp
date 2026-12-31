#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace anl::adapters::soa_diag_xcp {

struct ZenohRunConfig {
  std::string key_expr = "anl/adasis/horizon";
  uint32_t payload_bytes = 1024;
  uint32_t message_count = 16;
  uint32_t timeout_ms = 5000;
  uint16_t peer_tcp_port = 0;  // 0 で空きポート自動割当
};

struct ZenohExchangeResult {
  bool connected = false;
  uint32_t sent_count = 0;
  uint32_t received_count = 0;
  bool payload_matched = false;
  bool timed_out = false;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// Eclipse Zenoh 1.10.2 (zenoh-c + zenoh-cpp) 上の IProtocolAdapter（protocol_id = "zenoh"）。
class ZenohAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  ZenohAdapter() = default;
  ~ZenohAdapter() override = default;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  // 2 つの Zenoh Peer Session 間でローカル TCP ループバック Pub/Sub 疎通と 6 境界計測を実行。
  [[nodiscard]] ZenohExchangeResult RunPeerLoopbackExchange(const ZenohRunConfig& run_cfg);

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::soa_diag_xcp
