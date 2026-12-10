#pragma once

/**************************************************************************/
/*  basis.h                                                               */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/basis.h; modified.

#include "Math.hpp"

#include <array>

namespace Runic::Math {

// How a matrix type stores its numbers.
enum class StorageOrder { Rows, Columns };

// A 3×3 rotation-and-scale as Godot keeps it: three ROWS. Code derived from Godot reads and writes
// rows[i][j] (row i, column j) exactly as Godot's Basis did; everything else converts once with
// ToMat3 / FromMat3, since GLM's Mat3 stores columns. A vector is transformed as Basis * v (the
// columns are the images of the axes, as in GLM).
struct Basis {
    static constexpr StorageOrder kStorage = StorageOrder::Rows;

    std::array<Vec3, 3> rows{kUnitX, kUnitY, kUnitZ};

    static Basis FromRows(const Vec3 &r0, const Vec3 &r1, const Vec3 &r2) { return {{r0, r1, r2}}; }
    static Basis FromColumns(const Vec3 &x, const Vec3 &y, const Vec3 &z);
    static Basis FromMat3(const Mat3 &m);
    static Basis FromQuat(const Quat &q);
    static Basis FromQuatScale(const Quat &q, const Vec3 &scale); // rotation after scale: R * S
    static Basis FromScale(const Vec3 &scale);

    Mat3 ToMat3() const;
    // The rotation of a basis that is one (orthonormal, determinant 1); see Orthonormalized.
    Quat ToQuat() const;

    Vec3 Column(int index) const { return {rows[0][index], rows[1][index], rows[2][index]}; }
    Vec3 Scale() const; // the length of each column, signed by the determinant
    float Determinant() const;
    Vec3 Transform(const Vec3 &v) const { return {Dot(rows[0], v), Dot(rows[1], v), Dot(rows[2], v)}; }
    // The transpose applied: the inverse transform of a pure rotation.
    Vec3 TransformTransposed(const Vec3 &v) const;
    Basis Transposed() const;
    Basis Inverse() const; // the determinant must not be zero
    Basis Orthonormalized() const; // Gram-Schmidt over the columns, x first

    friend Basis operator*(const Basis &a, const Basis &b);
    friend bool operator==(const Basis &, const Basis &) = default;
};

} // namespace Runic::Math
