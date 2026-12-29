#pragma once

/**************************************************************************/
/*  framebuffer_cache_rd.h                                                */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/framebuffer_cache_rd.h; rewritten in Runic types.

// Godot's FramebufferCacheRD, whole: framebuffers keyed by their textures, views and passes, created on the first
// request and kept until the device invalidates them (a texture they use is freed). Godot's singleton becomes a cache
// the renderer context holds (no singletons), and each entry knows its cache, so the invalidation callback needs no
// global, as the uniform set cache does. Godot's script binding (get_cache_multipass_array) stays out (RunicDocs ›
// Godot-derived code › Left behind). Godot's pass hash and comparison skip the input attachments (kept, P40).

#include "Device/RenderingDevice.hpp"
#include "HashFunctions.hpp"
#include "PagedAllocator.hpp"

#include <cstdint>
#include <vector>

namespace Runic::Renderer::Detail {

class FramebufferCacheRd {
    struct Cache {
        Cache *prev = nullptr;
        Cache *next = nullptr;
        std::uint32_t hash = 0;
        FramebufferId cache;
        std::vector<TextureId> textures;
        std::vector<FramebufferPass> passes;
        std::uint32_t views = 0;
        // Godot's invalidation callback reaches the cache through its singleton; here each entry names its cache.
        FramebufferCacheRd *owner = nullptr;
    };

    Core::PagedAllocator<Cache> m_CacheAllocator;

    // Godot's HASH_TABLE_SIZE.
    static constexpr std::uint32_t kHashTableSize = 16381; // Prime

    Cache *m_HashTable[kHashTableSize] = {};

    // Godot's get_cache hashes one view and no passes.
    static constexpr std::uint32_t kOneView = 1;
    static constexpr std::uint32_t kNoPasses = 0;

    static std::uint32_t HashPass(const FramebufferPass &p, std::uint32_t h) {
        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.depthAttachment), h);
        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.depthResolveAttachment), h);

        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.colorAttachments.size()), h);
        for (std::size_t i = 0; i < p.colorAttachments.size(); i++) {
            h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.colorAttachments[i]), h);
        }

        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.resolveAttachments.size()), h);
        for (std::size_t i = 0; i < p.resolveAttachments.size(); i++) {
            h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.resolveAttachments[i]), h);
        }

        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.preserveAttachments.size()), h);
        for (std::size_t i = 0; i < p.preserveAttachments.size(); i++) {
            h = Core::HashMurmur3One32(static_cast<std::uint32_t>(p.preserveAttachments[i]), h);
        }

        return h;
    }

    static bool ComparePass(const FramebufferPass &a, const FramebufferPass &b) {
        if (a.depthAttachment != b.depthAttachment) {
            return false;
        }

        if (a.depthResolveAttachment != b.depthResolveAttachment) {
            return false;
        }

        if (a.colorAttachments.size() != b.colorAttachments.size()) {
            return false;
        }

        for (std::size_t i = 0; i < a.colorAttachments.size(); i++) {
            if (a.colorAttachments[i] != b.colorAttachments[i]) {
                return false;
            }
        }

        if (a.resolveAttachments.size() != b.resolveAttachments.size()) {
            return false;
        }

        for (std::size_t i = 0; i < a.resolveAttachments.size(); i++) {
            if (a.resolveAttachments[i] != b.resolveAttachments[i]) {
                return false;
            }
        }

        if (a.preserveAttachments.size() != b.preserveAttachments.size()) {
            return false;
        }

        for (std::size_t i = 0; i < a.preserveAttachments.size(); i++) {
            if (a.preserveAttachments[i] != b.preserveAttachments[i]) {
                return false;
            }
        }

        return true;
    }

    std::uint32_t HashRids(std::uint32_t h, const TextureId &arg) { return Core::HashMurmur3One64(arg.GetId(), h); }

    template <typename... Args> std::uint32_t HashRids(std::uint32_t h, const TextureId &arg, Args... args) {
        h = Core::HashMurmur3One64(arg.GetId(), h);
        return HashRids(h, args...);
    }

    bool CompareArgs(std::uint32_t idx, const std::vector<TextureId> &textures, const TextureId &arg) {
        return textures[idx] == arg;
    }

    template <typename... Args>
    bool CompareArgs(std::uint32_t idx, const std::vector<TextureId> &textures, const TextureId &arg, Args... args) {
        if (textures[idx] != arg) {
            return false;
        }
        return CompareArgs(idx + 1, textures, args...);
    }

    RenderingDevice &m_Device;

    std::uint32_t m_CacheInstancesUsed = 0;

    void Invalidate(Cache *cache);
    static void FramebufferInvalidationCallback(void *userdata);

    FramebufferId AllocateFromData(std::uint32_t views, std::uint32_t hash, std::uint32_t tableIdx,
                                   const std::vector<TextureId> &textures, const std::vector<FramebufferPass> &passes) {
        FramebufferId rid;
        if (passes.size()) {
            rid = m_Device.FramebufferCreateMultipass(textures, passes, kInvalidId, views);
        } else {
            rid = m_Device.FramebufferCreate(textures, kInvalidId, views);
        }

        if (rid.IsNull()) [[unlikely]] {
            ReportAllocationFailure();
            return rid;
        }

        Cache *c = m_CacheAllocator.Allocate();
        c->views = views;
        c->cache = rid;
        c->hash = hash;
        c->owner = this;
        c->textures.resize(textures.size());
        for (std::uint32_t i = 0; i < c->textures.size(); i++) {
            c->textures[i] = textures[i];
        }
        c->passes.resize(passes.size());
        for (std::uint32_t i = 0; i < c->passes.size(); i++) {
            c->passes[i] = passes[i];
        }

        c->prev = nullptr;
        c->next = m_HashTable[tableIdx];
        if (m_HashTable[tableIdx]) {
            m_HashTable[tableIdx]->prev = c;
        }
        m_HashTable[tableIdx] = c;

        m_Device.FramebufferSetInvalidationCallback(rid, FramebufferInvalidationCallback, c);

        m_CacheInstancesUsed++;

        return rid;
    }

    // Godot's ERR_FAIL_COND_V(rid.is_null(), rid) in _allocate_from_data, which a header function cannot log with the
    // cache's error area.
    static void ReportAllocationFailure();

  public:
    template <typename... Args> FramebufferId GetCache(Args... args) {
        std::uint32_t h = Core::HashMurmur3One32(kOneView); // 1 view
        h = Core::HashMurmur3One32(sizeof...(Args), h);
        h = HashRids(h, args...);
        h = Core::HashMurmur3One32(kNoPasses, h); // 0 passes
        h = Core::HashFmix32(h);

        const std::uint32_t tableIdx = h % kHashTableSize;
        {
            const Cache *c = m_HashTable[tableIdx];

            while (c) {
                if (c->hash == h && c->passes.empty() && c->textures.size() == sizeof...(Args) &&
                    c->views == kOneView && CompareArgs(0, c->textures, args...)) {
                    return c->cache;
                }
                c = c->next;
            }
        }

        // Not in cache, create:
        return AllocateFromData(kOneView, h, tableIdx, std::vector<TextureId>{args...}, std::vector<FramebufferPass>());
    }

    template <typename... Args> FramebufferId GetCacheMultiview(std::uint32_t views, Args... args) {
        std::uint32_t h = Core::HashMurmur3One32(views);
        h = Core::HashMurmur3One32(sizeof...(Args), h);
        h = HashRids(h, args...);
        h = Core::HashMurmur3One32(kNoPasses, h); // 0 passes
        h = Core::HashFmix32(h);

        const std::uint32_t tableIdx = h % kHashTableSize;
        {
            const Cache *c = m_HashTable[tableIdx];

            while (c) {
                if (c->hash == h && c->passes.empty() && c->textures.size() == sizeof...(Args) && c->views == views &&
                    CompareArgs(0, c->textures, args...)) {
                    return c->cache;
                }
                c = c->next;
            }
        }

        // Not in cache, create:
        return AllocateFromData(views, h, tableIdx, std::vector<TextureId>{args...}, std::vector<FramebufferPass>());
    }

    FramebufferId GetCacheMultipass(const std::vector<TextureId> &textures, const std::vector<FramebufferPass> &passes,
                                    std::uint32_t views = kSingleView) {
        std::uint32_t h = Core::HashMurmur3One32(views);
        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(textures.size()), h);
        for (std::size_t i = 0; i < textures.size(); i++) {
            h = Core::HashMurmur3One64(textures[i].GetId(), h);
        }
        h = Core::HashMurmur3One32(static_cast<std::uint32_t>(passes.size()), h);
        for (std::size_t i = 0; i < passes.size(); i++) {
            h = HashPass(passes[i], h);
        }

        h = Core::HashFmix32(h);

        const std::uint32_t tableIdx = h % kHashTableSize;
        {
            const Cache *c = m_HashTable[tableIdx];

            while (c) {
                if (c->hash == h && c->views == views && c->textures.size() == textures.size() &&
                    c->passes.size() == passes.size()) {
                    bool allOk = true;

                    for (std::size_t i = 0; i < textures.size(); i++) {
                        if (textures[i] != c->textures[i]) {
                            allOk = false;
                            break;
                        }
                    }

                    if (allOk) {
                        for (std::size_t i = 0; i < passes.size(); i++) {
                            if (!ComparePass(passes[i], c->passes[i])) {
                                allOk = false;
                                break;
                            }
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
        return AllocateFromData(views, h, tableIdx, textures, passes);
    }

    // Godot's constructor takes the singleton's place; the renderer context holds this one.
    explicit FramebufferCacheRd(RenderingDevice &device);
    ~FramebufferCacheRd();

    FramebufferCacheRd(const FramebufferCacheRd &) = delete;
    FramebufferCacheRd &operator=(const FramebufferCacheRd &) = delete;
};

} // namespace Runic::Renderer::Detail
