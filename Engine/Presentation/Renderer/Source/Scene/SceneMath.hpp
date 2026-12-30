#pragma once
/**************************************************************************/
/*  material_storage.h                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/projection.cpp, core/math/vector3.cpp, core/math/vector3.h, core/math/basis.cpp, core/math/transform_3d.h, core/math/transform_3d.cpp, core/math/aabb.h, core/math/plane.cpp, core/math/geometry_3d.cpp, core/math/math_funcs.h, core/math/color.h, core/math/projection.h, core/math/vector2.h, core/typedefs.h, servers/rendering/renderer_rd/storage_rd/material_storage.h; rewritten in Runic types.
// The math the scene renderer takes from Godot (REN-3), on Runic's Math types: Godot's Projection functions the
// renderer calls (perspective, orthogonal, frustum, depth correction, the TAA jitter, the light bias and atlas
// matrices, the z planes, the fov, the LOD multiplier, the planes, the endpoints and the half extents),
// Math::smoothstep, the octahedral normal encoding of its meshes and its decoding, the Basis axis-angle functions its
// mesh packing calls, the Vector3, Plane, Basis and Transform3D functions its culling calls (Godot's normalization,
// the planes' intersection, inverses, point and plane transforms, looking_at), Transform3D's box transform its mesh
// storage calls, the AABB functions its culling calls, Geometry3D's convex mesh points, the store_* functions that lay
// matrices out for its shaders, the Vogel disk of its shadow kernels, and Godot's MIN, MAX and CLAMP, Vector2's and
// Vector3's component-wise forms and Projection's point transform, which its occlusion culling calls. Each keeps
// Godot's arithmetic, its double steps included (REN-6 checkpoint 2, D157).
//
// A Godot Transform3D is a Math::Mat4 here (an affine matrix, column-major: columns 0..2 the basis
// columns, column 3 the origin); Godot's basis.rows[r][c] is m[c][r]. A Godot Projection is a
// Math::Mat4 with the same columns. These belong in Math when another module needs them (reported
// in ARCHITECTURE.md); REN-3 keeps them private to the Renderer.

#include "AABB.hpp"
#include "Basis.hpp"
#include "Color.hpp"
#include "Frustum.hpp"
#include "Math.hpp"
#include "Plane.hpp"
#include "Rect.hpp"

#include "Device/ErrorChecks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <vector>

namespace Runic::Renderer::Detail {

inline constexpr int kMatrixSize = 4;         // a Projection's columns and rows
inline constexpr int kBasisSize = 3;          // a Basis's columns and rows
inline constexpr int kFrustumCornerCount = 8; // what get_endpoints returns
inline constexpr float kHalf = 0.5f;          // the 0..1 remap of -1..1 values
inline constexpr double kHalfTurnDegrees = 180.0;
inline constexpr float kHalfTurnDegreesF = 180.0f;

// Godot's MIN, MAX and CLAMP (core/typedefs.h): in the operands' common type, and the first operand unless the
// comparison says otherwise, so they differ from std::min and std::max for +0 against -0 and for NaNs.
template <typename T, typename T2> constexpr auto Min(const T left, const T2 right) {
    return left < right ? left : right;
}
template <typename T, typename T2> constexpr auto Max(const T left, const T2 right) {
    return left > right ? left : right;
}
template <typename T, typename T2, typename T3> constexpr auto Clamp(const T value, const T2 min, const T3 max) {
    return value < min ? min : (value > max ? max : value);
}

// Vector3::clamp, Vector2::min, max, minf and maxf: Godot's CLAMP, MIN and MAX per component.
inline Math::Vec3 Clamped(const Math::Vec3 &v, const Math::Vec3 &min, const Math::Vec3 &max) {
    return {Clamp(v.x, min.x, max.x), Clamp(v.y, min.y, max.y), Clamp(v.z, min.z, max.z)};
}
inline Math::Vec2 MinOf(const Math::Vec2 &a, const Math::Vec2 &b) { return {Min(a.x, b.x), Min(a.y, b.y)}; }
inline Math::Vec2 MaxOf(const Math::Vec2 &a, const Math::Vec2 &b) { return {Max(a.x, b.x), Max(a.y, b.y)}; }
inline Math::Vec2 MinOf(const Math::Vec2 &a, float scalar) { return {Min(a.x, scalar), Min(a.y, scalar)}; }
inline Math::Vec2 MaxOf(const Math::Vec2 &a, float scalar) { return {Max(a.x, scalar), Max(a.y, scalar)}; }

// Math::deg_to_rad and rad_to_deg, Godot's two overloads: a float is multiplied by the factor computed in float
// ((float)PI / 180.0f), a double by the double factor.
inline float DegToRad(float degrees) { return degrees * (static_cast<float>(std::numbers::pi) / kHalfTurnDegreesF); }
inline double DegToRad(double degrees) { return degrees * (std::numbers::pi / kHalfTurnDegrees); }
inline float RadToDeg(float radians) { return radians * (kHalfTurnDegreesF / static_cast<float>(std::numbers::pi)); }
inline double RadToDeg(double radians) { return radians * (kHalfTurnDegrees / std::numbers::pi); }

// Godot's Math::snapped: value to the nearest multiple of step (none for a step of 0).
inline double Snapped(double value, double step) {
    return step != 0.0 ? std::floor(value / step + kHalf) * step : value;
}

// ---- Vector3, Basis and Transform3D ------------------------------------------------------------

// Vector3::normalized: divided by its length; a zero vector stays zero (GLM's normalize multiplies by the inverse
// square root, and gives NaNs for a zero vector).
inline Math::Vec3 Normalized(const Math::Vec3 &v) {
    const float lengthSquared = Math::LengthSquared(v);
    if (lengthSquared == 0.0f) {
        return Math::Vec3(0.0f);
    }
    const float length = std::sqrt(lengthSquared);
    return {v.x / length, v.y / length, v.z / length};
}

// Vector3's unary minus: each component negated, so a zero changes sign (GLM's computes 0 - v, which keeps +0).
inline Math::Vec3 Negated(const Math::Vec3 &v) { return {-v.x, -v.y, -v.z}; }

// Vector3::is_zero_approx.
inline bool IsZeroApprox(const Math::Vec3 &v) {
    return Math::IsZeroApprox(v.x) && Math::IsZeroApprox(v.y) && Math::IsZeroApprox(v.z);
}

// Vector3::get_any_perpendicular.
inline Math::Vec3 GetAnyPerpendicular(const Math::Vec3 &v) {
    // Return the any perpendicular vector by cross product with the Vector3.RIGHT or Vector3.UP,
    // whichever has the greater angle to the current vector with the sign of each element positive.
    // The only essence is "to avoid being parallel to the current vector", and there is no mathematical basis for
    // using Vector3.RIGHT and Vector3.UP, since it could be a different vector depending on the prior branching code
    // Math::abs(x) <= Math::abs(y) && Math::abs(x) <= Math::abs(z).
    // However, it would be reasonable to use any of the axes of the basis, as it is simpler to calculate.
    constexpr const char *kErrorArea = "scene math";
    RUNIC_ERR_FAIL_COND_V_MSG(IsZeroApprox(v), Math::Vec3(0.0f), "The Vector3 must not be zero.");
    return Normalized(Math::Cross(
        v, (std::abs(v.x) <= std::abs(v.y) && std::abs(v.x) <= std::abs(v.z)) ? Math::kUnitX : Math::kUnitY));
}

// Plane::normalize: the normal made unit and d divided alike; a zero normal makes the plane zero. Math's Plane does the
// same, compiled with the Engine's flags; this one is compiled with the Renderer's, Godot's (D157).
inline Math::Plane PlaneNormalized(const Math::Plane &plane) {
    const float l = Math::Length(plane.normal);
    if (l == 0) {
        return {Math::Vec3(0.0f), 0.0f};
    }
    return {plane.normal / l, plane.d / l};
}

// Plane::intersect_3: the point the three planes share; false when two of them are parallel (with the Renderer's flags,
// as PlaneNormalized).
inline bool PlaneIntersect3(const Math::Plane &plane0, const Math::Plane &plane1, const Math::Plane &plane2,
                            Math::Vec3 *rResult = nullptr) {
    const Math::Vec3 normal0 = plane0.normal;
    const Math::Vec3 normal1 = plane1.normal;
    const Math::Vec3 normal2 = plane2.normal;

    const float denom = Math::Dot(Math::Cross(normal0, normal1), normal2);

    if (Math::IsZeroApprox(denom)) {
        return false;
    }

    if (rResult) {
        *rResult = ((Math::Cross(normal1, normal2) * plane0.d) + (Math::Cross(normal2, normal0) * plane1.d) +
                    (Math::Cross(normal0, normal1) * plane2.d)) /
                   denom;
    }

    return true;
}

// A Transform3D's basis (the matrix's first three columns), and the matrix of a basis and an origin.
inline Math::Basis BasisOf(const Math::Mat4 &transform) {
    return Math::Basis::FromColumns(Math::Vec3(transform[0]), Math::Vec3(transform[1]), Math::Vec3(transform[2]));
}

inline Math::Mat4 TransformOf(const Math::Basis &basis, const Math::Vec3 &origin) {
    Math::Mat4 transform(1.0f);
    for (int i = 0; i < kBasisSize; i++) {
        transform[i] = Math::Vec4(basis.Column(i), 0.0f);
    }
    transform[3] = Math::Vec4(origin, 1.0f);
    return transform;
}

// Basis::inverse (its cofactors). Godot's MATH_CHECKS test runs in every build (D27): a basis whose determinant is 0
// logs Godot's error and stays as it is, as Godot's invert leaves it.
inline Math::Basis BasisInverse(const Math::Basis &basis) {
    constexpr const char *kErrorArea = "scene math";
    const auto &rows = basis.rows;
    const auto cofac = [&rows](int row1, int col1, int row2, int col2) {
        return rows[row1][col1] * rows[row2][col2] - rows[row1][col2] * rows[row2][col1];
    };
    const float co[kBasisSize] = {cofac(1, 1, 2, 2), cofac(1, 2, 2, 0), cofac(1, 0, 2, 1)};
    const float det = rows[0][0] * co[0] + rows[0][1] * co[1] + rows[0][2] * co[2];
    RUNIC_ERR_FAIL_COND_V(det == 0, basis);
    const float s = 1.0f / det;
    return Math::Basis::FromRows({co[0] * s, cofac(0, 2, 2, 1) * s, cofac(0, 1, 1, 2) * s},
                                 {co[1] * s, cofac(0, 0, 2, 2) * s, cofac(0, 2, 1, 0) * s},
                                 {co[2] * s, cofac(0, 1, 2, 0) * s, cofac(0, 0, 1, 1) * s});
}

// Transform3D::xform of a point: each basis row's dot product, then the origin (GLM's matrix product sums in another
// order).
inline Math::Vec3 Xform(const Math::Mat4 &transform, const Math::Vec3 &point) {
    return {Math::Dot(Math::Vec3(transform[0][0], transform[1][0], transform[2][0]), point) + transform[3][0],
            Math::Dot(Math::Vec3(transform[0][1], transform[1][1], transform[2][1]), point) + transform[3][1],
            Math::Dot(Math::Vec3(transform[0][2], transform[1][2], transform[2][2]), point) + transform[3][2]};
}

// Transform3D::xform_fast of a plane: a point of the plane moved, the normal by the basis's inverse transpose.
inline Math::Plane XformPlaneFast(const Math::Mat4 &transform, const Math::Plane &plane,
                                  const Math::Basis &basisInverseTranspose) {
    // Transform a single point on the plane.
    Math::Vec3 point = plane.normal * plane.d;
    point = Xform(transform, point);

    // Use inverse transpose for correct normals with non-uniform scaling.
    Math::Vec3 normal = basisInverseTranspose.Transform(plane.normal);
    normal = Normalized(normal);

    const float d = Math::Dot(normal, point);
    return {normal, d};
}

// Transform3D::xform of a plane.
inline Math::Plane XformPlane(const Math::Mat4 &transform, const Math::Plane &plane) {
    const Math::Basis b = BasisInverse(BasisOf(transform)).Transposed();
    return XformPlaneFast(transform, plane, b);
}

// Transform3D::inverse: the basis transposed, which inverts a rotation only.
inline Math::Mat4 TransformInverse(const Math::Mat4 &transform) {
    // FIXME: this function assumes the basis is a rotation matrix, with no scaling.
    // Transform3D::affine_inverse can handle matrices with scaling, so GDScript should eventually use that.
    const Math::Basis basis = BasisOf(transform).Transposed();
    return TransformOf(basis, basis.Transform(Negated(Math::Vec3(transform[3]))));
}

// Transform3D::affine_inverse: the basis inverted (any scale), the origin moved by it.
inline Math::Mat4 AffineInverse(const Math::Mat4 &transform) {
    const Math::Basis basis = BasisInverse(BasisOf(transform));
    return TransformOf(basis, basis.Transform(Negated(Math::Vec3(transform[3]))));
}

// Transform3D::orthonormalized: Basis::orthonormalize (Gram-Schmidt, x first) with Godot's normalization; the origin
// stays.
inline Math::Mat4 Orthonormalized(const Math::Mat4 &transform) {
    // Orthonormalizable check is done in Vector3 class below.
    // Gram-Schmidt Process:

    Math::Vec3 x(transform[0]);
    Math::Vec3 y(transform[1]);
    Math::Vec3 z(transform[2]);

    x = Normalized(x);
    y = (y - x * (Math::Dot(x, y)));
    y = Normalized(y);
    z = (z - x * (Math::Dot(x, z)) - y * (Math::Dot(y, z)));
    z = Normalized(z);

    Math::Mat4 result = transform;
    result[0] = Math::Vec4(x, 0.0f);
    result[1] = Math::Vec4(y, 0.0f);
    result[2] = Math::Vec4(z, 0.0f);
    return result;
}

// Basis::looking_at: -Z toward target (+Z when useModelFront), +X to up's right. Godot's MATH_CHECKS tests run in every
// build (D27).
inline Math::Basis BasisLookingAt(const Math::Vec3 &target, const Math::Vec3 &up, bool useModelFront = false) {
    constexpr const char *kErrorArea = "scene math";
    RUNIC_ERR_FAIL_COND_V_MSG(IsZeroApprox(target), Math::Basis(), "The target vector can't be zero.");
    RUNIC_ERR_FAIL_COND_V_MSG(IsZeroApprox(up), Math::Basis(), "The up vector can't be zero.");
    Math::Vec3 vZ = Normalized(target);
    if (!useModelFront) {
        vZ = Negated(vZ);
    }
    Math::Vec3 vX = Math::Cross(up, vZ);
    if (IsZeroApprox(vX)) {
        RUNIC_WARN_PRINT("Target and up vectors are colinear. This is not advised as it may cause unwanted rotation "
                         "around local Z axis.");
        vX = GetAnyPerpendicular(up); // Vectors are almost parallel.
    }
    vX = Normalized(vX);
    const Math::Vec3 vY = Math::Cross(vZ, vX);

    return Math::Basis::FromColumns(vX, vY, vZ);
}

// Transform3D::looking_at: the transform with its basis turned toward target, its origin kept.
inline Math::Mat4 LookingAt(const Math::Mat4 &transform, const Math::Vec3 &target, const Math::Vec3 &up,
                            bool useModelFront = false) {
    constexpr const char *kErrorArea = "scene math";
    const Math::Vec3 origin(transform[3]);
    RUNIC_ERR_FAIL_COND_V_MSG(Math::IsEqualApprox(origin, target), Math::Mat4(1.0f),
                              "The transform's origin and target can't be equal.");
    return TransformOf(BasisLookingAt(target - origin, up, useModelFront), origin);
}

// Transform3D::set_look_at: the transform moved to eye and turned toward target; left as it is when they are equal.
inline void SetLookAt(Math::Mat4 &transform, const Math::Vec3 &eye, const Math::Vec3 &target, const Math::Vec3 &up,
                      bool useModelFront = false) {
    constexpr const char *kErrorArea = "scene math";
    RUNIC_ERR_FAIL_COND_MSG(Math::IsEqualApprox(eye, target), "The eye and target vectors can't be equal.");
    transform = TransformOf(BasisLookingAt(target - eye, up, useModelFront), eye);
}

// ---- Projection -------------------------------------------------------------------------------

// set_depth_correction: OpenGL clip space (-1..1, y up) to Vulkan's (0..1, reversed when reverseZ,
// y flipped when flipY).
inline Math::Mat4 DepthCorrection(bool flipY, bool reverseZ = true, bool remapZ = true) {
    constexpr float kReversedRemap = -0.5f;
    constexpr float kReversed = -1.0f;
    constexpr float kFlipped = -1.0f;
    Math::Mat4 m(1.0f);
    m[1][1] = flipY ? kFlipped : 1.0f;
    m[2][2] = remapZ ? (reverseZ ? kReversedRemap : kHalf) : (reverseZ ? kReversed : 1.0f);
    m[3][2] = remapZ ? kHalf : 0.0f;
    return m;
}

// add_jitter_offset: moves the projection by a TAA jitter, in clip space.
inline void AddJitterOffset(Math::Mat4 &m, const Math::Vec2 &offset) {
    m[3][0] += offset.x;
    m[3][1] += offset.y;
}

// set_light_bias: clip space to 0..1 texture space.
inline Math::Mat4 LightBias() {
    Math::Mat4 m(kHalf);
    m[0][1] = m[0][2] = m[0][3] = 0.0f;
    m[1][0] = m[1][2] = m[1][3] = 0.0f;
    m[2][0] = m[2][1] = m[2][3] = 0.0f;
    m[3] = Math::Vec4(kHalf, kHalf, kHalf, 1.0f);
    return m;
}

// set_light_atlas_rect: 0..1 texture space into a rectangle of the atlas.
inline Math::Mat4 LightAtlasRect(const Math::Rect &rect) {
    Math::Mat4 m(1.0f);
    m[0][0] = rect.size.x;
    m[1][1] = rect.size.y;
    m[3][0] = rect.position.x;
    m[3][1] = rect.position.y;
    return m;
}

// get_fovy: the vertical fov of a horizontal one at an aspect; from the half angle on, Godot computes in double.
inline float FovY(float fovXDegrees, float aspect) {
    return static_cast<float>(RadToDeg(std::atan(aspect * std::tan(DegToRad(fovXDegrees) * 0.5)) * 2.0));
}

// set_perspective (the matrix is identity when the arguments are degenerate, as Godot's is left).
inline Math::Mat4 Perspective(float fovYDegrees, float aspect, float zNear, float zFar, bool flipFov = false) {
    if (flipFov) {
        fovYDegrees = FovY(fovYDegrees, static_cast<float>(1.0 / aspect));
    }
    const float radians = static_cast<float>(DegToRad(fovYDegrees / 2.0)); // in double, as Godot's
    const float deltaZ = zFar - zNear;
    const float sine = std::sin(radians);
    Math::Mat4 m(1.0f);
    if (deltaZ == 0.0f || sine == 0.0f || aspect == 0.0f) {
        return m;
    }
    const float cotangent = std::cos(radians) / sine;
    m[0][0] = cotangent / aspect;
    m[1][1] = cotangent;
    m[2][2] = -(zFar + zNear) / deltaZ;
    m[2][3] = -1.0f;
    m[3][2] = -2.0f * zNear * zFar / deltaZ;
    m[3][3] = 0.0f;
    return m;
}

// set_orthogonal(left, right, bottom, top, near, far).
inline Math::Mat4 Orthogonal(float left, float right, float bottom, float top, float zNear, float zFar) {
    Math::Mat4 m(1.0f);
    m[0][0] = 2.0f / (right - left);
    m[3][0] = -((right + left) / (right - left));
    m[1][1] = 2.0f / (top - bottom);
    m[3][1] = -((top + bottom) / (top - bottom));
    m[2][2] = -2.0f / (zFar - zNear);
    m[3][2] = -((zFar + zNear) / (zFar - zNear));
    m[3][3] = 1.0f;
    return m;
}

// set_orthogonal(size, aspect, near, far, flip_fov): size is the height, or the width when flipFov.
inline Math::Mat4 OrthogonalAspect(float size, float aspect, float zNear, float zFar, bool flipFov) {
    if (!flipFov) {
        size *= aspect;
    }
    return Orthogonal(-size / 2, +size / 2, -size / aspect / 2, +size / aspect / 2, zNear, zFar);
}

// set_frustum(left, right, bottom, top, near, far): an off-center perspective. On an empty side Godot logs its error
// and leaves the matrix as it was: the identity, for the new projection every caller sets.
inline Math::Mat4 FrustumProjection(float left, float right, float bottom, float top, float zNear, float zFar) {
    constexpr const char *kErrorArea = "scene math";
    Math::Mat4 m(1.0f);
    RUNIC_ERR_FAIL_COND_V(right <= left, m);
    RUNIC_ERR_FAIL_COND_V(top <= bottom, m);
    RUNIC_ERR_FAIL_COND_V(zFar <= zNear, m);

    const float x = 2 * zNear / (right - left);
    const float y = 2 * zNear / (top - bottom);

    const float a = (right + left) / (right - left);
    const float b = (top + bottom) / (top - bottom);
    const float c = -(zFar + zNear) / (zFar - zNear);
    const float d = -2 * zFar * zNear / (zFar - zNear);

    m = Math::Mat4(0.0f);
    m[0][0] = x;
    m[1][1] = y;
    m[2][0] = a;
    m[2][1] = b;
    m[2][2] = c;
    m[2][3] = -1;
    m[3][2] = d;
    return m;
}

// set_frustum(size, aspect, offset, near, far, flip_fov): size is the height, or the width when flipFov.
inline Math::Mat4 FrustumProjectionAspect(float size, float aspect, const Math::Vec2 &offset, float zNear, float zFar,
                                          bool flipFov) {
    if (!flipFov) {
        size *= aspect;
    }
    return FrustumProjection(-size / 2 + offset.x, +size / 2 + offset.x, -size / aspect / 2 + offset.y,
                             +size / aspect / 2 + offset.y, zNear, zFar);
}

inline float ZFar(const Math::Mat4 &m) { return (m[3][3] - m[3][2]) / (m[2][3] - m[2][2]); }
inline float ZNear(const Math::Mat4 &m) { return (m[3][3] + m[3][2]) / (m[2][3] + m[2][2]); }
inline float Aspect(const Math::Mat4 &m) { return m[1][1] / m[0][0]; }

// get_fov: the horizontal fov in degrees.
inline float Fov(const Math::Mat4 &m) {
    if (m[2][0] == 0.0f) {
        return RadToDeg(2.0f * std::atan2(1.0f, m[0][0]));
    }
    const float right = std::atan2(m[2][0] + 1.0f, m[0][0]);
    const float left = std::atan2(m[2][0] - 1.0f, m[0][0]);
    return RadToDeg(right - left);
}

// is_orthogonal: the projection has no perspective divide.
inline bool IsOrthogonal(const Math::Mat4 &m) { return m[2][3] == 0.0f; }

// Projection::xform of a point: the columns' sums, divided by w.
inline Math::Vec3 ProjectionXform(const Math::Mat4 &m, const Math::Vec3 &v) {
    Math::Vec3 ret;
    ret.x = m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z + m[3][0];
    ret.y = m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z + m[3][1];
    ret.z = m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z + m[3][2];
    const float w = m[0][3] * v.x + m[1][3] * v.y + m[2][3] * v.z + m[3][3];
    return ret / w;
}

// get_viewport_half_extents: the near plane's half width and height.
inline Math::Vec2 ViewportHalfExtents(const Math::Mat4 &m) {
    // NOTE: This assumes a symmetrical frustum, i.e. that :
    // - the matrix is a projection across z-axis (i.e. is invertible and columns[0][1], [0][3], [1][0] and [1][3] == 0)
    // - the projection plane is rectangular (i.e. columns[0][2] and [1][2] == 0 if columns[2][3] != 0)
    // - there is no offset / skew (i.e. columns[2][0] == columns[2][1] == 0)
    const float w = -ZNear(m) * m[2][3] + m[3][3];
    return {w / m[0][0], w / m[1][1]};
}

// get_lod_multiplier: what a distance is multiplied by to compare a mesh's LOD error with the screen (4.8: the
// projection's width at a distance of 1).
inline float LodMultiplier(const Math::Mat4 &m) { return 2 / m[0][0]; }

// Math::smoothstep (core/math/math_funcs.h), its float form: the Hermite step from 0 at from to 1 at to.
constexpr float Smoothstep(float from, float to, float s) {
    if (Math::IsEqualApprox(from, to)) {
        if (from <= to) [[likely]] {
            return s <= from ? 0.0f : 1.0f;
        } else {
            return s <= to ? 1.0f : 0.0f;
        }
    }
    float t = std::clamp((s - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Projection::Planes: the order get_projection_planes gives its planes in.
enum ProjectionPlane : int {
    kPlaneNear,
    kPlaneFar,
    kPlaneLeft,
    kPlaneTop,
    kPlaneRight,
    kPlaneBottom,
    kProjectionPlaneCount
};

// get_projection_planes: the six planes of the projection, their normals outward, moved by transform.
inline std::array<Math::Plane, kProjectionPlaneCount> ProjectionPlanes(const Math::Mat4 &projection,
                                                                       const Math::Mat4 &transform) {
    /** Fast Plane Extraction from combined modelview/projection matrices.
     * References:
     * https://web.archive.org/web/20011221205252/https://www.markmorley.com/opengl/frustumculling.html
     * https://web.archive.org/web/20061020020112/https://www2.ravensoft.com/users/ggribb/plane%20extraction.pdf
     */

    std::array<Math::Plane, kProjectionPlaneCount> planes;

    const float *matrix = &projection[0][0];

    // Each plane: its normal turned outward, normalized, then moved by the transform.
    const auto place = [&transform](Math::Plane newPlane) {
        newPlane.normal = Negated(newPlane.normal);
        newPlane = PlaneNormalized(newPlane);
        return XformPlane(transform, newPlane);
    };

    ///////--- Near Plane ---///////
    planes[kPlaneNear] =
        place({{matrix[3] + matrix[2], matrix[7] + matrix[6], matrix[11] + matrix[10]}, matrix[15] + matrix[14]});

    ///////--- Far Plane ---///////
    planes[kPlaneFar] =
        place({{matrix[3] - matrix[2], matrix[7] - matrix[6], matrix[11] - matrix[10]}, matrix[15] - matrix[14]});

    ///////--- Left Plane ---///////
    planes[kPlaneLeft] =
        place({{matrix[3] + matrix[0], matrix[7] + matrix[4], matrix[11] + matrix[8]}, matrix[15] + matrix[12]});

    ///////--- Top Plane ---///////
    planes[kPlaneTop] =
        place({{matrix[3] - matrix[1], matrix[7] - matrix[5], matrix[11] - matrix[9]}, matrix[15] - matrix[13]});

    ///////--- Right Plane ---///////
    planes[kPlaneRight] =
        place({{matrix[3] - matrix[0], matrix[7] - matrix[4], matrix[11] - matrix[8]}, matrix[15] - matrix[12]});

    ///////--- Bottom Plane ---///////
    planes[kPlaneBottom] =
        place({{matrix[3] + matrix[1], matrix[7] + matrix[5], matrix[11] + matrix[9]}, matrix[15] + matrix[13]});

    return planes;
}

// get_endpoints: the frustum's eight corners, each where three of its planes meet (far then near; left top, left
// bottom, right top, right bottom), moved by transform; false, with Godot's error, when two of them are parallel.
inline bool Endpoints(const Math::Mat4 &projection, const Math::Mat4 &transform,
                      std::array<Math::Vec3, kFrustumCornerCount> &points) {
    constexpr const char *kErrorArea = "scene math";
    constexpr int kPlanesPerCorner = 3;
    const std::array<Math::Plane, kProjectionPlaneCount> planes = ProjectionPlanes(projection, Math::Mat4(1.0f));
    constexpr ProjectionPlane kIntersections[kFrustumCornerCount][kPlanesPerCorner] = {
        {kPlaneFar, kPlaneLeft, kPlaneTop},   {kPlaneFar, kPlaneLeft, kPlaneBottom},
        {kPlaneFar, kPlaneRight, kPlaneTop},  {kPlaneFar, kPlaneRight, kPlaneBottom},
        {kPlaneNear, kPlaneLeft, kPlaneTop},  {kPlaneNear, kPlaneLeft, kPlaneBottom},
        {kPlaneNear, kPlaneRight, kPlaneTop}, {kPlaneNear, kPlaneRight, kPlaneBottom},
    };

    for (int i = 0; i < kFrustumCornerCount; i++) {
        Math::Vec3 point(0.0f);
        const Math::Plane a = planes[kIntersections[i][0]];
        const Math::Plane b = planes[kIntersections[i][1]];
        const Math::Plane c = planes[kIntersections[i][2]];
        const bool res = PlaneIntersect3(a, b, c, &point);
        RUNIC_ERR_FAIL_COND_V(!res, false);
        points[i] = Xform(transform, point);
    }

    return true;
}

// ---- Math (math_funcs.h) ----------------------------------------------------------------------

// Math::lerp: from + (to - from) * weight, Godot's rounding (GLM's mix rounds differently).
template <typename T, typename W> constexpr T Lerp(const T &from, const T &to, W weight) {
    return from + (to - from) * weight;
}

// ---- Vector3 ----------------------------------------------------------------------------------

// octahedron_encode: a unit vector to 0..1 octahedral coordinates.
inline Math::Vec2 OctahedronEncode(Math::Vec3 n) {
    n /= std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
    Math::Vec2 o;
    if (n.z >= 0.0f) {
        o = {n.x, n.y};
    } else {
        o.x = (1.0f - std::abs(n.y)) * (n.x >= 0.0f ? 1.0f : -1.0f);
        o.y = (1.0f - std::abs(n.x)) * (n.y >= 0.0f ? 1.0f : -1.0f);
    }
    return o * kHalf + kHalf;
}

// octahedron_tangent_encode: the tangent's octahedral coordinates, the binormal's sign in y's half.
inline Math::Vec2 OctahedronTangentEncode(const Math::Vec3 &tangent, float sign) {
    constexpr float kBias = 1.0f / 32767.0f;
    Math::Vec2 res = OctahedronEncode(tangent);
    res.y = std::max(res.y, kBias);
    res.y = res.y * kHalf + kHalf;
    res.y = sign >= 0.0f ? res.y : 1.0f - res.y;
    return res;
}

// octahedron_decode: 0..1 octahedral coordinates back to a unit vector.
inline Math::Vec3 OctahedronDecode(const Math::Vec2 &oct) {
    const Math::Vec2 f(oct.x * 2.0f - 1.0f, oct.y * 2.0f - 1.0f);
    Math::Vec3 n(f.x, f.y, 1.0f - std::abs(f.x) - std::abs(f.y));
    const float t = std::clamp(-n.z, 0.0f, 1.0f);
    n.x += n.x >= 0 ? -t : t;
    n.y += n.y >= 0 ? -t : t;
    return Math::Normalize(n);
}

// octahedron_tangent_decode: the tangent, and the binormal's sign from y's half.
inline Math::Vec3 OctahedronTangentDecode(const Math::Vec2 &oct, float *sign) {
    Math::Vec2 octCompressed = oct;
    octCompressed.y = octCompressed.y * 2 - 1;
    *sign = octCompressed.y >= 0.0f ? 1.0f : -1.0f;
    octCompressed.y = std::abs(octCompressed.y);
    const Math::Vec3 res = OctahedronDecode(octCompressed);
    return res;
}

// ---- Basis ------------------------------------------------------------------------------------

// Godot's Math::SQRT12 (the square root of one half).
inline constexpr float kSqrt12 = 0.7071067811865475244008443621048490f;
// Godot's UNIT_EPSILON: how far from 1 a length may be and still count as normalized.
inline constexpr float kUnitEpsilon = 0.001f;

// Basis::is_diagonal.
inline bool IsDiagonal(const Math::Basis &basis) {
    return Math::IsZeroApprox(basis.rows[0][1]) && Math::IsZeroApprox(basis.rows[0][2]) &&
           Math::IsZeroApprox(basis.rows[1][0]) && Math::IsZeroApprox(basis.rows[1][2]) &&
           Math::IsZeroApprox(basis.rows[2][0]) && Math::IsZeroApprox(basis.rows[2][1]);
}

// Basis::get_axis_angle: the axis and angle of a rotation (a scaled basis is a valid input, as Godot says).
inline void GetAxisAngle(const Math::Basis &basis, Math::Vec3 &axis, float &angle) {
    const auto &rows = basis.rows;
    float x, y, z; // Variables for result.
    if (Math::IsZeroApprox(rows[0][1] - rows[1][0]) && Math::IsZeroApprox(rows[0][2] - rows[2][0]) &&
        Math::IsZeroApprox(rows[1][2] - rows[2][1])) {
        // Singularity found.
        // First check for identity matrix which must have +1 for all terms in leading diagonal and zero in other terms.
        if (IsDiagonal(basis) && (std::abs(rows[0][0] + rows[1][1] + rows[2][2] - 3) < 3 * Math::kEpsilon)) {
            // This singularity is identity matrix so angle = 0.
            axis = Math::Vec3(0, 1, 0);
            angle = 0;
            return;
        }
        // Otherwise this singularity is angle = 180.
        const float xx = (rows[0][0] + 1) / 2;
        const float yy = (rows[1][1] + 1) / 2;
        const float zz = (rows[2][2] + 1) / 2;
        const float xy = (rows[0][1] + rows[1][0]) / 4;
        const float xz = (rows[0][2] + rows[2][0]) / 4;
        const float yz = (rows[1][2] + rows[2][1]) / 4;

        if ((xx > yy) && (xx > zz)) { // rows[0][0] is the largest diagonal term.
            if (xx < Math::kEpsilon) {
                x = 0;
                y = kSqrt12;
                z = kSqrt12;
            } else {
                x = std::sqrt(xx);
                y = xy / x;
                z = xz / x;
            }
        } else if (yy > zz) { // rows[1][1] is the largest diagonal term.
            if (yy < Math::kEpsilon) {
                x = kSqrt12;
                y = 0;
                z = kSqrt12;
            } else {
                y = std::sqrt(yy);
                x = xy / y;
                z = yz / y;
            }
        } else { // rows[2][2] is the largest diagonal term so base result on this.
            if (zz < Math::kEpsilon) {
                x = kSqrt12;
                y = kSqrt12;
                z = 0;
            } else {
                z = std::sqrt(zz);
                x = xz / z;
                y = yz / z;
            }
        }
        axis = Math::Vec3(x, y, z);
        angle = Math::kPi;
        return;
    }
    // As we have reached here there are no singularities so we can handle normally.
    double s = std::sqrt((rows[2][1] - rows[1][2]) * (rows[2][1] - rows[1][2]) +
                         (rows[0][2] - rows[2][0]) * (rows[0][2] - rows[2][0]) +
                         (rows[1][0] - rows[0][1]) * (rows[1][0] - rows[0][1])); // Used to normalize.

    if (std::abs(s) < Math::kEpsilon) {
        // Prevent divide by zero, should not happen if matrix is orthogonal and should be caught by singularity test
        // above.
        s = 1;
    }

    x = float((rows[2][1] - rows[1][2]) / s);
    y = float((rows[0][2] - rows[2][0]) / s);
    z = float((rows[1][0] - rows[0][1]) / s);

    axis = Math::Vec3(x, y, z);
    // acos does clamping (Godot's Math::acos clamps its argument to -1..1).
    angle = std::acos(std::clamp((rows[0][0] + rows[1][1] + rows[2][2] - 1) / 2, -1.0f, 1.0f));
}

// Basis(axis, angle), Basis::set_axis_angle: the rotation about a normalized axis. Godot's MATH_CHECKS test of the
// axis runs in every build (D27): an axis that is not normalized logs Godot's error and gives the identity, as a failed
// check leaves Godot's default basis.
inline Math::Basis BasisFromAxisAngle(const Math::Vec3 &axis, float angle) {
    constexpr const char *kErrorArea = "scene math";
    Math::Basis basis;
    RUNIC_ERR_FAIL_COND_V_MSG(!Math::IsEqualApprox(Math::LengthSquared(axis), 1.0f, kUnitEpsilon), basis,
                              std::format("The axis Vector3 ({}, {}, {}) must be normalized.", axis.x, axis.y, axis.z));
    auto &rows = basis.rows;
    const Math::Vec3 axisSq(axis.x * axis.x, axis.y * axis.y, axis.z * axis.z);
    const float cosine = std::cos(angle);
    rows[0][0] = axisSq.x + cosine * (1.0f - axisSq.x);
    rows[1][1] = axisSq.y + cosine * (1.0f - axisSq.y);
    rows[2][2] = axisSq.z + cosine * (1.0f - axisSq.z);

    const float sine = std::sin(angle);
    const float t = 1 - cosine;

    float xyzt = axis.x * axis.y * t;
    float zyxs = axis.z * sine;
    rows[0][1] = xyzt - zyxs;
    rows[1][0] = xyzt + zyxs;

    xyzt = axis.x * axis.z * t;
    zyxs = axis.y * sine;
    rows[0][2] = xyzt + zyxs;
    rows[2][0] = xyzt - zyxs;

    xyzt = axis.y * axis.z * t;
    zyxs = axis.x * sine;
    rows[1][2] = xyzt - zyxs;
    rows[2][1] = xyzt + zyxs;
    return basis;
}

// ---- Transform3D ------------------------------------------------------------------------------

// Transform3D::xform(const AABB &): the bounds of a box under a transform given as Godot's basis rows and origin.
inline Math::AABB XformAabb(const Math::Basis &basis, const Math::Vec3 &origin, const Math::AABB &aabb) {
    /* https://dev.theomader.com/transform-bounding-boxes/ */
    const Math::Vec3 min = aabb.position;
    const Math::Vec3 max = aabb.position + aabb.size;
    Math::Vec3 tmin, tmax;
    for (int i = 0; i < 3; i++) {
        tmin[i] = tmax[i] = origin[i];
        for (int j = 0; j < 3; j++) {
            const float e = basis.rows[i][j] * min[j];
            const float f = basis.rows[i][j] * max[j];
            if (e < f) {
                tmin[i] += e;
                tmax[i] += f;
            } else {
                tmin[i] += f;
                tmax[i] += e;
            }
        }
    }
    Math::AABB rAabb;
    rAabb.position = tmin;
    rAabb.size = tmax - tmin;
    return rAabb;
}

// Color::srgb_to_linear on one channel, in Godot's arithmetic (Color.hpp).
inline float SrgbToLinear(float c) { return Color::SrgbToLinear(c); }

inline Math::Vec3 SrgbToLinear(const Math::Vec3 &c) {
    return {SrgbToLinear(c.x), SrgbToLinear(c.y), SrgbToLinear(c.z)};
}

// Color::srgb_to_linear on a color: its alpha is kept.
inline Math::Vec4 SrgbToLinear(const Math::Vec4 &c) {
    return {SrgbToLinear(c.x), SrgbToLinear(c.y), SrgbToLinear(c.z), c.w};
}

// ---- MaterialStorage's store_* ----------------------------------------------------------------

// store_camera: a projection's 16 values, column by column.
inline void StoreCamera(const Math::Mat4 &m, float *out) {
    for (int i = 0; i < kMatrixSize; i++) {
        for (int j = 0; j < kMatrixSize; j++) {
            out[i * kMatrixSize + j] = m[i][j];
        }
    }
}

// store_transform: an affine transform as a mat4 (the basis columns, then the origin).
inline void StoreTransform(const Math::Mat4 &m, float *out) {
    for (int c = 0; c < kBasisSize; c++) {
        out[c * kMatrixSize + 0] = m[c][0];
        out[c * kMatrixSize + 1] = m[c][1];
        out[c * kMatrixSize + 2] = m[c][2];
        out[c * kMatrixSize + 3] = 0.0f;
    }
    constexpr int kOrigin = kBasisSize * kMatrixSize; // the fourth column
    out[kOrigin + 0] = m[3][0];
    out[kOrigin + 1] = m[3][1];
    out[kOrigin + 2] = m[3][2];
    out[kOrigin + 3] = 1.0f;
}

// store_basis_3x4: a basis as three padded columns (Godot writes it as store_transform_3x3 does).
inline void StoreBasis3x4(const Math::Mat3 &m, float *out) {
    for (int c = 0; c < kBasisSize; c++) {
        out[c * kMatrixSize + 0] = m[c][0];
        out[c * kMatrixSize + 1] = m[c][1];
        out[c * kMatrixSize + 2] = m[c][2];
        out[c * kMatrixSize + 3] = 0.0f;
    }
}

// store_transform_3x3: a basis as three padded columns.
inline void StoreTransform3x3(const Math::Mat3 &m, float *out) {
    for (int c = 0; c < kBasisSize; c++) {
        out[c * kMatrixSize + 0] = m[c][0];
        out[c * kMatrixSize + 1] = m[c][1];
        out[c * kMatrixSize + 2] = m[c][2];
        out[c * kMatrixSize + 3] = 0.0f;
    }
}

// store_transform_transposed_3x4: the basis rows, each followed by the origin's component (a
// GLSL mat3x4 the shaders transpose back), kTransform3x4Floats floats.
inline constexpr int kTransform3x4Floats = kBasisSize * kMatrixSize;
inline void StoreTransformTransposed3x4(const Math::Mat4 &m, float *out) {
    for (int r = 0; r < kBasisSize; r++) {
        out[r * kMatrixSize + 0] = m[0][r];
        out[r * kMatrixSize + 1] = m[1][r];
        out[r * kMatrixSize + 2] = m[2][r];
        out[r * kMatrixSize + 3] = m[3][r];
    }
}

// store_soft_shadow_kernel: a shadow kernel's 128 floats (32 vec4s), as they are.
inline constexpr int kSoftShadowKernelFloats = 128;
inline void StoreSoftShadowKernel(const float *kernel, float *out) {
    for (int i = 0; i < kSoftShadowKernelFloats; i++) {
        out[i] = kernel[i];
    }
}

// ---- AABB (aabb.h) ---------------------------------------------------------------------------

// has_surface: a side longer than zero (a flat or a linear box has one).
inline bool HasSurface(const Math::AABB &aabb) {
    return aabb.size.x > 0.0f || aabb.size.y > 0.0f || aabb.size.z > 0.0f;
}

// get_longest_axis_size.
inline float LongestAxisSize(const Math::AABB &aabb) {
    float maxSize = aabb.size.x;

    if (aabb.size.y > maxSize) {
        maxSize = aabb.size.y;
    }

    if (aabb.size.z > maxSize) {
        maxSize = aabb.size.z;
    }

    return maxSize;
}

// grow_by: every face pushed out by amount; the size grows by twice the amount (Math's Grown adds the amount twice,
// which can round apart).
inline void GrowBy(Math::AABB &aabb, float amount) {
    aabb.position.x -= amount;
    aabb.position.y -= amount;
    aabb.position.z -= amount;
    aabb.size.x += 2.0f * amount;
    aabb.size.y += 2.0f * amount;
    aabb.size.z += 2.0f * amount;
}

// project_range_in_plane: the box's extent along the plane's normal, as distances from the plane.
inline void ProjectRangeInPlane(const Math::AABB &aabb, const Math::Plane &plane, float &rMin, float &rMax) {
    const Math::Vec3 halfExtents(aabb.size.x * 0.5f, aabb.size.y * 0.5f, aabb.size.z * 0.5f);
    const Math::Vec3 center(aabb.position.x + halfExtents.x, aabb.position.y + halfExtents.y,
                            aabb.position.z + halfExtents.z);

    const float length = Math::Dot(Math::Abs(plane.normal), halfExtents);
    const float distance = plane.SignedDistance(center);
    rMin = distance - length;
    rMax = distance + length;
}

// Math::fposmodp: the remainder of x by y, never negative (and never a negative zero).
inline float FposModP(float x, float y) {
    float value = std::fmod(x, y);
    if (value < 0) {
        value += y;
    }
    value += 0.0f;
    return value;
}

// quantize: the box's corners moved out to the multiples of unit around them.
inline void Quantize(Math::AABB &aabb, float unit) {
    Math::Vec3 &position = aabb.position;
    Math::Vec3 &size = aabb.size;
    size += position;

    position.x -= FposModP(position.x, unit);
    position.y -= FposModP(position.y, unit);
    position.z -= FposModP(position.z, unit);

    size.x -= FposModP(size.x, unit);
    size.y -= FposModP(size.y, unit);
    size.z -= FposModP(size.z, unit);

    size.x += unit;
    size.y += unit;
    size.z += unit;

    size -= position;
}

inline Math::AABB Quantized(const Math::AABB &aabb, float unit) {
    Math::AABB ret = aabb;
    Quantize(ret, unit);
    return ret;
}

// ---- Geometry3D (geometry_3d.cpp) -------------------------------------------------------------

// compute_convex_mesh_points: the corners of the convex shape the planes bound (each normal pointing out).
inline std::vector<Math::Vec3> ComputeConvexMeshPoints(const Math::Plane *planes, int planeCount) {
    std::vector<Math::Vec3> points;

    // Iterate through every unique combination of any three planes.
    for (int i = planeCount - 1; i >= 0; i--) {
        for (int j = i - 1; j >= 0; j--) {
            for (int k = j - 1; k >= 0; k--) {
                // Find the point where these planes all cross over (if they
                // do at all).
                Math::Vec3 convexShapePoint(0.0f);
                if (PlaneIntersect3(planes[i], planes[j], planes[k], &convexShapePoint)) {
                    // See if any *other* plane excludes this point because it's
                    // on the wrong side.
                    bool excluded = false;
                    for (int n = 0; n < planeCount; n++) {
                        if (n != i && n != j && n != k) {
                            const float dp = Math::Dot(planes[n].normal, convexShapePoint);
                            if (dp - planes[n].d > Math::kEpsilon) {
                                excluded = true;
                                break;
                            }
                        }
                    }

                    // Only add the point if it passed all tests.
                    if (!excluded) {
                        points.push_back(convexShapePoint);
                    }
                }
            }
        }
    }

    return points;
}

// RendererSceneRenderRD's get_vogel_disk: sample i of count at (x, y) of kernel's vec4 i.
inline void VogelDisk(float *kernel, int count) {
    constexpr float kGoldenAngle = 2.4f;
    constexpr int kComponents = 4;
    for (int i = 0; i < count; i++) {
        const float r = std::sqrt(float(i) + kHalf) / std::sqrt(float(count));
        const float theta = float(i) * kGoldenAngle;
        kernel[i * kComponents] = std::cos(theta) * r;
        kernel[i * kComponents + 1] = std::sin(theta) * r;
    }
}

} // namespace Runic::Renderer::Detail
