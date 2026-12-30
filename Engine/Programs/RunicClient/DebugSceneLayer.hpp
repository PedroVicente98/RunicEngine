#pragma once

// Slice 5 (Debug drawing and the overlay): RunicClient draws a lit scene (a cube on a plane under a sun with its
// shadow) through Runic::Renderer's SceneRenderer, with Core's debug drawing over it (a grid, shapes, filled shapes
// with opacity, a ray turning with time, text in the world and always on top), and, in development builds, the
// development overlay (DEV-1) above every layer. Three cameras (the owner's usability pass, 18 December 2026), F4
// switches: orbit (right drag turns, the wheel comes closer, middle drag or W A S D moves the target), fly (hold the
// right button to look, W A S D Q E to move, Shift faster, the wheel sets the speed) and first person (the mouse is
// held by the window; W A S D walk at eye height, Space and C up and down, Esc lets the mouse go). With no window
// (--headless) the layer draws nothing; with no Vulkan GPU it logs why and the client runs on. --screenshot <file.ppm>
// writes the scene's last frame (without the overlay) when the client stops. Slice 6 (DEV-4): in development builds the
// main thread joins a CPU timeline whose frames the overlay's trace window shows. Slice 8 (REN-5): given a
// RenderFrameExchange, the layer draws the frames instead of its own scene: each frame it reads the newest, hands its
// shape instances to the renderer's presenter, its debug geometry to the debug layer, and draws it through its camera
// from its 64-bit origin (the moving-entities scene, --moving-entities). Slice 12 (COOK-1): given a cooked world, the
// layer also draws its meshes, each placement an instance in its render cell (--cooked).

#include "CpuTimeline.hpp"
#include "Layer.hpp"
#include "RenderData/DebugGeometry.hpp"
#include "RenderData/RenderFrameExchange.hpp"
#include "RenderDevice.hpp"
#include "SceneRenderer.hpp"
#include "WindowLayer.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace Runic::DevOverlay {
class DevOverlayLayer;
}

namespace RunicClient {

struct CookedWorld;

class DebugSceneLayer final : public Runic::Application::Layer {
  public:
    // frames: nullptr draws the layer's own scene; otherwise the layer draws the frames, and frames outlives it.
    explicit DebugSceneLayer(Runic::Window::WindowLayer &window,
                             Runic::RenderData::RenderFrameExchange *frames = nullptr);
    ~DebugSceneLayer() override;

    Runic::Core::Result<void> OnAttach(Runic::Application::LayerContext &context) override;
    void OnDetach() override;
    void OnEvent(Runic::Application::AppEvent &event) override;
    void OnUpdate(const Runic::Application::FrameTime &time) override;
    void OnRender() override;
    void OnDevUI() override;

    // Slice 12: the cooked world whose meshes the scene draws (it outlives the layer); call before the layer attaches.
    void SetCookedWorld(const CookedWorld *world) noexcept { m_Cooked = world; }

  private:
    Runic::Core::Result<void> CreateCookedMeshes();
    Runic::Core::Result<void> CreateScene();
    Runic::Core::Result<void> CreateOwnScene();
    void EnsureTargetSize();
    void BuildDebugGeometry(float seconds);
    void PresentNewestFrame();
    Runic::Renderer::CameraSpec Camera() const;
    void WriteScreenshot();

    Runic::Window::WindowLayer &m_Window;
    std::unique_ptr<Runic::Renderer::RenderDevice> m_Device;
    std::unique_ptr<Runic::Renderer::SceneRenderer> m_Scene;
    Runic::Renderer::WindowId m_Screen = Runic::Renderer::kInvalidWindowId; // the window's, made by Create
    Runic::Renderer::RenderTargetId m_Target;
    Runic::Renderer::Extent m_TargetSize;
    std::uint64_t m_TargetResizes = 0; // render targets made again for a new window size
    Runic::RenderData::DebugGeometry m_Debug;
    Runic::RenderData::RenderFrameExchange *m_Frames = nullptr; // slice 8: the frames drawn instead of the scene
    Runic::Renderer::CameraSpec m_FrameCamera;                  // the newest frame's
    Runic::Renderer::ShapePresentStats m_LastPresent;
    std::uint64_t m_ShapesCreated = 0;
    std::uint64_t m_ShapesUpdated = 0;
    std::uint64_t m_FramesPresented = 0;
    // The frames this layer drew and swapped (the device's GetFramesDrawn is Godot's count, which also counts the
    // frames a swap chain's creation or resize flushes).
    std::uint64_t m_FramesDrawn = 0;
    double m_FrameStep = 0.0; // seconds since the last frame (Godot's frame_step), from OnUpdate
    Runic::DevOverlay::DevOverlayLayer *m_Overlay = nullptr; // owned by the stack; development builds only
    Runic::Core::CpuTimeline m_Timeline;                     // the trace window's zones (DEV-4)
    std::optional<Runic::Core::CpuTimeline::ThreadScope> m_MainThread;
    // The camera (own scene): orbit around a target that pans, fly, or first person; F4 switches.
    enum class CameraMode : std::uint8_t { Orbit, Fly, FirstPerson };
    void SetCameraMode(CameraMode mode);
    void MoveCamera(float seconds);
    void ResetCamera();
    Runic::Math::Vec3 Eye() const;
    CameraMode m_CameraMode = CameraMode::Orbit;
    Runic::Math::Vec3 m_OrbitTarget{};
    Runic::Math::Vec3 m_FlyEye{};
    float m_Yaw = 0.0f;
    float m_Pitch = 0.0f;
    float m_Distance = 0.0f;
    float m_FlySpeed = 0.0f;
    bool m_Turning = false;
    bool m_Panning = false;
    std::array<bool, 8> m_MoveKeys{}; // forward, back, left, right, down, up, fast, (spare)
    bool m_TextOnTop = true;
    std::string m_ScreenshotPath; // empty: none
    const CookedWorld *m_Cooked = nullptr;
    std::uint32_t m_MostVisibleInstances = 0;
};

} // namespace RunicClient
