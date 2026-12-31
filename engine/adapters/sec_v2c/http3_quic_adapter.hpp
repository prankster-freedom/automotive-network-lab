#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace anl::adapters::sec_v2c {

struct Http3QuicRunConfig {
  bool use_hybrid_pqc = true;  // true: X25519MLKEM768, false: X25519
  std::string request_path = "/vehicle/v1/components/ecu1/data/vin";
  uint32_t payload_bytes = 2420;
  uint32_t request_count = 4;
};

struct Http3QuicExchangeResult {
  bool handshake_completed = false;
  bool hybrid_pqc = false;
  std::string negotiated_group;
  std::string alpn;
  uint64_t quic_packets_exchanged = 0;
  uint64_t total_quic_bytes = 0;
  uint32_t http3_streams_completed = 0;
  bool payload_matched = false;
  double handshake_us = 0.0;
  std::vector<anl::core::TraceTimestamps> traces;
  std::string error;
};

// ngtcp2 1.27.1 + nghttp3 1.20.0 + OpenSSL 3.5.10 による HTTP/3 (QUIC v1) アダプタ
// （protocol_id = "http3_quic" / ARC-PROTO-003）。
class Http3QuicAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  Http3QuicAdapter() = default;
  ~Http3QuicAdapter() override = default;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  // 実 QUIC v1 + TLS 1.3 (X25519 / X25519MLKEM768) + nghttp3 ストリーム交換をローカル実行する。
  [[nodiscard]] Http3QuicExchangeResult RunLoopbackExchange(const Http3QuicRunConfig& run_cfg);

 private:
  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::string last_error_;
  bool started_ = false;
};

}  // namespace anl::adapters::sec_v2c
