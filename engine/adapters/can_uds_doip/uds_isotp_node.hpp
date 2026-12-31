#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "core/clock_strategy.hpp"
#include "transport/can_transport.hpp"

extern "C" {
#include <iso14229.h>
}

namespace anl::adapters::can_uds_doip {

// iso14229 の C コールバックへ渡す CAN ノード文脈。
struct IsoTpCanContext {
  anl::transport::ICanTransport* bus = nullptr;
  anl::core::IClockStrategy* clock = nullptr;
  uint32_t node_id = 0;
  anl::transport::CanFormat format = anl::transport::CanFormat::kClassic;
  bool brs = false;
  uint64_t tx_frame_count = 0;
};

// UDSMillis() / isotp_user_get_us() の参照時計を切り替えるスコープガード。
class ScopedIso14229Clock {
 public:
  explicit ScopedIso14229Clock(anl::core::IClockStrategy* clock) noexcept;
  ~ScopedIso14229Clock() noexcept;
  ScopedIso14229Clock(const ScopedIso14229Clock&) = delete;
  ScopedIso14229Clock& operator=(const ScopedIso14229Clock&) = delete;

 private:
  anl::core::IClockStrategy* prev_clock_ = nullptr;
};

// 保護 DID 0x0100（SecurityAccess Level 1 必須）等を持つ仮想 ECU UDS サーバー。
class UdsServerNode {
 public:
  UdsServerNode(anl::transport::ICanTransport& bus, anl::core::IClockStrategy& clock,
                uint32_t node_id, uint32_t rx_phys_id, uint32_t tx_phys_id,
                uint32_t rx_func_id = 0x7DF);

  void Poll();
  void OnCanFrame(const anl::transport::CanFrame& frame);
  void SetSeedAndKey(std::vector<uint8_t> seed, std::vector<uint8_t> expected_key);
  void SetDidValue(uint16_t did, std::vector<uint8_t> value);
  [[nodiscard]] const std::vector<uint8_t>* FindDidValue(uint16_t did) const;

  [[nodiscard]] uint8_t CurrentSession() const noexcept { return server_.sessionType; }
  [[nodiscard]] uint8_t SecurityLevel() const noexcept { return server_.securityLevel; }
  [[nodiscard]] uint32_t RxPhysId() const noexcept { return rx_phys_id_; }
  [[nodiscard]] uint32_t RxFuncId() const noexcept { return rx_func_id_; }
  [[nodiscard]] uint64_t TxFrameCount() const noexcept { return ctx_.tx_frame_count; }

 private:
  static UDSErr_t HandleEvent(UDSServer_t* srv, UDSEvent_t evt, void* arg);
  UDSErr_t OnEvent(UDSEvent_t evt, void* arg);
  UDSErr_t OnReadDid(UDSRDBIArgs_t* args);
  UDSErr_t OnWriteDid(UDSWDBIArgs_t* args);

  anl::core::IClockStrategy& clock_;
  IsoTpCanContext ctx_;
  UDSTpISOTpC_t tp_{};
  UDSServer_t server_{};
  uint32_t rx_phys_id_ = 0;
  uint32_t rx_func_id_ = 0;
  std::vector<uint8_t> seed_{0x12, 0x34, 0x56, 0x78};
  std::vector<uint8_t> expected_key_{0xED, 0xCB, 0xA9, 0x87};
  std::unordered_map<uint16_t, std::vector<uint8_t>> did_store_;
};

// 単一/マルチフレーム ISO-TP 上で UDS リクエストを送信・応答待機するクライアントノード。
class UdsClientNode {
 public:
  UdsClientNode(anl::transport::ICanTransport& bus, anl::core::IClockStrategy& clock,
                uint32_t node_id, uint32_t tx_phys_id, uint32_t rx_phys_id,
                uint32_t tx_func_id = 0x7DF);

  bool SendRawRequest(const std::vector<uint8_t>& request);
  void Poll();
  void OnCanFrame(const anl::transport::CanFrame& frame);

  [[nodiscard]] bool HasResponse() const noexcept { return has_response_; }
  [[nodiscard]] const std::vector<uint8_t>& LastResponse() const noexcept { return last_response_; }
  [[nodiscard]] UDSErr_t LastError() const noexcept { return last_err_; }
  [[nodiscard]] uint32_t RxPhysId() const noexcept { return rx_phys_id_; }
  [[nodiscard]] uint64_t TxFrameCount() const noexcept { return ctx_.tx_frame_count; }

 private:
  static int HandleClientEvent(UDSClient_t* client, UDSEvent_t evt, void* ev_data);

  anl::core::IClockStrategy& clock_;
  IsoTpCanContext ctx_;
  UDSTpISOTpC_t tp_{};
  UDSClient_t client_{};
  uint32_t rx_phys_id_ = 0;
  bool has_response_ = false;
  UDSErr_t last_err_ = UDS_OK;
  std::vector<uint8_t> last_response_;
};

}  // namespace anl::adapters::can_uds_doip
