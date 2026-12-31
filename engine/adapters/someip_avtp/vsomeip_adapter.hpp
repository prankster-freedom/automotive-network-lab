#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"
#include "gateway/protocol_adapter_registry.hpp"

namespace anl::adapters::someip_avtp {

enum class SomeipTransportMode : uint8_t {
  kUdpTp = 0,    // UDP + SOME/IP-TP 有効構成（大容量セグメント分割・再構成）
  kTcp = 1,      // TCP 構成
  kUdpNoTp = 2,  // 異常系検証用（SOME/IP-TP 無効の UDP）
};

struct VsomeipRunConfig {
  SomeipTransportMode transport_mode = SomeipTransportMode::kUdpTp;
  std::string unicast_ip = "127.0.0.1";
  uint16_t service_id = 0x1234;
  uint16_t instance_id = 0x0001;
  uint16_t method_id = 0x0421;
  uint16_t service_port = 30509;
  uint16_t tp_max_segment_length = 1392;  // 16 の倍数
  uint32_t max_payload_unreliable = 8352;
  uint32_t payload_bytes = 4096;
  uint32_t message_count = 3;
  uint32_t timeout_ms = 8000;
  std::string app_name = "anl_someip_app";
};

struct VsomeipExchangeResult {
  bool service_available = false;
  uint32_t sent_count = 0;
  uint32_t received_count = 0;
  bool payload_matched = false;
  bool timed_out = false;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// vsomeip 3.8.0 公式スキーマ（"someip-tp" + "max-payload-size-unreliable"）準拠 JSON
// を生成する純粋関数。
[[nodiscard]] std::string BuildVsomeipJsonConfig(const VsomeipRunConfig& cfg);

// vsomeip 3.8.0 上で UDP+SOME/IP-TP / TCP / 異常系を実行する IProtocolAdapter。
class VsomeipAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  VsomeipAdapter() = default;
  ~VsomeipAdapter() override;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  // 同一プロセス内または分離設定下で Service/Client 往復疎通と 6 境界計測を実行する。
  [[nodiscard]] VsomeipExchangeResult RunLoopbackExchange(const VsomeipRunConfig& run_cfg,
                                                          const std::string& work_dir,
                                                          bool start_service = true);

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

void RegisterSomeipAvtpAdapters(anl::gateway::ProtocolAdapterRegistry& registry);

}  // namespace anl::adapters::someip_avtp
