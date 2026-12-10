/**************************************************************************/
/*  plane.cpp                                                             */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/plane.cpp; modified.

// The plane algorithms of Plane.hpp: Godot's Plane (plane.h, plane.cpp) on GLM types.
#include "Plane.hpp"

namespace Runic::Math {

namespace {
// A segment's ends, as fractions along it; a crossing may miss them by kEpsilon (Godot's margin).
constexpr float kSegmentStart = 0.0f;
constexpr float kSegmentEnd = 1.0f;
} // namespace

Plane Plane::FromPoints(const Vec3 &a, const Vec3 &b, const Vec3 &c) {
    // Godot's COUNTERCLOCKWISE order.
    const Vec3 normal = Normalize(Cross(a - b, a - c));
    return {normal, Dot(normal, a)};
}

Plane Plane::Normalized() const {
    const float length = Length(normal);
    if (length == 0.0f) {
        return {Vec3(0.0f), 0.0f};
    }
    return {normal / length, d / length};
}

std::optional<RayHit> Plane::IntersectRay(const Vec3 &origin, const Vec3 &direction) const {
    const float den = Dot(normal, direction);
    if (IsZeroApprox(den)) {
        return std::nullopt;
    }
    const float dist = (Dot(normal, origin) - d) / den;
    // A ray: nothing before its origin.
    if (dist > kEpsilon) {
        return std::nullopt;
    }
    RayHit hit;
    hit.distance = -dist;
    hit.point = origin + direction * hit.distance;
    hit.normal = normal;
    return hit;
}

std::optional<RayHit> Plane::IntersectSegment(const Vec3 &from, const Vec3 &to) const {
    const Vec3 segment = from - to;
    const float den = Dot(normal, segment);
    if (IsZeroApprox(den)) {
        return std::nullopt;
    }
    const float dist = (Dot(normal, from) - d) / den;
    if (dist < kSegmentStart - kEpsilon || dist > kSegmentEnd + kEpsilon) {
        return std::nullopt;
    }
    RayHit hit;
    hit.distance = dist; // the fraction from `from` toward `to`
    hit.point = from - segment * dist;
    hit.normal = normal;
    return hit;
}

std::optional<Vec3> Plane::Intersect3(const Plane &a, const Plane &b, const Plane &c) {
    const float denom = Dot(Cross(a.normal, b.normal), c.normal);
    if (IsZeroApprox(denom)) {
        return std::nullopt;
    }
    return (Cross(b.normal, c.normal) * a.d + Cross(c.normal, a.normal) * b.d +
            Cross(a.normal, b.normal) * c.d) /
           denom;
}

} // namespace Runic::Math
