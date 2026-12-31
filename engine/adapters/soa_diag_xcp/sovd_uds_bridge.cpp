#include "adapters/soa_diag_xcp/sovd_uds_bridge.hpp"

#include <httplib.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <glaze/glaze.hpp>
#include <iomanip>
#include <sstream>

#include "adapters/can_uds_doip/can_uds_doip_adapters.hpp"
#include "core/clock_strategy.hpp"

namespace anl::adapters::soa_diag_xcp {
namespace detail {

struct SovdComponentItem {
  std::string id;
  std::string name;
  std::string href;
};

struct SovdComponentsResponse {
  std::vector<SovdComponentItem> items;
};

struct SovdDataResponse {
  std::string id;
  std::string value;
  std::string raw_hex;
  uint16_t did = 0;
};

struct SovdErrorResponse {
  std::string error_code;
  std::string message;
  uint8_t uds_nrc = 0;
};

struct SovdWriteRequest {
  std::string hex_value;
};

}  // namespace detail

namespace {

std::string BytesToHex(const std::vector<uint8_t>& bytes) {
  std::ostringstream oss;
  oss << std::hex << std::uppercase << std::setfill('0');
  for (uint8_t b : bytes) {
    oss << std::setw(2) << static_cast<unsigned>(b);
  }
  return oss.str();
}

bool HexToBytes(std::string_view hex, std::vector<uint8_t>& out) {
  out.clear();
  if (hex.empty() || (hex.size() % 2) != 0) {
    return false;
  }
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
  };
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    const int hi = nibble(hex[i]);
    const int lo = nibble(hex[i + 1]);
    if (hi < 0 || lo < 0) return false;
    out.push_back(static_cast<uint8_t>((hi << 4) | lo));
  }
  return true;
}

template <typename T>
std::string ToJson(const T& v) {
  std::string buf;
  (void)glz::write<glz::opts{.prettify = false}>(v, buf);
  return buf;
}

uint16_t ResolveDid(std::string_view data_id) {
  if (data_id == "vin" || data_id == "F190" || data_id == "f190") return 0xF190;
  if (data_id == "sw_version" || data_id == "F195" || data_id == "f195") return 0xF195;
  if (data_id == "protected_cal" || data_id == "0100") return 0x0100;
  return 0;
}

}  // namespace

SovdToUdsMapping MapSovdDataReadToUds(std::string_view data_id) {
  SovdToUdsMapping m;
  const uint16_t did = ResolveDid(data_id);
  if (did == 0) {
    m.valid = false;
    m.http_error_status = 404;
    m.error_code = "resource-not-found";
    m.error_message = "未知の SOVD data_id です: " + std::string(data_id);
    return m;
  }
  m.valid = true;
  m.did = did;
  m.uds_request = {0x22, static_cast<uint8_t>((did >> 8) & 0xFF), static_cast<uint8_t>(did & 0xFF)};
  return m;
}

SovdToUdsMapping MapSovdDataWriteToUds(std::string_view data_id,
                                       const std::vector<uint8_t>& value_bytes) {
  SovdToUdsMapping m;
  const uint16_t did = ResolveDid(data_id);
  if (did == 0) {
    m.valid = false;
    m.http_error_status = 404;
    m.error_code = "resource-not-found";
    m.error_message = "未知の SOVD data_id です: " + std::string(data_id);
    return m;
  }
  if (value_bytes.empty() || value_bytes.size() > 256) {
    m.valid = false;
    m.http_error_status = 400;
    m.error_code = "invalid-parameter";
    m.error_message = "書込ペイロード長は 1〜256 バイトの範囲で指定してください";
    return m;
  }
  m.valid = true;
  m.did = did;
  m.uds_request.reserve(3 + value_bytes.size());
  m.uds_request.push_back(0x2E);
  m.uds_request.push_back(static_cast<uint8_t>((did >> 8) & 0xFF));
  m.uds_request.push_back(static_cast<uint8_t>(did & 0xFF));
  m.uds_request.insert(m.uds_request.end(), value_bytes.begin(), value_bytes.end());
  return m;
}

SovdToUdsMapping MapSovdFaultsReadToUds() {
  SovdToUdsMapping m;
  m.valid = true;
  // UDS 0x19 0x02 0xFF: reportDTCByStatusMask
  m.uds_request = {0x19, 0x02, 0xFF};
  return m;
}

SovdToUdsMapping MapSovdOperationToUds(std::string_view op_id) {
  SovdToUdsMapping m;
  if (op_id == "self_test") {
    m.valid = true;
    m.uds_request = {0x31, 0x01, 0x02, 0x03};
    return m;
  }
  m.valid = false;
  m.http_error_status = 404;
  m.error_code = "operation-not-found";
  m.error_message = "未知の SOVD operation です: " + std::string(op_id);
  return m;
}

UdsToSovdMapping MapUdsResponseToSovd(const std::vector<uint8_t>& uds_response) {
  UdsToSovdMapping out;
  out.raw_hex = BytesToHex(uds_response);
  if (uds_response.empty()) {
    out.http_status = 504;
    out.is_positive = false;
    out.sovd_error_code = "ecu-timeout";
    return out;
  }
  if (uds_response[0] == 0x7F && uds_response.size() >= 3) {
    out.is_positive = false;
    out.nrc = uds_response[2];
    switch (out.nrc) {
      case 0x33:  // securityAccessDenied
      case 0x35:  // invalidKey
        out.http_status = 403;
        out.sovd_error_code = "security-access-denied";
        break;
      case 0x31:  // requestOutOfRange
        out.http_status = 404;
        out.sovd_error_code = "request-out-of-range";
        break;
      case 0x13:  // incorrectMessageLengthOrInvalidFormat
        out.http_status = 400;
        out.sovd_error_code = "invalid-format";
        break;
      case 0x22:  // conditionsNotCorrect
        out.http_status = 409;
        out.sovd_error_code = "precondition-failed";
        break;
      default:
        out.http_status = 502;
        out.sovd_error_code = "uds-negative-response";
        break;
    }
    return out;
  }
  out.http_status = 200;
  out.is_positive = true;
  if (uds_response[0] == 0x62 && uds_response.size() > 3) {
    out.decoded_value.assign(reinterpret_cast<const char*>(uds_response.data() + 3),
                             uds_response.size() - 3);
  } else {
    out.decoded_value = out.raw_hex;
  }
  return out;
}

std::vector<uint8_t> EncodeAdasisHorizon(const AdasisHorizonMessage& msg,
                                         std::size_t min_total_bytes) {
  constexpr std::size_t kHeaderSize = 24;
  const std::size_t raw_size = kHeaderSize + msg.extension_bytes.size();
  const std::size_t total = std::max(raw_size, min_total_bytes);
  std::vector<uint8_t> buf(total, 0);
  auto put_u32 = [&](std::size_t off, uint32_t v) {
    buf[off] = static_cast<uint8_t>((v >> 24) & 0xFF);
    buf[off + 1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    buf[off + 2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    buf[off + 3] = static_cast<uint8_t>(v & 0xFF);
  };
  auto put_u16 = [&](std::size_t off, uint16_t v) {
    buf[off] = static_cast<uint8_t>((v >> 8) & 0xFF);
    buf[off + 1] = static_cast<uint8_t>(v & 0xFF);
  };
  buf[0] = 0xAD;  // Magic ADASIS v3 Horizon
  buf[1] = 0x03;
  put_u16(2, static_cast<uint16_t>(msg.extension_bytes.size()));
  put_u32(4, msg.path_id);
  put_u32(8, msg.offset_cm);
  put_u32(12, static_cast<uint32_t>(msg.curvature_inv_m_e6));
  put_u16(16, static_cast<uint16_t>(msg.slope_deg_e2));
  put_u16(18, msg.speed_limit_kph);
  put_u32(20, static_cast<uint32_t>(msg.ego_timestamp_ns & 0xFFFFFFFFULL));
  if (!msg.extension_bytes.empty()) {
    std::memcpy(buf.data() + kHeaderSize, msg.extension_bytes.data(), msg.extension_bytes.size());
  }
  return buf;
}

bool DecodeAdasisHorizon(const std::vector<uint8_t>& raw, AdasisHorizonMessage& out_msg) {
  constexpr std::size_t kHeaderSize = 24;
  if (raw.size() < kHeaderSize || raw[0] != 0xAD || raw[1] != 0x03) {
    return false;
  }
  auto get_u32 = [&](std::size_t off) -> uint32_t {
    return (static_cast<uint32_t>(raw[off]) << 24) | (static_cast<uint32_t>(raw[off + 1]) << 16) |
           (static_cast<uint32_t>(raw[off + 2]) << 8) | static_cast<uint32_t>(raw[off + 3]);
  };
  auto get_u16 = [&](std::size_t off) -> uint16_t {
    return static_cast<uint16_t>((static_cast<uint16_t>(raw[off]) << 8) | raw[off + 1]);
  };
  const uint16_t ext_len = get_u16(2);
  if (kHeaderSize + ext_len > raw.size()) {
    return false;
  }
  out_msg.path_id = get_u32(4);
  out_msg.offset_cm = get_u32(8);
  out_msg.curvature_inv_m_e6 = static_cast<int32_t>(get_u32(12));
  out_msg.slope_deg_e2 = static_cast<int16_t>(get_u16(16));
  out_msg.speed_limit_kph = get_u16(18);
  out_msg.ego_timestamp_ns = get_u32(20);
  out_msg.extension_bytes.assign(raw.begin() + kHeaderSize, raw.begin() + kHeaderSize + ext_len);
  return true;
}

SovdUdsBridgeAdapter::SovdUdsBridgeAdapter() = default;

SovdUdsBridgeAdapter::~SovdUdsBridgeAdapter() { Stop(); }

bool SovdUdsBridgeAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  if (cfg_.local_ip.empty()) {
    cfg_.local_ip = "127.0.0.1";
  }
  return true;
}

bool SovdUdsBridgeAdapter::Start() {
  if (started_.load(std::memory_order_acquire)) {
    return true;
  }
  server_ = std::make_unique<httplib::Server>();
  RegisterRoutes();
  if (cfg_.local_port == 0) {
    const int p = server_->bind_to_any_port(cfg_.local_ip);
    if (p <= 0) {
      last_error_ = "SOVD HTTP サーバーの空きポート確保に失敗しました";
      server_.reset();
      return false;
    }
    bound_port_ = static_cast<uint16_t>(p);
  } else {
    if (!server_->bind_to_port(cfg_.local_ip, cfg_.local_port)) {
      last_error_ = "SOVD HTTP サーバーのバインドに失敗しました";
      server_.reset();
      return false;
    }
    bound_port_ = cfg_.local_port;
  }
  started_.store(true, std::memory_order_release);
  server_thread_ = std::thread([this]() { (void)server_->listen_after_bind(); });
  return true;
}

void SovdUdsBridgeAdapter::Stop() {
  if (!started_.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  if (server_) {
    server_->stop();
  }
  if (server_thread_.joinable()) {
    server_thread_.join();
  }
  server_.reset();
}

bool SovdUdsBridgeAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (on_receive_) {
    on_receive_(env);
  }
  return true;
}

void SovdUdsBridgeAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities SovdUdsBridgeAdapter::GetCapabilities() const {
  return {"sovd_uds", false, true, true, false, true, 4096};
}

std::string SovdUdsBridgeAdapter::BaseUrl() const {
  return "http://" + cfg_.local_ip + ":" + std::to_string(bound_port_);
}

std::vector<anl::core::TraceTimestamps> SovdUdsBridgeAdapter::RecordedTraces() const {
  return traces_;
}

void SovdUdsBridgeAdapter::RegisterRoutes() {
  server_->Get("/vehicle/v1/components", [](const httplib::Request&, httplib::Response& res) {
    detail::SovdComponentsResponse resp;
    resp.items.push_back({"ecu1", "Primary Control ECU (DoIP/UDS)", "/vehicle/v1/components/ecu1"});
    res.status = 200;
    res.set_content(ToJson(resp), "application/json; charset=utf-8");
  });

  server_->Get(R"(/vehicle/v1/components/([^/]+)/data/([^/]+))", [this](const httplib::Request& req,
                                                                        httplib::Response& res) {
    const std::string data_id = req.matches[2];
    const auto mapping = MapSovdDataReadToUds(data_id);
    if (!mapping.valid) {
      res.status = mapping.http_error_status;
      res.set_content(
          ToJson(detail::SovdErrorResponse{mapping.error_code, mapping.error_message, 0}),
          "application/json; charset=utf-8");
      return;
    }
    anl::core::VirtualClockStrategy clock;
    anl::adapters::can_uds_doip::DoipUdsGatewayAdapter gw(&clock);
    anl::gateway::AdapterNodeConfig gcfg;
    gcfg.protocol_id = "can_uds_doip";
    (void)gw.Configure(gcfg);
    (void)gw.Start();
    const auto tx_res = gw.ExecuteScenarioTransaction(mapping.uds_request, 0x0E80, 0x0100, true);
    gw.Stop();
    traces_.insert(traces_.end(), tx_res.traces.begin(), tx_res.traces.end());

    const auto sovd = MapUdsResponseToSovd(tx_res.uds_response);
    res.status = sovd.http_status;
    if (!sovd.is_positive) {
      res.set_content(
          ToJson(detail::SovdErrorResponse{sovd.sovd_error_code, "UDS 負応答", sovd.nrc}),
          "application/json; charset=utf-8");
      return;
    }
    res.set_content(
        ToJson(detail::SovdDataResponse{data_id, sovd.decoded_value, sovd.raw_hex, mapping.did}),
        "application/json; charset=utf-8");
  });

  server_->Put(R"(/vehicle/v1/components/([^/]+)/data/([^/]+))", [this](const httplib::Request& req,
                                                                        httplib::Response& res) {
    const std::string data_id = req.matches[2];
    detail::SovdWriteRequest body;
    std::vector<uint8_t> bytes;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body) ||
        !HexToBytes(body.hex_value, bytes)) {
      res.status = 400;
      res.set_content(
          ToJson(detail::SovdErrorResponse{"invalid-parameter", "hex_value が不正です", 0}),
          "application/json; charset=utf-8");
      return;
    }
    const auto mapping = MapSovdDataWriteToUds(data_id, bytes);
    if (!mapping.valid) {
      res.status = mapping.http_error_status;
      res.set_content(
          ToJson(detail::SovdErrorResponse{mapping.error_code, mapping.error_message, 0}),
          "application/json; charset=utf-8");
      return;
    }
    anl::core::VirtualClockStrategy clock;
    anl::adapters::can_uds_doip::DoipUdsGatewayAdapter gw(&clock);
    anl::gateway::AdapterNodeConfig gcfg;
    gcfg.protocol_id = "can_uds_doip";
    (void)gw.Configure(gcfg);
    (void)gw.Start();
    const auto tx_res = gw.ExecuteScenarioTransaction(mapping.uds_request, 0x0E80, 0x0100, true);
    gw.Stop();
    traces_.insert(traces_.end(), tx_res.traces.begin(), tx_res.traces.end());

    const auto sovd = MapUdsResponseToSovd(tx_res.uds_response);
    res.status = sovd.http_status;
    if (!sovd.is_positive) {
      res.set_content(
          ToJson(detail::SovdErrorResponse{sovd.sovd_error_code, "UDS 書込拒否", sovd.nrc}),
          "application/json; charset=utf-8");
      return;
    }
    res.set_content(ToJson(detail::SovdDataResponse{data_id, "updated", sovd.raw_hex, mapping.did}),
                    "application/json; charset=utf-8");
  });
}

}  // namespace anl::adapters::soa_diag_xcp
