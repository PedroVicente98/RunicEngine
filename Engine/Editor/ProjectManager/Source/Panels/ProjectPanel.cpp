// The project manager's panel (ProjectPanel.hpp): ImGui inside the EditorUI shell's window for it.

#include "ProjectPanel.hpp"

#include "EditorIcons.hpp"
#include "Log.hpp"

#include <imgui.h>

#include <array>
#include <cstring>
#include <optional>

namespace Runic::ProjectManager {

namespace {

constexpr const char *kPanelTitle = "Project";
constexpr const char *kPanelMenu = "Project/Project manager";
constexpr std::size_t kTextBytes = 1024; // a path or a name typed into the panel
constexpr const char *kDefaultNamespace = "game";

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

    State(std::filesystem::path recentFile, std::function<void(const Project &)> openedCallback)
        : recent(std::move(recentFile)), opened(std::move(openedCallback)) {
        spec.id = std::string(kProjectPanelId);
        spec.title = kPanelTitle;
        spec.icon = EditorUI::kIconFolderOpen;
        spec.menu = kPanelMenu;
        spec.slot = EditorUI::DockSlot::Left;
        Copy(newNamespace, kDefaultNamespace);
        std::error_code error;
        Copy(newParent, std::filesystem::current_path(error).string());
    }

    void Opened(Project project) {
        recent.Add(project.file);
        current = std::move(project);
        lastError.clear();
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
        ImGui::TextDisabled("%s", current->file.string().c_str());
        if (current->engine.matches) {
            ImGui::Text("Engine %s", current->engine.engine.Text().c_str());
        } else {
            ImGui::TextWrapped("%s %s", EditorUI::IconText(EditorUI::kIconInfo).c_str(),
                               current->engine.message.c_str());
        }
        ImGui::Text("Namespace: %s", data.gameNamespace.c_str());
        std::string modules;
        for (const std::string &module : data.modules) {
            modules += modules.empty() ? module : ", " + module;
        }
        ImGui::TextWrapped("Modules: %s", modules.c_str());
        if (ImGui::TreeNode("Folders")) {
            for (const auto &[role, folder] : data.folders) {
                ImGui::BulletText("%s: %s", role.c_str(), folder.c_str());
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

Core::Result<void> ProjectPanel::Open(const std::filesystem::path &fileOrFolder) {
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
    ImGui::InputText("##open_path", state.openPath.data(), state.openPath.size());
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

    ImGui::SeparatorText("New from the runic-mmo template");
    ImGui::InputText("Name", state.newName.data(), state.newName.size());
    ImGui::InputText("Namespace", state.newNamespace.data(), state.newNamespace.size());
    ImGui::InputText("In folder", state.newParent.data(), state.newParent.size());
    if (ImGui::Button("Create")) {
        NewProjectSpec spec;
        spec.name = state.newName.data();
        spec.gameNamespace = state.newNamespace.data();
        spec.folder = std::filesystem::path(state.newParent.data()) / spec.name;
        static_cast<void>(Create(spec));
    }
    if (!state.lastError.empty()) {
        ImGui::Separator();
        ImGui::TextWrapped("%s %s", EditorUI::IconText(EditorUI::kIconInfo).c_str(), state.lastError.c_str());
    }
}

} // namespace Runic::ProjectManager
