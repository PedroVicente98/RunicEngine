// Acceptance tests for Godot's PagedAllocator, SpinLock and MurmurHash3 helpers in Core (REN-6, Phase B). Godot has no
// tests of its own for them; the hash values are the ones Godot's hashfuncs.h gives for the same input.

#include "CacheLine.hpp"
#include "HashFunctions.hpp"
#include "PagedAllocator.hpp"
#include "SpinLock.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using Runic::Core::PagedAllocator;
using Runic::Core::SpinLock;

struct Counted {
    // Atomic: Godot's allocator constructs and destroys outside its lock, so threads count at the same time.
    static inline std::atomic<int> s_Alive = 0;

    std::string name;
    int value = 0;

    Counted(std::string n, int v) : name(std::move(n)), value(v) { s_Alive++; }
    ~Counted() { s_Alive--; }
};

TEST(HashFunctions, GiveGodotsValues) {
    EXPECT_EQ(Runic::Core::HashMurmur3One32(1), 1446504008u);
    EXPECT_EQ(Runic::Core::HashFmix32(Runic::Core::HashMurmur3One64(0x123456789abcULL)), 1718714880u);
    // The 64-bit hash is the low half, then the high half.
    EXPECT_EQ(Runic::Core::HashMurmur3One64(0x0000000500000007ULL),
              Runic::Core::HashMurmur3One32(5, Runic::Core::HashMurmur3One32(7)));
    static_assert(Runic::Core::HashMurmur3One32(0) != Runic::Core::kHashMurmur3Seed);
}

TEST(PagedAllocator, ConstructsDestroysAndReusesSlots) {
    {
        PagedAllocator<Counted> allocator;
        Counted *a = allocator.Allocate("engine:test_a", 1);
        Counted *b = allocator.Allocate("engine:test_b", 2);
        EXPECT_NE(a, b);
        EXPECT_EQ(Counted::s_Alive, 2);
        EXPECT_EQ(a->name, "engine:test_a");
        EXPECT_EQ(b->value, 2);

        allocator.Free(b);
        EXPECT_EQ(Counted::s_Alive, 1);
        // The slot freed last is the one given next.
        Counted *c = allocator.Allocate("engine:test_c", 3);
        EXPECT_EQ(c, b);
        EXPECT_EQ(c->value, 3);

        allocator.Free(a);
        allocator.Free(c);
        EXPECT_EQ(Counted::s_Alive, 0);
        EXPECT_TRUE(allocator.IsConfigured());
    }
    EXPECT_EQ(Counted::s_Alive, 0);
}

TEST(PagedAllocator, RoundsThePageToAPowerOfTwoAndAddsPages) {
    // A page of 3 becomes a page of 4: the first four elements share one page, side by side.
    PagedAllocator<std::uint64_t> allocator(3);
    std::vector<std::uint64_t *> elements;
    for (std::uint64_t i = 0; i < 4; i++) {
        elements.push_back(allocator.Allocate(i));
    }
    std::set<std::uint64_t *> sorted(elements.begin(), elements.end());
    EXPECT_EQ(sorted.size(), 4u);
    EXPECT_EQ(*sorted.rbegin() - *sorted.begin(), 3);

    // The fifth needs a new page; everything stays where it is.
    elements.push_back(allocator.Allocate(std::uint64_t{4}));
    for (std::uint64_t i = 0; i < elements.size(); i++) {
        EXPECT_EQ(*elements[i], i);
    }

    for (std::uint64_t *element : elements) {
        allocator.Free(element);
    }
    allocator.Reset();
    // After a reset, the allocator gives elements again.
    std::uint64_t *again = allocator.Allocate(std::uint64_t{9});
    EXPECT_EQ(*again, 9u);
    allocator.Free(again);
}

TEST(PagedAllocator, ThreadSafeAllocatorServesManyThreads) {
    constexpr int kThreads = 8;
    constexpr int kPerThread = 2000;
    PagedAllocator<Counted, true, 64> allocator;
    std::vector<std::thread> threads;
    std::vector<std::vector<Counted *>> results(kThreads);
    for (int t = 0; t < kThreads; t++) {
        threads.emplace_back([&allocator, &results, t] {
            for (int i = 0; i < kPerThread; i++) {
                results[t].push_back(allocator.Allocate("engine:test_item", t * kPerThread + i));
                if (i % 3 == 0) {
                    allocator.Free(results[t].back());
                    results[t].pop_back();
                }
            }
        });
    }
    for (std::thread &thread : threads) {
        thread.join();
    }

    std::set<Counted *> unique;
    std::size_t total = 0;
    for (const std::vector<Counted *> &list : results) {
        for (Counted *element : list) {
            unique.insert(element);
            total++;
        }
    }
    EXPECT_EQ(unique.size(), total);
    EXPECT_EQ(Counted::s_Alive, static_cast<int>(total));
    for (std::vector<Counted *> &list : results) {
        for (Counted *element : list) {
            allocator.Free(element);
        }
    }
    EXPECT_EQ(Counted::s_Alive, 0);
}

TEST(SpinLock, GuardsACounterAndFillsACacheLine) {
#if !defined(__APPLE__)
    static_assert(sizeof(SpinLock) == Runic::Core::kCacheLineBytes);
#endif
    constexpr int kThreads = 8;
    constexpr int kIncrements = 20000;
    SpinLock lock;
    int counter = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; t++) {
        threads.emplace_back([&lock, &counter] {
            for (int i = 0; i < kIncrements; i++) {
                lock.Lock();
                counter++;
                lock.Unlock();
            }
        });
    }
    for (std::thread &thread : threads) {
        thread.join();
    }
    EXPECT_EQ(counter, kThreads * kIncrements);
}

} // namespace
