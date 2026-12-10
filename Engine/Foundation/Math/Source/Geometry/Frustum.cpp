/**************************************************************************/
/*  projection.cpp                                                        */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/projection.cpp; modified.

// The frustum of Frustum.hpp: Godot's plane extraction (Projection::get_projection_planes, after
// Gribb and Hartmann) and Godot's box test (AABB::intersects_convex_shape, aabb.h), on GLM types.
// Godot's Projection stores columns as GLM does, so the coefficients read the same elements.
#include "Frustum.hpp"

#include <optional>

namespace Runic::Math {

namespace {

constexpr int kAxes = 3;
constexpr int kW = 3; // the row of a projection matrix that yields clip w

// Row `row` of a column-major matrix, as plane coefficients (a, b, c, d) of a·x + b·y + c·z + d.
Vec4 Row(const Mat4 &m, int row) { return {m[0][row], m[1][row], m[2][row], m[3][row]}; }

// Coefficients whose positive side is inside, to Godot's plane with an outward unit normal.
Plane OutwardPlane(const Vec4 &inside) {
    return Plane{-Vec3(inside), inside.w}.Normalized();
}

} // namespace

Frustum Frustum::FromViewProjection(const Mat4 &viewProjection, ClipDepth depth) {
    constexpr int kX = 0;
    constexpr int kY = 1;
    constexpr int kZ = 2;
    const Vec4 w = Row(viewProjection, kW);
    const Vec4 x = Row(viewProjection, kX);
    const Vec4 y = Row(viewProjection, kY);
    const Vec4 z = Row(viewProjection, kZ);
    Frustum f;
    // Near: -w <= z (OpenGL range) or 0 <= z (Vulkan range); far: z <= w in both.
    f.planes[kNear] = OutwardPlane(depth == ClipDepth::ZeroToOne ? z : w + z);
    f.planes[kFar] = OutwardPlane(w - z);
    f.planes[kLeft] = OutwardPlane(w + x);
    f.planes[kTop] = OutwardPlane(w - y);
    f.planes[kRight] = OutwardPlane(w - x);
    f.planes[kBottom] = OutwardPlane(w + y);
    return f;
}

bool Frustum::Contains(const Vec3 &point) const {
    for (const Plane &plane : planes) {
        if (plane.IsPointAbove(point)) {
            return false;
        }
    }
    return true;
}

bool Frustum::Intersects(const AABB &box) const {
    const Vec3 halfExtents = box.HalfExtents();
    const Vec3 center = box.Center();
    // The box's corner furthest inside each plane: if even that one is above it, the box is out.
    for (const Plane &plane : planes) {
        Vec3 point(plane.normal.x > 0.0f ? -halfExtents.x : halfExtents.x,
                   plane.normal.y > 0.0f ? -halfExtents.y : halfExtents.y,
                   plane.normal.z > 0.0f ? -halfExtents.z : halfExtents.z);
        point += center;
        if (plane.IsPointAbove(point)) {
            return false;
        }
    }
    // Then the frustum's corners must not all lie beyond one side of the box on an axis.
    const std::array<Vec3, 8> corners = Corners();
    for (int k = 0; k < kAxes; ++k) {
        int beyondMax = 0;
        int beyondMin = 0;
        for (const Vec3 &corner : corners) {
            if (corner[k] > center[k] + halfExtents[k]) {
                ++beyondMax;
            }
            if (corner[k] < center[k] - halfExtents[k]) {
                ++beyondMin;
            }
        }
        const int count = static_cast<int>(corners.size());
        if (beyondMin == count || beyondMax == count) {
            return false;
        }
    }
    return true;
}

std::array<Vec3, 8> Frustum::Corners() const {
    const auto corner = [this](int depthPlane, int sidePlane, int heightPlane) {
        return Plane::Intersect3(planes[depthPlane], planes[sidePlane], planes[heightPlane])
            .value_or(Vec3(0.0f));
    };
    return {corner(kNear, kLeft, kBottom), corner(kNear, kRight, kBottom),
            corner(kNear, kLeft, kTop),    corner(kNear, kRight, kTop),
            corner(kFar, kLeft, kBottom),  corner(kFar, kRight, kBottom),
            corner(kFar, kLeft, kTop),     corner(kFar, kRight, kTop)};
}

} // namespace Runic::Math
