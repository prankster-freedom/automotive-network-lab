#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

#include "profiling/lock_free_ring_buffer.hpp"

namespace {

using anl::profiling::LockFreeRingBuffer;

TEST(RingBufferTest, CapacityRoundedToPowerOfTwoAndHandlesFullEmpty) {
  LockFreeRingBuffer<uint64_t> rb(5);
  EXPECT_EQ(rb.Capacity(), 8U);

  uint64_t val = 0;
  EXPECT_FALSE(rb.TryPop(val));

  for (uint64_t i = 0; i < 8; ++i) {
    EXPECT_TRUE(rb.TryPush(i + 10));
  }
  EXPECT_FALSE(rb.TryPush(99));
  EXPECT_EQ(rb.DroppedCount(), 1ULL);

  std::vector<uint64_t> batch;
  EXPECT_EQ(rb.DrainBatch(batch, 16), 8U);
  for (uint64_t i = 0; i < 8; ++i) {
    EXPECT_EQ(batch[i], i + 10);
  }
}

TEST(RingBufferTest, MultiProducerSingleConsumerTransfersAllItems) {
  constexpr std::size_t kProducers = 4;
  constexpr std::size_t kPerProducer = 500;
  LockFreeRingBuffer<uint64_t> rb(1024);

  std::atomic<uint64_t> consumed_sum{0};
  std::atomic<std::size_t> consumed_count{0};
  std::atomic<bool> producers_done{false};

  std::thread consumer([&]() {
    uint64_t val = 0;
    for (;;) {
      if (rb.TryPop(val)) {
        consumed_sum.fetch_add(val, std::memory_order_relaxed);
        consumed_count.fetch_add(1, std::memory_order_relaxed);
      } else if (producers_done.load(std::memory_order_acquire)) {
        while (rb.TryPop(val)) {
          consumed_sum.fetch_add(val, std::memory_order_relaxed);
          consumed_count.fetch_add(1, std::memory_order_relaxed);
        }
        break;
      } else {
        std::this_thread::yield();
      }
    }
  });

  std::vector<std::thread> producers;
  for (std::size_t p = 0; p < kProducers; ++p) {
    producers.emplace_back([&, p]() {
      for (std::size_t i = 1; i <= kPerProducer; ++i) {
        const uint64_t value = static_cast<uint64_t>(p * kPerProducer + i);
        while (!rb.TryPush(value)) {
          std::this_thread::yield();
        }
      }
    });
  }
  for (auto& t : producers) {
    t.join();
  }
  producers_done.store(true, std::memory_order_release);
  consumer.join();

  const std::size_t total = kProducers * kPerProducer;
  const uint64_t expected_sum = static_cast<uint64_t>(total) * (total + 1) / 2ULL;
  EXPECT_EQ(consumed_count.load(), total);
  EXPECT_EQ(consumed_sum.load(), expected_sum);
}

}  // namespace
