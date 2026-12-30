// REN-4: Core's DebugGeometry drawn by the scene renderer's debug layer (batched, depth-tested or over
// the scene, unshaded with the vertex color and its alpha, text, cached meshes), the layer toggles,
// Godot's basic view modes (unshaded, wireframe, overdraw) and the render info. The camera sits at
// the origin looking down -Z; every test reads the render target back.

#include "GpuTestSupport.hpp"
#include "RenderData/DebugDraw.hpp"
#include "RenderData/DebugGeometry.hpp"
#include "RenderData/DebugMeshes.hpp"
#include "SceneRenderer.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;
using RenderData::DebugBatch;
using RenderData::DebugDraw;
using RenderData::DebugGeometry;
using RenderData::PackABGR;

namespace {

constexpr Extent kTarget{64, 64};
constexpr std::size_t kRgba = 4;
constexpr int kTolerance = 8; // per channel, as the reference match
constexpr std::uint8_t kOpaque = 255;

// A lit material: the scene lights its albedo (no light and a black ambient leave it black); both
// faces drawn.
constexpr const char *kFlatShader = R"(shader_type spatial;
render_mode cull_disabled;
uniform vec3 albedo : source_color = vec3(1.0);
void fragment() {
    ALBEDO = albedo;
}
)";

struct Pixel {
    int r = 0, g = 0, b = 0, a = 0;
};

class DebugLayerTest : public ::testing::Test {
  protected:
    TestDevice test;
    std::unique_ptr<SceneRenderer> renderer;
    RenderTargetId target;
    MaterialShaderId flatShader;

    void SetUp() override {
        test = MakeTestDevice();
        if (!test.device) {
            return;
        }
        auto created = SceneRenderer::Create(*test.device);
        ASSERT_TRUE(created) << created.GetError().message;
        renderer = std::move(created).Value();
        target = renderer->CreateRenderTarget(kTarget);
        ASSERT_TRUE(target);
        EnvironmentSpec environment;
        environment.backgroundColor = Math::Vec3(0.0f);
        environment.ambientColor = Math::Vec3(0.0f);
        renderer->SetEnvironment(environment);
        auto shader = renderer->CreateMaterialShader({"engine:test_flat.gdshader", kFlatShader});
        ASSERT_TRUE(shader) << shader.GetError().message;
        flatShader = shader.Value();
    }

    // A square facing the camera at depth z (negative: in front), halfSize metres from its center.
    InstanceId Square(float z, float halfSize, Math::Vec3 albedo, float x = 0.0f) {
        const std::array<Math::Vec3, 4> positions{Math::Vec3(x - halfSize, -halfSize, z),
                                                  Math::Vec3(x + halfSize, -halfSize, z),
                                                  Math::Vec3(x - halfSize, halfSize, z),
                                                  Math::Vec3(x + halfSize, halfSize, z)};
        const std::array<std::uint32_t, 6> indices{0, 2, 1, 2, 3, 1}; // clockwise seen from the camera: Godot's front
        const MaterialId material = renderer->CreateMaterial(flatShader);
        EXPECT_TRUE(renderer->SetMaterialParameter(material, "albedo", Color(albedo.x, albedo.y, albedo.z)));
        const MeshSurfaceData surface{positions, {}, {}, {}, indices, material, {}, {}};
        const MeshId mesh = renderer->CreateMesh({&surface, 1});
        EXPECT_TRUE(mesh);
        return renderer->CreateInstance(mesh, Math::Mat4(1.0f));
    }

    std::vector<std::byte> Draw() {
        renderer->Render(target, CameraSpec{});
        return TextureBytes(*test.device, renderer->GetRenderTargetTexture(target));
    }

    static Pixel At(const std::vector<std::byte> &image, std::uint32_t x, std::uint32_t y) {
        const std::size_t i = (static_cast<std::size_t>(y) * kTarget.width + x) * kRgba;
        return {std::to_integer<int>(image[i]), std::to_integer<int>(image[i + 1]),
                std::to_integer<int>(image[i + 2]), std::to_integer<int>(image[i + 3])};
    }
    static Pixel Center(const std::vector<std::byte> &image) {
        return At(image, kTarget.width / 2, kTarget.height / 2);
    }
};

#define RUNIC_REQUIRE_RENDERER()                                                                   \
    RUNIC_REQUIRE_TEST_DEVICE(test);                                                               \
    ASSERT_TRUE(renderer)

// A big triangle around the view's center, at depth z.
void CenterTriangle(DebugDraw &draw, float z, RenderData::PackedColor color) {
    draw.FillTriangle(Math::Vec3(-4.0f, -4.0f, z), Math::Vec3(4.0f, -4.0f, z), Math::Vec3(0.0f, 4.0f, z), color);
}

} // namespace

TEST_F(DebugLayerTest, EveryShapeAndTextDrawsBatched) {
    RUNIC_REQUIRE_RENDERER();
    DebugGeometry geometry;
    DebugDraw world(geometry, DebugBatch::WorldDepth);
    const Math::Vec3 ahead(0.0f, 0.0f, -6.0f);
    const auto red = PackABGR(255, 0, 0);
    world.DrawGridXZ(5.0f, 1.0f, red);
    world.DrawLine(ahead, ahead + Math::Vec3(1.0f, 0.0f, 0.0f), red);
    world.DrawRay(ahead, Math::Vec3(0.0f, 1.0f, 0.0f), 1.0f, red);
    world.DrawArrow(ahead, ahead + Math::Vec3(0.0f, 0.0f, 1.0f), red);
    world.DrawAABB(ahead - Math::Vec3(0.5f), ahead + Math::Vec3(0.5f), red);
    world.DrawOBB(ahead, Math::Vec3(1, 0, 0), Math::Vec3(0, 1, 0), Math::Vec3(0, 0, 1), Math::Vec3(0.5f), red);
    world.DrawCircle(ahead, Math::Vec3(0, 1, 0), 1.0f, red);
    world.DrawSphere(ahead, 1.0f, red);
    world.DrawCylinder(ahead, ahead + Math::Vec3(0, 1, 0), 0.5f, red);
    world.DrawCapsule(ahead, ahead + Math::Vec3(0, 1, 0), 0.5f, red);
    world.DrawCone(ahead, Math::Vec3(0, 1, 0), 1.0f, 0.5f, red);
    world.DrawArcSector(ahead, Math::Vec3(0, 0, 1), Math::Vec3(0, 1, 0), 0.5f, 2.0f, 1.0f, red);
    world.DrawArcVolume(ahead, Math::Vec3(0, 0, 1), Math::Vec3(0, 1, 0), 0.5f, 2.0f, 1.0f, 1.0f, red);
    world.DrawText(ahead, "engine:test_text", red);
    CenterTriangle(world, -8.0f, red);
    DebugDraw overlay(geometry, DebugBatch::Overlay);
    overlay.DrawLine(ahead, ahead + Math::Vec3(1.0f, 1.0f, 0.0f), red);
    overlay.DrawText(ahead, "overlay", red);
    CenterTriangle(overlay, -9.0f, red);
    renderer->SetDebugGeometry(geometry);

    (void)Draw();
    const RenderStats &stats = renderer->LastRenderStats();
    // One draw per batch and primitive: lines, triangles and text in each of the two batches.
    EXPECT_EQ(stats.debug.drawCalls, 6u);
    EXPECT_EQ(stats.debug.objects, 6u);
    std::uint32_t vertices = 0;
    for (const DebugBatch batch : {DebugBatch::WorldDepth, DebugBatch::Overlay}) {
        vertices += geometry.VertexCount(batch, RenderData::DebugPrimitive::Lines) +
                    geometry.VertexCount(batch, RenderData::DebugPrimitive::Triangles);
    }
    EXPECT_GT(stats.debugVertices, vertices); // the text's quads come on top
    EXPECT_GE(stats.debug.primitives, vertices / 3);
    EXPECT_EQ(stats.visible.drawCalls, stats.debug.drawCalls); // no scene instance
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, WorldDepthHidesBehindTheSceneAndOverlayDoesNot) {
    RUNIC_REQUIRE_RENDERER();
    Square(-2.0f, 5.0f, Math::Vec3(1.0f)); // unlit: black over the black background, but it has depth
    DebugGeometry geometry;
    DebugDraw world(geometry, DebugBatch::WorldDepth);
    CenterTriangle(world, -5.0f, PackABGR(255, 0, 0));
    renderer->SetDebugGeometry(geometry);
    Pixel center = Center(Draw());
    EXPECT_LE(center.r, kTolerance) << "the depth-tested triangle is behind the square";

    DebugDraw overlay(geometry, DebugBatch::Overlay);
    CenterTriangle(overlay, -5.0f, PackABGR(0, 255, 0));
    renderer->SetDebugGeometry(geometry);
    center = Center(Draw());
    EXPECT_GE(center.g, kOpaque - kTolerance) << "the overlay triangle draws over the square";
    EXPECT_LE(center.r, kTolerance);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, FilledShapesKeepTheirOpacity) {
    RUNIC_REQUIRE_RENDERER();
    DebugGeometry geometry;
    DebugDraw overlay(geometry, DebugBatch::Overlay);
    CenterTriangle(overlay, -5.0f, PackABGR(255, 0, 0, 128));
    renderer->SetDebugGeometry(geometry);
    const Pixel center = Center(Draw());
    // Half of linear red over black, back to sRGB by the tonemapper: 0.502 -> 187.
    EXPECT_NEAR(center.r, 187, kTolerance);
    EXPECT_LE(center.g, kTolerance);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, TextDraws) {
    RUNIC_REQUIRE_RENDERER();
    const std::vector<std::byte> empty = Draw();
    DebugGeometry geometry;
    DebugDraw overlay(geometry, DebugBatch::Overlay);
    overlay.DrawText(Math::Vec3(0.0f, 0.0f, -5.0f), "HH", PackABGR(255, 255, 255));
    renderer->SetDebugGeometry(geometry);
    const std::vector<std::byte> image = Draw();
    std::size_t lit = 0;
    for (std::uint32_t y = 0; y < kTarget.height; y++) {
        for (std::uint32_t x = 0; x < kTarget.width; x++) {
            lit += At(image, x, y).r > kOpaque / 2 ? 1 : 0;
            EXPECT_LE(At(empty, x, y).r, kTolerance);
        }
    }
    EXPECT_GT(lit, 0u) << "the glyphs' pixels";
    EXPECT_EQ(renderer->LastRenderStats().debug.drawCalls, 1u);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, ACachedMeshDrawsWhereItsInstanceIs) {
    RUNIC_REQUIRE_RENDERER();
    RenderData::DebugMeshLibrary library;
    auto mesh = std::make_shared<RenderData::DebugMesh>();
    mesh->trianglePositions = {Math::Vec3(-4, -4, 0), Math::Vec3(4, -4, 0), Math::Vec3(0, 4, 0)};
    mesh->triangleColors.assign(3, PackABGR(0, 0, 255));
    const Core::DebugMeshId id{7};
    library.Put(id, mesh);
    DebugGeometry geometry;
    ASSERT_TRUE(geometry.AddMeshInstance({id, DebugBatch::Overlay, Math::Vec3(0.0f, 0.0f, -5.0f)}));
    renderer->SetDebugGeometry(geometry, &library);
    Pixel center = Center(Draw());
    EXPECT_GE(center.b, kOpaque - kTolerance);
    EXPECT_EQ(renderer->LastRenderStats().debug.drawCalls, 1u);

    // Moved aside, the center is empty again.
    geometry.Clear();
    ASSERT_TRUE(geometry.AddMeshInstance({id, DebugBatch::Overlay, Math::Vec3(100.0f, 0.0f, -5.0f)}));
    renderer->SetDebugGeometry(geometry, &library);
    center = Center(Draw());
    EXPECT_LE(center.b, kTolerance);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, AHiddenLayerDrawsNothing) {
    RUNIC_REQUIRE_RENDERER();
    DebugGeometry geometry;
    DebugDraw overlay(geometry, DebugBatch::Overlay);
    CenterTriangle(overlay, -5.0f, PackABGR(255, 255, 255));
    renderer->SetDebugGeometry(geometry);
    EXPECT_TRUE(renderer->IsDebugLayerVisible(DebugLayer::Shapes));
    renderer->SetDebugLayerVisible(DebugLayer::Shapes, false);
    EXPECT_FALSE(renderer->IsDebugLayerVisible(DebugLayer::Shapes));
    EXPECT_LE(Center(Draw()).r, kTolerance);
    EXPECT_EQ(renderer->LastRenderStats().debug.drawCalls, 0u);
    renderer->SetDebugLayerVisible(DebugLayer::Shapes, true);
    EXPECT_GE(Center(Draw()).r, kOpaque - kTolerance);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, ThePhysicsGeometryIsItsOwnLayer) {
    // Slice 11: the physics geometry draws like the debug shapes, over the scene from its Overlay batch, and hides
    // apart from them.
    RUNIC_REQUIRE_RENDERER();
    DebugGeometry physics;
    DebugDraw overlay(physics, DebugBatch::Overlay);
    CenterTriangle(overlay, -5.0f, PackABGR(0, 255, 0));
    renderer->SetPhysicsGeometry(physics);
    EXPECT_TRUE(renderer->IsDebugLayerVisible(DebugLayer::Physics));
    EXPECT_GE(Center(Draw()).g, kOpaque - kTolerance);
    renderer->SetDebugLayerVisible(DebugLayer::Shapes, false); // the shapes' switch leaves it drawn
    EXPECT_GE(Center(Draw()).g, kOpaque - kTolerance);
    renderer->SetDebugLayerVisible(DebugLayer::Physics, false);
    EXPECT_LE(Center(Draw()).g, kTolerance);
    EXPECT_EQ(renderer->LastRenderStats().debug.drawCalls, 0u);
    renderer->SetDebugLayerVisible(DebugLayer::Shapes, true);
    renderer->SetDebugLayerVisible(DebugLayer::Physics, true);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, UnshadedShowsTheAlbedo) {
    RUNIC_REQUIRE_RENDERER();
    Square(-3.0f, 5.0f, Math::Vec3(0.6f)); // sRGB 0.6: 153
    EXPECT_EQ(renderer->GetViewMode(), ViewMode::Normal);
    EXPECT_LE(Center(Draw()).r, kTolerance) << "no light, no ambient: black";
    renderer->SetViewMode(ViewMode::Unshaded);
    EXPECT_EQ(renderer->GetViewMode(), ViewMode::Unshaded);
    const Pixel center = Center(Draw());
    EXPECT_NEAR(center.r, 153, 3 * kTolerance) << "the albedo under an ambient light of 1";
    EXPECT_EQ(center.r, center.g);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, WireframeDrawsOnlyTheEdges) {
    RUNIC_REQUIRE_RENDERER();
    EnvironmentSpec environment;
    environment.backgroundColor = Math::Vec3(0.5f);
    renderer->SetEnvironment(environment);
    renderer->SetViewMode(ViewMode::Unshaded);
    // One triangle whose edges stay far from the center.
    const std::array<Math::Vec3, 3> positions{Math::Vec3(-6, -4, -3), Math::Vec3(6, -4, -3), Math::Vec3(0, 8, -3)};
    const std::array<std::uint32_t, 3> indices{0, 1, 2};
    const MaterialId material = renderer->CreateMaterial(flatShader);
    ASSERT_TRUE(renderer->SetMaterialParameter(material, "albedo", Color(1.0f, 0.0f, 0.0f)));
    const MeshSurfaceData surface{positions, {}, {}, {}, indices, material, {}, {}};
    ASSERT_TRUE(renderer->CreateInstance(renderer->CreateMesh({&surface, 1}), Math::Mat4(1.0f)));
    EXPECT_GE(Center(Draw()).r, kOpaque - kTolerance) << "filled";
    renderer->SetViewMode(ViewMode::Wireframe);
    const Pixel center = Center(Draw());
    EXPECT_EQ(center.r, center.g) << "the background shows through the triangle's inside";
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, OverdrawAddsUpTheSurfaces) {
    RUNIC_REQUIRE_RENDERER();
    EnvironmentSpec environment;
    environment.backgroundColor = Math::Vec3(0.5f); // overdraw clears to black whatever the background
    renderer->SetEnvironment(environment);
    Square(-2.0f, 0.5f, Math::Vec3(1.0f), -0.5f); // covers the left of the center only
    Square(-3.0f, 10.0f, Math::Vec3(1.0f));       // covers everything
    renderer->SetViewMode(ViewMode::Overdraw);
    const std::vector<std::byte> image = Draw();
    const Pixel once = At(image, kTarget.width - 2, kTarget.height / 2);
    const Pixel twice = At(image, kTarget.width / 2 - 2, kTarget.height / 2);
    // Godot's overdraw material adds (0.4, 0.8, 0.8) x 0.1 per surface: linear 0.08 then 0.16 green.
    EXPECT_NEAR(once.g, 79, kTolerance);
    EXPECT_NEAR(twice.g, 110, kTolerance);
    EXPECT_LT(once.r, once.g);
    ExpectValidationClean(*test.device);
}

TEST_F(DebugLayerTest, RenderInfoCountsObjectsPrimitivesAndDrawCalls) {
    RUNIC_REQUIRE_RENDERER();
    Square(-3.0f, 1.0f, Math::Vec3(1.0f));
    Square(-4.0f, 1.0f, Math::Vec3(1.0f));
    (void)Draw();
    const RenderStats &stats = renderer->LastRenderStats();
    EXPECT_EQ(stats.visible.objects, 2u);
    EXPECT_EQ(stats.visible.primitives, 4u);
    EXPECT_EQ(stats.visible.drawCalls, 2u);
    EXPECT_EQ(stats.shadow.objects, 0u); // no light
    EXPECT_EQ(stats.debug.drawCalls, 0u);
    ExpectValidationClean(*test.device);
}
