// Named dock layouts saved per user (DockLayouts.hpp).

#include "DockLayouts.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <fstream>
#include <sstream>
#include <system_error>

namespace Runic::EditorUI {

namespace {

constexpr const char *kEditorFolderName = "RunicEditor";
#if defined(_WIN32)
constexpr const char *kWindowsConfigVariable = "APPDATA";
#elif defined(__APPLE__)
constexpr const char *kHomeVariable = "HOME";
constexpr const char *kMacLibraryFolder = "Library";
constexpr const char *kMacSupportFolder = "Application Support";
#else
constexpr const char *kHomeVariable = "HOME";
constexpr const char *kXdgConfigVariable = "XDG_CONFIG_HOME";
constexpr const char *kLinuxConfigFolder = ".config";
#endif

bool IsLayoutName(std::string_view name) {
    if (name.empty()) {
        return false;
    }
    return std::all_of(name.begin(), name.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
}

const char *Environment(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && *value != '\0' ? value : nullptr;
}

} // namespace

LayoutStore::LayoutStore(std::filesystem::path folder) : m_Folder(std::move(folder)) {}

Core::Result<void> LayoutStore::Save(std::string_view name, std::string_view layout) const {
    if (!IsLayoutName(name)) {
        return Core::Fail(std::format("layout '{}': a name is lowercase letters, digits, '_' and '-'", name));
    }
    std::error_code error;
    std::filesystem::create_directories(m_Folder, error);
    const std::filesystem::path file = m_Folder / (std::string(name) + std::string(kLayoutFileExtension));
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out || !out.write(layout.data(), static_cast<std::streamsize>(layout.size()))) {
        return Core::Fail(std::format("{}: the layout cannot be written", file.string()));
    }
    return {};
}

Core::Result<std::string> LayoutStore::Load(std::string_view name) const {
    const std::filesystem::path file = m_Folder / (std::string(name) + std::string(kLayoutFileExtension));
    std::ifstream in(file, std::ios::binary);
    if (!IsLayoutName(name) || !in) {
        return Core::Fail(std::format("no layout named '{}' in {}", name, m_Folder.string()));
    }
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

std::vector<std::string> LayoutStore::Names() const {
    std::vector<std::string> names;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator(m_Folder, error)) {
        if (entry.is_regular_file() && entry.path().extension() == kLayoutFileExtension) {
            names.push_back(entry.path().stem().string());
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

const std::filesystem::path &LayoutStore::Folder() const noexcept { return m_Folder; }

std::filesystem::path UserEditorFolder() {
#if defined(_WIN32)
    if (const char *appData = Environment(kWindowsConfigVariable)) {
        return std::filesystem::path(appData) / kEditorFolderName;
    }
#elif defined(__APPLE__)
    if (const char *home = Environment(kHomeVariable)) {
        return std::filesystem::path(home) / kMacLibraryFolder / kMacSupportFolder / kEditorFolderName;
    }
#else
    if (const char *config = Environment(kXdgConfigVariable)) {
        return std::filesystem::path(config) / kEditorFolderName;
    }
    if (const char *home = Environment(kHomeVariable)) {
        return std::filesystem::path(home) / kLinuxConfigFolder / kEditorFolderName;
    }
#endif
    return std::filesystem::temp_directory_path() / kEditorFolderName;
}

} // namespace Runic::EditorUI
