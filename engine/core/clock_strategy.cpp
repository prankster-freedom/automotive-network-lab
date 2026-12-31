#include "core/clock_strategy.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>

#if defined(_WIN32)
// clang-format off
#include <Windows.h>
#include <mmsystem.h>
#include <processthreadsapi.h>
// clang-format on
#else
#include <time.h>
#endif

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

namespace anl::core {
namespace {

constexpr uint64_t kCoarseSleepThresholdNs = 1'200'000ULL;
constexpr uint64_t kSleepMarginNs = 500'000ULL;
constexpr std::size_t kDiagSampleCount = 1024;

inline void CpuRelax() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
  _mm_pause();
#endif
}

inline uint64_t SteadyNowNs() noexcept {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

#if defined(_WIN32)
bool ApplyWinPowerThrottlingOptOut() noexcept {
  PROCESS_POWER_THROTTLING_STATE state{};
  state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
  state.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
  state.StateMask = 0;
  return SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state,
                               sizeof(state)) != 0;
}

HANDLE CreateWinHighResTimer() noexcept {
#ifdef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
  return CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                TIMER_ALL_ACCESS);
#else
  return nullptr;
#endif
}

void WaitCoarseWindows(HANDLE timer_handle, uint64_t sleep_ns) noexcept {
  if (timer_handle == nullptr) {
    Sleep(static_cast<DWORD>(sleep_ns / 1'000'000ULL));
    return;
  }
  LARGE_INTEGER due{};
  // 相対時間（100 ns 単位、負値）
  due.QuadPart = -static_cast<LONGLONG>(sleep_ns / 100ULL);
  if (SetWaitableTimerEx(timer_handle, &due, 0, nullptr, nullptr, nullptr, 0) != 0) {
    WaitForSingleObject(timer_handle, INFINITE);
  }
}
#else
void WaitCoarsePosix(uint64_t sleep_ns) noexcept {
  struct timespec req {};
  req.tv_sec = static_cast<time_t>(sleep_ns / 1'000'000'000ULL);
  req.tv_nsec = static_cast<long>(sleep_ns % 1'000'000'000ULL);
  clock_nanosleep(CLOCK_MONOTONIC, 0, &req, nullptr);
}
#endif

void MeasureCallCosts(ClockDiagnostics& diag) {
  std::array<uint64_t, kDiagSampleCount> deltas{};
  for (std::size_t i = 0; i < kDiagSampleCount; ++i) {
    const uint64_t t0 = SteadyNowNs();
    const uint64_t t1 = SteadyNowNs();
    deltas[i] = (t1 >= t0) ? (t1 - t0) : 0;
  }
  std::sort(deltas.begin(), deltas.end());
  diag.median_call_cost_ns = deltas[kDiagSampleCount / 2];
  diag.p99_call_cost_ns = deltas[(kDiagSampleCount * 99) / 100];
  diag.likely_tsc_backed = (diag.median_call_cost_ns <= 120ULL);
}

}  // namespace

void VirtualClockStrategy::WaitUntilNs(uint64_t target_ns) noexcept {
  uint64_t current = now_ns_.load(std::memory_order_acquire);
  while (target_ns > current &&
         !now_ns_.compare_exchange_weak(current, target_ns, std::memory_order_acq_rel)) {
  }
}

void VirtualClockStrategy::AdvanceByNs(uint64_t delta_ns) noexcept {
  now_ns_.fetch_add(delta_ns, std::memory_order_acq_rel);
}

RealTimeHybridSpinClock::RealTimeHybridSpinClock() noexcept {
  diagnostics_ = RunClockSelfDiagnostics(true);
#if defined(_WIN32)
  timer_period_active_ = diagnostics_.timer_period_1ms_applied;
  if (diagnostics_.high_res_waitable_timer_available) {
    win_waitable_timer_ = CreateWinHighResTimer();
  }
#endif
}

RealTimeHybridSpinClock::~RealTimeHybridSpinClock() {
#if defined(_WIN32)
  if (win_waitable_timer_ != nullptr) {
    CloseHandle(static_cast<HANDLE>(win_waitable_timer_));
    win_waitable_timer_ = nullptr;
  }
  if (timer_period_active_) {
    timeEndPeriod(1);
    timer_period_active_ = false;
  }
#endif
}

uint64_t RealTimeHybridSpinClock::NowNs() const noexcept { return SteadyNowNs(); }

void RealTimeHybridSpinClock::WaitUntilNs(uint64_t target_ns) noexcept {
  uint64_t now = SteadyNowNs();
  if (now >= target_ns) {
    return;
  }
  const uint64_t remaining = target_ns - now;
  if (remaining > kCoarseSleepThresholdNs) {
    const uint64_t sleep_ns = remaining - kSleepMarginNs;
#if defined(_WIN32)
    WaitCoarseWindows(static_cast<HANDLE>(win_waitable_timer_), sleep_ns);
#else
    WaitCoarsePosix(sleep_ns);
#endif
  }
  while (SteadyNowNs() < target_ns) {
    CpuRelax();
  }
}

void RealTimeHybridSpinClock::AdvanceByNs(uint64_t delta_ns) noexcept {
  WaitUntilNs(SteadyNowNs() + delta_ns);
}

ClockDiagnostics RunClockSelfDiagnostics(bool apply_os_timer_tuning) {
  ClockDiagnostics diag;
#if defined(_WIN32)
  diag.platform_name = "Windows";
  LARGE_INTEGER freq{};
  if (QueryPerformanceFrequency(&freq) != 0 && freq.QuadPart > 0) {
    diag.clock_frequency_hz = static_cast<uint64_t>(freq.QuadPart);
    diag.uncertainty_tick_ns =
        (1'000'000'000ULL + diag.clock_frequency_hz - 1ULL) / diag.clock_frequency_hz;
  }
  HANDLE test_timer = CreateWinHighResTimer();
  diag.high_res_waitable_timer_available = (test_timer != nullptr);
  if (test_timer != nullptr) {
    CloseHandle(test_timer);
  }
  if (apply_os_timer_tuning) {
    diag.timer_period_1ms_applied = (timeBeginPeriod(1) == TIMERR_NOERROR);
    diag.power_throttling_disabled = ApplyWinPowerThrottlingOptOut();
  }
  diag.note = "QPC + WaitableTimerExW + spin hybrid";
#else
  diag.platform_name = "POSIX";
  struct timespec res {};
  if (clock_getres(CLOCK_MONOTONIC, &res) == 0) {
    const uint64_t tick_ns =
        static_cast<uint64_t>(res.tv_sec) * 1'000'000'000ULL + static_cast<uint64_t>(res.tv_nsec);
    diag.uncertainty_tick_ns = (tick_ns > 0) ? tick_ns : 1ULL;
    diag.clock_frequency_hz = 1'000'000'000ULL / diag.uncertainty_tick_ns;
  }
  diag.high_res_waitable_timer_available = true;
  diag.timer_period_1ms_applied = apply_os_timer_tuning;
  diag.power_throttling_disabled = apply_os_timer_tuning;
  diag.note = "CLOCK_MONOTONIC + clock_nanosleep + spin hybrid";
#endif
  MeasureCallCosts(diag);
  return diag;
}

}  // namespace anl::core
