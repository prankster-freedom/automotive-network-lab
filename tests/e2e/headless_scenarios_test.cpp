#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "control/e2e_runner.hpp"
#include "control/metrics_diff.hpp"
#include "control/scenario_loader.hpp"
#include "transport/pcapng_writer.hpp"

namespace {

std::string SourcePath(const std::string& rel) { return std::string(ANL_SOURCE_DIR) + "/" + rel; }

// 環境変数 ANL_EXPORT_L4_SAMPLES_DIR が指定されている場合、L4 外部ツール目視確認用
// (.pcapng / .pftrace / summary.json / metrics.csv) に出力を保持する。
struct ScopedOutDir {
  std::filesystem::path path;
  bool keep = false;

  explicit ScopedOutDir(const std::string& name) {
    const char* export_root = std::getenv("ANL_EXPORT_L4_SAMPLES_DIR");
    if (export_root != nullptr && export_root[0] != '\0') {
      path = std::filesystem::path(export_root) / name;
      keep = true;
    } else {
      path = std::filesystem::temp_directory_path() / ("anl_e2e_" + name);
      keep = false;
    }
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path, ec);
  }

  ~ScopedOutDir() {
    if (!keep) {
      std::error_code ec;
      std::filesystem::remove_all(path, ec);
    }
  }
};

TEST(HeadlessE2ETest, CanFdZcu1722SomeipAndAblationComparison) {
  ScopedOutDir out_guard("a1_canfd_zcu_1722_someip");
  const auto& out_root = out_guard.path;

  anl::control::ScenarioDefinition base_scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/canfd_zcu_1722_someip.json"), base_scen, &err))
      << err;
  base_scen.traffic.enable_vsomeip_hop = true;

  // Baseline (vsomeip ホップ込みのフル経路検証)
  const auto full_dir = (out_root / "full_with_someip").string();
  const auto full_res = anl::control::E2EScenarioRunner::RunBatch(base_scen, full_dir, "e2e-full");
  EXPECT_EQ(full_res.status, "completed");
  EXPECT_TRUE(full_res.passed_thresholds) << full_res.failure_reason;
  EXPECT_GE(full_res.snapshot.sample_count, 32U);
  EXPECT_GT(full_res.snapshot.total_latency.p50_us, 0.0);

  // 7 アーティファクト実存在と pcapng 読戻し検証
  ASSERT_EQ(full_res.artifacts.size(), 7U);
  for (const auto& a : full_res.artifacts) {
    EXPECT_TRUE(a.exists) << a.name;
    EXPECT_GT(a.size_bytes, 0U) << a.name;
  }
  std::vector<anl::transport::PcapngCanRecord> pcap_records;
  ASSERT_TRUE(anl::transport::ReadPcapngCanRecords(full_dir + "/capture.pcapng", pcap_records));
  EXPECT_GE(pcap_records.size(), 32U);

  // 同一条件（1722 仮想クロック）で Baseline vs AAOS VHAL 差分比較＋決定論再現性検証
  auto base_1722 = base_scen;
  base_1722.traffic.enable_vsomeip_hop = false;
  const auto base_res = anl::control::E2EScenarioRunner::RunBatch(
      base_1722, (out_root / "baseline_1722").string(), "e2e-base");
  EXPECT_EQ(base_res.snapshot.sample_count, 32U);

  auto det_scen = base_1722;
  det_scen.profile_name = "AaosVhalCarService";
  const auto det1 =
      anl::control::E2EScenarioRunner::RunBatch(det_scen, (out_root / "det1").string(), "det-1");
  const auto det2 =
      anl::control::E2EScenarioRunner::RunBatch(det_scen, (out_root / "det2").string(), "det-2");
  EXPECT_EQ(det1.snapshot.sample_count, det2.snapshot.sample_count);
  EXPECT_DOUBLE_EQ(det1.snapshot.total_latency.p50_us, det2.snapshot.total_latency.p50_us);
  EXPECT_DOUBLE_EQ(det1.snapshot.total_latency.p99_us, det2.snapshot.total_latency.p99_us);

  // Baseline vs AAOS VHAL 差分比較（Platform Profile による遅延増加を確認）
  const auto diff = anl::control::ComputeMetricsDiff(base_res.snapshot, det1.snapshot);
  EXPECT_GT(diff.total_latency.p99_delta_us, 0.0);
}

TEST(HeadlessE2ETest, DoipToUdsDocanEndToEnd) {
  ScopedOutDir out_guard("doip_uds_docan");
  const auto& out_dir = out_guard.path;

  anl::control::ScenarioDefinition scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(SourcePath("scenarios/topologies/doip_uds_docan.json"),
                                             scen, &err))
      << err;

  const auto res =
      anl::control::E2EScenarioRunner::RunBatch(scen, out_dir.string(), "e2e-doip-uds");
  EXPECT_EQ(res.status, "completed");
  EXPECT_TRUE(res.passed_thresholds) << res.failure_reason;
  EXPECT_GE(res.snapshot.sample_count, 12U);
  EXPECT_GT(res.snapshot.total_latency.p99_us, 0.0);

  ASSERT_EQ(res.artifacts.size(), 7U);
  for (const auto& a : res.artifacts) {
    EXPECT_TRUE(a.exists) << a.name;
    EXPECT_GT(a.size_bytes, 0U) << a.name;
  }

  anl::profiling::MetricsSnapshot reloaded;
  ASSERT_TRUE(
      anl::control::LoadSummaryJsonFile((out_dir / "summary.json").string(), reloaded, &err))
      << err;
  EXPECT_EQ(reloaded.run_id, "e2e-doip-uds");
  EXPECT_EQ(reloaded.sample_count, res.snapshot.sample_count);
}

TEST(HeadlessE2ETest, A2ControlLoopXcpDaqAndCanContention) {
  ScopedOutDir out_guard("a2_ctrl_xcp_can");
  const auto& out_dir = out_guard.path;

  anl::control::ScenarioDefinition scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/a2_ctrl_xcp_can_contention.json"), scen, &err))
      << err;

  const auto res = anl::control::E2EScenarioRunner::RunBatch(scen, out_dir.string(), "e2e-a2-xcp");
  EXPECT_EQ(res.status, "completed") << res.failure_reason;
  EXPECT_TRUE(res.passed_thresholds) << res.failure_reason;
  EXPECT_GE(res.snapshot.sample_count, 32U);
  for (const auto& a : res.artifacts) {
    EXPECT_TRUE(a.exists) << a.name;
    EXPECT_GT(a.size_bytes, 0U) << a.name;
  }
}

TEST(HeadlessE2ETest, B1AdasisFastDdsVsZenohComparison) {
  ScopedOutDir out_guard("b1_adasis_dds_zenoh");
  const auto& out_root = out_guard.path;

  anl::control::ScenarioDefinition dds_scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/b1_adasis_someip_dds_zenoh.json"), dds_scen, &err))
      << err;
  dds_scen.traffic.message_count = 12;

  const auto dds_res = anl::control::E2EScenarioRunner::RunBatch(
      dds_scen, (out_root / "fastdds").string(), "e2e-b1-fastdds");
  EXPECT_EQ(dds_res.status, "completed") << dds_res.failure_reason;
  EXPECT_GE(dds_res.snapshot.sample_count, 12U);

  auto zenoh_scen = dds_scen;
  zenoh_scen.nodes.front().protocol_id = "zenoh";
  const auto zenoh_res = anl::control::E2EScenarioRunner::RunBatch(
      zenoh_scen, (out_root / "zenoh").string(), "e2e-b1-zenoh");
  EXPECT_EQ(zenoh_res.status, "completed") << zenoh_res.failure_reason;
  EXPECT_GE(zenoh_res.snapshot.sample_count, 12U);

  const auto diff = anl::control::ComputeMetricsDiff(dds_res.snapshot, zenoh_res.snapshot);
  EXPECT_EQ(diff.baseline_run_id, "e2e-b1-fastdds");
  EXPECT_EQ(diff.candidate_run_id, "e2e-b1-zenoh");
  EXPECT_FALSE(anl::control::SerializeMetricsDiffJson(diff).empty());
}

TEST(HeadlessE2ETest, B2QnxMeterVsHvAaosComparison) {
  ScopedOutDir out_guard("b2_qnx_vs_hv_aaos");
  const auto& out_root = out_guard.path;

  anl::control::ScenarioDefinition base_scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/b2_qnx_meter_vs_hv_aaos_ivi.json"), base_scen, &err))
      << err;

  auto qnx_scen = base_scen;
  qnx_scen.profile_name = "Qnx8IoSockRt";
  const auto qnx_res = anl::control::E2EScenarioRunner::RunBatch(
      qnx_scen, (out_root / "qnx_rt").string(), "e2e-b2-qnx");
  EXPECT_EQ(qnx_res.status, "completed") << qnx_res.failure_reason;
  EXPECT_TRUE(qnx_res.passed_thresholds) << qnx_res.failure_reason;
  EXPECT_GE(qnx_res.snapshot.sample_count, 32U);

  auto aaos_scen = base_scen;
  aaos_scen.profile_name = "AaosVhalCarService";
  const auto aaos_res = anl::control::E2EScenarioRunner::RunBatch(
      aaos_scen, (out_root / "hv_aaos").string(), "e2e-b2-hv-aaos");
  EXPECT_EQ(aaos_res.status, "completed") << aaos_res.failure_reason;
  EXPECT_TRUE(aaos_res.passed_thresholds) << aaos_res.failure_reason;
  EXPECT_GE(aaos_res.snapshot.sample_count, 32U);

  // 単一 SoC 構成において Hypervisor + AAOS IVI 経路は QNX RT 安全メータより p99 が増大する。
  const auto diff = anl::control::ComputeMetricsDiff(qnx_res.snapshot, aaos_res.snapshot);
  EXPECT_GT(diff.total_latency.p99_delta_us, 0.0);
  EXPECT_GT(aaos_res.snapshot.total_latency.p99_us, qnx_res.snapshot.total_latency.p99_us);
}

TEST(HeadlessE2ETest, C1H3PqcSovdDiagComparison) {
  ScopedOutDir out_guard("c1_h3_pqc_sovd");
  const auto& out_root = out_guard.path;

  anl::control::ScenarioDefinition pqc_scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/c1_h3_vs_tcp_sovd_pqc_diag.json"), pqc_scen, &err))
      << err;
  pqc_scen.traffic.message_count = 4;

  const auto pqc_res = anl::control::E2EScenarioRunner::RunBatch(
      pqc_scen, (out_root / "hybrid_pqc").string(), "e2e-c1-pqc");
  EXPECT_EQ(pqc_res.status, "completed") << pqc_res.failure_reason;
  EXPECT_TRUE(pqc_res.passed_thresholds) << pqc_res.failure_reason;
  EXPECT_GE(pqc_res.snapshot.sample_count, 6U);
  for (const auto& a : pqc_res.artifacts) {
    EXPECT_TRUE(a.exists) << a.name;
    EXPECT_GT(a.size_bytes, 0U) << a.name;
  }

  auto classical_scen = pqc_scen;
  classical_scen.nodes[0].transport_mode = "classical_x25519";
  classical_scen.nodes[1].transport_mode = "ecdsa_p256";
  const auto cls_res = anl::control::E2EScenarioRunner::RunBatch(
      classical_scen, (out_root / "classical").string(), "e2e-c1-classical");
  EXPECT_EQ(cls_res.status, "completed") << cls_res.failure_reason;
  EXPECT_GE(cls_res.snapshot.sample_count, 6U);

  const auto diff = anl::control::ComputeMetricsDiff(cls_res.snapshot, pqc_res.snapshot);
  EXPECT_EQ(diff.baseline_run_id, "e2e-c1-classical");
  EXPECT_EQ(diff.candidate_run_id, "e2e-c1-pqc");
}

TEST(HeadlessE2ETest, C2VssUprotocolMqttV2cEndToEnd) {
  ScopedOutDir out_guard("c2_vss_uprotocol_mqtt");
  const auto& out_dir = out_guard.path;

  anl::control::ScenarioDefinition scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/c2_vss_uprotocol_mqtt_v2c.json"), scen, &err))
      << err;
  scen.traffic.message_count = 8;

  const auto res =
      anl::control::E2EScenarioRunner::RunBatch(scen, out_dir.string(), "e2e-c2-vss-mqtt");
  EXPECT_EQ(res.status, "completed") << res.failure_reason;
  EXPECT_TRUE(res.passed_thresholds) << res.failure_reason;
  EXPECT_GE(res.snapshot.sample_count, 8U);
  for (const auto& a : res.artifacts) {
    EXPECT_TRUE(a.exists) << a.name;
    EXPECT_GT(a.size_bytes, 0U) << a.name;
  }
}

TEST(HeadlessE2ETest, B2CanFdRemoteVhalGrpcAaosEndToEnd) {
  ScopedOutDir out_guard("b2_canfd_vhal_grpc_aaos");
  const auto& out_root = out_guard.path;

  anl::control::ScenarioDefinition remote_scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/b2_canfd_vhal_grpc_aaos.json"), remote_scen, &err))
      << err;
  remote_scen.traffic.message_count = 16;

  const auto remote_res = anl::control::E2EScenarioRunner::RunBatch(
      remote_scen, (out_root / "remote_grpc").string(), "e2e-b2-vhal-remote");
  EXPECT_EQ(remote_res.status, "completed") << remote_res.failure_reason;
  EXPECT_TRUE(remote_res.passed_thresholds) << remote_res.failure_reason;
  EXPECT_GE(remote_res.snapshot.sample_count, 8U);
  for (const auto& a : remote_res.artifacts) {
    EXPECT_TRUE(a.exists) << a.name;
    EXPECT_GT(a.size_bytes, 0U) << a.name;
  }

  auto inproc_scen = remote_scen;
  for (auto& n : inproc_scen.nodes) {
    if (n.protocol_id == "vhal") n.transport_mode = "inproc_aidl";
  }
  const auto inproc_res = anl::control::E2EScenarioRunner::RunBatch(
      inproc_scen, (out_root / "inproc_aidl").string(), "e2e-b2-vhal-inproc");
  EXPECT_EQ(inproc_res.status, "completed") << inproc_res.failure_reason;
  EXPECT_GE(inproc_res.snapshot.sample_count, 8U);

  const auto diff = anl::control::ComputeMetricsDiff(inproc_res.snapshot, remote_res.snapshot);
  EXPECT_EQ(diff.baseline_run_id, "e2e-b2-vhal-inproc");
  EXPECT_EQ(diff.candidate_run_id, "e2e-b2-vhal-remote");
  EXPECT_FALSE(anl::control::SerializeMetricsDiffJson(diff).empty());
}

TEST(HeadlessE2ETest, C2VssGrpcVsMqttDirectComparison) {
  ScopedOutDir out_guard("c2_vss_grpc_mqtt_v2c");
  const auto& out_root = out_guard.path;

  anl::control::ScenarioDefinition combined_scen;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/c2_vss_grpc_mqtt_v2c.json"), combined_scen, &err))
      << err;
  combined_scen.traffic.message_count = 8;

  const auto comb_res = anl::control::E2EScenarioRunner::RunBatch(
      combined_scen, (out_root / "combined").string(), "e2e-c2-grpc-mqtt");
  EXPECT_EQ(comb_res.status, "completed") << comb_res.failure_reason;
  EXPECT_TRUE(comb_res.passed_thresholds) << comb_res.failure_reason;
  EXPECT_GE(comb_res.snapshot.sample_count, 8U);
  for (const auto& a : comb_res.artifacts) {
    EXPECT_TRUE(a.exists) << a.name;
    EXPECT_GT(a.size_bytes, 0U) << a.name;
  }

  // grpc_vss 単体と MQTT 5.0 単体の直接比較も確認する
  auto grpc_only = combined_scen;
  grpc_only.nodes.erase(std::remove_if(grpc_only.nodes.begin(), grpc_only.nodes.end(),
                                       [](const auto& n) { return n.protocol_id == "vss_mqtt"; }),
                        grpc_only.nodes.end());
  grpc_only.nodes.push_back({"grpc_client", "server", "grpc_vss", "server_stream", "127.0.0.1", 0});
  grpc_only.links = {
      {"link_grpc_only", "vss_grpc_databroker", "grpc_client", "grpc_vss", 1000000000, 50.0, 10.0,
       0.0, "NativeBaseline"},
  };
  const auto grpc_res = anl::control::E2EScenarioRunner::RunBatch(
      grpc_only, (out_root / "grpc_only").string(), "e2e-c2-grpc-only");
  EXPECT_EQ(grpc_res.status, "completed") << grpc_res.failure_reason;
  EXPECT_GE(grpc_res.snapshot.sample_count, 8U);

  anl::control::ScenarioDefinition mqtt_scen;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/c2_vss_uprotocol_mqtt_v2c.json"), mqtt_scen, &err))
      << err;
  mqtt_scen.traffic.message_count = 8;
  const auto mqtt_res = anl::control::E2EScenarioRunner::RunBatch(
      mqtt_scen, (out_root / "mqtt_only").string(), "e2e-c2-mqtt-only");
  EXPECT_EQ(mqtt_res.status, "completed") << mqtt_res.failure_reason;

  const auto diff = anl::control::ComputeMetricsDiff(grpc_res.snapshot, mqtt_res.snapshot);
  EXPECT_EQ(diff.baseline_run_id, "e2e-c2-grpc-only");
  EXPECT_EQ(diff.candidate_run_id, "e2e-c2-mqtt-only");
  EXPECT_FALSE(anl::control::SerializeMetricsDiffJson(diff).empty());
}

}  // namespace
