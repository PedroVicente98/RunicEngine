/**************************************************************************/
/*  aabb.cpp                                                              */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/aabb.cpp; modified.

// The box algorithms of AABB.hpp: Godot's AABB (aabb.h, aabb.cpp) on GLM types. Negative sizes are
// not supported, as in Godot.
#include "AABB.hpp"

#include "Plane.hpp"

#include <utility>

namespace Runic::Math {

namespace {
constexpr int kAxes = 3;
// The parameter range a ray search starts from (Godot's ±1e20).
constexpr float kRayFar = 1e20f;
constexpr float kSegmentStart = 0.0f;
constexpr float kSegmentEnd = 1.0f;
constexpr float kMaxFaceNormal = 1.0f; // the normal component of a box face on the max side
constexpr float kMinFaceNormal = -1.0f;
} // namespace

bool AABB::HasPoint(const Vec3 &point) const {
    const Vec3 end = Max();
    for (int i = 0; i < kAxes; ++i) {
        if (point[i] < position[i] || point[i] > end[i]) {
            return false;
        }
    }
    return true;
}

bool AABB::Intersects(const AABB &other) const {
    const Vec3 end = Max();
    const Vec3 otherEnd = other.Max();
    for (int i = 0; i < kAxes; ++i) {
        if (position[i] >= otherEnd[i] || end[i] <= other.position[i]) {
            return false;
        }
    }
    return true;
}

bool AABB::IntersectsInclusive(const AABB &other) const {
    const Vec3 end = Max();
    const Vec3 otherEnd = other.Max();
    for (int i = 0; i < kAxes; ++i) {
        if (position[i] > otherEnd[i] || end[i] < other.position[i]) {
            return false;
        }
    }
    return true;
}

bool AABB::Encloses(const AABB &other) const {
    const Vec3 end = Max();
    const Vec3 otherEnd = other.Max();
    for (int i = 0; i < kAxes; ++i) {
        if (position[i] > other.position[i] || end[i] < otherEnd[i]) {
            return false;
        }
    }
    return true;
}

AABB AABB::Merged(const AABB &other) const {
    return FromMinMax(Math::Min(Min(), other.Min()), Math::Max(Max(), other.Max()));
}

AABB AABB::Expanded(const Vec3 &point) const {
    return FromMinMax(Math::Min(Min(), point), Math::Max(Max(), point));
}

AABB AABB::Grown(float by) const {
    const Vec3 grow(by);
    return {position - grow, size + grow + grow};
}

AABB AABB::Intersection(const AABB &other) const {
    const Vec3 srcMin = Min();
    const Vec3 srcMax = Max();
    const Vec3 dstMin = other.Min();
    const Vec3 dstMax = other.Max();
    Vec3 min{0.0f};
    Vec3 max{0.0f};
    for (int i = 0; i < kAxes; ++i) {
        if (srcMin[i] > dstMax[i] || srcMax[i] < dstMin[i]) {
            return AABB{};
        }
        min[i] = srcMin[i] > dstMin[i] ? srcMin[i] : dstMin[i];
        max[i] = srcMax[i] < dstMax[i] ? srcMax[i] : dstMax[i];
    }
    return FromMinMax(min, max);
}

Vec3 AABB::Support(const Vec3 &direction) const {
    Vec3 support = position;
    for (int i = 0; i < kAxes; ++i) {
        if (direction[i] > 0.0f) {
            support[i] += size[i];
        }
    }
    return support;
}

Vec3 AABB::Corner(int index) const {
    constexpr int kMaxX = 1 << 0;
    constexpr int kMaxY = 1 << 1;
    constexpr int kMaxZ = 1 << 2;
    const Vec3 end = Max();
    return {(index & kMaxX) ? end.x : position.x, (index & kMaxY) ? end.y : position.y,
            (index & kMaxZ) ? end.z : position.z};
}

std::optional<RayHit> AABB::IntersectRay(const Vec3 &origin, const Vec3 &direction) const {
    const Vec3 end = Max();
    float tmin = -kRayFar;
    float tmax = kRayFar;
    int axis = 0;
    for (int i = 0; i < kAxes; ++i) {
        if (direction[i] == 0.0f) {
            if (origin[i] < position[i] || origin[i] > end[i]) {
                return std::nullopt;
            }
            continue;
        }
        // The ray is not parallel to the planes of this axis.
        float t1 = (position[i] - origin[i]) / direction[i];
        float t2 = (end[i] - origin[i]) / direction[i];
        if (t1 > t2) {
            std::swap(t1, t2);
        }
        if (t1 >= tmin) {
            tmin = t1;
            axis = i;
        }
        if (t2 < tmax) {
            if (t2 < 0.0f) {
                return std::nullopt;
            }
            tmax = t2;
        }
        if (tmin > tmax) {
            return std::nullopt;
        }
    }
    RayHit hit;
    // A ray that starts inside reports the entry point behind its origin.
    hit.startedInside = tmin < 0.0f;
    hit.distance = tmin;
    hit.point = origin + direction * tmin;
    // Exactly on the face on the crossing axis, against float error.
    hit.point[axis] = direction[axis] >= 0.0f ? position[axis] : end[axis];
    hit.normal = Vec3(0.0f);
    hit.normal[axis] = direction[axis] >= 0.0f ? kMinFaceNormal : kMaxFaceNormal;
    return hit;
}

std::optional<RayHit> AABB::IntersectSegment(const Vec3 &from, const Vec3 &to) const {
    float min = kSegmentStart;
    float max = kSegmentEnd;
    int axis = 0;
    float sign = 0.0f;
    for (int i = 0; i < kAxes; ++i) {
        const float segFrom = from[i];
        const float segTo = to[i];
        const float boxBegin = position[i];
        const float boxEnd = boxBegin + size[i];
        float cmin = kSegmentStart;
        float cmax = kSegmentEnd;
        float csign = 0.0f;
        if (segFrom < segTo) {
            if (segFrom > boxEnd || segTo < boxBegin) {
                return std::nullopt;
            }
            const float length = segTo - segFrom;
            cmin = segFrom < boxBegin ? (boxBegin - segFrom) / length : kSegmentStart;
            cmax = segTo > boxEnd ? (boxEnd - segFrom) / length : kSegmentEnd;
            csign = kMinFaceNormal;
        } else {
            if (segTo > boxEnd || segFrom < boxBegin) {
                return std::nullopt;
            }
            const float length = segTo - segFrom;
            cmin = segFrom > boxEnd ? (boxEnd - segFrom) / length : kSegmentStart;
            cmax = segTo < boxBegin ? (boxBegin - segFrom) / length : kSegmentEnd;
            csign = kMaxFaceNormal;
        }
        if (cmin > min) {
            min = cmin;
            axis = i;
            sign = csign;
        }
        if (cmax < max) {
            max = cmax;
        }
        if (max < min) {
            return std::nullopt;
        }
    }
    RayHit hit;
    hit.distance = min;
    hit.point = from + (to - from) * min;
    hit.normal = Vec3(0.0f);
    hit.normal[axis] = sign;
    hit.startedInside = min == kSegmentStart && HasPoint(from);
    return hit;
}

bool AABB::IntersectsPlane(const Plane &plane) const {
    bool over = false;
    bool under = false;
    constexpr int kCorners = 8;
    for (int i = 0; i < kCorners; ++i) {
        if (plane.SignedDistance(Corner(i)) > 0.0f) {
            over = true;
        } else {
            under = true;
        }
    }
    return under && over;
}

} // namespace Runic::Math
