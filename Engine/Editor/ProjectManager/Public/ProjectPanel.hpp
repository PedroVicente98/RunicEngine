#pragma once

// The project manager's panel (EDT-2): New from a template, Open, the recent projects, and the open project (its
// file, its Engine version check, its modules and folders). It is an EditorUI panel, themed by the shell.

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "EditorPanel.hpp"
#include "Project.hpp"

namespace Runic::ProjectManager {

inline constexpr std::string_view kProjectPanelId = "engine:project";

class ProjectPanel final : public EditorUI::Panel {
  public:
    // recent: where the user's recent projects are kept. opened: told each time a project opens.
    ProjectPanel(std::filesystem::path recent, std::function<void(const Project &)> opened = {});
    ~ProjectPanel() override;
    const EditorUI::PanelSpec &Spec() const override;
    void Draw() override;

    // What the panel's buttons do, for programs and tests.
    Core::Result<void> Open(const std::filesystem::path &fileOrFolder);
    Core::Result<void> Create(const NewProjectSpec &spec);
    const Project *Current() const noexcept;

  private:
    struct State;
    std::unique_ptr<State> m_State;
};

} // namespace Runic::ProjectManager
