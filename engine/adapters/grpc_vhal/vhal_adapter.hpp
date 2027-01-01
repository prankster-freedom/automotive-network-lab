#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adapters/grpc_vhal/vhal_property_engine.hpp"
#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace anl::adapters::grpc_vhal {

enum class VhalTransportMode : uint8_t {
  kRemoteGrpc = 0,
  kInprocAidl = 1,
};

struct VhalRunConfig {
  VhalTransportMode transport_mode = VhalTransportMode::kRemoteGrpc;
  // normal (vur_on) | vur_off | access_denied | invalid_arg | large_parcelable
  std::string scenario_mode = "normal";
  float requested_sample_rate_hz = 100.0f;
  uint32_t event_count = 20;
  uint32_t interval_us = 0;
  uint32_t large_payload_bytes = 8192;
  std::string profile_name = "AaosVhalCarService";
  uint64_t seed = 42;
};

struct VhalRunResult {
  bool ok = false;
  bool connected = false;
  uint32_t config_count = 0;
  uint32_t injected_count = 0;
  uint32_t delivered_count = 0;
  uint64_t vur_filtered_count = 0;
  uint64_t rate_limited_count = 0;
  uint64_t shm_large_parcelable_count = 0;
  VhalStatusCode last_status = VhalStatusCode::kOk;
  std::string last_message;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// AOSP Virtualized AAOS (Trout) Remote VHAL / IN-PROC AIDL 模擬アダプタ（protocol_id = "vhal"）。
class VhalAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  VhalAdapter() = default;
  ~VhalAdapter() override = default;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  [[nodiscard]] VhalRunResult RunVhalScenario(const VhalRunConfig& run_cfg);

  [[nodiscard]] static VhalTransportMode ParseMode(const std::string& mode_text) noexcept;

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::grpc_vhal
