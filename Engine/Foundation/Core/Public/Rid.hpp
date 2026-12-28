#pragma once

/**************************************************************************/
/*  rid.h                                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/templates/rid.h; rewritten in Runic types.

// Godot's RID: an object's id in the pool (RidOwner) that holds it. 0 is no object. The low 32 bits are the pool's
// index and the high 32 its validator, a number every allocation draws from one counter for the whole process, so ids
// stay distinct across pools and a freed id is never mistaken for a newer object. The engine's typed handles carry
// the same value (RunicDocs › Godot-derived code: typed handles with a generation, in chunked pools).

#include <cstddef>
#include <cstdint>
#include <functional>

namespace Runic::Core {

class RidAllocBase;

// The bits of an id that hold the pool's index.
inline constexpr std::uint64_t kRidLocalIndexMask = 0xFFFFFFFF;
// Where an id's validator starts.
inline constexpr unsigned kRidValidatorShift = 32;

class Rid {
    friend class RidAllocBase;

    std::uint64_t m_Id = 0;

  public:
    friend constexpr bool operator==(const Rid &, const Rid &) = default;
    friend constexpr auto operator<=>(const Rid &, const Rid &) = default;

    constexpr bool IsValid() const { return m_Id != 0; }
    constexpr bool IsNull() const { return m_Id == 0; }

    constexpr std::uint32_t GetLocalIndex() const { return std::uint32_t(m_Id & kRidLocalIndexMask); }

    static constexpr Rid FromUint64(std::uint64_t id) {
        Rid rid;
        rid.m_Id = id;
        return rid;
    }

    constexpr std::uint64_t GetId() const { return m_Id; }

    // Godot's hash(): HashMapHasherDefault on the id (hash_one_uint64, core/templates/hashfuncs.h).
    std::uint32_t Hash() const {
        std::uint64_t v = m_Id;
        v = (~v) + (v << 18); // v = (v << 18) - v - 1;
        v = v ^ (v >> 31);
        v = v * 21; // v = (v + (v << 2)) + (v << 4);
        v = v ^ (v >> 11);
        v = v + (v << 6);
        v = v ^ (v >> 22);
        return std::uint32_t(v);
    }
};

struct RidHash {
    std::size_t operator()(const Rid &rid) const { return rid.Hash(); }
};

// RunicDocs' typed handle on Godot's RID (Godot-derived code › What gets rewritten: RID, RID_Owner): a Rid that says
// which kind of object it names, so a texture is never passed where a shader is expected. It becomes a Rid where Godot
// takes any id (freeing one, a uniform's ids, an owner's check); a Rid becomes one only explicitly. Each module names
// its kinds: `using TextureId = Core::TypedRid<struct TextureTag>;`.
template <class Tag> class TypedRid {
    Rid m_Rid;

  public:
    constexpr TypedRid() = default;
    constexpr explicit TypedRid(Rid rid) : m_Rid(rid) {}

    constexpr operator Rid() const { return m_Rid; }
    constexpr Rid GetRid() const { return m_Rid; }

    constexpr bool IsValid() const { return m_Rid.IsValid(); }
    constexpr bool IsNull() const { return m_Rid.IsNull(); }
    constexpr explicit operator bool() const { return m_Rid.IsValid(); }
    constexpr std::uint64_t GetId() const { return m_Rid.GetId(); }

    friend constexpr bool operator==(const TypedRid &, const TypedRid &) = default;
    friend constexpr auto operator<=>(const TypedRid &, const TypedRid &) = default;

    std::uint32_t Hash() const { return m_Rid.Hash(); }
};

} // namespace Runic::Core

template <> struct std::hash<Runic::Core::Rid> {
    std::size_t operator()(const Runic::Core::Rid &rid) const { return rid.Hash(); }
};

template <class Tag> struct std::hash<Runic::Core::TypedRid<Tag>> {
    std::size_t operator()(const Runic::Core::TypedRid<Tag> &rid) const { return rid.Hash(); }
};
