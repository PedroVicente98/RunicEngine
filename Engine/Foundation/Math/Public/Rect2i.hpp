#pragma once

/**************************************************************************/
/*  rect2i.h                                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/rect2i.h, core/math/rect2i.cpp; rewritten in Runic types.

#include "Math.hpp"
#include "Rect.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace Runic::Math {

// The sides of a rectangle (Godot's Side, core/math/math_defs.h, in its order).
enum class Side : std::uint8_t { Left, Top, Right, Bottom };

// An axis-aligned rectangle of integers (pixels, texels, cells): Godot's Rect2i, a corner and a size. Its methods are
// Godot's, with its edge rules: the min edges are in, the max edges out.
struct Rect2i {
    IVec2 position{0};
    IVec2 size{0};

    const IVec2 &GetPosition() const { return position; }
    void SetPosition(const IVec2 &newPosition) { position = newPosition; }
    const IVec2 &GetSize() const { return size; }
    void SetSize(const IVec2 &newSize) { size = newSize; }

    int GetArea() const { return size.x * size.y; }

    IVec2 GetCenter() const { return position + (size / 2); }

    bool Intersects(const Rect2i &rect) const {
        if (position.x >= (rect.position.x + rect.size.x)) {
            return false;
        }
        if ((position.x + size.x) <= rect.position.x) {
            return false;
        }
        if (position.y >= (rect.position.y + rect.size.y)) {
            return false;
        }
        if ((position.y + size.y) <= rect.position.y) {
            return false;
        }
        return true;
    }

    bool Encloses(const Rect2i &rect) const {
        return (rect.position.x >= position.x) && (rect.position.y >= position.y) &&
               ((rect.position.x + rect.size.x) <= (position.x + size.x)) &&
               ((rect.position.y + rect.size.y) <= (position.y + size.y));
    }

    bool HasArea() const { return size.x > 0 && size.y > 0; }

    // Returns the intersection between two Rect2is or an empty Rect2i if there is no intersection.
    Rect2i Intersection(const Rect2i &rect) const {
        Rect2i newRect = rect;

        if (!Intersects(newRect)) {
            return Rect2i();
        }

        newRect.position = glm::max(rect.position, position);

        const IVec2 rectEnd = rect.position + rect.size;
        const IVec2 end = position + size;

        newRect.size = glm::min(rectEnd, end) - newRect.position;

        return newRect;
    }

    // Returns a merged rect.
    Rect2i Merge(const Rect2i &rect) const {
        Rect2i newRect;

        newRect.position = glm::min(rect.position, position);

        newRect.size = glm::max(rect.position + rect.size, position + size);

        newRect.size = newRect.size - newRect.position; // Make relative again.

        return newRect;
    }

    bool HasPoint(const IVec2 &point) const {
        if (point.x < position.x) {
            return false;
        }
        if (point.y < position.y) {
            return false;
        }

        if (point.x >= (position.x + size.x)) {
            return false;
        }
        if (point.y >= (position.y + size.y)) {
            return false;
        }

        return true;
    }

    friend constexpr bool operator==(const Rect2i &, const Rect2i &) = default;

    Rect2i Grow(int amount) const {
        Rect2i g = *this;
        g.position.x -= amount;
        g.position.y -= amount;
        g.size.x += amount * 2;
        g.size.y += amount * 2;
        return g;
    }

    Rect2i GrowSide(Side side, int amount) const {
        constexpr int kUnchanged = 0;
        Rect2i g = *this;
        g = g.GrowIndividual((Side::Left == side) ? amount : kUnchanged, (Side::Top == side) ? amount : kUnchanged,
                             (Side::Right == side) ? amount : kUnchanged, (Side::Bottom == side) ? amount : kUnchanged);
        return g;
    }

    Rect2i GrowIndividual(int left, int top, int right, int bottom) const {
        Rect2i g = *this;
        g.position.x -= left;
        g.position.y -= top;
        g.size.x += left + right;
        g.size.y += top + bottom;

        return g;
    }

    Rect2i Expand(const IVec2 &vector) const {
        Rect2i r = *this;
        r.ExpandTo(vector);
        return r;
    }

    void ExpandTo(const IVec2 &vector) {
        IVec2 begin = position;
        IVec2 end = position + size;

        if (vector.x < begin.x) {
            begin.x = vector.x;
        }
        if (vector.y < begin.y) {
            begin.y = vector.y;
        }

        if (vector.x > end.x) {
            end.x = vector.x;
        }
        if (vector.y > end.y) {
            end.y = vector.y;
        }

        position = begin;
        size = end - begin;
    }

    Rect2i Abs() const {
        constexpr int kNoGrowth = 0;
        return Rect2i(position + glm::min(size, IVec2(kNoGrowth)), glm::abs(size));
    }

    void SetEnd(const IVec2 &end) { size = end - position; }

    IVec2 GetEnd() const { return position + size; }

    // Godot's operator Rect2.
    Rect ToRect() const { return Rect{Vec2(position), Vec2(size)}; }

    // Godot's hash(): murmur3 over the four values, then its finalizer (core/templates/hashfuncs.h).
    std::uint32_t Hash() const {
        std::uint32_t h = HashMurmur3One32(static_cast<std::uint32_t>(position.x));
        h = HashMurmur3One32(static_cast<std::uint32_t>(position.y), h);
        h = HashMurmur3One32(static_cast<std::uint32_t>(size.x), h);
        h = HashMurmur3One32(static_cast<std::uint32_t>(size.y), h);
        return HashFmix32(h);
    }

    Rect2i() = default;
    constexpr Rect2i(int x, int y, int width, int height) : position(x, y), size(width, height) {}
    constexpr Rect2i(const IVec2 &newPosition, const IVec2 &newSize) : position(newPosition), size(newSize) {}

  private:
    // Godot's hash_murmur3_one_32 and hash_fmix32 (core/templates/hashfuncs.h), with its seed and constants.
    static constexpr std::uint32_t kHashMurmur3Seed = 0x7F07C65;
    static std::uint32_t HashMurmur3One32(std::uint32_t in, std::uint32_t seed = kHashMurmur3Seed) {
        in *= 0xcc9e2d51;
        in = (in << 15) | (in >> 17);
        in *= 0x1b873593;

        seed ^= in;
        seed = (seed << 13) | (seed >> 19);
        seed = seed * 5 + 0xe6546b64;

        return seed;
    }
    static std::uint32_t HashFmix32(std::uint32_t h) {
        h ^= h >> 16;
        h *= 0x85ebca6b;
        h ^= h >> 13;
        h *= 0xc2b2ae35;
        h ^= h >> 16;

        return h;
    }
};

// Godot's HashMap<Rect2i, ...> hashes with Rect2i::hash.
struct Rect2iHash {
    std::size_t operator()(const Rect2i &rect) const { return rect.Hash(); }
};

} // namespace Runic::Math
