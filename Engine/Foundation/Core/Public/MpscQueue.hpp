#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <utility>

#include "Assert.hpp"
#include "CacheLine.hpp"

// Many producers, one consumer (RunicDocs › Concurrency and names): any thread pushes, one thread
// drains. Bounded, with its capacity chosen at construction and allocated then, once; a push never
// allocates and never blocks, and a full queue refuses it. Dmitry Vyukov's bounded queue: each slot
// carries a sequence number that says whose turn it is, so producers claim slots with one
// compare-and-swap and the consumer needs no atomic read-modify-write at all.

namespace Runic::Core {

template <class T> class MpscQueue {
  public:
    // capacity is rounded up to a power of two.
    explicit MpscQueue(std::size_t capacity) : m_Mask(RoundUp(capacity) - 1), m_Slots(new Slot[m_Mask + 1]) {
        for (std::size_t i = 0; i <= m_Mask; ++i) {
            m_Slots[i].sequence.store(i, std::memory_order_relaxed);
        }
    }
    MpscQueue(const MpscQueue &) = delete;
    MpscQueue &operator=(const MpscQueue &) = delete;

    // Any thread. False when full: the value is left unmoved.
    bool TryPush(T &&value) {
        std::size_t position = m_Tail.load(std::memory_order_relaxed);
        for (;;) {
            Slot &slot = m_Slots[position & m_Mask];
            const std::size_t sequence = slot.sequence.load(std::memory_order_acquire);
            const auto difference = static_cast<std::ptrdiff_t>(sequence) - static_cast<std::ptrdiff_t>(position);
            if (difference == 0) {
                if (m_Tail.compare_exchange_weak(position, position + 1, std::memory_order_relaxed)) {
                    slot.value = std::move(value);
                    slot.sequence.store(position + 1, std::memory_order_release);
                    return true;
                }
            } else if (difference < 0) {
                return false; // the consumer has not freed this slot yet: full
            } else {
                position = m_Tail.load(std::memory_order_relaxed);
            }
        }
    }

    // The consumer thread only. False when empty, or when the next slot's producer has claimed it
    // but not finished writing (it is seen at the next pop).
    bool TryPop(T &out) {
        Slot &slot = m_Slots[m_Head & m_Mask];
        const std::size_t sequence = slot.sequence.load(std::memory_order_acquire);
        if (sequence != m_Head + 1) {
            return false;
        }
        out = std::move(slot.value);
        slot.value = T{};
        slot.sequence.store(m_Head + m_Mask + 1, std::memory_order_release);
        ++m_Head;
        return true;
    }

    // The consumer thread only: pops at most `limit` values into sink(T&&), in the order their
    // pushes claimed slots. Returns how many it popped.
    template <class Sink> std::size_t DrainInto(Sink &&sink, std::size_t limit) {
        std::size_t drained = 0;
        T value;
        while (drained < limit && TryPop(value)) {
            sink(std::move(value));
            ++drained;
        }
        return drained;
    }

    std::size_t Capacity() const noexcept { return m_Mask + 1; }

  private:
    struct alignas(kCacheLineBytes) Slot {
        std::atomic<std::size_t> sequence{0};
        T value{};
    };

    static std::size_t RoundUp(std::size_t capacity) {
        RUNIC_ASSERT_MSG(capacity > 0, "an MpscQueue holds at least one element");
        std::size_t rounded = 1;
        while (rounded < capacity) {
            rounded <<= 1;
        }
        return rounded;
    }

    const std::size_t m_Mask;
    std::unique_ptr<Slot[]> m_Slots;
    alignas(kCacheLineBytes) std::atomic<std::size_t> m_Tail{0};
    alignas(kCacheLineBytes) std::size_t m_Head = 0;
};

} // namespace Runic::Core
