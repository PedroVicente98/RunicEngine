// REN-5's Done when: 50,000 static instances cost nothing per frame unless they change; a 20 km walk shows no jitter
// and no hitch; the cost per changed instance is measured and recorded (ARCHITECTURE.md › Measurements). The
// presenter's tests use a device: without a GPU they skip, as the other scene tests do.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "Scene/CellOffsets.hpp"
#include "SceneRenderer.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;
using Core::RenderInstanceId;
using Core::WorldPosition;
using RenderData::ShapeInstanceList;
using RenderData::ShapeInstanceWriter;
using RenderData::ShapeKind;

namespace {

constexpr Math::Quat kNoTurn{1.0f, 0.0f, 0.0f, 0.0f};
const Math::Vec3 kUnit{1.0f};
constexpr double kReachM = 4'000.0;

struct Shape {
    std::uint64_t id = 0;
    WorldPosition position;
    RenderData::PackedColor color = RenderData::kDebugInactive;
    ShapeKind kind = ShapeKind::Box;
    Math::Vec3 size{1.0f};
};

void Write(ShapeInstanceWriter &writer, ShapeInstanceList &list, const std::vector<Shape> &shapes) {
    writer.Begin(list);
    for (const Shape &shape : shapes) {
        writer.Add(RenderInstanceId(shape.id), shape.kind, shape.position, kNoTurn, shape.size, shape.color);
    }
    writer.End();
}

std::vector<Shape> Row(std::uint32_t count, WorldPosition start = {}) {
    std::vector<Shape> shapes;
    shapes.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        shapes.push_back({i + 1u, {start.x + 2.0 * i, start.y, start.z}});
    }
    return shapes;
}

// A camera 6 m behind and 3 m above the scene's origin, looking at it.
CameraSpec CameraAt(WorldPosition origin) {
    CameraSpec camera;
    const Math::Vec3 eye(0.0f, 3.0f, 6.0f);
    const Math::Quat look = Math::LookRotation(Math::Normalize(-eye), Math::Vec3(0.0f, 1.0f, 0.0f));
    camera.transform = Math::ComposeTransform(eye, look, kUnit);
    camera.origin = origin;
    return camera;
}

double Microseconds(std::chrono::steady_clock::duration duration) {
    return std::chrono::duration<double, std::micro>(duration).count();
}

} // namespace

// ---- camera-relative cells -------------------------------------------------------------------------------------

TEST(CellOffsets, ACellIsWorkedOutOncePerFrame) {
    Detail::CellOffsets offsets;
    offsets.Begin({100.0, 0.0, 0.0}, kReachM);
    const Math::Vec3 *first = offsets.Offset({2, 0, 0});
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(*first, Math::Vec3(28.0f, 0.0f, 0.0f)); // cell 2 starts at 128 m
    ASSERT_NE(offsets.Offset({2, 0, 0}), nullptr);
    ASSERT_NE(offsets.Offset({0, 0, 0}), nullptr);
    EXPECT_EQ(offsets.Count(), 2u);
    offsets.Begin({100.0, 0.0, 0.0}, kReachM); // a new frame starts counting again
    EXPECT_EQ(offsets.Count(), 0u);
}

TEST(CellOffsets, ACellOutOfReachHasNoOffset) {
    Detail::CellOffsets offsets;
    offsets.Begin({0.0, 0.0, 0.0}, kReachM);
    EXPECT_EQ(offsets.Offset({100, 0, 0}), nullptr); // 6.4 km away
    EXPECT_EQ(offsets.Offset({0, 0, -63}), nullptr); // -4,032 m
    EXPECT_NE(offsets.Offset({0, 0, -62}), nullptr); // -3,968 m
    EXPECT_EQ(offsets.Count(), 1u);
    // Far from the world's origin, reach is measured from the camera all the same.
    offsets.Begin({8'000'000.0, 0.0, 0.0}, kReachM);
    EXPECT_NE(offsets.Offset(RenderData::CellOf({8'000'010.0, 0.0, 0.0})), nullptr);
    EXPECT_EQ(offsets.Offset({0, 0, 0}), nullptr);
}

TEST(CellOffsets, ATwentyKilometreWalkKeepsEveryInstanceExact) {
    // An instance 3 m ahead of a walker: in the scene's space it must be 3 m ahead at every step, as exactly as it
    // is at the world's origin. With positions relative to the world's origin, the float step at 20 km is 2 mm.
    Detail::CellOffsets offsets;
    constexpr double kStepM = 0.37;
    constexpr double kWalkM = 20'000.0;
    double worst = 0.0;
    for (double walked = 0.0; walked <= kWalkM; walked += kStepM) {
        const WorldPosition camera{walked + 0.123, 1.5, -walked * 0.75};
        const WorldPosition instance{camera.x + 3.0, camera.y, camera.z};
        const RenderData::RenderCell cell = RenderData::CellOf(instance);
        const Math::Vec3 inCell = RenderData::OffsetInCell(instance, cell);
        offsets.Begin(camera, kReachM);
        const Math::Vec3 *offset = offsets.Offset(cell);
        ASSERT_NE(offset, nullptr);
        const Math::Vec3 seen = *offset + inCell;
        worst = std::max({worst, std::abs(seen.x - 3.0), std::abs(seen.y - 0.0), std::abs(seen.z - 0.0)});
    }
    EXPECT_LT(worst, 1e-5); // a few micrometres: two floats under 64 m, added
}

// ---- the presenter ---------------------------------------------------------------------------------------------

TEST(Presenter, ShapesSeenForTheFirstTimeBecomeInstances) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    std::vector<Shape> shapes = Row(3);
    shapes[1].kind = ShapeKind::Sphere;
    shapes[2].kind = ShapeKind::Capsule;
    shapes[2].size = Math::Vec3(0.6f, 1.8f, 0.6f);
    Write(writer, list, shapes);

    const ShapePresentStats stats = renderer.Value()->PresentShapes(list);
    EXPECT_TRUE(stats.applied);
    EXPECT_TRUE(stats.comparedAll); // a new layout
    EXPECT_EQ(stats.created, 3u);
    EXPECT_EQ(stats.updated, 0u);
    EXPECT_EQ(stats.freed, 0u);
    EXPECT_EQ(renderer.Value()->PresentedShapeCount(), 3u);
    ExpectValidationClean(*test.device);
}

TEST(Presenter, AListAlreadyAppliedIsNotRead) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    const std::vector<Shape> shapes = Row(4);
    Write(writer, list, shapes);
    renderer.Value()->PresentShapes(list);

    Write(writer, list, shapes); // nothing moved: the same revision
    const ShapePresentStats stats = renderer.Value()->PresentShapes(list);
    EXPECT_FALSE(stats.applied);
    EXPECT_EQ(stats.created + stats.updated + stats.freed, 0u);
}

TEST(Presenter, OnlyTheChangedShapesAreUpdated) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    std::vector<Shape> shapes = Row(10);
    Write(writer, list, shapes);
    renderer.Value()->PresentShapes(list);

    shapes[2].position.z = 0.5;                           // moved
    shapes[5].color = RenderData::kDebugHarmful;          // recolored
    shapes[7].kind = ShapeKind::Cylinder;                 // another kind
    shapes[9].position.x += RenderData::kRenderCellSizeM; // into the next cell
    Write(writer, list, shapes);
    const ShapePresentStats stats = renderer.Value()->PresentShapes(list);
    EXPECT_TRUE(stats.applied);
    EXPECT_FALSE(stats.comparedAll);
    EXPECT_EQ(stats.updated, 4u);
    EXPECT_EQ(stats.created + stats.freed, 0u);
}

TEST(Presenter, ShapesThatLeaveAreFreedAndNewOnesMade) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    std::vector<Shape> shapes = Row(5);
    Write(writer, list, shapes);
    renderer.Value()->PresentShapes(list);

    shapes.erase(shapes.begin() + 1); // shape 2 leaves
    shapes.push_back({100, {-3.0, 0.0, 0.0}});
    Write(writer, list, shapes);
    const ShapePresentStats stats = renderer.Value()->PresentShapes(list);
    EXPECT_TRUE(stats.comparedAll);
    EXPECT_EQ(stats.created, 1u);
    EXPECT_EQ(stats.freed, 1u);
    EXPECT_EQ(stats.updated, 0u); // the others kept their instances, unchanged
    EXPECT_EQ(renderer.Value()->PresentedShapeCount(), 5u);
}

TEST(Presenter, AListWhoseBaseWasSkippedIsComparedWhole) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    std::vector<Shape> shapes = Row(6);
    Write(writer, list, shapes);
    renderer.Value()->PresentShapes(list);

    shapes[0].position.y = 1.0;
    Write(writer, list, shapes); // never presented
    shapes[4].position.y = 1.0;
    Write(writer, list, shapes);
    const ShapePresentStats stats = renderer.Value()->PresentShapes(list);
    EXPECT_TRUE(stats.comparedAll);
    EXPECT_EQ(stats.updated, 2u); // both changes, though the list names only the last
}

TEST(Presenter, FiftyThousandStaticShapesCostNothingPerFrame) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    constexpr std::uint32_t kShapes = 50'000;
    constexpr int kFrames = 100;
    ShapeInstanceWriter writer(kShapes);
    ShapeInstanceList list(kShapes);
    const std::vector<Shape> shapes = Row(kShapes);
    Write(writer, list, shapes);
    EXPECT_EQ(renderer.Value()->PresentShapes(list).created, kShapes);

    std::uint32_t touched = 0;
    std::chrono::steady_clock::duration presenting{};
    for (int frame = 0; frame < kFrames; ++frame) {
        Write(writer, list, shapes); // the extractor's frame: the same shapes
        const auto start = std::chrono::steady_clock::now();
        const ShapePresentStats stats = renderer.Value()->PresentShapes(list);
        presenting += std::chrono::steady_clock::now() - start;
        touched += stats.created + stats.updated + stats.freed + (stats.applied ? 1u : 0u);
    }
    const double perFrame = Microseconds(presenting) / kFrames;
    EXPECT_EQ(touched, 0u);
    std::printf("[ measure  ] presenting 50,000 unchanged shapes: %.3f us per frame\n", perFrame);
    RecordProperty("unchanged_frame_us", std::to_string(perFrame));
}

TEST(Presenter, TheCostPerChangedShapeIsMeasured) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    constexpr std::uint32_t kShapes = 10'000;
    constexpr int kFrames = 20;
    ShapeInstanceWriter writer(kShapes);
    ShapeInstanceList list(kShapes);
    std::vector<Shape> shapes = Row(kShapes);
    Write(writer, list, shapes);
    renderer.Value()->PresentShapes(list);

    std::chrono::steady_clock::duration presenting{};
    std::uint32_t updated = 0;
    for (int frame = 0; frame < kFrames; ++frame) {
        for (Shape &shape : shapes) {
            shape.position.y += 0.01; // every shape moves
        }
        Write(writer, list, shapes);
        const auto start = std::chrono::steady_clock::now();
        updated += renderer.Value()->PresentShapes(list).updated;
        presenting += std::chrono::steady_clock::now() - start;
    }
    EXPECT_EQ(updated, kShapes * kFrames);
    const double perShape = Microseconds(presenting) * 1000.0 / updated;
    std::printf("[ measure  ] presenting a changed shape: %.1f ns\n", perShape);
    RecordProperty("changed_shape_ns", std::to_string(perShape));
}

TEST(Presenter, AShapeTwentyKilometresOutDrawsAsItDoesAtTheOrigin) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    const Extent size{128, 96};
    std::vector<std::vector<std::byte>> images;
    for (const WorldPosition origin : {WorldPosition{0.0, 0.0, 0.0}, WorldPosition{20'000.25, 0.0, -15'000.5}}) {
        auto renderer = SceneRenderer::Create(*test.device);
        ASSERT_TRUE(renderer) << renderer.GetError().message;
        const RenderTargetId target = renderer.Value()->CreateRenderTarget(size);
        ShapeInstanceWriter writer;
        ShapeInstanceList list;
        // A box and a sphere around the scene's origin, wherever that is in the world.
        Write(writer, list,
              {{1, {origin.x, origin.y + 0.5, origin.z}, RenderData::kDebugAuthoritative},
               {2, {origin.x + 1.5, origin.y + 0.5, origin.z - 1.0}, RenderData::kDebugQuery, ShapeKind::Sphere}});
        renderer.Value()->PresentShapes(list);
        renderer.Value()->Render(target, CameraAt(origin));
        test.device->Flush();
        EXPECT_EQ(renderer.Value()->LastRenderStats().visibleInstances, 2u);
        images.push_back(test.device->GetTextureData(renderer.Value()->GetRenderTargetTexture(target)));
    }
    ASSERT_EQ(images[0].size(), images[1].size());
    EXPECT_TRUE(images[0] == images[1]) << "the scene 20 km out does not draw as it does at the origin";
    ExpectValidationClean(*test.device);
}

TEST(Presenter, AWalkOfTwentyKilometresPresentsNothingAndRebasesNothing) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    const RenderTargetId target = renderer.Value()->CreateRenderTarget({64, 64});
    // A post every 100 m along the walk: the camera passes them all, and none of them moves.
    constexpr double kWalkM = 20'000.0;
    constexpr double kPostSpacingM = 100.0;
    constexpr double kStepM = 250.0;
    std::vector<Shape> posts;
    for (double x = 0.0; x <= kWalkM; x += kPostSpacingM) {
        posts.push_back({posts.size() + 1u, {x, 0.5, 0.0}});
    }
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    Write(writer, list, posts);
    renderer.Value()->PresentShapes(list);

    std::uint32_t touched = 0;
    std::uint32_t mostCells = 0;
    double slowestUs = 0.0;
    double totalUs = 0.0;
    int frames = 0;
    for (double walked = 0.0; walked <= kWalkM; walked += kStepM, ++frames) {
        Write(writer, list, posts);
        const ShapePresentStats stats = renderer.Value()->PresentShapes(list);
        touched += stats.created + stats.updated + stats.freed;
        const auto start = std::chrono::steady_clock::now();
        renderer.Value()->Render(target, CameraAt({walked, 0.0, 0.0}));
        test.device->Flush();
        const double us = Microseconds(std::chrono::steady_clock::now() - start);
        if (frames > 0) { // the first frame compiles the pipelines
            slowestUs = std::max(slowestUs, us);
            totalUs += us;
        }
        mostCells = std::max(mostCells, renderer.Value()->LastRenderStats().cellOffsets);
    }
    EXPECT_EQ(touched, 0u);     // no instance was sent again: no rebase
    EXPECT_LE(mostCells, 128u); // only cells within the camera's reach got an offset
    std::printf("[ measure  ] a 20 km walk: %d frames, %.0f us per frame after the first, the slowest %.0f us\n",
                frames, totalUs / (frames - 1), slowestUs);
    ExpectValidationClean(*test.device);
}

// Slice 12 (COOK-1's cooked meshes in RunicClient): a mesh instance made in its render cell 8,600 km out draws as it
// does at the origin, and a mirrored one (scale -1 on x) of a one-sided quad symmetric about x = 0 draws the same
// image: its winding is flipped, so its faces are not culled away.
TEST(Presenter, AMeshInstanceInItsCellFarOutAndMirroredDrawsAsItDoesAtTheOrigin) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    const Extent size{128, 96};
    // A 2 m quad standing at z = 0, facing +z (toward the camera): clockwise seen from the front, Godot's front face.
    const std::vector<Math::Vec3> positions{{-1, 0, 0}, {1, 0, 0}, {1, 2, 0}, {-1, 2, 0}};
    const std::vector<Math::Vec3> normals(4, Math::Vec3(0, 0, 1));
    const std::vector<std::uint32_t> indices{0, 2, 1, 0, 3, 2};
    struct Case {
        WorldPosition at;
        Math::Vec3 scale;
    };
    std::vector<std::vector<std::byte>> images;
    for (const Case &c : {Case{{0.0, 0.0, 0.0}, kUnit}, Case{{8'600'000.25, 0.0, -0.5}, kUnit},
                          Case{{8'600'000.25, 0.0, -0.5}, {-1.0f, 1.0f, 1.0f}}, Case{{0.0, 0.0, 0.0}, Math::Vec3(0)}}) {
        auto renderer = SceneRenderer::Create(*test.device);
        ASSERT_TRUE(renderer) << renderer.GetError().message;
        const RenderTargetId target = renderer.Value()->CreateRenderTarget(size);
        // Back faces culled, so a mirrored instance drawn with its winding unflipped would vanish.
        auto shader = renderer.Value()->CreateMaterialShader(
            {"engine:test_quad.gdshader",
             "shader_type spatial;\nrender_mode cull_back;\nvoid fragment() { ALBEDO = vec3(0.8, 0.5, 0.2); }\n"});
        ASSERT_TRUE(shader) << shader.GetError().message;
        const MaterialId material = renderer.Value()->CreateMaterial(shader.Value());
        const MeshSurfaceData surface{positions, normals, {}, {}, indices, material};
        const MeshId mesh = renderer.Value()->CreateMesh({&surface, 1});
        ASSERT_TRUE(mesh);
        renderer.Value()->CreateDirectionalLight(DirectionalLightSpec{}, Math::Mat4(1.0f)); // along -z, onto the quad
        if (c.scale != Math::Vec3(0)) { // the last case draws nothing: the background alone
            const RenderData::RenderCell cell = RenderData::CellOf(c.at);
            const Math::Mat4 transform = Math::ComposeTransform(RenderData::OffsetInCell(c.at, cell), kNoTurn, c.scale);
            ASSERT_TRUE(renderer.Value()->CreateInstance(mesh, cell, transform));
        }
        renderer.Value()->Render(target, CameraAt(c.at));
        test.device->Flush();
        EXPECT_EQ(renderer.Value()->LastRenderStats().visibleInstances, c.scale != Math::Vec3(0) ? 1u : 0u);
        images.push_back(test.device->GetTextureData(renderer.Value()->GetRenderTargetTexture(target)));
    }
    EXPECT_TRUE(images[0] != images[3]) << "the quad draws nothing";
    EXPECT_TRUE(images[0] == images[1]) << "the quad 8,600 km out does not draw as it does at the origin";
    EXPECT_TRUE(images[0] == images[2]) << "the mirrored quad does not draw as the quad does";
    ExpectValidationClean(*test.device);
}
