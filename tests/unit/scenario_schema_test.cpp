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
  ASSERT_GE(list.size(), 2U);

  bool has_can_zcu = false;
  bool has_doip_uds = false;
  for (const auto& s : list) {
    std::vector<std::string> verrs;
    EXPECT_TRUE(anl::control::ValidateScenario(s, verrs));
    if (s.scenario_id == "canfd_zcu_1722_someip") has_can_zcu = true;
    if (s.scenario_id == "doip_uds_docan") has_doip_uds = true;
  }
  EXPECT_TRUE(has_can_zcu);
  EXPECT_TRUE(has_doip_uds);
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
