// See EditorUILayer.hpp. ImGui's own frame loop with its SDL3 platform backend (fed through the window's native event
// hook) and the RenderDevice as the renderer: the main window and every viewport ImGui opens get a screen each.

#include "EditorUILayer.hpp"

#include "Backend/ImGuiDeviceRenderer.hpp"
#include "EditorIcons.hpp"
#include "Log.hpp"
#include "Theme/ThemeStyle.hpp"
#include "Window.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The icon font compiled into the lucide::font library (cmake/Dependencies.cmake).
extern const unsigned char kRunicLucideFont[];
extern const std::size_t kRunicLucideFontSize;

namespace Runic::EditorUI {

namespace {

constexpr const char *kBackendName = "runic_editorui";
constexpr const char *kDockSpaceName = "engine:editor_dock_space";
constexpr const char *kLayoutsFolderName = "layouts";
// Without a window (the tests), ImGui lays its frames out on a screen of this size.
constexpr ImVec2 kHeadlessDisplaySize{1280.0f, 720.0f};
constexpr float kFirstFrameSeconds = 1.0f / 60.0f;
// The default layout's side docks, as fractions of the dock space.
constexpr float kSideDockRatio = 0.2f;
constexpr float kBottomDockRatio = 0.25f;
// The title bar: the window's edges resize it, the buttons are square.
constexpr float kResizeBorderPx = 6.0f;
constexpr float kTitleBarButtonScale = 2.0f; // a button is this many font heights wide
constexpr const char *kImGuiTabIdName = "#TAB"; // ImGui 1.93.1 names a window's tab with it
constexpr float kTitleBarButtons = 3.0f;     // minimize, maximize, close
constexpr const char *kTitleGap = " ";
constexpr char kMenuSeparator = '/';
constexpr const char *kFileMenu = "File";
constexpr const char *kWindowMenu = "Window";
constexpr const char *kLayoutMenu = "Layout";
constexpr const char *kSaveLayoutItem = "Save as default";
constexpr const char *kQuitItem = "Quit";

ImGuiDir SlotDirection(DockSlot slot) {
    switch (slot) {
    case DockSlot::Left:
        return ImGuiDir_Left;
    case DockSlot::Right:
        return ImGuiDir_Right;
    case DockSlot::Bottom:
        return ImGuiDir_Down;
    case DockSlot::Center:
        break;
    }
    return ImGuiDir_None;
}

struct PendingFloat {
    std::string id;
    ImVec2 position;
    ImVec2 size;
};

// A viewport's OS window as the renderer sees it, and its screen.
struct ViewportScreen {
    std::unique_ptr<Window::Window> window;
    Renderer::ScreenId screen;
};

} // namespace

struct EditorUILayer::Impl {
    EditorUILayerSpec spec;
    PanelRegistry panels;
    LayoutStore layouts;
    Theme theme;
    bool themeChanged = true;

    ImGuiContext *context = nullptr;
    Application::LayerContext *layers = nullptr;
    Window::Window *window = nullptr;
    std::unique_ptr<Renderer::RenderDevice> device;
    Renderer::ScreenId mainScreen;
    std::optional<Detail::ImGuiDeviceRenderer> renderer;
    std::map<ImGuiID, ViewportScreen> viewportScreens;
    bool platformBackend = false;
    bool multiViewport = false;
    bool customTitleBar = false;
    bool frameUploaded = false;

    std::optional<std::string> pendingLayout;
    bool defaultLayoutWanted = false;
    std::vector<PendingFloat> pendingFloats;
    std::vector<std::pair<std::string, std::function<void()>>> menuItems;
    EditorFrameStats stats;

    // The title bar's empty stretch, which drags the window (last frame's, in window coordinates).
    float titleBarHeight = 0.0f;
    float dragMinX = 0.0f;
    float dragMaxX = 0.0f;
    bool defaultLayoutThisFrame = false; // the default layout was built this frame

    Impl(EditorUILayerSpec layerSpec)
        : spec(std::move(layerSpec)),
          layouts(spec.layoutFolder.empty() ? UserEditorFolder() / kLayoutsFolderName : spec.layoutFolder),
          theme(spec.theme) {}

    struct Current {
        explicit Current(ImGuiContext *context) : previous(ImGui::GetCurrentContext()) {
            ImGui::SetCurrentContext(context);
        }
        ~Current() { ImGui::SetCurrentContext(previous); }
        Current(const Current &) = delete;
        Current &operator=(const Current &) = delete;
        ImGuiContext *previous;
    };

    static Impl &From(ImGuiViewport *) { return *static_cast<Impl *>(ImGui::GetIO().BackendRendererUserData); }

    void LoadFonts() {
        ImGuiIO &io = ImGui::GetIO();
        ImFontConfig text;
        text.SizePixels = theme.fontSizePx;
        ImFont *font = nullptr;
        if (!theme.textFont.empty()) {
            font = io.Fonts->AddFontFromFileTTF(theme.textFont.c_str(), theme.fontSizePx, &text);
            if (font == nullptr) {
                RUNIC_LOG_WARNING("RUNIC: editor: the theme's font {} cannot be read; ImGui's own font is used",
                                  theme.textFont);
            }
        }
        if (font == nullptr) {
            io.Fonts->AddFontDefaultVector(&text); // scalable: the theme sets any size
        }
        // The icons merged into the text font: a title writes an icon as a character.
        ImFontConfig icons;
        icons.MergeMode = true;
        icons.FontDataOwnedByAtlas = false; // the bytes are the program's
        icons.GlyphMinAdvanceX = theme.iconSizePx;
        io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(kRunicLucideFont),
                                       static_cast<int>(kRunicLucideFontSize), theme.iconSizePx, &icons);
    }

    // ---- the renderer side of ImGui's viewports: each OS window ImGui opens gets a screen ----

    static void CreateViewportScreen(ImGuiViewport *viewport) {
        Impl &impl = From(viewport);
        SDL_Window *native =
            SDL_GetWindowFromID(static_cast<SDL_WindowID>(reinterpret_cast<std::intptr_t>(viewport->PlatformHandle)));
        if (native == nullptr || !impl.device) {
            return;
        }
        ViewportScreen entry;
        entry.window = Window::Window::Adopt(native);
        Core::Result<Renderer::ScreenId> screen = impl.device->CreateScreen(*entry.window);
        if (!screen) {
            RUNIC_LOG_WARNING("RUNIC: editor: a panel's window has no screen: {}", screen.GetError().message);
            return;
        }
        entry.screen = screen.Value();
        impl.viewportScreens.emplace(viewport->ID, std::move(entry));
    }

    static void DestroyViewportScreen(ImGuiViewport *viewport) {
        Impl &impl = From(viewport);
        if (const auto found = impl.viewportScreens.find(viewport->ID); found != impl.viewportScreens.end()) {
            impl.device->FreeScreen(found->second.screen);
            impl.viewportScreens.erase(found);
        }
    }

    // ---- the frame ----

    void DrawTitleBar() {
        if (!ImGui::BeginMainMenuBar()) {
            return;
        }
        ImGui::TextUnformatted((IconText(kIconBox) + kTitleGap + spec.applicationName).c_str());
        if (ImGui::BeginMenu(kFileMenu)) {
            DrawMenuItems(kFileMenu);
            if (ImGui::MenuItem(kQuitItem) && layers != nullptr) {
                layers->RequestStop(Application::kCleanExit);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(kWindowMenu)) {
            for (std::size_t i = 0; i < panels.Count(); ++i) {
                const PanelSpec &panel = panels.At(i).Spec();
                const std::string label = panel.menu.empty() ? panel.title : panel.menu;
                bool open = panels.IsOpen(panel.id);
                if (ImGui::MenuItem(label.c_str(), nullptr, &open)) {
                    panels.SetOpen(panel.id, open);
                }
            }
            DrawMenuItems(kWindowMenu);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(kLayoutMenu)) {
            if (ImGui::MenuItem(kSaveLayoutItem)) {
                SaveCurrent(kDefaultLayoutName);
            }
            DrawMenuItems(kLayoutMenu);
            ImGui::EndMenu();
        }
        dragMinX = ImGui::GetCursorPosX();
        titleBarHeight = ImGui::GetWindowHeight();
        // The buttons end at the menu bar's content edge; the spaces between them count too.
        const float contentEdge = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        dragMaxX = contentEdge;
        if (customTitleBar) {
            const float button = ImGui::GetFontSize() * kTitleBarButtonScale;
            const float spacing = ImGui::GetStyle().ItemSpacing.x;
            dragMaxX = contentEdge - button * kTitleBarButtons - spacing * (kTitleBarButtons - 1);
            ImGui::SetCursorPosX(dragMaxX);
            if (ImGui::Button(IconText(kIconMinus).c_str(), ImVec2(button, 0.0f))) {
                window->Minimize();
            }
            if (ImGui::Button(IconText(window->IsMaximized() ? kIconMinimize : kIconMaximize).c_str(),
                              ImVec2(button, 0.0f))) {
                window->ToggleMaximized();
            }
            if (ImGui::Button(IconText(kIconX).c_str(), ImVec2(button, 0.0f)) && layers != nullptr) {
                layers->RequestStop(Application::kCleanExit);
            }
        }
        ImGui::EndMainMenuBar();
    }

    // The items the program added under a menu ("File/Open project").
    void DrawMenuItems(std::string_view menu) {
        for (const auto &[path, action] : menuItems) {
            const std::size_t separator = path.find(kMenuSeparator);
            if (separator == std::string::npos || std::string_view(path).substr(0, separator) != menu) {
                continue;
            }
            if (ImGui::MenuItem(path.c_str() + separator + 1)) {
                action();
            }
        }
    }

    // ImGui's dock builder: the panels in their slots around the center.
    void BuildDefaultLayout(ImGuiID dockSpace) {
        ImGui::DockBuilderRemoveNode(dockSpace);
        ImGui::DockBuilderAddNode(dockSpace, ImGuiDockNodeFlags_DockSpace);
        const ImGuiViewport *main = ImGui::GetMainViewport();
        ImGui::DockBuilderSetNodeSize(dockSpace, main->WorkSize);
        std::map<DockSlot, ImGuiID> nodes;
        ImGuiID center = dockSpace;
        for (const DockSlot slot : {DockSlot::Left, DockSlot::Right, DockSlot::Bottom}) {
            const bool used = [&] {
                for (std::size_t i = 0; i < panels.Count(); ++i) {
                    if (panels.At(i).Spec().slot == slot) {
                        return true;
                    }
                }
                return false;
            }();
            if (used) {
                const float ratio = slot == DockSlot::Bottom ? kBottomDockRatio : kSideDockRatio;
                nodes[slot] = ImGui::DockBuilderSplitNode(center, SlotDirection(slot), ratio, nullptr, &center);
            }
        }
        nodes[DockSlot::Center] = center;
        std::map<DockSlot, ImGuiID> firstTab;
        for (std::size_t i = 0; i < panels.Count(); ++i) {
            const PanelSpec &panel = panels.At(i).Spec();
            const std::string window = PanelRegistry::WindowName(panel);
            ImGui::DockBuilderDockWindow(window.c_str(), nodes[panel.slot]);
            // ImGui's tab ID for a window: "#TAB" in the window's ID stack (ImGuiWindow's constructor).
            firstTab.try_emplace(panel.slot, ImHashStr(kImGuiTabIdName, 0, ImHashStr(window.c_str())));
        }
        // Panels sharing a slot open on the first one added (the program's order), not on whichever ImGui picks.
        for (const auto &[slot, tab] : firstTab) {
            if (ImGuiDockNode *node = ImGui::DockBuilderGetNode(nodes[slot])) {
                node->SelectedTabId = tab;
            }
        }
        ImGui::DockBuilderFinish(dockSpace);
    }

    void DrawPanels() {
        for (std::size_t i = 0; i < panels.Count(); ++i) {
            Panel &panel = panels.At(i);
            const PanelSpec &panelSpec = panel.Spec();
            if (!panels.IsOpen(panelSpec.id)) {
                continue;
            }
            for (auto it = pendingFloats.begin(); it != pendingFloats.end(); ++it) {
                if (it->id == panelSpec.id) {
                    ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
                    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->Pos + it->position, ImGuiCond_Always);
                    ImGui::SetNextWindowSize(it->size, ImGuiCond_Always);
                    pendingFloats.erase(it);
                    break;
                }
            }
            bool open = true;
            // On the default layout's first frame no panel takes the focus as it appears, so each slot opens on the
            // tab the layout chose; later a panel opened from the menu comes to the front.
            const ImGuiWindowFlags flags =
                defaultLayoutThisFrame ? ImGuiWindowFlags_NoFocusOnAppearing : ImGuiWindowFlags_None;
            if (ImGui::Begin(PanelRegistry::WindowName(panelSpec).c_str(), &open, flags)) {
                panel.Draw();
                stats.panelsDrawn++;
            }
            ImGui::End();
            if (!open) {
                panels.SetOpen(panelSpec.id, false);
            }
        }
    }

    void SaveCurrent(std::string_view name) {
        size_t size = 0;
        const char *text = ImGui::SaveIniSettingsToMemory(&size);
        if (Core::Result<void> saved = layouts.Save(name, std::string_view(text, size)); !saved) {
            RUNIC_LOG_WARNING("RUNIC: editor: {}", saved.GetError().message);
        }
    }

    // Where a point of the main window is to the OS (the title bar's hit test).
    Window::HitTestResult HitTest(float x, float y) const {
        const ImVec2 size = displaySize;
        const bool left = x < kResizeBorderPx;
        const bool right = x > size.x - kResizeBorderPx;
        const bool top = y < kResizeBorderPx;
        const bool bottom = y > size.y - kResizeBorderPx;
        if (top && left) {
            return Window::HitTestResult::ResizeTopLeft;
        }
        if (top && right) {
            return Window::HitTestResult::ResizeTopRight;
        }
        if (bottom && left) {
            return Window::HitTestResult::ResizeBottomLeft;
        }
        if (bottom && right) {
            return Window::HitTestResult::ResizeBottomRight;
        }
        if (left) {
            return Window::HitTestResult::ResizeLeft;
        }
        if (right) {
            return Window::HitTestResult::ResizeRight;
        }
        if (top) {
            return Window::HitTestResult::ResizeTop;
        }
        if (bottom) {
            return Window::HitTestResult::ResizeBottom;
        }
        if (y < titleBarHeight && x >= dragMinX && x < dragMaxX) {
            return Window::HitTestResult::Draggable;
        }
        return Window::HitTestResult::Normal;
    }
    ImVec2 displaySize{}; // the main window's, last frame (read by the hit test outside ImGui's frame)
};

EditorUILayer::EditorUILayer(EditorUILayerSpec spec)
    : Layer(std::string(kEditorUILayerName)), m_Impl(std::make_unique<Impl>(std::move(spec))) {}

EditorUILayer::~EditorUILayer() { OnDetach(); }

PanelRegistry &EditorUILayer::Panels() noexcept { return m_Impl->panels; }
LayoutStore &EditorUILayer::Layouts() noexcept { return m_Impl->layouts; }
const Theme &EditorUILayer::CurrentTheme() const noexcept { return m_Impl->theme; }

void EditorUILayer::SetTheme(const Theme &theme) {
    m_Impl->theme = theme;
    m_Impl->themeChanged = true;
}

Renderer::RenderDevice *EditorUILayer::Device() noexcept { return m_Impl->device.get(); }
Renderer::ScreenId EditorUILayer::MainScreen() const noexcept { return m_Impl->mainScreen; }

std::uint64_t EditorUILayer::ShowTexture(Renderer::TextureId texture) {
    return m_Impl->renderer ? m_Impl->renderer->Show(texture) : ImTextureID_Invalid;
}

void EditorUILayer::ForgetTexture(std::uint64_t shown) {
    if (m_Impl->renderer) {
        m_Impl->renderer->Forget(shown);
    }
}

Core::Result<void> EditorUILayer::SaveLayout(std::string_view name) {
    Impl &impl = *m_Impl;
    if (impl.context == nullptr) {
        return Core::Fail("the editor's shell is not attached");
    }
    Impl::Current current(impl.context);
    size_t size = 0;
    const char *text = ImGui::SaveIniSettingsToMemory(&size);
    return impl.layouts.Save(name, std::string_view(text, size));
}

Core::Result<void> EditorUILayer::LoadLayout(std::string_view name) {
    Core::Result<std::string> layout = m_Impl->layouts.Load(name);
    if (!layout) {
        return Core::Fail(layout.GetError().message);
    }
    m_Impl->pendingLayout = std::move(layout).Value();
    m_Impl->defaultLayoutWanted = false;
    return {};
}

void EditorUILayer::FloatPanel(std::string_view id, float x, float y, float width, float height) {
    m_Impl->pendingFloats.push_back({std::string(id), ImVec2(x, y), ImVec2(width, height)});
}

void EditorUILayer::AddMenuItem(std::string path, std::function<void()> action) {
    m_Impl->menuItems.emplace_back(std::move(path), std::move(action));
}

const EditorFrameStats &EditorUILayer::LastFrame() const noexcept { return m_Impl->stats; }
bool EditorUILayer::MultiViewportActive() const noexcept { return m_Impl->multiViewport; }
bool EditorUILayer::CustomTitleBarActive() const noexcept { return m_Impl->customTitleBar; }

Core::Result<void> EditorUILayer::OnAttach(Application::LayerContext &context) {
    Impl &impl = *m_Impl;
    impl.layers = &context;
    if (impl.context != nullptr) {
        return {};
    }
    Impl::Current current(nullptr); // restores the caller's context, whatever happens below
    impl.context = ImGui::CreateContext();
    ImGui::SetCurrentContext(impl.context);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr; // layouts are saved by name, per user (LayoutStore)
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.BackendRendererName = kBackendName;
    io.BackendRendererUserData = &impl;
    // ImGui 1.92's texture protocol: the renderer creates, updates and destroys ImGui's textures.
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    impl.LoadFonts();

    impl.window = impl.spec.window != nullptr ? impl.spec.window->GetWindow() : nullptr;
    if (impl.window != nullptr) {
        Renderer::RenderDeviceSpec deviceSpec;
        deviceSpec.applicationName = impl.spec.applicationName;
        deviceSpec.window = impl.window;
        deviceSpec.validation = impl.spec.validation;
        Core::Result<std::unique_ptr<Renderer::RenderDevice>> device = Renderer::RenderDevice::Create(deviceSpec);
        if (!device) {
            ImGui::DestroyContext(impl.context);
            impl.context = nullptr;
            return Core::Fail("the editor needs a Vulkan GPU: " + device.GetError().message);
        }
        impl.device = std::move(device).Value();
        Core::Result<Renderer::ScreenId> screen = impl.device->CreateScreen(*impl.window);
        if (!screen) {
            impl.device.reset();
            ImGui::DestroyContext(impl.context);
            impl.context = nullptr;
            return Core::Fail(screen.GetError().message);
        }
        impl.mainScreen = screen.Value();
        impl.renderer.emplace(*impl.device);
        if (Core::Result<void> ready = impl.renderer->Initialize(); !ready) {
            impl.renderer.reset();
            impl.device->FreeScreen(impl.mainScreen);
            impl.device.reset();
            ImGui::DestroyContext(impl.context);
            impl.context = nullptr;
            return ready;
        }

        // ImGui's SDL3 backend reads SDL's events through the window's hook, before the window turns them into
        // AppEvents; it opens the viewports' windows itself.
        auto *native = static_cast<SDL_Window *>(impl.window->NativeHandle());
        impl.platformBackend = ImGui_ImplSDL3_InitForVulkan(native);
        ImGuiContext *editorContext = impl.context;
        impl.window->SetNativeEventHook([editorContext](Window::NativeEvent event) {
            Impl::Current eventContext(editorContext);
            ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event *>(event));
        });
        if (impl.spec.multiViewport && (io.BackendFlags & ImGuiBackendFlags_PlatformHasViewports) != 0) {
            io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasViewports;
            ImGuiPlatformIO &platform = ImGui::GetPlatformIO();
            platform.Renderer_CreateWindow = &Impl::CreateViewportScreen;
            platform.Renderer_DestroyWindow = &Impl::DestroyViewportScreen;
            impl.multiViewport = true;
        }
        if (impl.spec.customTitleBar) {
            Impl *self = &impl;
            impl.customTitleBar =
                static_cast<bool>(impl.window->SetHitTest([self](float x, float y) { return self->HitTest(x, y); }));
        }
        RUNIC_LOG_INFO("RUNIC: editor: video driver {}, panels in their own windows {}, own title bar {}",
                       impl.window->VideoDriverName(), impl.multiViewport ? "on" : "off",
                       impl.customTitleBar ? "on" : "off");
    }

    // The user's default layout, or the panels in their slots.
    if (Core::Result<std::string> saved = impl.layouts.Load(kDefaultLayoutName); saved) {
        impl.pendingLayout = std::move(saved).Value();
    } else {
        impl.defaultLayoutWanted = true;
    }
    return {};
}

void EditorUILayer::OnDetach() {
    Impl &impl = *m_Impl;
    if (impl.context == nullptr) {
        return;
    }
    {
        Impl::Current current(impl.context);
        impl.SaveCurrent(kDefaultLayoutName);
        if (impl.window != nullptr) {
            impl.window->SetNativeEventHook({});
            if (impl.customTitleBar) {
                static_cast<void>(impl.window->SetHitTest({}));
            }
        }
        for (std::size_t i = 0; i < impl.panels.Count(); ++i) {
            impl.panels.At(i).ReleaseDeviceResources();
        }
        ImGui::DestroyPlatformWindows(); // frees the viewports' screens
        if (impl.renderer) {
            impl.renderer->DestroyTextures(ImGui::GetPlatformIO().Textures);
            impl.renderer.reset();
        }
        if (impl.platformBackend) {
            ImGui_ImplSDL3_Shutdown();
            impl.platformBackend = false;
        }
        if (impl.device) {
            RUNIC_LOG_INFO("RUNIC: renderer: {} frames drawn", impl.device->FramesDrawn());
            const Renderer::ValidationReport report = impl.device->ValidationMessages();
            if (report.errors > 0 || report.warnings > 0) {
                RUNIC_LOG_WARNING("RUNIC: renderer: validation reported {} errors and {} warnings", report.errors,
                                  report.warnings);
            }
            impl.device->FreeScreen(impl.mainScreen);
            impl.device.reset();
        }
        ImGuiIO &io = ImGui::GetIO();
        io.BackendRendererUserData = nullptr;
        io.BackendRendererName = nullptr;
        io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasViewports);
    }
    ImGui::DestroyContext(impl.context);
    impl.context = nullptr;
    impl.layers = nullptr;
    impl.window = nullptr;
    impl.multiViewport = false;
    impl.customTitleBar = false;
}

void EditorUILayer::OnEvent(Application::AppEvent &event) {
    Impl &impl = *m_Impl;
    if (impl.context == nullptr) {
        return;
    }
    // ImGui saw SDL's event through the hook; what it uses stops here.
    Impl::Current current(impl.context);
    const ImGuiIO &io = ImGui::GetIO();
    const bool mouse = event.As<Application::MouseMoveEvent>() != nullptr ||
                       event.As<Application::MouseButtonEvent>() != nullptr ||
                       event.As<Application::MouseWheelEvent>() != nullptr;
    const bool keyboard = event.As<Application::KeyEvent>() != nullptr ||
                          event.As<Application::TextInputEvent>() != nullptr ||
                          event.As<Application::TextEditingEvent>() != nullptr;
    if ((mouse && io.WantCaptureMouse) || (keyboard && io.WantCaptureKeyboard)) {
        event.handled = true;
    }
}

void EditorUILayer::OnUpdate(const Application::FrameTime &time) {
    Impl &impl = *m_Impl;
    impl.stats = {};
    impl.frameUploaded = false;
    if (impl.context == nullptr) {
        return;
    }
    Impl::Current current(impl.context);
    ImGuiIO &io = ImGui::GetIO();
    if (impl.pendingLayout) {
        ImGui::LoadIniSettingsFromMemory(impl.pendingLayout->data(), impl.pendingLayout->size());
        impl.pendingLayout.reset();
    }
    if (impl.themeChanged) {
        Detail::ApplyTheme(impl.theme, ImGui::GetStyle());
        impl.themeChanged = false;
    }
    if (impl.platformBackend) {
        ImGui_ImplSDL3_NewFrame();
    } else {
        const float seconds = std::chrono::duration<float>(time.delta).count();
        io.DeltaTime = seconds > 0.0f ? seconds : kFirstFrameSeconds;
        io.DisplaySize = kHeadlessDisplaySize;
    }
    ImGui::NewFrame();
    impl.displaySize = io.DisplaySize;
    impl.DrawTitleBar();

    const ImGuiID dockSpace = ImGui::GetID(kDockSpaceName);
    impl.defaultLayoutThisFrame = impl.defaultLayoutWanted;
    if (impl.defaultLayoutWanted) {
        impl.BuildDefaultLayout(dockSpace);
        impl.defaultLayoutWanted = false;
    }
    ImGui::PushStyleColor(ImGuiCol_WindowBg,
                          Detail::ToImGui(impl.theme.colors[static_cast<std::size_t>(ThemeColor::WindowBackground)]));
    ImGui::DockSpaceOverViewport(dockSpace, ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);
    ImGui::PopStyleColor();
    impl.DrawPanels();

    ImGui::Render();
    if (impl.multiViewport) {
        ImGui::UpdatePlatformWindows();
    }
    const ImGuiPlatformIO &platform = ImGui::GetPlatformIO();
    impl.stats.viewports = static_cast<std::uint32_t>(platform.Viewports.Size);
    for (const ImGuiViewport *viewport : platform.Viewports) {
        if (viewport != ImGui::GetMainViewport() && impl.viewportScreens.contains(viewport->ID)) {
            impl.stats.ownWindows++;
        }
    }
    // Every viewport's vertices go to the GPU now: the device takes uploads only while no list is open.
    if (impl.renderer) {
        std::vector<ImDrawData *> viewports;
        for (ImGuiViewport *viewport : platform.Viewports) {
            if (viewport->DrawData != nullptr) {
                viewports.push_back(viewport->DrawData);
            }
        }
        impl.frameUploaded = impl.renderer->Upload(&ImGui::GetPlatformIO().Textures, viewports);
    }
}

void EditorUILayer::OnRender() {
    Impl &impl = *m_Impl;
    if (impl.context == nullptr || !impl.device) {
        return;
    }
    Impl::Current current(impl.context);
    const Renderer::ClearColor clear = impl.theme.colors[static_cast<std::size_t>(ThemeColor::WindowBackground)];
    const auto draw = [&](Renderer::ScreenId screen, const ImDrawData *data) {
        if (!impl.device->PrepareScreen(screen)) {
            return; // minimized, or the swapchain is being rebuilt
        }
        const Renderer::DrawListId list = impl.device->DrawListBeginForScreen(screen, clear);
        if (impl.frameUploaded && data != nullptr) {
            const Detail::ImGuiDeviceRenderer::Drawn drawn =
                impl.renderer->Render(*data, list, impl.device->GetScreenInfo(screen).format);
            impl.stats.drawCommands += drawn.commands;
        }
        impl.device->DrawListEnd();
    };
    for (ImGuiViewport *viewport : ImGui::GetPlatformIO().Viewports) {
        if (viewport == ImGui::GetMainViewport()) {
            draw(impl.mainScreen, viewport->DrawData);
        } else if (const auto found = impl.viewportScreens.find(viewport->ID); found != impl.viewportScreens.end()) {
            draw(found->second.screen, viewport->DrawData);
        }
    }
    impl.device->SwapBuffers();
}

} // namespace Runic::EditorUI
