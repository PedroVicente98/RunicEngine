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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/projection.cpp, core/math/vector3.cpp, core/math/basis.cpp, core/math/transform_3d.h, core/math/math_funcs.h, core/math/color.h, servers/rendering/renderer_rd/storage_rd/material_storage.h; rewritten in Runic types.
// The math the scene renderer takes from Godot (REN-3), on Runic's Math types: Godot's Projection functions the
// renderer calls (perspective, orthogonal, depth correction, the TAA jitter, the light bias and atlas matrices, the z
// planes, the fov, the LOD multiplier), Math::smoothstep, the octahedral normal encoding of its meshes and its
// decoding, the Basis axis-angle functions its mesh packing calls, Transform3D's box transform its mesh storage calls,
// the store_* functions that lay matrices out for its shaders, and the Vogel disk of its shadow kernels.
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
#include "Rect.hpp"

#include "Device/ErrorChecks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>

namespace Runic::Renderer::Detail {

inline constexpr int kMatrixSize = 4;         // a Projection's columns and rows
inline constexpr int kBasisSize = 3;          // a Basis's columns and rows
inline constexpr int kFrustumCornerCount = 8; // what get_endpoints returns
inline constexpr float kHalf = 0.5f;          // the 0..1 remap of -1..1 values
inline constexpr float kHalfTurnDegrees = 180.0f;

inline float DegToRad(float degrees) { return degrees * (Math::kPi / kHalfTurnDegrees); }
inline float RadToDeg(float radians) { return radians * (kHalfTurnDegrees / Math::kPi); }

// Godot's Math::snapped: value to the nearest multiple of step (none for a step of 0).
inline double Snapped(double value, double step) {
    return step != 0.0 ? std::floor(value / step + kHalf) * step : value;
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

// get_fovy: the vertical fov of a horizontal one at an aspect.
inline float FovY(float fovXDegrees, float aspect) {
    return RadToDeg(std::atan(aspect * std::tan(DegToRad(fovXDegrees) * kHalf)) * 2.0f);
}

// set_perspective (the matrix is identity when the arguments are degenerate, as Godot's is left).
inline Math::Mat4 Perspective(float fovYDegrees, float aspect, float zNear, float zFar, bool flipFov = false) {
    if (flipFov) {
        fovYDegrees = FovY(fovYDegrees, 1.0f / aspect);
    }
    const float radians = DegToRad(fovYDegrees / 2.0f);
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

// get_endpoints: the frustum's eight corners, moved by transform (Godot's order differs; its
// callers only take their center, extent and projections).
inline std::array<Math::Vec3, kFrustumCornerCount> Endpoints(const Math::Mat4 &projection,
                                                             const Math::Mat4 &transform) {
    const Math::Frustum frustum = Math::Frustum::FromViewProjection(projection, Math::ClipDepth::MinusOneToOne);
    std::array<Math::Vec3, kFrustumCornerCount> corners = frustum.Corners();
    for (Math::Vec3 &corner : corners) {
        corner = Math::TransformPoint(transform, corner);
    }
    return corners;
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

// Godot's affine_inverse.
inline Math::Mat4 AffineInverse(const Math::Mat4 &m) {
    const Math::Mat3 basis = Math::Inverse(Math::Mat3(m));
    Math::Mat4 inverse(basis);
    inverse[3] = Math::Vec4(basis * -Math::Vec3(m[3]), 1.0f);
    return inverse;
}

// orthonormalize (Gram-Schmidt, x first, as Godot's Basis does).
inline Math::Mat4 Orthonormalized(const Math::Mat4 &m) {
    Math::Vec3 x(m[0]);
    Math::Vec3 y(m[1]);
    Math::Vec3 z(m[2]);
    x = Math::Normalize(x);
    y = Math::Normalize(y - x * Math::Dot(x, y));
    z = Math::Normalize(z - x * Math::Dot(x, z) - y * Math::Dot(y, z));
    Math::Mat4 result(1.0f);
    result[0] = Math::Vec4(x, 0.0f);
    result[1] = Math::Vec4(y, 0.0f);
    result[2] = Math::Vec4(z, 0.0f);
    result[3] = m[3];
    return result;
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
