/**************************************************************************/
/*  transform_interpolator.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/transform_interpolator.cpp; rewritten in Runic types.
#include "Scene/TransformInterpolator.hpp"

#include "Scene/SceneMath.hpp"

#include <cmath>

namespace Runic::Renderer::Detail {

namespace {

// _test_basis's tolerance on the axes' squared lengths, the smallest it slerps and its determinant tolerance.
constexpr float kAxisLengthTolerance = 0.001f;
constexpr float kSmallestAxisLengthSquared = 0.00001f;
constexpr float kDeterminantTolerance = 0.01f;
// interpolate_basis_linear's smallest axis.
constexpr float kSmallestAxis = 0.0001f;
// _basis_is_orthogonal_any_scale's smallest cross product and its dot product threshold.
constexpr float kSmallestCross = 0.001f;
constexpr float kOrthogonalDot = 0.9995f;
// Godot's Quaternion(x, y, z, w) as Math::Quat(w, x, y, z).
Math::Quat Quaternion(float x, float y, float z, float w) { return Math::Quat(w, x, y, z); }
// Basis::set_column.
void SetColumn(Math::Basis &basis, int index, const Math::Vec3 &value) {
    basis.rows[0][index] = value.x;
    basis.rows[1][index] = value.y;
    basis.rows[2][index] = value.z;
}
// Basis::lerp.
Math::Basis BasisLerp(const Math::Basis &from, const Math::Basis &to, float weight) {
    Math::Basis b;
    b.rows[0] = Lerp(from.rows[0], to.rows[0], weight);
    b.rows[1] = Lerp(from.rows[1], to.rows[1], weight);
    b.rows[2] = Lerp(from.rows[2], to.rows[2], weight);

    return b;
}

} // namespace

void TransformInterpolator::InterpolateTransform3d(const Transform3D &prev, const Transform3D &curr,
                                                   Transform3D &result, float fraction) {
    result.origin = prev.origin + ((curr.origin - prev.origin) * fraction);
    InterpolateBasis(prev.basis, curr.basis, result.basis, fraction);
}

void TransformInterpolator::InterpolateBasis(const Math::Basis &prev, const Math::Basis &curr, Math::Basis &result,
                                             float fraction) {
    const Method method = FindMethod(prev, curr);
    InterpolateBasisViaMethod(prev, curr, result, fraction, method);
}

void TransformInterpolator::InterpolateTransform3dViaMethod(const Transform3D &prev, const Transform3D &curr,
                                                            Transform3D &result, float fraction, Method method) {
    result.origin = prev.origin + ((curr.origin - prev.origin) * fraction);
    InterpolateBasisViaMethod(prev.basis, curr.basis, result.basis, fraction, method);
}

void TransformInterpolator::InterpolateBasisViaMethod(const Math::Basis &prev, const Math::Basis &curr,
                                                      Math::Basis &result, float fraction, Method method) {
    switch (method) {
    default: {
        InterpolateBasisLinear(prev, curr, result, fraction);
    } break;
    case INTERP_SLERP: {
        result = BasisSlerpUnchecked(prev, curr, fraction);
    } break;
    case INTERP_SCALED_SLERP: {
        InterpolateBasisScaledSlerp(prev, curr, result, fraction);
    } break;
    }
}

Math::Quat TransformInterpolator::BasisToQuatUnchecked(const Math::Basis &basis) {
    const Math::Basis m = basis;
    const float trace = m.rows[0][0] + m.rows[1][1] + m.rows[2][2];
    float temp[4];

    if (trace > 0.0) {
        float s = std::sqrt(trace + 1.0f);
        temp[3] = (s * 0.5f);
        s = 0.5f / s;

        temp[0] = ((m.rows[2][1] - m.rows[1][2]) * s);
        temp[1] = ((m.rows[0][2] - m.rows[2][0]) * s);
        temp[2] = ((m.rows[1][0] - m.rows[0][1]) * s);
    } else {
        const int i =
            m.rows[0][0] < m.rows[1][1] ? (m.rows[1][1] < m.rows[2][2] ? 2 : 1) : (m.rows[0][0] < m.rows[2][2] ? 2 : 0);
        const int j = (i + 1) % 3;
        const int k = (i + 2) % 3;

        float s = std::sqrt(m.rows[i][i] - m.rows[j][j] - m.rows[k][k] + 1.0f);
        temp[i] = s * 0.5f;
        s = 0.5f / s;

        temp[3] = (m.rows[k][j] - m.rows[j][k]) * s;
        temp[j] = (m.rows[j][i] + m.rows[i][j]) * s;
        temp[k] = (m.rows[k][i] + m.rows[i][k]) * s;
    }

    return Quaternion(temp[0], temp[1], temp[2], temp[3]);
}

Math::Quat TransformInterpolator::QuatSlerpUnchecked(const Math::Quat &from, const Math::Quat &to, float fraction) {
    Math::Quat to1;
    float omega, cosom, sinom, scale0, scale1;

    // Calculate cosine.
    cosom = Math::Dot(from, to);

    // Adjust signs (if necessary)
    if (cosom < 0.0f) {
        cosom = -cosom;
        to1.x = -to.x;
        to1.y = -to.y;
        to1.z = -to.z;
        to1.w = -to.w;
    } else {
        to1.x = to.x;
        to1.y = to.y;
        to1.z = to.z;
        to1.w = to.w;
    }

    // Calculate coefficients.

    // This check could possibly be removed as we dealt with this
    // case in the find_method() function, but is left for safety, it probably
    // isn't a bottleneck.
    if ((1.0f - cosom) > Math::kEpsilon) {
        // standard case (slerp)
        omega = std::acos(cosom);
        sinom = std::sin(omega);
        scale0 = std::sin((1.0f - fraction) * omega) / sinom;
        scale1 = std::sin(fraction * omega) / sinom;
    } else {
        // "from" and "to" quaternions are very close
        //  ... so we can do a linear interpolation
        scale0 = 1.0f - fraction;
        scale1 = fraction;
    }
    // Calculate final values.
    return Quaternion(scale0 * from.x + scale1 * to1.x, scale0 * from.y + scale1 * to1.y,
                      scale0 * from.z + scale1 * to1.z, scale0 * from.w + scale1 * to1.w);
}

Math::Basis TransformInterpolator::BasisSlerpUnchecked(Math::Basis from, Math::Basis to, float fraction) {
    const Math::Quat fromQuat = BasisToQuatUnchecked(from);
    const Math::Quat toQuat = BasisToQuatUnchecked(to);

    const Math::Basis b = Math::Basis::FromQuat(QuatSlerpUnchecked(fromQuat, toQuat, fraction));
    return b;
}

void TransformInterpolator::InterpolateBasisScaledSlerp(Math::Basis prev, Math::Basis curr, Math::Basis &result,
                                                        float fraction) {
    // Normalize both and find lengths.
    const Math::Vec3 lengthsPrev = BasisOrthonormalize(prev);
    const Math::Vec3 lengthsCurr = BasisOrthonormalize(curr);

    result = BasisSlerpUnchecked(prev, curr, fraction);

    // Now the result is unit length basis, we need to scale.
    const Math::Vec3 lengthsLerped = lengthsPrev + ((lengthsCurr - lengthsPrev) * fraction);

    // Keep a note that the column / row order of the basis is weird,
    // so keep an eye for bugs with this.
    result.rows[0] *= lengthsLerped;
    result.rows[1] *= lengthsLerped;
    result.rows[2] *= lengthsLerped;
}

void TransformInterpolator::InterpolateBasisLinear(const Math::Basis &prev, const Math::Basis &curr,
                                                   Math::Basis &result, float fraction) {
    // Interpolate basis.
    result = BasisLerp(prev, curr, fraction);

    // It turns out we need to guard against zero scale basis.
    // This is kind of silly, as we should probably fix the bugs elsewhere in Godot that can't deal with
    // zero scale, but until that time...
    for (int n = 0; n < 3; n++) {
        Math::Vec3 &axis = result.rows[n];

        // Not ok, this could cause errors due to bugs elsewhere,
        // so we will bodge set this to a small value.
        constexpr float kSmallestSquared = kSmallestAxis * kSmallestAxis;
        if (Math::LengthSquared(axis) < kSmallestSquared) {
            // Setting a different component to the smallest
            // helps prevent the situation where all the axes are pointing in the same direction,
            // which could be a problem for e.g. cross products...
            axis[n] = kSmallestAxis;
        }
    }
}

// Returns length.
float TransformInterpolator::Vec3Normalize(Math::Vec3 &vec) {
    const float lengthsq = Math::LengthSquared(vec);
    if (lengthsq == 0.0f) {
        vec.x = vec.y = vec.z = 0.0f;
        return 0.0f;
    }
    const float length = std::sqrt(lengthsq);
    vec.x /= length;
    vec.y /= length;
    vec.z /= length;
    return length;
}

// Returns lengths.
Math::Vec3 TransformInterpolator::BasisOrthonormalize(Math::Basis &basis) {
    // Gram-Schmidt Process.

    Math::Vec3 x = basis.Column(0);
    Math::Vec3 y = basis.Column(1);
    Math::Vec3 z = basis.Column(2);

    Math::Vec3 lengths;

    lengths.x = Vec3Normalize(x);
    y = (y - x * (Math::Dot(x, y)));
    lengths.y = Vec3Normalize(y);
    z = (z - x * (Math::Dot(x, z)) - y * (Math::Dot(y, z)));
    lengths.z = Vec3Normalize(z);

    SetColumn(basis, 0, x);
    SetColumn(basis, 1, y);
    SetColumn(basis, 2, z);

    return lengths;
}

TransformInterpolator::Method TransformInterpolator::TestBasis(Math::Basis basis, bool neededNormalize,
                                                               Math::Quat &quat) {
    // Axis lengths.
    Math::Vec3 al = Math::Vec3(Math::LengthSquared(basis.Column(0)), Math::LengthSquared(basis.Column(1)),
                               Math::LengthSquared(basis.Column(2)));

    // Non unit scale?
    if (neededNormalize || !Vec3IsEqualApprox(al, Math::Vec3(1.0, 1.0, 1.0), kAxisLengthTolerance)) {
        // If the basis is not normalized (at least approximately), it will fail the checks needed for slerp.
        // So we try to detect a scaled (but not sheared) basis, which we *can* slerp by normalizing first,
        // and lerping the scales separately.

        // If any of the axes are really small, it is unlikely to be a valid rotation, or is scaled too small to deal
        // with float error.
        if ((al.x < kSmallestAxisLengthSquared) || (al.y < kSmallestAxisLengthSquared) ||
            (al.z < kSmallestAxisLengthSquared)) {
            return INTERP_LERP;
        }

        // Normalize the basis.
        Math::Basis normBasis = basis;

        al.x = std::sqrt(al.x);
        al.y = std::sqrt(al.y);
        al.z = std::sqrt(al.z);

        SetColumn(normBasis, 0, normBasis.Column(0) / al.x);
        SetColumn(normBasis, 1, normBasis.Column(1) / al.y);
        SetColumn(normBasis, 2, normBasis.Column(2) / al.z);

        // This doesn't appear necessary, as the later checks will catch it.
        // if (!_basis_is_orthogonal_any_scale(norm_basis)) {
        // return INTERP_LERP;
        // }

        basis = normBasis;

        // Orthonormalize not necessary as normal normalization(!) works if the
        // axes are orthonormal.
        // p_basis.orthonormalize();

        // If we needed to normalize one of the two bases, we will need to normalize both,
        // regardless of whether the 2nd needs it, just to make sure it takes the path to return
        // INTERP_SCALED_LERP on the 2nd call of _test_basis.
        neededNormalize = true;
    }

    // Apply less stringent tests than the built in slerp, the standard Godot slerp
    // is too susceptible to float error to be useful.
    const float det = basis.Determinant();
    if (!Math::IsEqualApprox(det, 1, kDeterminantTolerance)) {
        return INTERP_LERP;
    }

    if (!BasisIsOrthogonal(basis)) {
        return INTERP_LERP;
    }

    // TODO: This could possibly be less stringent too, check this.
    quat = BasisToQuatUnchecked(basis);
    if (!Math::IsEqualApprox(Math::Dot(quat, quat), 1, kUnitEpsilon)) { // Quaternion::is_normalized
        return INTERP_LERP;
    }

    return neededNormalize ? INTERP_SCALED_SLERP : INTERP_SLERP;
}

// This check doesn't seem to be needed but is preserved in case of bugs.
bool TransformInterpolator::BasisIsOrthogonalAnyScale(const Math::Basis &basis) {
    Math::Vec3 cross = Math::Cross(basis.Column(0), basis.Column(1));
    float l = Vec3Normalize(cross);
    // Too small numbers, revert to lerp.
    if (l < kSmallestCross) {
        return false;
    }

    float dot = Math::Dot(cross, basis.Column(2));
    if (dot < kOrthogonalDot) {
        return false;
    }

    cross = Math::Cross(basis.Column(1), basis.Column(2));
    l = Vec3Normalize(cross);
    // Too small numbers, revert to lerp.
    if (l < kSmallestCross) {
        return false;
    }

    dot = Math::Dot(cross, basis.Column(0));
    if (dot < kOrthogonalDot) {
        return false;
    }

    return true;
}

bool TransformInterpolator::BasisIsOrthogonal(const Math::Basis &basis, float epsilon) {
    const Math::Basis identity;
    const Math::Basis m = basis * basis.Transposed();

    // Less stringent tests than the standard Godot slerp.
    if (!Vec3IsEqualApprox(m.rows[0], identity.rows[0], epsilon) ||
        !Vec3IsEqualApprox(m.rows[1], identity.rows[1], epsilon) ||
        !Vec3IsEqualApprox(m.rows[2], identity.rows[2], epsilon)) {
        return false;
    }
    return true;
}

float TransformInterpolator::ChecksumTransform3d(const Transform3D &transform) {
    // just a really basic checksum, this can probably be improved
    float sum = Vec3Sum(transform.origin);
    sum -= Vec3Sum(transform.basis.rows[0]);
    sum += Vec3Sum(transform.basis.rows[1]);
    sum -= Vec3Sum(transform.basis.rows[2]);
    return sum;
}

TransformInterpolator::Method TransformInterpolator::FindMethod(const Math::Basis &a, const Math::Basis &b) {
    // Godot's _test_basis takes the flag by value, so the first basis's scale never reaches the second test: a scaled
    // first basis gives slerp where the reverse gives scaled slerp (P58).
    const bool neededNormalize = false;

    Math::Quat q0;
    Method method = TestBasis(a, neededNormalize, q0);
    if (method == INTERP_LERP) {
        return method;
    }

    Math::Quat q1;
    method = TestBasis(b, neededNormalize, q1);
    if (method == INTERP_LERP) {
        return method;
    }

    // Are they close together?
    // Apply the same test that will revert to lerp as is present in the slerp routine.
    // Calculate cosine.
    const float cosom = std::abs(Math::Dot(q0, q1));
    if ((1.0f - cosom) <= Math::kEpsilon) {
        return INTERP_LERP;
    }

    return method;
}

} // namespace Runic::Renderer::Detail
