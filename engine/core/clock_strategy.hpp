#pragma once

#include <atomic>
#include <cstdint>
#include <string>

namespace anl::core {

enum class ClockMode : uint8_t {
  kVirtualAttributionOnly = 0,
  kRealTimeHybridSpin = 1,
};

// 起動時クロック・OS タイマー自己診断結果（FR-017 / ARC-PLAT-004）。
struct ClockDiagnostics {
  std::string platform_name;
  uint64_t clock_frequency_hz = 0;
  uint64_t median_call_cost_ns = 0;
  uint64_t p99_call_cost_ns = 0;
  uint64_t uncertainty_tick_ns = 0;
  bool likely_tsc_backed = false;
  bool timer_period_1ms_applied = false;
  bool power_throttling_disabled = false;
  bool high_res_waitable_timer_available = false;
  std::string note;
};

// デュアルクロック戦略インターフェース（ARC-PLAT-004）。
class IClockStrategy {
 public:
  virtual ~IClockStrategy() = default;

  [[nodiscard]] virtual ClockMode Mode() const noexcept = 0;
  [[nodiscard]] virtual uint64_t NowNs() const noexcept = 0;
  // 指定した絶対時刻（ナノ秒）まで待機または論理時刻を前進させる。
  virtual void WaitUntilNs(uint64_t target_ns) noexcept = 0;
  // 指定時間（ナノ秒）だけ前進する（仮想時計では即座に加算）。
  virtual void AdvanceByNs(uint64_t delta_ns) noexcept = 0;
};

// スリープを行わず論理時刻のみで進行する高速決定論クロック（既定）。
class VirtualClockStrategy final : public IClockStrategy {
 public:
  explicit VirtualClockStrategy(uint64_t initial_ns = 0) noexcept : now_ns_(initial_ns) {}

  [[nodiscard]] ClockMode Mode() const noexcept override {
    return ClockMode::kVirtualAttributionOnly;
  }

  [[nodiscard]] uint64_t NowNs() const noexcept override {
    return now_ns_.load(std::memory_order_acquire);
  }

  void WaitUntilNs(uint64_t target_ns) noexcept override;
  void AdvanceByNs(uint64_t delta_ns) noexcept override;

 private:
  std::atomic<uint64_t> now_ns_{0};
};

// 1 ms 超を高分解能タイマー待機、端数 µs をスピン待機する実時間ハイブリッドクロック。
class RealTimeHybridSpinClock final : public IClockStrategy {
 public:
  RealTimeHybridSpinClock() noexcept;
  ~RealTimeHybridSpinClock() override;

  RealTimeHybridSpinClock(const RealTimeHybridSpinClock&) = delete;
  RealTimeHybridSpinClock& operator=(const RealTimeHybridSpinClock&) = delete;

  [[nodiscard]] ClockMode Mode() const noexcept override { return ClockMode::kRealTimeHybridSpin; }
  [[nodiscard]] uint64_t NowNs() const noexcept override;
  void WaitUntilNs(uint64_t target_ns) noexcept override;
  void AdvanceByNs(uint64_t delta_ns) noexcept override;

  [[nodiscard]] const ClockDiagnostics& Diagnostics() const noexcept { return diagnostics_; }

 private:
  ClockDiagnostics diagnostics_;
  bool timer_period_active_ = false;
  void* win_waitable_timer_ = nullptr;
};

// 現在のプロセスにおけるクロック周波数・呼び出しコスト・タイマー分解能を診断する。
[[nodiscard]] ClockDiagnostics RunClockSelfDiagnostics(bool apply_os_timer_tuning = false);

}  // namespace anl::core
