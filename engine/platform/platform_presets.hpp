#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "platform/platform_stage.hpp"

namespace anl::platform {

enum class PresetId : uint8_t {
  kNativeBaseline = 0,
  kQnx8IoSockRt = 1,
  kQnx8AlloyKoreIntegrated = 2,
  kAaosVhalCarService = 3,
  kAaosSdvSomeIpVsock = 4,
  kHypervisorVirtioNet = 5,
  kHypervisorVirtioCan = 6,
};

// doc/ADS.md 3.2（ARC-PLAT-003）で定義した初期 7 プリセットを返す。
[[nodiscard]] PlatformProfileConfig MakePresetConfig(PresetId id, uint64_t seed = 1001);
[[nodiscard]] std::vector<PresetId> AllPresetIds() noexcept;
[[nodiscard]] std::string_view PresetName(PresetId id) noexcept;
[[nodiscard]] bool TryParsePresetId(std::string_view name, PresetId& out_id) noexcept;

}  // namespace anl::platform
