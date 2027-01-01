#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace anl::adapters::grpc_vhal {

enum class GrpcVssMode : uint8_t {
  kUnary = 0,
  kServerStream = 1,
  kClientStream = 2,
};

struct GrpcVssRunConfig {
  GrpcVssMode mode = GrpcVssMode::kServerStream;
  std::string scenario_mode =
      "normal";  // normal | deadline_exceeded | permission_denied | unavailable
  std::string vss_path = "Vehicle.Speed";
  uint32_t message_count = 12;
  uint32_t payload_bytes = 128;
  uint32_t interval_us = 0;
  uint32_t deadline_ms = 2000;
};

struct GrpcVssExchangeResult {
  bool ok = false;
  bool connected = false;
  int32_t grpc_status_code = 0;
  std::string grpc_status_message;
  uint32_t sent_count = 0;
  uint32_t received_count = 0;
  bool payload_matched = false;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// COVESA VSS / Kuksa.val v2 互換 gRPC Databroker アダプタ（protocol_id = "grpc_vss"）。
class GrpcVssAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  GrpcVssAdapter() = default;
  ~GrpcVssAdapter() override = default;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  [[nodiscard]] GrpcVssExchangeResult RunLoopbackExchange(const GrpcVssRunConfig& run_cfg);

  [[nodiscard]] static GrpcVssMode ParseMode(const std::string& mode_text) noexcept;

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::grpc_vhal
