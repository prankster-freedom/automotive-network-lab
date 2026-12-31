#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "core/trace_timestamps.hpp"

namespace anl::core {

enum class QoSClass : uint8_t {
  kBestEffort = 0,
  kReliable = 1,
  kRealTimeControl = 2,
  kDiagnostic = 3,
};

// COVESA VSS パスを FNV-1a 64-bit ハッシュへ変換する純粋関数。
[[nodiscard]] constexpr uint64_t HashVssPath(std::string_view path) noexcept {
  constexpr uint64_t kFnvOffset = 14695981039346656037ULL;
  constexpr uint64_t kFnvPrime = 1099511628211ULL;
  uint64_t hash = kFnvOffset;
  for (const unsigned char ch : path) {
    hash ^= static_cast<uint64_t>(ch);
    hash *= kFnvPrime;
  }
  return hash;
}

// 異種プロトコル間をゼロコピーで中継するための共通信号エンベロープ（ARC-E2E-001 / FR-011）。
struct SignalEnvelope {
  uint64_t vss_path_hash = 0;
  std::string_view vss_path;
  uint64_t trace_id = 0;
  TraceTimestamps timestamps;
  std::span<const std::byte> payload;
  QoSClass qos_class = QoSClass::kBestEffort;
};

}  // namespace anl::core
