#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace anl::adapters::sec_v2c {

// Eclipse uProtocol UUri 表現（authority / ue_id / ue_version / resource_id）。
struct UProtocolUri {
  std::string authority_name = "vehicle.local";
  uint32_t ue_id = 0x00010001;
  uint8_t ue_version_major = 1;
  uint16_t resource_id = 0x8001;
};

struct UProtocolMessage {
  std::string id;
  UProtocolUri source;
  UProtocolUri sink;
  std::string vss_path;
  uint8_t priority = 4;  // UPriority CS4 相当
  std::vector<uint8_t> payload;
};

[[nodiscard]] std::string FormatUUri(const UProtocolUri& uri);
[[nodiscard]] bool ParseUUri(std::string_view text, UProtocolUri& out_uri);
[[nodiscard]] std::vector<uint8_t> EncodeUMessage(const UProtocolMessage& msg);
[[nodiscard]] bool DecodeUMessage(const std::vector<uint8_t>& raw, UProtocolMessage& out_msg);

struct Mqtt5RunConfig {
  std::string broker_uri;  // 空の場合は内蔵ローカル MQTT 5.0 ループバックブローカーを起動
  std::string topic = "anl/vss/Vehicle/Speed";
  uint32_t message_count = 12;
  uint32_t payload_bytes = 128;
  int qos = 1;
};

struct Mqtt5ExchangeResult {
  bool connected = false;
  uint32_t published_count = 0;
  uint32_t broker_received_count = 0;
  bool payload_matched = false;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// 外部 mosquitto 非同梱（NFR-007）で実 Paho MQTT 5.0 クライアントを検証する軽量ローカルブローカー。
class LocalMqtt5LoopbackBroker {
 public:
  LocalMqtt5LoopbackBroker() = default;
  ~LocalMqtt5LoopbackBroker();

  bool Start();
  void Stop();
  [[nodiscard]] uint16_t BoundPort() const noexcept { return bound_port_; }
  [[nodiscard]] std::vector<std::vector<uint8_t>> ReceivedPayloads() const;

 private:
  void AcceptLoop();
  void HandleClient(intptr_t client_sock);

  intptr_t listen_sock_ = -1;
  uint16_t bound_port_ = 0;
  std::atomic<bool> running_{false};
  std::thread accept_thread_;
  mutable std::mutex mtx_;
  std::vector<std::vector<uint8_t>> payloads_;
};

// COVESA VSS + uProtocol + Paho MQTT 5.0 (paho-mqttpp3 1.7.0) アダプタ（protocol_id =
// "vss_mqtt"）。
class VssUprotocolMqttAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  VssUprotocolMqttAdapter() = default;
  ~VssUprotocolMqttAdapter() override = default;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  [[nodiscard]] Mqtt5ExchangeResult RunMqtt5V2cExchange(const Mqtt5RunConfig& run_cfg);

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::sec_v2c
