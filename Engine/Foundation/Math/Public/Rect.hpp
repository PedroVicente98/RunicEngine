#pragma once

/**************************************************************************/
/*  rect2.h                                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/rect2.h; modified.

#include "Math.hpp"

#include <optional>
#include <span>

namespace Runic::Math {

// An axis-aligned rectangle in 2D (screen, UI, texture or map space): a corner and a non-negative
// size, as Godot's Rect2 keeps it. Which way y grows is the user's space: UI and screens grow down.
struct Rect {
    Vec2 position{0.0f};
    Vec2 size{0.0f};

    static Rect FromMinMax(const Vec2 &min, const Vec2 &max) { return {min, max - min}; }
    // The smallest rectangle holding the points; a default Rect when there are none (Godot 4.8's
    // from_points, which reports that as an error and returns the same).
    static Rect FromPoints(std::span<const Vec2> points);

    Vec2 Min() const { return position; }
    Vec2 Max() const { return position + size; }
    Vec2 Center() const { return position + size * 0.5f; }
    float Area() const { return size.x * size.y; }
    bool IsEmpty() const { return size.x <= 0.0f || size.y <= 0.0f; }

    bool HasPoint(const Vec2 &point) const; // the min edges in, the max edges out (Godot's rule)
    enum class Borders { kExcluded, kIncluded };
    bool Intersects(const Rect &other, Borders borders = Borders::kExcluded) const;
    bool Encloses(const Rect &other) const;
    Rect Merged(const Rect &other) const;
    Rect Intersection(const Rect &other) const; // a default Rect when they do not meet
    Rect Grown(float by) const;
    // A ray from `from` along `direction` (any length): where it first meets the rectangle, or where
    // it leaves it when it starts inside (Godot 4.8's intersects_ray, the slab method). An axis the
    // direction does not move along gets Godot's 1e-10 in place of zero.
    std::optional<Vec2> IntersectRay(const Vec2 &from, const Vec2 &direction) const;

    friend bool operator==(const Rect &, const Rect &) = default;
};

} // namespace Runic::Math
