#include "profiling/etw_provider.hpp"

#if defined(_WIN32) && defined(ANL_ENABLE_ETW)
// AGENTS.repo.md 3 章準拠: <Windows.h> を <TraceLoggingProvider.h> より先に include し、
// clang-format の並び替えから保護する。
// clang-format off
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <TraceLoggingProvider.h>
// clang-format on

#include <atomic>

namespace {

// Provider GUID: {7B9C3E51-4A12-4F8B-9D2A-3C6E8F1A2B4C}
TRACELOGGING_DEFINE_PROVIDER(g_anl_etw_provider, "AutomotiveNetworkLab.Engine",
                             (0x7b9c3e51, 0x4a12, 0x4f8b, 0x9d, 0x2a, 0x3c, 0x6e, 0x8f, 0x1a, 0x2b,
                              0x4c));

std::atomic<bool> g_etw_registered{false};

}  // namespace

namespace anl::profiling {

void EtwProvider::Initialize() noexcept {
  if (!g_etw_registered.exchange(true, std::memory_order_acq_rel)) {
    TraceLoggingRegister(g_anl_etw_provider);
  }
}

void EtwProvider::Shutdown() noexcept {
  if (g_etw_registered.exchange(false, std::memory_order_acq_rel)) {
    TraceLoggingUnregister(g_anl_etw_provider);
  }
}

bool EtwProvider::IsEnabled() noexcept {
  return g_etw_registered.load(std::memory_order_acquire) &&
         TraceLoggingProviderEnabled(g_anl_etw_provider, 0, 0);
}

void EtwProvider::EmitTraceSample(const anl::core::TraceTimestamps& ts) noexcept {
  if (!IsEnabled()) {
    return;
  }
  TraceLoggingWrite(
      g_anl_etw_provider, "BoundarySample", TraceLoggingUInt64(ts.trace_id, "TraceId"),
      TraceLoggingUInt64(ts.msg_seq_id, "MsgSeqId"), TraceLoggingUInt64(ts.signal_id, "SignalId"),
      TraceLoggingUInt32(ts.payload_bytes, "PayloadBytes"),
      TraceLoggingUInt32(ts.wire_bytes, "WireBytes"),
      TraceLoggingUInt64(ts.TotalLatencyNs(), "TotalLatencyNs"),
      TraceLoggingUInt64(ts.SegmentLatencyNs(0), "SegT1T0Ns"),
      TraceLoggingUInt64(ts.SegmentLatencyNs(1), "SegT2T1Ns"),
      TraceLoggingUInt64(ts.SegmentLatencyNs(2), "SegT3T2Ns"),
      TraceLoggingUInt64(ts.SegmentLatencyNs(3), "SegT4T3Ns"),
      TraceLoggingUInt64(ts.SegmentLatencyNs(4), "SegT5T4Ns"),
      TraceLoggingUInt64(ts.sim_accumulated_delay_ns, "SimAccumDelayNs"));
}

void EtwProvider::EmitPacketDropped(const anl::core::TraceTimestamps& ts) noexcept {
  if (!IsEnabled()) {
    return;
  }
  TraceLoggingWrite(g_anl_etw_provider, "PacketDropped", TraceLoggingUInt64(ts.trace_id, "TraceId"),
                    TraceLoggingUInt64(ts.msg_seq_id, "MsgSeqId"),
                    TraceLoggingUInt64(ts.signal_id, "SignalId"),
                    TraceLoggingUInt32(ts.payload_bytes, "PayloadBytes"),
                    TraceLoggingUInt32(ts.wire_bytes, "WireBytes"));
}

}  // namespace anl::profiling

#else

namespace anl::profiling {

void EtwProvider::Initialize() noexcept {}
void EtwProvider::Shutdown() noexcept {}
bool EtwProvider::IsEnabled() noexcept { return false; }
void EtwProvider::EmitTraceSample(const anl::core::TraceTimestamps& /*ts*/) noexcept {}
void EtwProvider::EmitPacketDropped(const anl::core::TraceTimestamps& /*ts*/) noexcept {}

}  // namespace anl::profiling

#endif
