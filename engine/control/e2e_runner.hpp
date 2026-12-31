#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "control/scenario_loader.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace anl::control {

// 実行中にもアトミック／スレッド安全に動的変更可能な障害注入＆ステージ制御設定（FR-019 /
// ARC-UI-001）。
struct RuntimeImpairmentConfig {
  double extra_delay_us = 0.0;
  double jitter_us = 0.0;
  double loss_rate = 0.0;
  std::array<bool, 4> stage_enabled = {true, true, true, true};  // Stage A, B, C, D
};

struct RunArtifactInfo {
  std::string name;
  std::string path;
  uint64_t size_bytes = 0;
  bool exists = false;
};

struct E2ERunResult {
  std::string run_id;
  std::string scenario_id;
  std::string status = "completed";  // running / completed / stopped / error
  bool passed_thresholds = true;
  std::string failure_reason;
  std::string output_dir;
  uint64_t traces_count = 0;
  anl::profiling::MetricsSnapshot snapshot;
  std::vector<RunArtifactInfo> artifacts;
};

// 出力ディレクトリ内の標準 4 アーティファクト情報を収集する。
[[nodiscard]] std::vector<RunArtifactInfo> CollectRunArtifacts(const std::string& output_dir);

// 最小 E2E（CAN FD -> ZCU -> 1722/SOME/IP、DoIP -> UDS/DoCAN）を実行するランナー。
class E2EScenarioRunner {
 public:
  // バッチ同期実行（ヘッドレス CLI / L3 回帰用）。
  [[nodiscard]] static E2ERunResult RunBatch(
      const ScenarioDefinition& scenario, const std::string& output_dir,
      const std::string& run_id = "", const RuntimeImpairmentConfig& initial_impairment = {});
};

// 制御サーバー向け非同期実行セッション（100〜250 ms 周期テレメトリ Push + PATCH 動的変更）。
class ActiveRunSession {
 public:
  using TelemetryCallback = std::function<void(const std::string& run_id, const std::string& status,
                                               const anl::profiling::MetricsSnapshot& snapshot,
                                               const RuntimeImpairmentConfig& impairment)>;

  ActiveRunSession(std::string run_id, ScenarioDefinition scenario, std::string output_dir,
                   RuntimeImpairmentConfig initial_impairment = {},
                   uint32_t max_cycles = 0);  // 0 で Stop() まで継続
  ~ActiveRunSession();

  ActiveRunSession(const ActiveRunSession&) = delete;
  ActiveRunSession& operator=(const ActiveRunSession&) = delete;

  bool Start(TelemetryCallback on_telemetry);
  void UpdateImpairment(const RuntimeImpairmentConfig& cfg);
  E2ERunResult Stop();

  [[nodiscard]] std::string RunId() const { return run_id_; }
  [[nodiscard]] std::string ScenarioId() const { return scenario_.scenario_id; }
  [[nodiscard]] std::string OutputDir() const { return output_dir_; }
  [[nodiscard]] std::string Status() const;
  [[nodiscard]] RuntimeImpairmentConfig CurrentImpairment() const;
  [[nodiscard]] anl::profiling::MetricsSnapshot CurrentSnapshot() const;
  [[nodiscard]] std::vector<RunArtifactInfo> Artifacts() const;
  [[nodiscard]] E2ERunResult LastResult() const;

 private:
  void WorkerLoop(TelemetryCallback on_telemetry);
  void FinalizeArtifactsLocked();

  std::string run_id_;
  ScenarioDefinition scenario_;
  std::string output_dir_;
  uint32_t max_cycles_ = 0;

  mutable std::mutex mutex_;
  RuntimeImpairmentConfig impairment_;
  std::string status_ = "idle";
  std::string failure_reason_;
  anl::profiling::MetricsSnapshot latest_snapshot_;
  E2ERunResult final_result_;
  std::vector<anl::core::TraceTimestamps> all_traces_;

  std::atomic<bool> stop_requested_{false};
  std::atomic<bool> finished_{false};
  std::thread worker_;
};

}  // namespace anl::control
