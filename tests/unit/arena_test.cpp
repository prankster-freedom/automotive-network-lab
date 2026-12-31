#include <gtest/gtest.h>

#include <cstdint>

#include "core/arena_buffer.hpp"

namespace {

using anl::core::ArenaBuffer;
using anl::core::FixedSlotPool;

TEST(ArenaTest, LinearAllocationRespectsAlignmentAndCapacity) {
  ArenaBuffer arena(64);
  EXPECT_EQ(arena.CapacityBytes(), 64U);
  EXPECT_EQ(arena.UsedBytes(), 0U);

  auto a = arena.Allocate(3, 1);
  ASSERT_EQ(a.size(), 3U);

  auto b = arena.Allocate(8, 16);
  ASSERT_EQ(b.size(), 8U);
  EXPECT_EQ(reinterpret_cast<std::uintptr_t>(b.data()) % 16U, 0U);

  auto bad_align = arena.Allocate(4, 3);
  EXPECT_TRUE(bad_align.empty());

  auto overflow = arena.Allocate(64, 1);
  EXPECT_TRUE(overflow.empty());

  arena.Reset();
  EXPECT_EQ(arena.UsedBytes(), 0U);
  EXPECT_EQ(arena.RemainingBytes(), 64U);
}

TEST(ArenaTest, FixedSlotPoolAcquireReleaseAndDoubleFreeGuard) {
  FixedSlotPool pool(2, 32);
  EXPECT_EQ(pool.FreeCount(), 2U);

  const std::size_t s0 = pool.Acquire();
  const std::size_t s1 = pool.Acquire();
  EXPECT_NE(s0, FixedSlotPool::kInvalidSlot);
  EXPECT_NE(s1, FixedSlotPool::kInvalidSlot);
  EXPECT_NE(s0, s1);
  EXPECT_EQ(pool.Acquire(), FixedSlotPool::kInvalidSlot);
  EXPECT_EQ(pool.FreeCount(), 0U);

  EXPECT_EQ(pool.GetSlot(s0).size(), 32U);
  EXPECT_TRUE(pool.Release(s0));
  EXPECT_FALSE(pool.Release(s0));  // 二重返却ガード
  EXPECT_FALSE(pool.Release(99));  // 範囲外ガード
  EXPECT_EQ(pool.FreeCount(), 1U);
}

}  // namespace
