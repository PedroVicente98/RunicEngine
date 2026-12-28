#pragma once

/**************************************************************************/
/*  rid_owner.h                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/templates/rid_owner.h; rewritten in Runic types.

// Godot's RID_Owner: a pool of T in chunks that never move (a pointer to an element stays valid while it lives, as
// Godot's servers rely on), with a free list and a validator per element. RidAlloc is the pool; RidOwner holds values
// and RidPtrOwner pointers. kThreadSafe guards allocation and freeing with a mutex and lets other threads read
// (Godot's THREAD_SAFE).

#include "Log.hpp"
#include "Rid.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <new>
#include <typeinfo>
#include <vector>

// Godot's TSAN_ENABLED: ThreadSanitizer builds annotate the reads Godot knows are not races in practice.
#if defined(__SANITIZE_THREAD__)
#define RUNIC_RID_TSAN_ENABLED 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define RUNIC_RID_TSAN_ENABLED 1
#endif
#endif
#ifdef RUNIC_RID_TSAN_ENABLED
#include <sanitizer/tsan_interface.h>
#endif

namespace Runic::Core {

// Godot's SYNC_ACQUIRE and SYNC_RELEASE without WEAK_MEMORY_ORDER: compiler barriers are enough on the architectures
// the engine builds for.
#define RUNIC_RID_SYNC_ACQUIRE std::atomic_signal_fence(std::memory_order_acquire);
#define RUNIC_RID_SYNC_RELEASE std::atomic_signal_fence(std::memory_order_release);

// Godot's defaults: 64 KiB chunks and 262,144 elements at most in a thread-safe pool.
inline constexpr std::uint32_t kRidDefaultChunkByteSize = 65536;
inline constexpr std::uint32_t kRidDefaultMaximumElements = 262144;

class RidAllocBase {
    // One counter for every pool of the process, as Godot's base_id: validators differ across pools.
    static inline std::atomic<std::uint64_t> s_BaseId{1};

  protected:
    static Rid MakeFromId(std::uint64_t id) {
        Rid rid;
        rid.m_Id = id;
        return rid;
    }

    static Rid GenRid() { return MakeFromId(GenId()); }

    static std::uint64_t GenId() { return s_BaseId.fetch_add(1, std::memory_order_acq_rel) + 1; }

    // A free element's validator, and the bit that marks an allocated element not yet initialized.
    static constexpr std::uint32_t kInvalidValidator = 0xFFFFFFFF;
    static constexpr std::uint32_t kUninitializedBit = 0x80000000;
    static constexpr std::uint32_t kValidatorMask = 0x7FFFFFFF;
    // Validators run from 1 to this (Godot's 1 + id % 0x7FFFFFFE).
    static constexpr std::uint32_t kValidatorRange = 0x7FFFFFFE;

  public:
    virtual ~RidAllocBase() {}
};

template <typename T, bool kThreadSafe = false> class RidAlloc : public RidAllocBase {
    struct Chunk {
        T data;
        std::uint32_t validator;
    };
    Chunk **m_Chunks = nullptr;
    std::uint32_t **m_FreeListChunks = nullptr;

    std::uint32_t m_ElementsInChunk;
    std::uint32_t m_MaxAlloc = 0;
    std::uint32_t m_AllocCount = 0;
    std::uint32_t m_ChunkLimit = 0;

    const char *m_Description = nullptr;

    mutable std::mutex m_Mutex;

    Rid AllocateRidInternal() {
        if constexpr (kThreadSafe) {
            m_Mutex.lock();
        }

        if (m_AllocCount == m_MaxAlloc) {
            // allocate a new chunk
            const std::uint32_t chunkCount = m_AllocCount == 0 ? 0 : (m_MaxAlloc / m_ElementsInChunk);
            if (kThreadSafe && chunkCount == m_ChunkLimit) {
                m_Mutex.unlock();
                if (m_Description != nullptr) {
                    RUNIC_LOG_ERROR("RUNIC: rid: Element limit for RID of type '{}' reached.", m_Description);
                    return Rid();
                } else {
                    RUNIC_LOG_ERROR("RUNIC: rid: Element limit reached.");
                    return Rid();
                }
            }

            // grow chunks
            if constexpr (!kThreadSafe) {
                m_Chunks = static_cast<Chunk **>(std::realloc(m_Chunks, sizeof(Chunk *) * (chunkCount + 1)));
            }
            m_Chunks[chunkCount] =
                static_cast<Chunk *>(std::malloc(sizeof(Chunk) * m_ElementsInChunk)); // but don't initialize
            // grow free lists
            if constexpr (!kThreadSafe) {
                m_FreeListChunks = static_cast<std::uint32_t **>(
                    std::realloc(m_FreeListChunks, sizeof(std::uint32_t *) * (chunkCount + 1)));
            }
            m_FreeListChunks[chunkCount] =
                static_cast<std::uint32_t *>(std::malloc(sizeof(std::uint32_t) * m_ElementsInChunk));

            // initialize
            for (std::uint32_t i = 0; i < m_ElementsInChunk; i++) {
                // Don't initialize chunk.
                m_Chunks[chunkCount][i].validator = kInvalidValidator;
                m_FreeListChunks[chunkCount][i] = m_AllocCount + i;
            }

            if constexpr (kThreadSafe) {
                // Store atomically to avoid data race with the load in GetOrNull().
                std::atomic_ref<std::uint32_t>(m_MaxAlloc)
                    .store(m_MaxAlloc + m_ElementsInChunk, std::memory_order_relaxed);
            } else {
                m_MaxAlloc += m_ElementsInChunk;
            }
        }

        const std::uint32_t freeIndex =
            m_FreeListChunks[m_AllocCount / m_ElementsInChunk][m_AllocCount % m_ElementsInChunk];

        const std::uint32_t freeChunk = freeIndex / m_ElementsInChunk;
        const std::uint32_t freeElement = freeIndex % m_ElementsInChunk;

        const std::uint32_t validator = 1 + std::uint32_t(GenId() % kValidatorRange);
        std::uint64_t id = validator;
        id <<= kRidValidatorShift;
        id |= freeIndex;

        m_Chunks[freeChunk][freeElement].validator = validator;
        m_Chunks[freeChunk][freeElement].validator |= kUninitializedBit; // mark uninitialized bit

        m_AllocCount++;

        if constexpr (kThreadSafe) {
            m_Mutex.unlock();
        }

        return MakeFromId(id);
    }

  public:
    Rid MakeRid() {
        const Rid rid = AllocateRidInternal();
        InitializeRid(rid);
        return rid;
    }
    Rid MakeRid(const T &value) {
        const Rid rid = AllocateRidInternal();
        InitializeRid(rid, value);
        return rid;
    }

    // allocate but don't initialize, use InitializeRid afterwards
    Rid AllocateRid() { return AllocateRidInternal(); }

    T *GetOrNull(const Rid &rid, bool initialize = false) {
        if (rid == Rid()) {
            return nullptr;
        }

        if constexpr (kThreadSafe) {
            RUNIC_RID_SYNC_ACQUIRE;
        }

        const std::uint64_t id = rid.GetId();
        const std::uint32_t idx = std::uint32_t(id & kRidLocalIndexMask);
        std::uint32_t ma;
        if constexpr (kThreadSafe) { // Read atomically to avoid data race with the store in AllocateRidInternal().
            ma = std::atomic_ref<std::uint32_t>(m_MaxAlloc).load(std::memory_order_relaxed);
        } else {
            ma = m_MaxAlloc;
        }
        if (idx >= ma) [[unlikely]] {
            return nullptr;
        }

        const std::uint32_t idxChunk = idx / m_ElementsInChunk;
        const std::uint32_t idxElement = idx % m_ElementsInChunk;

        const std::uint32_t validator = std::uint32_t(id >> kRidValidatorShift);

        if constexpr (kThreadSafe) {
#ifdef RUNIC_RID_TSAN_ENABLED
            __tsan_acquire(&m_Chunks[idxChunk]);             // We know not a race in practice.
            __tsan_acquire(&m_Chunks[idxChunk][idxElement]); // We know not a race in practice.
#endif
        }

        Chunk &c = m_Chunks[idxChunk][idxElement];

        if constexpr (kThreadSafe) {
#ifdef RUNIC_RID_TSAN_ENABLED
            __tsan_release(&m_Chunks[idxChunk]);
            __tsan_release(&m_Chunks[idxChunk][idxElement]);
            __tsan_acquire(&c.validator); // We know not a race in practice.
#endif
        }

        if (initialize) [[unlikely]] {
            if (!(c.validator & kUninitializedBit)) [[unlikely]] {
                RUNIC_LOG_ERROR("RUNIC: rid: Initializing already initialized RID");
                return nullptr;
            }

            if ((c.validator & kValidatorMask) != validator) [[unlikely]] {
                RUNIC_LOG_ERROR("RUNIC: rid: Attempting to initialize the wrong RID");
                return nullptr;
            }

            c.validator &= kValidatorMask; // initialized

        } else if (c.validator != validator) [[unlikely]] {
            if ((c.validator & kUninitializedBit) && c.validator != kInvalidValidator) {
                RUNIC_LOG_ERROR("RUNIC: rid: Attempting to use an uninitialized RID");
                return nullptr;
            }
            return nullptr;
        }

        if constexpr (kThreadSafe) {
#ifdef RUNIC_RID_TSAN_ENABLED
            __tsan_release(&c.validator);
#endif
        }

        T *ptr = &c.data;

        return ptr;
    }
    void InitializeRid(Rid rid) {
        T *mem = GetOrNull(rid, true);
        if (mem == nullptr) {
            RUNIC_LOG_ERROR("RUNIC: rid: the RID to initialize is not this pool's");
            return;
        }

        if constexpr (kThreadSafe) {
#ifdef RUNIC_RID_TSAN_ENABLED
            __tsan_acquire(mem); // We know not a race in practice.
#endif
        }

        new (mem) T;

        if constexpr (kThreadSafe) {
#ifdef RUNIC_RID_TSAN_ENABLED
            __tsan_release(mem);
#endif
            RUNIC_RID_SYNC_RELEASE;
        }
    }

    void InitializeRid(Rid rid, const T &value) {
        T *mem = GetOrNull(rid, true);
        if (mem == nullptr) {
            RUNIC_LOG_ERROR("RUNIC: rid: the RID to initialize is not this pool's");
            return;
        }

        if constexpr (kThreadSafe) {
#ifdef RUNIC_RID_TSAN_ENABLED
            __tsan_acquire(mem); // We know not a race in practice.
#endif
        }

        new (mem) T(value);

        if constexpr (kThreadSafe) {
#ifdef RUNIC_RID_TSAN_ENABLED
            __tsan_release(mem);
#endif
            RUNIC_RID_SYNC_RELEASE;
        }
    }

    bool Owns(const Rid &rid) const {
        if constexpr (kThreadSafe) {
            m_Mutex.lock();
        }

        const std::uint64_t id = rid.GetId();
        const std::uint32_t idx = std::uint32_t(id & kRidLocalIndexMask);
        if (idx >= m_MaxAlloc) [[unlikely]] {
            if constexpr (kThreadSafe) {
                m_Mutex.unlock();
            }
            return false;
        }

        const std::uint32_t idxChunk = idx / m_ElementsInChunk;
        const std::uint32_t idxElement = idx % m_ElementsInChunk;

        const std::uint32_t validator = std::uint32_t(id >> kRidValidatorShift);

        const bool owned = (m_Chunks[idxChunk][idxElement].validator & kValidatorMask) == validator;

        if constexpr (kThreadSafe) {
            m_Mutex.unlock();
        }

        return owned;
    }

    void Free(const Rid &rid) {
        if constexpr (kThreadSafe) {
            m_Mutex.lock();
        }

        const std::uint64_t id = rid.GetId();
        const std::uint32_t idx = std::uint32_t(id & kRidLocalIndexMask);
        if (idx >= m_MaxAlloc) [[unlikely]] {
            if constexpr (kThreadSafe) {
                m_Mutex.unlock();
            }
            RUNIC_LOG_ERROR("RUNIC: rid: freeing an id this pool never gave");
            return;
        }

        const std::uint32_t idxChunk = idx / m_ElementsInChunk;
        const std::uint32_t idxElement = idx % m_ElementsInChunk;

        const std::uint32_t validator = std::uint32_t(id >> kRidValidatorShift);
        if (m_Chunks[idxChunk][idxElement].validator & kUninitializedBit) [[unlikely]] {
            if constexpr (kThreadSafe) {
                m_Mutex.unlock();
            }
            RUNIC_LOG_ERROR("RUNIC: rid: Attempted to free an uninitialized or invalid RID");
            return;
        } else if (m_Chunks[idxChunk][idxElement].validator != validator) [[unlikely]] {
            if constexpr (kThreadSafe) {
                m_Mutex.unlock();
            }
            RUNIC_LOG_ERROR("RUNIC: rid: freeing an id that is no longer valid");
            return;
        }

        m_Chunks[idxChunk][idxElement].data.~T();
        m_Chunks[idxChunk][idxElement].validator = kInvalidValidator; // go invalid

        m_AllocCount--;
        m_FreeListChunks[m_AllocCount / m_ElementsInChunk][m_AllocCount % m_ElementsInChunk] = idx;

        if constexpr (kThreadSafe) {
            m_Mutex.unlock();
        }
    }

    std::uint32_t GetRidCount() const { return m_AllocCount; }
    std::vector<Rid> GetOwnedList() const {
        std::vector<Rid> owned;
        if constexpr (kThreadSafe) {
            m_Mutex.lock();
        }
        for (std::size_t i = 0; i < m_MaxAlloc; i++) {
            const std::uint64_t validator = m_Chunks[i / m_ElementsInChunk][i % m_ElementsInChunk].validator;
            if (validator != kInvalidValidator) {
                owned.push_back(MakeFromId((validator << kRidValidatorShift) | i));
            }
        }
        if constexpr (kThreadSafe) {
            m_Mutex.unlock();
        }
        return owned;
    }

    // used for fast iteration in the elements or RIDs
    void FillOwnedBuffer(Rid *ridBuffer) const {
        if constexpr (kThreadSafe) {
            m_Mutex.lock();
        }
        std::uint32_t idx = 0;
        for (std::size_t i = 0; i < m_MaxAlloc; i++) {
            const std::uint64_t validator = m_Chunks[i / m_ElementsInChunk][i % m_ElementsInChunk].validator;
            if (validator != kInvalidValidator) {
                ridBuffer[idx] = MakeFromId((validator << kRidValidatorShift) | i);
                idx++;
            }
        }

        if constexpr (kThreadSafe) {
            m_Mutex.unlock();
        }
    }

    void SetDescription(const char *description) { m_Description = description; }

    explicit RidAlloc(std::uint32_t targetChunkByteSize = kRidDefaultChunkByteSize,
                      std::uint32_t maximumNumberOfElements = kRidDefaultMaximumElements) {
        m_ElementsInChunk = sizeof(T) > targetChunkByteSize ? 1 : (targetChunkByteSize / sizeof(T));
        if constexpr (kThreadSafe) {
            m_ChunkLimit = (maximumNumberOfElements / m_ElementsInChunk) + 1;
            m_Chunks = static_cast<Chunk **>(std::malloc(sizeof(Chunk *) * m_ChunkLimit));
            m_FreeListChunks = static_cast<std::uint32_t **>(std::malloc(sizeof(std::uint32_t *) * m_ChunkLimit));
            RUNIC_RID_SYNC_RELEASE;
        }
    }

    RidAlloc(const RidAlloc &) = delete;
    RidAlloc &operator=(const RidAlloc &) = delete;

    ~RidAlloc() override {
        if constexpr (kThreadSafe) {
            RUNIC_RID_SYNC_ACQUIRE;
        }

        if (m_AllocCount) {
            RUNIC_LOG_ERROR("RUNIC: rid: ERROR: {} RID allocations of type '{}' were leaked at exit.", m_AllocCount,
                            m_Description ? m_Description : typeid(T).name());

            for (std::size_t i = 0; i < m_MaxAlloc; i++) {
                const std::uint32_t validator = m_Chunks[i / m_ElementsInChunk][i % m_ElementsInChunk].validator;
                if (validator & kUninitializedBit) {
                    continue; // uninitialized
                }
                if (validator != kInvalidValidator) {
                    m_Chunks[i / m_ElementsInChunk][i % m_ElementsInChunk].data.~T();
                }
            }
        }

        const std::uint32_t chunkCount = m_MaxAlloc / m_ElementsInChunk;
        for (std::uint32_t i = 0; i < chunkCount; i++) {
            std::free(m_Chunks[i]);
            std::free(m_FreeListChunks[i]);
        }

        if (m_Chunks) {
            std::free(m_Chunks);
            std::free(m_FreeListChunks);
        }
    }
};

template <typename T, bool kThreadSafe = false> class RidPtrOwner {
    RidAlloc<T *, kThreadSafe> m_Alloc;

  public:
    Rid MakeRid(T *ptr) { return m_Alloc.MakeRid(ptr); }

    Rid AllocateRid() { return m_Alloc.AllocateRid(); }

    void InitializeRid(Rid rid, T *ptr) { m_Alloc.InitializeRid(rid, ptr); }

    T *GetOrNull(const Rid &rid) {
        T **ptr = m_Alloc.GetOrNull(rid);
        if (!ptr) [[unlikely]] {
            return nullptr;
        }
        return *ptr;
    }

    void Replace(const Rid &rid, T *newPtr) {
        T **ptr = m_Alloc.GetOrNull(rid);
        if (ptr == nullptr) {
            RUNIC_LOG_ERROR("RUNIC: rid: replacing the pointer of an id this pool does not hold");
            return;
        }
        *ptr = newPtr;
    }

    bool Owns(const Rid &rid) const { return m_Alloc.Owns(rid); }

    void Free(const Rid &rid) { m_Alloc.Free(rid); }

    std::uint32_t GetRidCount() const { return m_Alloc.GetRidCount(); }

    std::vector<Rid> GetOwnedList() const { return m_Alloc.GetOwnedList(); }

    void FillOwnedBuffer(Rid *ridBuffer) const { m_Alloc.FillOwnedBuffer(ridBuffer); }

    void SetDescription(const char *description) { m_Alloc.SetDescription(description); }

    explicit RidPtrOwner(std::uint32_t targetChunkByteSize = kRidDefaultChunkByteSize,
                         std::uint32_t maximumNumberOfElements = kRidDefaultMaximumElements)
        : m_Alloc(targetChunkByteSize, maximumNumberOfElements) {}
};

template <typename T, bool kThreadSafe = false> class RidOwner {
    RidAlloc<T, kThreadSafe> m_Alloc;

  public:
    Rid MakeRid() { return m_Alloc.MakeRid(); }
    Rid MakeRid(const T &value) { return m_Alloc.MakeRid(value); }

    Rid AllocateRid() { return m_Alloc.AllocateRid(); }

    void InitializeRid(Rid rid) { m_Alloc.InitializeRid(rid); }

    void InitializeRid(Rid rid, const T &value) { m_Alloc.InitializeRid(rid, value); }

    T *GetOrNull(const Rid &rid) { return m_Alloc.GetOrNull(rid); }

    bool Owns(const Rid &rid) const { return m_Alloc.Owns(rid); }

    void Free(const Rid &rid) { m_Alloc.Free(rid); }

    std::uint32_t GetRidCount() const { return m_Alloc.GetRidCount(); }

    std::vector<Rid> GetOwnedList() const { return m_Alloc.GetOwnedList(); }
    void FillOwnedBuffer(Rid *ridBuffer) const { m_Alloc.FillOwnedBuffer(ridBuffer); }

    void SetDescription(const char *description) { m_Alloc.SetDescription(description); }
    explicit RidOwner(std::uint32_t targetChunkByteSize = kRidDefaultChunkByteSize,
                      std::uint32_t maximumNumberOfElements = kRidDefaultMaximumElements)
        : m_Alloc(targetChunkByteSize, maximumNumberOfElements) {}
};

} // namespace Runic::Core
