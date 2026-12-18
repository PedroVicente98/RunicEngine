// EDT-2's acceptance tests for the project model: the .runicproject read and written back (the sections EDT-2 does
// not read survive), the Engine version check, a project created from the runic-mmo template (its folders, its
// project file, the IDE bridge files) and opened, and the recent projects. The panel's tests are in
// ProjectPanelTests.cpp.

#include "Project.hpp"
#include "ProjectFile.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::ProjectManager;

namespace {

// RunicDocs' example (Scenes, prefabs and the project file › The project file).
constexpr const char *kDocsExample = R"({
  "runic": 2,
  "engine": { "version": "0.6.0", "path": "../RunicEngine" },
  "game": { "name": "TestGame", "namespace": "game" },
  "modules": ["Shared", "Server", "Client", "Editor"],
  "plugins": { "RunicPlatform": true },
  "folders": { "content": "Content", "world": "World", "data": "Data" },
  "worlds": {
    "main": { "scene": "World/Main.runicscene", "topology": "mesh", "targetPlayersPerSimulation": 300 }
  },
  "export": { "server": "TestGameServer", "client": "TestGameClient", "platforms": ["linux-x64"] },
  "cook": { "cellSizeM": 64 }
})";

std::filesystem::path TempFolder(const char *name) {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "runic_project_tests" / name;
    std::filesystem::remove_all(folder);
    return folder;
}

std::string ReadText(const std::filesystem::path &file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string Message(std::string_view json) {
    const auto project = ParseProjectFile(json);
    return project ? std::string("read") : project.GetError().message;
}

} // namespace

// ---- the project file --------------------------------------------------------------------------------------------

TEST(ProjectFile, ReadsTheDocsExample) {
    const auto project = ParseProjectFile(kDocsExample);
    ASSERT_TRUE(project) << project.GetError().message;
    const ProjectFile &p = project.Value();
    EXPECT_EQ(p.format, 2u);
    EXPECT_EQ(p.engineVersion, "0.6.0");
    EXPECT_EQ(p.enginePath, "../RunicEngine");
    EXPECT_EQ(p.gameName, "TestGame");
    EXPECT_EQ(p.gameNamespace, "game");
    EXPECT_EQ(p.modules, (std::vector<std::string>{"Shared", "Server", "Client", "Editor"}));
    ASSERT_EQ(p.plugins.size(), 1u);
    EXPECT_EQ(p.plugins[0], (std::pair<std::string, bool>{"RunicPlatform", true}));
    ASSERT_EQ(p.folders.size(), 3u);
    EXPECT_EQ(p.folders[1], (std::pair<std::string, std::string>{"world", "World"}));
    ASSERT_EQ(p.otherSections.size(), 3u);
    EXPECT_EQ(p.otherSections[0].first, "worlds");
    EXPECT_EQ(p.otherSections[2].first, "cook");
}

TEST(ProjectFile, WritingKeepsWhatItDoesNotRead) {
    const auto first = ParseProjectFile(kDocsExample);
    ASSERT_TRUE(first);
    const std::string written = WriteProjectFile(first.Value());
    const auto second = ParseProjectFile(written);
    ASSERT_TRUE(second) << second.GetError().message << "\n" << written;
    EXPECT_EQ(second.Value().modules, first.Value().modules);
    EXPECT_EQ(second.Value().folders, first.Value().folders);
    EXPECT_EQ(second.Value().otherSections, first.Value().otherSections);
    EXPECT_NE(written.find("\"targetPlayersPerSimulation\": 300"), std::string::npos) << written;
    EXPECT_EQ(WriteProjectFile(second.Value()), written); // a second save changes nothing
}

TEST(ProjectFile, AFileThatCannotBeReadSaysWhereItIsWrong) {
    EXPECT_NE(Message("{ nope").find("not JSON"), std::string::npos);
    EXPECT_EQ(Message(R"({"runic": 2, "game": {"name": "A", "namespace": "a"}})"), "engine: missing");
    EXPECT_EQ(Message(R"({"runic": 3, "engine": {"version": "0.1.0", "path": "."},
                         "game": {"name": "A", "namespace": "a"}})"),
              "runic: format 3 is newer than this Engine reads (2)");
    EXPECT_EQ(
        Message(R"({"runic": 2, "engine": {"version": 1, "path": "."}, "game": {"name": "A", "namespace": "a"}})"),
        "engine.version: not a string");
    EXPECT_EQ(Message(R"({"runic": 2, "engine": {"version": "0.1.0", "path": "."},
                         "game": {"name": "A", "namespace": "a"}, "modules": "Shared"})"),
              "modules: not a list of names");
}

TEST(EngineVersion, ParsesAndCompares) {
    const auto version = EngineVersion::Parse("0.6.12");
    ASSERT_TRUE(version);
    EXPECT_EQ(version.Value(), (EngineVersion{0, 6, 12}));
    EXPECT_EQ(version.Value().Text(), "0.6.12");
    EXPECT_LT((EngineVersion{0, 6, 0}), (EngineVersion{0, 10, 0}));
    EXPECT_FALSE(EngineVersion::Parse("0.6"));
    EXPECT_FALSE(EngineVersion::Parse("0.x.1"));
    EXPECT_FALSE(EngineVersion::Parse("0.6.1-beta"));
}

TEST(EngineVersion, AProjectThatAsksForAnotherEngineSaysSo) {
    ProjectFile project;
    project.engineVersion = CurrentEngineVersion().Text();
    const EngineCheck same = CheckEngine(project);
    EXPECT_TRUE(same.matches);
    EXPECT_TRUE(same.message.empty());

    project.engineVersion = "0.6.0";
    const EngineCheck other = CheckEngine(project, EngineVersion{0, 1, 0});
    EXPECT_FALSE(other.matches);
    EXPECT_EQ(other.message, "This project asks for Engine 0.6.0; this is Engine 0.1.0.");

    project.engineVersion = "six";
    const EngineCheck unreadable = CheckEngine(project, EngineVersion{0, 1, 0});
    EXPECT_FALSE(unreadable.matches);
    EXPECT_EQ(unreadable.message,
              "This project asks for Engine \"six\", which is not a version; this is Engine 0.1.0.");
}

// ---- New and Open ------------------------------------------------------------------------------------------------

TEST(NewProject, CopiesTheTemplateWithTheProjectsValues) {
    NewProjectSpec spec;
    spec.folder = TempFolder("new") / "MyTestGame";
    spec.name = "MyTestGame";
    spec.gameNamespace = "game";
    const auto created = CreateProject(spec);
    ASSERT_TRUE(created) << created.GetError().message;
    const Project &project = created.Value();
    EXPECT_EQ(project.file, spec.folder / "MyTestGame.runicproject");
    EXPECT_TRUE(project.engine.matches) << project.engine.message;
    EXPECT_EQ(project.data.gameName, "MyTestGame");
    EXPECT_EQ(project.data.gameNamespace, "game");
    EXPECT_EQ(project.data.engineVersion, CurrentEngineVersion().Text());
    // engine.path leads back to the Engine.
    EXPECT_TRUE(std::filesystem::equivalent(project.root / project.data.enginePath, EngineFolder()));
    // The IDE bridge and the build.
    for (const char *file : {"CMakeLists.txt", "CMakePresets.json", "go.work", ".vscode/tasks.json",
                             ".vscode/settings.json", ".gitignore", "README.md"}) {
        EXPECT_TRUE(std::filesystem::exists(project.root / file)) << file;
    }
    EXPECT_NE(ReadText(project.root / "CMakePresets.json").find("CMAKE_EXPORT_COMPILE_COMMANDS"), std::string::npos);
    // Every folder the project file names, kept in git by a .gitkeep.
    ASSERT_FALSE(project.data.folders.empty());
    for (const auto &[role, folder] : project.data.folders) {
        EXPECT_TRUE(std::filesystem::is_directory(project.root / folder)) << role;
    }
    // No template value is left anywhere.
    for (const auto &entry : std::filesystem::recursive_directory_iterator(project.root)) {
        if (entry.is_regular_file()) {
            EXPECT_EQ(ReadText(entry.path()).find("@RUNIC_"), std::string::npos) << entry.path();
        }
    }
    EXPECT_FALSE(std::filesystem::exists(project.root / std::string(kTemplateProjectFile)));
}

TEST(NewProject, RefusesBadValuesBeforeWritingAnything) {
    const std::filesystem::path base = TempFolder("refused");
    NewProjectSpec spec;
    spec.folder = base / "Bad";
    spec.gameNamespace = "game";
    spec.name = "lowercase";
    EXPECT_FALSE(CreateProject(spec));
    spec.name = "Has Space";
    EXPECT_FALSE(CreateProject(spec));
    spec.name = "Good";
    spec.gameNamespace = "Not-A-Namespace";
    EXPECT_FALSE(CreateProject(spec));
    spec.gameNamespace = "game";
    spec.templateFolder = base / "no_such_template";
    EXPECT_FALSE(CreateProject(spec));
    EXPECT_FALSE(std::filesystem::exists(spec.folder));

    spec.templateFolder = EngineTemplatesFolder() / kDefaultTemplate;
    std::filesystem::create_directories(spec.folder);
    std::ofstream(spec.folder / "taken.txt") << "x";
    const auto used = CreateProject(spec);
    ASSERT_FALSE(used);
    EXPECT_NE(used.GetError().message.find("not empty"), std::string::npos);
}

TEST(OpenProject, OpensAFileOrTheProjectInAFolder) {
    const std::filesystem::path folder = TempFolder("open");
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "TestGame.runicproject") << kDocsExample;
    const auto byFile = OpenProject(folder / "TestGame.runicproject");
    ASSERT_TRUE(byFile) << byFile.GetError().message;
    EXPECT_EQ(byFile.Value().root, folder);
    EXPECT_EQ(byFile.Value().data.gameName, "TestGame");
    const auto byFolder = OpenProject(folder);
    ASSERT_TRUE(byFolder);
    EXPECT_EQ(byFolder.Value().file, folder / "TestGame.runicproject");
    // The docs' example asks for Engine 0.6.0: the project opens and says so.
    EXPECT_EQ(byFolder.Value().engine.matches, CurrentEngineVersion() == (EngineVersion{0, 6, 0}));

    const std::filesystem::path empty = TempFolder("open_empty");
    std::filesystem::create_directories(empty);
    const auto none = OpenProject(empty);
    ASSERT_FALSE(none);
    EXPECT_NE(none.GetError().message.find("no .runicproject"), std::string::npos);
}

TEST(OpenProject, ATemplateIsNotOpenedButNamedAsATemplate) {
    // The owner opened Templates/runic-mmo/template.runicproject and got "@RUNIC_ENGINE_VERSION@ is not a version":
    // a template says what it is instead, by file and by folder.
    const std::filesystem::path runicMmo = EngineTemplatesFolder() / kDefaultTemplate;
    EXPECT_TRUE(IsProjectTemplate(runicMmo));
    EXPECT_TRUE(IsProjectTemplate(runicMmo / kTemplateProjectFile));
    for (const std::filesystem::path &path : {runicMmo, runicMmo / std::filesystem::path(kTemplateProjectFile)}) {
        const auto opened = OpenProject(path);
        ASSERT_FALSE(opened);
        EXPECT_NE(opened.GetError().message.find("is a project template"), std::string::npos)
            << opened.GetError().message;
    }
    const std::filesystem::path folder = TempFolder("not_a_template");
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "TestGame.runicproject") << kDocsExample;
    EXPECT_FALSE(IsProjectTemplate(folder));
    EXPECT_EQ(NewProjectSpec{}.gameNamespace, kDefaultGameNamespace);
}

TEST(RecentProjects, KeepsTheNewestFirstAndForgetsMissingOnes) {
    const std::filesystem::path folder = TempFolder("recent");
    std::filesystem::create_directories(folder);
    std::vector<std::filesystem::path> files;
    for (int i = 0; i < 12; ++i) {
        files.push_back(folder / ("P" + std::to_string(i) + ".runicproject"));
        std::ofstream(files.back()) << "{}";
    }
    RecentProjects recent(folder / "recent.json");
    for (const auto &file : files) {
        recent.Add(file);
    }
    recent.Add(files[3]); // again: to the front
    const std::vector<std::filesystem::path> listed = RecentProjects(folder / "recent.json").List();
    ASSERT_EQ(listed.size(), kRecentProjects);
    EXPECT_EQ(listed[0], files[3]);
    EXPECT_EQ(listed[1], files[11]);
    std::filesystem::remove(files[11]);
    EXPECT_EQ(recent.List().size(), kRecentProjects - 1);
}
