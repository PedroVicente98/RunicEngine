// runic-cook: headless cooking (RunicDocs › Repositories, build targets and processes › Processes; Tools (Engine) ›
// Cooker). A plain command-line program: a cook runs once and exits, so it needs no frame loop or layers.
//
//   runic-cook --project <folder> [--namespace engine|game]
//       imports every source under <folder>/Content into <folder>/Build/Cache (Runic::Importer; unchanged sources
//       are skipped), reads every <folder>/World/*.runicscene with the assets its placements name, and cooks them
//       into <folder>/Build/Cooked (Runic::Cooker). Exit code 0 when everything imported and cooked, 1 when anything
//       failed, 2 for a wrong command line. Problems go to the standard error, one per line.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ContentId.hpp"
#include "Cooker.hpp"
#include "Importer.hpp"
#include "ProjectInput.hpp"

namespace {

namespace fs = std::filesystem;
using namespace Runic;

constexpr int kExitCooked = 0;
constexpr int kExitFailed = 1;
constexpr int kExitUsage = 2;

constexpr std::string_view kProjectOption = "--project";
constexpr std::string_view kNamespaceOption = "--namespace";
constexpr std::string_view kContentFolder = "Content";
constexpr std::string_view kWorldFolder = "World";
constexpr std::string_view kCacheFolder = "Build/Cache";
constexpr std::string_view kCookedFolder = "Build/Cooked";
constexpr std::string_view kSceneExtension = ".runicscene";
constexpr std::string_view kUsage = "usage: runic-cook --project <folder> [--namespace engine|game]";

// One line to a stream: what C++23's std::println does.
template <class... Args> void Line(std::FILE *stream, std::format_string<Args...> format, Args &&...args) {
    std::fputs((std::format(format, std::forward<Args>(args)...) + "\n").c_str(), stream);
}

struct Options {
    fs::path project;
    Content::ContentNamespace ns = Content::ContentNamespace::Game;
};

bool ParseOptions(std::span<char *const> args, Options &options) {
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        const bool hasValue = i + 1 < args.size();
        if (arg == kProjectOption && hasValue) {
            options.project = args[++i];
        } else if (arg == kNamespaceOption && hasValue) {
            const std::string_view value = args[++i];
            if (value == Content::kEngineNamespace) {
                options.ns = Content::ContentNamespace::Engine;
            } else if (value == Content::kGameNamespace) {
                options.ns = Content::ContentNamespace::Game;
            } else {
                Line(stderr, "runic-cook: unknown namespace '{}'", value);
                return false;
            }
        } else {
            Line(stderr, "runic-cook: unknown or incomplete option '{}'", arg);
            return false;
        }
    }
    return !options.project.empty();
}

std::vector<fs::path> ScenesOf(const fs::path &world) {
    std::vector<fs::path> scenes;
    std::error_code error;
    for (const fs::directory_entry &entry : fs::recursive_directory_iterator(world, error)) {
        if (entry.is_regular_file() && entry.path().extension() == kSceneExtension) {
            scenes.push_back(entry.path());
        }
    }
    std::ranges::sort(scenes);
    return scenes;
}

bool ReadText(const fs::path &file, std::string &text) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream all;
    all << in.rdbuf();
    text = all.str();
    return true;
}

} // namespace

int main(int argc, char **argv) {
    Options options;
    if (!ParseOptions({argv, static_cast<std::size_t>(argc)}, options)) {
        Line(stderr, "{}", kUsage);
        return kExitUsage;
    }
    bool failed = false;

    if (!fs::is_directory(options.project / kContentFolder)) {
        Line(stderr, "runic-cook: {} has no {} folder", options.project.generic_string(), kContentFolder);
        return kExitFailed;
    }

    // Import.
    Importer::ImportSpec spec;
    spec.contentRoot = options.project;
    spec.cacheFolder = options.project / kCacheFolder;
    spec.contentNamespace = options.ns;
    const Importer::ImportReport imported = Importer::ImportFolder(spec, fs::path(kContentFolder)); // under the root
    for (const std::string &problem : imported.problems) {
        Line(stderr, "{}", problem);
    }
    Line(stdout, "runic-cook: imported {}, unchanged {}, failed {}", imported.imported, imported.unchanged,
         imported.failed);
    failed = failed || imported.failed > 0; // a problem alone is a note (a skipped node)

    const auto cache = Importer::ImportCache::Open(spec.cacheFolder);
    if (!cache) {
        Line(stderr, "runic-cook: {}", cache.GetError().message);
        return kExitFailed;
    }

    // Read the scenes.
    std::vector<Cooker::CookScene> scenes;
    for (const fs::path &file : ScenesOf(options.project / kWorldFolder)) {
        const std::string relative = fs::relative(file, options.project).generic_string();
        std::string text;
        if (!ReadText(file, text)) {
            Line(stderr, "{}: cannot be read", relative);
            failed = true;
            continue;
        }
        const auto name = Importer::ContentNameFromPath(fs::relative(file, options.project), options.ns);
        if (!name) {
            Line(stderr, "{}: {}", relative, name.GetError().message);
            failed = true;
            continue;
        }
        std::vector<std::string> problems;
        auto scene = Cooker::ReadCookScene(text, relative, name.Value(), cache.Value(), problems);
        for (const std::string &problem : problems) {
            Line(stderr, "{}", problem);
        }
        failed = failed || !problems.empty();
        if (!scene) {
            Line(stderr, "{}", scene.GetError().message);
            failed = true;
            continue;
        }
        Line(stdout, "runic-cook: scene {} ({} placements)", name.Value().Text(), scene.Value().placements.size());
        scenes.push_back(std::move(scene.Value()));
    }

    // Cook.
    Cooker::CookSettings settings;
    settings.output = options.project / kCookedFolder;
    const Cooker::CookReport report = Cooker::Cook(scenes, settings);
    for (const std::string &warning : report.warnings) {
        Line(stderr, "warning: {}", warning);
    }
    for (const std::string &problem : report.problems) {
        Line(stderr, "{}", problem);
    }
    if (!report.succeeded) {
        Line(stderr, "runic-cook: the cook failed; the previous cook is left as it was");
        return kExitFailed;
    }
    Line(stdout, "runic-cook: cooked {} scene(s): {} mesh(es), {} collision(s), {} cell(s), {} file(s) into {}",
         scenes.size(), report.meshes, report.collisions, report.cells, report.written.size(),
         settings.output.generic_string());
    return failed ? kExitFailed : kExitCooked;
}
