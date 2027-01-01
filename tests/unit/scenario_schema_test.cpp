#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "control/scenario_loader.hpp"

namespace {

std::string SourcePath(const std::string& rel) { return std::string(ANL_SOURCE_DIR) + "/" + rel; }

TEST(ScenarioSchemaTest, LoadsBundledMinimalE2EScenarios) {
  std::vector<std::string> errors;
  const auto list =
      anl::control::LoadScenariosFromDirectory(SourcePath("scenarios/topologies"), &errors);
  EXPECT_TRUE(errors.empty()) << (errors.empty() ? "" : errors.front());
  ASSERT_GE(list.size(), 9U);

  bool has_can_zcu = false;
  bool has_doip_uds = false;
  bool has_a2 = false;
  bool has_b1 = false;
  bool has_b2 = false;
  bool has_b2_vhal = false;
  bool has_c1 = false;
  bool has_c2 = false;
  bool has_c2_grpc = false;
  for (const auto& s : list) {
    std::vector<std::string> verrs;
    EXPECT_TRUE(anl::control::ValidateScenario(s, verrs));
    if (s.scenario_id == "canfd_zcu_1722_someip") has_can_zcu = true;
    if (s.scenario_id == "doip_uds_docan") has_doip_uds = true;
    if (s.scenario_id == "a2_ctrl_xcp_can_contention") has_a2 = true;
    if (s.scenario_id == "b1_adasis_someip_dds_zenoh") has_b1 = true;
    if (s.scenario_id == "b2_qnx_meter_vs_hv_aaos_ivi") has_b2 = true;
    if (s.scenario_id == "b2_canfd_vhal_grpc_aaos") has_b2_vhal = true;
    if (s.scenario_id == "c1_h3_vs_tcp_sovd_pqc_diag") has_c1 = true;
    if (s.scenario_id == "c2_vss_uprotocol_mqtt_v2c") has_c2 = true;
    if (s.scenario_id == "c2_vss_grpc_mqtt_v2c") has_c2_grpc = true;
  }
  EXPECT_TRUE(has_can_zcu);
  EXPECT_TRUE(has_doip_uds);
  EXPECT_TRUE(has_a2);
  EXPECT_TRUE(has_b1);
  EXPECT_TRUE(has_b2);
  EXPECT_TRUE(has_b2_vhal);
  EXPECT_TRUE(has_c1);
  EXPECT_TRUE(has_c2);
  EXPECT_TRUE(has_c2_grpc);
}

TEST(ScenarioSchemaTest, RejectsInvalidReferencesAndBoundaryValues) {
  anl::control::ScenarioDefinition def;
  def.scenario_id = "bad_case";
  def.title = "不正トポロジ";
  def.topology_kind = "unknown_topo";
  def.profile_name = "UnknownPreset";
  def.nodes = {
      {"n1", "client", "can_fd_xl", "can_fd", "127.0.0.10", 0},
      {"n1", "invalid_role", "", "can_fd", "127.0.0.10", 0},
  };
  def.links = {
      {"l1", "n1", "missing_node", "can_fd_xl", 500000, -1.0, 0.0, 1.5, "NativeBaseline"},
  };
  def.traffic.period_us = 0;
  def.traffic.message_count = 0;
  def.traffic.payload_bytes = 0;
  def.traffic.clock_strategy = "invalid";

  std::vector<std::string> errors;
  EXPECT_FALSE(anl::control::ValidateScenario(def, errors));
  EXPECT_GE(errors.size(), 6U);
}

TEST(ScenarioSchemaTest, RoundTripSerialization) {
  anl::control::ScenarioDefinition loaded;
  std::string err;
  ASSERT_TRUE(anl::control::LoadScenarioFile(
      SourcePath("scenarios/topologies/canfd_zcu_1722_someip.json"), loaded, &err))
      << err;

  const std::string json = anl::control::SerializeScenarioJson(loaded);
  ASSERT_FALSE(json.empty());

  anl::control::ScenarioDefinition reparsed;
  ASSERT_TRUE(anl::control::ParseScenarioJson(json, reparsed, &err)) << err;
  EXPECT_EQ(reparsed.scenario_id, loaded.scenario_id);
  EXPECT_EQ(reparsed.nodes.size(), loaded.nodes.size());
  EXPECT_EQ(reparsed.links.size(), loaded.links.size());
  EXPECT_EQ(reparsed.traffic.seed, loaded.traffic.seed);
}

}  // namespace
