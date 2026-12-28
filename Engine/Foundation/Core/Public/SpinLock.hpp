#pragma once
/**************************************************************************/
/*  spin_lock.h                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/os/spin_lock.h; rewritten in Runic types.

// Godot's SpinLock: a lock for very short critical sections, which waits by spinning (with the CPU's pause hint)
// instead of sleeping. It fills a cache line, so locks side by side in an array do not share one. Apple platforms use
// the system's unfair lock, as Godot does.

#include "CacheLine.hpp"

#if defined(__APPLE__)
#include <os/lock.h>
#else
#include <atomic>
#endif

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace Runic::Core {

#if defined(__APPLE__)

class SpinLock {
    union {
        mutable os_unfair_lock m_Lock = OS_UNFAIR_LOCK_INIT;
        char m_Aligner[kCacheLineBytes];
    };

  public:
    void Lock() const { os_unfair_lock_lock(&m_Lock); }
    void Unlock() const { os_unfair_lock_unlock(&m_Lock); }
};

#else // __APPLE__

// Godot's _cpu_pause: tells the CPU the thread is spinning.
inline void CpuPause() {
#if defined(_MSC_VER)
    // ----- MSVC.
#if defined(_M_ARM) || defined(_M_ARM64)  // ARM.
    __yield();
#elif defined(_M_IX86) || defined(_M_X64) // x86.
    _mm_pause();
#endif
#elif defined(__GNUC__) || defined(__clang__)
    // ----- GCC/Clang.
#if defined(__i386__) || defined(__x86_64__)   // x86.
    __builtin_ia32_pause();
#elif defined(__arm__) || defined(__aarch64__) // ARM.
    asm volatile("yield");
#elif defined(__powerpc__)                     // PowerPC.
    asm volatile("or 27,27,27");
#elif defined(__riscv)                         // RISC-V.
    asm volatile(".insn i 0x0F, 0, x0, x0, 0x010");
#endif
#endif
}

static_assert(std::atomic_bool::is_always_lock_free);

class SpinLock {
    union {
        mutable std::atomic<bool> m_Locked = false;
        char m_Aligner[kCacheLineBytes];
    };

  public:
    void Lock() const {
        while (true) {
            bool expected = false;
            if (m_Locked.compare_exchange_weak(expected, true, std::memory_order_acquire, std::memory_order_relaxed)) {
                break;
            }
            do {
                CpuPause();
            } while (m_Locked.load(std::memory_order_relaxed));
        }
    }

    void Unlock() const { m_Locked.store(false, std::memory_order_release); }
};

#endif // __APPLE__

} // namespace Runic::Core
