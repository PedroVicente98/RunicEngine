// REN-1: a screen (the swapchain of a window) on SDL's offscreen driver, whose Vulkan surface is
// VK_EXT_headless_surface: frames present, the window is resized, the swapchain is rebuilt at the
// new size and presenting goes on, with the validation layer silent.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererTestShaders.hpp"
#include "SceneRenderer.hpp"
#include "Window.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdlib>
#include <memory>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr int kFramesPerSize = 3;

class OffscreenScreen : public ::testing::Test {
  protected:
    std::unique_ptr<Runic::Window::Window> window;
    TestDevice test;
    std::string skipReason;

    void SetUp() override {
        setenv("SDL_VIDEO_DRIVER", "offscreen", 1);
        Runic::Window::WindowSpec spec;
        spec.title = "engine:test_screen";
        spec.width = 320;
        spec.height = 200;
        spec.vulkan = true;
        auto created = Runic::Window::Window::Create(spec);
        if (!created) {
            skipReason = created.GetError().message;
            return;
        }
        window = std::move(created).Value();
        test = MakeTestDevice(window.get());
    }

    void TearDown() override {
        test.device.reset();
        window.reset();
    }
};

void DrawFrame(RenderDevice &device, ScreenId screen, RenderPipelineId pipeline, UniformSetId set,
               BufferId vertices) {
    ASSERT_TRUE(device.PrepareScreen(screen));
    const DrawListId list = device.DrawListBeginForScreen(screen, {0.1f, 0.1f, 0.1f, 1.0f});
    ASSERT_TRUE(list);
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListBindVertexBuffer(list, vertices);
    device.DrawListDraw(list, 3);
    device.DrawListEnd();
    device.SwapBuffers();
}

} // namespace

TEST_F(OffscreenScreen, PresentsAndSurvivesAResize) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    auto created = device.CreateScreen(*window);
    if (!created) {
        if (GpuRequired()) {
            FAIL() << created.GetError().message;
        }
        GTEST_SKIP() << "no headless surface: " << created.GetError().message;
    }
    const ScreenId screen = created.Value();
    ASSERT_TRUE(device.PrepareScreen(screen));
    ScreenInfo info = device.GetScreenInfo(screen);
    EXPECT_EQ(info.size, (Extent{320, 200}));
    ASSERT_EQ(info.format.colors.size(), 1u);
    EXPECT_GE(info.imageCount, 2u);

    const ShaderId shader = device.CreateShader(*kTriangle.Spec());
    RenderPipelineSpec pipelineSpec;
    pipelineSpec.shader = shader;
    pipelineSpec.framebufferFormat = info.format;
    pipelineSpec.vertexLayout = {{{0, DataFormat::R32G32Sfloat, 0, 0, 2 * sizeof(float)}}};
    const RenderPipelineId pipeline = device.CreateRenderPipeline(pipelineSpec);
    ASSERT_TRUE(pipeline);
    const std::array<float, 6> positions{-0.5f, 0.5f, 0.5f, 0.5f, 0.0f, -0.5f};
    const BufferId vertices =
        device.CreateBuffer({sizeof(positions), BufferUsage::Vertex, "engine:test_vertices",
                             std::as_bytes(std::span(positions))});
    const Runic::Math::Vec4 color{1.0f, 0.5f, 0.0f, 1.0f};
    const BufferId tint = device.CreateBuffer(
        {sizeof(color), BufferUsage::Uniform, "engine:test_tint", Bytes(color)});
    const Uniform uniform{0, UniformType::UniformBuffer, tint, {}};
    const UniformSetId set = device.CreateUniformSet({&uniform, 1}, shader, 0);

    // The first PrepareScreen above already acquired this frame's image.
    const DrawListId list = device.DrawListBeginForScreen(screen, {0.1f, 0.1f, 0.1f, 1.0f});
    ASSERT_TRUE(list);
    device.DrawListEnd();
    device.SwapBuffers();
    for (int i = 0; i < kFramesPerSize; ++i) {
        DrawFrame(device, screen, pipeline, set, vertices);
    }

    // SDL_GetWindows hands back an array the caller frees.
    const std::unique_ptr<SDL_Window *, decltype(&SDL_free)> windows(SDL_GetWindows(nullptr),
                                                                     &SDL_free);
    ASSERT_NE(windows, nullptr);
    SDL_Window *const sdlWindow = windows.get()[0];
    ASSERT_TRUE(SDL_SetWindowSize(sdlWindow, 400, 300));
    SDL_SyncWindow(sdlWindow);
    for (int i = 0; i < kFramesPerSize; ++i) {
        DrawFrame(device, screen, pipeline, set, vertices);
    }
    info = device.GetScreenInfo(screen);
    EXPECT_EQ(info.size, (Extent{400, 300}));
    EXPECT_EQ(info.resizes, 1u);
    EXPECT_EQ(info.presents, static_cast<std::uint64_t>(2 * kFramesPerSize + 1));

    device.FreeScreen(screen);
    ExpectValidationClean(device);
}

// REN-4: the scene renderer's target blitted to the screen (Godot's blit_render_targets_to_screen),
// in a list the caller keeps open, then presented; the validation layer stays silent.
TEST_F(OffscreenScreen, ShowsASceneRendererTarget) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    auto created = device.CreateScreen(*window);
    if (!created) {
        if (GpuRequired()) {
            FAIL() << created.GetError().message;
        }
        GTEST_SKIP() << "no headless surface: " << created.GetError().message;
    }
    const ScreenId screen = created.Value();
    auto scene = SceneRenderer::Create(device);
    ASSERT_TRUE(scene) << scene.GetError().message;
    const RenderTargetId target = scene.Value()->CreateRenderTarget({320, 200});
    ASSERT_TRUE(target);
    for (int i = 0; i < kFramesPerSize; ++i) {
        scene.Value()->Render(target, CameraSpec{});
        ASSERT_TRUE(device.PrepareScreen(screen));
        const DrawListId list = device.DrawListBeginForScreen(screen, {0.0f, 0.0f, 0.0f, 1.0f});
        ASSERT_TRUE(list);
        scene.Value()->BlitRenderTargetToScreen(list, screen, target);
        device.DrawListEnd();
        device.SwapBuffers();
    }
    EXPECT_EQ(device.GetScreenInfo(screen).presents, static_cast<std::uint64_t>(kFramesPerSize));
    scene.Value()->Free(target);
    scene.Value().reset();
    device.FreeScreen(screen);
    ExpectValidationClean(device);
}
