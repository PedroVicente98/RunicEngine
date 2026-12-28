// DEV-1's acceptance tests: the overlay calls OnDevUI on every layer while it is shown, its keys show and hide it,
// toggle the Shapes debug layer and cycle the view mode, it keeps the mouse over its own window, and it draws on a
// screen (SDL's offscreen driver) with the validation layer silent. DEV-4's: the trace window shows a frame's zones
// per thread. Without a Vulkan device the GPU tests skip,
// unless RUNIC_TEST_REQUIRE_GPU is set.

#include "CommandLine.hpp"
#include "CpuTimeline.hpp"
#include "DevOverlayLayer.hpp"
#include "Overlay/TraceLayout.hpp"
#include "Window.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace Runic;
using namespace Runic::DevOverlay;
using Application::AppEvent;
using Application::FrameTime;
using Application::Layer;
using Application::LayerContext;

namespace {

// A layer that counts its OnDevUI calls.
class DevUiLayer final : public Layer {
  public:
    DevUiLayer() : Layer("engine:test_devui") {}
    void OnDevUI() override { calls++; }
    int calls = 0;
};

// A context whose stack is a list of layers (no host).
class ListContext final : public LayerContext {
  public:
    std::vector<Layer *> layers;

    const Application::CommandLine &Command() const override { return m_Command; }
    std::uint64_t FramesRun() const override { return 0; }
    void PostEvent(const AppEvent &) override {}
    void RequestStop(int) override {}
    Core::Result<void> PostToMainThread(Core::Task) override { return {}; }
    void PushLayer(std::unique_ptr<Layer>) override {}
    void PushOverlay(std::unique_ptr<Layer>) override {}
    void PopLayer(const Layer &) override {}
    void ReplaceLayer(const Layer &, std::unique_ptr<Layer>) override {}
    void ForEachLayer(const std::function<void(Layer &)> &visit) override {
        for (Layer *layer : layers) {
            visit(*layer);
        }
    }

  private:
    Application::CommandLine m_Command;
};

AppEvent Key(std::uint32_t scancode, bool pressed) {
    Application::KeyEvent key;
    key.scancode = scancode;
    key.pressed = pressed;
    return AppEvent{key};
}

AppEvent MouseAt(float x, float y) { return AppEvent{Application::MouseMoveEvent{x, y, 0.0f, 0.0f}}; }

AppEvent Click(float x, float y) {
    Application::MouseButtonEvent button;
    button.pressed = true;
    button.x = x;
    button.y = y;
    return AppEvent{button};
}

bool Handled(DevOverlayLayer &overlay, AppEvent event) {
    overlay.OnEvent(event);
    return event.handled;
}

bool EnvironmentFlag(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && std::strcmp(value, "") != 0 && std::strcmp(value, "0") != 0;
}

} // namespace

TEST(DevOverlay, CallsOnDevUIOnEveryLayerWhileShown) {
    DevUiLayer bottom;
    DevUiLayer top;
    DevOverlayLayer overlay(DevOverlaySpec{});
    ListContext context;
    context.layers = {&bottom, &top, &overlay};
    ASSERT_TRUE(overlay.OnAttach(context));

    overlay.OnUpdate(FrameTime{});
    EXPECT_EQ(bottom.calls, 1);
    EXPECT_EQ(top.calls, 1);
    EXPECT_EQ(overlay.LastFrame().devUiLayers, 3u); // the overlay's own OnDevUI does nothing

    overlay.SetVisible(false);
    overlay.OnUpdate(FrameTime{});
    EXPECT_EQ(bottom.calls, 1);
    EXPECT_EQ(overlay.LastFrame().devUiLayers, 0u);
    overlay.OnDetach();
}

// DEV-4's Done when: a frame's zones per thread show in the trace window.
TEST(DevOverlayTrace, TheWindowShowsAFramesZonesPerThread) {
    Core::CpuTimeline timeline;
    const Core::CpuTimeline::ThreadScope main(timeline, "main");
    DevOverlaySpec spec;
    spec.timeline = &timeline;
    DevOverlayLayer overlay(spec);
    ListContext context;
    context.layers = {&overlay};
    ASSERT_TRUE(overlay.OnAttach(context));
    {
        RUNIC_ZONE("Test.Frame");
        {
            RUNIC_ZONE("Test.Update");
        }
        std::thread worker([&timeline] {
            const Core::CpuTimeline::ThreadScope scope(timeline, "worker 1");
            RUNIC_ZONE("Test.Job");
        });
        worker.join();
    }

    overlay.OnUpdate(FrameTime{}); // ends the timeline's frame and draws it
    EXPECT_EQ(overlay.LastFrame().traceThreads, 2u);
    EXPECT_EQ(overlay.LastFrame().traceZones, 3u);
    EXPECT_EQ(timeline.LatestFrame().index, 1u);

    // A frame later the window still shows the same frame: it changes twice a second, so it can be read.
    overlay.OnUpdate(FrameTime{});
    EXPECT_EQ(overlay.LastFrame().traceThreads, 2u);
    EXPECT_EQ(overlay.LastFrame().traceZones, 3u);

    FrameTime later;
    later.delta = std::chrono::seconds(1);
    overlay.OnUpdate(later); // the worker left; the main thread recorded nothing this frame
    EXPECT_EQ(overlay.LastFrame().traceThreads, 1u);
    EXPECT_EQ(overlay.LastFrame().traceZones, 0u);
    overlay.OnDetach();
}

TEST(DevOverlayTrace, NoTimelineNoWindow) {
    DevOverlayLayer overlay(DevOverlaySpec{});
    ListContext context;
    context.layers = {&overlay};
    ASSERT_TRUE(overlay.OnAttach(context));
    overlay.OnUpdate(FrameTime{});
    EXPECT_EQ(overlay.LastFrame().traceThreads, 0u);
    overlay.OnDetach();
}

TEST(DevOverlayTrace, LaysOutZonesAcrossTheFramesWidth) {
    using std::chrono::milliseconds;
    Core::CpuFrame frame;
    frame.index = 7;
    frame.length = milliseconds(10);
    Core::CpuThreadZones main;
    main.thread = "main";
    main.zones = {
        {"Test.Inner", milliseconds(1), milliseconds(2), 1},
        {"Test.Outer", milliseconds(0), milliseconds(5), 0},
        {"Test.Instant", milliseconds(9), milliseconds(9), 0},
        {"Test.Earlier", milliseconds(-3), milliseconds(1), 0}, // began in the frame before
    };
    main.dropped = 2;
    Core::CpuThreadZones idle;
    idle.thread = "worker 1";
    frame.threads = {main, idle};

    const std::vector<Detail::TraceRow> rows = Detail::LayOutTrace(frame, 200.0f);

    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].thread, "main");
    EXPECT_EQ(rows[0].lines, 2u);
    EXPECT_EQ(rows[0].dropped, 2u);
    ASSERT_EQ(rows[0].bars.size(), 4u);
    EXPECT_FLOAT_EQ(rows[0].bars[0].x0, 20.0f);
    EXPECT_FLOAT_EQ(rows[0].bars[0].x1, 40.0f);
    EXPECT_EQ(rows[0].bars[0].depth, 1u);
    EXPECT_DOUBLE_EQ(rows[0].bars[0].milliseconds, 1.0);
    EXPECT_FLOAT_EQ(rows[0].bars[1].x0, 0.0f);
    EXPECT_FLOAT_EQ(rows[0].bars[1].x1, 100.0f);
    EXPECT_EQ(rows[0].bars[1].name, "Test.Outer");
    EXPECT_FLOAT_EQ(rows[0].bars[2].x0, 180.0f); // a zone shorter than a pixel still shows
    EXPECT_FLOAT_EQ(rows[0].bars[2].x1, 180.0f + Detail::kMinimumBarWidth);
    EXPECT_FLOAT_EQ(rows[0].bars[3].x0, 0.0f); // clamped to the frame
    EXPECT_FLOAT_EQ(rows[0].bars[3].x1, 20.0f);
    EXPECT_EQ(rows[1].thread, "worker 1");
    EXPECT_EQ(rows[1].lines, 0u);
    EXPECT_TRUE(rows[1].bars.empty());

    Core::CpuFrame empty; // before the first EndFrame
    EXPECT_TRUE(Detail::LayOutTrace(empty, 200.0f).empty());
}

TEST(DevOverlayTrace, ItSpansTheFramesWorkWithARulerAndAZoneTable) {
    using std::chrono::microseconds;
    using std::chrono::milliseconds;
    // A frame that works for a millisecond, waits for the display, then runs a short zone at its end.
    Core::CpuFrame frame;
    frame.length = milliseconds(16);
    Core::CpuThreadZones main;
    main.thread = "main";
    main.zones = {
        {"Test.Update", microseconds(100), microseconds(300), 1},
        {"Test.Frame", microseconds(-200), microseconds(1000), 0},
        {"Test.Late", microseconds(15800), microseconds(15900), 0},
    };
    Core::CpuThreadZones worker;
    worker.thread = "worker 1";
    worker.zones = {{"Test.Job", microseconds(400), microseconds(1200), 0}};
    frame.threads = {main, worker};

    const Detail::TraceSpan work = Detail::WorkSpan(frame);
    EXPECT_EQ(work.begin, Core::Duration{});
    EXPECT_EQ(work.end, std::chrono::duration_cast<Core::Duration>(microseconds(1200)));

    const std::vector<Detail::TraceRow> rows = Detail::LayOutTrace(frame, 120.0f, work);
    ASSERT_EQ(rows.size(), 2u);
    ASSERT_EQ(rows[0].bars.size(), 2u); // Test.Late is outside the span: no bar
    EXPECT_FLOAT_EQ(rows[0].bars[0].x0, 10.0f);
    EXPECT_FLOAT_EQ(rows[0].bars[1].x1, 100.0f);
    EXPECT_FLOAT_EQ(rows[1].bars[0].x1, 120.0f);

    const std::vector<Detail::RulerTick> ticks = Detail::RulerTicks(work, 120.0f, 40.0f); // 0.4 ms at least
    ASSERT_EQ(ticks.size(), 3u);                                                          // a 0.5 ms step
    EXPECT_DOUBLE_EQ(ticks[1].milliseconds, 0.5);
    EXPECT_FLOAT_EQ(ticks[1].x, 50.0f);

    const std::vector<Detail::TraceEntry> zones = Detail::ListZones(frame);
    ASSERT_EQ(zones.size(), 4u);
    EXPECT_EQ(zones[0].name, "Test.Frame"); // by start, outer first; then the next thread
    EXPECT_EQ(zones[1].name, "Test.Update");
    EXPECT_EQ(zones[2].name, "Test.Late");
    EXPECT_EQ(zones[3].thread, "worker 1");
    EXPECT_DOUBLE_EQ(zones[1].milliseconds, 0.2);

    Core::CpuFrame idle;
    idle.length = milliseconds(16);
    EXPECT_EQ(Detail::WorkSpan(idle).end, idle.length); // no zone: the whole frame
}

TEST(DevOverlay, TheToggleKeyShowsAndHidesIt) {
    DevOverlayLayer overlay(DevOverlaySpec{});
    ListContext context;
    ASSERT_TRUE(overlay.OnAttach(context));
    EXPECT_TRUE(overlay.IsVisible());
    EXPECT_TRUE(Handled(overlay, Key(kScancodeF1, true)));
    EXPECT_FALSE(overlay.IsVisible());
    EXPECT_FALSE(Handled(overlay, Key(kScancodeF1, false))); // the release changes nothing
    EXPECT_FALSE(overlay.IsVisible());
    EXPECT_TRUE(Handled(overlay, Key(kScancodeF1, true)));
    EXPECT_TRUE(overlay.IsVisible());
    overlay.OnDetach();
}

TEST(DevOverlay, KeepsTheMouseOverItsWindowOnly) {
    DevOverlayLayer overlay(DevOverlaySpec{});
    ListContext context;
    ASSERT_TRUE(overlay.OnAttach(context));
    // The page appears at the top left; ImGui sizes a new window in its first frame and shows it in the next.
    overlay.OnUpdate(FrameTime{});
    overlay.OnUpdate(FrameTime{});

    EXPECT_FALSE(Handled(overlay, MouseAt(40.0f, 40.0f))); // ImGui decides at the next frame
    overlay.OnUpdate(FrameTime{});
    EXPECT_TRUE(Handled(overlay, Click(40.0f, 40.0f)));
    Application::MouseButtonEvent release;
    release.x = 40.0f;
    release.y = 40.0f;
    EXPECT_TRUE(Handled(overlay, AppEvent{release}));
    overlay.OnUpdate(FrameTime{});

    // ImGui trickles its input queue: the release above and this move land in frames of their own.
    Handled(overlay, MouseAt(1000.0f, 600.0f));
    overlay.OnUpdate(FrameTime{});
    overlay.OnUpdate(FrameTime{});
    EXPECT_FALSE(Handled(overlay, Click(1000.0f, 600.0f)));

    overlay.SetVisible(false); // hidden, it takes nothing
    overlay.OnUpdate(FrameTime{});
    EXPECT_FALSE(Handled(overlay, MouseAt(40.0f, 40.0f)));
    overlay.OnUpdate(FrameTime{});
    EXPECT_FALSE(Handled(overlay, Click(40.0f, 40.0f)));
    overlay.OnDetach();
}

// ---- on a GPU -----------------------------------------------------------------------------------------------

class DevOverlayOnScreen : public ::testing::Test {
  protected:
    std::unique_ptr<Window::Window> window;
    std::unique_ptr<Renderer::RenderDevice> device;
    Renderer::WindowId screen = Renderer::kInvalidWindowId;
    std::string skipReason;

    void SetUp() override {
        setenv("SDL_VIDEO_DRIVER", "offscreen", 1);
        Window::WindowSpec spec;
        spec.title = "engine:test_dev_overlay";
        spec.width = 640;
        spec.height = 400;
        spec.vulkan = true;
        auto created = Window::Window::Create(spec);
        if (!created) {
            skipReason = created.GetError().message;
            return;
        }
        window = std::move(created).Value();
        Renderer::RenderDeviceSpec deviceSpec;
        deviceSpec.applicationName = "engine:test_dev_overlay";
        deviceSpec.validation = EnvironmentFlag("RUNIC_TEST_REQUIRE_VALIDATION") ? Renderer::Validation::Required
                                                                                 : Renderer::Validation::IfAvailable;
        deviceSpec.window = window.get();
        auto made = Renderer::RenderDevice::Create(deviceSpec);
        if (!made) {
            skipReason = made.GetError().message;
            return;
        }
        device = std::move(made).Value();
        screen = Renderer::kMainWindowId; // Create made the window's screen
    }

    void TearDown() override {
        device.reset(); // frees the screen and the surface before the window goes
        window.reset();
    }

    bool Skip() {
        if (device) {
            return false;
        }
        if (EnvironmentFlag("RUNIC_TEST_REQUIRE_GPU")) {
            ADD_FAILURE() << "no Vulkan device or screen: " << skipReason;
        }
        return true;
    }

    void ExpectValidationClean() {
        const Renderer::ValidationReport report = device->ValidationMessages();
        EXPECT_EQ(report.errors, 0u) << report.firstMessage;
        EXPECT_EQ(report.warnings, 0u) << report.firstMessage;
    }
};

TEST_F(DevOverlayOnScreen, DrawsItsPageWithTheValidationLayerSilent) {
    if (Skip()) {
        GTEST_SKIP() << skipReason;
    }
    auto scene = Renderer::SceneRenderer::Create(*device);
    ASSERT_TRUE(scene);
    DevOverlaySpec spec;
    spec.device = device.get();
    spec.screen = screen;
    spec.scene = scene.Value().get();
    {
        DevOverlayLayer overlay(spec);
        ListContext context;
        ASSERT_TRUE(overlay.OnAttach(context));
        for (int frame = 0; frame < 3; frame++) {
            ASSERT_TRUE(device->ScreenPrepareForDrawing(screen));
            overlay.OnUpdate(FrameTime{});
            const Renderer::DrawListId list = device->DrawListBeginForScreen(screen, {0.1f, 0.1f, 0.1f, 1.0f});
            ASSERT_TRUE(list);
            overlay.Record(list);
            device->DrawListEnd();
            device->SwapBuffers(Renderer::kPresentScreens);
        }
        EXPECT_GT(overlay.LastFrame().drawCommands, 0u);
        EXPECT_GT(overlay.LastFrame().vertices, 0u);
        overlay.OnDetach();
    }
    scene.Value().reset();
    ExpectValidationClean();
}

// The page drawn into a texture: its pixels cover the top left, and the rest stays as cleared.
TEST_F(DevOverlayOnScreen, ItsPageCoversTheTopLeftOfATexture) {
    if (Skip()) {
        GTEST_SKIP() << skipReason;
    }
    constexpr Renderer::Extent kSize{640, 400};
    constexpr std::size_t kRgba = 4;
    Renderer::TextureFormat format;
    format.format = Renderer::DataFormat::R8G8B8A8Unorm;
    format.width = kSize.width;
    format.height = kSize.height;
    format.usageBits =
        Renderer::TextureUsageBits(Renderer::TextureUsage::ColorAttachment | Renderer::TextureUsage::CanCopyFrom);
    const Renderer::TextureId color = device->TextureCreate(format, Renderer::TextureView());
    ASSERT_TRUE(color);
    device->SetResourceName(color, "engine:test_overlay");
    const Renderer::FramebufferId framebuffer = device->FramebufferCreate({color});
    ASSERT_TRUE(framebuffer);
    DevOverlaySpec spec;
    spec.device = device.get();
    spec.size = kSize;
    std::vector<std::uint8_t> pixels;
    {
        DevOverlayLayer overlay(spec);
        ListContext context;
        ASSERT_TRUE(overlay.OnAttach(context));
        overlay.OnUpdate(FrameTime{}); // ImGui sizes the page in its first frame and shows it in the next
        overlay.OnUpdate(FrameTime{});
        const Renderer::ClearColor black{0.0f, 0.0f, 0.0f, 1.0f};
        const Renderer::DrawListId list =
            device->DrawListBegin(framebuffer, Renderer::DrawFlags::ClearColorAll, Renderer::SpanOfOne(black));
        ASSERT_TRUE(list);
        overlay.Record(list, device->FramebufferGetFormat(framebuffer));
        device->DrawListEnd();
        pixels = device->TextureGetData(color, 0); // flushes and waits for the GPU
        EXPECT_GT(overlay.LastFrame().drawCommands, 0u);
        overlay.OnDetach();
    }
    ASSERT_EQ(pixels.size(), std::size_t(kSize.width) * kSize.height * kRgba);
    const auto lit = [&](std::uint32_t x, std::uint32_t y) {
        const std::size_t i = (std::size_t(y) * kSize.width + x) * kRgba;
        return int(pixels[i]) + int(pixels[i + 1]) + int(pixels[i + 2]);
    };
    // The page fits its content from x 10 and y 10 (wider than 200 pixels with its key line); its first line of
    // text is near y 44.
    EXPECT_GT(lit(200, 60), 0) << "the page's background";
    EXPECT_EQ(lit(600, 380), 0) << "far from the page";
    int brightest = 0;
    for (std::uint32_t x = 15; x < 300; x++) {
        brightest = std::max(brightest, lit(x, 44));
    }
    EXPECT_GT(brightest, lit(600, 44) + 200) << "the font draws";
    device->FreeRid(framebuffer); // before its texture
    device->FreeRid(color);
    ExpectValidationClean();
}

TEST_F(DevOverlayOnScreen, ItsKeysToggleTheShapesLayerAndCycleTheViewMode) {
    if (Skip()) {
        GTEST_SKIP() << skipReason;
    }
    auto created = Renderer::SceneRenderer::Create(*device);
    ASSERT_TRUE(created);
    Renderer::SceneRenderer &scene = *created.Value();
    DevOverlaySpec spec;
    spec.device = device.get();
    spec.screen = screen;
    spec.scene = &scene;
    DevOverlayLayer overlay(spec);
    ListContext context;
    ASSERT_TRUE(overlay.OnAttach(context));

    EXPECT_TRUE(scene.IsDebugLayerVisible(Renderer::DebugLayer::Shapes));
    EXPECT_TRUE(Handled(overlay, Key(kScancodeF2, true)));
    EXPECT_FALSE(scene.IsDebugLayerVisible(Renderer::DebugLayer::Shapes));
    EXPECT_TRUE(Handled(overlay, Key(kScancodeF2, true)));
    EXPECT_TRUE(scene.IsDebugLayerVisible(Renderer::DebugLayer::Shapes));

    const Renderer::ViewMode cycle[] = {Renderer::ViewMode::Unshaded, Renderer::ViewMode::Wireframe,
                                        Renderer::ViewMode::Overdraw, Renderer::ViewMode::Normal};
    for (const Renderer::ViewMode expected : cycle) {
        EXPECT_TRUE(Handled(overlay, Key(kScancodeF3, true)));
        EXPECT_EQ(scene.GetViewMode(), expected);
    }
    overlay.OnDetach();
}
