// The compositor (Godot's renderer_compositor_rd) and the viewports (renderer_viewport), REN-6's checkpoint 1: the
// frame's clock, the blits to the screen and the boot image, and the viewports' rules (their render targets, the render
// buffers and Godot's scaling fallbacks, motion vectors, the previous camera, the draw order, the update modes, the
// clears, the screens' viewports, the environment's inheritance, the occlusion settings, the scene cull's calls with
// the render info, and the measured times), on the GPU with the validation layer.

#include "Color.hpp"
#include "GpuTestSupport.hpp"
#include "Image.hpp"
#include "OcclusionCullTestAccess.hpp"
#include "RenderDevice.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "Scene/RaycastOcclusionCull.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/RendererCompositorRd.hpp"
#include "Scene/RendererViewport.hpp"
#include "Scene/SceneMath.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/TextureStorage.hpp"
#include "Window.hpp"
#include "WorkerPool.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

// The compositor's and the viewports' private steps the tests reach.
struct RendererCompositorRdTestAccess {
    static float ReferenceMultiplier(RendererCompositorRd &compositor, ColorSpace colorSpace, float referenceLuminance,
                                     float linearLuminanceScale) {
        return compositor.ComputeReferenceMultiplier(colorSpace, referenceLuminance, linearLuminanceScale);
    }
};

struct RendererViewportTestAccess {
    static WindowId ContainingWindow(RendererViewport &viewports, Core::Rid viewport) {
        return viewports.GetContainingWindow(viewports.m_ViewportOwner.GetOrNull(viewport));
    }
    static int OcclusionRaysPerThread(const RendererViewport &viewports) { return viewports.m_OcclusionRaysPerThread; }
};

} // namespace Runic::Renderer::Detail

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

constexpr double kFrameStep = 1.0 / 60.0;
constexpr int kFrames = 3;

// The compositor, the occlusion culling (the raycast module's) and the viewports as the rendering server makes them
// (RenderingServerDefault's _init, with Main's default clear color), the compositor finalized last (_finish).
struct Server {
    explicit Server(RenderDevice &device) : cameraAttributes(device.GetRenderingDevice().GetSpec().renderingMethod) {
        auto created = RendererCompositorRd::Create(device, cameraAttributes);
        if (!created) {
            error = created.GetError().message;
            return;
        }
        compositor = std::move(created).Value();
        if (Core::Result<void> initialized = compositor->Initialize(); !initialized) {
            error = initialized.GetError().message;
            compositor.reset();
            return;
        }
        compositor->GetTextureStorageRd().SetDefaultClearColor(kDefaultClearColorSetting);
        occlusionCull = std::make_unique<RaycastOcclusionCull>(RendererSceneOcclusionCull::Context{
            &compositor->GetTextureStorageRd(), &compositor->GetUtilitiesRd(),
            &device.GetRenderingDevice().GetEngineFramesDrawn(), device.GetRenderingDevice().GetWorkerPool()});
        viewports = std::make_unique<RendererViewport>(*compositor, compositor->GetTextureStorageRd(),
                                                       compositor->GetUtilitiesRd(), compositor->GetSceneRd(),
                                                       device.GetRenderingDevice(), *occlusionCull);
    }

    ~Server() {
        viewports.reset();
        occlusionCull.reset();
        if (compositor) {
            compositor->Finalize();
        }
    }

    Server(const Server &) = delete;
    Server &operator=(const Server &) = delete;

    Core::Rid MakeViewport(int width, int height) {
        const Core::Rid viewport = viewports->ViewportAllocate();
        viewports->ViewportInitialize(viewport);
        viewports->ViewportSetSize(viewport, width, height);
        return viewport;
    }

    RendererViewport::Viewport &Get(Core::Rid viewport) { return *viewports->m_ViewportOwner.GetOrNull(viewport); }

    // The viewport's texture, as the RD texture of its render target.
    TextureId Texture(Core::Rid viewport) {
        return compositor->GetTextureStorageRd().TextureGetRdTexture(viewports->ViewportGetTexture(viewport));
    }

    std::shared_ptr<RenderSceneBuffersRd> Buffers(Core::Rid viewport) {
        return std::static_pointer_cast<RenderSceneBuffersRd>(Get(viewport).renderBuffers);
    }

    void Free(std::initializer_list<Core::Rid> rids) {
        for (const Core::Rid &rid : rids) {
            EXPECT_TRUE(viewports->Free(rid));
        }
    }

    RendererCameraAttributes cameraAttributes;
    std::unique_ptr<RendererCompositorRd> compositor;
    std::unique_ptr<RaycastOcclusionCull> occlusionCull;
    std::unique_ptr<RendererViewport> viewports;
    std::string error;
};

int Channel(const std::vector<std::byte> &pixels, std::size_t channel) { return std::to_integer<int>(pixels[channel]); }

// A window the offscreen video driver makes, and a device that draws to its screen.
class CompositorScreen : public ::testing::Test {
  protected:
    std::unique_ptr<Runic::Window::Window> window;
    TestDevice test;
    std::string skipReason;

    void SetUp() override {
        auto created = MakeOffscreenWindow("engine:test_compositor", 320, 200);
        if (!created) {
            skipReason = created.GetError().message;
            return;
        }
        window = std::move(created).Value();
        test = MakeTestDevice(window.get()); // Create makes the window's screen (kMainWindowId)
    }

    void TearDown() override {
        test.device.reset(); // frees the screen and the surface before the window goes
        window.reset();
    }
};

} // namespace

// Godot's frame counts from 1, one more for each frame begun, and its time is the frames' steps, rolled over each hour
// (rendering/limits/time/time_rollover_secs); the scene renderer is given the same clock.
TEST(RendererCompositorRd, TheFrameCountsFromOneAndItsTimeRollsOverEachHour) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererCompositorRd &compositor = *server.compositor;
        EXPECT_EQ(compositor.GetFrameNumber(), 1u);
        compositor.BeginFrame(0.25);
        EXPECT_EQ(compositor.GetFrameNumber(), 2u);
        EXPECT_DOUBLE_EQ(compositor.GetFrameDeltaTime(), 0.25);
        EXPECT_DOUBLE_EQ(compositor.GetTotalTime(), 0.25);
        compositor.BeginFrame(3599.5);
        EXPECT_DOUBLE_EQ(compositor.GetTotalTime(), 3599.75);
        compositor.BeginFrame(0.5);
        EXPECT_EQ(compositor.GetFrameNumber(), 4u);
        EXPECT_DOUBLE_EQ(compositor.GetFrameDeltaTime(), 0.5);
        EXPECT_DOUBLE_EQ(compositor.GetTotalTime(), 0.25);
        // The storages, the scene renderer and the utilities are the compositor's.
        EXPECT_EQ(compositor.GetScene(), &compositor.GetSceneRd());
        EXPECT_EQ(compositor.GetTextureStorage(), &compositor.GetTextureStorageRd());
        EXPECT_EQ(compositor.GetUtilities(), &compositor.GetUtilitiesRd());
        EXPECT_FALSE(compositor.IsOpengl());
        EXPECT_FALSE(compositor.IsLowEnd());
    }
    ExpectValidationClean(*test.device);
}

// Only a linear (HDR) screen scales the blits by its reference luminance (_compute_reference_multiplier).
TEST(RendererCompositorRd, OnlyALinearScreenScalesTheBlitsByItsReferenceLuminance) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        using Access = RendererCompositorRdTestAccess;
        EXPECT_FLOAT_EQ(Access::ReferenceMultiplier(*server.compositor, ColorSpace::Rec709Linear, 200.0f, 80.0f), 2.5f);
        EXPECT_FLOAT_EQ(Access::ReferenceMultiplier(*server.compositor, ColorSpace::Rec709NonlinearSrgb, 200.0f, 80.0f),
                        1.0f);
    }
    ExpectValidationClean(*test.device);
}

// The boot image's place on the screen for each stretch mode (get_splash_stretched_screen_rect): a 100x50 image on a
// square window of 400, and on a wide one of 800x400.
TEST(RenderingServerTypes, TheSplashRectFollowsTheStretchMode) {
    const Math::Vec2 image(100.0f, 50.0f);
    const auto expectRect = [&](Math::Vec2 window, RSE::SplashStretchMode mode, Math::Vec2 position, Math::Vec2 size) {
        const Math::Rect rect = RenderingServerTypes::GetSplashStretchedScreenRect(image, window, mode);
        EXPECT_FLOAT_EQ(rect.position.x, position.x) << "mode " << mode;
        EXPECT_FLOAT_EQ(rect.position.y, position.y) << "mode " << mode;
        EXPECT_FLOAT_EQ(rect.size.x, size.x) << "mode " << mode;
        EXPECT_FLOAT_EQ(rect.size.y, size.y) << "mode " << mode;
    };
    const Math::Vec2 square(400.0f, 400.0f);
    expectRect(square, RSE::SPLASH_STRETCH_MODE_DISABLED, {150.0f, 175.0f}, {100.0f, 50.0f});
    expectRect(square, RSE::SPLASH_STRETCH_MODE_KEEP, {0.0f, 100.0f}, {400.0f, 200.0f});
    expectRect(square, RSE::SPLASH_STRETCH_MODE_KEEP_WIDTH, {0.0f, 100.0f}, {400.0f, 200.0f});
    expectRect(square, RSE::SPLASH_STRETCH_MODE_KEEP_HEIGHT, {-200.0f, 0.0f}, {800.0f, 400.0f});
    expectRect(square, RSE::SPLASH_STRETCH_MODE_COVER, {-200.0f, 0.0f}, {800.0f, 400.0f});
    expectRect(square, RSE::SPLASH_STRETCH_MODE_IGNORE, {0.0f, 0.0f}, {400.0f, 400.0f});
    const Math::Vec2 wide(800.0f, 400.0f);
    expectRect(wide, RSE::SPLASH_STRETCH_MODE_KEEP, {0.0f, 0.0f}, {800.0f, 400.0f});
    expectRect(wide, RSE::SPLASH_STRETCH_MODE_DISABLED, {350.0f, 175.0f}, {100.0f, 50.0f});
}

// A viewport owns a render target of its size, which its texture shows; its other settings start at Godot's; freeing
// it frees the target (viewport_initialize, viewport_set_size, viewport_get_texture and free).
TEST(RendererViewport, AViewportHasARenderTargetOfItsSize) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid viewport = server.MakeViewport(64, 32);
        const RendererViewport::Viewport &vp = server.Get(viewport);
        EXPECT_EQ(vp.self, viewport);
        EXPECT_EQ(vp.size, Math::IVec2(64, 32));
        EXPECT_EQ(vp.updateMode, RSE::VIEWPORT_UPDATE_WHEN_VISIBLE);
        EXPECT_EQ(vp.clearMode, RSE::VIEWPORT_CLEAR_ALWAYS);
        EXPECT_TRUE(vp.fsrEnabled);             // not a low-end renderer, 3D on
        EXPECT_FALSE(vp.shadowAtlas.IsValid()); // the light storage's shadow atlas comes with checkpoint 3
        EXPECT_FALSE(vp.renderBuffers);         // made when it first draws 3D
        EXPECT_EQ(vp.shadowAtlasSize, 0);       // Godot's constructor's
        EXPECT_TRUE(vp.occlusionBufferDirty);

        const Core::Rid renderTarget = viewports.ViewportGetRenderTarget(viewport);
        EXPECT_EQ(renderTarget, vp.renderTarget);
        EXPECT_EQ(server.compositor->GetTextureStorageRd().RenderTargetGetSize(renderTarget), Math::IVec2(64, 32));
        const TextureFormat format = test.device->TextureGetFormat(server.Texture(viewport));
        EXPECT_EQ(format.width, 64u);
        EXPECT_EQ(format.height, 32u);
        // The occluders' debug texture is the occlusion buffer's: none without the occlusion culling on.
        EXPECT_FALSE(viewports.ViewportGetOccluderDebugTexture(viewport).IsValid());

        EXPECT_TRUE(viewports.Free(viewport));
        EXPECT_FALSE(viewports.Free(viewport));
    }
    ExpectValidationClean(*test.device);
}

// The render buffers' configuration and Godot's fallbacks (_configure_3d_render_buffers): no scaling at a spatial
// scale of 1; the internal size from the scale; FSR 2's jitter phases from the ratio; TAA given up for a temporal
// upscaler, and TAA's own 16 phases; an upscaler given up for downsampling or when none is available; no buffers for an
// empty viewport.
TEST(RendererViewport, RenderBuffersTakeTheScalingGodotFallsBackTo) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid viewport = server.MakeViewport(64, 32);
        RendererViewport::Viewport &vp = server.Get(viewport);
        vp.renderBuffers = server.compositor->GetSceneRd().RenderBuffersCreate(); // what drawing 3D makes
        viewports.ViewportSetSize(viewport, 128, 64);                             // which configures them

        EXPECT_EQ(server.Buffers(viewport)->GetScaling3dMode(), RSE::VIEWPORT_SCALING_3D_MODE_OFF);
        EXPECT_EQ(server.Buffers(viewport)->GetInternalSize(), Math::IVec2(128, 64));
        EXPECT_EQ(vp.internalSize, Math::IVec2(128, 64));
        EXPECT_EQ(vp.jitterPhaseCount, 0u);

        viewports.ViewportSetScaling3dScale(viewport, 0.5f);
        EXPECT_EQ(server.Buffers(viewport)->GetScaling3dMode(), RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR);
        EXPECT_EQ(server.Buffers(viewport)->GetInternalSize(), Math::IVec2(64, 32));
        EXPECT_EQ(server.Buffers(viewport)->GetTargetSize(), Math::IVec2(128, 64));

        // FSR 2 at half: 8 phases times the squared ratio (ffxFsr2GetJitterPhaseCount), and motion vectors.
        viewports.ViewportSetScaling3dMode(viewport, RSE::VIEWPORT_SCALING_3D_MODE_FSR2);
        EXPECT_EQ(server.Buffers(viewport)->GetScaling3dMode(), RSE::VIEWPORT_SCALING_3D_MODE_FSR2);
        EXPECT_EQ(vp.jitterPhaseCount, 32u);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 1);

        // TAA with a temporal upscaler is turned off internally.
        viewports.ViewportSetUseTaa(viewport, true);
        EXPECT_FALSE(server.Buffers(viewport)->GetUseTaa());
        EXPECT_EQ(vp.jitterPhaseCount, 32u);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 1);

        // TAA alone: its 16 phases, at a scale of 1 without scaling.
        viewports.ViewportSetScaling3dMode(viewport, RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR);
        viewports.ViewportSetScaling3dScale(viewport, 1.0f);
        EXPECT_TRUE(server.Buffers(viewport)->GetUseTaa());
        EXPECT_EQ(server.Buffers(viewport)->GetScaling3dMode(), RSE::VIEWPORT_SCALING_3D_MODE_OFF);
        EXPECT_EQ(vp.jitterPhaseCount, 16u);
        viewports.ViewportSetUseTaa(viewport, false);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 0);

        // FSR above 1 would downsample: bilinear.
        viewports.ViewportSetScaling3dMode(viewport, RSE::VIEWPORT_SCALING_3D_MODE_FSR);
        viewports.ViewportSetScaling3dScale(viewport, 1.5f);
        EXPECT_EQ(server.Buffers(viewport)->GetScaling3dMode(), RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR);
        EXPECT_EQ(server.Buffers(viewport)->GetInternalSize(), Math::IVec2(192, 96));

        // FSR where no upscaler is available: bilinear.
        vp.fsrEnabled = false;
        viewports.ViewportSetScaling3dScale(viewport, 0.5f);
        EXPECT_EQ(server.Buffers(viewport)->GetScaling3dMode(), RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR);
        EXPECT_EQ(server.Buffers(viewport)->GetInternalSize(), Math::IVec2(64, 32));

        // The scale is clamped to Godot's useful range.
        viewports.ViewportSetScaling3dScale(viewport, 4.0f);
        EXPECT_FLOAT_EQ(vp.scaling3dScale, 2.0f);

        viewports.ViewportSetSize(viewport, 0, 0);
        EXPECT_FALSE(vp.renderBuffers);
        server.Free({viewport});
    }
    ExpectValidationClean(*test.device);
}

// The count of viewports that need motion vectors, which the mesh storage reads: TAA, a temporal upscaler, the motion
// vectors' debug draw or the forced setting, each viewport counted once, and a freed one no more.
TEST(RendererViewport, ViewportsThatNeedMotionVectorsAreCountedOnce) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid first = server.MakeViewport(16, 16);
        const Core::Rid second = server.MakeViewport(16, 16);
        viewports.ViewportSetUseTaa(first, true);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 1);
        viewports.ViewportSetDebugDraw(second, RSE::VIEWPORT_DEBUG_DRAW_MOTION_VECTORS);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 2);
        viewports.ViewportSetForceMotionVectors(first, true);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 2);
        viewports.ViewportSetUseTaa(first, false);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 2);
        viewports.ViewportSetForceMotionVectors(first, false);
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 1);
        server.Free({second});
        EXPECT_EQ(viewports.GetNumViewportsWithMotionVectors(), 0);
        server.Free({first});
    }
    ExpectValidationClean(*test.device);
}

// A viewport keeps the first camera it is given in a frame, the one the next frame's motion vectors start from
// (viewport_set_prev_camera_data).
TEST(RendererViewport, ThePreviousCameraIsTheFirstOneOfItsFrame) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid viewport = server.MakeViewport(16, 16);
        RendererSceneRender::CameraData first;
        first.mainTransform[3][0] = 1.0f;
        RendererSceneRender::CameraData second;
        second.mainTransform[3][0] = 2.0f;
        viewports.ViewportSetPrevCameraData(viewport, &first);
        viewports.ViewportSetPrevCameraData(viewport, &second);
        EXPECT_FLOAT_EQ(viewports.ViewportGetPrevCameraData(viewport)->mainTransform[3][0], 1.0f);
        server.compositor->BeginFrame(kFrameStep);
        viewports.ViewportSetPrevCameraData(viewport, &second);
        EXPECT_FLOAT_EQ(viewports.ViewportGetPrevCameraData(viewport)->mainTransform[3][0], 2.0f);
        server.Free({viewport});
    }
    ExpectValidationClean(*test.device);
}

// The draw order: children before their parents, siblings in the order they were made active
// (_sort_active_viewports); an inactive viewport leaves it, and one made active twice is there once.
TEST(RendererViewport, ChildrenDrawBeforeTheirParents) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid a = server.MakeViewport(16, 16);
        const Core::Rid b = server.MakeViewport(16, 16);
        const Core::Rid c = server.MakeViewport(16, 16);
        const Core::Rid d = server.MakeViewport(16, 16);
        viewports.ViewportSetParentViewport(b, a);
        viewports.ViewportSetParentViewport(d, b);
        for (const Core::Rid &viewport : {a, b, c, d}) {
            viewports.ViewportSetActive(viewport, true);
        }
        viewports.ViewportSetActive(a, true); // Godot's error: already active
        EXPECT_EQ(viewports.m_ActiveViewports.size(), 4u);

        viewports.DrawViewports(false);
        EXPECT_FALSE(viewports.m_SortedActiveViewportsDirty);
        ASSERT_EQ(viewports.m_SortedActiveViewports.size(), 4u);
        EXPECT_EQ(viewports.m_SortedActiveViewports[0]->self, d);
        EXPECT_EQ(viewports.m_SortedActiveViewports[1]->self, b);
        EXPECT_EQ(viewports.m_SortedActiveViewports[2]->self, a);
        EXPECT_EQ(viewports.m_SortedActiveViewports[3]->self, c);

        viewports.ViewportSetActive(c, false);
        EXPECT_TRUE(viewports.m_SortedActiveViewportsDirty);
        viewports.DrawViewports(false);
        EXPECT_EQ(viewports.m_SortedActiveViewports.size(), 3u);
        server.Free({d, c, b, a});
    }
    ExpectValidationClean(*test.device);
}

// What a pass draws (draw_viewports): a viewport always updated, or updated once (then disabled), one shown on a
// screen, one whose parent the pass draws; not a disabled one, a hidden one, one whose parent is hidden, nor one of a
// pixel.
TEST(RendererViewport, UpdateModesDecideWhatAPassDraws) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid always = server.MakeViewport(16, 16);
        const Core::Rid once = server.MakeViewport(16, 16);
        const Core::Rid disabled = server.MakeViewport(16, 16);
        const Core::Rid hidden = server.MakeViewport(16, 16);
        const Core::Rid onScreen = server.MakeViewport(16, 16);
        const Core::Rid child = server.MakeViewport(16, 16);
        const Core::Rid orphan = server.MakeViewport(16, 16);
        const Core::Rid pixel = server.MakeViewport(1, 1);
        viewports.ViewportSetUpdateMode(always, RSE::VIEWPORT_UPDATE_ALWAYS);
        viewports.ViewportSetUpdateMode(once, RSE::VIEWPORT_UPDATE_ONCE);
        viewports.ViewportSetUpdateMode(disabled, RSE::VIEWPORT_UPDATE_DISABLED);
        viewports.ViewportAttachToScreen(onScreen, Math::Rect{Math::Vec2(0.0f), Math::Vec2(16.0f)});
        viewports.ViewportSetParentViewport(child, always);
        viewports.ViewportSetUpdateMode(child, RSE::VIEWPORT_UPDATE_WHEN_PARENT_VISIBLE);
        viewports.ViewportSetParentViewport(orphan, hidden);
        viewports.ViewportSetUpdateMode(orphan, RSE::VIEWPORT_UPDATE_WHEN_PARENT_VISIBLE);
        viewports.ViewportSetUpdateMode(pixel, RSE::VIEWPORT_UPDATE_ALWAYS);
        const std::initializer_list<Core::Rid> all = {always, once, disabled, hidden, onScreen, child, orphan, pixel};
        for (const Core::Rid &viewport : all) {
            viewports.ViewportSetActive(viewport, true);
        }

        viewports.DrawViewports(false);
        const auto drawn = [&](Core::Rid viewport) {
            return server.Get(viewport).lastPass == viewports.m_DrawViewportsPass;
        };
        EXPECT_TRUE(drawn(always));
        EXPECT_TRUE(drawn(once));
        EXPECT_FALSE(drawn(disabled));
        EXPECT_FALSE(drawn(hidden));
        EXPECT_TRUE(drawn(onScreen));
        EXPECT_TRUE(drawn(child));
        EXPECT_FALSE(drawn(orphan));
        EXPECT_FALSE(drawn(pixel));
        EXPECT_EQ(viewports.ViewportGetUpdateMode(once), RSE::VIEWPORT_UPDATE_DISABLED);

        viewports.DrawViewports(false);
        EXPECT_TRUE(drawn(always));
        EXPECT_FALSE(drawn(once));
        server.Free(all);
    }
    ExpectValidationClean(*test.device);
}

// A drawn viewport with nothing in it is cleared: to the default clear color, to transparent for a transparent
// background, once with VIEWPORT_CLEAR_ONLY_NEXT_FRAME (which then becomes VIEWPORT_CLEAR_NEVER), and never with
// VIEWPORT_CLEAR_NEVER (_draw_viewport). The target is not HDR: the color is written as given.
TEST(RendererViewport, ADrawnViewportIsClearedAsItsClearModeSays) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        TextureStorage &textures = server.compositor->GetTextureStorageRd();
        const Core::Rid viewport = server.MakeViewport(8, 8);
        viewports.ViewportSetActive(viewport, true);
        const auto drawOnce = [&] {
            viewports.ViewportSetUpdateMode(viewport, RSE::VIEWPORT_UPDATE_ONCE);
            viewports.DrawViewports(false);
            return TextureBytes(*test.device, server.Texture(viewport));
        };

        std::vector<std::byte> pixels = drawOnce();
        EXPECT_NEAR(Channel(pixels, 0), 77, 1); // 0.3
        EXPECT_NEAR(Channel(pixels, 1), 77, 1);
        EXPECT_NEAR(Channel(pixels, 2), 77, 1);
        EXPECT_EQ(Channel(pixels, 3), 255);

        viewports.ViewportSetTransparentBackground(viewport, true);
        pixels = drawOnce();
        for (std::size_t channel = 0; channel < 4; channel++) {
            EXPECT_EQ(Channel(pixels, channel), 0) << "channel " << channel;
        }

        viewports.ViewportSetTransparentBackground(viewport, false);
        textures.SetDefaultClearColor({1.0f, 0.0f, 0.0f, 1.0f});
        viewports.ViewportSetClearMode(viewport, RSE::VIEWPORT_CLEAR_ONLY_NEXT_FRAME);
        pixels = drawOnce();
        EXPECT_EQ(Channel(pixels, 0), 255);
        EXPECT_EQ(Channel(pixels, 1), 0);
        EXPECT_EQ(server.Get(viewport).clearMode, RSE::VIEWPORT_CLEAR_NEVER);

        textures.SetDefaultClearColor({0.0f, 0.0f, 1.0f, 1.0f});
        pixels = drawOnce();
        EXPECT_EQ(Channel(pixels, 0), 255);
        EXPECT_EQ(Channel(pixels, 2), 0);
        server.Free({viewport});
    }
    ExpectValidationClean(*test.device);
}

// The screens' viewports (viewport_attach_to_screen, viewport_find_from_screen_attachment, _get_containing_window):
// the one attached to a screen is found from it, its children are in its window, and a detached one is found no more.
TEST(RendererViewport, AScreenFindsTheViewportAttachedToIt) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        using Access = RendererViewportTestAccess;
        const Core::Rid shown = server.MakeViewport(16, 16);
        const Core::Rid child = server.MakeViewport(16, 16);
        const Core::Rid other = server.MakeViewport(16, 16);
        viewports.ViewportSetParentViewport(child, shown);
        EXPECT_FALSE(viewports.ViewportFindFromScreenAttachment().IsValid());

        viewports.ViewportAttachToScreen(shown, Math::Rect{Math::Vec2(0.0f), Math::Vec2(16.0f)});
        EXPECT_EQ(viewports.ViewportFindFromScreenAttachment(), shown);
        EXPECT_EQ(Access::ContainingWindow(viewports, child), kMainWindowId);
        EXPECT_EQ(Access::ContainingWindow(viewports, other), kInvalidWindowId);

        viewports.ViewportAttachToScreen(shown, Math::Rect{}, kInvalidWindowId);
        EXPECT_FALSE(viewports.ViewportFindFromScreenAttachment().IsValid());
        EXPECT_EQ(Access::ContainingWindow(viewports, child), kInvalidWindowId);
        server.Free({child, other, shown});
    }
    ExpectValidationClean(*test.device);
}

// A viewport's environment mode, inherited from its parents (_viewport_is_environment_disabled).
TEST(RendererViewport, AViewportInheritsItsParentsEnvironmentMode) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid root = server.MakeViewport(16, 16);
        const Core::Rid child = server.MakeViewport(16, 16);
        const Core::Rid grandchild = server.MakeViewport(16, 16);
        viewports.ViewportSetParentViewport(child, root);
        viewports.ViewportSetParentViewport(grandchild, child);
        EXPECT_FALSE(viewports.ViewportIsEnvironmentDisabled(&server.Get(grandchild)));
        viewports.ViewportSetEnvironmentMode(root, RSE::VIEWPORT_ENVIRONMENT_DISABLED);
        EXPECT_TRUE(viewports.ViewportIsEnvironmentDisabled(&server.Get(grandchild)));
        viewports.ViewportSetEnvironmentMode(child, RSE::VIEWPORT_ENVIRONMENT_ENABLED);
        EXPECT_FALSE(viewports.ViewportIsEnvironmentDisabled(&server.Get(grandchild)));
        EXPECT_TRUE(viewports.ViewportIsEnvironmentDisabled(&server.Get(root)));
        server.Free({grandchild, child, root});
    }
    ExpectValidationClean(*test.device);
}

// The occlusion settings mark a viewport's occlusion buffer dirty, to be sized when it next draws: turning the culling
// on, a new size, being made active, and a new count of rays per thread for the active ones (not the same count).
TEST(RendererViewport, OcclusionSettingsMarkTheOcclusionBufferDirty) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid viewport = server.MakeViewport(16, 16);
        RendererViewport::Viewport &vp = server.Get(viewport);
        EXPECT_EQ(RendererViewportTestAccess::OcclusionRaysPerThread(viewports), 512);

        vp.occlusionBufferDirty = false;
        viewports.ViewportSetUseOcclusionCulling(viewport, true);
        EXPECT_TRUE(vp.occlusionBufferDirty);
        vp.occlusionBufferDirty = false;
        viewports.ViewportSetSize(viewport, 32, 16);
        EXPECT_TRUE(vp.occlusionBufferDirty);
        vp.occlusionBufferDirty = false;
        viewports.ViewportSetActive(viewport, true);
        EXPECT_TRUE(vp.occlusionBufferDirty);
        vp.occlusionBufferDirty = false;
        viewports.ViewportSetOcclusionRaysPerThread(512);
        EXPECT_FALSE(vp.occlusionBufferDirty);
        viewports.ViewportSetOcclusionRaysPerThread(1024);
        EXPECT_TRUE(vp.occlusionBufferDirty);
        EXPECT_EQ(RendererViewportTestAccess::OcclusionRaysPerThread(viewports), 1024);
        server.Free({viewport});
    }
    ExpectValidationClean(*test.device);
}

// A viewport that culls occlusion has a buffer of the occlusion culling's on its scenario, sized when it next draws
// from its aspect, the rays per thread and the pool's threads (Godot's: between one depth pixel for every 32x32 of its
// pixels and one for every 2x2); the viewport's build quality is the culling's. With the occluders' debug draw, its
// debug texture is the buffer's depths on a log scale of the rays' reach, made once and then updated. Turning the
// culling off or freeing the viewport removes the buffer; a removed buffer's debug texture stays in the texture
// storage, as Godot leaves it (P101).
TEST(RendererViewport, AViewportCullingOcclusionHasAnOcclusionBuffer) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        RaycastOcclusionCull &occlusion = *server.occlusionCull;
        TextureStorage &textures = server.compositor->GetTextureStorageRd();
        Core::RidOwner<int, false> sceneObjects;
        const Core::Rid camera = sceneObjects.MakeRid(0);
        const Core::Rid scenario = sceneObjects.MakeRid(0);
        const Core::Rid instance = sceneObjects.MakeRid(0);
        occlusion.AddScenario(scenario); // the scene cull's scenario_initialize (checkpoint 2, step 3)
        const Core::Rid viewport = server.MakeViewport(64, 32);
        viewports.ViewportSetActive(viewport, true);
        viewports.ViewportSetUpdateMode(viewport, RSE::VIEWPORT_UPDATE_ALWAYS);
        RendererViewport::RenderingMethodCalls calls;
        calls.isCamera = [&](Core::Rid rid) { return rid == camera; };
        calls.isScenario = [&](Core::Rid rid) { return rid == scenario; };
        calls.renderCamera = [](const std::shared_ptr<RenderSceneBuffers> &, Core::Rid, Core::Rid, Core::Rid,
                                Math::Vec2, std::uint32_t, float, Core::Rid, float,
                                RenderingServerTypes::RenderInfo *) {};
        viewports.SetRenderingMethodCalls(calls);
        viewports.ViewportAttachCamera(viewport, camera);
        viewports.ViewportSetScenario(viewport, scenario);

        EXPECT_EQ(occlusion.BufferGetPtr(viewport), nullptr);
        viewports.ViewportSetUseOcclusionCulling(viewport, true);
        auto *buffer = static_cast<RaycastOcclusionCull::RaycastHZBuffer *>(occlusion.BufferGetPtr(viewport));
        ASSERT_NE(buffer, nullptr);
        EXPECT_EQ(buffer->m_ScenarioRid, scenario);
        EXPECT_TRUE(buffer->IsEmpty());

        const Core::WorkerPool *pool = test.device->GetRenderingDevice().GetWorkerPool();
        const int threads = pool != nullptr ? static_cast<int>(pool->WorkerCount()) : 1;
        const auto godotsSize = [&](const Math::IVec2 &size, int raysPerThread) {
            const float aspect = static_cast<float>(size.x) / static_cast<float>(size.y);
            const int pixels = size.x * size.y;
            const int depthPixels = std::clamp(raysPerThread * threads, pixels / (32 * 32), pixels / (2 * 2));
            const float height = std::sqrt(static_cast<float>(depthPixels) / aspect);
            return Math::IVec2(static_cast<int>(height * aspect), static_cast<int>(height));
        };
        viewports.DrawViewports(false);
        EXPECT_FALSE(server.Get(viewport).occlusionBufferDirty);
        EXPECT_EQ(buffer->GetOcclusionBufferSize(), Math::IVec2(32, 16)); // 512 depth pixels at most
        viewports.ViewportSetOcclusionRaysPerThread(1);
        viewports.DrawViewports(false);
        EXPECT_EQ(buffer->GetOcclusionBufferSize(), godotsSize({64, 32}, 1));
        viewports.ViewportSetOcclusionRaysPerThread(512);
        viewports.DrawViewports(false);
        EXPECT_EQ(buffer->GetOcclusionBufferSize(), Math::IVec2(32, 16));

        viewports.ViewportSetOcclusionCullingBuildQuality(RSE::VIEWPORT_OCCLUSION_BUILD_QUALITY_MEDIUM);
        EXPECT_EQ(OcclusionCullTestAccess::BuildQuality(occlusion), RSE::VIEWPORT_OCCLUSION_BUILD_QUALITY_MEDIUM);

        // A wall the rays meet; the scene cull's render_camera updates the buffer (checkpoint 2, step 5).
        const Core::Rid occluder = occlusion.OccluderAllocate();
        occlusion.OccluderInitialize(occluder);
        occlusion.OccluderSetMesh(occluder,
                                  {{-100.0f, -100.0f, -10.0f},
                                   {100.0f, -100.0f, -10.0f},
                                   {100.0f, 100.0f, -10.0f},
                                   {-100.0f, 100.0f, -10.0f}},
                                  {0, 1, 2, 0, 2, 3});
        const Math::Mat4 cameraAtRest(1.0f);
        const Math::Mat4 projection = Perspective(90.0f, 2.0f, 0.05f, 100.0f);
        const auto placeWall = [&](float push) {
            Math::Mat4 transform(1.0f);
            transform[3][2] = -push;
            occlusion.ScenarioSetInstance(scenario, instance, occluder, transform, true);
            occlusion.BufferUpdate(viewport, cameraAtRest, projection, false); // builds
            OcclusionCullTestAccess::FinishCommit(occlusion, scenario);
            occlusion.BufferUpdate(viewport, cameraAtRest, projection, false); // casts
        };
        const auto expectDebugTexture = [&](Core::Rid texture) {
            const Core::Image image = textures.Texture2dGet(texture);
            ASSERT_EQ(image.Width(), 32u);
            ASSERT_EQ(image.Height(), 16u);
            EXPECT_EQ(image.Format(), Core::ImageFormat::L8);
            const float *depths = OcclusionCullTestAccess::Mip(*buffer, 0);
            const double reach = ZFar(projection) * 1.05f;
            for (std::size_t i = 0; i < 32 * 16; i++) {
                const auto expected =
                    static_cast<std::uint8_t>(std::min(std::log(1.0 + depths[i]) / std::log(1.0 + reach), 1.0) * 255);
                EXPECT_EQ(image.Pixels()[i], expected) << "pixel " << i;
            }
        };

        placeWall(0.0f);
        EXPECT_FALSE(viewports.ViewportGetOccluderDebugTexture(viewport).IsValid()); // not drawing the occluders
        viewports.ViewportSetDebugDraw(viewport, RSE::VIEWPORT_DEBUG_DRAW_OCCLUDERS);
        const Core::Rid debugTexture = viewports.ViewportGetOccluderDebugTexture(viewport);
        ASSERT_TRUE(debugTexture.IsValid());
        constexpr std::size_t kMiddle = 8 * 32 + 16; // the pixel at (16, 8): its ray is 0.06 off the axis each way
        EXPECT_NEAR(OcclusionCullTestAccess::Mip(*buffer, 0)[kMiddle], 10.0f, 0.1f);
        expectDebugTexture(debugTexture);
        placeWall(10.0f);
        EXPECT_NEAR(OcclusionCullTestAccess::Mip(*buffer, 0)[kMiddle], 20.0f, 0.2f);
        EXPECT_EQ(viewports.ViewportGetOccluderDebugTexture(viewport), debugTexture);
        expectDebugTexture(debugTexture);

        viewports.ViewportSetUseOcclusionCulling(viewport, false);
        EXPECT_EQ(occlusion.BufferGetPtr(viewport), nullptr);
        EXPECT_FALSE(viewports.ViewportGetOccluderDebugTexture(viewport).IsValid());
        EXPECT_TRUE(textures.OwnsTexture(debugTexture)); // P101: left behind
        EXPECT_TRUE(server.compositor->GetUtilitiesRd().Free(debugTexture));

        const Core::Rid other = server.MakeViewport(16, 16);
        viewports.ViewportSetUseOcclusionCulling(other, true);
        EXPECT_NE(occlusion.BufferGetPtr(other), nullptr);
        server.Free({other});
        EXPECT_EQ(occlusion.BufferGetPtr(other), nullptr);

        occlusion.FreeOccluder(occluder);
        occlusion.RemoveScenario(scenario);
        server.Free({viewport});
        sceneObjects.Free(camera);
        sceneObjects.Free(scenario);
        sceneObjects.Free(instance);
    }
    ExpectValidationClean(*test.device);
}

// The scene cull's calls a viewport makes (D136): a camera and a scenario the calls know are drawn with the viewport's
// render buffers (made at its first 3D draw), its internal size, jitter phases, mesh LOD threshold per pixel of width,
// no shadow atlas and the SDR output range; what the camera drew is the viewport's render info and the pass's totals.
// With 3D disabled, nothing is drawn and the render info is cleared.
TEST(RendererViewport, AViewportDrawsItsCameraThroughTheSceneCullsCalls) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        Core::RidOwner<int, false> sceneObjects;
        const Core::Rid camera = sceneObjects.MakeRid(0);
        const Core::Rid scenario = sceneObjects.MakeRid(0);
        const Core::Rid viewport = server.MakeViewport(16, 8);
        viewports.ViewportSetActive(viewport, true);
        viewports.ViewportSetUpdateMode(viewport, RSE::VIEWPORT_UPDATE_ALWAYS);

        struct Seen {
            int calls = 0;
            bool renderBuffers = false;
            Core::Rid camera, scenario, viewport, shadowAtlas;
            Math::Vec2 size{0.0f};
            std::uint32_t jitterPhaseCount = 0;
            float meshLodThreshold = 0.0f;
            float windowOutputMaxValue = 0.0f;
        } seen;
        RendererViewport::RenderingMethodCalls calls;
        calls.isCamera = [&](Core::Rid rid) { return rid == camera; };
        calls.isScenario = [&](Core::Rid rid) { return rid == scenario; };
        calls.renderCamera = [&](const std::shared_ptr<RenderSceneBuffers> &renderBuffers, Core::Rid cameraRid,
                                 Core::Rid scenarioRid, Core::Rid viewportRid, Math::Vec2 size,
                                 std::uint32_t jitterPhaseCount, float meshLodThreshold, Core::Rid shadowAtlas,
                                 float windowOutputMaxValue, RenderingServerTypes::RenderInfo *renderInfo) {
            seen = {seen.calls + 1,
                    renderBuffers != nullptr,
                    cameraRid,
                    scenarioRid,
                    viewportRid,
                    shadowAtlas,
                    size,
                    jitterPhaseCount,
                    meshLodThreshold,
                    windowOutputMaxValue};
            renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME] = 3;
            renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME] = 2;
            renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] =
                36;
            renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME] = 4;
        };
        viewports.SetRenderingMethodCalls(calls);
        viewports.ViewportAttachCamera(viewport, camera);
        viewports.ViewportSetScenario(viewport, scenario);

        viewports.DrawViewports(false);
        EXPECT_EQ(seen.calls, 1);
        EXPECT_TRUE(seen.renderBuffers);
        EXPECT_EQ(seen.camera, camera);
        EXPECT_EQ(seen.scenario, scenario);
        EXPECT_EQ(seen.viewport, viewport);
        EXPECT_FALSE(seen.shadowAtlas.IsValid());
        EXPECT_EQ(seen.size, Math::Vec2(16.0f, 8.0f));
        EXPECT_EQ(seen.jitterPhaseCount, 0u);
        EXPECT_FLOAT_EQ(seen.meshLodThreshold, 1.0f / 16.0f);
        EXPECT_FLOAT_EQ(seen.windowOutputMaxValue, 1.0f);
        EXPECT_EQ(viewports.ViewportGetRenderInfo(viewport, RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE,
                                                  RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME),
                  3);
        EXPECT_EQ(viewports.GetTotalObjectsDrawn(), 5);
        EXPECT_EQ(viewports.GetTotalPrimitivesDrawn(), 36);
        EXPECT_EQ(viewports.GetTotalDrawCallsUsed(), 4);
        // A viewport not known has none.
        EXPECT_EQ(viewports.ViewportGetRenderInfo(Core::Rid(), RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE,
                                                  RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME),
                  0);

        viewports.ViewportSetDisable3d(viewport, true);
        viewports.DrawViewports(false);
        EXPECT_EQ(seen.calls, 1);
        EXPECT_EQ(viewports.ViewportGetRenderInfo(viewport, RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE,
                                                  RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME),
                  0);
        EXPECT_EQ(viewports.GetTotalObjectsDrawn(), 0);
        server.Free({viewport});
        sceneObjects.Free(camera);
        sceneObjects.Free(scenario);
    }
    ExpectValidationClean(*test.device);
}

// A measured viewport leaves Godot's timestamps around its draw (vp_begin_ and vp_end_ with its id); handed back the
// frame's timestamps, it gives its times in milliseconds, from the CPU's microseconds and the GPU's nanoseconds; each
// pass starts a new map.
TEST(RendererViewport, AMeasuredViewportTimesItsDraw) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        RendererViewport &viewports = *server.viewports;
        const Core::Rid viewport = server.MakeViewport(8, 8);
        viewports.ViewportSetActive(viewport, true);
        viewports.ViewportSetUpdateMode(viewport, RSE::VIEWPORT_UPDATE_ALWAYS);
        viewports.ViewportSetMeasureRenderTime(viewport, true);

        viewports.DrawViewports(false);
        const std::string begin = "vp_begin_" + std::to_string(viewport.GetId());
        const std::string end = "vp_end_" + std::to_string(viewport.GetId());
        ASSERT_EQ(viewports.m_TimestampVpMap.size(), 2u);
        EXPECT_EQ(viewports.m_TimestampVpMap.at(begin), viewport);
        EXPECT_EQ(viewports.m_TimestampVpMap.at(end), viewport);
        viewports.HandleTimestamp(begin, 1000, 2000000);
        viewports.HandleTimestamp(end, 4000, 7500000);
        viewports.HandleTimestamp("engine:test_other", 0, 0); // not a viewport's
        EXPECT_FLOAT_EQ(viewports.ViewportGetMeasuredRenderTimeCpu(viewport), 3.0f);
        EXPECT_FLOAT_EQ(viewports.ViewportGetMeasuredRenderTimeGpu(viewport), 5.5f);

        viewports.ViewportSetMeasureRenderTime(viewport, false);
        viewports.DrawViewports(false);
        EXPECT_TRUE(viewports.m_TimestampVpMap.empty());
        server.Free({viewport});
    }
    ExpectValidationClean(*test.device);
}

// A viewport attached to the screen is blitted to it when the pass swaps (draw_viewports'
// blit_render_targets_to_screen, which opens the screen's list itself), and each frame begins and ends on the
// compositor.
TEST_F(CompositorScreen, AViewportOnTheScreenIsBlittedWhenThePassSwaps) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    {
        Server server(device);
        ASSERT_TRUE(server.compositor) << server.error;
        const Core::Rid viewport = server.MakeViewport(320, 200);
        server.viewports->ViewportSetActive(viewport, true);
        server.viewports->ViewportAttachToScreen(viewport, Math::Rect{Math::Vec2(0.0f), Math::Vec2(320.0f, 200.0f)});
        const std::uint64_t framesBefore = device.GetFramesDrawn();
        for (int i = 0; i < kFrames; ++i) {
            server.compositor->BeginFrame(kFrameStep);
            server.viewports->DrawViewports(true);
            server.compositor->EndFrame(kPresentScreens);
        }
        // Godot makes the swap chain's images on the first ScreenPrepareForDrawing, a resize that flushes and begins a
        // frame of its own.
        EXPECT_EQ(device.GetFramesDrawn() - framesBefore, static_cast<std::uint64_t>(kFrames + 1));
        server.Free({viewport});
    }
    ExpectValidationClean(device);
}

// The boot image: blitted with its stretch onto the screen cleared to its color, then presented
// (set_boot_image_with_stretch), its texture and sampler freed; an empty image shows nothing.
TEST_F(CompositorScreen, TheBootImageIsPresentedOnTheScreen) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    {
        Server server(device);
        ASSERT_TRUE(server.compositor) << server.error;
        const Core::Image image = Core::Image::Create(32, 16, false, Core::ImageFormat::Rgba8).Value();
        const std::uint64_t framesBefore = device.GetFramesDrawn();
        server.compositor->SetBootImageWithStretch(image, Color(0.25f, 0.5f, 0.75f), RSE::SPLASH_STRETCH_MODE_KEEP,
                                                   true);
        // The swap chain's first frame, then the boot image's.
        EXPECT_EQ(device.GetFramesDrawn() - framesBefore, 2u);
        server.compositor->SetBootImageWithStretch(Core::Image(), Color(), RSE::SPLASH_STRETCH_MODE_KEEP, true);
        EXPECT_EQ(device.GetFramesDrawn() - framesBefore, 2u);
    }
    ExpectValidationClean(device);
}
