/**************************************************************************/
/*  math_funcs.h                                                          */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/math/math_funcs.h; modified.

// The out-of-line functions of Math.hpp. IsEqualApprox is Godot's is_equal_approx; ComposeTransform
// is not derived.
#include "Math.hpp"

#include <cmath>

namespace Runic::Math {

Mat4 ComposeTransform(const Vec3 &translation, const Quat &rotation, const Vec3 &scale) {
    const Mat3 r = ToMat3(rotation);
    Mat4 m(r[0][0] * scale.x, r[0][1] * scale.x, r[0][2] * scale.x, 0.0f, //
           r[1][0] * scale.y, r[1][1] * scale.y, r[1][2] * scale.y, 0.0f, //
           r[2][0] * scale.z, r[2][1] * scale.z, r[2][2] * scale.z, 0.0f, //
           translation.x, translation.y, translation.z, 1.0f);
    return m;
}

bool IsEqualApprox(float a, float b) {
    // Exact equality first, so infinities compare equal.
    if (a == b) {
        return true;
    }
    float tolerance = kEpsilon * std::abs(a);
    if (tolerance < kEpsilon) {
        tolerance = kEpsilon;
    }
    return std::abs(a - b) < tolerance;
}

bool IsEqualApprox(const Vec3 &a, const Vec3 &b) {
    return IsEqualApprox(a.x, b.x) && IsEqualApprox(a.y, b.y) && IsEqualApprox(a.z, b.z);
}

} // namespace Runic::Math
