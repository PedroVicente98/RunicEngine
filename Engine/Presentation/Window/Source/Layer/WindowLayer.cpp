// The window layer (WindowLayer.hpp).

#include "WindowLayer.hpp"

#include "Log.hpp"

#include <utility>

namespace Runic::Window {

// Forwards a poll's events to the host's event queue.
class WindowLayer::ContextSink final : public EventSink {
  public:
    explicit ContextSink(Application::LayerContext &context) : m_Context(context) {}
    void Post(const Application::AppEvent &event) override { m_Context.PostEvent(event); }

  private:
    Application::LayerContext &m_Context;
};

namespace {
constexpr const char *kLayerName = "Window";
} // namespace

WindowLayer::WindowLayer(WindowLayerSpec spec) : Layer(kLayerName), m_Spec(std::move(spec)) {}

WindowLayer::~WindowLayer() = default;

Core::Result<void> WindowLayer::OnAttach(Application::LayerContext &context) {
    if (m_Spec.headless) {
        RUNIC_LOG_INFO("RUNIC: headless: no window");
        return {};
    }
    Core::Result<std::unique_ptr<Window>> window = Window::Create(m_Spec.window);
    if (!window) {
        return Core::Fail(window.GetError().message);
    }
    m_Window = std::move(window).Value();
    m_Sink = std::make_unique<ContextSink>(context);
    const PixelSize size = m_Window->DrawableSize();
    RUNIC_LOG_INFO("RUNIC: window opened {}x{} pixels on {}", size.width, size.height, m_Window->VideoDriverName());
    return {};
}

void WindowLayer::OnDetach() {
    m_Sink.reset();
    m_Window.reset();
}

void WindowLayer::OnBeginFrame() {
    if (m_Window != nullptr) {
        m_Window->PollEvents(*m_Sink);
    }
}

Window *WindowLayer::GetWindow() noexcept { return m_Window.get(); }
bool WindowLayer::IsHeadless() const noexcept { return m_Spec.headless; }

} // namespace Runic::Window
