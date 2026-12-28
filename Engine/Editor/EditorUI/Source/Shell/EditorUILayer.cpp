// See EditorUILayer.hpp. ImGui's own frame loop with its SDL3 platform backend (fed through the window's native event
// hook) and the RenderDevice as the renderer: the main window and every viewport ImGui opens get a screen each.

#include "EditorUILayer.hpp"

#include "Backend/ImGuiDeviceRenderer.hpp"
#include "EditorIcons.hpp"
#include "Log.hpp"
#include "Shell/RunicMark.hpp"
#include "Theme/ThemeStyle.hpp"
#include "Window.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

// The icon font compiled into the lucide::font library (cmake/Dependencies.cmake).
extern const unsigned char kRunicLucideFont[];
extern const std::size_t kRunicLucideFontSize;
// The text fonts compiled into inter::font and jetbrains_mono::font (cmake/Dependencies.cmake).
extern const unsigned char kRunicInterRegularFont[];
extern const std::size_t kRunicInterRegularFontSize;
extern const unsigned char kRunicInterSemiBoldFont[];
extern const std::size_t kRunicInterSemiBoldFontSize;
extern const unsigned char kRunicJetBrainsMonoFont[];
extern const std::size_t kRunicJetBrainsMonoFontSize;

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
constexpr const char *kImGuiTabIdName = "#TAB"; // ImGui 1.93.1 names a window's tab with it
constexpr float kTitleBarButtons = 3.0f;        // minimize, maximize, close
// The icons' codepoints, kept out of the text fonts so the merged icon font draws them (a zero ends the list).
constexpr ImWchar kIconRange[] = {static_cast<ImWchar>(kIconFirst), static_cast<ImWchar>(kIconLast), 0};
constexpr const char *kToolbarWindow = "##engine_toolbar";
constexpr float kToolbarPaddingPx = 5.0f;
constexpr float kTitleMenuPaddingPx = 10.0f;    // a menu label's room left and right
constexpr float kTitleEdgePx = 10.0f;           // between the mark and the window's edge, and around the title
constexpr float kMarkScale = 1.35f;             // the mark is this many font heights
constexpr float kMarkRounding = 0.22f;          // of its size
constexpr float kMarkCellPxAt64 = 6.0f;         // a letter cell in the 64-pixel icon (RunicMark.cpp)
constexpr float kLinePx = 1.0f;
constexpr float kHalf = 0.5f;
constexpr const char *kTitleJoin = " — ";
constexpr char kMenuSeparator = '/';
constexpr const char *kFileMenu = "File";
constexpr const char *kWindowMenu = "Window";
constexpr const char *kLayoutMenu = "Layout";
constexpr const char *kSaveLayoutItem = "Save as default";
constexpr const char *kResetLayoutItem = "Reset to the built-in layout";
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

// A viewport's OS window as the renderer sees it, and its screen (the window id the editor gave it).
struct ViewportScreen {
    std::unique_ptr<Window::Window> window;
    Renderer::WindowId screen = Renderer::kInvalidWindowId;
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
    Renderer::WindowId mainScreen = Renderer::kInvalidWindowId;
    // The frames the shell drew and swapped (the device's GetFramesDrawn is Godot's count, which also counts the frames
    // a swap chain's creation or resize flushes).
    std::uint64_t framesDrawn = 0;
    Renderer::WindowId nextViewportWindow = Renderer::kMainWindowId + 1; // the next ImGui window's id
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

    std::string documentTitle;
    ToolbarDraw toolbar;
    // File dialogs answer on any thread; their answers wait here for the next frame (shared: a dialog may answer
    // after the layer is gone).
    struct DialogAnswers {
        std::mutex mutex;
        std::vector<std::pair<FileDialogChosen, std::filesystem::path>> chosen;
    };
    std::shared_ptr<DialogAnswers> dialogAnswers = std::make_shared<DialogAnswers>();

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

    // The tool strip: a bar on the main viewport's top edge, so the dock space starts below it.
    void DrawToolbar() {
        if (!toolbar) {
            return;
        }
        constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollWithMouse;
        const ImVec4 background = Detail::ToImGui(theme.colors[static_cast<std::size_t>(ThemeColor::TitleBar)]);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, background);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kTitleEdgePx, kToolbarPaddingPx));
        if (ImGui::BeginViewportSideBar(kToolbarWindow, ImGui::GetMainViewport(), ImGuiDir_Up, kToolbarHeightPx,
                                        kFlags)) {
            toolbar();
            const ImVec2 min = ImGui::GetWindowPos();
            const ImVec2 max(min.x + ImGui::GetWindowWidth(), min.y + ImGui::GetWindowHeight());
            ImGui::GetWindowDrawList()->AddLine(ImVec2(min.x, max.y - kLinePx), ImVec2(max.x, max.y - kLinePx),
                                                ImGui::GetColorU32(ImGuiCol_Border), kLinePx);
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    }

    // Adds a font from the program's bytes (the atlas does not own them) at the theme's size.
    static ImFont *AddEmbeddedFont(const unsigned char *bytes, std::size_t size, float sizePx) {
        ImFontConfig config;
        config.FontDataOwnedByAtlas = false;
        config.SizePixels = sizePx;
        config.GlyphExcludeRanges = kIconRange; // the text fonts' own private-use glyphs would hide the icons
        return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(bytes), static_cast<int>(size),
                                                          sizePx, &config);
    }

    // The icons merged into the font added last: a title writes an icon as a character.
    void MergeIcons() const {
        ImFontConfig icons;
        icons.MergeMode = true;
        icons.FontDataOwnedByAtlas = false; // the bytes are the program's
        icons.GlyphMinAdvanceX = theme.iconSizePx;
        ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(kRunicLucideFont),
                                                   static_cast<int>(kRunicLucideFontSize), theme.iconSizePx, &icons);
    }

    // In Detail::k*FontIndex order: the text font (Inter unless the theme names a file), the heading font (Inter
    // SemiBold) and the monospace font (JetBrains Mono), each with the icons.
    void LoadFonts() {
        ImGuiIO &io = ImGui::GetIO();
        ImFont *font = nullptr;
        if (!theme.textFont.empty()) {
            ImFontConfig text;
            text.SizePixels = theme.fontSizePx;
            text.GlyphExcludeRanges = kIconRange;
            font = io.Fonts->AddFontFromFileTTF(theme.textFont.c_str(), theme.fontSizePx, &text);
            if (font == nullptr) {
                RUNIC_LOG_WARNING("RUNIC: editor: the theme's font {} cannot be read; Inter is used", theme.textFont);
            }
        }
        if (font == nullptr) {
            AddEmbeddedFont(kRunicInterRegularFont, kRunicInterRegularFontSize, theme.fontSizePx);
        }
        MergeIcons();
        AddEmbeddedFont(kRunicInterSemiBoldFont, kRunicInterSemiBoldFontSize, theme.fontSizePx);
        MergeIcons();
        AddEmbeddedFont(kRunicJetBrainsMonoFont, kRunicJetBrainsMonoFontSize, theme.fontSizePx);
        MergeIcons();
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
        const Renderer::WindowId id = impl.nextViewportWindow++;
        if (Core::Result<void> created = impl.device->WindowCreate(id, *entry.window); !created) {
            RUNIC_LOG_WARNING("RUNIC: editor: a panel's window has no screen: {}", created.GetError().message);
            return;
        }
        entry.screen = id;
        impl.viewportScreens.emplace(viewport->ID, std::move(entry));
    }

    static void DestroyViewportScreen(ImGuiViewport *viewport) {
        Impl &impl = From(viewport);
        if (const auto found = impl.viewportScreens.find(viewport->ID); found != impl.viewportScreens.end()) {
            impl.device->WindowDestroy(found->second.screen);
            impl.viewportScreens.erase(found);
        }
    }

    // ---- the frame ----

    // The title bar (VS Code's and Godot's shape): fixed at the top, in the theme's title color, with the Runic mark,
    // the menus, the open document's title in the middle and flat window buttons on the right, the close button red
    // when hovered. ImGui's main menu bar holds it, so the menus open as every other menu does.
    void DrawTitleBar() {
        const ImGuiStyle &style = ImGui::GetStyle();
        const float fontSize = ImGui::GetFontSize();
        const float verticalPadding = std::max(0.0f, (kTitleBarHeightPx - fontSize) * kHalf);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kTitleMenuPaddingPx, verticalPadding));
        ImGui::PushStyleColor(ImGuiCol_MenuBarBg, Color(ThemeColor::TitleBar));
        const bool open = ImGui::BeginMainMenuBar();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        if (!open) {
            return;
        }
        ImGuiWindow *bar = ImGui::GetCurrentWindow();
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const ImVec2 barMin = bar->Pos;
        const ImVec2 barMax = bar->Pos + bar->Size;
        titleBarHeight = bar->Size.y;

        // The mark: a green rounded square with the R.
        const float markSize = std::round(fontSize * kMarkScale);
        const ImVec2 markMin(barMin.x + kTitleEdgePx, barMin.y + std::round((bar->Size.y - markSize) * kHalf));
        DrawMark(draw, markMin, markSize);
        ImGui::SetCursorScreenPos(ImVec2(markMin.x + markSize + kTitleEdgePx, barMin.y));

        // Menus: their labels in the bar's own padding.
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kTitleMenuPaddingPx, verticalPadding));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kTitleMenuPaddingPx, style.ItemSpacing.y));
        const bool fileMenu = ImGui::BeginMenu(kFileMenu);
        ImGui::PopStyleVar(2);
        if (fileMenu) {
            DrawMenuItems(kFileMenu);
            if (ImGui::MenuItem(kQuitItem) && layers != nullptr) {
                layers->RequestStop(Application::kCleanExit);
            }
            ImGui::EndMenu();
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kTitleMenuPaddingPx, verticalPadding));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kTitleMenuPaddingPx, style.ItemSpacing.y));
        const bool windowMenu = ImGui::BeginMenu(kWindowMenu);
        ImGui::PopStyleVar(2);
        if (windowMenu) {
            for (std::size_t i = 0; i < panels.Count(); ++i) {
                const PanelSpec &panel = panels.At(i).Spec();
                const std::string label = panel.menu.empty() ? panel.title : panel.menu;
                bool panelOpen = panels.IsOpen(panel.id);
                if (ImGui::MenuItem(label.c_str(), nullptr, &panelOpen)) {
                    panels.SetOpen(panel.id, panelOpen);
                }
            }
            DrawMenuItems(kWindowMenu);
            ImGui::EndMenu();
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kTitleMenuPaddingPx, verticalPadding));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kTitleMenuPaddingPx, style.ItemSpacing.y));
        const bool layoutMenu = ImGui::BeginMenu(kLayoutMenu);
        ImGui::PopStyleVar(2);
        if (layoutMenu) {
            if (ImGui::MenuItem(kSaveLayoutItem)) {
                SaveCurrent(kDefaultLayoutName);
            }
            // Every panel back in its place of the built-in layout (a floating panel docks again); saved only by
            // "Save as default".
            if (ImGui::MenuItem(kResetLayoutItem)) {
                defaultLayoutWanted = true;
            }
            DrawMenuItems(kLayoutMenu);
            ImGui::EndMenu();
        }
        const float menusEnd = ImGui::GetCursorScreenPos().x;
        dragMinX = menusEnd - barMin.x;

        // The window's buttons, flat, the full height of the bar.
        const float buttonsWidth = customTitleBar ? kTitleBarButtonWidthPx * kTitleBarButtons : 0.0f;
        const float buttonsStart = barMax.x - buttonsWidth;
        dragMaxX = buttonsStart - barMin.x;
        if (customTitleBar) {
            const ImVec2 size(kTitleBarButtonWidthPx, bar->Size.y);
            if (WindowButton(draw, "##minimize", ImVec2(buttonsStart, barMin.y), size, kIconMinus, false)) {
                window->Minimize();
            }
            if (WindowButton(draw, "##maximize", ImVec2(buttonsStart + size.x, barMin.y), size,
                             window->IsMaximized() ? kIconMinimize : kIconMaximize, false)) {
                window->ToggleMaximized();
            }
            if (WindowButton(draw, "##close", ImVec2(buttonsStart + size.x * 2.0f, barMin.y), size, kIconX, true) &&
                layers != nullptr) {
                layers->RequestStop(Application::kCleanExit);
            }
        }

        // The title in the middle of the bar, when it fits between the menus and the buttons.
        const std::string title =
            documentTitle.empty() ? spec.applicationName : documentTitle + kTitleJoin + spec.applicationName;
        const ImVec2 titleSize = ImGui::CalcTextSize(title.c_str());
        float titleX = barMin.x + (bar->Size.x - titleSize.x) * kHalf;
        titleX = std::max(titleX, menusEnd + kTitleEdgePx);
        if (titleX + titleSize.x + kTitleEdgePx <= buttonsStart) {
            draw->AddText(ImVec2(titleX, barMin.y + (bar->Size.y - titleSize.y) * kHalf),
                          ImGui::GetColorU32(Color(ThemeColor::TextDisabled)), title.c_str());
        }
        // The line under the bar.
        draw->AddLine(ImVec2(barMin.x, barMax.y - kLinePx), ImVec2(barMax.x, barMax.y - kLinePx),
                      ImGui::GetColorU32(Color(ThemeColor::Border)), kLinePx);
        ImGui::EndMainMenuBar();
    }

    ImVec4 Color(ThemeColor token) const { return Detail::ToImGui(theme.colors[static_cast<std::size_t>(token)]); }

    void DrawMark(ImDrawList *draw, ImVec2 min, float size) const {
        const ThemeAccents accents = MonokaiAccents();
        draw->AddRectFilled(min, ImVec2(min.x + size, min.y + size), ImGui::GetColorU32(Detail::ToImGui(accents.green)),
                            size * kMarkRounding);
        const float cell = size / static_cast<float>(Detail::kMarkIconPx) * kMarkCellPxAt64;
        const float left = min.x + (size - cell * Detail::kMarkLetterColumns) * kHalf;
        const float top = min.y + (size - cell * Detail::kMarkLetterRows) * kHalf;
        const ImU32 letter = ImGui::GetColorU32(Color(ThemeColor::WindowBackground));
        for (std::uint32_t row = 0; row < Detail::kMarkLetterRows; ++row) {
            for (std::uint32_t column = 0; column < Detail::kMarkLetterColumns; ++column) {
                if (Detail::kMarkLetter[row][column] == '#') {
                    const ImVec2 a(left + cell * static_cast<float>(column), top + cell * static_cast<float>(row));
                    draw->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), letter);
                }
            }
        }
    }

    // A flat window button: nothing until hovered, then the theme's raised color (red for close).
    bool WindowButton(ImDrawList *draw, const char *id, ImVec2 min, ImVec2 size, char32_t icon, bool closes) const {
        ImGui::SetCursorScreenPos(min);
        const bool pressed = ImGui::InvisibleButton(id, size);
        if (ImGui::IsItemHovered()) {
            const ImVec4 hover = closes ? Detail::ToImGui(MonokaiAccents().red) : Color(ThemeColor::FrameHovered);
            draw->AddRectFilled(min, min + size, ImGui::GetColorU32(hover));
        }
        const std::string text = IconText(icon);
        const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
        draw->AddText(min + (size - textSize) * kHalf, ImGui::GetColorU32(Color(ThemeColor::Text)), text.c_str());
        return pressed;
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
Renderer::WindowId EditorUILayer::MainScreen() const noexcept { return m_Impl->mainScreen; }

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

void EditorUILayer::SetDocumentTitle(std::string title) { m_Impl->documentTitle = std::move(title); }

void EditorUILayer::SetToolbar(ToolbarDraw draw) {
    m_Impl->toolbar = std::move(draw);
    if (m_Impl->window != nullptr) {
        m_Impl->window->SetTitle(m_Impl->documentTitle.empty()
                                     ? m_Impl->spec.applicationName
                                     : m_Impl->documentTitle + kTitleJoin + m_Impl->spec.applicationName);
    }
}

bool EditorUILayer::ShowFileDialog(const Window::FileDialogSpec &spec, FileDialogChosen chosen) {
    if (m_Impl->window == nullptr) {
        return false;
    }
    std::shared_ptr<Impl::DialogAnswers> answers = m_Impl->dialogAnswers;
    m_Impl->window->ShowFileDialog(spec, [answers, chosen = std::move(chosen)](Window::FileDialogResult result) {
        if (!result.error.empty()) {
            RUNIC_LOG_WARNING("RUNIC: editor: the file dialog did not open: {}", result.error);
        }
        if (result.path) {
            const std::lock_guard lock(answers->mutex);
            answers->chosen.emplace_back(chosen, std::filesystem::path(*result.path));
        }
    });
    return true;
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
        impl.mainScreen = Renderer::kMainWindowId; // Create made the window's screen
        impl.renderer.emplace(*impl.device);
        if (Core::Result<void> ready = impl.renderer->Initialize(); !ready) {
            impl.renderer.reset();
            impl.mainScreen = Renderer::kInvalidWindowId;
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
        static_cast<void>(impl.window->SetIcon(Detail::RunicMarkIcon()));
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
            RUNIC_LOG_INFO("RUNIC: renderer: {} frames drawn", impl.framesDrawn);
            const Renderer::ValidationReport report = impl.device->ValidationMessages();
            if (report.errors > 0 || report.warnings > 0) {
                RUNIC_LOG_WARNING("RUNIC: renderer: validation reported {} errors and {} warnings", report.errors,
                                  report.warnings);
            }
            impl.mainScreen = Renderer::kInvalidWindowId;
            impl.device.reset(); // frees every window's screen and surface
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
    {
        // The file dialogs' answers, on the main thread before the frame's panels draw.
        std::vector<std::pair<FileDialogChosen, std::filesystem::path>> answered;
        {
            const std::lock_guard lock(impl.dialogAnswers->mutex);
            answered.swap(impl.dialogAnswers->chosen);
        }
        for (auto &[chosen, path] : answered) {
            chosen(path);
        }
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
    impl.DrawToolbar();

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
    const auto draw = [&](Renderer::WindowId screen, const ImDrawData *data) {
        if (!impl.device->ScreenPrepareForDrawing(screen)) {
            return; // minimized, or the swapchain is being rebuilt
        }
        const Renderer::DrawListId list = impl.device->DrawListBeginForScreen(screen, clear);
        if (impl.frameUploaded && data != nullptr) {
            const Detail::ImGuiDeviceRenderer::Drawn drawn =
                impl.renderer->Render(*data, list, impl.device->ScreenGetFramebufferFormat(screen));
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
    impl.device->SwapBuffers(Renderer::kPresentScreens);
    impl.framesDrawn++;
}

} // namespace Runic::EditorUI
