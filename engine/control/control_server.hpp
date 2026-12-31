#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "control/e2e_runner.hpp"
#include "control/scenario_loader.hpp"

namespace httplib {
class Server;
}
namespace ix {
class WebSocketServer;
}

namespace anl::control {

struct ControlServerConfig {
  std::string host = "127.0.0.1";
  uint16_t http_port = 8080;  // 0 で OS 自動割当
  uint16_t ws_port = 8081;    // 0 で OS 自動割当
  std::string scenarios_dir = "scenarios";
  std::string runs_dir = "work/runs";
};

// REST (cpp-httplib) + WebSocket (IXWebSocket) 制御サーバー（ARC-UI-001 / FR-020）。
class ControlServer {
 public:
  explicit ControlServer(ControlServerConfig cfg = {});
  ~ControlServer();

  ControlServer(const ControlServer&) = delete;
  ControlServer& operator=(const ControlServer&) = delete;

  bool Start();
  void Stop();

  [[nodiscard]] bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
  [[nodiscard]] uint16_t HttpPort() const noexcept { return bound_http_port_; }
  [[nodiscard]] uint16_t WsPort() const noexcept { return bound_ws_port_; }
  [[nodiscard]] std::string HttpBaseUrl() const;
  [[nodiscard]] std::string WsUrl() const;
  [[nodiscard]] std::string LastError() const { return last_error_; }

 private:
  struct RunRecord {
    std::string run_id;
    std::string scenario_id;
    std::string profile_name;
    std::string output_dir;
    std::shared_ptr<ActiveRunSession> session;
    E2ERunResult completed_result;
    bool has_completed_result = false;
  };

  void RegisterRoutes();
  void BroadcastTelemetry(const std::string& run_id, const std::string& status,
                          const anl::profiling::MetricsSnapshot& snapshot,
                          const RuntimeImpairmentConfig& impairment);
  [[nodiscard]] bool FindScenarioById(const std::string& scenario_id,
                                      ScenarioDefinition& out_def) const;

  ControlServerConfig cfg_;
  std::unique_ptr<httplib::Server> http_server_;
  std::unique_ptr<ix::WebSocketServer> ws_server_;
  std::thread http_thread_;
  uint16_t bound_http_port_ = 0;
  uint16_t bound_ws_port_ = 0;
  std::atomic<bool> running_{false};
  std::string last_error_;

  mutable std::mutex mutex_;
  std::vector<ScenarioDefinition> scenarios_;
  std::unordered_map<std::string, RunRecord> runs_;
  uint64_t run_seq_ = 0;
};

}  // namespace anl::control
