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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/rect2.h, core/math/rect2.cpp; modified.

// The rectangle algorithms of Rect.hpp: Godot's Rect2 (rect2.h, rect2.cpp) on GLM types.
#include "Rect.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace Runic::Math {

namespace {
constexpr int kAxes = 2;
// What intersects_ray puts in place of a zero direction component, so the slabs divide by no zero.
constexpr float kRayZeroDirection = 1e-10f;

// Godot's Vector2::normalized: a zero vector stays zero (GLM's normalize would give NaN).
Vec2 NormalizedAsGodot(const Vec2 &v) {
    const float lengthSquared = v.x * v.x + v.y * v.y;
    if (lengthSquared == 0.0f) {
        return v;
    }
    const float length = std::sqrt(lengthSquared);
    return {v.x / length, v.y / length};
}
} // namespace

Rect Rect::FromPoints(std::span<const Vec2> points) {
    Rect result;
    if (points.empty()) {
        return result;
    }
    result.position = points[0];
    Vec2 end = result.position;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const Vec2 &p = points[i];

        if (p.x < result.position.x) {
            result.position.x = p.x;
        } else if (p.x > end.x) {
            end.x = p.x;
        }
        if (p.y < result.position.y) {
            result.position.y = p.y;
        } else if (p.y > end.y) {
            end.y = p.y;
        }
    }
    result.size = end - result.position;
    return result;
}

std::optional<Vec2> Rect::IntersectRay(const Vec2 &from, const Vec2 &direction) const {
    // Slab method for ray-AABB intersection. See https://tavianator.com/fast-branchless-raybounding-box-intersections/
    Vec2 dir = NormalizedAsGodot(direction);
    // Avoid division by zero by ensuring an epsilon value.
    if (IsZeroApprox(dir.x)) {
        dir.x = kRayZeroDirection;
    }
    if (IsZeroApprox(dir.y)) {
        dir.y = kRayZeroDirection;
    }

    const float tX1 = (position.x - from.x) / dir.x;
    const float tX2 = (position.x + size.x - from.x) / dir.x;
    const float tY1 = (position.y - from.y) / dir.y;
    const float tY2 = (position.y + size.y - from.y) / dir.y;

    const float tMin = std::max(std::min(tX1, tX2), std::min(tY1, tY2));
    const float tMax = std::min(std::max(tX1, tX2), std::max(tY1, tY2));

    if (tMax < 0.0f || tMin > tMax) {
        return std::nullopt;
    }
    return from + dir * (tMin >= 0.0f ? tMin : tMax);
}

bool Rect::HasPoint(const Vec2 &point) const {
    const Vec2 end = Max();
    for (int i = 0; i < kAxes; ++i) {
        if (point[i] < position[i] || point[i] >= end[i]) {
            return false;
        }
    }
    return true;
}

bool Rect::Intersects(const Rect &other, Borders borders) const {
    const Vec2 end = Max();
    const Vec2 otherEnd = other.Max();
    for (int i = 0; i < kAxes; ++i) {
        if (borders == Borders::kIncluded) {
            if (position[i] > otherEnd[i] || end[i] < other.position[i]) {
                return false;
            }
        } else if (position[i] >= otherEnd[i] || end[i] <= other.position[i]) {
            return false;
        }
    }
    return true;
}

bool Rect::Encloses(const Rect &other) const {
    const Vec2 end = Max();
    const Vec2 otherEnd = other.Max();
    for (int i = 0; i < kAxes; ++i) {
        if (other.position[i] < position[i] || otherEnd[i] > end[i]) {
            return false;
        }
    }
    return true;
}

Rect Rect::Merged(const Rect &other) const {
    return FromMinMax(Math::Min(Min(), other.Min()), Math::Max(Max(), other.Max()));
}

Rect Rect::Intersection(const Rect &other) const {
    if (!Intersects(other)) {
        return Rect{};
    }
    return FromMinMax(Math::Max(position, other.position), Math::Min(Max(), other.Max()));
}

Rect Rect::Grown(float by) const {
    const Vec2 grow(by);
    return {position - grow, size + grow + grow};
}

} // namespace Runic::Math
