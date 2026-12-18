// The project manager's panel (ProjectPanel.hpp): ImGui inside the EditorUI shell's window for it.

#include "ProjectPanel.hpp"

#include "EditorIcons.hpp"
#include "EditorWidgets.hpp"
#include "Log.hpp"

#include <imgui.h>

#include <array>
#include <cstring>
#include <format>
#include <optional>

namespace Runic::ProjectManager {

namespace {

constexpr const char *kPanelTitle = "Project";
constexpr const char *kPanelMenu = "Project/Project manager";
constexpr std::size_t kTextBytes = 1024; // a path or a name typed into the panel
constexpr const char *kProjectFilterName = "Runic projects";
constexpr const char *kProjectFilterPattern = "runicproject";
constexpr const char *kOpenButton = "Open project...";
constexpr const char *kBrowseButton = "Browse...";
constexpr const char *kTemplateBrowseButton = "Other template...";
constexpr const char *kAdvancedSection = "Advanced";
constexpr const char *kNamespaceHelp =
    "The prefix of the game's IDs (game:sword, game:forest). Keep \"game\" unless several games share content.";

using TextField = std::array<char, kTextBytes>;

void Copy(TextField &field, std::string_view text) {
    const std::size_t size = std::min(text.size(), field.size() - 1);
    std::memcpy(field.data(), text.data(), size);
    field[size] = '\0';
}

} // namespace

struct ProjectPanel::State {
    EditorUI::PanelSpec spec;
    RecentProjects recent;
    std::function<void(const Project &)> opened;
    std::optional<Project> current;
    std::string lastError;
    TextField openPath{};
    TextField newName{};
    TextField newNamespace{};
    TextField newParent{};
    std::filesystem::path templateFolder = EngineTemplatesFolder() / kDefaultTemplate;
    EditorUI::FileDialogOpener dialogs;
    std::string notice; // what the panel tells the user after an action that is not an error

    State(std::filesystem::path recentFile, std::function<void(const Project &)> openedCallback)
        : recent(std::move(recentFile)), opened(std::move(openedCallback)) {
        spec.id = std::string(kProjectPanelId);
        spec.title = kPanelTitle;
        spec.icon = EditorUI::kIconFolderOpen;
        spec.menu = kPanelMenu;
        spec.slot = EditorUI::DockSlot::Left;
        Copy(newNamespace, kDefaultGameNamespace);
        std::error_code error;
        Copy(newParent, std::filesystem::current_path(error).string());
    }

    void Opened(Project project) {
        recent.Add(project.file);
        current = std::move(project);
        lastError.clear();
        notice.clear();
        RUNIC_LOG_INFO("RUNIC: editor: project {} opened ({}){}", current->data.gameName, current->file.string(),
                       current->engine.matches ? "" : " — " + current->engine.message);
        if (opened) {
            opened(*current);
        }
    }

    void DrawCurrent() {
        if (!current) {
            ImGui::TextDisabled("No project is open.");
            return;
        }
        const ProjectFile &data = current->data;
        ImGui::Text("%s %s", EditorUI::IconText(EditorUI::kIconBox).c_str(), data.gameName.c_str());
        EditorUI::SelectableValue("File", current->file.string());
        if (current->engine.matches) {
            EditorUI::SelectableValue("Engine", current->engine.engine.Text());
        } else {
            ImGui::TextWrapped("%s %s", EditorUI::IconText(EditorUI::kIconInfo).c_str(),
                               current->engine.message.c_str());
        }
        EditorUI::SelectableValue("Namespace", data.gameNamespace);
        std::string modules;
        for (const std::string &module : data.modules) {
            modules += modules.empty() ? module : ", " + module;
        }
        EditorUI::SelectableValue("Modules", modules);
        if (ImGui::TreeNode("Folders")) {
            for (const auto &[role, folder] : data.folders) {
                EditorUI::SelectableValue(role, folder);
            }
            ImGui::TreePop();
        }
    }
};

ProjectPanel::ProjectPanel(std::filesystem::path recent, std::function<void(const Project &)> opened)
    : m_State(std::make_unique<State>(std::move(recent), std::move(opened))) {}

ProjectPanel::~ProjectPanel() = default;

const EditorUI::PanelSpec &ProjectPanel::Spec() const { return m_State->spec; }

const Project *ProjectPanel::Current() const noexcept { return m_State->current ? &*m_State->current : nullptr; }

void ProjectPanel::SetFileDialogs(EditorUI::FileDialogOpener opener) { m_State->dialogs = std::move(opener); }

Core::Result<void> ProjectPanel::Open(const std::filesystem::path &fileOrFolder) {
    if (IsProjectTemplate(fileOrFolder)) {
        std::error_code error;
        const bool folder = std::filesystem::is_directory(fileOrFolder, error);
        m_State->templateFolder = folder ? fileOrFolder : fileOrFolder.parent_path();
        m_State->lastError.clear();
        m_State->notice = std::format("{} is a template: give the new project a name below and press Create.",
                                      m_State->templateFolder.filename().string());
        return Core::Fail(m_State->notice);
    }
    Core::Result<Project> project = OpenProject(fileOrFolder);
    if (!project) {
        m_State->lastError = project.GetError().message;
        return Core::Fail(project.GetError().message);
    }
    m_State->Opened(std::move(project).Value());
    return {};
}

Core::Result<void> ProjectPanel::Create(const NewProjectSpec &spec) {
    Core::Result<Project> project = CreateProject(spec);
    if (!project) {
        m_State->lastError = project.GetError().message;
        return Core::Fail(project.GetError().message);
    }
    RUNIC_LOG_INFO("RUNIC: editor: project {} made from {}", spec.name, spec.templateFolder.filename().string());
    m_State->Opened(std::move(project).Value());
    return {};
}

void ProjectPanel::Draw() {
    State &state = *m_State;
    state.DrawCurrent();

    ImGui::SeparatorText("Open");
    if (state.dialogs && ImGui::Button(kOpenButton)) {
        Window::FileDialogSpec dialog;
        dialog.kind = Window::FileDialogKind::OpenFile;
        dialog.filters.push_back({kProjectFilterName, kProjectFilterPattern});
        dialog.startIn = state.newParent.data();
        static_cast<void>(
            state.dialogs(dialog, [this](const std::filesystem::path &chosen) { static_cast<void>(Open(chosen)); }));
    }
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Open").x - ImGui::GetStyle().FramePadding.x * 2.0f -
                            ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##open_path", "or type a project's path", state.openPath.data(), state.openPath.size());
    ImGui::SameLine();
    if (ImGui::Button("Open")) {
        static_cast<void>(Open(state.openPath.data()));
    }
    const std::vector<std::filesystem::path> recent = state.recent.List();
    if (!recent.empty() && ImGui::TreeNodeEx("Recent", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const std::filesystem::path &file : recent) {
            if (ImGui::Selectable(file.string().c_str())) {
                static_cast<void>(Open(file));
                break; // the list changed
            }
        }
        ImGui::TreePop();
    }

    ImGui::SeparatorText("New project");
    EditorUI::SelectableValue("Template", state.templateFolder.filename().string());
    if (state.dialogs) {
        ImGui::SameLine();
        if (ImGui::SmallButton(kTemplateBrowseButton)) {
            Window::FileDialogSpec dialog;
            dialog.kind = Window::FileDialogKind::OpenFolder;
            dialog.startIn = EngineTemplatesFolder().string();
            static_cast<void>(state.dialogs(dialog, [this](const std::filesystem::path &chosen) {
                static_cast<void>(Open(chosen)); // a template folder becomes the New section's template
            }));
        }
    }
    ImGui::InputTextWithHint("Name", "MyGame", state.newName.data(), state.newName.size());
    ImGui::InputText("In folder", state.newParent.data(), state.newParent.size());
    if (state.dialogs) {
        ImGui::SameLine();
        if (ImGui::Button(kBrowseButton)) {
            Window::FileDialogSpec dialog;
            dialog.kind = Window::FileDialogKind::OpenFolder;
            dialog.startIn = state.newParent.data();
            static_cast<void>(state.dialogs(
                dialog, [&state](const std::filesystem::path &chosen) { Copy(state.newParent, chosen.string()); }));
        }
    }
    if (ImGui::TreeNode(kAdvancedSection)) {
        ImGui::InputText("Namespace", state.newNamespace.data(), state.newNamespace.size());
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", kNamespaceHelp);
        }
        ImGui::TreePop();
    }
    if (ImGui::Button("Create")) {
        NewProjectSpec spec;
        spec.name = state.newName.data();
        spec.gameNamespace = state.newNamespace.data();
        spec.folder = std::filesystem::path(state.newParent.data()) / spec.name;
        spec.templateFolder = state.templateFolder;
        state.notice.clear();
        static_cast<void>(Create(spec));
    }
    if (!state.notice.empty()) {
        ImGui::Separator();
        ImGui::TextWrapped("%s %s", EditorUI::IconText(EditorUI::kIconInfo).c_str(), state.notice.c_str());
    }
    if (!state.lastError.empty()) {
        ImGui::Separator();
        ImGui::TextWrapped("%s %s", EditorUI::IconText(EditorUI::kIconInfo).c_str(), state.lastError.c_str());
    }
}

} // namespace Runic::ProjectManager
