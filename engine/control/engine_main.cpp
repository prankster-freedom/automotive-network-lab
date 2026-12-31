#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "anl_version.hpp"
#include "control/control_server.hpp"
#include "control/e2e_runner.hpp"
#include "control/metrics_diff.hpp"
#include "control/scenario_loader.hpp"

namespace {

std::atomic<bool> g_shutdown_requested{false};

void OnSignal(int) { g_shutdown_requested.store(true, std::memory_order_release); }

void PrintUsage() {
  std::cout << "使い方:\n"
            << "  anl_engine --version\n"
            << "  anl_engine run --scenario <json> [--profile <name>] [--seed <n>] "
               "[--clock virtual|realtime] [--out-dir <dir>]\n"
            << "  anl_engine serve [--host 127.0.0.1] [--port 8080] [--ws-port 8081] "
               "[--scenarios-dir scenarios] [--runs-dir work/runs]\n"
            << "  anl_engine compare --baseline <summary1.json> --candidate <summary2.json>\n"
            << "  anl_engine validate --scenario <json>\n";
}

int CmdRun(int argc, char* argv[]) {
  std::string scenario_path;
  std::string profile_override;
  std::string clock_override;
  std::string out_dir = "work/runs/cli-run";
  uint64_t seed_override = 0;
  bool has_seed = false;

  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
    if (arg == "--scenario") {
      scenario_path = next();
    } else if (arg == "--profile") {
      profile_override = next();
    } else if (arg == "--clock") {
      clock_override = next();
    } else if (arg == "--seed") {
      seed_override = std::stoull(next());
      has_seed = true;
    } else if (arg == "--out-dir") {
      out_dir = next();
    }
  }
  if (scenario_path.empty()) {
    std::cerr << "--scenario を指定してください\n";
    return 2;
  }
  anl::control::ScenarioDefinition scenario;
  std::string err;
  if (!anl::control::LoadScenarioFile(scenario_path, scenario, &err)) {
    std::cerr << err << "\n";
    return 2;
  }
  if (!profile_override.empty()) scenario.profile_name = profile_override;
  if (!clock_override.empty()) scenario.traffic.clock_strategy = clock_override;
  if (has_seed) scenario.traffic.seed = seed_override;

  const auto result = anl::control::E2EScenarioRunner::RunBatch(scenario, out_dir);
  std::cout << "E2E 完了: run_id=" << result.run_id << " status=" << result.status
            << " samples=" << result.snapshot.sample_count
            << " p50_us=" << result.snapshot.total_latency.p50_us
            << " p99_us=" << result.snapshot.total_latency.p99_us
            << " loss_rate=" << result.snapshot.loss_rate
            << " passed=" << (result.passed_thresholds ? "true" : "false") << "\n";
  if (!result.failure_reason.empty()) {
    std::cerr << "判定理由: " << result.failure_reason << "\n";
  }
  return result.passed_thresholds ? 0 : 1;
}

int CmdServe(int argc, char* argv[]) {
  anl::control::ControlServerConfig cfg;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
    if (arg == "--host") {
      cfg.host = next();
    } else if (arg == "--port") {
      cfg.http_port = static_cast<uint16_t>(std::stoul(next()));
    } else if (arg == "--ws-port") {
      cfg.ws_port = static_cast<uint16_t>(std::stoul(next()));
    } else if (arg == "--scenarios-dir") {
      cfg.scenarios_dir = next();
    } else if (arg == "--runs-dir") {
      cfg.runs_dir = next();
    }
  }
  anl::control::ControlServer server(cfg);
  if (!server.Start()) {
    std::cerr << "ControlServer 起動失敗: " << server.LastError() << "\n";
    return 1;
  }
  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);
  std::cout << "ANL ControlServer 起動済: HTTP=" << server.HttpBaseUrl() << " WS=" << server.WsUrl()
            << std::endl;
  while (!g_shutdown_requested.load(std::memory_order_acquire)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  server.Stop();
  return 0;
}

int CmdCompare(int argc, char* argv[]) {
  std::string base_path;
  std::string cand_path;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    auto next = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
    if (arg == "--baseline") base_path = next();
    if (arg == "--candidate") cand_path = next();
  }
  anl::profiling::MetricsSnapshot base_snap;
  anl::profiling::MetricsSnapshot cand_snap;
  std::string err;
  if (!anl::control::LoadSummaryJsonFile(base_path, base_snap, &err) ||
      !anl::control::LoadSummaryJsonFile(cand_path, cand_snap, &err)) {
    std::cerr << err << "\n";
    return 2;
  }
  const auto diff = anl::control::ComputeMetricsDiff(base_snap, cand_snap);
  std::cout << anl::control::SerializeMetricsDiffJson(diff) << "\n";
  return 0;
}

int CmdValidate(int argc, char* argv[]) {
  std::string scenario_path;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--scenario" && i + 1 < argc) {
      scenario_path = argv[++i];
    }
  }
  anl::control::ScenarioDefinition def;
  std::string err;
  if (!anl::control::LoadScenarioFile(scenario_path, def, &err)) {
    std::cerr << err << "\n";
    return 2;
  }
  std::vector<std::string> val_errs;
  if (!anl::control::ValidateScenario(def, val_errs)) {
    for (const auto& e : val_errs) {
      std::cerr << "検証エラー: " << e << "\n";
    }
    return 1;
  }
  std::cout << "シナリオ検証 OK: " << def.scenario_id << "\n";
  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  if (argc < 2) {
    PrintUsage();
    return 2;
  }
  const std::string cmd = argv[1];
  if (cmd == "--help" || cmd == "-h") {
    PrintUsage();
    return 0;
  }
  if (cmd == "--version" || cmd == "-V") {
    std::cout << "anl_engine " << kAnlVersionString << "\n";
    return 0;
  }
  if (cmd == "run") return CmdRun(argc, argv);
  if (cmd == "serve") return CmdServe(argc, argv);
  if (cmd == "compare") return CmdCompare(argc, argv);
  if (cmd == "validate") return CmdValidate(argc, argv);
  std::cerr << "不明なサブコマンド: " << cmd << "\n";
  PrintUsage();
  return 2;
}
