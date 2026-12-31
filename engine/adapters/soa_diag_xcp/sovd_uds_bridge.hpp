#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "gateway/protocol_adapter.hpp"

namespace httplib {
class Server;
}

namespace anl::adapters::soa_diag_xcp {

// SOVD REST データリソースから UDS リクエスト PDU へのマッピング結果（純粋ロジック）。
struct SovdToUdsMapping {
  bool valid = false;
  uint16_t did = 0;
  std::vector<uint8_t> uds_request;
  int http_error_status = 400;
  std::string error_code;
  std::string error_message;
};

struct UdsToSovdMapping {
  int http_status = 200;
  bool is_positive = false;
  uint8_t nrc = 0;
  std::string sovd_error_code;
  std::string decoded_value;
  std::string raw_hex;
};

// SOVD REST パス・操作から UDS PDU を生成する純粋関数（FR-001 / FR-002 / ARC-PROTO-002）。
[[nodiscard]] SovdToUdsMapping MapSovdDataReadToUds(std::string_view data_id);
[[nodiscard]] SovdToUdsMapping MapSovdDataWriteToUds(std::string_view data_id,
                                                     const std::vector<uint8_t>& value_bytes);
[[nodiscard]] SovdToUdsMapping MapSovdFaultsReadToUds();
[[nodiscard]] SovdToUdsMapping MapSovdOperationToUds(std::string_view op_id);

// UDS 応答 PDU（正応答 / 0x7F Negative Response Code）を SOVD HTTP ステータス・応答へ変換する。
[[nodiscard]] UdsToSovdMapping MapUdsResponseToSovd(const std::vector<uint8_t>& uds_response);

// ADASIS v3 道路線形＋ego 座標系ペイロードのエンコード/デコード純粋関数（B-1 シナリオ用）。
struct AdasisHorizonMessage {
  uint32_t path_id = 1;
  uint32_t offset_cm = 0;
  int32_t curvature_inv_m_e6 = 0;
  int16_t slope_deg_e2 = 0;
  uint16_t speed_limit_kph = 80;
  uint64_t ego_timestamp_ns = 0;
  std::vector<uint8_t> extension_bytes;
};

[[nodiscard]] std::vector<uint8_t> EncodeAdasisHorizon(const AdasisHorizonMessage& msg,
                                                       std::size_t min_total_bytes = 0);
[[nodiscard]] bool DecodeAdasisHorizon(const std::vector<uint8_t>& raw,
                                       AdasisHorizonMessage& out_msg);

// ASAM SOVD REST Server → SOVD2UDS → DoipUdsGatewayAdapter ブリッジ（protocol_id = "sovd_uds"）。
class SovdUdsBridgeAdapter final : public anl::gateway::IProtocolAdapter {
 public:
  SovdUdsBridgeAdapter();
  ~SovdUdsBridgeAdapter() override;

  bool Configure(const anl::gateway::AdapterNodeConfig& cfg) override;
  bool Start() override;
  void Stop() override;
  bool Publish(const anl::core::SignalEnvelope& env) override;
  void SetOnReceive(ReceiveCallback cb) override;
  [[nodiscard]] anl::gateway::AdapterCapabilities GetCapabilities() const override;
  [[nodiscard]] std::string LastError() const override { return last_error_; }

  [[nodiscard]] uint16_t BoundPort() const noexcept { return bound_port_; }
  [[nodiscard]] std::string BaseUrl() const;
  [[nodiscard]] std::vector<anl::core::TraceTimestamps> RecordedTraces() const;

 private:
  void RegisterRoutes();

  anl::gateway::AdapterNodeConfig cfg_;
  ReceiveCallback on_receive_;
  std::unique_ptr<httplib::Server> server_;
  std::thread server_thread_;
  uint16_t bound_port_ = 0;
  std::atomic<bool> started_{false};
  std::vector<anl::core::TraceTimestamps> traces_;
  std::string last_error_;
};

}  // namespace anl::adapters::soa_diag_xcp
