#pragma once
/**************************************************************************/
/*  transform_interpolator.h                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/transform_interpolator.h; rewritten in Runic types.
// Godot's TransformInterpolator: the fixed-timestep interpolation of transforms between two physics ticks, in two
// stages (find a method between two keyframes, then apply it). The Renderer's multimesh interpolation calls it, as
// Godot's does; it sits with SceneMath, which holds the pieces of Godot's core/math only the Renderer calls (D114).
// Godot's Transform3D is ShaderValue::Transform3D (a basis kept as rows, and an origin), its Quaternion a Math::Quat.
// interpolate_transform_2d comes with Godot's Transform2D, at the canvas (REN-7), named in place below.

#include "Basis.hpp"
#include "Math.hpp"
#include "ShaderValue.hpp"

namespace Runic::Renderer::Detail {

class TransformInterpolator {
  public:
    using Transform3D = ShaderValue::Transform3D;

    enum Method {
        INTERP_LERP,
        INTERP_SLERP,
        INTERP_SCALED_SLERP,
    };

  private:
    static bool Sign(float val) { return val >= 0; }
    static float Vec3Sum(const Math::Vec3 &pt) { return pt.x + pt.y + pt.z; }
    static float Vec3Normalize(Math::Vec3 &vec);
    static bool Vec3IsEqualApprox(const Math::Vec3 &a, const Math::Vec3 &b, float tolerance) {
        return Math::IsEqualApprox(a.x, b.x, tolerance) && Math::IsEqualApprox(a.y, b.y, tolerance) &&
               Math::IsEqualApprox(a.z, b.z, tolerance);
    }
    static Math::Vec3 BasisOrthonormalize(Math::Basis &basis);
    static Method TestBasis(Math::Basis basis, bool neededNormalize, Math::Quat &quat);
    static Math::Basis BasisSlerpUnchecked(Math::Basis from, Math::Basis to, float fraction);
    static Math::Quat QuatSlerpUnchecked(const Math::Quat &from, const Math::Quat &to, float fraction);
    static Math::Quat BasisToQuatUnchecked(const Math::Basis &basis);
    static bool BasisIsOrthogonal(const Math::Basis &basis, float epsilon = kOrthogonalEpsilon);
    static bool BasisIsOrthogonalAnyScale(const Math::Basis &basis);

    static void InterpolateBasisLinear(const Math::Basis &prev, const Math::Basis &curr, Math::Basis &result,
                                       float fraction);
    static void InterpolateBasisScaledSlerp(Math::Basis prev, Math::Basis curr, Math::Basis &result, float fraction);

    // _basis_is_orthogonal's default epsilon.
    static constexpr float kOrthogonalEpsilon = 0.01f;

  public:
    // interpolate_transform_2d: comes with Godot's Transform2D at the canvas (REN-7).

    // Generic functions, use when you don't know what method should be used, e.g. from GDScript.
    // These will be slower.
    static void InterpolateTransform3d(const Transform3D &prev, const Transform3D &curr, Transform3D &result,
                                       float fraction);
    static void InterpolateBasis(const Math::Basis &prev, const Math::Basis &curr, Math::Basis &result, float fraction);

    // Optimized function when you know ahead of time the method.
    static void InterpolateTransform3dViaMethod(const Transform3D &prev, const Transform3D &curr, Transform3D &result,
                                                float fraction, Method method);
    static void InterpolateBasisViaMethod(const Math::Basis &prev, const Math::Basis &curr, Math::Basis &result,
                                          float fraction, Method method);

    static float ChecksumTransform3d(const Transform3D &transform);

    static Method FindMethod(const Math::Basis &a, const Math::Basis &b);
};

} // namespace Runic::Renderer::Detail
