#include "adapters/can_uds_doip/uds_isotp_node.hpp"

#include <atomic>
#include <cstdarg>
#include <cstring>

namespace {

std::atomic<anl::core::IClockStrategy*> g_active_uds_clock{nullptr};

uint64_t CurrentUdsNowNs() noexcept {
  if (auto* clock = g_active_uds_clock.load(std::memory_order_acquire)) {
    return clock->NowNs();
  }
  return 0;
}

}  // namespace

extern "C" {

uint32_t UDSMillis(void) { return static_cast<uint32_t>(CurrentUdsNowNs() / 1'000'000ULL); }

uint32_t isotp_user_get_us(void) { return static_cast<uint32_t>(CurrentUdsNowNs() / 1'000ULL); }

void isotp_user_debug(const char* /*message*/, ...) {}

int isotp_user_send_can(const uint32_t arbitration_id, const uint8_t* data, const uint8_t size,
                        void* arg) {
  auto* ctx = static_cast<anl::adapters::can_uds_doip::IsoTpCanContext*>(arg);
  if (ctx == nullptr || ctx->bus == nullptr || data == nullptr || size > 64) {
    return ISOTP_RET_ERROR;
  }
  anl::transport::CanFrame frame;
  frame.format =
      (size > anl::transport::kCanClassicMaxPayload) ? anl::transport::CanFormat::kFd : ctx->format;
  frame.can_id = arbitration_id;
  frame.is_extended_id = arbitration_id > 0x7FFU;
  frame.brs = ctx->brs;
  frame.length = size;
  std::memcpy(frame.data.data(), data, size);
  if (ctx->clock != nullptr) {
    frame.timestamps.t0_proto_tx_ns = ctx->clock->NowNs();
  }
  if (!ctx->bus->Transmit(ctx->node_id, frame)) {
    return ISOTP_RET_NOSPACE;
  }
  ++ctx->tx_frame_count;
  return ISOTP_RET_OK;
}

}  // extern "C"

namespace anl::adapters::can_uds_doip {

ScopedIso14229Clock::ScopedIso14229Clock(anl::core::IClockStrategy* clock) noexcept
    : prev_clock_(g_active_uds_clock.exchange(clock, std::memory_order_acq_rel)) {}

ScopedIso14229Clock::~ScopedIso14229Clock() noexcept {
  g_active_uds_clock.store(prev_clock_, std::memory_order_release);
}

UdsServerNode::UdsServerNode(anl::transport::ICanTransport& bus, anl::core::IClockStrategy& clock,
                             uint32_t node_id, uint32_t rx_phys_id, uint32_t tx_phys_id,
                             uint32_t rx_func_id)
    : clock_(clock), rx_phys_id_(rx_phys_id), rx_func_id_(rx_func_id) {
  ctx_.bus = &bus;
  ctx_.clock = &clock;
  ctx_.node_id = node_id;

  ScopedIso14229Clock guard(&clock_);
  (void)UDSServerTpISOTpCInit(&tp_, rx_phys_id, tx_phys_id, rx_func_id);
  tp_.phys_link.user_send_can_arg = &ctx_;
  tp_.func_link.user_send_can_arg = &ctx_;
  (void)UDSServerInit(&server_);
  server_.tp = &tp_.hdl;
  server_.fn = &UdsServerNode::HandleEvent;
  server_.fn_data = this;
  server_.p2_ms = 50;
  server_.p2_star_ms = 5000;
  server_.s3_ms = 5000;
  // SecurityAccess の初期ブート遅延をテスト/実験向けに解除しておく。
  server_.sec_access_boot_delay_timer = 0;

  did_store_[0xF190] = {'A', 'N', 'L', '0', '0', '0', '0', '0', '0',
                        '0', '0', '0', '0', '0', '0', '0', '1'};
  did_store_[0x0100] = {0xDE, 0xAD, 0xBE, 0xEF};
}

void UdsServerNode::Poll() {
  ScopedIso14229Clock guard(&clock_);
  UDSServerPoll(&server_);
}

void UdsServerNode::OnCanFrame(const anl::transport::CanFrame& frame) {
  ScopedIso14229Clock guard(&clock_);
  const auto* bytes = reinterpret_cast<const uint8_t*>(frame.data.data());
  if (frame.can_id == rx_phys_id_) {
    isotp_on_can_message(&tp_.phys_link, bytes, static_cast<uint8_t>(frame.length));
  } else if (frame.can_id == rx_func_id_) {
    isotp_on_can_message(&tp_.func_link, bytes, static_cast<uint8_t>(frame.length));
  }
}

void UdsServerNode::SetSeedAndKey(std::vector<uint8_t> seed, std::vector<uint8_t> expected_key) {
  seed_ = std::move(seed);
  expected_key_ = std::move(expected_key);
}

void UdsServerNode::SetDidValue(uint16_t did, std::vector<uint8_t> value) {
  did_store_[did] = std::move(value);
}

const std::vector<uint8_t>* UdsServerNode::FindDidValue(uint16_t did) const {
  const auto it = did_store_.find(did);
  return (it != did_store_.end()) ? &it->second : nullptr;
}

UDSErr_t UdsServerNode::HandleEvent(UDSServer_t* srv, UDSEvent_t evt, void* arg) {
  auto* self = static_cast<UdsServerNode*>(srv->fn_data);
  return (self != nullptr) ? self->OnEvent(evt, arg) : UDS_NRC_GeneralReject;
}

UDSErr_t UdsServerNode::OnEvent(UDSEvent_t evt, void* arg) {
  switch (evt) {
    case UDS_EVT_DiagSessCtrl: {
      auto* req = static_cast<UDSDiagSessCtrlArgs_t*>(arg);
      if (req->type == 0x01 || req->type == 0x02 || req->type == 0x03) {
        return UDS_PositiveResponse;
      }
      return UDS_NRC_SubFunctionNotSupported;
    }
    case UDS_EVT_SecAccessRequestSeed: {
      auto* req = static_cast<UDSSecAccessRequestSeedArgs_t*>(arg);
      if (req->level != 0x01) {
        return UDS_NRC_SubFunctionNotSupported;
      }
      return static_cast<UDSErr_t>(
          req->copySeed(&server_, seed_.data(), static_cast<uint16_t>(seed_.size())));
    }
    case UDS_EVT_SecAccessValidateKey: {
      auto* req = static_cast<UDSSecAccessValidateKeyArgs_t*>(arg);
      if (req->level != 0x01) {
        return UDS_NRC_SubFunctionNotSupported;
      }
      if (req->len != expected_key_.size() ||
          std::memcmp(req->key, expected_key_.data(), expected_key_.size()) != 0) {
        return UDS_NRC_InvalidKey;
      }
      return UDS_PositiveResponse;
    }
    case UDS_EVT_ReadDataByIdent:
      return OnReadDid(static_cast<UDSRDBIArgs_t*>(arg));
    case UDS_EVT_WriteDataByIdent:
      return OnWriteDid(static_cast<UDSWDBIArgs_t*>(arg));
    default:
      return UDS_NRC_ServiceNotSupported;
  }
}

UDSErr_t UdsServerNode::OnReadDid(UDSRDBIArgs_t* args) {
  const auto it = did_store_.find(args->dataId);
  if (it == did_store_.end()) {
    return UDS_NRC_RequestOutOfRange;
  }
  return static_cast<UDSErr_t>(
      args->copy(&server_, it->second.data(), static_cast<uint16_t>(it->second.size())));
}

UDSErr_t UdsServerNode::OnWriteDid(UDSWDBIArgs_t* args) {
  if (args->dataId == 0x0100 && server_.securityLevel == 0) {
    return UDS_NRC_SecurityAccessDenied;
  }
  if (args->dataId != 0x0100 && args->dataId != 0xF190 && args->dataId != 0x0200) {
    return UDS_NRC_RequestOutOfRange;
  }
  if (args->len == 0) {
    return UDS_NRC_IncorrectMessageLengthOrInvalidFormat;
  }
  did_store_[args->dataId].assign(args->data, args->data + args->len);
  return UDS_PositiveResponse;
}

UdsClientNode::UdsClientNode(anl::transport::ICanTransport& bus, anl::core::IClockStrategy& clock,
                             uint32_t node_id, uint32_t tx_phys_id, uint32_t rx_phys_id,
                             uint32_t tx_func_id)
    : clock_(clock), rx_phys_id_(rx_phys_id) {
  ctx_.bus = &bus;
  ctx_.clock = &clock;
  ctx_.node_id = node_id;

  ScopedIso14229Clock guard(&clock_);
  (void)UDSClientTpISOTpCInit(&tp_, rx_phys_id, tx_phys_id, tx_func_id);
  tp_.phys_link.user_send_can_arg = &ctx_;
  tp_.func_link.user_send_can_arg = &ctx_;
  (void)UDSClientInit(&client_);
  client_.tp = &tp_.hdl;
  client_.fn = &UdsClientNode::HandleClientEvent;
  client_.fn_data = this;
  client_.p2_ms = 500;
  client_.p2_star_ms = 5000;
}

bool UdsClientNode::SendRawRequest(const std::vector<uint8_t>& request) {
  has_response_ = false;
  last_err_ = UDS_OK;
  last_response_.clear();
  ScopedIso14229Clock guard(&clock_);
  last_err_ = UDSSendBytes(&client_, request.data(), static_cast<uint16_t>(request.size()));
  return last_err_ == UDS_OK;
}

void UdsClientNode::Poll() {
  ScopedIso14229Clock guard(&clock_);
  (void)UDSClientPoll(&client_);
}

void UdsClientNode::OnCanFrame(const anl::transport::CanFrame& frame) {
  ScopedIso14229Clock guard(&clock_);
  if (frame.can_id == rx_phys_id_) {
    isotp_on_can_message(&tp_.phys_link, reinterpret_cast<const uint8_t*>(frame.data.data()),
                         static_cast<uint8_t>(frame.length));
  }
}

int UdsClientNode::HandleClientEvent(UDSClient_t* client, UDSEvent_t evt, void* ev_data) {
  auto* self = static_cast<UdsClientNode*>(client->fn_data);
  if (self == nullptr) {
    return UDS_OK;
  }
  if (evt == UDS_EVT_ResponseReceived) {
    self->last_response_.assign(client->recv_buf, client->recv_buf + client->recv_size);
    self->has_response_ = true;
  } else if (evt == UDS_EVT_Err && ev_data != nullptr) {
    self->last_err_ = *static_cast<UDSErr_t*>(ev_data);
    if (client->recv_size > 0 && client->recv_buf[0] == 0x7F) {
      self->last_response_.assign(client->recv_buf, client->recv_buf + client->recv_size);
      self->has_response_ = true;
    }
  }
  return UDS_OK;
}

}  // namespace anl::adapters::can_uds_doip
