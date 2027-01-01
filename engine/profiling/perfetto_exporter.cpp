#include "profiling/exporters.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <vector>

#include "perfetto_c.h"

#define ANL_PERFETTO_CATEGORIES(C) C(anl_cat, "anl", "Automotive Network Lab 6-boundary trace")

PERFETTO_TE_CATEGORIES_DEFINE(ANL_PERFETTO_CATEGORIES)

namespace anl::profiling {
namespace {

constexpr uint32_t kPerfettoBufferSizeKb = 16384;
constexpr uint32_t kFlushTimeoutMs = 5000;

std::mutex& PerfettoMutex() {
  static std::mutex m;
  return m;
}

void EnsurePerfettoInitialized() {
  static bool initialized = false;
  if (initialized) {
    return;
  }
  PerfettoProducerBackendInitArgs* args = PerfettoProducerBackendInitArgsCreate();
  PerfettoProducerBackendInitArgsSetShmemSizeHintKb(args, 1024);
  PerfettoProducerInProcessInit(args);
  PerfettoProducerBackendInitArgsDestroy(args);
  PerfettoTeInit();
  PERFETTO_TE_REGISTER_CATEGORIES(ANL_PERFETTO_CATEGORIES);
  initialized = true;
}

std::vector<uint8_t> BuildTrackEventTraceConfig() {
  PerfettoPbMsgWriter writer{};
  PerfettoHeapBuffer* hb = PerfettoHeapBufferCreate(&writer);
  PerfettoPbMsg root{};
  PerfettoPbMsgInit(&root, &writer);

  // buffers (field 1): size_kb (1), fill_policy (4 = RING_BUFFER = 1)
  PerfettoPbMsg buf_cfg{};
  PerfettoPbMsgBeginNested(&root, &buf_cfg, 1);
  PerfettoPbMsgAppendType0Field(&buf_cfg, 1, kPerfettoBufferSizeKb);
  PerfettoPbMsgAppendType0Field(&buf_cfg, 4, 1);
  PerfettoPbMsgEndNested(&root);

  // data_sources (field 2): config (1)
  PerfettoPbMsg ds{};
  PerfettoPbMsgBeginNested(&root, &ds, 2);
  PerfettoPbMsg ds_cfg{};
  PerfettoPbMsgBeginNested(&ds, &ds_cfg, 1);
  PerfettoPbMsgAppendCStrField(&ds_cfg, 1, "track_event");
  PerfettoPbMsgAppendType0Field(&ds_cfg, 2, 0);

  // track_event_config (field 113): enabled_categories (2)
  PerfettoPbMsg te_cfg{};
  PerfettoPbMsgBeginNested(&ds_cfg, &te_cfg, 113);
  PerfettoPbMsgAppendCStrField(&te_cfg, 2, "anl");
  PerfettoPbMsgEndNested(&ds_cfg);

  PerfettoPbMsgEndNested(&ds);
  PerfettoPbMsgEndNested(&root);
  PerfettoPbMsgFinalize(&root);

  const std::size_t size = PerfettoPbMsgWriterGetWrittenSize(&writer);
  std::vector<uint8_t> cfg_bytes(size);
  if (size > 0) {
    PerfettoHeapBufferCopyInto(hb, &writer, cfg_bytes.data(), size);
  }
  PerfettoHeapBufferDestroy(hb, &writer);
  return cfg_bytes;
}

void EmitBoundaryEvent(const anl::core::TraceTimestamps& ts) {
  constexpr std::array<const char*, 5> kStageNames = {
      "T0-T1_transport", "T1-T2_ingress", "T2-T3_hal_rate", "T3-T4_ipc", "T4-T5_scheduler"};
  const std::array<uint64_t, 6> pts = {ts.t0_proto_tx_ns,      ts.t1_bus_rx_ns,
                                       ts.t2_hal_ingress_ns,   ts.t3_ipc_ready_ns,
                                       ts.t4_ipc_delivered_ns, ts.t5_app_callback_ns};
  const uint32_t clock_id = PerfettoTeGetTimestamp().clock_id;

  const PerfettoTeTimestamp total_begin{clock_id, pts[0]};
  const PerfettoTeTimestamp total_end{clock_id, (pts[5] >= pts[0]) ? pts[5] : pts[0]};
  PERFETTO_TE(anl_cat, PERFETTO_TE_SLICE_BEGIN("E2E_total"), PERFETTO_TE_TIMESTAMP(total_begin),
              PERFETTO_TE_CORRELATION_ID(ts.trace_id),
              PERFETTO_TE_ARG_UINT64("msg_seq_id", ts.msg_seq_id),
              PERFETTO_TE_ARG_UINT64("signal_id", ts.signal_id),
              PERFETTO_TE_ARG_UINT64("payload_bytes", ts.payload_bytes),
              PERFETTO_TE_ARG_UINT64("wire_bytes", ts.wire_bytes),
              PERFETTO_TE_ARG_UINT64("sim_accumulated_delay_ns", ts.sim_accumulated_delay_ns));

  for (std::size_t i = 0; i < 5; ++i) {
    const uint64_t seg_begin_ns = pts[i];
    const uint64_t seg_end_ns = (pts[i + 1] >= pts[i]) ? pts[i + 1] : pts[i];
    const PerfettoTeTimestamp begin_ts{clock_id, seg_begin_ns};
    const PerfettoTeTimestamp end_ts{clock_id, seg_end_ns};
    PERFETTO_TE(anl_cat, PERFETTO_TE_SLICE_BEGIN(kStageNames[i]), PERFETTO_TE_TIMESTAMP(begin_ts),
                PERFETTO_TE_CORRELATION_ID(ts.trace_id),
                PERFETTO_TE_ARG_UINT64("msg_seq_id", ts.msg_seq_id),
                PERFETTO_TE_ARG_UINT64("signal_id", ts.signal_id),
                PERFETTO_TE_ARG_UINT64("payload_bytes", ts.payload_bytes),
                PERFETTO_TE_ARG_UINT64("wire_bytes", ts.wire_bytes));
    PERFETTO_TE(anl_cat, PERFETTO_TE_SLICE_END(), PERFETTO_TE_TIMESTAMP(end_ts));
  }

  PERFETTO_TE(anl_cat, PERFETTO_TE_SLICE_END(), PERFETTO_TE_TIMESTAMP(total_end));
}

void EmitDroppedEvent(const anl::core::TraceTimestamps& ts) {
  const uint32_t clock_id = PerfettoTeGetTimestamp().clock_id;
  const uint64_t drop_ns = (ts.t5_app_callback_ns != 0) ? ts.t5_app_callback_ns : ts.t0_proto_tx_ns;
  const PerfettoTeTimestamp drop_ts{clock_id, drop_ns};
  PERFETTO_TE(anl_cat, PERFETTO_TE_INSTANT("packet_dropped"), PERFETTO_TE_TIMESTAMP(drop_ts),
              PERFETTO_TE_CORRELATION_ID(ts.trace_id),
              PERFETTO_TE_ARG_UINT64("msg_seq_id", ts.msg_seq_id),
              PERFETTO_TE_ARG_UINT64("signal_id", ts.signal_id),
              PERFETTO_TE_ARG_UINT64("payload_bytes", ts.payload_bytes),
              PERFETTO_TE_ARG_UINT64("wire_bytes", ts.wire_bytes));
}

void OnReadTraceChunk(PerfettoTracingSessionImpl* /*session*/, const void* trace_data,
                      std::size_t size, bool /*has_more*/, void* user_arg) {
  if (trace_data == nullptr || size == 0 || user_arg == nullptr) {
    return;
  }
  auto* out = static_cast<std::vector<uint8_t>*>(user_arg);
  const auto* bytes = static_cast<const uint8_t*>(trace_data);
  out->insert(out->end(), bytes, bytes + size);
}

}  // namespace

bool PerfettoTraceExporter::ExportEvents(std::span<const anl::core::TraceTimestamps> events,
                                         const std::string& output_path) {
  std::lock_guard<std::mutex> lock(PerfettoMutex());
  EnsurePerfettoInitialized();

  std::vector<uint8_t> cfg = BuildTrackEventTraceConfig();
  if (cfg.empty()) {
    return false;
  }
  PerfettoTracingSessionImpl* session = PerfettoTracingSessionInProcessCreate();
  if (session == nullptr) {
    return false;
  }
  PerfettoTracingSessionSetup(session, cfg.data(), cfg.size());
  PerfettoTracingSessionStartBlocking(session);

  for (const auto& ts : events) {
    if (ts.dropped) {
      EmitDroppedEvent(ts);
    } else {
      EmitBoundaryEvent(ts);
    }
  }

  PerfettoTracingSessionFlushBlocking(session, kFlushTimeoutMs);
  PerfettoTracingSessionStopBlocking(session);

  std::vector<uint8_t> trace_bytes;
  PerfettoTracingSessionReadTraceBlocking(session, OnReadTraceChunk, &trace_bytes);
  PerfettoTracingSessionDestroy(session);

  if (trace_bytes.empty()) {
    return false;
  }
  std::ofstream out(output_path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    return false;
  }
  out.write(reinterpret_cast<const char*>(trace_bytes.data()),
            static_cast<std::streamsize>(trace_bytes.size()));
  out.flush();
  return out.good();
}

}  // namespace anl::profiling
