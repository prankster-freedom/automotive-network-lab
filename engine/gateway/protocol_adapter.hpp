#pragma once

#include <cctype>
#include <cstdint>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>

#include "core/signal_envelope.hpp"

namespace anl::gateway {

// プロトコルアダプタがサポートする機能宣言（ARC-E2E-001）。
struct AdapterCapabilities {
  std::string protocol_id;
  bool supports_can_frames = false;
  bool supports_multiframe_tp = false;
  bool supports_reliable_transport = false;
  bool supports_service_discovery = false;
  bool supports_fault_scenarios = true;
  uint32_t max_payload_bytes = 0;
};

// 外部 YAML / JSON 設定または CLI 上書きで与える共通設定（FR-001〜FR-003）。
struct AdapterNodeConfig {
  std::string node_id = "node0";
  std::string protocol_id;
  std::string role = "loopback";           // loopback / server / client / gateway
  std::string scenario_mode = "normal";    // normal / 異常系名
  std::string transport_mode = "default";  // udp_tp / tcp / ntscf / tscf 等
  uint64_t period_us = 1000;
  uint32_t message_count = 10;
  uint32_t payload_bytes = 64;
  uint64_t nominal_bitrate_bps = 500'000ULL;
  uint64_t data_bitrate_bps = 2'000'000ULL;
  bool can_brs = true;
  anl::core::QoSClass qos = anl::core::QoSClass::kBestEffort;
  uint32_t mtu_bytes = 1400;
  uint32_t tp_segment_bytes = 1392;
  std::string local_ip = "127.0.0.10";
  uint16_t local_port = 0;
  std::string remote_ip = "127.0.0.20";
  uint16_t remote_port = 0;
  std::string output_dir;
  std::string profile_name = "NativeBaseline";
  std::unordered_map<std::string, std::string> extra_params;
};

// 異種プロトコルを共通エンベロープで接続する抽象契約（ARC-E2E-001 / FR-011）。
class IProtocolAdapter {
 public:
  using ReceiveCallback = std::function<void(const anl::core::SignalEnvelope&)>;

  virtual ~IProtocolAdapter() = default;

  virtual bool Configure(const AdapterNodeConfig& cfg) = 0;
  virtual bool Start() = 0;
  virtual void Stop() = 0;
  virtual bool Publish(const anl::core::SignalEnvelope& env) = 0;
  virtual void SetOnReceive(ReceiveCallback cb) = 0;
  [[nodiscard]] virtual AdapterCapabilities GetCapabilities() const = 0;
  [[nodiscard]] virtual std::string LastError() const { return {}; }
};

namespace detail {

inline std::string TrimAscii(std::string_view sv) {
  while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())) != 0) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())) != 0) {
    sv.remove_suffix(1);
  }
  return std::string(sv);
}

inline std::string UnquoteValue(std::string s) {
  if (s.size() >= 2 &&
      ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
    return s.substr(1, s.size() - 2);
  }
  return s;
}

inline bool ParseBoolValue(std::string_view v, bool& out) {
  if (v == "true" || v == "1" || v == "yes" || v == "on") {
    out = true;
    return true;
  }
  if (v == "false" || v == "0" || v == "no" || v == "off") {
    out = false;
    return true;
  }
  return false;
}

inline bool ParseUint64Value(std::string_view v, uint64_t& out) {
  if (v.empty()) {
    return false;
  }
  uint64_t val = 0;
  for (const char ch : v) {
    if (ch < '0' || ch > '9') {
      return false;
    }
    val = val * 10 + static_cast<uint64_t>(ch - '0');
  }
  out = val;
  return true;
}

inline bool ApplyConfigKeyValue(const std::string& key, const std::string& raw_val,
                                AdapterNodeConfig& cfg, std::string* err) {
  const std::string val = UnquoteValue(TrimAscii(raw_val));
  uint64_t num = 0;
  bool flag = false;

  if (key == "node_id") {
    cfg.node_id = val;
  } else if (key == "protocol_id" || key == "protocol") {
    cfg.protocol_id = val;
  } else if (key == "role") {
    cfg.role = val;
  } else if (key == "scenario_mode" || key == "scenario") {
    cfg.scenario_mode = val;
  } else if (key == "transport_mode" || key == "mode") {
    cfg.transport_mode = val;
  } else if (key == "local_ip") {
    cfg.local_ip = val;
  } else if (key == "remote_ip") {
    cfg.remote_ip = val;
  } else if (key == "output_dir") {
    cfg.output_dir = val;
  } else if (key == "profile_name" || key == "profile") {
    cfg.profile_name = val;
  } else if (key == "qos") {
    if (val == "reliable" || val == "kReliable") {
      cfg.qos = anl::core::QoSClass::kReliable;
    } else if (val == "realtime" || val == "kRealTimeControl") {
      cfg.qos = anl::core::QoSClass::kRealTimeControl;
    } else if (val == "diagnostic" || val == "kDiagnostic") {
      cfg.qos = anl::core::QoSClass::kDiagnostic;
    } else {
      cfg.qos = anl::core::QoSClass::kBestEffort;
    }
  } else if (key == "can_brs") {
    if (!ParseBoolValue(val, flag)) {
      if (err != nullptr) {
        *err = "不正なブール値: " + key + "=" + val;
      }
      return false;
    }
    cfg.can_brs = flag;
  } else if (key == "period_us" || key == "message_count" || key == "payload_bytes" ||
             key == "nominal_bitrate_bps" || key == "data_bitrate_bps" || key == "mtu_bytes" ||
             key == "tp_segment_bytes" || key == "local_port" || key == "remote_port") {
    if (!ParseUint64Value(val, num)) {
      if (err != nullptr) {
        *err = "不正な数値: " + key + "=" + val;
      }
      return false;
    }
    if (key == "period_us") cfg.period_us = num;
    if (key == "message_count") cfg.message_count = static_cast<uint32_t>(num);
    if (key == "payload_bytes") cfg.payload_bytes = static_cast<uint32_t>(num);
    if (key == "nominal_bitrate_bps") cfg.nominal_bitrate_bps = num;
    if (key == "data_bitrate_bps") cfg.data_bitrate_bps = num;
    if (key == "mtu_bytes") cfg.mtu_bytes = static_cast<uint32_t>(num);
    if (key == "tp_segment_bytes") cfg.tp_segment_bytes = static_cast<uint32_t>(num);
    if (key == "local_port") cfg.local_port = static_cast<uint16_t>(num);
    if (key == "remote_port") cfg.remote_port = static_cast<uint16_t>(num);
  } else {
    cfg.extra_params[key] = val;
  }
  return true;
}

inline bool ParseFlatJsonConfig(std::string_view text, AdapterNodeConfig& cfg, std::string* err) {
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t q1 = text.find('"', pos);
    if (q1 == std::string_view::npos) {
      break;
    }
    const std::size_t q2 = text.find('"', q1 + 1);
    if (q2 == std::string_view::npos) {
      if (err != nullptr) {
        *err = "JSON キーの閉じ引用符がありません";
      }
      return false;
    }
    const std::string key(text.substr(q1 + 1, q2 - q1 - 1));
    const std::size_t colon = text.find(':', q2 + 1);
    if (colon == std::string_view::npos) {
      if (err != nullptr) {
        *err = "JSON コロンが見つかりません: " + key;
      }
      return false;
    }
    std::size_t vstart = colon + 1;
    while (vstart < text.size() && std::isspace(static_cast<unsigned char>(text[vstart])) != 0) {
      ++vstart;
    }
    std::size_t vend = vstart;
    if (vstart < text.size() && text[vstart] == '"') {
      const std::size_t qend = text.find('"', vstart + 1);
      if (qend == std::string_view::npos) {
        if (err != nullptr) {
          *err = "JSON 文字列値の閉じ引用符がありません: " + key;
        }
        return false;
      }
      vend = qend + 1;
    } else {
      while (vend < text.size() && text[vend] != ',' && text[vend] != '}') {
        ++vend;
      }
    }
    if (!ApplyConfigKeyValue(key, std::string(text.substr(vstart, vend - vstart)), cfg, err)) {
      return false;
    }
    pos = vend;
  }
  return true;
}

}  // namespace detail

// フラット key-value YAML または JSON から AdapterNodeConfig を読み込む純粋関数（FR-003）。
[[nodiscard]] inline bool ParseAdapterNodeConfigYamlOrJson(std::string_view content,
                                                           AdapterNodeConfig& out_cfg,
                                                           std::string* err = nullptr) {
  const std::string trimmed = detail::TrimAscii(content);
  if (trimmed.empty()) {
    if (err != nullptr) {
      *err = "設定内容が空です";
    }
    return false;
  }
  if (trimmed.front() == '{') {
    return detail::ParseFlatJsonConfig(trimmed, out_cfg, err);
  }
  std::istringstream iss(trimmed);
  std::string line;
  while (std::getline(iss, line)) {
    const std::size_t hash_pos = line.find('#');
    if (hash_pos != std::string::npos) {
      line.erase(hash_pos);
    }
    const std::string clean = detail::TrimAscii(line);
    if (clean.empty()) {
      continue;
    }
    const std::size_t colon = clean.find(':');
    if (colon == std::string::npos) {
      if (err != nullptr) {
        *err = "YAML 行の書式が不正です: " + clean;
      }
      return false;
    }
    const std::string key = detail::TrimAscii(clean.substr(0, colon));
    const std::string val = detail::TrimAscii(clean.substr(colon + 1));
    if (key.empty() || !detail::ApplyConfigKeyValue(key, val, out_cfg, err)) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] inline bool LoadAdapterNodeConfigFile(const std::string& path,
                                                    AdapterNodeConfig& out_cfg,
                                                    std::string* err = nullptr) {
  std::ifstream ifs(path);
  if (!ifs.is_open()) {
    if (err != nullptr) {
      *err = "設定ファイルを開けません: " + path;
    }
    return false;
  }
  std::ostringstream oss;
  oss << ifs.rdbuf();
  return ParseAdapterNodeConfigYamlOrJson(oss.str(), out_cfg, err);
}

}  // namespace anl::gateway
