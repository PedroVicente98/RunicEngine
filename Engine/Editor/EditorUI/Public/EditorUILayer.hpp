#pragma once

// The RunicEditor's shell (EDT-1; RunicDocs › Standalone runtime and editor › The editor): an Application layer that
// owns the editor's ImGui context, its render device and its main screen. Each frame it draws the custom title bar
// (the Runic mark, the menus, the open document's title and the window's buttons, fixed, in the theme's colors) with
// the menus, a dock space over the rest of the window and every open panel in it, themed; then it renders the
// main window and every panel dragged out of it, each in its own OS window with its own swapchain (multi-viewport, on
// by default). The layout is saved per user, by name. No ImGui, SDL or Vulkan type appears here.
//
// Threads: the main thread, as every layer.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "DockLayouts.hpp"
#include "EditorPanel.hpp"
#include "EditorTheme.hpp"
#include "Layer.hpp"
#include "RenderDevice.hpp"
#include "WindowLayer.hpp"

namespace Runic::EditorUI {

inline constexpr std::string_view kEditorUILayerName = "EditorUI";

struct EditorUILayerSpec {
    // The main window's layer, below this one; it outlives this layer. With no window (--headless) the shell runs
    // its frames without drawing (the tests' path).
    Window::WindowLayer *window = nullptr;
    std::string applicationName = "RunicEditor";
    Theme theme = StoneTheme();
    // Where layouts are saved; empty: UserEditorFolder()/layouts.
    std::filesystem::path layoutFolder;
    // Panels dragged out of the main window become OS windows. Off where the window system cannot place windows
    // (native Wayland, SDL's offscreen driver): panels then dock inside the main window only.
    bool multiViewport = true;
    // The title bar drawn by the editor, with the window's buttons; off, or where the window system refuses the hit
    // test, the system's title bar stays.
    bool customTitleBar = true;
    Renderer::Validation validation = Renderer::kDefaultValidation; // the device's validation layer
};

// What a file dialog hands back: the path picked (FileDialogs, below).
using FileDialogChosen = std::function<void(const std::filesystem::path &chosen)>;
// The shell's file dialog as a function a panel of another module keeps (ProjectManager's panel).
using FileDialogOpener = std::function<bool(const Window::FileDialogSpec &spec, FileDialogChosen chosen)>;

// The title bar the editor draws (VS Code's and Godot's shape): its height and the window buttons' width, in pixels.
inline constexpr float kTitleBarHeightPx = 34.0f;
inline constexpr float kTitleBarButtonWidthPx = 46.0f;
// The tool strip under the title bar (SetToolbar): its height in pixels.
inline constexpr float kToolbarHeightPx = 38.0f;

// What the program draws in the tool strip each frame, with EditorWidgets' ToolbarButton and text.
using ToolbarDraw = std::function<void()>;

// What a frame of the shell did: the tests' and the program's checks.
struct EditorFrameStats {
    std::uint32_t panelsDrawn = 0;
    std::uint32_t viewports = 0;  // the main window and every OS window ImGui opened for panels
    std::uint32_t ownWindows = 0; // panels' OS windows: viewports minus the main one
    std::uint32_t drawCommands = 0;
};

class EditorUILayer final : public Application::Layer {
  public:
    explicit EditorUILayer(EditorUILayerSpec spec);
    ~EditorUILayer() override;

    PanelRegistry &Panels() noexcept;
    LayoutStore &Layouts() noexcept;
    const Theme &CurrentTheme() const noexcept;
    void SetTheme(const Theme &theme); // applied from the next frame

    // The device and the main screen, made in OnAttach; null without a window or a Vulkan GPU. Panels draw scenes
    // with them (a viewport is a render target).
    Renderer::RenderDevice *Device() noexcept;
    Renderer::WindowId MainScreen() const noexcept; // the main window's (kMainWindowId; kInvalidWindowId without one)
    // A texture a panel shows with ImGui::Image: the value is its ImTextureID. The texture stays the caller's; call
    // ForgetTexture before freeing it.
    std::uint64_t ShowTexture(Renderer::TextureId texture);
    void ForgetTexture(std::uint64_t shown);

    // Saves the current dock layout under name; loads one from the next frame. Saving "scene" also happens when the
    // layer detaches.
    Core::Result<void> SaveLayout(std::string_view name);
    Core::Result<void> LoadLayout(std::string_view name);
    // Places a panel's window undocked, from the next frame, at a point relative to the main window's top left (past
    // its edge, the panel gets its own OS window where multi-viewport is on): the check that a panel dragged out
    // becomes its own window.
    void FloatPanel(std::string_view id, float x, float y, float width, float height);
    // Runs the shell's menus' commands that are not panels': called with "File/Quit" and others the program adds.
    void AddMenuItem(std::string path, std::function<void()> action);

    // What the editor has open (a project's name), shown in the middle of the title bar and in the OS window's title
    // as "<title> — <applicationName>"; empty shows the application's name alone.
    void SetDocumentTitle(std::string title);

    // The strip under the title bar, across the window, where the program puts its tools (the play controls, as the
    // editors on the market do); the docks sit below it. Empty removes it.
    void SetToolbar(ToolbarDraw draw);

    // Opens the system's file dialog over the editor's window. chosen runs later on the main thread, at the start of
    // a frame, with the path picked; never when the user cancels. False without a window (the tests): the caller then
    // keeps its typed path.
    bool ShowFileDialog(const Window::FileDialogSpec &spec, FileDialogChosen chosen);

    const EditorFrameStats &LastFrame() const noexcept;
    bool MultiViewportActive() const noexcept; // whether the window system allowed it
    bool CustomTitleBarActive() const noexcept;

    Core::Result<void> OnAttach(Application::LayerContext &context) override;
    void OnDetach() override;
    void OnEvent(Application::AppEvent &event) override;
    void OnUpdate(const Application::FrameTime &time) override;
    void OnRender() override;

    struct Impl;

  private:
    std::unique_ptr<Impl> m_Impl;
};

} // namespace Runic::EditorUI
