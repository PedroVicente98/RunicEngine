#pragma once

// The .runicproject file (EDT-2; RunicDocs › Scenes, prefabs and the project file › The project file): JSON naming
// the Engine's version and path, the game's name and namespace, its modules, the plugins it enables and its folders.
// The sections EDT-2 does not read (worlds, export, cook...) are kept as they are and written back, so the editor
// never loses what a later package or a person wrote.

#include <compare>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Result.hpp"

namespace Runic::ProjectManager {

inline constexpr std::string_view kProjectExtension = ".runicproject";
// The file's format ("runic"): 2 since the architecture of 9 December 2026.
inline constexpr std::uint32_t kProjectFormat = 2;

// The file's keys.
inline constexpr std::string_view kFormatKey = "runic";
inline constexpr std::string_view kEngineKey = "engine";
inline constexpr std::string_view kEngineVersionKey = "version";
inline constexpr std::string_view kEnginePathKey = "path";
inline constexpr std::string_view kGameKey = "game";
inline constexpr std::string_view kGameNameKey = "name";
inline constexpr std::string_view kGameNamespaceKey = "namespace";
inline constexpr std::string_view kModulesKey = "modules";
inline constexpr std::string_view kPluginsKey = "plugins";
inline constexpr std::string_view kFoldersKey = "folders";

// An Engine version, major.minor.patch.
struct EngineVersion {
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;

    static Core::Result<EngineVersion> Parse(std::string_view text);
    std::string Text() const;
    auto operator<=>(const EngineVersion &) const = default;
};

// This Engine's version (the root CMakeLists.txt's project version).
EngineVersion CurrentEngineVersion();

struct ProjectFile {
    std::uint32_t format = kProjectFormat;
    std::string engineVersion; // as written: checked by CheckEngine
    std::string enginePath;    // relative to the project's folder, or absolute
    std::string gameName;
    std::string gameNamespace; // the namespace of the game's content IDs ("game")
    std::vector<std::string> modules;
    std::vector<std::pair<std::string, bool>> plugins;        // in the file's order
    std::vector<std::pair<std::string, std::string>> folders; // role → folder, in the file's order
    // Every other top-level section, as its JSON text, in the file's order.
    std::vector<std::pair<std::string, std::string>> otherSections;
};

// Fails with "<key>: <what is wrong>" for a file it cannot read: not JSON, a missing or mistyped key, a format newer
// than kProjectFormat.
Core::Result<ProjectFile> ParseProjectFile(std::string_view json);
// The file's text: the keys in the order above, then the other sections, indented.
std::string WriteProjectFile(const ProjectFile &project);

// Whether a project asks for this Engine. Any other version says so (the editor shows the message); the project still
// opens.
struct EngineCheck {
    bool matches = false;
    EngineVersion project;
    EngineVersion engine;
    std::string message; // empty when it matches
};
EngineCheck CheckEngine(const ProjectFile &project, EngineVersion engine = CurrentEngineVersion());

} // namespace Runic::ProjectManager
