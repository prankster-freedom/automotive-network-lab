#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "control/e2e_runner.hpp"
#include "control/metrics_diff.hpp"
#include "control/scenario_loader.hpp"
#include "transport/pcapng_writer.hpp"

namespace {

std::string SourcePath(const std::string& rel) { return std::string(ANL_SOURCE_DIR) + "/" + rel; }

TEST(HeadlessE2ETest, CanFdZcu1722SomeipAndAblationComparison) {
  const auto out_root = std::filesystem::temp_directory_path() / "anl_e2e_canfd_zcu_1722_someip";
  std::error_code ec;
  std::filesystem::remove_all(out_root, ec);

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

  // 4 アーティファクト実存在と pcapng 読戻し検証
  ASSERT_EQ(full_res.artifacts.size(), 4U);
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

  std::filesystem::remove_all(out_root, ec);
}

TEST(HeadlessE2ETest, DoipToUdsDocanEndToEnd) {
  const auto out_dir = std::filesystem::temp_directory_path() / "anl_e2e_doip_uds_docan";
  std::error_code ec;
  std::filesystem::remove_all(out_dir, ec);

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

  ASSERT_EQ(res.artifacts.size(), 4U);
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

  std::filesystem::remove_all(out_dir, ec);
}

TEST(HeadlessE2ETest, A2ControlLoopXcpDaqAndCanContention) {
  const auto out_dir = std::filesystem::temp_directory_path() / "anl_e2e_a2_xcp_can";
  std::error_code ec;
  std::filesystem::remove_all(out_dir, ec);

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
  std::filesystem::remove_all(out_dir, ec);
}

TEST(HeadlessE2ETest, B1AdasisFastDdsVsZenohComparison) {
  const auto out_root = std::filesystem::temp_directory_path() / "anl_e2e_b1_dds_zenoh";
  std::error_code ec;
  std::filesystem::remove_all(out_root, ec);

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

  std::filesystem::remove_all(out_root, ec);
}

}  // namespace
