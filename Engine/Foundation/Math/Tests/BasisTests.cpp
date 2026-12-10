// MATH-1: Basis (rows, as Godot's), its conversions and operations.
#include "Basis.hpp"

#include <gtest/gtest.h>

using namespace Runic::Math;

namespace {
bool NearlyEqual(const Basis &a, const Basis &b) {
    for (int r = 0; r < 3; ++r) {
        if (!IsEqualApprox(a.rows[r], b.rows[r])) {
            return false;
        }
    }
    return true;
}
} // namespace

TEST(Basis, QuaternionRoundTripMatchesGlm) {
    const Quat q = Normalize(Quat(0.9f, 0.1f, -0.3f, 0.2f));
    const Basis b = Basis::FromQuat(q);
    EXPECT_TRUE(NearlyEqual(b, Basis::FromMat3(ToMat3(q))));
    const Quat back = b.ToQuat();
    EXPECT_NEAR(std::abs(Dot(back, q)), 1.0f, 1e-5f); // q and -q are the same rotation
    EXPECT_NEAR(b.Determinant(), 1.0f, 1e-5f);
}

TEST(Basis, ScaleRotationAndComposition) {
    const Quat quarterTurnAboutY = AngleAxis(kHalfPi, kUnitY);
    const Basis b = Basis::FromQuatScale(quarterTurnAboutY, {2, 3, 4});
    const Vec3 scale = b.Scale();
    EXPECT_NEAR(scale.x, 2.0f, 1e-5f);
    EXPECT_NEAR(scale.y, 3.0f, 1e-5f);
    EXPECT_NEAR(scale.z, 4.0f, 1e-5f);
    EXPECT_TRUE(IsEqualApprox(b.Transform(kUnitX), Vec3(0, 0, -2))); // scaled, then turned
    const Basis twice = Basis::FromQuat(quarterTurnAboutY) * Basis::FromQuat(quarterTurnAboutY);
    EXPECT_TRUE(IsEqualApprox(twice.Transform(kUnitX), Vec3(-1, 0, 0)));
    EXPECT_TRUE(NearlyEqual(Basis::FromScale({-1, 1, 1}) * Basis{}, Basis::FromScale({-1, 1, 1})));
    EXPECT_NEAR(Basis::FromScale({-1, 1, 1}).Scale().x, -1.0f, 1e-6f); // a mirror keeps its sign
}

TEST(Basis, InverseTransposeAndOrthonormalization) {
    const Basis b = Basis::FromQuatScale(Normalize(Quat(0.7f, 0.2f, 0.5f, -0.1f)), {1, 2, 0.5f});
    EXPECT_TRUE(NearlyEqual(b * b.Inverse(), Basis{}));
    const Basis r = Basis::FromQuat(AngleAxis(0.4f, kUnitX));
    EXPECT_TRUE(NearlyEqual(r.Inverse(), r.Transposed()));
    const Vec3 v{0.3f, -1, 2};
    EXPECT_TRUE(IsEqualApprox(r.TransformTransposed(r.Transform(v)), v));
    const Basis skewed = Basis::FromColumns({2, 0, 0}, {1, 3, 0}, {0, 1, 5});
    const Basis o = skewed.Orthonormalized();
    EXPECT_TRUE(IsEqualApprox(o.Column(0), kUnitX)); // x keeps its direction
    EXPECT_NEAR(Dot(o.Column(0), o.Column(1)), 0.0f, 1e-6f);
    EXPECT_NEAR(Dot(o.Column(1), o.Column(2)), 0.0f, 1e-6f);
    EXPECT_NEAR(o.Determinant(), 1.0f, 1e-5f);
}
