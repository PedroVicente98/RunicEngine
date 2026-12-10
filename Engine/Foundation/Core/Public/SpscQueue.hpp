#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <utility>

#include "CacheLine.hpp"

// The queue of one flow between two fixed threads (RunicDocs › Concurrency and names): one producer
// thread pushes, one consumer thread pops, and neither ever waits. The elements live inside the
// object, so the queue never allocates; a full queue refuses a push and the producer decides what
// a drop means (count it, retry next frame). Lock-free: one acquire load and one release store per
// operation.

namespace Runic::Core {

template <class T, std::size_t Capacity> class SpscQueue {
    static_assert(Capacity > 0, "an SpscQueue holds at least one element");

  public:
    SpscQueue() = default;
    SpscQueue(const SpscQueue &) = delete;
    SpscQueue &operator=(const SpscQueue &) = delete;

    // Producer thread only. False when full: the value is left unmoved.
    bool TryPush(T &&value) {
        const std::size_t tail = m_Tail.load(std::memory_order_relaxed);
        if (tail - m_HeadCache == Capacity) {
            m_HeadCache = m_Head.load(std::memory_order_acquire);
            if (tail - m_HeadCache == Capacity) {
                return false;
            }
        }
        m_Slots[tail % Capacity] = std::move(value);
        m_Tail.store(tail + 1, std::memory_order_release);
        return true;
    }
    bool TryPush(const T &value) {
        T copy = value;
        return TryPush(std::move(copy));
    }

    // Consumer thread only. False when empty.
    bool TryPop(T &out) {
        const std::size_t head = m_Head.load(std::memory_order_relaxed);
        if (head == m_TailCache) {
            m_TailCache = m_Tail.load(std::memory_order_acquire);
            if (head == m_TailCache) {
                return false;
            }
        }
        out = std::move(m_Slots[head % Capacity]);
        m_Head.store(head + 1, std::memory_order_release);
        return true;
    }

    // Consumer thread only: pops everything queued when it starts, in order, into sink(T&&).
    // Returns how many it popped.
    template <class Sink> std::size_t DrainInto(Sink &&sink) {
        std::size_t drained = 0;
        T value;
        while (TryPop(value)) {
            sink(std::move(value));
            ++drained;
        }
        return drained;
    }

    // Either thread; exact only when the other thread is idle.
    std::size_t SizeApprox() const noexcept {
        return m_Tail.load(std::memory_order_acquire) - m_Head.load(std::memory_order_acquire);
    }
    static constexpr std::size_t CapacityValue() noexcept { return Capacity; }

  private:
    // The consumer's end and the producer's end sit on separate cache lines, each with the copy of
    // the other's index it last read.
    alignas(kCacheLineBytes) std::atomic<std::size_t> m_Head{0};
    std::size_t m_TailCache = 0;
    alignas(kCacheLineBytes) std::atomic<std::size_t> m_Tail{0};
    std::size_t m_HeadCache = 0;
    alignas(kCacheLineBytes) std::array<T, Capacity> m_Slots{};
};

} // namespace Runic::Core
