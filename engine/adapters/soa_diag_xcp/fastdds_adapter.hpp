#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace anl::adapters::soa_diag_xcp {

enum class DdsReliabilityMode : uint8_t {
  kReliable = 0,
  kBestEffort = 1,
};

struct FastDdsRunConfig {
  uint32_t domain_id = 17;
  std::string topic_name = "anl_adasis_horizon";
  DdsReliabilityMode reliability = DdsReliabilityMode::kReliable;
  uint32_t payload_bytes = 1024;
  uint32_t message_count = 16;
  uint32_t timeout_ms = 5000;
};

struct FastDdsExchangeResult {
  bool matched = false;
  uint32_t sent_count = 0;
  uint32_t received_count = 0;
  bool payload_matched = false;
  bool timed_out = false;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// eProsima Fast-DDS 3.6.3 上の IProtocolAdapter（protocol_id = "fastdds" / ARC-PROTO-002）。
class FastDdsAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  FastDdsAdapter() = default;
  ~FastDdsAdapter() override = default;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  // 同一 PC 上で実 Fast-DDS DomainParticipant / DataWriter / DataReader 疎通を実行する。
  [[nodiscard]] FastDdsExchangeResult RunLoopbackExchange(const FastDdsRunConfig& run_cfg,
                                                          bool start_subscriber = true);

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::soa_diag_xcp
