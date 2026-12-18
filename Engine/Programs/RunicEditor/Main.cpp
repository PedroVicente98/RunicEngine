// RunicEditor: the Engine's editor (RunicDocs › Standalone runtime and editor › The editor), an ImGui application on
// the Engine's entry point. Never shipped.
//
// Slice 9 (EDT-1): the window layer (borderless, X11 first so panels can leave the main window on XWayland) and the
// EditorUI shell above it, with the Viewport, Log and About panels docked in the user's saved layout. EDT-2 adds the
// project manager's panel (New, Open, recent projects, the Engine version check) and the local world: a simulation in
// the editor's process, with the Outliner and the Inspector over it.
//
//   RunicEditor                          opens the editor; close it to exit with code 0
//   RunicEditor --quit-after 120         runs 120 frames and exits (the CTest programs.runic_editor)
//   RunicEditor --theme theme.json       starts with a theme file's tokens (RunicDocs › The editor: Shell and styling)
//   RunicEditor --light                  starts with the light theme
//   RunicEditor --system-title-bar       keeps the window system's title bar
//   RunicEditor --layouts <folder>       keeps the layouts in <folder> instead of the user's (the CTests)
//   RunicEditor --project <file|folder>  opens a project at start (its .runicproject, or the folder holding it)
//   RunicEditor --scene <file>           opens the local world from a .runicscene (a new file starts with the built-in
//                                        entities); File › Save scene writes it back (SCENE-1)
//   RunicEditor --save-scene-at-exit     saves the scene when the editor closes (the CTests)
//   RunicEditor --float-panel            moves the About panel past the window's right edge, where it becomes its own
//                                        window (the CTest programs.runic_editor_viewports, on X11)

#include <imgui.h>

#include <format>

#include "Application.hpp"
#include "DebugShapes.hpp"
#include "EditorExtensions.hpp"
#include "EditorIcons.hpp"
#include "EditorPanels.hpp"
#include "EditorUILayer.hpp"
#include "EditorWidgets.hpp"
#include "EntryPoint.hpp"
#include "Layer.hpp"
#include "LocalWorld.hpp"
#include "Log.hpp"
#include "PhysicsPanel.hpp"
#include "PresentationLayer.hpp"
#include "ProjectPanel.hpp"
#include "SceneFile.hpp"
#include "WindowLayer.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using namespace Runic::Application;
namespace EditorUI = Runic::EditorUI;
using Runic::Window::WindowLayer;
using Runic::Window::WindowLayerSpec;

constexpr const char *kProgramName = "RunicEditor";
constexpr std::uint32_t kWindowWidth = 1600;
constexpr std::uint32_t kWindowHeight = 900;
constexpr std::string_view kThemeFlag = "--theme";
constexpr std::string_view kLightFlag = "--light";
constexpr std::string_view kSystemTitleBarFlag = "--system-title-bar";
constexpr std::string_view kLayoutsFlag = "--layouts";
constexpr std::string_view kFloatPanelFlag = "--float-panel";
constexpr std::string_view kProjectFlag = "--project";
constexpr const char *kRecentProjectsFile = "recent_projects.json";
constexpr std::string_view kSceneFlag = "--scene";
constexpr std::string_view kSaveSceneAtExitFlag = "--save-scene-at-exit";
constexpr std::string_view kPlayFlag = "--play"; // the world runs from the start instead of waiting for Play

// The toolbar's play controls: the editor's world (the simulation the Outliner, Inspector and Viewport read).
constexpr std::string_view kPlayId = "play";
constexpr std::string_view kPauseId = "pause";
constexpr std::string_view kStepId = "step";
constexpr std::string_view kPlayTip = "Play: run the world's simulation";
constexpr std::string_view kPauseTip = "Pause: hold the world at its current tick";
constexpr std::string_view kStepTip = "Step: run one 60 Hz tick while paused";
constexpr std::string_view kWorldLabel = "Editor world: a simulation in the editor (no server or client process yet)";
constexpr float kPlayButtons = 3.0f;
constexpr float kHalfWidth = 0.5f;
constexpr const char *kSaveSceneItem = "File/Save scene";
// Where File › Save scene writes in an open project when no --scene was given: <world folder>/Local.runicscene.
constexpr std::string_view kWorldFolderRole = "world";
constexpr const char *kLocalSceneName = "Local";
constexpr std::string_view kFloatedPanel = "engine:about";
// Where --float-panel puts the panel: past the main window's right edge, after the layout has settled.
constexpr std::uint64_t kFloatAfterFrames = 10;
constexpr float kFloatGapPx = 40.0f;
constexpr float kFloatWidthPx = 360.0f;
constexpr float kFloatHeightPx = 240.0f;
constexpr std::uint32_t kFramesPerSecond = 60;

// Reads what the shell did each frame, floats a panel when asked, and writes the summary the CTests check.
class EditorCheckLayer final : public Layer {
  public:
    EditorCheckLayer(EditorUI::EditorUILayer &shell, RunicEditor::ViewportPanel &viewport,
                     const RunicEditor::OutlinerPanel &outliner, const Runic::Inspector::PhysicsPanel &physics,
                     bool floatPanel)
        : Layer("EditorCheck"), m_Shell(shell), m_Viewport(viewport), m_Outliner(outliner), m_Physics(physics),
          m_FloatPanel(floatPanel) {}

    void OnUpdate(const FrameTime &time) override {
        const EditorUI::EditorFrameStats &frame = m_Shell.LastFrame();
        m_Frames++;
        m_PanelsDrawn = std::max(m_PanelsDrawn, frame.panelsDrawn);
        if (frame.ownWindows > m_OwnWindows) {
            m_OwnWindows = frame.ownWindows;
            RUNIC_LOG_INFO("RUNIC: editor: {} panel window(s) of their own", m_OwnWindows);
        }
        if (m_FloatPanel && time.frame == kFloatAfterFrames) {
            const float x = static_cast<float>(kWindowWidth) + kFloatGapPx;
            m_Shell.FloatPanel(kFloatedPanel, x, kFloatGapPx, kFloatWidthPx, kFloatHeightPx);
            RUNIC_LOG_INFO("RUNIC: editor: {} moved past the window's edge", kFloatedPanel);
        }
    }

    void OnDetach() override {
        RUNIC_LOG_INFO("RUNIC: editor: {} frames, up to {} panels drawn, {} panel window(s) of their own, {} viewport "
                       "frames rendered",
                       m_Frames, m_PanelsDrawn, m_OwnWindows, m_Viewport.FramesRendered());
        RUNIC_LOG_INFO("RUNIC: editor: the Outliner listed {} entities", m_Outliner.EntitiesListed());
        // The panel counts what it listed when last drawn: a tab behind another (the Inspector, by default) is never
        // drawn, so it lists none until it is brought to the front.
        RUNIC_LOG_INFO("RUNIC: editor: the Physics Panel listed {} bodies when last drawn (none while its tab stays "
                       "behind another); the server view drew up to {} line vertices",
                       m_Physics.ListedBodies(), m_Viewport.MostPhysicsLineVertices());
    }

  private:
    EditorUI::EditorUILayer &m_Shell;
    RunicEditor::ViewportPanel &m_Viewport;
    const RunicEditor::OutlinerPanel &m_Outliner;
    const Runic::Inspector::PhysicsPanel &m_Physics;
    bool m_FloatPanel = false;
    std::uint64_t m_Frames = 0;
    std::uint32_t m_PanelsDrawn = 0;
    std::uint32_t m_OwnWindows = 0;
};

} // namespace

std::unique_ptr<Application> Runic::Application::CreateApplication(const CommandLine &command) {
    ApplicationSpec spec{kProgramName, LoopPolicy::Fixed(kFramesPerSecond),
                         command.QuitAfterFrames().value_or(ApplicationSpec::kRunUntilStopped)};
    auto application = std::make_unique<Application>(std::move(spec));

    const bool systemTitleBar = command.Has(kSystemTitleBarFlag);
    WindowLayerSpec windowSpec;
    windowSpec.window.title = kProgramName;
    windowSpec.window.width = kWindowWidth;
    windowSpec.window.height = kWindowHeight;
    windowSpec.window.borderless = !systemTitleBar;
    windowSpec.window.driver = Runic::Window::VideoDriverPreference::X11First;
    auto window = std::make_unique<WindowLayer>(std::move(windowSpec));

    EditorUI::EditorUILayerSpec shellSpec;
    shellSpec.window = window.get();
    shellSpec.applicationName = kProgramName;
    shellSpec.customTitleBar = !systemTitleBar;
    if (command.Has(kLightFlag)) {
        shellSpec.theme = EditorUI::LightTheme();
    }
    if (const auto file = command.ValueOf(kThemeFlag); file && !file->empty()) {
        Runic::Core::Result<EditorUI::Theme> theme = EditorUI::LoadTheme(std::string(*file));
        if (!theme) {
            RUNIC_LOG_ERROR("RUNIC: editor: {}", theme.GetError().message);
            return nullptr;
        }
        shellSpec.theme = std::move(theme).Value();
        RUNIC_LOG_INFO("RUNIC: editor: theme {}", shellSpec.theme.name);
    }
    // The recent projects sit with the layouts: the user's editor folder, or the folder --layouts names.
    std::filesystem::path recentProjects = EditorUI::UserEditorFolder() / kRecentProjectsFile;
    if (const auto folder = command.ValueOf(kLayoutsFlag); folder && !folder->empty()) {
        shellSpec.layoutFolder = std::string(*folder);
        recentProjects = shellSpec.layoutFolder / kRecentProjectsFile;
    }
    auto shell = std::make_unique<EditorUI::EditorUILayer>(std::move(shellSpec));
    RunicEditor::LocalWorldSpec worldSpec;
    if (const auto scene = command.ValueOf(kSceneFlag); scene && !scene->empty()) {
        worldSpec.scene = std::filesystem::path(std::string(*scene));
    } else if (const auto file = command.ValueOf(kProjectFlag); file && !file->empty()) {
        // A project opened at start brings its scene: <world folder>/Local.runicscene, when it has one.
        if (const auto project = Runic::ProjectManager::OpenProject(std::string(*file)); project) {
            for (const auto &[role, folder] : project.Value().data.folders) {
                const std::filesystem::path local =
                    project.Value().root / folder /
                    (std::string(kLocalSceneName) + std::string(Runic::Scene::kSceneExtension));
                std::error_code error;
                if (role == kWorldFolderRole && std::filesystem::exists(local, error)) {
                    worldSpec.scene = local;
                }
            }
        }
    }
    worldSpec.saveAtExit = command.Has(kSaveSceneAtExitFlag);
    worldSpec.play = command.Has(kPlayFlag);
    Runic::Core::Result<RunicEditor::LocalWorld> made = RunicEditor::MakeLocalWorld(worldSpec);
    if (!made) {
        RUNIC_LOG_ERROR("RUNIC: editor: {}", made.GetError().message);
        return nullptr;
    }
    RunicEditor::LocalWorld localWorld = std::move(made).Value();
    auto &world = localWorld.simulation;
    RunicEditor::LocalWorldScene &scene = *localWorld.scene;
    shell->AddMenuItem(kSaveSceneItem, [&scene] {
        if (Runic::Core::Result<void> saved = scene.Save(); !saved) {
            RUNIC_LOG_ERROR("RUNIC: editor: {}", saved.GetError().message);
        }
    });
    // The play controls, centered in the tool strip as in the editors on the market; the world's state on the right.
    Runic::Simulation::SimulationLayer &worldLayer = *world;
    shell->SetToolbar([&worldLayer] {
        const ImGuiStyle &style = ImGui::GetStyle();
        const float buttons = ImGui::GetFrameHeight() * kPlayButtons + style.ItemSpacing.x * (kPlayButtons - 1.0f);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%.*s", static_cast<int>(kWorldLabel.size()), kWorldLabel.data());
        ImGui::SameLine((ImGui::GetWindowWidth() - buttons) * kHalfWidth);
        const bool paused = worldLayer.IsPaused();
        if (EditorUI::ToolbarButton(kPlayId, EditorUI::kIconPlay, kPlayTip, !paused, paused)) {
            worldLayer.SetPaused(false);
        }
        ImGui::SameLine();
        if (EditorUI::ToolbarButton(kPauseId, EditorUI::kIconPause, kPauseTip, paused, !paused)) {
            worldLayer.SetPaused(true);
        }
        ImGui::SameLine();
        if (EditorUI::ToolbarButton(kStepId, EditorUI::kIconStepForward, kStepTip, false, paused)) {
            worldLayer.StepOnce();
        }
        const std::string state =
            std::format("{}  ·  tick {}", paused ? "Paused" : "Running", worldLayer.Runtime().NextMasterTick().Value());
        const float stateWidth = ImGui::CalcTextSize(state.c_str()).x + ImGui::GetTextLineHeight() * kPlayButtons;
        ImGui::SameLine(ImGui::GetWindowWidth() - stateWidth - style.WindowPadding.x);
        ImGui::AlignTextToFramePadding();
        EditorUI::StateLabel(paused ? EditorUI::StateTone::Paused : EditorUI::StateTone::Running, state);
    });
    auto outliner = std::make_unique<RunicEditor::OutlinerPanel>(world->Runtime().Entities());
    const RunicEditor::OutlinerPanel &outlinerPanel = *outliner;
    // An open project gives the scene a place in its world folder.
    EditorUI::EditorUILayer &shellLayer = *shell;
    auto project = std::make_unique<Runic::ProjectManager::ProjectPanel>(
        recentProjects, [&scene, &shellLayer](const Runic::ProjectManager::Project &opened) {
            shellLayer.SetDocumentTitle(opened.data.gameName);
            for (const auto &[role, folder] : opened.data.folders) {
                if (role == kWorldFolderRole) {
                    scene.SetDefaultPath(opened.root / folder /
                                         (std::string(kLocalSceneName) + std::string(Runic::Scene::kSceneExtension)));
                }
            }
        });
    Runic::ProjectManager::ProjectPanel &projectPanel = *project;
    projectPanel.SetFileDialogs(
        [&shellLayer](const Runic::Window::FileDialogSpec &dialog, EditorUI::FileDialogChosen chosen) {
            return shellLayer.ShowFileDialog(dialog, std::move(chosen));
        });
    // The world's shapes reach the Viewport as RunicClient's do: extracted into a RenderFrame, then presented.
    auto presentation = std::make_unique<Runic::Client::PresentationLayer>(
        Runic::Client::PresentationLayerSpec{&scene.Frames(), &world->Runtime().Entities(), nullptr});
    presentation->Extractors().Emplace<Runic::Client::DebugShapeExtractor>(
        std::string(Runic::Client::kDebugShapeExtractorName), world->Runtime().Entities());
    auto viewport = std::make_unique<RunicEditor::ViewportPanel>(*shell, &scene.Frames());
    RunicEditor::ViewportPanel &viewportPanel = *viewport;
    // Slice 11 (EDT-3): the Physics Panel over the local world's physics, listing the bodies near the viewport's
    // camera.
    auto physicsModel = std::make_unique<Runic::Inspector::PhysicsPanelModel>(world->Runtime());
    auto physics = std::make_unique<Runic::Inspector::PhysicsPanel>(
        *physicsModel, [&viewportPanel] { return viewportPanel.CameraPosition(); });
    Runic::Inspector::PhysicsPanel &physicsPanel = *physics;
    viewportPanel.SetPhysics(std::move(physicsModel), &physicsPanel);
    const bool added = shell->Panels().Add(std::move(viewport)) && shell->Panels().Emplace<RunicEditor::LogPanel>() &&
                       shell->Panels().Emplace<RunicEditor::AboutPanel>(*shell) &&
                       shell->Panels().Emplace<RunicEditor::InspectorPanel>(world->Runtime().Entities(), *outliner) &&
                       shell->Panels().Add(std::move(outliner)) && shell->Panels().Add(std::move(project)) &&
                       shell->Panels().Add(std::move(physics));
    if (!added) {
        RUNIC_LOG_ERROR("RUNIC: editor: the panels could not be added");
        return nullptr;
    }
    // Panels from code linked into this RunicEditor: a game's Editor module, in the game's build tree (GAME-1).
    EditorUI::AddEditorExtensions(*shell);
    if (const auto file = command.ValueOf(kProjectFlag); file && !file->empty()) {
        if (Runic::Core::Result<void> opened = projectPanel.Open(std::string(*file)); !opened) {
            RUNIC_LOG_ERROR("RUNIC: editor: {}", opened.GetError().message);
            return nullptr;
        }
    }
    auto check = std::make_unique<EditorCheckLayer>(*shell, viewportPanel, outlinerPanel, physicsPanel,
                                                    command.Has(kFloatPanelFlag));
    application->PushLayer(std::move(window));
    application->PushLayer(std::move(world)); // the world steps before the panels draw it
    application->PushLayer(std::move(localWorld.scene)); // above the world: it saves before the world goes
    application->PushLayer(std::move(presentation));     // the frame of the world as it stands after its update
    application->PushLayer(std::move(shell));
    application->PushLayer(std::move(check));
    RUNIC_LOG_INFO("RUNIC: {} started", kProgramName);
    return application;
}

RUNIC_ENTRY_POINT()
