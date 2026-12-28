#pragma once

// The development overlay (DEV-1): Dear ImGui as an overlay layer of a development build. Each frame it opens an
// ImGui frame, draws its own page (the debug layer toggles, the view mode and the render info of a SceneRenderer)
// and calls OnDevUI on every layer of the stack, bottom to top; the program then records the result into the
// screen's draw list (Record). Input reaches ImGui from the AppEvents; an event ImGui wants stops here. A shipping
// build has neither this module nor ImGui (RUNIC_ENGINE_DEVELOPMENT off). No ImGui type appears in this header.
// Contract: ARCHITECTURE.md.

#include "CpuTimeline.hpp"
#include "Layer.hpp"
#include "RenderDevice.hpp"
#include "SceneRenderer.hpp"

#include <cstdint>
#include <memory>

namespace Runic::DevOverlay {

// The overlay's keys, as scancodes (KeyEvent::scancode, the USB HID usage).
inline constexpr std::uint32_t kScancodeF1 = 58;
inline constexpr std::uint32_t kScancodeF2 = 59;
inline constexpr std::uint32_t kScancodeF3 = 60;

// The UI's size when it has no screen (a texture, or no device).
inline constexpr std::uint32_t kDefaultWidth = 1280;
inline constexpr std::uint32_t kDefaultHeight = 720;

struct DevOverlaySpec {
    // Where Record draws, and the screen whose size the UI takes. Without a device the overlay
    // still builds its UI each frame (tests), and Record draws nothing.
    Renderer::RenderDevice *device = nullptr;
    Renderer::WindowId screen = Renderer::kInvalidWindowId; // the window whose screen Record draws on
    Renderer::Extent size{kDefaultWidth, kDefaultHeight}; // the UI's size in pixels without a screen
    // Whose debug layers, view mode and render info the page shows; none hides that part.
    Renderer::SceneRenderer *scene = nullptr;
    // Whose zones the trace window shows (DEV-4); none hides the window. The overlay ends the timeline's frame at the
    // start of each update, so the window shows the previous application frame.
    Core::CpuTimeline *timeline = nullptr;
    std::uint32_t toggleKey = kScancodeF1;      // shows and hides the overlay
    std::uint32_t debugShapesKey = kScancodeF2; // shows and hides the Shapes debug layer
    std::uint32_t viewModeKey = kScancodeF3;    // the next view mode: Normal, Unshaded, Wireframe, Overdraw
    bool visible = true;
};

// What the last frame did: the layers whose OnDevUI ran, what the trace window showed and what Record drew.
struct DevOverlayFrame {
    std::uint32_t devUiLayers = 0;
    std::uint32_t traceThreads = 0; // the trace window's rows
    std::uint32_t traceZones = 0;   // and their bars
    std::uint32_t drawCommands = 0;
    std::uint32_t vertices = 0;
};

class DevOverlayLayer final : public Application::Layer {
  public:
    explicit DevOverlayLayer(const DevOverlaySpec &spec);
    ~DevOverlayLayer() override;

    Core::Result<void> OnAttach(Application::LayerContext &context) override;
    void OnDetach() override;
    void OnEvent(Application::AppEvent &event) override;
    // Builds this frame's UI: the page, then every layer's OnDevUI. Push the overlay with
    // PushOverlay, so it updates after the layers it shows.
    void OnUpdate(const Application::FrameTime &time) override;

    // Draws the UI the last OnUpdate built into a draw list open on the spec's screen this frame
    // (DrawListBeginForScreen), over what is already there; nothing while hidden.
    void Record(Renderer::DrawListId list);
    // The same into a draw list on a framebuffer of that format (a texture: tests, captures), at
    // the spec's size.
    void Record(Renderer::DrawListId list, Renderer::FramebufferFormatId format);
    // The screen to draw on, when it is created after the overlay (or rebuilt).
    void SetScreen(Renderer::WindowId screen);

    void SetVisible(bool visible);
    bool IsVisible() const;
    // The page's actions, also bound to the spec's keys.
    void ToggleDebugLayer(Renderer::DebugLayer layer);
    void NextViewMode();

    const DevOverlayFrame &LastFrame() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

} // namespace Runic::DevOverlay
