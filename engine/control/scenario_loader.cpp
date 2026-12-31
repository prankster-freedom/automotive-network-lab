#include "control/scenario_loader.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <glaze/glaze.hpp>
#include <sstream>
#include <unordered_set>

#include "platform/platform_presets.hpp"

namespace anl::control {
namespace {

bool IsValidTopologyKind(std::string_view kind) noexcept {
  return kind == "canfd_zcu_1722_someip" || kind == "doip_uds_docan" ||
         kind == "a2_ctrl_xcp_can_contention" || kind == "b1_adasis_someip_dds_zenoh" ||
         kind == "b2_qnx_meter_vs_hv_aaos_ivi" || kind == "b2_canfd_vhal_grpc_aaos" ||
         kind == "c1_h3_vs_tcp_sovd_pqc_diag" || kind == "c2_vss_uprotocol_mqtt_v2c" ||
         kind == "c2_vss_grpc_mqtt_v2c";
}

bool IsValidNodeRole(std::string_view role) noexcept {
  return role == "client" || role == "server" || role == "gateway" || role == "loopback";
}

bool IsValidClockStrategy(std::string_view clock) noexcept {
  return clock == "virtual" || clock == "realtime";
}

void ValidateNodesAndLinks(const ScenarioDefinition& def, std::vector<std::string>& out_errors) {
  std::unordered_set<std::string> node_ids;
  if (def.nodes.size() < 2) {
    out_errors.emplace_back("nodes は 2 件以上必要です");
  }
  for (std::size_t i = 0; i < def.nodes.size(); ++i) {
    const auto& n = def.nodes[i];
    if (n.id.empty()) {
      out_errors.emplace_back("nodes[" + std::to_string(i) + "].id が空です");
    } else if (!node_ids.insert(n.id).second) {
      out_errors.emplace_back("nodes に重複 ID があります: " + n.id);
    }
    if (!IsValidNodeRole(n.role)) {
      out_errors.emplace_back("nodes[" + n.id + "].role が不正です: " + n.role);
    }
    if (n.protocol_id.empty()) {
      out_errors.emplace_back("nodes[" + n.id + "].protocol_id が空です");
    }
  }

  if (def.links.empty()) {
    out_errors.emplace_back("links は 1 件以上必要です");
  }
  std::unordered_set<std::string> link_ids;
  for (std::size_t i = 0; i < def.links.size(); ++i) {
    const auto& l = def.links[i];
    if (l.id.empty() || !link_ids.insert(l.id).second) {
      out_errors.emplace_back("links[" + std::to_string(i) + "].id が空または重複しています");
    }
    if (node_ids.find(l.source) == node_ids.end()) {
      out_errors.emplace_back("links[" + l.id +
                              "].source が未定義ノードを参照しています: " + l.source);
    }
    if (node_ids.find(l.target) == node_ids.end()) {
      out_errors.emplace_back("links[" + l.id +
                              "].target が未定義ノードを参照しています: " + l.target);
    }
    if (l.source == l.target && !l.source.empty()) {
      out_errors.emplace_back("links[" + l.id + "] の source と target が同一です: " + l.source);
    }
    if (l.loss_rate < 0.0 || l.loss_rate > 1.0) {
      out_errors.emplace_back("links[" + l.id + "].loss_rate は 0.0〜1.0 の範囲で指定してください");
    }
    if (l.base_delay_us < 0.0 || l.jitter_us < 0.0) {
      out_errors.emplace_back("links[" + l.id + "] の遅延・ジッタは 0 以上で指定してください");
    }
    if (!l.profile_name.empty()) {
      anl::platform::PresetId pid{};
      if (!anl::platform::TryParsePresetId(l.profile_name, pid)) {
        out_errors.emplace_back("links[" + l.id + "].profile_name が未対応です: " + l.profile_name);
      }
    }
  }
}

}  // namespace

bool ValidateScenario(const ScenarioDefinition& def, std::vector<std::string>& out_errors) {
  out_errors.clear();
  if (def.scenario_id.empty()) {
    out_errors.emplace_back("scenario_id が空です");
  }
  if (def.title.empty()) {
    out_errors.emplace_back("title が空です");
  }
  if (!IsValidTopologyKind(def.topology_kind)) {
    out_errors.emplace_back("topology_kind が未対応です: " + def.topology_kind);
  }
  anl::platform::PresetId pid{};
  if (!anl::platform::TryParsePresetId(def.profile_name, pid)) {
    out_errors.emplace_back("profile_name が未対応です: " + def.profile_name);
  }
  if (def.traffic.period_us == 0) {
    out_errors.emplace_back("traffic.period_us は 1 以上が必要です");
  }
  if (def.traffic.message_count == 0) {
    out_errors.emplace_back("traffic.message_count は 1 以上が必要です");
  }
  if (def.traffic.payload_bytes == 0 || def.traffic.payload_bytes > 65536) {
    out_errors.emplace_back("traffic.payload_bytes は 1〜65536 の範囲で指定してください");
  }
  if (def.traffic.continuous_interval_ms < 50) {
    out_errors.emplace_back("traffic.continuous_interval_ms は 50 以上が必要です");
  }
  if (!IsValidClockStrategy(def.traffic.clock_strategy)) {
    out_errors.emplace_back("traffic.clock_strategy が不正です: " + def.traffic.clock_strategy);
  }
  if (def.thresholds.max_p99_us < 0.0 || def.thresholds.max_loss_rate < 0.0 ||
      def.thresholds.max_loss_rate > 1.0) {
    out_errors.emplace_back("thresholds の値域が不正です");
  }
  ValidateNodesAndLinks(def, out_errors);
  return out_errors.empty();
}

bool ParseScenarioJson(std::string_view json_text, ScenarioDefinition& out_def, std::string* err) {
  ScenarioDefinition parsed;
  const auto ec = glz::read<glz::opts{.error_on_unknown_keys = false}>(parsed, json_text);
  if (ec) {
    if (err != nullptr) {
      *err = "シナリオ JSON パースエラー: " + glz::format_error(ec, json_text);
    }
    return false;
  }
  out_def = std::move(parsed);
  return true;
}

bool LoadScenarioFile(const std::string& path, ScenarioDefinition& out_def, std::string* err) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open()) {
    if (err != nullptr) {
      *err = "シナリオファイルを開けません: " + path;
    }
    return false;
  }
  std::ostringstream oss;
  oss << ifs.rdbuf();
  return ParseScenarioJson(oss.str(), out_def, err);
}

std::vector<ScenarioDefinition> LoadScenariosFromDirectory(const std::string& dir,
                                                           std::vector<std::string>* out_errors) {
  std::vector<ScenarioDefinition> results;
  namespace fs = std::filesystem;
  std::error_code ec;
  if (!fs::exists(dir, ec)) {
    if (out_errors != nullptr) {
      out_errors->emplace_back("シナリオディレクトリが存在しません: " + dir);
    }
    return results;
  }
  std::vector<fs::path> json_files;
  for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
    if (entry.is_regular_file() && entry.path().extension() == ".json") {
      json_files.push_back(entry.path());
    }
  }
  std::sort(json_files.begin(), json_files.end());
  for (const auto& file_path : json_files) {
    ScenarioDefinition def;
    std::string parse_err;
    if (!LoadScenarioFile(file_path.string(), def, &parse_err)) {
      if (out_errors != nullptr) {
        out_errors->push_back(file_path.string() + ": " + parse_err);
      }
      continue;
    }
    std::vector<std::string> val_errs;
    if (!ValidateScenario(def, val_errs)) {
      if (out_errors != nullptr) {
        for (const auto& ve : val_errs) {
          out_errors->push_back(file_path.string() + ": " + ve);
        }
      }
      continue;
    }
    results.push_back(std::move(def));
  }
  return results;
}

std::string SerializeScenarioJson(const ScenarioDefinition& def) {
  std::string out;
  const auto ec = glz::write<glz::opts{.prettify = true}>(def, out);
  if (ec) {
    return {};
  }
  return out;
}

std::string SerializeScenarioListJson(const std::vector<ScenarioDefinition>& defs) {
  std::string out;
  const auto ec = glz::write<glz::opts{.prettify = true}>(defs, out);
  if (ec) {
    return {};
  }
  return out;
}

}  // namespace anl::control
