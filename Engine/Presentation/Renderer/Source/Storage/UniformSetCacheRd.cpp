/**************************************************************************/
/*  uniform_set_cache_rd.cpp                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/uniform_set_cache_rd.cpp; rewritten in Runic types.

#include "Storage/UniformSetCacheRd.hpp"

#include "Device/ErrorChecks.hpp"

#include <string>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "uniform set cache";

} // namespace

// Godot's _bind_methods and get_cache_array, the script binding, stay out (RunicDocs › Godot-derived code › Left
// behind).

void UniformSetCacheRd::Invalidate(Cache *cache) {
    if (cache->prev) {
        cache->prev->next = cache->next;
    } else {
        // At beginning of table
        const std::uint32_t tableIdx = cache->hash % kHashTableSize;
        m_HashTable[tableIdx] = cache->next;
    }

    if (cache->next) {
        cache->next->prev = cache->prev;
    }

    m_CacheAllocator.Free(cache);
    m_CacheInstancesUsed--;
}

void UniformSetCacheRd::UniformSetInvalidationCallback(void *userdata) {
    Cache *cache = reinterpret_cast<Cache *>(userdata);
    cache->owner->Invalidate(cache);
}

void UniformSetCacheRd::ReportAllocationFailure() {
    RUNIC_ERR_PRINT("Condition \"rid.is_null()\" is true. Returning: rid");
}

void UniformSetCacheRd::TextureReplacedInUniformSet(void *cacheUserdata, TextureId oldTexture, TextureId newTexture) {
    if (!cacheUserdata) {
        // Not a cache-managed uniform set, nothing to do.
        return;
    }

    Cache *found = reinterpret_cast<Cache *>(cacheUserdata);

    // Remove from old hash bucket.
    if (found->prev) {
        found->prev->next = found->next;
    } else {
        const std::uint32_t oldTableIdx = found->hash % kHashTableSize;
        m_HashTable[oldTableIdx] = found->next;
    }
    if (found->next) {
        found->next->prev = found->prev;
    }

    // Patch the uniforms: replace old texture RID with new.
    for (std::uint32_t i = 0; i < found->uniforms.size(); i++) {
        Uniform &u = found->uniforms[i];
        const std::uint32_t idCount = u.GetIdCount();
        for (std::uint32_t j = 0; j < idCount; j++) {
            if (u.GetId(j) == Core::Rid(oldTexture)) {
                u.SetId(j, newTexture);
            }
        }
    }

    // Recompute hash.
    std::uint32_t h = Core::HashMurmur3One64(found->shader.GetId());
    h = Core::HashMurmur3One32(found->set, h);
    for (std::uint32_t i = 0; i < found->uniforms.size(); i++) {
        h = HashUniform(found->uniforms[i], h);
    }
    h = Core::HashFmix32(h);
    found->hash = h;

    // Insert into new hash bucket.
    const std::uint32_t newTableIdx = h % kHashTableSize;
    found->prev = nullptr;
    found->next = m_HashTable[newTableIdx];
    if (m_HashTable[newTableIdx]) {
        m_HashTable[newTableIdx]->prev = found;
    }
    m_HashTable[newTableIdx] = found;
}

UniformSetCacheRd::UniformSetCacheRd(RenderingDevice &device) : m_Device(device) {
    RUNIC_ERR_FAIL_COND(m_Device.GetUniformSetCache() != nullptr);
    m_Device.SetUniformSetCache(this);
}

UniformSetCacheRd::~UniformSetCacheRd() {
    if (m_CacheInstancesUsed > 0) {
        RUNIC_ERR_PRINT("At exit: " + std::to_string(m_CacheInstancesUsed) +
                        " uniform set cache instance(s) still in use.");
    }
    // The device no longer tells this cache about replaced textures.
    if (m_Device.GetUniformSetCache() == this) {
        m_Device.SetUniformSetCache(nullptr);
    }
}

} // namespace Runic::Renderer::Detail
