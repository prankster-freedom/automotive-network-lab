#pragma once

#include <memory>
#include <string>
#include <vector>

#include "adapters/can_uds_doip/doip_codec.hpp"
#include "adapters/can_uds_doip/uds_isotp_node.hpp"
#include "core/clock_strategy.hpp"
#include "gateway/protocol_adapter.hpp"
#include "gateway/protocol_adapter_registry.hpp"
#include "transport/ip_transport.hpp"
#include "transport/pcapng_writer.hpp"
#include "transport/virtual_can_broker.hpp"

namespace anl::adapters::can_uds_doip {

// CAN / CAN FD / CAN XL 単体実行アダプタ（protocol_id = "can_fd_xl"）。
class CanBusAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  explicit CanBusAdapter(anl::core::IClockStrategy* clock = nullptr);
  ~CanBusAdapter() override;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  std::size_t FlushAndDispatch();
  [[nodiscard]] anl::transport::VirtualCanBroker* Broker() noexcept { return broker_.get(); }

 private:
  std::unique_ptr<anl::core::VirtualClockStrategy> owned_clock_;
  anl::core::IClockStrategy* clock_ = nullptr;
  std::unique_ptr<anl::transport::PcapngCanWriter> pcap_writer_;
  std::unique_ptr<anl::transport::VirtualCanBroker> broker_;
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

struct DoipUdsTransactionResult {
  bool discovery_ok = false;
  bool routing_activated = false;
  uint8_t routing_response_code = 0;
  std::vector<uint8_t> uds_response;
  bool diag_neg_ack = false;
  uint8_t diag_ack_code = 0;
  std::vector<anl::core::TraceTimestamps> traces;
};

// DoIP (UDP 発見 + TCP 診断) ↔ VirtualCanBroker (DoCAN ISO-TP) ↔ UdsServerNode の
// 一括検証・実行アダプタ（protocol_id = "can_uds_doip"）。
class DoipUdsGatewayAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  explicit DoipUdsGatewayAdapter(anl::core::IClockStrategy* clock = nullptr);
  ~DoipUdsGatewayAdapter() override;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  // 正常系／異常系シナリオに応じた DoIP→DoCAN/UDS 往復シーケンスを実行する。
  [[nodiscard]] DoipUdsTransactionResult ExecuteScenarioTransaction(
      const std::vector<uint8_t>& uds_request, uint16_t tester_sa = 0x0E80,
      uint16_t target_ecu = 0x0100, bool activate_routing = true);

  [[nodiscard]] const std::vector<anl::core::TraceTimestamps>& RecordedTraces() const noexcept {
    return traces_;
  }

 private:
  void PumpCanBus(UdsClientNode& client, UdsServerNode& server, int max_steps);
  bool PerformUdpDiscovery(DoipUdsTransactionResult& result);
  bool PerformTcpRoutingActivation(anl::transport::ITransportEndpoint& client_tcp,
                                   anl::transport::ITransportEndpoint& server_tcp,
                                   uint16_t tester_sa, DoipUdsTransactionResult& result);

  std::unique_ptr<anl::core::VirtualClockStrategy> owned_clock_;
  anl::core::IClockStrategy* clock_ = nullptr;
  std::unique_ptr<anl::transport::PcapngCanWriter> pcap_writer_;
  std::unique_ptr<anl::transport::VirtualCanBroker> broker_;
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::vector<anl::core::TraceTimestamps> traces_;
  std::string last_error_;
  bool started_ = false;
};

void RegisterCanUdsDoipAdapters(anl::gateway::ProtocolAdapterRegistry& registry);

}  // namespace anl::adapters::can_uds_doip
