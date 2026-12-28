/**************************************************************************/
/*  test_rid.cpp                                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), tests/core/templates/test_rid.cpp; rewritten in Runic types.

#include "CacheLine.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>
#include <type_traits>
#include <unordered_set>
#include <vector>

#if defined(__SANITIZE_THREAD__)
#define RUNIC_RID_TEST_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define RUNIC_RID_TEST_TSAN 1
#endif
#endif
#ifdef RUNIC_RID_TEST_TSAN
#include <sanitizer/tsan_interface.h>
#endif

using namespace Runic::Core;

TEST(Rid, DefaultConstructor) {
    Rid rid;

    EXPECT_EQ(rid.GetId(), 0u);
}

TEST(Rid, FactoryMethod) {
    Rid rid = Rid::FromUint64(1);

    EXPECT_EQ(rid.GetId(), 1u);
}

TEST(Rid, Operators) {
    Rid rid = Rid::FromUint64(1);

    Rid ridZero = Rid::FromUint64(0);
    Rid ridOne = Rid::FromUint64(1);
    Rid ridTwo = Rid::FromUint64(2);

    EXPECT_FALSE(rid == ridZero);
    EXPECT_TRUE(rid == ridOne);
    EXPECT_FALSE(rid == ridTwo);

    EXPECT_FALSE(rid < ridZero);
    EXPECT_FALSE(rid < ridOne);
    EXPECT_TRUE(rid < ridTwo);

    EXPECT_FALSE(rid <= ridZero);
    EXPECT_TRUE(rid <= ridOne);
    EXPECT_TRUE(rid <= ridTwo);

    EXPECT_TRUE(rid > ridZero);
    EXPECT_FALSE(rid > ridOne);
    EXPECT_FALSE(rid > ridTwo);

    EXPECT_TRUE(rid >= ridZero);
    EXPECT_TRUE(rid >= ridOne);
    EXPECT_FALSE(rid >= ridTwo);

    EXPECT_TRUE(rid != ridZero);
    EXPECT_FALSE(rid != ridOne);
    EXPECT_TRUE(rid != ridTwo);
}

TEST(Rid, IsValidAndIsNull) {
    Rid ridZero = Rid::FromUint64(0);
    Rid ridOne = Rid::FromUint64(1);

    EXPECT_FALSE(ridZero.IsValid());
    EXPECT_TRUE(ridZero.IsNull());

    EXPECT_TRUE(ridOne.IsValid());
    EXPECT_FALSE(ridOne.IsNull());
}

TEST(Rid, GetLocalIndex) {
    EXPECT_EQ(Rid::FromUint64(1).GetLocalIndex(), 1u);
    EXPECT_EQ(Rid::FromUint64(4'294'967'295).GetLocalIndex(), 4'294'967'295u);
    EXPECT_EQ(Rid::FromUint64(4'294'967'297).GetLocalIndex(), 1u);
}

// RunicDocs' typed handles: a kind never converts into another implicitly; every kind is a Rid where Godot takes any
// id.
namespace {
using FirstKindId = TypedRid<struct FirstKindTag>;
using SecondKindId = TypedRid<struct SecondKindTag>;
} // namespace
static_assert(!std::is_convertible_v<FirstKindId, SecondKindId>);
static_assert(!std::is_convertible_v<Rid, FirstKindId>);
static_assert(std::is_constructible_v<FirstKindId, Rid>);
static_assert(std::is_convertible_v<FirstKindId, Rid>);
static_assert(sizeof(FirstKindId) == sizeof(Rid));

TEST(TypedRid, WrapsARid) {
    RidOwner<int> owner;
    const FirstKindId id(owner.MakeRid(5));
    EXPECT_TRUE(id.IsValid());
    EXPECT_TRUE(static_cast<bool>(id));
    EXPECT_FALSE(FirstKindId().IsValid());
    EXPECT_EQ(*owner.GetOrNull(id), 5);
    EXPECT_EQ(id.Hash(), id.GetRid().Hash());
    std::unordered_set<FirstKindId> set{id};
    EXPECT_EQ(set.count(id), 1u);
    owner.Free(id);
    EXPECT_EQ(owner.GetOrNull(id), nullptr);
}

// Runic's own cases: what the device relies on (ids differ across pools, a freed id stops resolving, elements never
// move, counts and owned lists, leaked values are destroyed with the pool).
namespace {

struct Counted {
    static inline int s_Alive = 0;
    int value = 0;
    Counted() { s_Alive++; }
    explicit Counted(int v) : value(v) { s_Alive++; }
    Counted(const Counted &other) : value(other.value) { s_Alive++; }
    ~Counted() { s_Alive--; }
};

} // namespace

TEST(RidOwner, MakeGetFreeAndValidators) {
    RidOwner<int> owner;
    RidOwner<int> other;
    const Rid a = owner.MakeRid(10);
    const Rid b = owner.MakeRid(20);
    const Rid c = other.MakeRid(30);
    ASSERT_TRUE(a.IsValid() && b.IsValid() && c.IsValid());
    EXPECT_NE(a, b);
    EXPECT_NE(a, c);
    EXPECT_EQ(*owner.GetOrNull(a), 10);
    EXPECT_EQ(*owner.GetOrNull(b), 20);
    EXPECT_TRUE(owner.Owns(a));
    EXPECT_FALSE(owner.Owns(c)); // same index, another pool's validator
    EXPECT_EQ(owner.GetOrNull(c), nullptr);
    EXPECT_EQ(owner.GetOrNull(Rid()), nullptr);
    EXPECT_EQ(owner.GetRidCount(), 2u);

    owner.Free(a);
    EXPECT_EQ(owner.GetOrNull(a), nullptr);
    EXPECT_FALSE(owner.Owns(a));
    EXPECT_EQ(owner.GetRidCount(), 1u);

    // The freed index comes back with a new validator: the old id does not resolve to the new value.
    const Rid d = owner.MakeRid(40);
    EXPECT_EQ(d.GetLocalIndex(), a.GetLocalIndex());
    EXPECT_NE(d, a);
    EXPECT_EQ(owner.GetOrNull(a), nullptr);
    EXPECT_EQ(*owner.GetOrNull(d), 40);

    const std::vector<Rid> owned = owner.GetOwnedList();
    EXPECT_EQ(owned.size(), 2u);
    std::vector<Rid> buffer(owner.GetRidCount());
    owner.FillOwnedBuffer(buffer.data());
    EXPECT_EQ(buffer, owned);

    owner.Free(b);
    owner.Free(d);
    other.Free(c);
}

TEST(RidOwner, AllocateThenInitialize) {
    RidOwner<int> owner;
    const Rid rid = owner.AllocateRid();
    // An allocated id resolves only once initialized.
    EXPECT_EQ(owner.GetOrNull(rid), nullptr);
    owner.InitializeRid(rid, 7);
    ASSERT_NE(owner.GetOrNull(rid), nullptr);
    EXPECT_EQ(*owner.GetOrNull(rid), 7);
    owner.Free(rid);
}

TEST(RidOwner, ElementsNeverMoveAcrossChunks) {
    // One element per chunk: every allocation grows the chunk table, and earlier pointers stay valid.
    RidOwner<std::uint64_t> owner(sizeof(std::uint64_t));
    std::vector<Rid> rids;
    std::vector<std::uint64_t *> pointers;
    for (std::uint64_t i = 0; i < 100; i++) {
        rids.push_back(owner.MakeRid(i));
        pointers.push_back(owner.GetOrNull(rids.back()));
    }
    for (std::uint64_t i = 0; i < 100; i++) {
        EXPECT_EQ(owner.GetOrNull(rids[i]), pointers[i]);
        EXPECT_EQ(*pointers[i], i);
    }
    for (const Rid &rid : rids) {
        owner.Free(rid);
    }
    EXPECT_EQ(owner.GetRidCount(), 0u);
}

TEST(RidOwner, DestructorDestroysLeakedValues) {
    Counted::s_Alive = 0;
    {
        RidOwner<Counted> owner;
        owner.SetDescription("engine:test_counted");
        (void)owner.MakeRid(Counted(1));
        (void)owner.MakeRid();
        (void)owner.AllocateRid(); // allocated, never initialized: not destroyed
        EXPECT_EQ(Counted::s_Alive, 2);
    }
    EXPECT_EQ(Counted::s_Alive, 0);
}

TEST(RidPtrOwner, HoldsAndReplacesPointers) {
    int first = 1;
    int second = 2;
    RidPtrOwner<int> owner;
    const Rid rid = owner.MakeRid(&first);
    EXPECT_EQ(owner.GetOrNull(rid), &first);
    owner.Replace(rid, &second);
    EXPECT_EQ(owner.GetOrNull(rid), &second);
    EXPECT_TRUE(owner.Owns(rid));
    owner.Free(rid);
    EXPECT_EQ(owner.GetOrNull(rid), nullptr);
}

// This case would let sanitizers realize data races.
// Additionally, on purely weakly ordered architectures, it would detect synchronization issues
// if RidAlloc failed to impose proper memory ordering and the test's threads are distributed
// among multiple L1 caches.
namespace {

struct DataHolder {
    char data[kCacheLineBytes];
};

struct RidOwnerTester {
    std::uint32_t threadCount = 0;
    RidOwner<DataHolder, true> ridOwner;
    std::vector<std::thread> threads;
    std::atomic<std::uint32_t> nextThreadIdx{0};
    std::vector<std::atomic<std::uint64_t>> rids;
    std::atomic<std::uint32_t> sync[2] = {};
    std::atomic<std::uint32_t> correct{0};

    // A barrier that doesn't introduce memory ordering constraints, only compiler ones.
    // The idea is not to cause any sync traffic that would make the code we want to test
    // seem correct as a side effect.
    void Lockstep(std::uint32_t step) {
        const std::uint32_t bufIdx = step % 2;
        const std::uint32_t target = (step / 2 + 1) * threadCount;
        sync[bufIdx].fetch_add(1, std::memory_order_relaxed);
        do {
            std::this_thread::yield();
        } while (sync[bufIdx].load(std::memory_order_relaxed) != target);
    }

    static std::uint32_t ProcessorCount() {
        const unsigned count = std::thread::hardware_concurrency();
        return count == 0 ? 1 : count;
    }

    explicit RidOwnerTester(bool chunkForAll, bool chunksPreallocated)
        : threadCount(ProcessorCount()), ridOwner(sizeof(DataHolder) * (chunkForAll ? ProcessorCount() : 1)),
          rids(ProcessorCount()) {
        if (chunksPreallocated) {
            std::vector<Rid> preallocRids;
            for (std::uint32_t i = 0; i < (chunkForAll ? 1 : threadCount); i++) {
                preallocRids.push_back(ridOwner.MakeRid());
            }
            for (const Rid &rid : preallocRids) {
                ridOwner.Free(rid);
            }
        }
    }

    ~RidOwnerTester() {
        for (std::uint32_t i = 0; i < threadCount; i++) {
            ridOwner.Free(Rid::FromUint64(rids[i].load(std::memory_order_relaxed)));
        }
    }

    static char ComputeThreadUniqueByte(std::uint32_t idx) {
        return static_cast<char>((idx & 0xff) ^ (0b11111110 << (idx % 8)));
    }

    void Test() {
        for (std::uint32_t i = 0; i < threadCount; i++) {
            threads.emplace_back([this] {
                // 1. Each thread gets a zero-based index.
                const std::uint32_t selfThIdx = nextThreadIdx.fetch_add(1, std::memory_order_acq_rel);

                Lockstep(0);

                // 2. Each thread makes a RID holding unique data.
                DataHolder initialData;
                std::memset(&initialData, ComputeThreadUniqueByte(selfThIdx), kCacheLineBytes);
                const Rid myRid = ridOwner.MakeRid(initialData);
                rids[selfThIdx].store(myRid.GetId(), std::memory_order_relaxed);

                Lockstep(1);

                // 3. Each thread verifies all the others.
                std::uint32_t localCorrect = 0;
                for (std::uint32_t thIdx = 0; thIdx < threadCount; thIdx++) {
                    if (thIdx == selfThIdx) {
                        continue;
                    }
                    const char expectedUniqueByte = ComputeThreadUniqueByte(thIdx);
                    const Rid rid = Rid::FromUint64(rids[thIdx].load(std::memory_order_relaxed));
                    DataHolder *data = ridOwner.GetOrNull(rid);
#ifdef RUNIC_RID_TEST_TSAN
                    __tsan_acquire(data); // We know not a race in practice.
#endif
                    bool ok = true;
                    for (std::uint32_t j = 0; j < kCacheLineBytes; j++) {
                        if (data->data[j] != expectedUniqueByte) {
                            ok = false;
                            break;
                        }
                    }
                    if (ok) {
                        localCorrect++;
                    }
#ifdef RUNIC_RID_TEST_TSAN
                    __tsan_release(data);
#endif
                }

                Lockstep(2);

                correct.fetch_add(localCorrect, std::memory_order_acq_rel);
            });
        }

        for (std::thread &thread : threads) {
            thread.join();
        }

        EXPECT_EQ(correct.load(), threadCount * (threadCount - 1));
    }
};

} // namespace

TEST(RidOwner, ThreadSafetyAllItemsInOneChunkPreallocated) {
    RidOwnerTester tester(true, true);
    tester.Test();
}
TEST(RidOwner, ThreadSafetyAllItemsInOneChunkNotPreallocated) {
    RidOwnerTester tester(true, false);
    tester.Test();
}
TEST(RidOwner, ThreadSafetyOneItemPerChunkPreallocated) {
    RidOwnerTester tester(false, true);
    tester.Test();
}
TEST(RidOwner, ThreadSafetyOneItemPerChunkNotPreallocated) {
    RidOwnerTester tester(false, false);
    tester.Test();
}
