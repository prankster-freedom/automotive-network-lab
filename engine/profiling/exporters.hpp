#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/trace_timestamps.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace anl::profiling {

// summary.md / SVG レポートへ渡すシナリオ付帯情報（上位制御層への逆依存を避ける純粋 POD）。
struct SummaryReportNode {
  std::string id;
  std::string role;
  std::string protocol_id;
  std::string transport_mode;
};

struct SummaryReportLink {
  std::string id;
  std::string source;
  std::string target;
  std::string protocol_id;
};

struct SummaryReportContext {
  std::string title;
  std::string description;
  std::string use_case;
  std::string topology_kind;
  double max_loss_rate_threshold = 0.05;
  std::vector<SummaryReportNode> nodes;
  std::vector<SummaryReportLink> links;
  std::string back_link_md;
};

// summary.json（glaze 利用は .cpp 内に隔離）を文字列化またはファイル保存する（FR-015）。
[[nodiscard]] std::string SerializeSummaryJson(const MetricsSnapshot& snap);
[[nodiscard]] bool WriteSummaryJsonFile(const MetricsSnapshot& snap, const std::string& path);

// metrics.csv（全体＋5 区間）をファイル保存する（FR-015）。
[[nodiscard]] bool WriteMetricsCsvFile(const MetricsSnapshot& snap, const std::string& path);

// Lucivo で直接閲覧可能な自己完結型 SVG チャートおよび Markdown サマリーを生成する。
[[nodiscard]] std::string RenderLatencyBreakdownSvg(const MetricsSnapshot& snap,
                                                    const SummaryReportContext& ctx = {});
[[nodiscard]] std::string RenderLatencyCcdfSvg(const MetricsSnapshot& snap,
                                               const SummaryReportContext& ctx = {});
[[nodiscard]] std::string RenderSummaryMarkdown(
    const MetricsSnapshot& snap, const SummaryReportContext& ctx = {},
    std::string_view breakdown_svg_rel = "./latency_breakdown.svg",
    std::string_view ccdf_svg_rel = "./latency_ccdf.svg");
[[nodiscard]] bool WriteSummaryReportFiles(const MetricsSnapshot& snap,
                                           const std::string& output_dir,
                                           const SummaryReportContext& ctx = {});

// Perfetto C SDK v60.0（perfetto_c.h）を用いて相関トレース .pftrace を出力する（FR-016）。
class PerfettoTraceExporter {
 public:
  [[nodiscard]] static bool ExportEvents(std::span<const anl::core::TraceTimestamps> events,
                                         const std::string& output_path);
};

}  // namespace anl::profiling
