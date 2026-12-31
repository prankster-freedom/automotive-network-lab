#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace anl::core {

// 事前確保バッファ上の線形アラインメント確保アリーナ（ARC-HAL-001）。
// Hot Path 上で動的ヒープ確保・例外送出を行わない。
class ArenaBuffer {
 public:
  explicit ArenaBuffer(std::size_t capacity_bytes);

  ArenaBuffer(const ArenaBuffer&) = delete;
  ArenaBuffer& operator=(const ArenaBuffer&) = delete;
  ArenaBuffer(ArenaBuffer&&) noexcept = default;
  ArenaBuffer& operator=(ArenaBuffer&&) noexcept = default;

  // 容量超過または不正アラインメント時は空 span を返す。
  [[nodiscard]] std::span<std::byte> Allocate(
      std::size_t bytes, std::size_t alignment = alignof(std::max_align_t)) noexcept;

  void Reset() noexcept;

  [[nodiscard]] std::size_t UsedBytes() const noexcept { return offset_; }
  [[nodiscard]] std::size_t CapacityBytes() const noexcept { return storage_.size(); }
  [[nodiscard]] std::size_t RemainingBytes() const noexcept { return storage_.size() - offset_; }

 private:
  std::vector<std::byte> storage_;
  std::size_t offset_ = 0;
};

// 固定サイズスロットの事前確保プール（O(1) 貸出・返却、例外・ヒープ確保なし）。
class FixedSlotPool {
 public:
  static constexpr std::size_t kInvalidSlot = static_cast<std::size_t>(-1);

  FixedSlotPool(std::size_t slot_count, std::size_t slot_size_bytes);

  FixedSlotPool(const FixedSlotPool&) = delete;
  FixedSlotPool& operator=(const FixedSlotPool&) = delete;
  FixedSlotPool(FixedSlotPool&&) noexcept = default;
  FixedSlotPool& operator=(FixedSlotPool&&) noexcept = default;

  // 戻り値はスロットインデックス。空きなし時は kInvalidSlot。
  [[nodiscard]] std::size_t Acquire() noexcept;
  // 有効なインデックスを返却する。二重返却や範囲外は無視して false を返す。
  bool Release(std::size_t slot_index) noexcept;

  [[nodiscard]] std::span<std::byte> GetSlot(std::size_t slot_index) noexcept;
  [[nodiscard]] std::span<const std::byte> GetSlot(std::size_t slot_index) const noexcept;

  [[nodiscard]] std::size_t SlotCount() const noexcept { return slot_count_; }
  [[nodiscard]] std::size_t SlotSizeBytes() const noexcept { return slot_size_bytes_; }
  [[nodiscard]] std::size_t FreeCount() const noexcept { return free_list_.size(); }

 private:
  std::size_t slot_count_ = 0;
  std::size_t slot_size_bytes_ = 0;
  std::vector<std::byte> storage_;
  std::vector<std::size_t> free_list_;
  std::vector<uint8_t> in_use_;
};

}  // namespace anl::core
