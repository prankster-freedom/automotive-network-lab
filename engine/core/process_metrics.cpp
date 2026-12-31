#include "core/process_metrics.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

#if defined(_WIN32)
// clang-format off
#include <Windows.h>
#include <psapi.h>
// clang-format on
#else
#include <sys/resource.h>
#include <unistd.h>
#include <fstream>
#endif

namespace anl::core {
namespace {

uint64_t WallNowNs() noexcept {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

uint64_t ReadProcessCpuNs() noexcept {
#if defined(_WIN32)
  FILETIME create_t{};
  FILETIME exit_t{};
  FILETIME kernel_t{};
  FILETIME user_t{};
  if (GetProcessTimes(GetCurrentProcess(), &create_t, &exit_t, &kernel_t, &user_t) == 0) {
    return 0;
  }
  const auto to_u64 = [](const FILETIME& ft) noexcept -> uint64_t {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) |
           static_cast<uint64_t>(ft.dwLowDateTime);
  };
  return (to_u64(kernel_t) + to_u64(user_t)) * 100ULL;
#else
  struct rusage usage {};
  if (getrusage(RUSAGE_SELF, &usage) != 0) {
    return 0;
  }
  const uint64_t user_ns = static_cast<uint64_t>(usage.ru_utime.tv_sec) * 1'000'000'000ULL +
                           static_cast<uint64_t>(usage.ru_utime.tv_usec) * 1'000ULL;
  const uint64_t sys_ns = static_cast<uint64_t>(usage.ru_stime.tv_sec) * 1'000'000'000ULL +
                          static_cast<uint64_t>(usage.ru_stime.tv_usec) * 1'000ULL;
  return user_ns + sys_ns;
#endif
}

uint64_t ReadWorkingSetBytes() noexcept {
#if defined(_WIN32)
  PROCESS_MEMORY_COUNTERS pmc{};
  if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)) == 0) {
    return 0;
  }
  return static_cast<uint64_t>(pmc.WorkingSetSize);
#else
  std::ifstream statm("/proc/self/statm");
  uint64_t total_pages = 0;
  uint64_t rss_pages = 0;
  if (!(statm >> total_pages >> rss_pages)) {
    return 0;
  }
  const long page_size = sysconf(_SC_PAGESIZE);
  return (page_size > 0) ? (rss_pages * static_cast<uint64_t>(page_size)) : 0;
#endif
}

}  // namespace

ProcessResourceSampler::ProcessResourceSampler() noexcept
    : last_wall_ns_(WallNowNs()),
      last_cpu_ns_(ReadProcessCpuNs()),
      logical_cpus_(std::max<uint32_t>(1U, std::thread::hardware_concurrency())) {}

ProcessResourceSnapshot ProcessResourceSampler::Sample() noexcept {
  const uint64_t wall_ns = WallNowNs();
  const uint64_t cpu_ns = ReadProcessCpuNs();
  ProcessResourceSnapshot snap;
  snap.working_set_bytes = ReadWorkingSetBytes();

  if (wall_ns > last_wall_ns_ && cpu_ns >= last_cpu_ns_) {
    const double d_wall = static_cast<double>(wall_ns - last_wall_ns_);
    const double d_cpu = static_cast<double>(cpu_ns - last_cpu_ns_);
    snap.cpu_percent = (d_cpu / (d_wall * static_cast<double>(logical_cpus_))) * 100.0;
  }
  last_wall_ns_ = wall_ns;
  last_cpu_ns_ = cpu_ns;
  return snap;
}

}  // namespace anl::core
