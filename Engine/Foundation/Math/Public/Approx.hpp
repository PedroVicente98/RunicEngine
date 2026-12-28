#pragma once

/**************************************************************************/
/*  math_funcs.h                                                          */
/*  aabb.h                                                                */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/math_funcs.h; modified.

// Approximate comparison (MATH-1, constexpr since MATH-2): Godot's is_equal_approx and
// is_zero_approx, constexpr as Godot 4.8 made them, on its constexpr abs. Math.hpp includes this
// header, so every user of Math.hpp has them.
#include "Math.hpp"

namespace Runic::Math {

namespace Detail {
// Godot 4.8's constexpr abs: a zero of either sign gives +0.
constexpr float ApproxAbs(float value) { return value == 0.0f ? 0.0f : (value < 0.0f ? -value : value); }
} // namespace Detail

// Within kEpsilon, scaled by the larger magnitude; equal values (infinities included) always match.
constexpr bool IsEqualApprox(float a, float b) {
    // Exact equality first, so infinities compare equal.
    if (a == b) {
        return true;
    }
    float tolerance = kEpsilon * Detail::ApproxAbs(a);
    if (tolerance < kEpsilon) {
        tolerance = kEpsilon;
    }
    return Detail::ApproxAbs(a - b) < tolerance;
}

// Within the given tolerance, unscaled.
constexpr bool IsEqualApprox(float a, float b, float tolerance) {
    if (a == b) {
        return true;
    }
    return Detail::ApproxAbs(a - b) < tolerance;
}

constexpr bool IsZeroApprox(float a) { return Detail::ApproxAbs(a) < kEpsilon; }

constexpr bool IsEqualApprox(const Vec3 &a, const Vec3 &b) {
    return IsEqualApprox(a.x, b.x) && IsEqualApprox(a.y, b.y) && IsEqualApprox(a.z, b.z);
}

constexpr bool IsEqualApprox(const Vec2 &a, const Vec2 &b) {
    return IsEqualApprox(a.x, b.x) && IsEqualApprox(a.y, b.y);
}

} // namespace Runic::Math
