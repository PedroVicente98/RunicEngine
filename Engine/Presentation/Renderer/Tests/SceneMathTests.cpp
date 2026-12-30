// REN-6 checkpoint 2, step 1: the scene math the culling calls (Godot's Projection, Transform3D, Basis, Plane,
// Vector3, AABB and Geometry3D functions), bit for bit against Godot 4.8's own results (Tests/References/scene_math,
// D157), Godot's own tests of them (tests/core/math: test_projection, test_aabb, test_geometry_3d), and the functions
// no script reaches.
#include "Scene/SceneMath.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer::Detail;

namespace {

// ---- Godot 4.8's results (render.gd) ------------------------------------------------------------

struct MathCase {
    std::string kind;
    std::vector<float> inputs;
    std::vector<std::uint32_t> outputs; // the bits of each number Godot gave
};

std::vector<MathCase> ReadMathReference() {
    std::ifstream file(std::filesystem::path(RUNIC_RENDERER_TEST_REFERENCES_DIR) / "scene_math" / "math_reference.txt");
    std::vector<MathCase> cases;
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty()) {
            continue;
        }
        std::istringstream words(line);
        MathCase mathCase;
        words >> mathCase.kind;
        bool outputs = false;
        std::string word;
        while (words >> word) {
            if (word == "=") {
                outputs = true;
                continue;
            }
            const auto bits = static_cast<std::uint32_t>(std::stoul(word, nullptr, 16));
            if (outputs) {
                mathCase.outputs.push_back(bits);
            } else {
                mathCase.inputs.push_back(std::bit_cast<float>(bits));
            }
        }
        cases.push_back(std::move(mathCase));
    }
    return cases;
}

Math::Vec3 Vec3At(const std::vector<float> &v, std::size_t i) { return {v[i], v[i + 1], v[i + 2]}; }
Math::Plane PlaneAt(const std::vector<float> &v, std::size_t i) { return {Vec3At(v, i), v[i + 3]}; }
Math::AABB BoxAt(const std::vector<float> &v, std::size_t i) { return {Vec3At(v, i), Vec3At(v, i + 3)}; }

Math::Mat4 ProjectionAt(const std::vector<float> &v, std::size_t i) {
    Math::Mat4 m(1.0f);
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            m[c][r] = v[i + c * 4 + r];
        }
    }
    return m;
}

Math::Mat4 TransformAt(const std::vector<float> &v, std::size_t i) {
    Math::Mat4 m(1.0f);
    for (int c = 0; c < 3; ++c) {
        m[c] = Math::Vec4(Vec3At(v, i + c * 3), 0.0f);
    }
    m[3] = Math::Vec4(Vec3At(v, i + 9), 1.0f);
    return m;
}

void Put(std::vector<float> &out, const Math::Vec3 &v) { out.insert(out.end(), {v.x, v.y, v.z}); }
void Put(std::vector<float> &out, const Math::Plane &p) {
    Put(out, p.normal);
    out.push_back(p.d);
}
void Put(std::vector<float> &out, const Math::AABB &b) {
    Put(out, b.position);
    Put(out, b.size);
}
void PutBasis(std::vector<float> &out, const Math::Basis &b) {
    for (int c = 0; c < 3; ++c) {
        Put(out, b.Column(c));
    }
}
void PutTransform(std::vector<float> &out, const Math::Mat4 &t) {
    for (int c = 0; c < 4; ++c) {
        Put(out, Math::Vec3(t[c]));
    }
}

std::vector<float> ProjectionValues(const Math::Mat4 &m) {
    std::vector<float> out;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            out.push_back(m[c][r]);
        }
    }
    const Math::Vec2 half = ViewportHalfExtents(m);
    out.insert(out.end(),
               {Fov(m), ZNear(m), ZFar(m), Aspect(m), LodMultiplier(m), half.x, half.y, IsOrthogonal(m) ? 1.0f : 0.0f});
    return out;
}

// What the Renderer's SceneMath gives for a case of the reference.
std::vector<float> SceneMathResult(const MathCase &mathCase) {
    const std::vector<float> &in = mathCase.inputs;
    const std::string &kind = mathCase.kind;
    std::vector<float> out;
    if (kind == "perspective") {
        return ProjectionValues(Perspective(in[0], in[1], in[2], in[3], in[4] != 0.0f));
    }
    if (kind == "fovy") {
        return {FovY(in[0], in[1])};
    }
    if (kind == "orthogonal") {
        return ProjectionValues(Orthogonal(in[0], in[1], in[2], in[3], in[4], in[5]));
    }
    if (kind == "orthogonal_aspect") {
        return ProjectionValues(OrthogonalAspect(in[0], in[1], in[2], in[3], in[4] != 0.0f));
    }
    if (kind == "frustum") {
        return ProjectionValues(FrustumProjection(in[0], in[1], in[2], in[3], in[4], in[5]));
    }
    if (kind == "frustum_aspect") {
        return ProjectionValues(
            FrustumProjectionAspect(in[0], in[1], Math::Vec2(in[2], in[3]), in[4], in[5], in[6] != 0.0f));
    }
    if (kind == "planes") {
        const Math::Mat4 projection = ProjectionAt(in, 0);
        const Math::Mat4 transform = TransformAt(in, 16);
        for (const Math::Plane &plane : ProjectionPlanes(projection, transform)) {
            Put(out, plane);
        }
        std::array<Math::Vec3, kFrustumCornerCount> points{};
        EXPECT_TRUE(Endpoints(projection, transform, points));
        for (const Math::Vec3 &point : points) {
            Put(out, point);
        }
        return out;
    }
    if (kind == "convex_points") {
        std::vector<Math::Plane> planes;
        for (std::size_t i = 0; i + 3 < in.size(); i += 4) {
            planes.push_back(PlaneAt(in, i));
        }
        for (const Math::Vec3 &point : ComputeConvexMeshPoints(planes.data(), static_cast<int>(planes.size()))) {
            Put(out, point);
        }
        return out;
    }
    if (kind == "xform") {
        const Math::Mat4 transform = TransformAt(in, 0);
        Put(out, Xform(transform, Vec3At(in, 12)));
        Put(out, XformPlane(transform, PlaneAt(in, 15)));
        Put(out, XformAabb(BasisOf(transform), Math::Vec3(transform[3]), BoxAt(in, 19)));
        return out;
    }
    if (kind == "inverse") {
        const Math::Mat4 transform = TransformAt(in, 0);
        PutTransform(out, AffineInverse(transform));
        PutTransform(out, TransformInverse(transform));
        PutTransform(out, Orthonormalized(transform));
        return out;
    }
    if (kind == "looking_at") {
        const Math::Mat4 transform = TransformAt(in, 0);
        const Math::Vec3 target = Vec3At(in, 12);
        const Math::Vec3 up = Vec3At(in, 15);
        const bool front = in[18] != 0.0f;
        PutTransform(out, LookingAt(transform, target, up, front));
        PutBasis(out, BasisLookingAt(target - Math::Vec3(transform[3]), up, front));
        return out;
    }
    if (kind == "normalized") {
        Put(out, Normalized(Vec3At(in, 0)));
        return out;
    }
    if (kind == "aabb") {
        const Math::AABB box = BoxAt(in, 0);
        out.push_back(HasSurface(box) ? 1.0f : 0.0f);
        out.push_back(LongestAxisSize(box));
        Math::AABB grown = box;
        GrowBy(grown, in[6]);
        Put(out, grown);
        Put(out, box.Merged(BoxAt(in, 7)));
        return out;
    }
    ADD_FAILURE() << "a case of an unknown kind: " << kind;
    return out;
}

// doctest::Approx, which Godot's tests compare with: a relative margin of 100 float epsilons.
bool DoctestApprox(double lhs, double rhs) {
    const double epsilon = static_cast<double>(std::numeric_limits<float>::epsilon()) * 100;
    return std::fabs(lhs - rhs) < epsilon * (1.0 + std::max(std::fabs(lhs), std::fabs(rhs)));
}

bool ColumnIs(const Math::Vec4 &column, const Math::Vec4 &expected) {
    for (int i = 0; i < 4; ++i) {
        if (!Math::IsEqualApprox(column[i], expected[i])) {
            return false;
        }
    }
    return true;
}

bool PlaneIs(const Math::Plane &plane, const Math::Plane &expected) {
    return Math::IsEqualApprox(plane.normal, expected.normal) && Math::IsEqualApprox(plane.d, expected.d);
}

} // namespace

TEST(SceneMath, GivesGodot48sResultsBitForBit) {
    const std::vector<MathCase> cases = ReadMathReference();
    ASSERT_GE(cases.size(), 100u) << "Tests/References/scene_math/math_reference.txt";
    int mismatches = 0;
    for (const MathCase &mathCase : cases) {
        const std::vector<float> values = SceneMathResult(mathCase);
        ASSERT_EQ(values.size(), mathCase.outputs.size()) << mathCase.kind;
        for (std::size_t i = 0; i < values.size(); ++i) {
            const std::uint32_t bits = std::bit_cast<std::uint32_t>(values[i]);
            if (bits != mathCase.outputs[i]) {
                ++mismatches;
                ADD_FAILURE() << mathCase.kind << ", number " << i << ": " << values[i] << " (0x" << std::hex << bits
                              << "), Godot's " << std::bit_cast<float>(mathCase.outputs[i]) << " (0x"
                              << mathCase.outputs[i] << std::dec << ")";
            }
        }
    }
    EXPECT_EQ(mismatches, 0);
}

// ---- Godot's tests (tests/core/math/test_projection.cpp) ------------------------------------------

TEST(SceneMath, GodotsPerspectiveFrustumAndOrthoTests) {
    const Math::Mat4 persp = Perspective(90, 0.5, 5, 15, false);
    EXPECT_TRUE(ColumnIs(persp[0], {2, 0, 0, 0}));
    EXPECT_TRUE(ColumnIs(persp[1], {0, 1, 0, 0}));
    EXPECT_TRUE(ColumnIs(persp[2], {0, 0, -2, -1}));
    EXPECT_TRUE(ColumnIs(persp[3], {0, 0, -15, 0}));

    const Math::Mat4 frustum = FrustumProjection(15, 20, 10, 12, 5, 15);
    EXPECT_TRUE(ColumnIs(frustum[0], {2, 0, 0, 0}));
    EXPECT_TRUE(ColumnIs(frustum[1], {0, 5, 0, 0}));
    EXPECT_TRUE(ColumnIs(frustum[2], {7, 11, -2, -1}));
    EXPECT_TRUE(ColumnIs(frustum[3], {0, 0, -15, 0}));

    const Math::Mat4 ortho = Orthogonal(15, 20, 10, 12, 5, 15);
    EXPECT_TRUE(ColumnIs(ortho[0], {0.4f, 0, 0, 0}));
    EXPECT_TRUE(ColumnIs(ortho[1], {0, 1, 0, 0}));
    EXPECT_TRUE(ColumnIs(ortho[2], {0, 0, -0.2f, 0}));
    EXPECT_TRUE(ColumnIs(ortho[3], {-7, -11, -2, 1}));

    EXPECT_TRUE(DoctestApprox(FovY(90, 0.5), 53.1301));
}

TEST(SceneMath, GodotsValuesExtractionTests) {
    Math::Mat4 persp = Perspective(90, 0.5, 1, 50, true);
    EXPECT_TRUE(DoctestApprox(ZNear(persp), 1));
    EXPECT_TRUE(DoctestApprox(ZFar(persp), 50));
    EXPECT_TRUE(DoctestApprox(Aspect(persp), 0.5));
    EXPECT_TRUE(DoctestApprox(Fov(persp), 90));
    persp = Perspective(38, 1.3f, 0.2f, 8, false);
    EXPECT_TRUE(DoctestApprox(ZNear(persp), 0.2));
    EXPECT_TRUE(DoctestApprox(ZFar(persp), 8));
    EXPECT_TRUE(DoctestApprox(Aspect(persp), 1.3));
    EXPECT_TRUE(DoctestApprox(Fov(persp), FovY(38, 1.3f)));
    persp = Perspective(47, 2.5, 0.9f, 14, true);
    EXPECT_TRUE(DoctestApprox(ZNear(persp), 0.9));
    EXPECT_TRUE(DoctestApprox(ZFar(persp), 14));
    EXPECT_TRUE(DoctestApprox(Aspect(persp), 2.5));
    EXPECT_TRUE(DoctestApprox(Fov(persp), 47));

    Math::Mat4 frustum = FrustumProjectionAspect(1.0, 4.0f / 3.0f, {0.5f, -0.25f}, 0.5f, 50, true);
    EXPECT_TRUE(DoctestApprox(ZNear(frustum), 0.5));
    EXPECT_TRUE(DoctestApprox(ZFar(frustum), 50));
    EXPECT_TRUE(DoctestApprox(Aspect(frustum), 4.0 / 3.0));
    EXPECT_TRUE(DoctestApprox(Fov(frustum), RadToDeg(std::atan(2.0))));
    frustum = FrustumProjectionAspect(2.0, 1.5, {-0.5f, 2}, 2, 12, false);
    EXPECT_TRUE(DoctestApprox(ZNear(frustum), 2));
    EXPECT_TRUE(DoctestApprox(ZFar(frustum), 12));
    EXPECT_TRUE(DoctestApprox(Aspect(frustum), 1.5));
    EXPECT_TRUE(DoctestApprox(Fov(frustum), RadToDeg(std::atan(1.0) + std::atan(0.5))));

    Math::Mat4 ortho = Orthogonal(-2, 3, -0.5f, 1.5f, 1.2f, 15);
    EXPECT_TRUE(DoctestApprox(ZNear(ortho), 1.2));
    EXPECT_TRUE(DoctestApprox(ZFar(ortho), 15));
    EXPECT_TRUE(DoctestApprox(Aspect(ortho), 2.5));
    ortho = Orthogonal(-7, 2, 2.5f, 5.5f, 0.5f, 6);
    EXPECT_TRUE(DoctestApprox(ZNear(ortho), 0.5));
    EXPECT_TRUE(DoctestApprox(ZFar(ortho), 6));
    EXPECT_TRUE(DoctestApprox(Aspect(ortho), 3));

    EXPECT_FALSE(IsOrthogonal(Perspective(90, 0.5, 1, 50, false)));
    EXPECT_TRUE(IsOrthogonal(Orthogonal(15, 20, 10, 12, 5, 15)));
}

TEST(SceneMath, GodotsPlanesHalfExtentsEndpointsAndLodTests) {
    constexpr float sqrt3 = 1.7320508f;
    const std::array<Math::Plane, kProjectionPlaneCount> planes =
        ProjectionPlanes(Perspective(90, 1, 1, 40, false), Math::Mat4(1.0f));
    EXPECT_TRUE(PlaneIs(PlaneNormalized(planes[kPlaneNear]), {{0, 0, 1}, -1}));
    EXPECT_TRUE(PlaneIs(PlaneNormalized(planes[kPlaneFar]), {{0, 0, -1}, 40}));
    EXPECT_TRUE(PlaneIs(PlaneNormalized(planes[kPlaneLeft]), {{-0.707107f, 0, 0.707107f}, 0}));
    EXPECT_TRUE(PlaneIs(PlaneNormalized(planes[kPlaneTop]), {{0, 0.707107f, 0.707107f}, 0}));
    EXPECT_TRUE(PlaneIs(PlaneNormalized(planes[kPlaneRight]), {{0.707107f, 0, 0.707107f}, 0}));
    EXPECT_TRUE(PlaneIs(PlaneNormalized(planes[kPlaneBottom]), {{0, -0.707107f, 0.707107f}, 0}));

    Math::Mat4 persp = Perspective(90, 1, 1, 40, false);
    EXPECT_TRUE(Math::IsEqualApprox(ViewportHalfExtents(persp), Math::Vec2(1, 1) * 1.0f));
    persp = Perspective(120, sqrt3, 0.8f, 10, true);
    EXPECT_TRUE(Math::IsEqualApprox(ViewportHalfExtents(persp), Math::Vec2(sqrt3, 1.0f) * 0.8f));
    persp = Perspective(60, 1.2f, 0.5f, 15, false);
    EXPECT_TRUE(Math::IsEqualApprox(ViewportHalfExtents(persp), Math::Vec2(sqrt3 / 3 * 1.2f, sqrt3 / 3) * 0.5f));
    Math::Mat4 ortho = Orthogonal(-3, 3, -1.5f, 1.5f, 1.2f, 15);
    EXPECT_TRUE(Math::IsEqualApprox(ViewportHalfExtents(ortho), Math::Vec2(3, 1.5f)));
    ortho = Orthogonal(-7, 7, -2.5f, 2.5f, 0.5f, 6);
    EXPECT_TRUE(Math::IsEqualApprox(ViewportHalfExtents(ortho), Math::Vec2(7, 2.5f)));

    std::array<Math::Vec3, kFrustumCornerCount> ep{};
    ASSERT_TRUE(Endpoints(Perspective(90, 1, 1, 40, false), Math::Mat4(1.0f), ep));
    EXPECT_TRUE(Math::IsEqualApprox(ep[0], Math::Vec3(-1, 1, -1) * 40.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[1], Math::Vec3(-1, -1, -1) * 40.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[2], Math::Vec3(1, 1, -1) * 40.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[3], Math::Vec3(1, -1, -1) * 40.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[4], Math::Vec3(-1, 1, -1) * 1.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[5], Math::Vec3(-1, -1, -1) * 1.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[6], Math::Vec3(1, 1, -1) * 1.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[7], Math::Vec3(1, -1, -1) * 1.0f));
    ASSERT_TRUE(Endpoints(Perspective(120, sqrt3, 0.8f, 10, true), Math::Mat4(1.0f), ep));
    EXPECT_TRUE(Math::IsEqualApprox(ep[0], Math::Vec3(-sqrt3, 1, -1) * 10.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[3], Math::Vec3(sqrt3, -1, -1) * 10.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[4], Math::Vec3(-sqrt3, 1, -1) * 0.8f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[7], Math::Vec3(sqrt3, -1, -1) * 0.8f));
    ASSERT_TRUE(Endpoints(Perspective(60, 1.2f, 0.5f, 15, false), Math::Mat4(1.0f), ep));
    EXPECT_TRUE(Math::IsEqualApprox(ep[0], Math::Vec3(-sqrt3 / 3 * 1.2f, sqrt3 / 3, -1) * 15.0f));
    EXPECT_TRUE(Math::IsEqualApprox(ep[5], Math::Vec3(-sqrt3 / 3 * 1.2f, -sqrt3 / 3, -1) * 0.5f));

    EXPECT_TRUE(DoctestApprox(LodMultiplier(Perspective(60, 1, 1, 40, false)), 2 * sqrt3 / 3));
    EXPECT_TRUE(DoctestApprox(LodMultiplier(Perspective(120, 1.5f, 0.5f, 20, false)), 3 * sqrt3));
    EXPECT_TRUE(DoctestApprox(LodMultiplier(Orthogonal(15, 20, 10, 12, 5, 15)), 5));
    EXPECT_TRUE(DoctestApprox(LodMultiplier(Orthogonal(-5, 15, -8, 10, 1.5f, 10)), 20));
    EXPECT_TRUE(DoctestApprox(LodMultiplier(FrustumProjectionAspect(1.0, 4.0f / 3.0f, {0.5f, -0.25f}, 0.5f, 50, false)),
                              8.0 / 3.0));
    EXPECT_TRUE(DoctestApprox(LodMultiplier(FrustumProjectionAspect(2.0, 1.2f, {-0.1f, 0.8f}, 1, 10, true)), 2));
}

// ---- Godot's tests (tests/core/math/test_aabb.cpp, test_geometry_3d.cpp) ----------------------------

TEST(SceneMath, GodotsAabbTests) {
    EXPECT_TRUE(HasSurface({{-1.5f, 2, -2.5f}, {4, 5, 6}}));
    EXPECT_TRUE(HasSurface({{-1.5f, 2, -2.5f}, {4, 0, 6}}));
    EXPECT_TRUE(HasSurface({{-1.5f, 2, -2.5f}, {4, 0, 0}}));
    EXPECT_FALSE(HasSurface(Math::AABB{}));

    EXPECT_EQ(LongestAxisSize({{-1.5f, 2, -2.5f}, {4, 5, 6}}), 6);

    const Math::AABB aabb{{-1.5f, 2, -2.5f}, {4, 5, 6}};
    const auto grown = [&aabb](float by) {
        Math::AABB result = aabb;
        GrowBy(result, by);
        return result;
    };
    const auto boxIs = [](const Math::AABB &box, const Math::AABB &expected) {
        return Math::IsEqualApprox(box.position, expected.position) && Math::IsEqualApprox(box.size, expected.size);
    };
    EXPECT_TRUE(boxIs(grown(0.25f), {{-1.75f, 1.75f, -2.75f}, {4.5f, 5.5f, 6.5f}}));
    EXPECT_TRUE(boxIs(grown(-0.25f), {{-1.25f, 2.25f, -2.25f}, {3.5f, 4.5f, 5.5f}}));
    EXPECT_TRUE(boxIs(grown(-10), {{8.5f, 12, 7.5f}, {-16, -15, -14}}));
}

TEST(SceneMath, GodotsComputeConvexMeshPointsTest) {
    // Geometry3D::build_box_planes(Vector3(5, 5, 5)).
    const std::array<Math::Plane, 6> boxPlanes = {Math::Plane{{1, 0, 0}, 5}, Math::Plane{{-1, 0, 0}, 5},
                                                  Math::Plane{{0, 1, 0}, 5}, Math::Plane{{0, -1, 0}, 5},
                                                  Math::Plane{{0, 0, 1}, 5}, Math::Plane{{0, 0, -1}, 5}};
    const std::vector<Math::Vec3> cube = {{-5, -5, -5}, {5, -5, -5}, {-5, 5, -5}, {5, 5, -5},
                                          {-5, -5, 5},  {5, -5, 5},  {-5, 5, 5},  {5, 5, 5}};
    EXPECT_EQ(ComputeConvexMeshPoints(boxPlanes.data(), static_cast<int>(boxPlanes.size())), cube);
}

// ---- What no script reaches: quantize, project_range_in_plane, fposmodp, set_look_at, the errors ----

TEST(SceneMath, QuantizeMovesTheCornersOutToMultiplesOfTheUnit) {
    const Math::AABB box = Quantized({{0.2f, -0.7f, 1.4f}, {1.5f, 0.2f, 0.05f}}, 0.5f);
    EXPECT_NEAR(box.position.x, 0.0f, 1e-6f);
    EXPECT_NEAR(box.position.y, -1.0f, 1e-6f);
    EXPECT_NEAR(box.position.z, 1.0f, 1e-6f);
    EXPECT_NEAR(box.size.x, 2.0f, 1e-6f);
    EXPECT_NEAR(box.size.y, 1.0f, 1e-6f);
    EXPECT_NEAR(box.size.z, 0.5f, 1e-6f);

    EXPECT_EQ(FposModP(-0.5f, 2.0f), 1.5f);
    EXPECT_EQ(FposModP(3.5f, 2.0f), 1.5f);
    EXPECT_FALSE(std::signbit(FposModP(-0.0f, 1.0f))); // never a negative zero
}

TEST(SceneMath, ProjectRangeInPlaneGivesTheBoxsDistancesFromThePlane) {
    float rMin = 0.0f;
    float rMax = 0.0f;
    ProjectRangeInPlane({{0, 0, 0}, {2, 2, 2}}, {{0, 1, 0}, 5}, rMin, rMax);
    EXPECT_EQ(rMin, -5.0f);
    EXPECT_EQ(rMax, -3.0f);
    ProjectRangeInPlane({{0, 0, 0}, {2, 4, 2}}, {{0.6f, 0, -0.8f}, -1}, rMin, rMax);
    EXPECT_NEAR(rMin, 0.6f - 0.8f + 1.0f - (0.6f + 0.8f), 1e-6f);
    EXPECT_NEAR(rMax, 0.6f - 0.8f + 1.0f + (0.6f + 0.8f), 1e-6f);
}

TEST(SceneMath, SetLookAtAndTheChecksGodotsMathChecksMake) {
    Math::Mat4 transform(1.0f);
    SetLookAt(transform, {0, 0, 5}, {0, 0, 0}, {0, 1, 0});
    EXPECT_TRUE(Math::IsEqualApprox(Math::Vec3(transform[3]), Math::Vec3(0, 0, 5)));
    EXPECT_TRUE(Math::IsEqualApprox(Math::Vec3(transform[2]), Math::Vec3(0, 0, 1))); // -Z looks at the target
    EXPECT_TRUE(Math::IsEqualApprox(Math::Vec3(transform[0]), Math::Vec3(1, 0, 0)));

    const Math::Mat4 before = transform;
    SetLookAt(transform, {1, 2, 3}, {1, 2, 3}, {0, 1, 0}); // eye on the target: left as it was
    EXPECT_EQ(transform, before);

    // A basis without an inverse stays as it is; a frustum with an empty side is the identity.
    const Math::Basis singular = Math::Basis::FromRows({1, 2, 3}, {2, 4, 6}, {0, 0, 1});
    EXPECT_EQ(BasisInverse(singular), singular);
    EXPECT_EQ(FrustumProjection(1, 1, 0, 1, 1, 2), Math::Mat4(1.0f));

    EXPECT_EQ(Normalized(Math::Vec3(0.0f)), Math::Vec3(0.0f));
    EXPECT_EQ(GetAnyPerpendicular(Math::Vec3(0.0f)), Math::Vec3(0.0f));
    EXPECT_TRUE(Math::IsEqualApprox(GetAnyPerpendicular({0, 1, 0}), Math::Vec3(0, 0, -1)));
}
