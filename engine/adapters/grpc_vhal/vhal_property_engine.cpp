#include "adapters/grpc_vhal/vhal_property_engine.hpp"

#include <algorithm>
#include <cmath>

namespace anl::adapters::grpc_vhal {

VhalPropertyEngine::VhalPropertyEngine() { RegisterDefaultProperties(); }

uint64_t VhalPropertyEngine::MakeKey(int32_t prop_id, int32_t area_id) noexcept {
  return (static_cast<uint64_t>(static_cast<uint32_t>(prop_id)) << 32) |
         static_cast<uint64_t>(static_cast<uint32_t>(area_id));
}

void VhalPropertyEngine::RegisterDefaultProperties() {
  auto add = [&](VhalPropertyConfig cfg, const std::vector<VhalPropertyValue>& defaults) {
    config_order_.push_back(cfg.prop_id);
    configs_[cfg.prop_id] = std::move(cfg);
    for (const auto& v : defaults) {
      values_[MakeKey(v.prop_id, v.area_id)] = v;
    }
  };

  {
    VhalPropertyConfig cfg;
    cfg.prop_id = vhal_prop::kPerfVehicleSpeed;
    cfg.name = "PERF_VEHICLE_SPEED";
    cfg.access = VhalAccess::kRead;
    cfg.change_mode = VhalChangeMode::kContinuous;
    cfg.min_sample_rate_hz = 1.0f;
    cfg.max_sample_rate_hz = 100.0f;
    cfg.supports_vur = true;
    cfg.area_ids = {vhal_area::kGlobal};
    cfg.has_float_bounds = true;
    cfg.min_float_value = 0.0f;
    cfg.max_float_value = 120.0f;
    VhalPropertyValue def;
    def.prop_id = cfg.prop_id;
    def.area_id = vhal_area::kGlobal;
    def.float_values = {0.0f};
    add(std::move(cfg), {def});
  }

  {
    VhalPropertyConfig cfg;
    cfg.prop_id = vhal_prop::kGearSelection;
    cfg.name = "GEAR_SELECTION";
    cfg.access = VhalAccess::kRead;
    cfg.change_mode = VhalChangeMode::kOnChange;
    cfg.area_ids = {vhal_area::kGlobal};
    VhalPropertyValue def;
    def.prop_id = cfg.prop_id;
    def.area_id = vhal_area::kGlobal;
    def.int32_values = {4};  // GEAR_PARK = 4
    add(std::move(cfg), {def});
  }

  {
    VhalPropertyConfig cfg;
    cfg.prop_id = vhal_prop::kCurrentGear;
    cfg.name = "CURRENT_GEAR";
    cfg.access = VhalAccess::kRead;
    cfg.change_mode = VhalChangeMode::kOnChange;
    cfg.area_ids = {vhal_area::kGlobal};
    VhalPropertyValue def;
    def.prop_id = cfg.prop_id;
    def.area_id = vhal_area::kGlobal;
    def.int32_values = {4};  // GEAR_PARK = 4
    add(std::move(cfg), {def});
  }

  {
    VhalPropertyConfig cfg;
    cfg.prop_id = vhal_prop::kHvacTemperatureSet;
    cfg.name = "HVAC_TEMPERATURE_SET";
    cfg.access = VhalAccess::kReadWrite;
    cfg.change_mode = VhalChangeMode::kOnChange;
    cfg.area_ids = {vhal_area::kSeatRow1Left, vhal_area::kSeatRow1Right};
    cfg.has_float_bounds = true;
    cfg.min_float_value = 16.0f;
    cfg.max_float_value = 32.0f;
    VhalPropertyValue left;
    left.prop_id = cfg.prop_id;
    left.area_id = vhal_area::kSeatRow1Left;
    left.float_values = {22.0f};
    VhalPropertyValue right;
    right.prop_id = cfg.prop_id;
    right.area_id = vhal_area::kSeatRow1Right;
    right.float_values = {22.0f};
    add(std::move(cfg), {left, right});
  }

  {
    VhalPropertyConfig cfg;
    cfg.prop_id = vhal_prop::kEvBatteryLevel;
    cfg.name = "EV_BATTERY_LEVEL";
    cfg.access = VhalAccess::kRead;
    cfg.change_mode = VhalChangeMode::kContinuous;
    cfg.min_sample_rate_hz = 0.5f;
    cfg.max_sample_rate_hz = 10.0f;
    cfg.supports_vur = true;
    cfg.area_ids = {vhal_area::kGlobal};
    cfg.has_float_bounds = true;
    cfg.min_float_value = 0.0f;
    cfg.max_float_value = 100000.0f;
    VhalPropertyValue def;
    def.prop_id = cfg.prop_id;
    def.area_id = vhal_area::kGlobal;
    def.float_values = {64000.0f};
    add(std::move(cfg), {def});
  }

  {
    VhalPropertyConfig cfg;
    cfg.prop_id = vhal_prop::kInfoVin;
    cfg.name = "INFO_VIN";
    cfg.access = VhalAccess::kRead;
    cfg.change_mode = VhalChangeMode::kStatic;
    cfg.area_ids = {vhal_area::kGlobal};
    VhalPropertyValue def;
    def.prop_id = cfg.prop_id;
    def.area_id = vhal_area::kGlobal;
    def.string_value = "ANL000000VHAL2027";
    add(std::move(cfg), {def});
  }

  {
    VhalPropertyConfig cfg;
    cfg.prop_id = vhal_prop::kClusterNavigationState;
    cfg.name = "CLUSTER_NAVIGATION_STATE";
    cfg.access = VhalAccess::kReadWrite;
    cfg.change_mode = VhalChangeMode::kOnChange;
    cfg.area_ids = {vhal_area::kGlobal};
    VhalPropertyValue def;
    def.prop_id = cfg.prop_id;
    def.area_id = vhal_area::kGlobal;
    def.byte_values = {0x01, 0x02, 0x03, 0x04};
    add(std::move(cfg), {def});
  }
}

std::vector<VhalPropertyConfig> VhalPropertyEngine::GetAllPropConfigs() const {
  std::vector<VhalPropertyConfig> out;
  out.reserve(config_order_.size());
  for (const int32_t id : config_order_) {
    const auto it = configs_.find(id);
    if (it != configs_.end()) {
      out.push_back(it->second);
    }
  }
  return out;
}

bool VhalPropertyEngine::FindConfig(int32_t prop_id, VhalPropertyConfig& out_cfg) const {
  const auto it = configs_.find(prop_id);
  if (it == configs_.end()) {
    return false;
  }
  out_cfg = it->second;
  return true;
}

bool VhalPropertyEngine::IsSupportedArea(const VhalPropertyConfig& cfg, int32_t area_id) const {
  return std::find(cfg.area_ids.begin(), cfg.area_ids.end(), area_id) != cfg.area_ids.end();
}

VhalGetResult VhalPropertyEngine::GetValue(int32_t prop_id, int32_t area_id) const {
  VhalPropertyConfig cfg;
  if (!FindConfig(prop_id, cfg)) {
    return {VhalStatusCode::kNotAvailable, {}, "未定義の property_id です"};
  }
  if (!IsSupportedArea(cfg, area_id)) {
    return {VhalStatusCode::kInvalidArg, {}, "対象外 area_id です"};
  }
  if (cfg.access == VhalAccess::kWrite) {
    return {VhalStatusCode::kAccessDenied, {}, "書き込み専用プロパティです"};
  }
  const auto it = values_.find(MakeKey(prop_id, area_id));
  if (it == values_.end()) {
    return {VhalStatusCode::kNotAvailable, {}, "値が未設定です"};
  }
  return {VhalStatusCode::kOk, it->second, {}};
}

VhalSetResult VhalPropertyEngine::SetValue(const VhalPropertyValue& value, bool bypass_read_only) {
  VhalPropertyConfig cfg;
  if (!FindConfig(value.prop_id, cfg)) {
    ++stats_.invalid_arg_count;
    return {value.prop_id, value.area_id, VhalStatusCode::kNotAvailable,
            "未定義の property_id です"};
  }
  if (!IsSupportedArea(cfg, value.area_id)) {
    ++stats_.invalid_arg_count;
    return {value.prop_id, value.area_id, VhalStatusCode::kInvalidArg, "対象外 area_id です"};
  }
  if (!bypass_read_only && cfg.access == VhalAccess::kRead) {
    ++stats_.access_denied_count;
    return {value.prop_id, value.area_id, VhalStatusCode::kAccessDenied,
            "読み取り専用プロパティへの SetValues は拒否されました"};
  }
  if (cfg.has_float_bounds) {
    if (value.float_values.empty()) {
      ++stats_.invalid_arg_count;
      return {value.prop_id, value.area_id, VhalStatusCode::kInvalidArg, "float 値が空です"};
    }
    const float fv = value.float_values.front();
    if (!std::isfinite(fv) || fv < cfg.min_float_value || fv > cfg.max_float_value) {
      ++stats_.invalid_arg_count;
      return {value.prop_id, value.area_id, VhalStatusCode::kInvalidArg, "設定値が許容範囲外です"};
    }
  }

  VhalPropertyValue stored = value;
  const std::size_t parcel_bytes = EstimateParcelBytes(stored);
  stored.used_shm_large_parcelable = (parcel_bytes >= kLargeParcelableThresholdBytes);
  if (stored.used_shm_large_parcelable) {
    ++stats_.shm_large_parcelable_count;
  }
  values_[MakeKey(stored.prop_id, stored.area_id)] = std::move(stored);
  return {value.prop_id, value.area_id, VhalStatusCode::kOk, {}};
}

float VhalPropertyEngine::ClampSampleRateHz(const VhalPropertyConfig& cfg, float requested_hz) {
  if (cfg.change_mode != VhalChangeMode::kContinuous) {
    return 0.0f;
  }
  const float safe_req = std::isfinite(requested_hz) ? requested_hz : cfg.min_sample_rate_hz;
  return std::clamp(safe_req, cfg.min_sample_rate_hz, cfg.max_sample_rate_hz);
}

uint64_t VhalPropertyEngine::RateToMinIntervalNs(float rate_hz) noexcept {
  if (!std::isfinite(rate_hz) || rate_hz <= 0.0f) {
    return 0ULL;
  }
  return static_cast<uint64_t>(1'000'000'000.0 / static_cast<double>(rate_hz));
}

VhalStatusCode VhalPropertyEngine::ConfigureSubscription(int32_t prop_id, int32_t area_id,
                                                         float requested_hz, bool enable_vur,
                                                         VhalSubscriptionState& out_state) const {
  VhalPropertyConfig cfg;
  if (!FindConfig(prop_id, cfg)) {
    return VhalStatusCode::kNotAvailable;
  }
  if (!IsSupportedArea(cfg, area_id)) {
    return VhalStatusCode::kInvalidArg;
  }
  out_state = {};
  out_state.prop_id = prop_id;
  out_state.area_id = area_id;
  out_state.clamped_rate_hz = ClampSampleRateHz(cfg, requested_hz);
  out_state.min_interval_ns = RateToMinIntervalNs(out_state.clamped_rate_hz);
  out_state.enable_vur = enable_vur && cfg.supports_vur;
  return VhalStatusCode::kOk;
}

bool VhalPropertyEngine::ValuesEqual(const VhalPropertyValue& a, const VhalPropertyValue& b) {
  if (a.int32_values != b.int32_values || a.string_value != b.string_value ||
      a.byte_values != b.byte_values) {
    return false;
  }
  if (a.float_values.size() != b.float_values.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.float_values.size(); ++i) {
    if (std::fabs(a.float_values[i] - b.float_values[i]) > 1e-4f) {
      return false;
    }
  }
  return true;
}

std::size_t VhalPropertyEngine::EstimateParcelBytes(const VhalPropertyValue& val) noexcept {
  return 32 + val.int32_values.size() * sizeof(int32_t) + val.float_values.size() * sizeof(float) +
         val.string_value.size() + val.byte_values.size();
}

bool VhalPropertyEngine::ShouldEmitEvent(VhalSubscriptionState& state,
                                         const VhalPropertyValue& candidate) {
  VhalPropertyConfig cfg;
  if (!FindConfig(candidate.prop_id, cfg) || candidate.area_id != state.area_id) {
    return false;
  }

  const bool is_same = state.has_last_emit && ValuesEqual(state.last_value, candidate);
  if (cfg.change_mode == VhalChangeMode::kOnChange && is_same) {
    ++stats_.vur_filtered_count;
    return false;
  }
  if (state.enable_vur && is_same) {
    ++stats_.vur_filtered_count;
    return false;
  }
  if (cfg.change_mode == VhalChangeMode::kContinuous && state.has_last_emit &&
      state.min_interval_ns > 0 && candidate.timestamp_ns >= state.last_emit_ns) {
    const uint64_t elapsed = static_cast<uint64_t>(candidate.timestamp_ns - state.last_emit_ns);
    if (elapsed < state.min_interval_ns) {
      ++stats_.rate_limited_count;
      return false;
    }
  }

  state.has_last_emit = true;
  state.last_emit_ns = candidate.timestamp_ns;
  state.last_value = candidate;
  ++stats_.delivered_count;
  if (EstimateParcelBytes(candidate) >= kLargeParcelableThresholdBytes) {
    ++stats_.shm_large_parcelable_count;
  }
  return true;
}

}  // namespace anl::adapters::grpc_vhal
