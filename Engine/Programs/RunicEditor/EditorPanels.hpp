#pragma once

// The RunicEditor's first panels (EDT-1): the Viewport (a scene drawn into a render target the panel shows), the Log
// (the program's log lines) and About (the Engine, the GPU and what the window system allowed). Since SCENE-1 the
// Viewport draws the local world: the shapes of the newest RenderFrame its extraction published.

#include "EditorPanel.hpp"
#include "EditorUILayer.hpp"
#include "Log.hpp"
#include "RenderData/RenderFrameExchange.hpp"
#include "RenderData/ShapeInstances.hpp"
#include "SceneRenderer.hpp"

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

  private:
    bool EnsureScene();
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
    std::size_t m_Seen = 0; // to scroll to the newest line when one arrives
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
