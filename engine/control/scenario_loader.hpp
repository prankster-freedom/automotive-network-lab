#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace anl::control {

struct ScenarioNode {
  std::string id;
  std::string role = "loopback";  // client / server / gateway / loopback
  std::string protocol_id;
  std::string transport_mode = "default";
  std::string local_ip = "127.0.0.10";
  uint16_t local_port = 0;
};

struct ScenarioLink {
  std::string id;
  std::string source;
  std::string target;
  std::string protocol_id;
  uint64_t bandwidth_bps = 1'000'000'000ULL;
  double base_delay_us = 0.0;
  double jitter_us = 0.0;
  double loss_rate = 0.0;
  std::string profile_name = "NativeBaseline";
};

struct ScenarioTraffic {
  uint64_t period_us = 1000;
  uint32_t message_count = 32;
  uint32_t payload_bytes = 48;
  uint32_t continuous_interval_ms = 150;
  uint64_t seed = 42;
  std::string clock_strategy = "virtual";  // virtual | realtime
  bool enable_vsomeip_hop = false;
};

struct ScenarioThresholds {
  double max_p99_us = 250000.0;
  double max_loss_rate = 0.05;
};

// 宣言的 E2E トポロジ定義（FR-010 / ARC-UI-001）。
struct ScenarioDefinition {
  std::string scenario_id;
  std::string title;
  std::string description;
  std::string use_case;
  std::string topology_kind = "canfd_zcu_1722_someip";
  std::string profile_name = "NativeBaseline";
  std::vector<ScenarioNode> nodes;
  std::vector<ScenarioLink> links;
  ScenarioTraffic traffic;
  ScenarioThresholds thresholds;
};

// シナリオ定義の必須フィールド・参照整合・プリセット有効性を検証する純粋関数（FR-010）。
[[nodiscard]] bool ValidateScenario(const ScenarioDefinition& def,
                                    std::vector<std::string>& out_errors);

// JSON テキストまたはファイルから ScenarioDefinition を読み込む（glaze は .cpp に隔離）。
[[nodiscard]] bool ParseScenarioJson(std::string_view json_text, ScenarioDefinition& out_def,
                                     std::string* err = nullptr);
[[nodiscard]] bool LoadScenarioFile(const std::string& path, ScenarioDefinition& out_def,
                                    std::string* err = nullptr);
[[nodiscard]] std::vector<ScenarioDefinition> LoadScenariosFromDirectory(
    const std::string& dir, std::vector<std::string>* out_errors = nullptr);

[[nodiscard]] std::string SerializeScenarioJson(const ScenarioDefinition& def);
[[nodiscard]] std::string SerializeScenarioListJson(const std::vector<ScenarioDefinition>& defs);

}  // namespace anl::control
