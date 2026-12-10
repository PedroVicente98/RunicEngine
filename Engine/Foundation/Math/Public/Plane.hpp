#pragma once

/**************************************************************************/
/*  plane.h                                                               */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/plane.h; modified.

#include "AABB.hpp"
#include "Math.hpp"

#include <optional>

namespace Runic::Math {

// A plane as Godot keeps it: a unit normal and the distance d from the origin along it, so the
// plane holds every point p with Dot(normal, p) == d. "Above" is the side the normal points to.
struct Plane {
    Vec3 normal{0.0f, 1.0f, 0.0f};
    float d = 0.0f;

    static Plane FromPointNormal(const Vec3 &point, const Vec3 &unitNormal) {
        return {unitNormal, Dot(unitNormal, point)};
    }
    // The plane through three points, its normal by the right-hand rule (a, b, c counterclockwise
    // seen from above). The points must not be on one line.
    static Plane FromPoints(const Vec3 &a, const Vec3 &b, const Vec3 &c);

    float SignedDistance(const Vec3 &point) const { return Dot(normal, point) - d; }
    bool IsPointAbove(const Vec3 &point) const { return SignedDistance(point) > kEpsilon; }
    Vec3 Project(const Vec3 &point) const { return point - normal * SignedDistance(point); }
    // The same plane with a unit normal (for a plane built from raw coefficients).
    Plane Normalized() const;

    // A ray from origin along direction: where it meets the plane at or after origin.
    std::optional<RayHit> IntersectRay(const Vec3 &origin, const Vec3 &direction) const;
    // The segment from..to: where it crosses the plane; distance is the fraction along it.
    std::optional<RayHit> IntersectSegment(const Vec3 &from, const Vec3 &to) const;
    // The point the three planes share; none when two of them are parallel.
    static std::optional<Vec3> Intersect3(const Plane &a, const Plane &b, const Plane &c);

    friend bool operator==(const Plane &, const Plane &) = default;
};

} // namespace Runic::Math
