#pragma once

// Slice 5 (Debug drawing and the overlay): RunicClient draws a lit scene (a cube on a plane under a sun with its
// shadow) through Runic::Renderer's SceneRenderer, with Core's debug drawing over it (a grid, shapes, filled shapes
// with opacity, a ray turning with time, text in the world and always on top), and, in development builds, the
// development overlay (DEV-1) above every layer. An orbit camera: drag with the right mouse button to turn, the wheel
// to come closer. With no window (--headless) the layer draws nothing; with no Vulkan GPU it logs why and the client
// runs on. --screenshot <file.ppm> writes the scene's last frame (without the overlay) when the client stops.
// Slice 6 (DEV-4): in development builds the main thread joins a CPU timeline whose frames the overlay's trace window
// shows.

#include "CpuTimeline.hpp"
#include "Layer.hpp"
#include "RenderData/DebugGeometry.hpp"
#include "RenderDevice.hpp"
#include "SceneRenderer.hpp"
#include "WindowLayer.hpp"

#include <memory>
#include <optional>
#include <string>

namespace Runic::DevOverlay {
class DevOverlayLayer;
}

namespace RunicClient {

class DebugSceneLayer final : public Runic::Application::Layer {
  public:
    explicit DebugSceneLayer(Runic::Window::WindowLayer &window);
    ~DebugSceneLayer() override;

    Runic::Core::Result<void> OnAttach(Runic::Application::LayerContext &context) override;
    void OnDetach() override;
    void OnEvent(Runic::Application::AppEvent &event) override;
    void OnUpdate(const Runic::Application::FrameTime &time) override;
    void OnRender() override;
    void OnDevUI() override;

  private:
    Runic::Core::Result<void> CreateScene();
    void EnsureTargetSize();
    void BuildDebugGeometry(float seconds);
    Runic::Renderer::CameraSpec Camera() const;
    void WriteScreenshot();

    Runic::Window::WindowLayer &m_Window;
    std::unique_ptr<Runic::Renderer::RenderDevice> m_Device;
    std::unique_ptr<Runic::Renderer::SceneRenderer> m_Scene;
    Runic::Renderer::ScreenId m_Screen;
    Runic::Renderer::RenderTargetId m_Target;
    Runic::Renderer::Extent m_TargetSize;
    Runic::RenderData::DebugGeometry m_Debug;
    Runic::DevOverlay::DevOverlayLayer *m_Overlay = nullptr; // owned by the stack; development builds only
    Runic::Core::CpuTimeline m_Timeline;                     // the trace window's zones (DEV-4)
    std::optional<Runic::Core::CpuTimeline::ThreadScope> m_MainThread;
    // The orbit camera.
    float m_Yaw = 0.0f;
    float m_Pitch = 0.0f;
    float m_Distance = 0.0f;
    bool m_Turning = false;
    bool m_TextOnTop = true;
    std::string m_ScreenshotPath; // empty: none
};

} // namespace RunicClient
