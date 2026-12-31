#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace anl::adapters::soa_diag_xcp {

struct XcpUdpRunConfig {
  uint16_t server_port = 5557;
  uint32_t daq_event_count = 16;
  uint32_t timeout_ms = 2000;
};

struct XcpUdpExchangeResult {
  bool server_started = false;
  bool connect_ack = false;
  bool status_ack = false;
  bool disconnect_ack = false;
  uint32_t daq_triggered_count = 0;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// Vector XCPlite V2.5.0 上の XCP on Ethernet (UDP) アダプタ（protocol_id = "xcp_eth"）。
class XcpliteAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  XcpliteAdapter() = default;
  ~XcpliteAdapter() override = default;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  // 同一 PC 上で XCPlite V2.5.0 UDP Slave を起動し、XCP CTO 往復と DAQ イベント計測を実行する。
  [[nodiscard]] XcpUdpExchangeResult RunUdpConnectAndDaq(const XcpUdpRunConfig& run_cfg);

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::soa_diag_xcp
