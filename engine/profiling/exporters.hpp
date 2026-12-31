#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "core/trace_timestamps.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace anl::profiling {

// summary.json（glaze 利用は .cpp 内に隔離）を文字列化またはファイル保存する（FR-015）。
[[nodiscard]] std::string SerializeSummaryJson(const MetricsSnapshot& snap);
[[nodiscard]] bool WriteSummaryJsonFile(const MetricsSnapshot& snap, const std::string& path);

// metrics.csv（全体＋5 区間）をファイル保存する（FR-015）。
[[nodiscard]] bool WriteMetricsCsvFile(const MetricsSnapshot& snap, const std::string& path);

// Perfetto C SDK v60.0（perfetto_c.h）を用いて相関トレース .pftrace を出力する（FR-016）。
class PerfettoTraceExporter {
 public:
  [[nodiscard]] static bool ExportEvents(std::span<const anl::core::TraceTimestamps> events,
                                         const std::string& output_path);
};

}  // namespace anl::profiling
