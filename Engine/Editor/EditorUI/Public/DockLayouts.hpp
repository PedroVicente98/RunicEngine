#pragma once

// Named dock layouts saved per user (EDT-1; RunicDocs › The editor: Windows, docking and multi-viewport): one layout
// per workflow (scene, animation, AI, data), kept outside the project's git, in the user's folder. A layout is the
// text ImGui writes for its dock nodes and windows (its .ini format), stored as it is.

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "Result.hpp"

namespace Runic::EditorUI {

// The layout the editor opens with when the user saved none.
inline constexpr std::string_view kDefaultLayoutName = "scene";
inline constexpr std::string_view kLayoutFileExtension = ".ini";

class LayoutStore {
  public:
    // folder: where this user's layouts live; made when the first one is saved.
    explicit LayoutStore(std::filesystem::path folder);
    // Names are lowercase letters, digits, '_' and '-'. Fails for another name or a folder that cannot be written.
    Core::Result<void> Save(std::string_view name, std::string_view layout) const;
    // Fails when there is no layout of that name.
    Core::Result<std::string> Load(std::string_view name) const;
    // Every saved layout's name, sorted.
    std::vector<std::string> Names() const;
    const std::filesystem::path &Folder() const noexcept;

  private:
    std::filesystem::path m_Folder;
};

// Where a user's editor files live: $XDG_CONFIG_HOME/RunicEditor (or ~/.config/RunicEditor) on Linux,
// %APPDATA%\RunicEditor on Windows, ~/Library/Application Support/RunicEditor on macOS.
std::filesystem::path UserEditorFolder();

} // namespace Runic::EditorUI
