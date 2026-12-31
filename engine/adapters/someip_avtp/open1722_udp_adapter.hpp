#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "adapters/someip_avtp/avtp_acf_codec.hpp"
#include "core/clock_strategy.hpp"
#include "gateway/protocol_adapter.hpp"
#include "transport/fault_injection_queue.hpp"
#include "transport/ip_transport.hpp"

namespace anl::adapters::someip_avtp {

struct Open1722AdapterConfig {
  AvtpStreamMode mode = AvtpStreamMode::kNtscf;
  uint64_t stream_id = 0x0011223344556677ULL;
  std::size_t tscf_batch_size = 4;  // TSCF モード時の 1 パケット集約フレーム数
  anl::transport::EndpointAddress local_addr{"127.0.0.10", 0};
  anl::transport::EndpointAddress remote_addr{"127.0.0.20", 0};
  anl::transport::FaultInjectionConfig fault_cfg{};
};

// Open1722 v0.9.8 (AVTP-UDP / NTSCF・TSCF / ACF-CAN・XL) 上の IProtocolAdapter。
class Open1722UdpAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  explicit Open1722UdpAdapter(anl::core::IClockStrategy* clock = nullptr);
  ~Open1722UdpAdapter() override;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool ConfigureDirect(const Open1722AdapterConfig& cfg);
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  bool SendCanFrame(const anl::transport::CanFrame& frame);
  std::size_t FlushPendingBatch();
  std::size_t PollReceiveAll(std::vector<AvtpUdpEnvelope>& out_packets);

  [[nodiscard]] uint16_t BoundPort() const;
  void SetRemoteAddress(const anl::transport::EndpointAddress& remote) {
    cfg_.remote_addr = remote;
  }
  [[nodiscard]] uint64_t SequenceGapCount() const noexcept { return seq_gaps_; }

 private:
  bool SendBatchEnvelope(const std::vector<anl::transport::CanFrame>& frames);

  anl::core::IClockStrategy* clock_ = nullptr;
  Open1722AdapterConfig cfg_;
  anl::transport::FaultInjectionQueue fault_queue_;
  std::unique_ptr<anl::transport::ITransportEndpoint> endpoint_;
  ReceiveCallback on_receive_;
  std::vector<anl::transport::CanFrame> pending_batch_;
  uint32_t encap_seq_ = 0;
  uint8_t avtp_seq_ = 0;
  bool has_last_rx_seq_ = false;
  uint8_t last_rx_seq_ = 0;
  uint64_t seq_gaps_ = 0;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::someip_avtp
