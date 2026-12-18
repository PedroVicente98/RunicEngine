#pragma once

// The RunicEditor's first panels (EDT-1): the Viewport (a scene drawn into a render target the panel shows), the Log
// (the program's log lines) and About (the Engine, the GPU and what the window system allowed). Since SCENE-1 the
// Viewport draws the local world: the shapes of the newest RenderFrame its extraction published.

#include "EditorPanel.hpp"
#include "EditorUILayer.hpp"
#include "Log.hpp"
#include "PhysicsPanel.hpp"
#include "PhysicsPanelModel.hpp"
#include "RenderData/DebugGeometry.hpp"
#include "RenderData/DebugMeshes.hpp"
#include "RenderData/RenderFrameExchange.hpp"
#include "RenderData/ShapeInstances.hpp"
#include "SceneRenderer.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>

namespace RunicEditor {

class ViewportPanel final : public Runic::EditorUI::Panel {
  public:
    // frames: the world's published frames, whose shapes the viewport presents; nullptr draws a fixed test scene.
    explicit ViewportPanel(Runic::EditorUI::EditorUILayer &shell,
                           Runic::RenderData::RenderFrameExchange *frames = nullptr);
    const Runic::EditorUI::PanelSpec &Spec() const override { return m_Spec; }
    void Draw() override;
    void ReleaseDeviceResources() override;
    std::uint64_t FramesRendered() const noexcept { return m_Frames; }

    // Slice 11 (EDT-3): the viewport owns the Physics Panel's model over the local world and draws its server view
    // while the Physics Panel asks; a click while the panel picks becomes a ray from the camera.
    void SetPhysics(std::unique_ptr<Runic::Inspector::PhysicsPanelModel> inspector,
                    Runic::Inspector::PhysicsPanel *panel);
    Runic::Inspector::PhysicsPanelModel *Physics() noexcept { return m_PhysicsModel.get(); }
    // Where the camera is in the world: the Physics Panel lists the bodies near it.
    Runic::Core::WorldPosition CameraPosition() const noexcept;
    std::size_t MostPhysicsLineVertices() const noexcept { return m_MostPhysicsLines; }

  private:
    bool EnsureScene();
    void DrawServerView(const Runic::Renderer::CameraSpec &camera);
    // across and down: where the click is in the image, from 0 to 1.
    void Pick(const Runic::Renderer::CameraSpec &camera, float across, float down, float aspect);
    void EnsureTarget(std::uint32_t width, std::uint32_t height);

    Runic::EditorUI::EditorUILayer &m_Shell;
    Runic::EditorUI::PanelSpec m_Spec;
    std::unique_ptr<Runic::Renderer::SceneRenderer> m_Scene;
    Runic::RenderData::ShapeInstanceList m_Shapes;
    Runic::RenderData::RenderFrameExchange *m_FrameSource = nullptr;
    Runic::Renderer::RenderTargetId m_Target;
    Runic::Renderer::Extent m_TargetSize;
    std::uint64_t m_Shown = 0;
    std::uint64_t m_Frames = 0;
    float m_Orbit = 0.0f;
    bool m_SceneFailed = false;
    std::unique_ptr<Runic::Inspector::PhysicsPanelModel> m_PhysicsModel;
    Runic::Inspector::PhysicsPanel *m_PhysicsPanel = nullptr;
    Runic::RenderData::DebugGeometry m_PhysicsGeometry;
    Runic::RenderData::DebugMeshLibrary m_PhysicsMeshes;
    std::size_t m_MostPhysicsLines = 0;
};

// The log's last lines, kept while it is open (it is the log's sink; every line still goes to stderr as the default
// sink writes it).
class LogPanel final : public Runic::EditorUI::Panel {
  public:
    LogPanel();
    ~LogPanel() override; // gives the log its default sink back
    const Runic::EditorUI::PanelSpec &Spec() const override { return m_Spec; }
    void Draw() override;

  private:
    static void Sink(const Runic::Core::LogRecord &record, void *user);
    Runic::EditorUI::PanelSpec m_Spec;
    std::mutex m_Mutex; // lines arrive from any thread
    std::deque<std::string> m_Lines;
    std::uint64_t m_Added = 0;        // lines the sink took, ever
    std::uint64_t m_Shown = 0;        // m_Added when m_Text was last built
    std::string m_Text;               // the lines as one selectable text, rebuilt when lines arrive
    bool m_FollowNewest = true;       // keep the newest line in view
    std::array<char, 128> m_Filter{}; // only the lines holding this text
};

class AboutPanel final : public Runic::EditorUI::Panel {
  public:
    explicit AboutPanel(Runic::EditorUI::EditorUILayer &shell);
    const Runic::EditorUI::PanelSpec &Spec() const override { return m_Spec; }
    void Draw() override;

  private:
    Runic::EditorUI::EditorUILayer &m_Shell;
    Runic::EditorUI::PanelSpec m_Spec;
};

} // namespace RunicEditor
