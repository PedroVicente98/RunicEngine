// Opening and creating projects, and the recent projects (Project.hpp).

#include "Project.hpp"

#include <yyjson.h>

#include <algorithm>
#include <format>
#include <fstream>
#include <memory>
#include <sstream>
#include <system_error>

namespace Runic::ProjectManager {

namespace {

constexpr const char *kTemplatesFolderName = "Templates";
constexpr const char *kGitKeep = ".gitkeep";
constexpr const char *kRecentKey = "projects";

Core::Result<std::string> ReadText(const std::filesystem::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return Core::Fail(std::format("{}: cannot be read", file.string()));
    }
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

Core::Result<void> WriteText(const std::filesystem::path &file, std::string_view text) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size()))) {
        return Core::Fail(std::format("{}: cannot be written", file.string()));
    }
    return {};
}

void ReplaceAll(std::string &text, std::string_view from, std::string_view to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
}

// "MyGame": a capital, then letters and digits.
bool IsGameName(std::string_view name) {
    if (name.empty() || !(name.front() >= 'A' && name.front() <= 'Z')) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    });
}

// "game": a lowercase letter, then lowercase letters, digits and '_'.
bool IsGameNamespace(std::string_view name) {
    if (name.empty() || !(name.front() >= 'a' && name.front() <= 'z')) {
        return false;
    }
    return std::all_of(name.begin(), name.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Whether two absolute paths are on the same root and share their first folder below it.
bool SharesAFolder(const std::filesystem::path &a, const std::filesystem::path &b) {
    if (a.root_path() != b.root_path()) {
        return false;
    }
    const std::filesystem::path left = a.relative_path();
    const std::filesystem::path right = b.relative_path();
    return !left.empty() && !right.empty() && *left.begin() == *right.begin();
}

bool IsEmptyOrMissing(const std::filesystem::path &folder) {
    std::error_code error;
    if (!std::filesystem::exists(folder, error)) {
        return true;
    }
    return std::filesystem::is_directory(folder, error) && std::filesystem::is_empty(folder, error);
}

} // namespace

std::filesystem::path EngineFolder() { return std::filesystem::path(RUNIC_ENGINE_SOURCE_DIR); }

std::filesystem::path EngineTemplatesFolder() { return EngineFolder() / kTemplatesFolderName; }

bool IsProjectTemplate(const std::filesystem::path &fileOrFolder) {
    std::error_code error;
    if (std::filesystem::is_directory(fileOrFolder, error)) {
        return std::filesystem::exists(fileOrFolder / kTemplateProjectFile, error);
    }
    return fileOrFolder.filename() == kTemplateProjectFile;
}

Core::Result<Project> OpenProject(const std::filesystem::path &fileOrFolder) {
    if (IsProjectTemplate(fileOrFolder)) {
        return Core::Fail(std::format("{} is a project template, not a project: make a new project from it (Project › "
                                      "New project)",
                                      fileOrFolder.string()));
    }
    std::filesystem::path file = fileOrFolder;
    std::error_code error;
    if (std::filesystem::is_directory(fileOrFolder, error)) {
        std::vector<std::filesystem::path> found;
        for (const auto &entry : std::filesystem::directory_iterator(fileOrFolder, error)) {
            if (entry.is_regular_file() && entry.path().extension() == kProjectExtension) {
                found.push_back(entry.path());
            }
        }
        if (found.empty()) {
            return Core::Fail(std::format("no {} in {}", kProjectExtension, fileOrFolder.string()));
        }
        if (found.size() > 1) {
            return Core::Fail(std::format("{} holds several {} files", fileOrFolder.string(), kProjectExtension));
        }
        file = found.front();
    }
    Core::Result<std::string> text = ReadText(file);
    if (!text) {
        return Core::Fail(text.GetError().message);
    }
    Core::Result<ProjectFile> data = ParseProjectFile(text.Value());
    if (!data) {
        return Core::Fail(std::format("{}: {}", file.string(), data.GetError().message));
    }
    Project project;
    project.file = file;
    project.root = file.parent_path();
    project.data = std::move(data).Value();
    project.engine = CheckEngine(project.data);
    return project;
}

Core::Result<Project> CreateProject(const NewProjectSpec &spec) {
    if (!IsGameName(spec.name)) {
        return Core::Fail(std::format("\"{}\": a game's name is a capital, then letters and digits", spec.name));
    }
    if (!IsGameNamespace(spec.gameNamespace)) {
        return Core::Fail(std::format("\"{}\": a namespace is lowercase letters, digits and '_'", spec.gameNamespace));
    }
    std::error_code error;
    if (!std::filesystem::exists(spec.templateFolder / kTemplateProjectFile, error)) {
        return Core::Fail(std::format("{} is no project template (it has no {})", spec.templateFolder.string(),
                                      kTemplateProjectFile));
    }
    if (!IsEmptyOrMissing(spec.folder)) {
        return Core::Fail(std::format("{} is not empty", spec.folder.string()));
    }

    // engine.path: relative to the project when they share a folder below the root ("../RunicEngine" for siblings),
    // absolute otherwise; in forward slashes.
    const std::filesystem::path projectFolder = std::filesystem::weakly_canonical(spec.folder, error);
    const std::filesystem::path engineFolder = std::filesystem::weakly_canonical(spec.engineFolder, error);
    std::filesystem::path enginePath = engineFolder;
    if (SharesAFolder(projectFolder, engineFolder)) {
        enginePath = std::filesystem::relative(engineFolder, projectFolder, error);
        if (error || enginePath.empty()) {
            enginePath = engineFolder;
        }
    }
    const std::string engineText = enginePath.generic_string();
    const std::string versionText = CurrentEngineVersion().Text();

    std::filesystem::create_directories(spec.folder, error);
    if (error) {
        return Core::Fail(std::format("{}: {}", spec.folder.string(), error.message()));
    }
    for (const auto &entry : std::filesystem::recursive_directory_iterator(spec.templateFolder, error)) {
        const std::filesystem::path relative = std::filesystem::relative(entry.path(), spec.templateFolder);
        std::filesystem::path target = spec.folder / relative;
        if (entry.is_directory()) {
            std::filesystem::create_directories(target, error);
            continue;
        }
        if (relative == kTemplateProjectFile) {
            target = spec.folder / (spec.name + std::string(kProjectExtension));
        }
        Core::Result<std::string> text = ReadText(entry.path());
        if (!text) {
            return Core::Fail(text.GetError().message);
        }
        std::string content = std::move(text).Value();
        ReplaceAll(content, kTemplateGameName, spec.name);
        ReplaceAll(content, kTemplateGameNamespace, spec.gameNamespace);
        ReplaceAll(content, kTemplateEnginePath, engineText);
        ReplaceAll(content, kTemplateEngineVersion, versionText);
        if (Core::Result<void> written = WriteText(target, content); !written) {
            return Core::Fail(written.GetError().message);
        }
    }

    Core::Result<Project> project = OpenProject(spec.folder / (spec.name + std::string(kProjectExtension)));
    if (!project) {
        return project;
    }
    // Every folder the project names, kept in git by an empty .gitkeep.
    for (const auto &[role, folder] : project.Value().data.folders) {
        const std::filesystem::path made = project.Value().root / folder;
        std::filesystem::create_directories(made, error);
        if (error) {
            return Core::Fail(std::format("{}: {}", made.string(), error.message()));
        }
        if (Core::Result<void> kept = WriteText(made / kGitKeep, {}); !kept) {
            return Core::Fail(kept.GetError().message);
        }
    }
    return project;
}

// ---- recent projects ---------------------------------------------------------------------------------------------

RecentProjects::RecentProjects(std::filesystem::path file) : m_File(std::move(file)) {}

namespace {

std::vector<std::filesystem::path> ReadRecent(const std::filesystem::path &file) {
    std::vector<std::filesystem::path> projects;
    Core::Result<std::string> text = ReadText(file);
    if (!text) {
        return projects;
    }
    yyjson_doc *document = yyjson_read(text.Value().data(), text.Value().size(), YYJSON_READ_NOFLAG);
    yyjson_val *list = document != nullptr ? yyjson_obj_get(yyjson_doc_get_root(document), kRecentKey) : nullptr;
    std::size_t index = 0;
    std::size_t count = 0;
    yyjson_val *entry = nullptr;
    if (yyjson_is_arr(list)) {
        yyjson_arr_foreach(list, index, count, entry) {
            if (yyjson_is_str(entry)) {
                projects.emplace_back(yyjson_get_str(entry));
            }
        }
    }
    yyjson_doc_free(document);
    return projects;
}

} // namespace

void RecentProjects::Add(const std::filesystem::path &projectFile) {
    std::vector<std::filesystem::path> projects = ReadRecent(m_File);
    const std::filesystem::path added = std::filesystem::absolute(projectFile);
    std::erase(projects, added);
    projects.insert(projects.begin(), added);
    if (projects.size() > kRecentProjects) {
        projects.resize(kRecentProjects);
    }
    yyjson_mut_doc *document = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val *root = yyjson_mut_obj(document);
    yyjson_mut_doc_set_root(document, root);
    yyjson_mut_val *list = yyjson_mut_arr(document);
    for (const std::filesystem::path &project : projects) {
        const std::string text = project.string();
        yyjson_mut_arr_append(list, yyjson_mut_strncpy(document, text.data(), text.size()));
    }
    yyjson_mut_obj_add(root, yyjson_mut_str(document, kRecentKey), list);
    char *written = yyjson_mut_write(document, YYJSON_WRITE_PRETTY_TWO_SPACES, nullptr);
    std::error_code error;
    std::filesystem::create_directories(m_File.parent_path(), error);
    if (written != nullptr) {
        static_cast<void>(WriteText(m_File, written));
    }
    std::free(written);
    yyjson_mut_doc_free(document);
}

std::vector<std::filesystem::path> RecentProjects::List() const {
    std::vector<std::filesystem::path> projects = ReadRecent(m_File);
    std::error_code error;
    std::erase_if(projects,
                  [&](const std::filesystem::path &project) { return !std::filesystem::exists(project, error); });
    return projects;
}

} // namespace Runic::ProjectManager
