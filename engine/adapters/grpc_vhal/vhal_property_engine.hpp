#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace anl::adapters::grpc_vhal {

// AOSP VehicleProperty.aidl 準拠の代表プロパティ ID 定数
namespace vhal_prop {
constexpr int32_t kInfoVin = 0x11100100;                 // STRING, GLOBAL, STATIC
constexpr int32_t kGearSelection = 0x11400400;           // INT32, GLOBAL, ON_CHANGE
constexpr int32_t kCurrentGear = 0x11400401;             // INT32, GLOBAL, ON_CHANGE
constexpr int32_t kPerfVehicleSpeed = 0x11600207;        // FLOAT, GLOBAL, CONTINUOUS
constexpr int32_t kEvBatteryLevel = 0x11600309;          // FLOAT, GLOBAL, CONTINUOUS
constexpr int32_t kClusterNavigationState = 0x11700803;  // BYTES, GLOBAL, ON_CHANGE
constexpr int32_t kHvacTemperatureSet = 0x15600503;      // FLOAT, SEAT, ON_CHANGE
}  // namespace vhal_prop

// AOSP VehicleArea / VehicleAreaSeat 定数
namespace vhal_area {
constexpr int32_t kGlobal = 0x0;
constexpr int32_t kSeatRow1Left = 0x0001;
constexpr int32_t kSeatRow1Right = 0x0004;
}  // namespace vhal_area

// Binder インライン制限（AOSP LargeParcelable 共有メモリ切替閾値）
constexpr std::size_t kLargeParcelableThresholdBytes = 4096;

// Windows マクロ衝突回避のため k 接頭辞の enum class で定義する
enum class VhalStatusCode : uint8_t {
  kOk = 0,
  kTryAgain = 1,
  kInvalidArg = 2,
  kNotAvailable = 3,
  kAccessDenied = 4,
  kInternalError = 5,
};

enum class VhalAccess : int32_t {
  kRead = 1,
  kWrite = 2,
  kReadWrite = 3,
};

enum class VhalChangeMode : int32_t {
  kStatic = 0,
  kOnChange = 1,
  kContinuous = 2,
};

struct VhalPropertyConfig {
  int32_t prop_id = 0;
  std::string name;
  VhalAccess access = VhalAccess::kRead;
  VhalChangeMode change_mode = VhalChangeMode::kOnChange;
  float min_sample_rate_hz = 0.0f;
  float max_sample_rate_hz = 0.0f;
  bool supports_vur = false;
  std::vector<int32_t> area_ids;
  bool has_float_bounds = false;
  float min_float_value = 0.0f;
  float max_float_value = 0.0f;
};

struct VhalPropertyValue {
  int32_t prop_id = 0;
  int32_t area_id = vhal_area::kGlobal;
  int64_t timestamp_ns = 0;
  uint64_t trace_id = 0;
  std::vector<int32_t> int32_values;
  std::vector<float> float_values;
  std::string string_value;
  std::vector<uint8_t> byte_values;
  bool used_shm_large_parcelable = false;
};

struct VhalSetResult {
  int32_t prop_id = 0;
  int32_t area_id = 0;
  VhalStatusCode status = VhalStatusCode::kOk;
  std::string message;
};

struct VhalGetResult {
  VhalStatusCode status = VhalStatusCode::kOk;
  VhalPropertyValue value;
  std::string message;
};

struct VhalSubscriptionState {
  int32_t prop_id = 0;
  int32_t area_id = vhal_area::kGlobal;
  float clamped_rate_hz = 10.0f;
  uint64_t min_interval_ns = 100'000'000ULL;
  bool enable_vur = true;
  bool has_last_emit = false;
  int64_t last_emit_ns = 0;
  VhalPropertyValue last_value;
};

struct VhalEngineStats {
  uint64_t delivered_count = 0;
  uint64_t vur_filtered_count = 0;
  uint64_t rate_limited_count = 0;
  uint64_t shm_large_parcelable_count = 0;
  uint64_t access_denied_count = 0;
  uint64_t invalid_arg_count = 0;
};

// I/O・gRPC・実時間タイマーから分離した純粋 AAOS VHAL プロパティエンジン（L1 単体テスト対象）。
class VhalPropertyEngine {
 public:
  VhalPropertyEngine();

  [[nodiscard]] std::vector<VhalPropertyConfig> GetAllPropConfigs() const;
  [[nodiscard]] bool FindConfig(int32_t prop_id, VhalPropertyConfig& out_cfg) const;

  [[nodiscard]] VhalGetResult GetValue(int32_t prop_id, int32_t area_id) const;
  [[nodiscard]] VhalSetResult SetValue(const VhalPropertyValue& value,
                                       bool bypass_read_only = false);

  // 購読登録（CarPropertyManager 互換 1〜100 Hz クランプ）と配送判定（レート制限・VUR）。
  [[nodiscard]] VhalStatusCode ConfigureSubscription(int32_t prop_id, int32_t area_id,
                                                     float requested_hz, bool enable_vur,
                                                     VhalSubscriptionState& out_state) const;
  [[nodiscard]] bool ShouldEmitEvent(VhalSubscriptionState& state,
                                     const VhalPropertyValue& candidate);

  [[nodiscard]] VhalEngineStats Stats() const noexcept { return stats_; }
  void ResetStats() noexcept { stats_ = {}; }

  [[nodiscard]] static bool ValuesEqual(const VhalPropertyValue& a, const VhalPropertyValue& b);
  [[nodiscard]] static std::size_t EstimateParcelBytes(const VhalPropertyValue& val) noexcept;
  [[nodiscard]] static float ClampSampleRateHz(const VhalPropertyConfig& cfg, float requested_hz);
  [[nodiscard]] static uint64_t RateToMinIntervalNs(float rate_hz) noexcept;

 private:
  static uint64_t MakeKey(int32_t prop_id, int32_t area_id) noexcept;
  [[nodiscard]] bool IsSupportedArea(const VhalPropertyConfig& cfg, int32_t area_id) const;
  void RegisterDefaultProperties();

  std::unordered_map<int32_t, VhalPropertyConfig> configs_;
  std::vector<int32_t> config_order_;
  std::unordered_map<uint64_t, VhalPropertyValue> values_;
  VhalEngineStats stats_;
};

}  // namespace anl::adapters::grpc_vhal
