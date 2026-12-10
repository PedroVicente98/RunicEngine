// WIN-1: a real SDL3 window on the offscreen video driver (no display needed), and the window
// layer in a host, windowed and headless.

#include "ApplicationHost.hpp"
#include "Window.hpp"
#include "WindowLayer.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>
#include <vector>

using namespace Runic::Application;
using namespace Runic::Window;

namespace {

class CollectingSink final : public EventSink {
  public:
    std::vector<AppEvent> events;
    void Post(const AppEvent &event) override { events.push_back(event); }
};

// Every test here runs on SDL's offscreen driver: no display, no Vulkan.
class OffscreenWindow : public ::testing::Test {
  protected:
    void SetUp() override { setenv("SDL_VIDEO_DRIVER", "offscreen", 1); }

    static WindowSpec Spec() {
        WindowSpec spec;
        spec.title = "engine:test_window";
        spec.width = 320;
        spec.height = 200;
        spec.vulkan = false;
        return spec;
    }
};

// A top layer that keeps what reaches it.
class RecordingLayer final : public Layer {
  public:
    RecordingLayer() : Layer("Recording") {}
    std::vector<AppEvent> events;
    void OnEvent(AppEvent &event) override { events.push_back(event); }
};

} // namespace

TEST_F(OffscreenWindow, OpensAndReportsItsSizeAndDriver) {
    Runic::Core::Result<std::unique_ptr<Window>> window = Window::Create(Spec());
    ASSERT_TRUE(window) << window.GetError().message;
    EXPECT_STREQ(window.Value()->VideoDriverName(), "offscreen");
    const PixelSize size = window.Value()->DrawableSize();
    EXPECT_EQ(size.width, 320u);
    EXPECT_EQ(size.height, 200u);
}

TEST_F(OffscreenWindow, PolledEventsBecomeAppEventsInOrder) {
    auto window = Window::Create(Spec());
    ASSERT_TRUE(window);
    SDL_Window *sdlWindow = SDL_GetWindows(nullptr)[0];
    const SDL_WindowID id = SDL_GetWindowID(sdlWindow);
    CollectingSink drain;
    window.Value()->PollEvents(drain); // the window's own opening events

    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.windowID = id;
    key.key.key = SDLK_A;
    key.key.scancode = SDL_SCANCODE_A;
    key.key.down = true;
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.windowID = id;
    text.text.text = "a";
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = id;
    ASSERT_TRUE(SDL_PushEvent(&key));
    ASSERT_TRUE(SDL_PushEvent(&text));
    ASSERT_TRUE(SDL_PushEvent(&close));

    CollectingSink sink;
    window.Value()->PollEvents(sink);
    std::vector<std::string> names;
    for (const AppEvent &event : sink.events) {
        names.emplace_back(AppEventName(event));
    }
    EXPECT_EQ(names, (std::vector<std::string>{"Key", "TextInput", "QuitRequest"}));
}

TEST_F(OffscreenWindow, TextInputTurnsOnAndOff) {
    auto window = Window::Create(Spec());
    ASSERT_TRUE(window);
    Window &w = *window.Value();
    EXPECT_FALSE(w.IsTextInputActive());
    w.StartTextInput(TextInputArea{10, 10, 200, 24, 0});
    EXPECT_TRUE(w.IsTextInputActive());
    w.SetTextInputArea(TextInputArea{10, 10, 200, 24, 5});
    w.StopTextInput();
    EXPECT_FALSE(w.IsTextInputActive());
}

TEST_F(OffscreenWindow, TheLastWindowShutsSdlDown) {
    {
        auto first = Window::Create(Spec());
        auto second = Window::Create(Spec());
        ASSERT_TRUE(first);
        ASSERT_TRUE(second);
        first.Value().reset();
        EXPECT_NE(SDL_WasInit(SDL_INIT_VIDEO), 0u);
    }
    EXPECT_EQ(SDL_WasInit(SDL_INIT_VIDEO), 0u);
}

TEST_F(OffscreenWindow, AnUnknownGamepadDoesNotRumble) {
    auto window = Window::Create(Spec());
    ASSERT_TRUE(window);
    EXPECT_FALSE(window.Value()->RumbleGamepad(12345, 1.0f, 1.0f, 100));
}

TEST_F(OffscreenWindow, TheWindowLayerPostsItsEventsInTheSameFrame) {
    auto application = std::make_unique<Application>(ApplicationSpec{"test"});
    WindowLayerSpec spec;
    spec.window = Spec();
    auto windowLayer = std::make_unique<WindowLayer>(spec);
    WindowLayer &layer = *windowLayer;
    auto recording = std::make_unique<RecordingLayer>();
    RecordingLayer &top = *recording;
    application->PushLayer(std::move(windowLayer));
    application->PushLayer(std::move(recording));
    ApplicationHost host(std::move(application), CommandLine({"test"}));
    ASSERT_TRUE(host.Start());
    ASSERT_NE(layer.GetWindow(), nullptr);
    host.RunFrame(FrameTime{}); // the window's opening events
    top.events.clear();

    SDL_Event resize{};
    resize.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
    resize.window.windowID = SDL_GetWindowID(SDL_GetWindows(nullptr)[0]);
    resize.window.data1 = 640;
    resize.window.data2 = 400;
    ASSERT_TRUE(SDL_PushEvent(&resize));
    host.RunFrame(FrameTime{});
    ASSERT_EQ(top.events.size(), 1u);
    EXPECT_EQ(top.events[0].As<WindowResizeEvent>()->width, 640u);

    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = resize.window.windowID;
    ASSERT_TRUE(SDL_PushEvent(&close));
    host.RunFrame(FrameTime{});
    EXPECT_TRUE(host.StopRequested()) << "an unhandled close request stops the client";
    host.Shutdown();
    EXPECT_EQ(SDL_WasInit(SDL_INIT_VIDEO), 0u);
}

TEST(WindowLayer, AHeadlessRunOpensNoWindow) {
    auto application = std::make_unique<Application>(ApplicationSpec{"test"});
    WindowLayerSpec spec;
    spec.headless = true;
    auto windowLayer = std::make_unique<WindowLayer>(spec);
    WindowLayer &layer = *windowLayer;
    application->PushLayer(std::move(windowLayer));
    ApplicationHost host(std::move(application), CommandLine({"test"}));
    ASSERT_TRUE(host.Start());
    host.RunFrame(FrameTime{});
    EXPECT_TRUE(layer.IsHeadless());
    EXPECT_EQ(layer.GetWindow(), nullptr);
    EXPECT_EQ(SDL_WasInit(SDL_INIT_VIDEO), 0u);
}
