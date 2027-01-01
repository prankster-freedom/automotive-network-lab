#pragma once

#include <cstdint>

#include "core/trace_timestamps.hpp"

namespace anl::profiling {

// Windows ETW (TraceLogging) オプトインプロバイダ（ARC-PROF-003）。
// CMake オプション ANL_ENABLE_ETW=ON かつ Windows 環境時のみ実イベントを発行し、
// それ以外ではゼロオーバーヘッドの no-op として動作する。
class EtwProvider {
 public:
  static void Initialize() noexcept;
  static void Shutdown() noexcept;
  [[nodiscard]] static bool IsEnabled() noexcept;

  static void EmitTraceSample(const anl::core::TraceTimestamps& ts) noexcept;
  static void EmitPacketDropped(const anl::core::TraceTimestamps& ts) noexcept;
};

}  // namespace anl::profiling
