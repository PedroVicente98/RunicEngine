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
#include <optional>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr int kFramesPerSize = 3;
constexpr ClearColor kGrey{0.1f, 0.1f, 0.1f, 1.0f};

class OffscreenScreen : public ::testing::Test {
  protected:
    std::unique_ptr<Runic::Window::Window> window;
    TestDevice test;
    std::string skipReason;

    void SetUp() override {
        auto created = MakeOffscreenWindow("engine:test_screen", 320, 200);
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

void DrawFrame(RenderDevice &device, RenderPipelineId pipeline, UniformSetId set, VertexArrayId vertices) {
    ASSERT_TRUE(device.ScreenPrepareForDrawing(kMainWindowId));
    const DrawListId list = device.DrawListBeginForScreen(kMainWindowId, kGrey);
    ASSERT_NE(list, kInvalidId);
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListBindVertexArray(list, vertices);
    device.DrawListDraw(list, kNoIndices);
    device.DrawListEnd();
    device.SwapBuffers(kPresentScreens);
}

} // namespace

TEST_F(OffscreenScreen, PresentsAndSurvivesAResize) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    ASSERT_TRUE(device.ScreenPrepareForDrawing(kMainWindowId));
    EXPECT_EQ(device.ScreenGetWidth(kMainWindowId), 320);
    EXPECT_EQ(device.ScreenGetHeight(kMainWindowId), 200);
    const FramebufferFormatId format = device.ScreenGetFramebufferFormat(kMainWindowId);
    ASSERT_NE(format, kInvalidFormatId);
    EXPECT_EQ(device.FramebufferFormatGetTextureSamples(format), TextureSamples::Samples1);

    const std::optional<BakedShaderSource> source = kTriangle.Source();
    ASSERT_TRUE(source.has_value());
    const ShaderId shader = device.ShaderCreateFromSpirv(source->stages, source->name);
    ASSERT_TRUE(shader);
    VertexAttribute position;
    position.location = 0;
    position.format = DataFormat::R32G32Sfloat;
    position.stride = 2 * sizeof(float);
    const VertexFormatId vertexFormat = device.VertexFormatCreate({position});
    ASSERT_NE(vertexFormat, kInvalidFormatId);
    const RenderPipelineId pipeline = device.RenderPipelineCreate(
        shader, format, vertexFormat, PrimitiveTopology::Triangles, PipelineRasterizationState(),
        PipelineMultisampleState(), PipelineDepthStencilState(), PipelineColorBlendState::CreateDisabled());
    ASSERT_TRUE(pipeline);
    const std::array<float, 6> positions{-0.5f, 0.5f, 0.5f, 0.5f, 0.0f, -0.5f};
    const BufferId vertices = device.VertexBufferCreate(sizeof(positions), BytesOf(positions));
    ASSERT_TRUE(vertices);
    const VertexArrayId vertexArray = device.VertexArrayCreate(3, vertexFormat, {vertices});
    ASSERT_TRUE(vertexArray);
    const Runic::Math::Vec4 color{1.0f, 0.5f, 0.0f, 1.0f};
    const BufferId tint = device.UniformBufferCreate(sizeof(color), Bytes(color));
    Uniform uniform;
    uniform.binding = 0;
    uniform.uniformType = UniformType::UniformBuffer;
    uniform.AppendId(tint);
    const UniformSetId set = device.UniformSetCreate(SpanOfOne(uniform), shader, 0);
    ASSERT_TRUE(set);

    // The first ScreenPrepareForDrawing above already acquired this frame's image.
    const std::uint64_t framesBefore = device.GetFramesDrawn();
    const DrawListId list = device.DrawListBeginForScreen(kMainWindowId, kGrey);
    ASSERT_NE(list, kInvalidId);
    device.DrawListEnd();
    device.SwapBuffers(kPresentScreens);
    for (int i = 0; i < kFramesPerSize; ++i) {
        DrawFrame(device, pipeline, set, vertexArray);
    }

    // SDL_GetWindows hands back an array the caller frees.
    const std::unique_ptr<SDL_Window *, decltype(&SDL_free)> windows(SDL_GetWindows(nullptr), &SDL_free);
    ASSERT_NE(windows, nullptr);
    SDL_Window *const sdlWindow = windows.get()[0];
    ASSERT_TRUE(SDL_SetWindowSize(sdlWindow, 400, 300));
    SDL_SyncWindow(sdlWindow);
    // ScreenPrepareForDrawing reads the new size (Godot's DisplayServer tells the context) and the swapchain is
    // made again: drawing the whole 400 x 300 screen into the old 320 x 200 images would upset the validation layer.
    for (int i = 0; i < kFramesPerSize; ++i) {
        DrawFrame(device, pipeline, set, vertexArray);
    }
    EXPECT_EQ(device.ScreenGetWidth(kMainWindowId), 400);
    EXPECT_EQ(device.ScreenGetHeight(kMainWindowId), 300);
    // Godot counts every frame it begins: the swaps, and the frame a swap chain resize flushes and begins.
    EXPECT_EQ(device.GetFramesDrawn() - framesBefore, static_cast<std::uint64_t>(2 * kFramesPerSize + 1 + 1));

    device.FreeRid(vertexArray); // dependents before what they use
    device.FreeRid(vertices);
    device.FreeRid(set);
    device.FreeRid(tint);
    device.FreeRid(pipeline);
    device.FreeRid(shader);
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
    auto scene = SceneRenderer::Create(device);
    ASSERT_TRUE(scene) << scene.GetError().message;
    const RenderTargetId target = scene.Value()->CreateRenderTarget({320, 200});
    ASSERT_TRUE(target);
    const std::uint64_t framesBefore = device.GetFramesDrawn();
    for (int i = 0; i < kFramesPerSize; ++i) {
        scene.Value()->Render(target, CameraSpec{});
        ASSERT_TRUE(device.ScreenPrepareForDrawing(kMainWindowId));
        const DrawListId list = device.DrawListBeginForScreen(kMainWindowId, {0.0f, 0.0f, 0.0f, 1.0f});
        ASSERT_NE(list, kInvalidId);
        scene.Value()->BlitRenderTargetToScreen(list, kMainWindowId, target);
        device.DrawListEnd();
        device.SwapBuffers(kPresentScreens);
    }
    // Godot makes the swap chain's images on the first ScreenPrepareForDrawing, a resize that flushes and begins a
    // frame of its own.
    EXPECT_EQ(device.GetFramesDrawn() - framesBefore, static_cast<std::uint64_t>(kFramesPerSize + 1));
    scene.Value()->Free(target);
    scene.Value().reset();
    ExpectValidationClean(device);
}

// The scene renderer's frame as RunicClient draws it (Godot's _draw): begun on the compositor's clock, the target drawn
// and blitted into the screen's list, then ended on the compositor, which presents.
TEST_F(OffscreenScreen, TheSceneRenderersFrameBeginsAndEndsOnTheCompositor) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    auto scene = SceneRenderer::Create(device);
    ASSERT_TRUE(scene) << scene.GetError().message;
    const RenderTargetId target = scene.Value()->CreateRenderTarget({320, 200});
    ASSERT_TRUE(target);
    const std::uint64_t framesBefore = device.GetFramesDrawn();
    for (int i = 0; i < kFramesPerSize; ++i) {
        scene.Value()->BeginFrame(1.0 / 60.0);
        scene.Value()->Render(target, CameraSpec{});
        ASSERT_TRUE(device.ScreenPrepareForDrawing(kMainWindowId));
        const DrawListId list = device.DrawListBeginForScreen(kMainWindowId, {0.0f, 0.0f, 0.0f, 1.0f});
        ASSERT_NE(list, kInvalidId);
        scene.Value()->BlitRenderTargetToScreen(list, kMainWindowId, target);
        device.DrawListEnd();
        scene.Value()->EndFrame(kPresentScreens);
    }
    EXPECT_EQ(device.GetFramesDrawn() - framesBefore, static_cast<std::uint64_t>(kFramesPerSize + 1));
    scene.Value()->Free(target);
    scene.Value().reset();
    ExpectValidationClean(device);
}
