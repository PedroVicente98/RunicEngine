#pragma once

/**************************************************************************/
/*  aabb.h                                                                */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/aabb.h; modified.

#include "Math.hpp"

#include <optional>

namespace Runic::Math {

struct Plane;

// The result of a ray or segment that meets a box or a plane.
struct RayHit {
    float distance = 0.0f; // along the ray's direction, in its units (a fraction 0..1 for a segment)
    Vec3 point{0.0f};
    Vec3 normal{0.0f}; // the face's outward normal (a box) or the plane's normal
    bool startedInside = false; // the ray began inside the box; point is where it would have entered
};

// An axis-aligned box: a corner and a non-negative size, as Godot keeps it. A box with a zero size
// on an axis is flat, not empty; IsEmpty reports a zero volume.
struct AABB {
    Vec3 position{0.0f};
    Vec3 size{0.0f};

    static AABB FromMinMax(const Vec3 &min, const Vec3 &max) { return {min, max - min}; }

    Vec3 Min() const { return position; }
    Vec3 Max() const { return position + size; }
    Vec3 Center() const { return position + size * 0.5f; }
    Vec3 HalfExtents() const { return size * 0.5f; }
    float Volume() const { return size.x * size.y * size.z; }
    bool IsEmpty() const { return size.x <= 0.0f || size.y <= 0.0f || size.z <= 0.0f; }

    bool HasPoint(const Vec3 &point) const;          // borders included
    bool Intersects(const AABB &other) const;        // the interiors overlap; touching faces do not
    bool IntersectsInclusive(const AABB &other) const; // touching faces count
    bool Encloses(const AABB &other) const;          // other lies entirely inside, borders included
    AABB Merged(const AABB &other) const;            // the smallest box holding both
    AABB Expanded(const Vec3 &point) const;          // the smallest box holding this and the point
    AABB Grown(float by) const;                      // every face pushed out by `by`
    // The overlap of the two boxes; a default AABB when they do not meet.
    AABB Intersection(const AABB &other) const;
    // The corner furthest along direction (Godot's get_support).
    Vec3 Support(const Vec3 &direction) const;
    // Corner i (0..7): bit 0 picks max x, bit 1 max y, bit 2 max z.
    Vec3 Corner(int index) const;
    // A ray from origin along direction (any length, not zero): the first face it crosses at or
    // after origin, or the entry point behind it when it starts inside.
    std::optional<RayHit> IntersectRay(const Vec3 &origin, const Vec3 &direction) const;
    // The segment from..to: the first face it crosses; distance is the fraction along it.
    std::optional<RayHit> IntersectSegment(const Vec3 &from, const Vec3 &to) const;
    // Whether the box reaches both sides of, or touches, the plane.
    bool IntersectsPlane(const Plane &plane) const;

    friend bool operator==(const AABB &, const AABB &) = default;
};

} // namespace Runic::Math
