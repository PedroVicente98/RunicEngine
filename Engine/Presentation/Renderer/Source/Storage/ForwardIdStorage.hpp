#pragma once

/**************************************************************************/
/*  forward_id_storage.h                                                  */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/forward_id_storage.h; rewritten in Runic types.

// Godot's ForwardIDStorage, whole: the ids a forward renderer gives the lights, reflection probes, decals and area
// lights it clusters. This base gives none (uses_forward_ids is false); the clustered renderer's
// ForwardIDStorageClustered gives them. Godot's singleton becomes the instance the renderer context names (no globals).

#include <cstdint>

namespace Runic::Renderer::Detail {

typedef std::int32_t ForwardId;

enum ForwardIdType {
    FORWARD_ID_TYPE_OMNI_LIGHT,
    FORWARD_ID_TYPE_SPOT_LIGHT,
    FORWARD_ID_TYPE_REFLECTION_PROBE,
    FORWARD_ID_TYPE_DECAL,
    FORWARD_ID_TYPE_AREA_LIGHT,
    FORWARD_ID_MAX,
};

class ForwardIdStorage {
  public:
    // What allocate_forward_id returns when the renderer gives no ids.
    static constexpr ForwardId kNoForwardId = -1;

    ForwardIdStorage() = default;
    virtual ~ForwardIdStorage() = default;

    virtual ForwardId AllocateForwardId(ForwardIdType /*type*/) { return kNoForwardId; }
    virtual void FreeForwardId(ForwardIdType /*type*/, ForwardId /*id*/) {}
    virtual void MapForwardId(ForwardIdType /*type*/, ForwardId /*id*/, std::uint32_t /*index*/,
                              std::uint64_t /*lastPass*/) {}
    virtual bool UsesForwardIds() const { return false; }
};

} // namespace Runic::Renderer::Detail
