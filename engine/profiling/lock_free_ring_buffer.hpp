#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace anl::profiling {

// 2 のべき乗容量・キャッシュライン分離の Bounded MPMC Lock-Free Ring Buffer（ARC-PROF-001）。
// Hot Path 上で動的ヒープ確保・ミューテックス・例外を行わない。
template <typename T>
class LockFreeRingBuffer {
  static_assert(std::is_trivially_copyable_v<T>,
                "LockFreeRingBuffer requires trivially copyable element types.");

 public:
  explicit LockFreeRingBuffer(std::size_t requested_capacity = 4096)
      : capacity_(NormalizeCapacity(requested_capacity)), mask_(capacity_ - 1U), cells_(capacity_) {
    for (std::size_t i = 0; i < capacity_; ++i) {
      cells_[i].sequence.store(i, std::memory_order_relaxed);
    }
  }

  LockFreeRingBuffer(const LockFreeRingBuffer&) = delete;
  LockFreeRingBuffer& operator=(const LockFreeRingBuffer&) = delete;

  bool TryPush(const T& value) noexcept {
    Cell* cell = nullptr;
    std::size_t pos = enqueue_pos_.load(std::memory_order_relaxed);
    for (;;) {
      cell = &cells_[pos & mask_];
      const std::size_t seq = cell->sequence.load(std::memory_order_acquire);
      const auto diff = static_cast<std::ptrdiff_t>(seq) - static_cast<std::ptrdiff_t>(pos);
      if (diff == 0) {
        if (enqueue_pos_.compare_exchange_weak(pos, pos + 1U, std::memory_order_relaxed)) {
          break;
        }
      } else if (diff < 0) {
        dropped_count_.fetch_add(1U, std::memory_order_relaxed);
        return false;
      } else {
        pos = enqueue_pos_.load(std::memory_order_relaxed);
      }
    }
    cell->data = value;
    cell->sequence.store(pos + 1U, std::memory_order_release);
    return true;
  }

  bool TryPop(T& out_value) noexcept {
    Cell* cell = nullptr;
    std::size_t pos = dequeue_pos_.load(std::memory_order_relaxed);
    for (;;) {
      cell = &cells_[pos & mask_];
      const std::size_t seq = cell->sequence.load(std::memory_order_acquire);
      const auto diff = static_cast<std::ptrdiff_t>(seq) - static_cast<std::ptrdiff_t>(pos + 1U);
      if (diff == 0) {
        if (dequeue_pos_.compare_exchange_weak(pos, pos + 1U, std::memory_order_relaxed)) {
          break;
        }
      } else if (diff < 0) {
        return false;
      } else {
        pos = dequeue_pos_.load(std::memory_order_relaxed);
      }
    }
    out_value = cell->data;
    cell->sequence.store(pos + mask_ + 1U, std::memory_order_release);
    return true;
  }

  std::size_t DrainBatch(std::vector<T>& out_batch, std::size_t max_items) {
    std::size_t count = 0;
    T item{};
    while (count < max_items && TryPop(item)) {
      out_batch.push_back(item);
      ++count;
    }
    return count;
  }

  [[nodiscard]] std::size_t Capacity() const noexcept { return capacity_; }
  [[nodiscard]] uint64_t DroppedCount() const noexcept {
    return dropped_count_.load(std::memory_order_relaxed);
  }

 private:
  struct alignas(64) Cell {
    std::atomic<std::size_t> sequence{0};
    T data{};
  };

  static std::size_t NormalizeCapacity(std::size_t requested) noexcept {
    const std::size_t min_cap = (requested < 2U) ? 2U : requested;
    return std::bit_ceil(min_cap);
  }

  const std::size_t capacity_;
  const std::size_t mask_;
  std::vector<Cell> cells_;
  alignas(64) std::atomic<std::size_t> enqueue_pos_{0};
  alignas(64) std::atomic<std::size_t> dequeue_pos_{0};
  alignas(64) std::atomic<uint64_t> dropped_count_{0};
};

}  // namespace anl::profiling
