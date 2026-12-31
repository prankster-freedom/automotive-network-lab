#pragma once

#include <cstdint>

namespace anl::core {

struct ProcessResourceSnapshot {
  double cpu_percent = 0.0;
  uint64_t working_set_bytes = 0;
};

// プロセス単位の CPU 使用率・Working Set / RSS を採取する（FR-015）。
class ProcessResourceSampler {
 public:
  ProcessResourceSampler() noexcept;

  [[nodiscard]] ProcessResourceSnapshot Sample() noexcept;

 private:
  uint64_t last_wall_ns_ = 0;
  uint64_t last_cpu_ns_ = 0;
  uint32_t logical_cpus_ = 1;
};

}  // namespace anl::core
