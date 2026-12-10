// CORE-1's thread-crossing primitives (slice 1): Task, SpscQueue and MpscQueue. Each has a test
// with real threads, which the tsan preset runs under ThreadSanitizer.

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include "AllocationCounter.hpp"
#include "MpscQueue.hpp"
#include "SpscQueue.hpp"
#include "Task.hpp"

using Runic::Core::MpscQueue;
using Runic::Core::SpscQueue;
using Runic::Core::Task;
using Runic::Core::Testing::AllocationScope;

// ---- Task ----

TEST(Task, CallsItsCallableAndAnEmptyTaskDoesNothing) {
    int calls = 0;
    Task task([&calls] { ++calls; });
    ASSERT_TRUE(static_cast<bool>(task));
    task();
    task();
    EXPECT_EQ(calls, 2);

    Task empty;
    EXPECT_FALSE(static_cast<bool>(empty));
    empty();
}

TEST(Task, MovesItsCallableAndDestroysItOnce) {
    auto counter = std::make_shared<int>(0);
    {
        Task first([counter] { ++*counter; });
        EXPECT_EQ(counter.use_count(), 2);
        Task second(std::move(first));
        EXPECT_FALSE(static_cast<bool>(first));
        EXPECT_EQ(counter.use_count(), 2);
        Task third;
        third = std::move(second);
        third();
        EXPECT_EQ(*counter, 1);
    }
    EXPECT_EQ(counter.use_count(), 1);
}

TEST(Task, HoldsAMoveOnlyCallable) {
    auto owned = std::make_unique<int>(7);
    int seen = 0;
    Task task([value = std::move(owned), &seen] { seen = *value; });
    task();
    EXPECT_EQ(seen, 7);
}

TEST(Task, NeverAllocates) {
    std::array<std::uint64_t, 4> payload{1, 2, 3, 4};
    std::uint64_t sum = 0;
    std::size_t allocations = 0;
    {
        AllocationScope scope;
        Task task([payload, &sum] {
            for (std::uint64_t v : payload) {
                sum += v;
            }
        });
        Task moved(std::move(task));
        moved();
        allocations = scope.Count();
    }
    EXPECT_EQ(allocations, 0u);
    EXPECT_EQ(sum, 10u);
}

// ---- SpscQueue ----

TEST(SpscQueue, IsFirstInFirstOutAndRefusesWhenFull) {
    SpscQueue<int, 3> queue;
    EXPECT_TRUE(queue.TryPush(1));
    EXPECT_TRUE(queue.TryPush(2));
    EXPECT_TRUE(queue.TryPush(3));
    EXPECT_FALSE(queue.TryPush(4));
    EXPECT_EQ(queue.SizeApprox(), 3u);

    int out = 0;
    ASSERT_TRUE(queue.TryPop(out));
    EXPECT_EQ(out, 1);
    EXPECT_TRUE(queue.TryPush(4));
    std::vector<int> drained;
    EXPECT_EQ(queue.DrainInto([&](int &&v) { drained.push_back(v); }), 3u);
    EXPECT_EQ(drained, (std::vector<int>{2, 3, 4}));
    EXPECT_FALSE(queue.TryPop(out));
}

TEST(SpscQueue, NeverAllocatesAfterConstruction) {
    auto queue = std::make_unique<SpscQueue<std::uint64_t, 64>>();
    std::size_t allocations = 0;
    {
        AllocationScope scope;
        for (std::uint64_t i = 0; i < 1000; ++i) {
            queue->TryPush(i);
            std::uint64_t out = 0;
            queue->TryPop(out);
        }
        allocations = scope.Count();
    }
    EXPECT_EQ(allocations, 0u);
}

TEST(SpscQueue, CarriesEveryValueInOrderBetweenTwoThreads) {
    constexpr std::uint64_t kValues = 200000;
    auto queue = std::make_unique<SpscQueue<std::uint64_t, 128>>();
    std::thread producer([&] {
        for (std::uint64_t i = 0; i < kValues;) {
            if (queue->TryPush(i)) {
                ++i;
            } else {
                std::this_thread::yield();
            }
        }
    });
    std::uint64_t expected = 0;
    bool inOrder = true;
    while (expected < kValues) {
        std::uint64_t value = 0;
        if (queue->TryPop(value)) {
            inOrder = inOrder && value == expected;
            ++expected;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();
    EXPECT_TRUE(inOrder);
    EXPECT_EQ(queue->SizeApprox(), 0u);
}

// ---- MpscQueue ----

TEST(MpscQueue, RoundsItsCapacityUpAndRefusesWhenFull) {
    MpscQueue<int> queue(3);
    EXPECT_EQ(queue.Capacity(), 4u);
    for (int i = 0; i < 4; ++i) {
        EXPECT_TRUE(queue.TryPush(int{i}));
    }
    EXPECT_FALSE(queue.TryPush(99));
    int out = -1;
    ASSERT_TRUE(queue.TryPop(out));
    EXPECT_EQ(out, 0);
    EXPECT_TRUE(queue.TryPush(4));
    std::vector<int> drained;
    EXPECT_EQ(queue.DrainInto([&](int &&v) { drained.push_back(v); }, 2), 2u);
    EXPECT_EQ(drained, (std::vector<int>{1, 2}));
    EXPECT_EQ(queue.DrainInto([&](int &&v) { drained.push_back(v); }, 100), 2u);
    EXPECT_EQ(drained, (std::vector<int>{1, 2, 3, 4}));
}

TEST(MpscQueue, NeverAllocatesAfterConstruction) {
    MpscQueue<Task> queue(16);
    int calls = 0;
    std::size_t allocations = 0;
    {
        AllocationScope scope;
        for (int i = 0; i < 100; ++i) {
            queue.TryPush(Task([&calls] { ++calls; }));
            Task out;
            if (queue.TryPop(out)) {
                out();
            }
        }
        allocations = scope.Count();
    }
    EXPECT_EQ(allocations, 0u);
    EXPECT_EQ(calls, 100);
}

TEST(MpscQueue, KeepsEachProducersOrderAndLosesNothingAcrossThreads) {
    constexpr int kProducers = 4;
    constexpr std::uint32_t kPerProducer = 50000;
    MpscQueue<std::uint64_t> queue(256);
    std::atomic<int> started{0};
    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&, p] {
            started.fetch_add(1);
            while (started.load() < kProducers) {
                std::this_thread::yield();
            }
            for (std::uint32_t i = 0; i < kPerProducer;) {
                const std::uint64_t value = (static_cast<std::uint64_t>(p) << 32) | i;
                if (queue.TryPush(std::uint64_t{value})) {
                    ++i;
                } else {
                    std::this_thread::yield();
                }
            }
        });
    }
    std::array<std::uint32_t, kProducers> next{};
    bool inOrder = true;
    std::uint64_t received = 0;
    while (received < static_cast<std::uint64_t>(kProducers) * kPerProducer) {
        std::uint64_t value = 0;
        if (queue.TryPop(value)) {
            const auto producer = static_cast<std::size_t>(value >> 32);
            const auto index = static_cast<std::uint32_t>(value);
            inOrder = inOrder && index == next[producer];
            next[producer] = index + 1;
            ++received;
        } else {
            std::this_thread::yield();
        }
    }
    for (std::thread &t : producers) {
        t.join();
    }
    EXPECT_TRUE(inOrder);
    for (std::uint32_t n : next) {
        EXPECT_EQ(n, kPerProducer);
    }
}
