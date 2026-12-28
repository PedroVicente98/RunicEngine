// MATH-1: each type's convention, pinned (RunicDocs › Modules, work packages › MATH-1: "a test pins
// each type's convention").
#include "Basis.hpp"
#include "Math.hpp"

#include <gtest/gtest.h>

#include <type_traits>

using namespace Runic::Math;

static_assert(!std::is_convertible_v<DVec3, Vec3>, "a 64-bit vector never narrows implicitly");
static_assert(std::is_constructible_v<Vec3, DVec3>, "an explicit conversion stays possible");
static_assert(!std::is_convertible_v<Vec3, DVec3>, "nor widens implicitly (GLM_FORCE_EXPLICIT_CTOR)");
static_assert(Basis::kStorage == StorageOrder::Rows, "Basis stores rows, as Godot's does");

TEST(MathConventions, MatricesAreColumnMajorAndTransformColumnVectors) {
    const Mat4 m = ComposeTransform({1, 2, 3}, IdentityQuat(), {1, 1, 1});
    EXPECT_EQ(Vec3(m[3]), Vec3(1, 2, 3)); // m[3] is the translation column
    EXPECT_EQ(m[3][3], 1.0f);
    EXPECT_EQ(TransformPoint(m, {0, 0, 0}), Vec3(1, 2, 3));
    EXPECT_EQ(TransformDirection(m, {0, 0, 1}), Vec3(0, 0, 1));
}

TEST(MathConventions, ComposeIsTranslationAfterRotationAfterScale) {
    const Quat quarterTurnAboutY = AngleAxis(kHalfPi, kUnitY);
    const Mat4 m = ComposeTransform({10, 0, 0}, quarterTurnAboutY, {2, 2, 2});
    // +X scaled to 2, turned a quarter about +Y (right-handed: +X goes to -Z), then moved by +10 X.
    const Vec3 p = TransformPoint(m, kUnitX);
    EXPECT_NEAR(p.x, 10.0f, 1e-5f);
    EXPECT_NEAR(p.y, 0.0f, 1e-5f);
    EXPECT_NEAR(p.z, -2.0f, 1e-5f);
}

TEST(MathConventions, AxesAreRightHandedWithYUpAndForwardMinusZ) {
    EXPECT_EQ(Cross(kUnitX, kUnitY), kUnitZ);
    EXPECT_EQ(kUp, kUnitY);
    EXPECT_EQ(kForward, -kUnitZ);
    // LookRotation turns the local front to the requested direction.
    const Quat q = LookRotation(kUnitX, kUp);
    const Vec3 front = q * kForward;
    EXPECT_NEAR(front.x, 1.0f, 1e-5f);
    EXPECT_NEAR(front.z, 0.0f, 1e-5f);
}

TEST(MathConventions, QuatIsBuiltWThenXYZ) {
    const Quat q(1.0f, 0.0f, 0.0f, 0.0f);
    EXPECT_EQ(q, IdentityQuat());
    EXPECT_EQ(q.w, 1.0f);
}

TEST(MathConventions, BasisRowsAreRowsAndToMat3GivesColumns) {
    const Basis b = Basis::FromRows({1, 2, 3}, {4, 5, 6}, {7, 8, 9});
    EXPECT_EQ(b.rows[0], Vec3(1, 2, 3));
    EXPECT_EQ(b.Column(0), Vec3(1, 4, 7));
    const Mat3 m = b.ToMat3();
    EXPECT_EQ(m[0], Vec3(1, 4, 7)); // GLM's m[0] is the first column
    EXPECT_EQ(Basis::FromMat3(m), b);
    // Both transform a vector the same way.
    const Vec3 v{1, -2, 0.5f};
    EXPECT_EQ(b.Transform(v), m * v);
}

TEST(MathConventions, ApproximateComparisonScalesWithMagnitude) {
    EXPECT_TRUE(IsEqualApprox(1.0f, 1.0f + 1e-6f));
    EXPECT_FALSE(IsEqualApprox(1.0f, 1.001f));
    EXPECT_TRUE(IsEqualApprox(100000.0f, 100000.5f));
    EXPECT_TRUE(IsZeroApprox(1e-6f));
    EXPECT_TRUE(IsEqualApprox(Vec3(1, 2, 3), Vec3(1, 2, 3.000001f)));
}

// MATH-2: Godot 4.8's is_equal_approx and is_zero_approx tests (tests/core/math/test_math_funcs.cpp),
// float form, as compile-time checks: the comparisons are constexpr, as in Godot 4.8.
static_assert(IsEqualApprox(2.0f, 2.0f));
static_assert(IsEqualApprox(2.0f, 2.0f + kEpsilon));
static_assert(!IsEqualApprox(2.0f, 2.0f + kEpsilon + kEpsilon));
static_assert(IsEqualApprox(-2.0f, -2.0f));
static_assert(IsEqualApprox(-2.0f, -2.0f - kEpsilon));
static_assert(!IsEqualApprox(-2.0f, -2.0f - kEpsilon - kEpsilon));
static_assert(IsZeroApprox(0.0f));
static_assert(IsZeroApprox(0.0f + (kEpsilon / 2)));
static_assert(!IsZeroApprox(0.0f + kEpsilon));
static_assert(IsZeroApprox(-0.0f));
static_assert(IsZeroApprox(-0.0f - (kEpsilon / 2)));
static_assert(!IsZeroApprox(-0.0f - -kEpsilon));
static_assert(IsEqualApprox(1.0f, 1.5f, 0.6f) && !IsEqualApprox(1.0f, 1.5f, 0.4f),
              "the explicit tolerance is not scaled");
