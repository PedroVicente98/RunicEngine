#pragma once
/**************************************************************************/
/*  paged_allocator.h                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/templates/paged_allocator.h; rewritten in Runic types.

// Godot's PagedAllocator: a pool of T in pages that never move, with a stack of free slots. Allocate constructs a T in
// a free slot (adding a page when none is left) and Free destroys it and returns the slot; nothing is given back to the
// system until Reset or the destructor. kThreadSafe guards both with a SpinLock. The page size is rounded up to a
// power of two.

#include "Log.hpp"
#include "SpinLock.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <type_traits>
#include <typeinfo>
#include <utility>

namespace Runic::Core {

// Godot's DEFAULT_PAGE_SIZE: elements per page.
inline constexpr std::uint32_t kPagedAllocatorDefaultPageSize = 4096;

namespace Detail {

// Godot's Math::get_shift_from_power_of_2 (core/math/math_funcs_binary.h): the bit of a power of two; -1 otherwise.
constexpr std::int32_t GetShiftFromPowerOf2(std::uint64_t bits) {
    for (std::uint64_t i = 0; i < (std::uint64_t)64; i++) {
        if (bits == (std::uint64_t)((std::uint64_t)1 << i)) {
            return static_cast<std::int32_t>(i);
        }
    }

    return -1;
}

constexpr std::int32_t GetShiftFromPowerOf2(std::uint32_t bits) {
    for (std::uint32_t i = 0; i < (std::uint32_t)32; i++) {
        if (bits == (std::uint32_t)((std::uint32_t)1 << i)) {
            return static_cast<std::int32_t>(i);
        }
    }

    return -1;
}

// Godot's Math::nearest_power_of_2_templated: the smallest power of two not below the number.
template <typename T> constexpr T NearestPowerOf2Templated(T number) {
    --number;

    // The number of operations on x is the base two logarithm
    // of the number of bits in the type. Add three to account
    // for sizeof(T) being in bytes.
    constexpr std::size_t kShiftSteps = GetShiftFromPowerOf2((std::uint64_t)sizeof(T)) + 3;

    // If the compiler is smart, it unrolls this loop.
    // If it's dumb, this is a bit slow.
    for (std::size_t i = 0; i < kShiftSteps; i++) {
        number |= number >> (1 << i);
    }

    return ++number;
}

} // namespace Detail

template <typename T, bool kThreadSafe = false, std::uint32_t kDefaultPageSize = kPagedAllocatorDefaultPageSize>
class PagedAllocator {
    T **m_PagePool = nullptr;
    T ***m_AvailablePool = nullptr;
    std::uint32_t m_PagesAllocated = 0;
    std::uint32_t m_AllocsAvailable = 0;

    std::uint32_t m_PageShift = 0;
    std::uint32_t m_PageMask = 0;
    std::uint32_t m_PageSize = 0;
    SpinLock m_SpinLock;

  public:
    template <typename... Args> T *Allocate(Args &&...args) {
        if constexpr (kThreadSafe) {
            m_SpinLock.Lock();
        }
        if (m_AllocsAvailable == 0) [[unlikely]] {
            const std::uint32_t pagesUsed = m_PagesAllocated;

            m_PagesAllocated++;
            m_PagePool = static_cast<T **>(std::realloc(m_PagePool, sizeof(T *) * m_PagesAllocated));
            m_AvailablePool = static_cast<T ***>(std::realloc(m_AvailablePool, sizeof(T **) * m_PagesAllocated));

            m_PagePool[pagesUsed] = static_cast<T *>(std::malloc(sizeof(T) * m_PageSize));
            m_AvailablePool[pagesUsed] = static_cast<T **>(std::malloc(sizeof(T *) * m_PageSize));

            for (std::uint32_t i = 0; i < m_PageSize; i++) {
                m_AvailablePool[0][i] = &m_PagePool[pagesUsed][i];
            }
            m_AllocsAvailable += m_PageSize;
        }

        m_AllocsAvailable--;
        T *allocation = m_AvailablePool[m_AllocsAvailable >> m_PageShift][m_AllocsAvailable & m_PageMask];
        if constexpr (kThreadSafe) {
            m_SpinLock.Unlock();
        }
        ::new (allocation) T(std::forward<Args>(args)...);
        return allocation;
    }

    void Free(T *memory) {
        if constexpr (kThreadSafe) {
            m_SpinLock.Lock();
        }
        memory->~T();
        m_AvailablePool[m_AllocsAvailable >> m_PageShift][m_AllocsAvailable & m_PageMask] = memory;
        m_AllocsAvailable++;
        if constexpr (kThreadSafe) {
            m_SpinLock.Unlock();
        }
    }

    template <typename... Args> T *NewAllocation(Args &&...args) { return Allocate(std::forward<Args>(args)...); }
    void DeleteAllocation(T *memory) { Free(memory); }

  private:
    void ResetInternal(bool allowUnfreed) {
        if (!allowUnfreed || !std::is_trivially_destructible_v<T>) {
            if (m_AllocsAvailable < m_PagesAllocated * m_PageSize) [[unlikely]] {
                RUNIC_LOG_ERROR("RUNIC: paged allocator: Condition \"m_AllocsAvailable < m_PagesAllocated * "
                                "m_PageSize\" is true. (at Reset)");
                return;
            }
        }
        if (m_PagesAllocated) {
            for (std::uint32_t i = 0; i < m_PagesAllocated; i++) {
                std::free(m_PagePool[i]);
                std::free(m_AvailablePool[i]);
            }
            std::free(m_PagePool);
            std::free(m_AvailablePool);
            m_PagePool = nullptr;
            m_AvailablePool = nullptr;
            m_PagesAllocated = 0;
            m_AllocsAvailable = 0;
        }
    }

  public:
    void Reset(bool allowUnfreed = false) {
        if constexpr (kThreadSafe) {
            m_SpinLock.Lock();
        }
        ResetInternal(allowUnfreed);
        if constexpr (kThreadSafe) {
            m_SpinLock.Unlock();
        }
    }

    bool IsConfigured() const {
        if constexpr (kThreadSafe) {
            m_SpinLock.Lock();
        }
        const bool result = m_PageSize > 0;
        if constexpr (kThreadSafe) {
            m_SpinLock.Unlock();
        }
        return result;
    }

    void Configure(std::uint32_t pageSize) {
        if constexpr (kThreadSafe) {
            m_SpinLock.Lock();
        }
        // Godot's ERR_FAIL_COND returns here with the spin lock still held (kept as Godot writes it).
        if (m_PagePool != nullptr) [[unlikely]] { // Safety check.
            RUNIC_LOG_ERROR("RUNIC: paged allocator: Condition \"m_PagePool != nullptr\" is true. (at Configure)");
            return;
        }
        if (pageSize == 0) [[unlikely]] {
            RUNIC_LOG_ERROR("RUNIC: paged allocator: Condition \"pageSize == 0\" is true. (at Configure)");
            return;
        }
        m_PageSize = Detail::NearestPowerOf2Templated(pageSize);
        m_PageMask = m_PageSize - 1;
        m_PageShift = static_cast<std::uint32_t>(Detail::GetShiftFromPowerOf2(m_PageSize));
        if constexpr (kThreadSafe) {
            m_SpinLock.Unlock();
        }
    }

    // Power of 2 recommended because of alignment with OS page sizes.
    // Even if element is bigger, it's still a multiple and gets rounded to amount of pages.
    explicit PagedAllocator(std::uint32_t pageSize = kDefaultPageSize) { Configure(pageSize); }

    PagedAllocator(const PagedAllocator &) = delete;
    PagedAllocator &operator=(const PagedAllocator &) = delete;

    ~PagedAllocator() {
        if constexpr (kThreadSafe) {
            m_SpinLock.Lock();
        }
        const bool leaked = m_AllocsAvailable < m_PagesAllocated * m_PageSize;
        if (leaked) {
            // Godot reports this when its leak reporting is on, which is its default.
            RUNIC_LOG_ERROR("RUNIC: paged allocator: Pages in use exist at exit in PagedAllocator: {}",
                            typeid(T).name());
        } else {
            ResetInternal(false);
        }
        if constexpr (kThreadSafe) {
            m_SpinLock.Unlock();
        }
    }
};

} // namespace Runic::Core
