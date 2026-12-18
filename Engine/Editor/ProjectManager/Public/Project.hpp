#pragma once

// Opening and creating projects (EDT-2; RunicDocs › Standalone runtime and editor › From creating a project to
// shipping a patch, step 1): Open reads a .runicproject; New copies a template (runic-mmo), writes the .runicproject,
// the folders, CMakeLists.txt, CMakePresets.json (which writes compile_commands.json), go.work and the VS Code files
// (the IDE bridge). Recent projects are kept per user, outside every project.

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "ProjectFile.hpp"
#include "Result.hpp"

namespace Runic::ProjectManager {

struct Project {
    std::filesystem::path file; // the .runicproject
    std::filesystem::path root; // its folder
    ProjectFile data;
    EngineCheck engine;
};

// Opens a .runicproject, or the one .runicproject in a folder. A template (below) is not a project: opening one fails
// with a message that says to make a project from it.
Core::Result<Project> OpenProject(const std::filesystem::path &fileOrFolder);

// Whether a path is a project template: a template.runicproject, or the folder holding one. The project panel offers
// New from it instead of opening it.
bool IsProjectTemplate(const std::filesystem::path &fileOrFolder);

// The game namespace a new project gets unless the user changes it (the panel shows it under Advanced).
inline constexpr std::string_view kDefaultGameNamespace = "game";

// The templates the Engine carries (<the Engine's source>/Templates) and the default one.
inline constexpr std::string_view kDefaultTemplate = "runic-mmo";
std::filesystem::path EngineTemplatesFolder();
// The Engine's own folder, which a new project's engine.path points at.
std::filesystem::path EngineFolder();

// What a template writes in its files, replaced with the new project's values.
inline constexpr std::string_view kTemplateGameName = "@RUNIC_GAME_NAME@";
inline constexpr std::string_view kTemplateGameNamespace = "@RUNIC_GAME_NAMESPACE@";
inline constexpr std::string_view kTemplateEnginePath = "@RUNIC_ENGINE_PATH@";
inline constexpr std::string_view kTemplateEngineVersion = "@RUNIC_ENGINE_VERSION@";
// A template's project file, renamed to <name>.runicproject.
inline constexpr std::string_view kTemplateProjectFile = "template.runicproject";

struct NewProjectSpec {
    std::filesystem::path folder; // made by New; it must not exist or be empty
    std::string name;             // the game's name: letters and digits, starting with a capital ("MyGame")
    std::string gameNamespace = std::string(kDefaultGameNamespace); // lowercase letters, digits and '_'
    std::filesystem::path templateFolder = EngineTemplatesFolder() / kDefaultTemplate;
    std::filesystem::path engineFolder = EngineFolder(); // relative to the project when they share a first folder
};

// Copies the template with the values replaced, makes every folder the project file names (each with a .gitkeep),
// and opens the result. Fails before writing anything for a bad name, a used folder or a missing template.
Core::Result<Project> CreateProject(const NewProjectSpec &spec);

// The projects a user opened last, newest first, kept in a file of the user's (the editor's folder).
inline constexpr std::size_t kRecentProjects = 10;
class RecentProjects {
  public:
    explicit RecentProjects(std::filesystem::path file);
    void Add(const std::filesystem::path &projectFile); // moves it to the front; saved at once
    std::vector<std::filesystem::path> List() const;    // the ones that still exist

  private:
    std::filesystem::path m_File;
};

} // namespace Runic::ProjectManager
