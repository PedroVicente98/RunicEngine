#pragma once


/*  uniform_set_cache_rd.h                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/uniform_set_cache_rd.h; rewritten in Runic types.

// Godot's UniformSetCacheRD, whole: uniform sets keyed by their shader, set index and uniforms, created on the first
// request and kept until the device invalidates them (a resource they use is freed). Godot's singleton becomes a cache
// that registers itself with its device (no singletons, D58): the device tells it about replaced textures, and each
// entry knows its cache, so the invalidation callback needs no global. Godot's script binding (get_cache_array) stays
// out (RunicDocs › Godot-derived code › Left behind).

#include "Device/RenderingDevice.hpp"
#include "HashFunctions.hpp"
#include "PagedAllocator.hpp"

#include <cstdint>
#include <vector>

namespace Runic::Renderer::Detail {

class UniformSetCacheRd {
    struct Cache {
        Cache *prev = nullptr;
        Cache *next = nullptr;
        std::uint32_t hash = 0;
        ShaderId shader;
        std::uint32_t set = 0;
        UniformSetId cache;
        std::vector<Uniform> uniforms;
        // Godot's invalidation callback reaches the cache through its singleton; here each entry names its cache.
        UniformSetCacheRd *owner = nullptr;
    };

    Core::PagedAllocator<Cache> m_CacheAllocator;

    // Godot's HASH_TABLE_SIZE.
    static constexpr std::uint32_t kHashTableSize = 16381; // Prime

    Cache *m_HashTable[kHashTableSize] = {};

    static std::uint32_t HashUniform(const Uniform &u, std::uint32_t h) {
        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(u.uniformType), h);
        h = Core::HashMurmur3One32(u.binding, h);
        const std::uint32_t rsize = u.GetIdCount();
        for (std::uint32_t j = 0; j < rsize; j++) {
            h = Core::HashMurmur3One64(u.GetId(j).GetId(), h);
        }
        return Core::HashFmix32(h);
    }

    static bool CompareUniform(const Uniform &a, const Uniform &b) {
        if (a.binding != b.binding) {
            return false;
        }
        if (a.uniformType != b.uniformType) {
            return false;
        }
        const std::uint32_t rsize = a.GetIdCount();
        if (rsize != b.GetIdCount()) {
            return false;
        }
        for (std::uint32_t j = 0; j < rsize; j++) {
            if (a.GetId(j) != b.GetId(j)) {
                return false;
            }
        }
        return true;
    }

    std::uint32_t HashArgs(std::uint32_t h, const Uniform &arg) { return HashUniform(arg, h); }

    template <typename... Args> std::uint32_t HashArgs(std::uint32_t h, const Uniform &arg, Args... args) {
        h = HashUniform(arg, h);
        return HashArgs(h, args...);
    }

    bool CompareArgs(std::uint32_t idx, const std::vector<Uniform> &uniforms, const Uniform &arg) {
        return CompareUniform(uniforms[idx], arg);
    }

    template <typename... Args>
    bool CompareArgs(std::uint32_t idx, const std::vector<Uniform> &uniforms, const Uniform &arg, Args... args) {
        if (!CompareUniform(uniforms[idx], arg)) {
            return false;
        }
        return CompareArgs(idx + 1, uniforms, args...);
    }

    RenderingDevice &m_Device;

    std::uint32_t m_CacheInstancesUsed = 0;

    void Invalidate(Cache *cache);
    static void UniformSetInvalidationCallback(void *userdata);

    template <typename Collection>
    UniformSetId AllocateFromUniforms(ShaderId shader, std::uint32_t set, std::uint32_t hash, std::uint32_t tableIdx,
                                      const Collection &uniforms) {
        const UniformSetId rid =
            m_Device.UniformSetCreate(std::span<const Uniform>(uniforms.data(), uniforms.size()), shader, set);
        if (rid.IsNull()) [[unlikely]] {
            ReportAllocationFailure();
            return rid;
        }

        Cache *c = m_CacheAllocator.Allocate();
        c->hash = hash;
        c->set = set;
        c->shader = shader;
        c->cache = rid;
        c->owner = this;
        c->uniforms.resize(uniforms.size());
        for (std::uint32_t i = 0; i < c->uniforms.size(); i++) {
            c->uniforms[i] = uniforms[i];
        }
        c->prev = nullptr;
        c->next = m_HashTable[tableIdx];
        if (m_HashTable[tableIdx]) {
            m_HashTable[tableIdx]->prev = c;
        }
        m_HashTable[tableIdx] = c;

        m_Device.UniformSetSetInvalidationCallback(rid, UniformSetInvalidationCallback, c);

        m_CacheInstancesUsed++;

        return rid;
    }

    // Godot's ERR_FAIL_COND_V(rid.is_null(), rid) in _allocate_from_uniforms, which a header template cannot log with
    // the cache's error area.
    static void ReportAllocationFailure();

  public:
    template <typename... Args> UniformSetId GetCache(ShaderId shader, std::uint32_t set, Args... args) {
        std::uint32_t h = Core::HashMurmur3One64(shader.GetId());
        h = Core::HashMurmur3One32(set, h);
        h = HashArgs(h, args...);

        const std::uint32_t tableIdx = h % kHashTableSize;
        {
            const Cache *c = m_HashTable[tableIdx];

            while (c) {
                if (c->hash == h && c->set == set && c->shader == shader && sizeof...(Args) == c->uniforms.size() &&
                    CompareArgs(0, c->uniforms, args...)) {
                    return c->cache;
                }
                c = c->next;
            }
        }

        // Not in cache, create:

        return AllocateFromUniforms(shader, set, h, tableIdx, std::vector<Uniform>{args...});
    }

    // Godot declares this one a template too, with a pack it never uses; kept as Godot writes it.
    template <typename... Args>
    UniformSetId GetCacheVec(ShaderId shader, std::uint32_t set, const std::vector<Uniform> &uniforms) {
        std::uint32_t h = Core::HashMurmur3One64(shader.GetId());
        h = Core::HashMurmur3One32(set, h);
        for (std::uint32_t i = 0; i < uniforms.size(); i++) {
            h = HashUniform(uniforms[i], h);
        }

        h = Core::HashFmix32(h);

        const std::uint32_t tableIdx = h % kHashTableSize;
        {
            const Cache *c = m_HashTable[tableIdx];

            while (c) {
                if (c->hash == h && c->set == set && c->shader == shader &&
                    static_cast<std::uint32_t>(uniforms.size()) == c->uniforms.size()) {
                    bool allOk = true;
                    for (std::uint32_t i = 0; i < uniforms.size(); i++) {
                        if (!CompareUniform(uniforms[i], c->uniforms[i])) {
                            allOk = false;
                            break;
                        }
                    }

                    if (allOk) {
                        return c->cache;
                    }
                }
                c = c->next;
            }
        }

        // Not in cache, create:
        return AllocateFromUniforms(shader, set, h, tableIdx, uniforms);
    }

    // Re-keys a cache entry after a texture RID was replaced in its uniforms.
    // Called by RenderingDevice::TextureReplaceRid() to keep the cache consistent.
    // cacheUserdata is the invalidatedCallbackUserdata from the UniformSet (the Cache*).
    void TextureReplacedInUniformSet(void *cacheUserdata, TextureId oldTexture, TextureId newTexture);

    // Returns true if the given callback is the one used by this cache.
    bool IsCacheInvalidationCallback(InvalidationCallback callback) const {
        return callback == UniformSetInvalidationCallback;
    }

    // Godot's constructor takes the singleton's place; this one registers with its device, which must have none yet.
    explicit UniformSetCacheRd(RenderingDevice &device);
    ~UniformSetCacheRd();

    UniformSetCacheRd(const UniformSetCacheRd &) = delete;
    UniformSetCacheRd &operator=(const UniformSetCacheRd &) = delete;
};

} // namespace Runic::Renderer::Detail
