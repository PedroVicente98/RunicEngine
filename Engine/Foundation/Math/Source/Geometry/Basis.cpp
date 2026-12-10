/**************************************************************************/
/*  basis.cpp                                                             */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/basis.cpp; modified.

// The basis algorithms of Basis.hpp: Godot's Basis (basis.h, basis.cpp), still stored as rows, on
// GLM types; ToMat3 and FromMat3 are the only places rows meet GLM's columns.
#include "Basis.hpp"

#include <cmath>

namespace Runic::Math {

namespace {
constexpr int kAxes = 3;
}

Basis Basis::FromColumns(const Vec3 &x, const Vec3 &y, const Vec3 &z) {
    return FromRows({x.x, y.x, z.x}, {x.y, y.y, z.y}, {x.z, y.z, z.z});
}

Basis Basis::FromMat3(const Mat3 &m) { return FromColumns(m[0], m[1], m[2]); }

Mat3 Basis::ToMat3() const { return Mat3(Column(0), Column(1), Column(2)); }

// Godot's set_quaternion.
Basis Basis::FromQuat(const Quat &q) {
    const float d = Dot(q, q);
    const float s = 2.0f / d;
    const float xs = q.x * s, ys = q.y * s, zs = q.z * s;
    const float wx = q.w * xs, wy = q.w * ys, wz = q.w * zs;
    const float xx = q.x * xs, xy = q.x * ys, xz = q.x * zs;
    const float yy = q.y * ys, yz = q.y * zs, zz = q.z * zs;
    return FromRows({1.0f - (yy + zz), xy - wz, xz + wy}, //
                    {xy + wz, 1.0f - (xx + zz), yz - wx}, //
                    {xz - wy, yz + wx, 1.0f - (xx + yy)});
}

// Godot's set_quaternion_scale: the diagonal scale, then the rotation applied on the left. The
// columns of R scaled by S, written out.
Basis Basis::FromQuatScale(const Quat &q, const Vec3 &scale) {
    Basis b = FromQuat(q);
    for (int r = 0; r < kAxes; ++r) {
        b.rows[r] *= scale;
    }
    return b;
}

Basis Basis::FromScale(const Vec3 &scale) {
    return FromRows({scale.x, 0.0f, 0.0f}, {0.0f, scale.y, 0.0f}, {0.0f, 0.0f, scale.z});
}

// Godot's get_quaternion.
Quat Basis::ToQuat() const {
    const float trace = rows[0][0] + rows[1][1] + rows[2][2];
    float temp[4];
    constexpr int kW = 3;
    if (trace > 0.0f) {
        float s = std::sqrt(trace + 1.0f);
        temp[kW] = s * 0.5f;
        s = 0.5f / s;
        temp[0] = (rows[2][1] - rows[1][2]) * s;
        temp[1] = (rows[0][2] - rows[2][0]) * s;
        temp[2] = (rows[1][0] - rows[0][1]) * s;
    } else {
        const int i = rows[0][0] < rows[1][1] ? (rows[1][1] < rows[2][2] ? 2 : 1)
                                              : (rows[0][0] < rows[2][2] ? 2 : 0);
        const int j = (i + 1) % kAxes;
        const int k = (i + 2) % kAxes;
        float s = std::sqrt(rows[i][i] - rows[j][j] - rows[k][k] + 1.0f);
        temp[i] = s * 0.5f;
        s = 0.5f / s;
        temp[kW] = (rows[k][j] - rows[j][k]) * s;
        temp[j] = (rows[j][i] + rows[i][j]) * s;
        temp[k] = (rows[k][i] + rows[i][k]) * s;
    }
    return Quat(temp[kW], temp[0], temp[1], temp[2]);
}

// Godot's get_scale: the column lengths, signed by the determinant.
Vec3 Basis::Scale() const {
    const float sign = Determinant() < 0.0f ? -1.0f : 1.0f;
    return Vec3(Length(Column(0)), Length(Column(1)), Length(Column(2))) * sign;
}

float Basis::Determinant() const {
    return rows[0][0] * (rows[1][1] * rows[2][2] - rows[2][1] * rows[1][2]) -
           rows[1][0] * (rows[0][1] * rows[2][2] - rows[2][1] * rows[0][2]) +
           rows[2][0] * (rows[0][1] * rows[1][2] - rows[1][1] * rows[0][2]);
}

// Godot's xform_inv.
Vec3 Basis::TransformTransposed(const Vec3 &v) const {
    return {Dot(Column(0), v), Dot(Column(1), v), Dot(Column(2), v)};
}

Basis Basis::Transposed() const { return FromColumns(rows[0], rows[1], rows[2]); }

// Godot's invert (cofactors).
Basis Basis::Inverse() const {
    const auto cofac = [this](int row1, int col1, int row2, int col2) {
        return rows[row1][col1] * rows[row2][col2] - rows[row1][col2] * rows[row2][col1];
    };
    const float co[3] = {cofac(1, 1, 2, 2), cofac(1, 2, 2, 0), cofac(1, 0, 2, 1)};
    const float det = rows[0][0] * co[0] + rows[0][1] * co[1] + rows[0][2] * co[2];
    const float s = 1.0f / det;
    return FromRows({co[0] * s, cofac(0, 2, 2, 1) * s, cofac(0, 1, 1, 2) * s},
                    {co[1] * s, cofac(0, 0, 2, 2) * s, cofac(0, 2, 1, 0) * s},
                    {co[2] * s, cofac(0, 1, 2, 0) * s, cofac(0, 0, 1, 1) * s});
}

// Godot's orthonormalize (Gram-Schmidt).
Basis Basis::Orthonormalized() const {
    Vec3 x = Normalize(Column(0));
    Vec3 y = Normalize(Column(1) - x * Dot(x, Column(1)));
    Vec3 z = Normalize(Column(2) - x * Dot(x, Column(2)) - y * Dot(y, Column(2)));
    return FromColumns(x, y, z);
}

// Godot's operator*: rows of a times columns of b.
Basis operator*(const Basis &a, const Basis &b) {
    return Basis::FromRows({Dot(a.rows[0], b.Column(0)), Dot(a.rows[0], b.Column(1)), Dot(a.rows[0], b.Column(2))},
                           {Dot(a.rows[1], b.Column(0)), Dot(a.rows[1], b.Column(1)), Dot(a.rows[1], b.Column(2))},
                           {Dot(a.rows[2], b.Column(0)), Dot(a.rows[2], b.Column(1)), Dot(a.rows[2], b.Column(2))});
}

} // namespace Runic::Math
