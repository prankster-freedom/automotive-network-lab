#include "control/control_server.hpp"

#include <httplib.h>
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocketServer.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <glaze/glaze.hpp>
#include <sstream>

#include "anl_version.hpp"
#include "control/metrics_diff.hpp"
#include "core/clock_strategy.hpp"
#include "platform/platform_presets.hpp"
#include "profiling/exporters.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace anl::control {
namespace detail {

struct StartRunRequestDto {
  std::string scenario_id;
  std::string profile_name;
  std::string clock_strategy;
  uint64_t seed = 0;
  bool has_seed = false;
  uint32_t max_cycles = 0;
  bool batch_mode = false;
  double extra_delay_us = 0.0;
  double jitter_us = 0.0;
  double loss_rate = 0.0;
  std::array<bool, 4> stage_enabled = {true, true, true, true};
};

struct ImpairmentPatchDto {
  double extra_delay_us = 0.0;
  double jitter_us = 0.0;
  double loss_rate = 0.0;
  std::array<bool, 4> stage_enabled = {true, true, true, true};
};

struct JsonClockDiagDto {
  std::string platform_name;
  uint64_t clock_frequency_hz = 0;
  uint64_t median_call_cost_ns = 0;
  uint64_t p99_call_cost_ns = 0;
  uint64_t uncertainty_tick_ns = 0;
  bool likely_tsc_backed = false;
  bool timer_period_1ms_applied = false;
  bool power_throttling_disabled = false;
  bool high_res_waitable_timer_available = false;
  std::string note;
};

struct HealthResponseDto {
  std::string status = "ok";
  std::string version = kAnlVersionString;
  std::string ws_url;
  JsonClockDiagDto clock_diag;
  std::vector<std::string> presets;
};

struct StartRunResponseDto {
  std::string run_id;
  std::string scenario_id;
  std::string profile_name;
  std::string status;
  std::string ws_url;
  JsonClockDiagDto clock_diag;
};

struct ArtifactItemDto {
  std::string name;
  std::string path;
  std::string download_url;
  uint64_t size_bytes = 0;
  bool exists = false;
};

struct ArtifactsResponseDto {
  std::string run_id;
  std::string output_dir;
  std::vector<ArtifactItemDto> artifacts;
};

struct RunListItemDto {
  std::string run_id;
  std::string scenario_id;
  std::string profile_name;
  std::string status;
  double p99_us = 0.0;
  double p50_us = 0.0;
  double messages_per_sec = 0.0;
  double loss_rate = 0.0;
};

struct ErrorResponseDto {
  std::string error;
};

}  // namespace detail

namespace {

using detail::ArtifactItemDto;
using detail::ArtifactsResponseDto;
using detail::ErrorResponseDto;
using detail::HealthResponseDto;
using detail::ImpairmentPatchDto;
using detail::JsonClockDiagDto;
using detail::RunListItemDto;
using detail::StartRunRequestDto;
using detail::StartRunResponseDto;

uint16_t AllocateEphemeralPort(const std::string& host) {
#ifdef _WIN32
  SOCKET sock = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (sock == INVALID_SOCKET) return 0;
#else
  int sock = ::socket(AF_INET, SOCK_STREAM, 0);
  if (sock < 0) return 0;
#endif
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = 0;
  if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  }
  uint16_t port = 0;
  if (::bind(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
    sockaddr_in bound{};
#ifdef _WIN32
    int len = sizeof(bound);
#else
    socklen_t len = sizeof(bound);
#endif
    if (::getsockname(sock, reinterpret_cast<sockaddr*>(&bound), &len) == 0) {
      port = ntohs(bound.sin_port);
    }
  }
#ifdef _WIN32
  ::closesocket(sock);
#else
  ::close(sock);
#endif
  return port;
}

void ApplyCorsHeaders(httplib::Response& res) {
  res.set_header("Access-Control-Allow-Origin", "*");
  res.set_header("Access-Control-Allow-Methods", "GET, POST, PATCH, OPTIONS");
  res.set_header("Access-Control-Allow-Headers", "Content-Type");
}

bool IsAllowedArtifactFilename(const std::string& name) noexcept {
  return name == "summary.md" || name == "latency_breakdown.svg" || name == "latency_ccdf.svg" ||
         name == "summary.json" || name == "metrics.csv" || name == "capture.pcapng" ||
         name == "trace.pftrace";
}

std::string ContentTypeForArtifact(const std::string& name) {
  if (name == "summary.md") return "text/markdown; charset=utf-8";
  if (name == "latency_breakdown.svg" || name == "latency_ccdf.svg") return "image/svg+xml";
  if (name == "summary.json") return "application/json; charset=utf-8";
  if (name == "metrics.csv") return "text/csv; charset=utf-8";
  return "application/octet-stream";
}

JsonClockDiagDto ConvertClockDiag(const anl::core::ClockDiagnostics& d) {
  return {d.platform_name,
          d.clock_frequency_hz,
          d.median_call_cost_ns,
          d.p99_call_cost_ns,
          d.uncertainty_tick_ns,
          d.likely_tsc_backed,
          d.timer_period_1ms_applied,
          d.power_throttling_disabled,
          d.high_res_waitable_timer_available,
          d.note};
}

template <typename T>
std::string WriteJson(const T& obj) {
  std::string buf;
  (void)glz::write<glz::opts{.prettify = false}>(obj, buf);
  return buf;
}

std::vector<ArtifactItemDto> MakeArtifactDtos(const std::string& run_id,
                                              const std::vector<RunArtifactInfo>& list) {
  std::vector<ArtifactItemDto> out;
  out.reserve(list.size());
  for (const auto& a : list) {
    out.push_back(ArtifactItemDto{a.name, a.path, "/api/v1/runs/" + run_id + "/artifacts/" + a.name,
                                  a.size_bytes, a.exists});
  }
  return out;
}

}  // namespace

ControlServer::ControlServer(ControlServerConfig cfg) : cfg_(std::move(cfg)) {}

ControlServer::~ControlServer() { Stop(); }

bool ControlServer::Start() {
  if (running_.load(std::memory_order_acquire)) {
    return true;
  }
  ix::initNetSystem();
  std::filesystem::create_directories(cfg_.runs_dir);

  {
    std::lock_guard<std::mutex> lock(mutex_);
    scenarios_ = LoadScenariosFromDirectory(cfg_.scenarios_dir);
  }

  bound_ws_port_ = (cfg_.ws_port == 0) ? AllocateEphemeralPort(cfg_.host) : cfg_.ws_port;
  if (bound_ws_port_ == 0) {
    last_error_ = "WebSocket 空きポートの確保に失敗しました";
    return false;
  }

  ws_server_ = std::make_unique<ix::WebSocketServer>(bound_ws_port_, cfg_.host);
  ws_server_->setOnClientMessageCallback([](std::shared_ptr<ix::ConnectionState>, ix::WebSocket& ws,
                                            const ix::WebSocketMessagePtr& msg) {
    if (msg->type == ix::WebSocketMessageType::Open) {
      ws.send(R"({"type":"connected","channel":"/ws/v1/telemetry"})");
    }
  });
  const auto listen_res = ws_server_->listen();
  if (!listen_res.first) {
    last_error_ = "WebSocket listen 失敗: " + listen_res.second;
    ws_server_.reset();
    return false;
  }
  ws_server_->start();

  http_server_ = std::make_unique<httplib::Server>();
  RegisterRoutes();

  if (cfg_.http_port == 0) {
    const int p = http_server_->bind_to_any_port(cfg_.host);
    if (p <= 0) {
      last_error_ = "HTTP 空きポートのバインドに失敗しました";
      ws_server_->stop();
      ws_server_.reset();
      http_server_.reset();
      return false;
    }
    bound_http_port_ = static_cast<uint16_t>(p);
  } else {
    if (!http_server_->bind_to_port(cfg_.host, cfg_.http_port)) {
      last_error_ = "HTTP ポートのバインドに失敗しました: " + std::to_string(cfg_.http_port);
      ws_server_->stop();
      ws_server_.reset();
      http_server_.reset();
      return false;
    }
    bound_http_port_ = cfg_.http_port;
  }

  running_.store(true, std::memory_order_release);
  http_thread_ = std::thread([this]() { (void)http_server_->listen_after_bind(); });
  return true;
}

void ControlServer::Stop() {
  if (!running_.exchange(false, std::memory_order_acq_rel)) {
    return;
  }

  std::vector<std::shared_ptr<ActiveRunSession>> active_sessions;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& [id, rec] : runs_) {
      if (rec.session) {
        active_sessions.push_back(rec.session);
      }
    }
  }
  for (auto& s : active_sessions) {
    (void)s->Stop();
  }

  if (http_server_) {
    http_server_->stop();
  }
  if (http_thread_.joinable()) {
    http_thread_.join();
  }
  if (ws_server_) {
    ws_server_->stop();
    ws_server_.reset();
  }
  http_server_.reset();
}

std::string ControlServer::HttpBaseUrl() const {
  return "http://" + cfg_.host + ":" + std::to_string(bound_http_port_);
}

std::string ControlServer::WsUrl() const {
  return "ws://" + cfg_.host + ":" + std::to_string(bound_ws_port_) + "/ws/v1/telemetry";
}

bool ControlServer::FindScenarioById(const std::string& scenario_id,
                                     ScenarioDefinition& out_def) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& s : scenarios_) {
    if (s.scenario_id == scenario_id) {
      out_def = s;
      return true;
    }
  }
  return false;
}

void ControlServer::BroadcastTelemetry(const std::string& run_id, const std::string& status,
                                       const anl::profiling::MetricsSnapshot& snapshot,
                                       const RuntimeImpairmentConfig& impairment) {
  if (!ws_server_) {
    return;
  }
  const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::system_clock::now().time_since_epoch())
                          .count();
  const std::string snap_json = anl::profiling::SerializeSummaryJson(snapshot);
  const std::string imp_json =
      WriteJson(ImpairmentPatchDto{impairment.extra_delay_us, impairment.jitter_us,
                                   impairment.loss_rate, impairment.stage_enabled});

  std::ostringstream oss;
  oss << R"({"type":"telemetry","run_id":")" << run_id << R"(","status":")" << status
      << R"(","timestamp_ms":)" << now_ms << R"(,"snapshot":)"
      << (snap_json.empty() ? "{}" : snap_json) << R"(,"impairment":)" << imp_json << "}";
  const std::string payload = oss.str();

  for (auto& client : ws_server_->getClients()) {
    if (client) {
      client->send(payload);
    }
  }
}

void ControlServer::RegisterRoutes() {
  http_server_->Options(R"(/api/.*)", [](const httplib::Request&, httplib::Response& res) {
    ApplyCorsHeaders(res);
    res.status = 204;
  });

  http_server_->Get("/api/v1/health", [this](const httplib::Request&, httplib::Response& res) {
    ApplyCorsHeaders(res);
    HealthResponseDto dto;
    dto.ws_url = WsUrl();
    dto.clock_diag = ConvertClockDiag(anl::core::RunClockSelfDiagnostics(false));
    for (const auto pid : anl::platform::AllPresetIds()) {
      dto.presets.emplace_back(anl::platform::PresetName(pid));
    }
    res.set_content(WriteJson(dto), "application/json; charset=utf-8");
  });

  http_server_->Get("/api/v1/scenarios", [this](const httplib::Request&, httplib::Response& res) {
    ApplyCorsHeaders(res);
    std::vector<ScenarioDefinition> copy;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      copy = scenarios_;
    }
    res.set_content(SerializeScenarioListJson(copy), "application/json; charset=utf-8");
  });

  http_server_->Get("/api/v1/runs", [this](const httplib::Request&, httplib::Response& res) {
    ApplyCorsHeaders(res);
    std::vector<RunListItemDto> items;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (const auto& [id, rec] : runs_) {
        RunListItemDto item;
        item.run_id = rec.run_id;
        item.scenario_id = rec.scenario_id;
        item.profile_name = rec.profile_name;
        if (rec.has_completed_result) {
          item.status = rec.completed_result.status;
          item.p99_us = rec.completed_result.snapshot.total_latency.p99_us;
          item.p50_us = rec.completed_result.snapshot.total_latency.p50_us;
          item.messages_per_sec = rec.completed_result.snapshot.messages_per_sec;
          item.loss_rate = rec.completed_result.snapshot.loss_rate;
        } else if (rec.session) {
          item.status = rec.session->Status();
          const auto last = rec.session->LastResult();
          const auto snap = (item.status != "running" && last.snapshot.sample_count > 0)
                                ? last.snapshot
                                : rec.session->CurrentSnapshot();
          item.p99_us = snap.total_latency.p99_us;
          item.p50_us = snap.total_latency.p50_us;
          item.messages_per_sec = snap.messages_per_sec;
          item.loss_rate = snap.loss_rate;
        }
        items.push_back(std::move(item));
      }
    }
    res.set_content(WriteJson(items), "application/json; charset=utf-8");
  });

  http_server_->Post("/api/v1/runs", [this](const httplib::Request& req, httplib::Response& res) {
    ApplyCorsHeaders(res);
    StartRunRequestDto body;
    const auto ec = glz::read<glz::opts{.error_on_unknown_keys = false}>(body, req.body);
    if (ec || body.scenario_id.empty()) {
      res.status = 400;
      res.set_content(WriteJson(ErrorResponseDto{"scenario_id を含む有効な JSON が必要です"}),
                      "application/json; charset=utf-8");
      return;
    }

    ScenarioDefinition scenario;
    if (!FindScenarioById(body.scenario_id, scenario)) {
      res.status = 404;
      res.set_content(WriteJson(ErrorResponseDto{"シナリオが見つかりません: " + body.scenario_id}),
                      "application/json; charset=utf-8");
      return;
    }

    if (!body.profile_name.empty()) {
      anl::platform::PresetId pid{};
      if (!anl::platform::TryParsePresetId(body.profile_name, pid)) {
        res.status = 400;
        res.set_content(WriteJson(ErrorResponseDto{"未対応の profile_name: " + body.profile_name}),
                        "application/json; charset=utf-8");
        return;
      }
      scenario.profile_name = body.profile_name;
    }
    if (!body.clock_strategy.empty()) {
      scenario.traffic.clock_strategy = body.clock_strategy;
    }
    if (body.has_seed || body.seed != 0) {
      scenario.traffic.seed = body.seed;
    }

    std::string run_id;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ++run_seq_;
      run_id = "run-" + std::to_string(run_seq_) + "-" + scenario.scenario_id;
    }
    const std::string out_dir = (std::filesystem::path(cfg_.runs_dir) / run_id).string();
    RuntimeImpairmentConfig imp{body.extra_delay_us, body.jitter_us, body.loss_rate,
                                body.stage_enabled};

    if (body.batch_mode) {
      const auto batch_res = E2EScenarioRunner::RunBatch(scenario, out_dir, run_id, imp);
      {
        std::lock_guard<std::mutex> lock(mutex_);
        RunRecord rec;
        rec.run_id = run_id;
        rec.scenario_id = scenario.scenario_id;
        rec.profile_name = scenario.profile_name;
        rec.output_dir = out_dir;
        rec.completed_result = batch_res;
        rec.has_completed_result = true;
        runs_[run_id] = std::move(rec);
      }
      BroadcastTelemetry(run_id, batch_res.status, batch_res.snapshot, imp);
      StartRunResponseDto resp{run_id,
                               scenario.scenario_id,
                               scenario.profile_name,
                               batch_res.status,
                               WsUrl(),
                               ConvertClockDiag(batch_res.snapshot.clock_diag)};
      res.status = 201;
      res.set_content(WriteJson(resp), "application/json; charset=utf-8");
      return;
    }

    auto session =
        std::make_shared<ActiveRunSession>(run_id, scenario, out_dir, imp, body.max_cycles);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      RunRecord rec;
      rec.run_id = run_id;
      rec.scenario_id = scenario.scenario_id;
      rec.profile_name = scenario.profile_name;
      rec.output_dir = out_dir;
      rec.session = session;
      runs_[run_id] = std::move(rec);
    }
    (void)session->Start([this](const std::string& rid, const std::string& st,
                                const anl::profiling::MetricsSnapshot& snap,
                                const RuntimeImpairmentConfig& cur_imp) {
      BroadcastTelemetry(rid, st, snap, cur_imp);
    });

    StartRunResponseDto resp{
        run_id,
        scenario.scenario_id,
        scenario.profile_name,
        "running",
        WsUrl(),
        ConvertClockDiag(anl::core::RunClockSelfDiagnostics(false)),
    };
    res.status = 201;
    res.set_content(WriteJson(resp), "application/json; charset=utf-8");
  });

  http_server_->Post(
      R"(/api/v1/runs/([^/]+)/stop)", [this](const httplib::Request& req, httplib::Response& res) {
        ApplyCorsHeaders(res);
        const std::string run_id = req.matches[1];
        std::shared_ptr<ActiveRunSession> session;
        E2ERunResult existing;
        bool has_existing = false;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          const auto it = runs_.find(run_id);
          if (it == runs_.end()) {
            res.status = 404;
            res.set_content(WriteJson(ErrorResponseDto{"run_id が見つかりません: " + run_id}),
                            "application/json; charset=utf-8");
            return;
          }
          session = it->second.session;
          has_existing = it->second.has_completed_result;
          existing = it->second.completed_result;
        }

        E2ERunResult stopped = session ? session->Stop() : existing;
        if (session) {
          std::lock_guard<std::mutex> lock(mutex_);
          auto& rec = runs_[run_id];
          rec.completed_result = stopped;
          rec.has_completed_result = true;
        } else if (!has_existing) {
          res.status = 409;
          res.set_content(WriteJson(ErrorResponseDto{"停止対象セッションがありません"}),
                          "application/json; charset=utf-8");
          return;
        }

        const std::string snap_json = anl::profiling::SerializeSummaryJson(stopped.snapshot);
        ArtifactsResponseDto art_dto{run_id, stopped.output_dir,
                                     MakeArtifactDtos(run_id, stopped.artifacts)};
        std::ostringstream oss;
        oss << R"({"run_id":")" << run_id << R"(","status":")" << stopped.status
            << R"(","summary":)" << (snap_json.empty() ? "{}" : snap_json) << R"(,"artifacts":)"
            << WriteJson(art_dto.artifacts) << "}";
        res.status = 200;
        res.set_content(oss.str(), "application/json; charset=utf-8");
      });

  http_server_->Patch(R"(/api/v1/runs/([^/]+)/impairment)", [this](const httplib::Request& req,
                                                                   httplib::Response& res) {
    ApplyCorsHeaders(res);
    const std::string run_id = req.matches[1];
    ImpairmentPatchDto patch;
    const auto ec = glz::read<glz::opts{.error_on_unknown_keys = false}>(patch, req.body);
    if (ec || patch.extra_delay_us < 0.0 || patch.jitter_us < 0.0 || patch.loss_rate < 0.0 ||
        patch.loss_rate > 1.0) {
      res.status = 400;
      res.set_content(WriteJson(ErrorResponseDto{"障害注入パラメータが不正です"}),
                      "application/json; charset=utf-8");
      return;
    }
    std::shared_ptr<ActiveRunSession> session;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = runs_.find(run_id);
      if (it == runs_.end() || !it->second.session) {
        res.status = 404;
        res.set_content(WriteJson(ErrorResponseDto{"実行中ランが見つかりません: " + run_id}),
                        "application/json; charset=utf-8");
        return;
      }
      session = it->second.session;
    }
    session->UpdateImpairment(RuntimeImpairmentConfig{patch.extra_delay_us, patch.jitter_us,
                                                      patch.loss_rate, patch.stage_enabled});
    res.status = 200;
    res.set_content(WriteJson(patch), "application/json; charset=utf-8");
  });

  http_server_->Get(R"(/api/v1/runs/([^/]+)/artifacts)", [this](const httplib::Request& req,
                                                                httplib::Response& res) {
    ApplyCorsHeaders(res);
    const std::string run_id = req.matches[1];
    std::string out_dir;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = runs_.find(run_id);
      if (it == runs_.end()) {
        res.status = 404;
        res.set_content(WriteJson(ErrorResponseDto{"run_id が見つかりません: " + run_id}),
                        "application/json; charset=utf-8");
        return;
      }
      out_dir = it->second.output_dir;
    }
    const auto list = CollectRunArtifacts(out_dir);
    ArtifactsResponseDto dto{run_id, out_dir, MakeArtifactDtos(run_id, list)};
    res.status = 200;
    res.set_content(WriteJson(dto), "application/json; charset=utf-8");
  });

  http_server_->Get(R"(/api/v1/runs/([^/]+)/artifacts/([^/]+))", [this](const httplib::Request& req,
                                                                        httplib::Response& res) {
    ApplyCorsHeaders(res);
    const std::string run_id = req.matches[1];
    const std::string filename = req.matches[2];
    if (!IsAllowedArtifactFilename(filename)) {
      res.status = 400;
      res.set_content(WriteJson(ErrorResponseDto{"許可されていないアーティファクト名です"}),
                      "application/json; charset=utf-8");
      return;
    }
    std::string out_dir;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = runs_.find(run_id);
      if (it == runs_.end()) {
        res.status = 404;
        res.set_content(WriteJson(ErrorResponseDto{"run_id が見つかりません"}),
                        "application/json; charset=utf-8");
        return;
      }
      out_dir = it->second.output_dir;
    }
    const auto full_path = std::filesystem::path(out_dir) / filename;
    std::ifstream ifs(full_path, std::ios::binary);
    if (!ifs.is_open()) {
      res.status = 404;
      res.set_content(WriteJson(ErrorResponseDto{"アーティファクトが未生成です"}),
                      "application/json; charset=utf-8");
      return;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    res.status = 200;
    res.set_content(oss.str(), ContentTypeForArtifact(filename));
  });

  http_server_->Get("/api/v1/compare", [this](const httplib::Request& req, httplib::Response& res) {
    ApplyCorsHeaders(res);
    const std::string base_id = req.get_param_value("baseline");
    const std::string cand_id = req.get_param_value("candidate");
    if (base_id.empty() || cand_id.empty()) {
      res.status = 400;
      res.set_content(WriteJson(ErrorResponseDto{"baseline と candidate クエリ引数が必要です"}),
                      "application/json; charset=utf-8");
      return;
    }
    anl::profiling::MetricsSnapshot base_snap;
    anl::profiling::MetricsSnapshot cand_snap;
    bool found_base = false;
    bool found_cand = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto fetch = [&](const std::string& rid, anl::profiling::MetricsSnapshot& out) -> bool {
        const auto it = runs_.find(rid);
        if (it == runs_.end()) return false;
        if (it->second.has_completed_result) {
          out = it->second.completed_result.snapshot;
          return true;
        }
        if (it->second.session) {
          out = it->second.session->CurrentSnapshot();
          return true;
        }
        return false;
      };
      found_base = fetch(base_id, base_snap);
      found_cand = fetch(cand_id, cand_snap);
    }
    if (!found_base || !found_cand) {
      res.status = 404;
      res.set_content(WriteJson(ErrorResponseDto{"指定された run_id が見つかりません"}),
                      "application/json; charset=utf-8");
      return;
    }
    const auto diff = ComputeMetricsDiff(base_snap, cand_snap);
    res.status = 200;
    res.set_content(SerializeMetricsDiffJson(diff), "application/json; charset=utf-8");
  });
}

}  // namespace anl::control
