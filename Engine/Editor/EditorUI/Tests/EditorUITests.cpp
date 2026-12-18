// EDT-1's acceptance tests without a GPU: the theme file and its tokens, every panel taking the theme, the panel
// registry, the layouts saved per user, and the shell docking panels and saving the layout (the shell runs headless:
// ImGui frames with no window and no drawing). The on-screen tests are in EditorOnScreenTests.cpp, the OS windows of
// dragged-out panels in RunicEditor's CTest programs.runic_editor_viewports.

#include "CommandLine.hpp"
#include "DockLayouts.hpp"
#include "EditorExtensions.hpp"
#include "EditorIcons.hpp"
#include "EditorPanel.hpp"
#include "EditorTheme.hpp"
#include "EditorUILayer.hpp"

#include <gtest/gtest.h>
#include <imgui.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::EditorUI;

namespace {

constexpr int kSettleFrames = 4; // ImGui lays a new dock space out over a few frames

// A context whose stack has no host.
class TestContext final : public Application::LayerContext {
  public:
    const Application::CommandLine &Command() const override { return m_Command; }
    std::uint64_t FramesRun() const override { return 0; }
    void PostEvent(const Application::AppEvent &) override {}
    void RequestStop(int) override {}
    Core::Result<void> PostToMainThread(Core::Task) override { return {}; }
    void PushLayer(std::unique_ptr<Application::Layer>) override {}
    void PushOverlay(std::unique_ptr<Application::Layer>) override {}
    void PopLayer(const Application::Layer &) override {}
    void ReplaceLayer(const Application::Layer &, std::unique_ptr<Application::Layer>) override {}
    void ForEachLayer(const std::function<void(Application::Layer &)> &) override {}

  private:
    Application::CommandLine m_Command;
};

// What a panel saw while it drew.
struct Seen {
    int draws = 0;
    int releases = 0;
    bool docked = false;
    unsigned dockId = 0;
    ImVec4 background{};
    ImVec4 text{};
    float frameRounding = -1.0f;
    float fontSize = 0.0f;
};

class RecordingPanel final : public Panel {
  public:
    RecordingPanel(std::string id, std::string title, Seen &seen, DockSlot slot = DockSlot::Center) : m_Seen(seen) {
        m_Spec.id = std::move(id);
        m_Spec.title = std::move(title);
        m_Spec.icon = kIconBox;
        m_Spec.slot = slot;
    }
    const PanelSpec &Spec() const override { return m_Spec; }
    void ReleaseDeviceResources() override { ++m_Seen.releases; }
    void Draw() override {
        ++m_Seen.draws;
        m_Seen.docked = ImGui::IsWindowDocked();
        m_Seen.dockId = ImGui::GetWindowDockID();
        m_Seen.background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
        m_Seen.text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        m_Seen.frameRounding = ImGui::GetStyle().FrameRounding;
        m_Seen.fontSize = ImGui::GetFontSize();
        ImGui::TextUnformatted("engine:test_panel");
    }

  private:
    PanelSpec m_Spec;
    Seen &m_Seen;
};

std::filesystem::path TempFolder(const char *name) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "runic_editorui_tests" / name;
    std::filesystem::remove_all(folder);
    return folder;
}

void RunFrames(EditorUILayer &layer, int frames) {
    for (int i = 0; i < frames; ++i) {
        Application::FrameTime time;
        time.frame = static_cast<std::uint64_t>(i);
        layer.OnUpdate(time);
        layer.OnRender();
    }
}

bool Near(const ImVec4 &a, const Math::Vec4 &b) {
    constexpr float kTolerance = 1.0f / 512.0f;
    return std::abs(a.x - b.x) < kTolerance && std::abs(a.y - b.y) < kTolerance && std::abs(a.z - b.z) < kTolerance &&
           std::abs(a.w - b.w) < kTolerance;
}

} // namespace

// ---- the theme ---------------------------------------------------------------------------------------------------

TEST(EditorTheme, TheDarkThemeIsImGuisDarkStyle) {
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::StyleColorsDark();
    const ImGuiStyle &style = ImGui::GetStyle();
    const Theme dark = DarkTheme();
    EXPECT_TRUE(Near(style.Colors[ImGuiCol_Text], dark.colors[static_cast<std::size_t>(ThemeColor::Text)]));
    EXPECT_TRUE(
        Near(style.Colors[ImGuiCol_WindowBg], dark.colors[static_cast<std::size_t>(ThemeColor::WindowBackground)]));
    EXPECT_TRUE(Near(style.Colors[ImGuiCol_Button], dark.colors[static_cast<std::size_t>(ThemeColor::Button)]));
    EXPECT_TRUE(
        Near(style.Colors[ImGuiCol_TabSelected], dark.colors[static_cast<std::size_t>(ThemeColor::TabSelected)]));
    ImGui::DestroyContext(context);
    EXPECT_NE(LightTheme().colors[static_cast<std::size_t>(ThemeColor::WindowBackground)],
              dark.colors[static_cast<std::size_t>(ThemeColor::WindowBackground)]);
}

TEST(EditorTheme, StoneIsTheDefaultWithBeardedMonokaiStonesColors) {
    const Theme stone = StoneTheme();
    EXPECT_EQ(stone.name, "stone");
    // Bearded Theme Monokai Stone's base #2A2D33 under the panels, its green for the check marks.
    EXPECT_EQ(stone.colors[static_cast<std::size_t>(ThemeColor::PanelBackground)],
              Math::Vec4(0x2A / 255.0f, 0x2D / 255.0f, 0x33 / 255.0f, 1.0f));
    EXPECT_EQ(stone.colors[static_cast<std::size_t>(ThemeColor::CheckMark)], MonokaiAccents().green);
    EXPECT_EQ(EditorUILayerSpec{}.theme.name, "stone");
    const auto fromFile = ParseTheme(R"({"base": "stone", "colors": {"text": "#FFFFFF"}})");
    ASSERT_TRUE(fromFile) << fromFile.GetError().message;
    EXPECT_EQ(fromFile.Value().colors[static_cast<std::size_t>(ThemeColor::PanelBackground)],
              stone.colors[static_cast<std::size_t>(ThemeColor::PanelBackground)]);
}

TEST(EditorTheme, EveryTokenHasItsOwnKey) {
    std::map<std::string, int> keys;
    for (std::size_t i = 0; i < kThemeColorCount; ++i) {
        const std::string key(ThemeColorKey(static_cast<ThemeColor>(i)));
        EXPECT_FALSE(key.empty());
        EXPECT_EQ(keys[key]++, 0) << key;
    }
    EXPECT_EQ(ThemeColorKey(ThemeColor::WindowBackground), "window_background");
}

TEST(EditorTheme, AFileChangesOnlyTheTokensItLists) {
    const auto theme = ParseTheme(R"({
        "base": "light",
        "name": "engine:test_theme",
        "colors": { "text": "#102030", "accent": "#FF000080" },
        "rounding": { "frame": 4, "window": 6 },
        "spacing": { "item_spacing": [10, 5], "scrollbar": 12 },
        "borders": { "frame": 1 },
        "fonts": { "size": 16, "icon_size": 15 }
    })");
    ASSERT_TRUE(theme) << theme.GetError().message;
    const Theme &t = theme.Value();
    const Theme light = LightTheme();
    EXPECT_EQ(t.name, "engine:test_theme");
    EXPECT_EQ(t.colors[static_cast<std::size_t>(ThemeColor::Text)],
              Math::Vec4(0x10 / 255.0f, 0x20 / 255.0f, 0x30 / 255.0f, 1.0f));
    EXPECT_EQ(t.colors[static_cast<std::size_t>(ThemeColor::Accent)], Math::Vec4(1.0f, 0.0f, 0.0f, 128 / 255.0f));
    EXPECT_EQ(t.colors[static_cast<std::size_t>(ThemeColor::Button)],
              light.colors[static_cast<std::size_t>(ThemeColor::Button)]); // not listed: the base's
    EXPECT_EQ(t.frameRounding, 4.0f);
    EXPECT_EQ(t.windowRounding, 6.0f);
    EXPECT_EQ(t.tabRounding, light.tabRounding);
    EXPECT_EQ(t.itemSpacing, Math::Vec2(10.0f, 5.0f));
    EXPECT_EQ(t.scrollbarSize, 12.0f);
    EXPECT_EQ(t.frameBorder, 1.0f);
    EXPECT_EQ(t.fontSizePx, 16.0f);
    EXPECT_EQ(t.iconSizePx, 15.0f);
}

TEST(EditorTheme, AFileThatCannotBeReadSaysWhereItIsWrong) {
    const auto message = [](std::string_view json) {
        const auto theme = ParseTheme(json);
        return theme ? std::string("read") : theme.GetError().message;
    };
    EXPECT_NE(message("{ not json").find("not JSON"), std::string::npos);
    EXPECT_EQ(message(R"({"colors": {"text": "red"}})"), "colors.text: \"red\" is not #RRGGBB or #RRGGBBAA");
    EXPECT_EQ(message(R"({"colors": {"glow": "#FFFFFF"}})"), "colors.glow: not a color token");
    EXPECT_EQ(message(R"({"rounding": {"frame": -1}})"), "rounding.frame: below zero");
    EXPECT_EQ(message(R"({"base": "sepia"})"), "base: \"sepia\" is not stone, dark or light");
    EXPECT_EQ(message(R"({"margins": {}})"), "margins: not a theme key");
    EXPECT_EQ(message(R"({"spacing": {"item_spacing": [1]}})"), "spacing.item_spacing: not two numbers");
}

TEST(EditorTheme, LoadsAThemeFile) {
    const std::filesystem::path folder = TempFolder("theme");
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "theme.json") << R"({"base": "dark", "rounding": {"tab": 2}})";
    const auto theme = LoadTheme(folder / "theme.json");
    ASSERT_TRUE(theme) << theme.GetError().message;
    EXPECT_EQ(theme.Value().tabRounding, 2.0f);
    const auto missing = LoadTheme(folder / "missing.json");
    ASSERT_FALSE(missing);
    EXPECT_NE(missing.GetError().message.find("missing.json"), std::string::npos);
}

// ---- panels and layouts ------------------------------------------------------------------------------------------

TEST(PanelRegistry, APanelIsFoundByItsIdAndNamedForImGui) {
    PanelRegistry panels;
    Seen seen;
    ASSERT_TRUE(panels.Emplace<RecordingPanel>("engine:test_a", "Alpha", seen));
    EXPECT_FALSE(panels.Emplace<RecordingPanel>("engine:test_a", "Again", seen)); // taken
    EXPECT_FALSE(panels.Emplace<RecordingPanel>("NoNamespace", "Bad", seen));
    EXPECT_EQ(panels.Count(), 1u);
    ASSERT_NE(panels.Find("engine:test_a"), nullptr);
    EXPECT_TRUE(panels.IsOpen("engine:test_a"));
    panels.SetOpen("engine:test_a", false);
    EXPECT_FALSE(panels.IsOpen("engine:test_a"));
    const std::string name = PanelRegistry::WindowName(panels.At(0).Spec());
    EXPECT_NE(name.find("Alpha###engine:test_a"), std::string::npos);
    EXPECT_EQ(name.rfind("\xEE\x81\xA1", 0), 0u); // U+E061, the box icon, in UTF-8
}

TEST(LayoutStore, SavesLoadsAndListsLayoutsByName) {
    const LayoutStore store(TempFolder("layouts"));
    ASSERT_TRUE(store.Save("scene", "[Docking][Data]\n"));
    ASSERT_TRUE(store.Save("ai-tools", "x"));
    EXPECT_FALSE(store.Save("Not A Name", "x"));
    const auto loaded = store.Load("scene");
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded.Value(), "[Docking][Data]\n");
    EXPECT_FALSE(store.Load("animation"));
    EXPECT_EQ(store.Names(), (std::vector<std::string>{"ai-tools", "scene"}));
    EXPECT_TRUE(std::filesystem::exists(store.Folder() / "scene.ini"));
}

TEST(LayoutStore, TheUsersFolderIsOutsideTheProject) {
    const std::filesystem::path folder = UserEditorFolder();
    EXPECT_FALSE(folder.empty());
    EXPECT_EQ(folder.filename(), "RunicEditor");
}

// ---- the shell ---------------------------------------------------------------------------------------------------

TEST(EditorShell, EveryPanelTakesTheTheme) {
    Theme theme = DarkTheme();
    theme.colors[static_cast<std::size_t>(ThemeColor::PanelBackground)] = Math::Vec4(0.1f, 0.2f, 0.3f, 1.0f);
    theme.colors[static_cast<std::size_t>(ThemeColor::WindowBackground)] = Math::Vec4(0.1f, 0.2f, 0.3f, 1.0f);
    theme.colors[static_cast<std::size_t>(ThemeColor::Text)] = Math::Vec4(0.9f, 0.8f, 0.7f, 1.0f);
    theme.frameRounding = 5.0f;
    theme.fontSizePx = 16.0f;
    EditorUILayerSpec spec;
    spec.theme = theme;
    spec.layoutFolder = TempFolder("theme_shell");
    EditorUILayer layer(spec);
    Seen first;
    Seen second;
    // In two docks, so both are seen at once (tabs of one dock draw only the selected one).
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_first", "First", first));
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_second", "Second", second, DockSlot::Left));
    TestContext context;
    ASSERT_TRUE(layer.OnAttach(context));
    RunFrames(layer, kSettleFrames);
    for (const Seen *seen : {&first, &second}) {
        EXPECT_GT(seen->draws, 0);
        EXPECT_TRUE(Near(seen->background, theme.colors[static_cast<std::size_t>(ThemeColor::PanelBackground)]));
        EXPECT_TRUE(Near(seen->text, theme.colors[static_cast<std::size_t>(ThemeColor::Text)]));
        EXPECT_EQ(seen->frameRounding, 5.0f);
        EXPECT_EQ(seen->fontSize, 16.0f);
    }
    // A theme set while running reaches every panel from the next frame.
    Theme light = LightTheme();
    light.frameRounding = 2.0f;
    layer.SetTheme(light);
    RunFrames(layer, 1);
    EXPECT_EQ(first.frameRounding, 2.0f);
    EXPECT_EQ(second.frameRounding, 2.0f);
    layer.OnDetach();
}

TEST(EditorShell, DocksPanelsAndSavesTheLayout) {
    const std::filesystem::path folder = TempFolder("dock_shell");
    Seen a;
    Seen b;
    Seen c;
    unsigned dockOfA = 0;
    unsigned dockOfB = 0;
    {
        EditorUILayerSpec spec;
        spec.layoutFolder = folder;
        EditorUILayer layer(spec);
        ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_a", "A", a));
        ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_b", "B", b, DockSlot::Left));
        ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_c", "C", c, DockSlot::Bottom));
        TestContext context;
        ASSERT_TRUE(layer.OnAttach(context));
        RunFrames(layer, kSettleFrames);
        // The default layout docks every panel in the dock space.
        EXPECT_TRUE(a.docked);
        EXPECT_TRUE(b.docked);
        EXPECT_TRUE(c.docked);
        EXPECT_EQ(layer.LastFrame().panelsDrawn, 3u);
        dockOfA = a.dockId;
        dockOfB = b.dockId;
        ASSERT_TRUE(layer.SaveLayout("test_layout"));
        layer.OnDetach(); // also saves the default layout
    }
    EXPECT_TRUE(std::filesystem::exists(folder / "test_layout.ini"));
    EXPECT_TRUE(std::filesystem::exists(folder / std::string(std::string(kDefaultLayoutName) + ".ini")));

    // A new editor opens with the saved layout: the panels are where they were.
    Seen a2;
    Seen b2;
    Seen c2;
    EditorUILayerSpec spec;
    spec.layoutFolder = folder;
    EditorUILayer layer(spec);
    // Every panel in the center this time: the saved layout, not the slots, places them.
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_a", "A", a2));
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_b", "B", b2));
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_c", "C", c2));
    TestContext context;
    ASSERT_TRUE(layer.OnAttach(context));
    ASSERT_TRUE(layer.LoadLayout("test_layout"));
    RunFrames(layer, kSettleFrames);
    EXPECT_TRUE(a2.docked);
    EXPECT_EQ(a2.dockId, dockOfA);
    EXPECT_EQ(b2.dockId, dockOfB);
    EXPECT_NE(a2.dockId, b2.dockId);
    EXPECT_FALSE(layer.LoadLayout("no_such_layout"));
    layer.OnDetach();
}

TEST(EditorShell, AFloatedPanelLeavesTheDockSpace) {
    Seen a;
    EditorUILayerSpec spec;
    spec.layoutFolder = TempFolder("float_shell");
    EditorUILayer layer(spec);
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_a", "A", a));
    TestContext context;
    ASSERT_TRUE(layer.OnAttach(context));
    RunFrames(layer, kSettleFrames);
    EXPECT_TRUE(a.docked);
    layer.FloatPanel("engine:test_a", 100.0f, 100.0f, 300.0f, 200.0f);
    RunFrames(layer, kSettleFrames);
    EXPECT_FALSE(a.docked);
    EXPECT_FALSE(layer.MultiViewportActive()); // no window: no OS windows
    EXPECT_EQ(layer.LastFrame().ownWindows, 0u);
    layer.OnDetach();
}

TEST(EditorShell, AClosedPanelIsNotDrawnAndTheMenuItemsRun) {
    Seen a;
    EditorUILayerSpec spec;
    spec.layoutFolder = TempFolder("menu_shell");
    EditorUILayer layer(spec);
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_a", "A", a));
    layer.AddMenuItem("File/engine:test_item", [] {});
    TestContext context;
    ASSERT_TRUE(layer.OnAttach(context));
    layer.Panels().SetOpen("engine:test_a", false);
    RunFrames(layer, 2);
    EXPECT_EQ(a.draws, 0);
    EXPECT_EQ(layer.LastFrame().panelsDrawn, 0u);
    layer.OnDetach();
}

TEST(EditorShell, PanelsReleaseTheirDeviceResourcesWhenTheShellDetaches) {
    Seen a;
    EditorUILayerSpec spec;
    spec.layoutFolder = TempFolder("release_shell");
    EditorUILayer layer(spec);
    ASSERT_TRUE(layer.Panels().Emplace<RecordingPanel>("engine:test_a", "A", a));
    TestContext context;
    ASSERT_TRUE(layer.OnAttach(context));
    RunFrames(layer, 1);
    EXPECT_EQ(a.releases, 0);
    layer.OnDetach();
    EXPECT_EQ(a.releases, 1);
}

// An extension registered at static initialization, as a game's linked Editor module registers itself.
namespace {
Seen gExtensionPanel;
void AddTestExtension(EditorUILayer &shell) {
    EXPECT_TRUE(shell.Panels().Emplace<RecordingPanel>("engine:test_extension", "Extension", gExtensionPanel));
}
RUNIC_EDITOR_EXTENSION(kTestExtension, "engine:test_extension", AddTestExtension)
} // namespace

TEST(EditorShell, ALinkedExtensionAddsItsPanelsToTheShell) {
    bool listed = false;
    for (const EditorExtension &extension : EditorExtensions()) {
        listed = listed || extension.name == "engine:test_extension";
    }
    EXPECT_TRUE(listed);

    EditorUILayerSpec spec;
    spec.layoutFolder = TempFolder("extension_shell");
    EditorUILayer layer(spec);
    EXPECT_EQ(AddEditorExtensions(layer), EditorExtensions().size());
    ASSERT_NE(layer.Panels().Find("engine:test_extension"), nullptr);
    TestContext context;
    ASSERT_TRUE(layer.OnAttach(context));
    RunFrames(layer, 2);
    EXPECT_GT(gExtensionPanel.draws, 0);
    layer.OnDetach();
}
