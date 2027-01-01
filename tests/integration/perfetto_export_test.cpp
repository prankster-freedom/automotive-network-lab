#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/clock_strategy.hpp"
#include "core/trace_timestamps.hpp"
#include "profiling/etw_provider.hpp"
#include "profiling/exporters.hpp"
#include "profiling/metrics_aggregator.hpp"

namespace {

using anl::core::RunClockSelfDiagnostics;
using anl::core::TraceTimestamps;
using anl::profiling::EtwProvider;
using anl::profiling::MetricsAggregator;
using anl::profiling::PerfettoTraceExporter;
using anl::profiling::WriteMetricsCsvFile;
using anl::profiling::WriteSummaryJsonFile;

TEST(PerfettoExportTest, ExportsJsonCsvAndPftraceArtifacts) {
  const std::filesystem::path out_dir =
      std::filesystem::path(ANL_SOURCE_DIR) / "work" / "test" / "perfetto_export";
  std::filesystem::create_directories(out_dir);

  EtwProvider::Initialize();
  MetricsAggregator agg(128, "export-run", "A-1", "NativeBaseline");
  agg.SetClockDiagnostics(RunClockSelfDiagnostics(false));
  agg.SetRunDurationSec(0.5);
  agg.SetDeadlineUs(50.0);

  std::vector<TraceTimestamps> events;
  for (uint64_t i = 1; i <= 10; ++i) {
    TraceTimestamps ts;
    ts.trace_id = 500 + i;
    ts.msg_seq_id = i;
    ts.signal_id = 42;
    ts.payload_bytes = 64;
    ts.wire_bytes = 80;
    const uint64_t base = i * 1'000'000ULL;
    ts.t0_proto_tx_ns = base;
    ts.t1_bus_rx_ns = base + 10'000ULL;
    ts.t2_hal_ingress_ns = base + 20'000ULL;
    ts.t3_ipc_ready_ns = base + 30'000ULL;
    ts.t4_ipc_delivered_ns = base + 45'000ULL;
    ts.t5_app_callback_ns = base + 60'000ULL;
    events.push_back(ts);
    ASSERT_TRUE(agg.Record(ts));
  }
  {
    TraceTimestamps dropped_ts;
    dropped_ts.trace_id = 600;
    dropped_ts.msg_seq_id = 11;
    dropped_ts.signal_id = 42;
    dropped_ts.payload_bytes = 64;
    dropped_ts.wire_bytes = 80;
    dropped_ts.dropped = true;
    dropped_ts.t0_proto_tx_ns = 11'000'000ULL;
    events.push_back(dropped_ts);
    ASSERT_TRUE(agg.Record(dropped_ts));
  }
  agg.DrainOnce(128);
  const auto snap = agg.BuildSnapshot();
  EtwProvider::Shutdown();

  const std::filesystem::path json_path = out_dir / "summary.json";
  const std::filesystem::path csv_path = out_dir / "metrics.csv";
  const std::filesystem::path pf_path = out_dir / "trace.pftrace";

  ASSERT_TRUE(WriteSummaryJsonFile(snap, json_path.string()));
  ASSERT_TRUE(WriteMetricsCsvFile(snap, csv_path.string()));
  ASSERT_TRUE(PerfettoTraceExporter::ExportEvents(events, pf_path.string()));

  EXPECT_GT(std::filesystem::file_size(json_path), 100U);
  EXPECT_GT(std::filesystem::file_size(csv_path), 100U);
  EXPECT_GT(std::filesystem::file_size(pf_path), 32U);

  std::ifstream csv_in(csv_path);
  std::string header;
  ASSERT_TRUE(std::getline(csv_in, header));
  EXPECT_NE(header.find("p90_us"), std::string::npos);
  EXPECT_NE(header.find("p9999_us"), std::string::npos);
}

}  // namespace
