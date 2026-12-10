#pragma once

#include <memory>

#include "Layer.hpp"
#include "Window.hpp"

// The window layer (WIN-1): the bottom layer of a client's stack. It opens the window when it
// attaches and, in OnBeginFrame, posts the window system's events as AppEvents, which the host
// dispatches top-down in the same frame. Headless, it opens no window and posts nothing: a client
// run with --headless, or a test.

namespace Runic::Window {

inline constexpr std::string_view kHeadlessFlag = "--headless";

struct WindowLayerSpec {
    WindowSpec window;
    bool headless = false;
};

class WindowLayer final : public Application::Layer {
  public:
    explicit WindowLayer(WindowLayerSpec spec);
    ~WindowLayer() override;

    Core::Result<void> OnAttach(Application::LayerContext &context) override;
    void OnDetach() override;
    void OnBeginFrame() override;

    // The open window, or nullptr when headless or detached.
    Window *GetWindow() noexcept;
    bool IsHeadless() const noexcept;

  private:
    class ContextSink;

    WindowLayerSpec m_Spec;
    std::unique_ptr<Window> m_Window;
    std::unique_ptr<ContextSink> m_Sink;
};

} // namespace Runic::Window
