// The .runicproject file (ProjectFile.hpp), read and written with yyjson.

#include "ProjectFile.hpp"

#include <yyjson.h>

#include <charconv>
#include <format>
#include <memory>

namespace Runic::ProjectManager {

namespace {

constexpr char kVersionSeparator = '.';
constexpr int kVersionParts = 3;
constexpr int kDecimal = 10;

// yyjson's documents, freed with their owner.
struct DocumentDeleter {
    void operator()(yyjson_doc *document) const noexcept { yyjson_doc_free(document); }
    void operator()(yyjson_mut_doc *document) const noexcept { yyjson_mut_doc_free(document); }
};
using Document = std::unique_ptr<yyjson_doc, DocumentDeleter>;
using MutableDocument = std::unique_ptr<yyjson_mut_doc, DocumentDeleter>;

struct TextDeleter {
    void operator()(char *text) const noexcept { std::free(text); }
};
using Text = std::unique_ptr<char, TextDeleter>;

std::string_view KeyOf(yyjson_val *key) { return {yyjson_get_str(key), yyjson_get_len(key)}; }

yyjson_val *Member(yyjson_val *object, std::string_view key) { return yyjson_obj_getn(object, key.data(), key.size()); }

bool IsKnownKey(std::string_view key) {
    return key == kFormatKey || key == kEngineKey || key == kGameKey || key == kModulesKey || key == kPluginsKey ||
           key == kFoldersKey;
}

// A required string member of a required object: "<object>.<key>: missing".
Core::Result<std::string> RequiredString(yyjson_val *object, std::string_view objectKey, std::string_view key) {
    yyjson_val *value = Member(object, key);
    if (value == nullptr) {
        return Core::Fail(std::format("{}.{}: missing", objectKey, key));
    }
    if (!yyjson_is_str(value)) {
        return Core::Fail(std::format("{}.{}: not a string", objectKey, key));
    }
    return std::string(yyjson_get_str(value), yyjson_get_len(value));
}

Core::Result<yyjson_val *> RequiredObject(yyjson_val *root, std::string_view key) {
    yyjson_val *value = Member(root, key);
    if (value == nullptr) {
        return Core::Fail(std::format("{}: missing", key));
    }
    if (!yyjson_is_obj(value)) {
        return Core::Fail(std::format("{}: not an object", key));
    }
    return value;
}

} // namespace

// ---- versions ----------------------------------------------------------------------------------------------------

Core::Result<EngineVersion> EngineVersion::Parse(std::string_view text) {
    std::uint32_t parts[kVersionParts] = {};
    const char *at = text.data();
    const char *end = text.data() + text.size();
    for (int i = 0; i < kVersionParts; ++i) {
        const auto [next, code] = std::from_chars(at, end, parts[i], kDecimal);
        if (code != std::errc() || next == at) {
            return Core::Fail(std::format("\"{}\" is not a version (major.minor.patch)", text));
        }
        at = next;
        if (i + 1 < kVersionParts) {
            if (at == end || *at != kVersionSeparator) {
                return Core::Fail(std::format("\"{}\" is not a version (major.minor.patch)", text));
            }
            ++at;
        }
    }
    if (at != end) {
        return Core::Fail(std::format("\"{}\" is not a version (major.minor.patch)", text));
    }
    return EngineVersion{parts[0], parts[1], parts[2]};
}

std::string EngineVersion::Text() const { return std::format("{}.{}.{}", major, minor, patch); }

EngineVersion CurrentEngineVersion() {
    static const EngineVersion version = [] {
        const Core::Result<EngineVersion> parsed = EngineVersion::Parse(RUNIC_ENGINE_VERSION);
        return parsed ? parsed.Value() : EngineVersion{};
    }();
    return version;
}

EngineCheck CheckEngine(const ProjectFile &project, EngineVersion engine) {
    EngineCheck check;
    check.engine = engine;
    const Core::Result<EngineVersion> asked = EngineVersion::Parse(project.engineVersion);
    if (!asked) {
        check.message = std::format("This project asks for Engine \"{}\", which is not a version; this is Engine {}.",
                                    project.engineVersion, engine.Text());
        return check;
    }
    check.project = asked.Value();
    check.matches = check.project == engine;
    if (!check.matches) {
        check.message =
            std::format("This project asks for Engine {}; this is Engine {}.", check.project.Text(), engine.Text());
    }
    return check;
}

// ---- reading -----------------------------------------------------------------------------------------------------

Core::Result<ProjectFile> ParseProjectFile(std::string_view json) {
    yyjson_read_err error{};
    const Document document(
        yyjson_read_opts(const_cast<char *>(json.data()), json.size(), YYJSON_READ_NOFLAG, nullptr, &error));
    if (!document) {
        return Core::Fail(std::format("the project file is not JSON: {} at byte {}", error.msg, error.pos));
    }
    yyjson_val *root = yyjson_doc_get_root(document.get());
    if (!yyjson_is_obj(root)) {
        return Core::Fail("the project file is not a JSON object");
    }
    ProjectFile project;

    yyjson_val *format = Member(root, kFormatKey);
    if (format == nullptr) {
        return Core::Fail(std::format("{}: missing", kFormatKey));
    }
    if (!yyjson_is_uint(format)) {
        return Core::Fail(std::format("{}: not a format number", kFormatKey));
    }
    if (yyjson_get_uint(format) > kProjectFormat) {
        return Core::Fail(std::format("{}: format {} is newer than this Engine reads ({})", kFormatKey,
                                      yyjson_get_uint(format), kProjectFormat));
    }
    project.format = static_cast<std::uint32_t>(yyjson_get_uint(format));

    Core::Result<yyjson_val *> engine = RequiredObject(root, kEngineKey);
    if (!engine) {
        return Core::Fail(engine.GetError().message);
    }
    Core::Result<std::string> version = RequiredString(engine.Value(), kEngineKey, kEngineVersionKey);
    Core::Result<std::string> path = RequiredString(engine.Value(), kEngineKey, kEnginePathKey);
    if (!version || !path) {
        return Core::Fail(!version ? version.GetError().message : path.GetError().message);
    }
    project.engineVersion = std::move(version).Value();
    project.enginePath = std::move(path).Value();

    Core::Result<yyjson_val *> game = RequiredObject(root, kGameKey);
    if (!game) {
        return Core::Fail(game.GetError().message);
    }
    Core::Result<std::string> name = RequiredString(game.Value(), kGameKey, kGameNameKey);
    Core::Result<std::string> gameNamespace = RequiredString(game.Value(), kGameKey, kGameNamespaceKey);
    if (!name || !gameNamespace) {
        return Core::Fail(!name ? name.GetError().message : gameNamespace.GetError().message);
    }
    project.gameName = std::move(name).Value();
    project.gameNamespace = std::move(gameNamespace).Value();

    if (yyjson_val *modules = Member(root, kModulesKey)) {
        if (!yyjson_is_arr(modules)) {
            return Core::Fail(std::format("{}: not a list of names", kModulesKey));
        }
        std::size_t index = 0;
        std::size_t count = 0;
        yyjson_val *module = nullptr;
        yyjson_arr_foreach(modules, index, count, module) {
            if (!yyjson_is_str(module)) {
                return Core::Fail(std::format("{}: not a list of names", kModulesKey));
            }
            project.modules.emplace_back(yyjson_get_str(module), yyjson_get_len(module));
        }
    }
    if (yyjson_val *plugins = Member(root, kPluginsKey)) {
        if (!yyjson_is_obj(plugins)) {
            return Core::Fail(std::format("{}: not an object", kPluginsKey));
        }
        std::size_t index = 0;
        std::size_t count = 0;
        yyjson_val *key = nullptr;
        yyjson_val *value = nullptr;
        yyjson_obj_foreach(plugins, index, count, key, value) {
            if (!yyjson_is_bool(value)) {
                return Core::Fail(std::format("{}.{}: not true or false", kPluginsKey, KeyOf(key)));
            }
            project.plugins.emplace_back(std::string(KeyOf(key)), yyjson_get_bool(value));
        }
    }
    if (yyjson_val *folders = Member(root, kFoldersKey)) {
        if (!yyjson_is_obj(folders)) {
            return Core::Fail(std::format("{}: not an object", kFoldersKey));
        }
        std::size_t index = 0;
        std::size_t count = 0;
        yyjson_val *key = nullptr;
        yyjson_val *value = nullptr;
        yyjson_obj_foreach(folders, index, count, key, value) {
            if (!yyjson_is_str(value)) {
                return Core::Fail(std::format("{}.{}: not a folder name", kFoldersKey, KeyOf(key)));
            }
            project.folders.emplace_back(std::string(KeyOf(key)),
                                         std::string(yyjson_get_str(value), yyjson_get_len(value)));
        }
    }

    // Every other section, kept as its JSON text.
    std::size_t index = 0;
    std::size_t count = 0;
    yyjson_val *key = nullptr;
    yyjson_val *value = nullptr;
    yyjson_obj_foreach(root, index, count, key, value) {
        if (IsKnownKey(KeyOf(key))) {
            continue;
        }
        const Text text(yyjson_val_write(value, YYJSON_WRITE_NOFLAG, nullptr));
        project.otherSections.emplace_back(std::string(KeyOf(key)), text ? std::string(text.get()) : std::string());
    }
    return project;
}

// ---- writing -----------------------------------------------------------------------------------------------------

std::string WriteProjectFile(const ProjectFile &project) {
    const MutableDocument document(yyjson_mut_doc_new(nullptr));
    yyjson_mut_doc *doc = document.get();
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    const auto key = [doc](std::string_view text) { return yyjson_mut_strncpy(doc, text.data(), text.size()); };
    const auto string = [doc](const std::string &text) { return yyjson_mut_strncpy(doc, text.data(), text.size()); };

    yyjson_mut_obj_add(root, key(kFormatKey), yyjson_mut_uint(doc, project.format));
    yyjson_mut_val *engine = yyjson_mut_obj(doc);
    yyjson_mut_obj_add(engine, key(kEngineVersionKey), string(project.engineVersion));
    yyjson_mut_obj_add(engine, key(kEnginePathKey), string(project.enginePath));
    yyjson_mut_obj_add(root, key(kEngineKey), engine);
    yyjson_mut_val *game = yyjson_mut_obj(doc);
    yyjson_mut_obj_add(game, key(kGameNameKey), string(project.gameName));
    yyjson_mut_obj_add(game, key(kGameNamespaceKey), string(project.gameNamespace));
    yyjson_mut_obj_add(root, key(kGameKey), game);
    yyjson_mut_val *modules = yyjson_mut_arr(doc);
    for (const std::string &module : project.modules) {
        yyjson_mut_arr_append(modules, string(module));
    }
    yyjson_mut_obj_add(root, key(kModulesKey), modules);
    yyjson_mut_val *plugins = yyjson_mut_obj(doc);
    for (const auto &[name, enabled] : project.plugins) {
        yyjson_mut_obj_add(plugins, string(name), yyjson_mut_bool(doc, enabled));
    }
    yyjson_mut_obj_add(root, key(kPluginsKey), plugins);
    yyjson_mut_val *folders = yyjson_mut_obj(doc);
    for (const auto &[role, folder] : project.folders) {
        yyjson_mut_obj_add(folders, string(role), string(folder));
    }
    yyjson_mut_obj_add(root, key(kFoldersKey), folders);

    // The other sections, from their text; the read documents live until the write below.
    std::vector<Document> sections;
    for (const auto &[name, text] : project.otherSections) {
        sections.emplace_back(yyjson_read(text.data(), text.size(), YYJSON_READ_NOFLAG));
        if (sections.back()) {
            yyjson_mut_obj_add(root, string(name),
                               yyjson_val_mut_copy(doc, yyjson_doc_get_root(sections.back().get())));
        }
    }
    const Text written(yyjson_mut_write(doc, YYJSON_WRITE_PRETTY_TWO_SPACES | YYJSON_WRITE_NEWLINE_AT_END, nullptr));
    return written ? std::string(written.get()) : std::string();
}

} // namespace Runic::ProjectManager
