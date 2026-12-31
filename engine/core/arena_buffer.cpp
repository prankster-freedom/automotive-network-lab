#include "core/arena_buffer.hpp"

#include <bit>
#include <cstdint>

namespace anl::core {

ArenaBuffer::ArenaBuffer(std::size_t capacity_bytes) : storage_(capacity_bytes) {}

std::span<std::byte> ArenaBuffer::Allocate(std::size_t bytes, std::size_t alignment) noexcept {
  if (alignment == 0 || !std::has_single_bit(alignment)) {
    return {};
  }
  const std::size_t base_addr = reinterpret_cast<std::uintptr_t>(storage_.data());
  const std::size_t current_addr = base_addr + offset_;
  const std::size_t mask = alignment - 1;
  const std::size_t aligned_addr = (current_addr + mask) & ~mask;
  const std::size_t padding = aligned_addr - current_addr;

  if (padding > storage_.size() - offset_) {
    return {};
  }
  const std::size_t start = offset_ + padding;
  if (bytes > storage_.size() - start) {
    return {};
  }
  offset_ = start + bytes;
  return std::span<std::byte>(storage_.data() + start, bytes);
}

void ArenaBuffer::Reset() noexcept { offset_ = 0; }

FixedSlotPool::FixedSlotPool(std::size_t slot_count, std::size_t slot_size_bytes)
    : slot_count_(slot_count),
      slot_size_bytes_(slot_size_bytes),
      storage_(slot_count * slot_size_bytes),
      in_use_(slot_count, 0) {
  free_list_.reserve(slot_count);
  for (std::size_t i = slot_count; i > 0; --i) {
    free_list_.push_back(i - 1);
  }
}

std::size_t FixedSlotPool::Acquire() noexcept {
  if (free_list_.empty()) {
    return kInvalidSlot;
  }
  const std::size_t idx = free_list_.back();
  free_list_.pop_back();
  in_use_[idx] = 1;
  return idx;
}

bool FixedSlotPool::Release(std::size_t slot_index) noexcept {
  if (slot_index >= slot_count_ || in_use_[slot_index] == 0) {
    return false;
  }
  in_use_[slot_index] = 0;
  free_list_.push_back(slot_index);
  return true;
}

std::span<std::byte> FixedSlotPool::GetSlot(std::size_t slot_index) noexcept {
  if (slot_index >= slot_count_) {
    return {};
  }
  return std::span<std::byte>(storage_.data() + (slot_index * slot_size_bytes_), slot_size_bytes_);
}

std::span<const std::byte> FixedSlotPool::GetSlot(std::size_t slot_index) const noexcept {
  if (slot_index >= slot_count_) {
    return {};
  }
  return std::span<const std::byte>(storage_.data() + (slot_index * slot_size_bytes_),
                                    slot_size_bytes_);
}

}  // namespace anl::core
