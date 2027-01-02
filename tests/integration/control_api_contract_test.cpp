#include <gtest/gtest.h>
#include <httplib.h>
#include <ixwebsocket/IXWebSocket.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "control/control_server.hpp"

namespace {

std::string SourcePath(const std::string& rel) { return std::string(ANL_SOURCE_DIR) + "/" + rel; }

std::string ExtractJsonStringField(const std::string& json, const std::string& key) {
  const std::string needle = "\"" + key + "\":\"";
  const std::size_t pos = json.find(needle);
  if (pos == std::string::npos) return {};
  const std::size_t start = pos + needle.size();
  const std::size_t end = json.find('"', start);
  if (end == std::string::npos) return {};
  return json.substr(start, end - start);
}

TEST(ControlApiContractTest, RestAndWebSocketFullLifecycle) {
  const auto runs_dir = std::filesystem::temp_directory_path() / "anl_test_control_api_runs";
  std::error_code ec;
  std::filesystem::remove_all(runs_dir, ec);

  anl::control::ControlServerConfig cfg;
  cfg.host = "127.0.0.1";
  cfg.http_port = 0;
  cfg.ws_port = 0;
  cfg.scenarios_dir = SourcePath("scenarios/topologies");
  cfg.runs_dir = runs_dir.string();

  anl::control::ControlServer server(cfg);
  ASSERT_TRUE(server.Start()) << server.LastError();
  ASSERT_GT(server.HttpPort(), 0);
  ASSERT_GT(server.WsPort(), 0);

  httplib::Client cli("127.0.0.1", server.HttpPort());
  cli.set_connection_timeout(5, 0);
  cli.set_read_timeout(10, 0);

  // 1. GET /api/v1/health
  auto health = cli.Get("/api/v1/health");
  ASSERT_TRUE(health);
  EXPECT_EQ(health->status, 200);
  EXPECT_NE(health->body.find("NativeBaseline"), std::string::npos);
  EXPECT_NE(health->body.find("/ws/v1/telemetry"), std::string::npos);

  // 2. GET /api/v1/scenarios
  auto scenarios = cli.Get("/api/v1/scenarios");
  ASSERT_TRUE(scenarios);
  EXPECT_EQ(scenarios->status, 200);
  EXPECT_NE(scenarios->body.find("canfd_zcu_1722_someip"), std::string::npos);
  EXPECT_NE(scenarios->body.find("doip_uds_docan"), std::string::npos);

  // 3. WebSocket 接続してテレメトリ受信を確認
  ix::WebSocket ws;
  ws.setUrl(server.WsUrl());
  std::atomic<int> telemetry_count{0};
  std::atomic<bool> ws_connected{false};
  std::mutex msg_mtx;
  std::string last_telemetry;
  ws.setOnMessageCallback([&](const ix::WebSocketMessagePtr& msg) {
    if (msg->type == ix::WebSocketMessageType::Open) {
      ws_connected.store(true);
    } else if (msg->type == ix::WebSocketMessageType::Message) {
      if (msg->str.find("\"type\":\"telemetry\"") != std::string::npos) {
        std::lock_guard<std::mutex> lock(msg_mtx);
        last_telemetry = msg->str;
        telemetry_count.fetch_add(1);
      }
    }
  });
  ws.start();
  for (int i = 0; i < 40 && !ws_connected.load(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  ASSERT_TRUE(ws_connected.load());

  // 4. POST /api/v1/runs（連続ストリーミング開始）
  auto start_res = cli.Post(
      "/api/v1/runs",
      R"({"scenario_id":"canfd_zcu_1722_someip","profile_name":"NativeBaseline","seed":42,"clock_strategy":"virtual"})",
      "application/json");
  ASSERT_TRUE(start_res);
  EXPECT_EQ(start_res->status, 201);
  const std::string run1_id = ExtractJsonStringField(start_res->body, "run_id");
  ASSERT_FALSE(run1_id.empty());

  for (int i = 0; i < 40 && telemetry_count.load() < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  EXPECT_GE(telemetry_count.load(), 1);
  {
    std::lock_guard<std::mutex> lock(msg_mtx);
    EXPECT_NE(last_telemetry.find(run1_id), std::string::npos);
    EXPECT_NE(last_telemetry.find("segment_latency"), std::string::npos);
  }

  // 5. PATCH /api/v1/runs/{id}/impairment（実行中の動的変更）
  auto patch_res = cli.Patch(
      "/api/v1/runs/" + run1_id + "/impairment",
      R"({"extra_delay_us":250.0,"jitter_us":50.0,"loss_rate":0.05,"stage_enabled":[true,false,true,true]})",
      "application/json");
  ASSERT_TRUE(patch_res);
  EXPECT_EQ(patch_res->status, 200);

  // 異常値バリデーション確認
  auto bad_patch = cli.Patch(
      "/api/v1/runs/" + run1_id + "/impairment",
      R"({"extra_delay_us":-10.0,"jitter_us":0.0,"loss_rate":2.0,"stage_enabled":[true,true,true,true]})",
      "application/json");
  ASSERT_TRUE(bad_patch);
  EXPECT_EQ(bad_patch->status, 400);

  std::this_thread::sleep_for(std::chrono::milliseconds(220));

  // 6. POST /api/v1/runs/{id}/stop
  auto stop_res = cli.Post("/api/v1/runs/" + run1_id + "/stop", "", "application/json");
  ASSERT_TRUE(stop_res);
  EXPECT_EQ(stop_res->status, 200);
  EXPECT_NE(stop_res->body.find("summary.json"), std::string::npos);

  // 7. GET /api/v1/runs/{id}/artifacts と実ファイル取得・パストラバーサル拒否
  auto art_res = cli.Get("/api/v1/runs/" + run1_id + "/artifacts");
  ASSERT_TRUE(art_res);
  EXPECT_EQ(art_res->status, 200);
  EXPECT_NE(art_res->body.find("summary.md"), std::string::npos);
  EXPECT_NE(art_res->body.find("latency_breakdown.svg"), std::string::npos);
  EXPECT_NE(art_res->body.find("latency_ccdf.svg"), std::string::npos);
  EXPECT_NE(art_res->body.find("capture.pcapng"), std::string::npos);
  EXPECT_NE(art_res->body.find("trace.pftrace"), std::string::npos);

  auto dl_sum = cli.Get("/api/v1/runs/" + run1_id + "/artifacts/summary.json");
  ASSERT_TRUE(dl_sum);
  EXPECT_EQ(dl_sum->status, 200);
  EXPECT_NE(dl_sum->body.find(run1_id), std::string::npos);

  auto dl_md = cli.Get("/api/v1/runs/" + run1_id + "/artifacts/summary.md");
  ASSERT_TRUE(dl_md);
  EXPECT_EQ(dl_md->status, 200);
  EXPECT_NE(dl_md->get_header_value("Content-Type").find("text/markdown"), std::string::npos);
  EXPECT_NE(dl_md->body.find("latency_breakdown.svg"), std::string::npos);

  auto dl_svg = cli.Get("/api/v1/runs/" + run1_id + "/artifacts/latency_breakdown.svg");
  ASSERT_TRUE(dl_svg);
  EXPECT_EQ(dl_svg->status, 200);
  EXPECT_NE(dl_svg->get_header_value("Content-Type").find("image/svg+xml"), std::string::npos);
  EXPECT_NE(dl_svg->body.find("<svg"), std::string::npos);

  auto bad_file = cli.Get("/api/v1/runs/" + run1_id + "/artifacts/secret.txt");
  ASSERT_TRUE(bad_file);
  EXPECT_EQ(bad_file->status, 400);

  // 8. 2本目バッチ実行＋GET /api/v1/compare 検証
  auto run2_res = cli.Post(
      "/api/v1/runs",
      R"({"scenario_id":"canfd_zcu_1722_someip","profile_name":"AaosVhalCarService","seed":42,"batch_mode":true})",
      "application/json");
  ASSERT_TRUE(run2_res);
  EXPECT_EQ(run2_res->status, 201);
  const std::string run2_id = ExtractJsonStringField(run2_res->body, "run_id");
  ASSERT_FALSE(run2_id.empty());

  auto cmp_res = cli.Get("/api/v1/compare?baseline=" + run1_id + "&candidate=" + run2_id);
  ASSERT_TRUE(cmp_res);
  EXPECT_EQ(cmp_res->status, 200);
  EXPECT_NE(cmp_res->body.find("baseline_run_id"), std::string::npos);
  EXPECT_NE(cmp_res->body.find("p99_delta_us"), std::string::npos);

  ws.stop();
  server.Stop();
  std::filesystem::remove_all(runs_dir, ec);
}

}  // namespace
