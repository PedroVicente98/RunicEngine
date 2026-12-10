#pragma once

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

#include "AABB.hpp"
#include "Math.hpp"
#include "Plane.hpp"

#include <array>

namespace Runic::Math {

// The clip-space depth range a projection maps to: GLM's default (OpenGL, -1..1) or Vulkan's 0..1.
enum class ClipDepth { MinusOneToOne, ZeroToOne };

// A view volume as six planes whose normals point outward (Godot's convention), so a point is
// inside when it is above none of them.
struct Frustum {
    enum PlaneIndex : int { kNear, kFar, kLeft, kTop, kRight, kBottom, kPlaneCount };
    std::array<Plane, kPlaneCount> planes{};

    // The planes of a view-projection matrix (projection * view), in the space the view matrix
    // maps from: world space for a world view, camera space for a projection alone. Godot's fast
    // plane extraction (Gribb and Hartmann).
    static Frustum FromViewProjection(const Mat4 &viewProjection, ClipDepth depth);

    bool Contains(const Vec3 &point) const;    // borders included
    // Conservative: false only when the box lies wholly outside one plane, or wholly beyond one
    // side of the frustum's corners on an axis (Godot's intersects_convex_shape).
    bool Intersects(const AABB &box) const;
    // The eight corners: near then far, each bottom-left, bottom-right, top-left, top-right.
    std::array<Vec3, 8> Corners() const;
};

} // namespace Runic::Math
