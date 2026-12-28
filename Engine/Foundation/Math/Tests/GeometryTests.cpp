// MATH-1: AABB, Plane, Ray, Rect and Frustum (algorithms derived from Godot's core/math, 4.8-stable since MATH-2).
#include "AABB.hpp"
#include "Frustum.hpp"
#include "Plane.hpp"
#include "Ray.hpp"
#include "Rect.hpp"
#include "Rect2i.hpp"

#include <gtest/gtest.h>

#include <glm/gtc/matrix_transform.hpp> // tests build their matrices with GLM directly

using namespace Runic::Math;

namespace {
const AABB kUnitBox = AABB::FromMinMax({0, 0, 0}, {1, 1, 1});
}

TEST(AABB, PointsOverlapAndEnclosure) {
    EXPECT_TRUE(kUnitBox.HasPoint({0.5f, 0.5f, 0.5f}));
    EXPECT_TRUE(kUnitBox.HasPoint({1, 1, 1})); // borders in
    EXPECT_FALSE(kUnitBox.HasPoint({1.01f, 0.5f, 0.5f}));
    const AABB touching = AABB::FromMinMax({1, 0, 0}, {2, 1, 1});
    EXPECT_FALSE(kUnitBox.Intersects(touching));
    EXPECT_TRUE(kUnitBox.IntersectsInclusive(touching));
    EXPECT_TRUE(kUnitBox.Encloses(AABB::FromMinMax({0.2f, 0.2f, 0.2f}, {0.8f, 0.8f, 0.8f})));
    EXPECT_FALSE(kUnitBox.Encloses(touching));
}

TEST(AABB, MergeIntersectionGrowAndCorners) {
    const AABB other = AABB::FromMinMax({0.5f, -1, 0.5f}, {2, 0.5f, 3});
    EXPECT_EQ(kUnitBox.Merged(other), AABB::FromMinMax({0, -1, 0}, {2, 1, 3}));
    EXPECT_EQ(kUnitBox.Intersection(other), AABB::FromMinMax({0.5f, 0, 0.5f}, {1, 0.5f, 1}));
    EXPECT_EQ(kUnitBox.Intersection(AABB::FromMinMax({5, 5, 5}, {6, 6, 6})), AABB{});
    EXPECT_EQ(kUnitBox.Grown(1), AABB::FromMinMax({-1, -1, -1}, {2, 2, 2}));
    EXPECT_EQ(kUnitBox.Expanded({3, 0, 0}), AABB::FromMinMax({0, 0, 0}, {3, 1, 1}));
    EXPECT_EQ(kUnitBox.Corner(0), Vec3(0, 0, 0));
    EXPECT_EQ(kUnitBox.Corner(5), Vec3(1, 0, 1));
    EXPECT_EQ(kUnitBox.Support({-1, 1, 0}), Vec3(0, 1, 0));
    EXPECT_TRUE(AABB{}.IsEmpty());
    EXPECT_FLOAT_EQ(kUnitBox.Volume(), 1.0f);
}

TEST(AABB, RayFindsTheEntryFaceAndItsNormal) {
    const auto hit = kUnitBox.IntersectRay({-2, 0.5f, 0.5f}, {1, 0, 0});
    ASSERT_TRUE(hit.has_value());
    EXPECT_FLOAT_EQ(hit->distance, 2.0f);
    EXPECT_EQ(hit->point, Vec3(0, 0.5f, 0.5f));
    EXPECT_EQ(hit->normal, Vec3(-1, 0, 0));
    EXPECT_FALSE(hit->startedInside);
    EXPECT_FALSE(kUnitBox.IntersectRay({-2, 0.5f, 0.5f}, {-1, 0, 0}).has_value()); // pointing away
    EXPECT_FALSE(kUnitBox.IntersectRay({-2, 5, 0.5f}, {1, 0, 0}).has_value());     // passes above
    const auto inside = kUnitBox.IntersectRay({0.5f, 0.5f, 0.5f}, {0, 1, 0});
    ASSERT_TRUE(inside.has_value());
    EXPECT_TRUE(inside->startedInside);
}

TEST(AABB, SegmentStopsAtItsEnd) {
    const auto hit = kUnitBox.IntersectSegment({0.5f, 3, 0.5f}, {0.5f, -1, 0.5f});
    ASSERT_TRUE(hit.has_value());
    EXPECT_FLOAT_EQ(hit->distance, 0.5f); // half way along the segment
    EXPECT_EQ(hit->point, Vec3(0.5f, 1, 0.5f));
    EXPECT_EQ(hit->normal, Vec3(0, 1, 0));
    EXPECT_FALSE(kUnitBox.IntersectSegment({0.5f, 3, 0.5f}, {0.5f, 2, 0.5f}).has_value());
}

TEST(Plane, DistancesProjectionAndSides) {
    const Plane ground = Plane::FromPointNormal({0, 2, 0}, kUp);
    EXPECT_FLOAT_EQ(ground.d, 2.0f);
    EXPECT_FLOAT_EQ(ground.SignedDistance({5, 7, 1}), 5.0f);
    EXPECT_TRUE(ground.IsPointAbove({0, 3, 0}));
    EXPECT_FALSE(ground.IsPointAbove({0, 1, 0}));
    EXPECT_EQ(ground.Project({4, 9, 4}), Vec3(4, 2, 4));
    const Plane fromPoints = Plane::FromPoints({0, 0, 0}, {0, 0, 1}, {1, 0, 0});
    EXPECT_TRUE(IsEqualApprox(fromPoints.normal, kUp)); // counterclockwise seen from above
    EXPECT_TRUE(IsEqualApprox(Plane{{0, 2, 0}, 4}.Normalized().normal, kUp));
    EXPECT_FLOAT_EQ((Plane{{0, 2, 0}, 4}.Normalized().d), 2.0f);
}

TEST(Plane, RaysSegmentsAndThreePlanes) {
    const Plane ground = Plane::FromPointNormal({0, 0, 0}, kUp);
    const auto down = ground.IntersectRay({1, 4, 1}, {0, -1, 0});
    ASSERT_TRUE(down.has_value());
    EXPECT_EQ(down->point, Vec3(1, 0, 1));
    EXPECT_FLOAT_EQ(down->distance, 4.0f);
    EXPECT_FALSE(ground.IntersectRay({1, 4, 1}, {0, 1, 0}).has_value());  // away
    EXPECT_FALSE(ground.IntersectRay({1, 4, 1}, {1, 0, 0}).has_value());  // parallel
    const auto across = ground.IntersectSegment({0, 1, 0}, {0, -3, 0});
    ASSERT_TRUE(across.has_value());
    EXPECT_FLOAT_EQ(across->distance, 0.25f);
    EXPECT_FALSE(ground.IntersectSegment({0, 1, 0}, {0, 0.5f, 0}).has_value());
    const auto corner = Plane::Intersect3(Plane{kUnitX, 1}, Plane{kUnitY, 2}, Plane{kUnitZ, 3});
    ASSERT_TRUE(corner.has_value());
    EXPECT_TRUE(IsEqualApprox(*corner, Vec3(1, 2, 3)));
    EXPECT_FALSE(Plane::Intersect3(Plane{kUnitX, 1}, Plane{kUnitX, 2}, Plane{kUnitZ, 3}).has_value());
}

TEST(Ray, MeetsBoxesAndPlanes) {
    const Ray ray = Ray::Through({-1, 0.5f, 0.5f}, {3, 0.5f, 0.5f});
    EXPECT_EQ(ray.direction, kUnitX);
    EXPECT_EQ(ray.PointAt(2), Vec3(1, 0.5f, 0.5f));
    ASSERT_TRUE(ray.Intersect(kUnitBox).has_value());
    EXPECT_FLOAT_EQ(ray.Intersect(kUnitBox)->distance, 1.0f);
    EXPECT_TRUE(ray.Intersect(Plane{kUnitX, 2}).has_value());
}

TEST(Rect, GodotsEdgeRulesAndSetOperations) {
    const Rect r = Rect::FromMinMax({0, 0}, {10, 5});
    EXPECT_TRUE(r.HasPoint({0, 0}));
    EXPECT_FALSE(r.HasPoint({10, 5})); // the max edges are out
    const Rect right = Rect::FromMinMax({10, 0}, {20, 5});
    EXPECT_FALSE(r.Intersects(right));
    EXPECT_TRUE(r.Intersects(right, Rect::Borders::kIncluded));
    EXPECT_EQ(r.Merged(right), Rect::FromMinMax({0, 0}, {20, 5}));
    EXPECT_EQ(r.Intersection(Rect::FromMinMax({5, 2}, {15, 9})), Rect::FromMinMax({5, 2}, {10, 5}));
    EXPECT_EQ(r.Intersection(Rect::FromMinMax({50, 50}, {60, 60})), Rect{});
    EXPECT_TRUE(r.Encloses(Rect::FromMinMax({1, 1}, {2, 2})));
    EXPECT_EQ(r.Grown(1), Rect::FromMinMax({-1, -1}, {11, 6}));
    EXPECT_FLOAT_EQ(r.Area(), 50.0f);
}

// REN-6: Godot 4.8's Rect2i (core/math/rect2i.h), which the render device and its graph use for regions and slices.
// The values follow Godot's code; its own test_rect2i.h checks the same rules.
TEST(Rect2i, GodotsEdgeRulesAndSetOperations) {
    const Rect2i r(0, 0, 10, 5);
    EXPECT_TRUE(r.HasPoint({0, 0}));
    EXPECT_FALSE(r.HasPoint({10, 5})); // the max edges are out
    EXPECT_FALSE(r.Intersects(Rect2i(10, 0, 10, 5)));
    EXPECT_TRUE(r.Intersects(Rect2i(9, 4, 10, 5)));
    EXPECT_EQ(r.Merge(Rect2i(10, 0, 10, 5)), Rect2i(0, 0, 20, 5));
    EXPECT_EQ(r.Intersection(Rect2i(5, 2, 10, 7)), Rect2i(5, 2, 5, 3));
    EXPECT_EQ(r.Intersection(Rect2i(50, 50, 10, 10)), Rect2i());
    EXPECT_TRUE(r.Encloses(Rect2i(1, 1, 1, 1)));
    EXPECT_FALSE(r.Encloses(Rect2i(9, 4, 2, 2)));
    EXPECT_EQ(r.Grow(1), Rect2i(-1, -1, 12, 7));
    EXPECT_EQ(r.GrowSide(Side::Right, 2), Rect2i(0, 0, 12, 5));
    EXPECT_EQ(r.Expand({-2, 8}), Rect2i(-2, 0, 12, 8));
    EXPECT_EQ(Rect2i(5, 5, -2, -3).Abs(), Rect2i(3, 2, 2, 3));
    EXPECT_EQ(r.GetArea(), 50);
    EXPECT_TRUE(r.HasArea());
    EXPECT_FALSE(Rect2i(0, 0, 0, 5).HasArea());
    EXPECT_EQ(r.GetEnd(), IVec2(10, 5));
    EXPECT_EQ(r.GetCenter(), IVec2(5, 2));
    EXPECT_EQ(r.Hash(), Rect2i(0, 0, 10, 5).Hash());
    EXPECT_NE(r.Hash(), Rect2i(0, 0, 5, 10).Hash());
}

namespace {
// A camera at the origin looking down -Z, 90° vertical field of view, square, near 1, far 100.
Mat4 TestProjection(ClipDepth depth) {
    return depth == ClipDepth::ZeroToOne ? glm::perspectiveRH_ZO(kHalfPi, 1.0f, 1.0f, 100.0f)
                                         : glm::perspectiveRH_NO(kHalfPi, 1.0f, 1.0f, 100.0f);
}
} // namespace

// MATH-2: Godot 4.8's Rect2::from_points. Godot has no test for it; the values follow its loop.
TEST(Rect, FromPointsHoldsEveryPoint) {
    const Vec2 points[] = {{3, 1}, {-2, 4}, {5, -1}};
    EXPECT_EQ(Rect::FromPoints(points), Rect::FromMinMax({-2, -1}, {5, 4}));
    const Vec2 one[] = {{7, 8}};
    EXPECT_EQ(Rect::FromPoints(one), (Rect{{7, 8}, {0, 0}}));
    EXPECT_EQ(Rect::FromPoints({}), Rect{}); // Godot reports an error and returns the default
}

// MATH-2: Godot 4.8's Rect2::intersects_ray. Godot binds it to no script and tests it nowhere, so
// the values are worked from its slab formulas.
TEST(Rect, RayMeetsTheNearSideOrLeavesFromInside) {
    const Rect r = Rect::FromMinMax({0, 0}, {10, 5});
    const auto entry = r.IntersectRay({-5, 2}, {3, 0}); // any length
    ASSERT_TRUE(entry.has_value());
    EXPECT_TRUE(IsEqualApprox(*entry, Vec2(0, 2)));

    const auto exit = r.IntersectRay({5, 2}, {1, 0}); // starts inside: where it leaves
    ASSERT_TRUE(exit.has_value());
    EXPECT_TRUE(IsEqualApprox(*exit, Vec2(10, 2)));

    const auto diagonal = r.IntersectRay({-1, -1}, {2, 2});
    ASSERT_TRUE(diagonal.has_value());
    EXPECT_TRUE(IsEqualApprox(*diagonal, Vec2(0, 0)));

    EXPECT_FALSE(r.IntersectRay({-5, 7}, {1, 0}).has_value()); // passes above
    EXPECT_FALSE(r.IntersectRay({15, 2}, {1, 0}).has_value()); // the rectangle is behind it
    EXPECT_FALSE(r.IntersectRay({-5, 2}, {0, 0}).has_value()); // no direction: Godot's 1e-10 on both axes misses
}

TEST(Frustum, PlanesOfAPerspectiveInBothDepthRanges) {
    for (const ClipDepth depth : {ClipDepth::MinusOneToOne, ClipDepth::ZeroToOne}) {
        const Frustum f = Frustum::FromViewProjection(TestProjection(depth), depth);
        EXPECT_TRUE(IsEqualApprox(f.planes[Frustum::kNear].normal, kUnitZ)); // outward: toward the eye
        EXPECT_NEAR(f.planes[Frustum::kNear].d, -1.0f, 1e-4f);
        EXPECT_TRUE(IsEqualApprox(f.planes[Frustum::kFar].normal, -kUnitZ));
        EXPECT_NEAR(f.planes[Frustum::kFar].d, 100.0f, 1e-2f);
        EXPECT_TRUE(f.Contains({0, 0, -10}));
        EXPECT_TRUE(f.Contains({9.9f, 0, -10})); // inside the 45° half angle
        EXPECT_FALSE(f.Contains({10.5f, 0, -10}));
        EXPECT_FALSE(f.Contains({0, 0, -0.5f}));  // before the near plane
        EXPECT_FALSE(f.Contains({0, 0, -101}));   // past the far plane
        EXPECT_FALSE(f.Contains({0, 0, 10}));     // behind the eye
    }
}

TEST(Frustum, CullsBoxesAndGivesItsCorners) {
    const Mat4 view = glm::lookAtRH(Vec3(0, 0, 0), Vec3(0, 0, -1), kUp);
    const Mat4 viewProjection = TestProjection(ClipDepth::ZeroToOne) * view;
    const Frustum f = Frustum::FromViewProjection(viewProjection, ClipDepth::ZeroToOne);
    EXPECT_TRUE(f.Intersects(AABB::FromMinMax({-1, -1, -11}, {1, 1, -9})));
    EXPECT_TRUE(f.Intersects(AABB::FromMinMax({9, -1, -11}, {12, 1, -9}))); // straddles the side
    EXPECT_FALSE(f.Intersects(AABB::FromMinMax({20, -1, -11}, {22, 1, -9})));
    EXPECT_FALSE(f.Intersects(AABB::FromMinMax({-1, -1, 5}, {1, 1, 7}))); // behind
    const auto corners = f.Corners();
    EXPECT_TRUE(IsEqualApprox(corners[0], Vec3(-1, -1, -1))); // near bottom-left
    EXPECT_NEAR(corners[7].x, 100.0f, 0.05f);                 // far top-right
    EXPECT_NEAR(corners[7].z, -100.0f, 0.05f);
}
