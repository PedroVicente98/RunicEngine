#include "ProcessConfig.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace Runic::Core;

namespace {

// CORE-8's acceptance tests (RunicDocs v5): defaults, then each module's JSON settings file checked against the
// declared settings, then --key=value on the command line; never the environment.

// The settings of an imaginary server, one of each kind and a few more to tell the sources apart.
struct TestSettings {
    explicit TestSettings(ProcessConfig &config)
        : workers(config.DeclareInt("simulation.workers", 1, IntRange{1, 64}, "Worker threads")),
          port(config.DeclareInt("network.port", 7777, IntRange{1, 65535}, "The port to listen on")),
          offset(config.DeclareInt("test.offset", 0, IntRange{-100, 100}, "A signed value")),
          overlay(config.DeclareBool("development.overlay", false, "Show the overlay")),
          strict(config.DeclareBool("development.strict", true, "Stop on a warning")),
          dataPath(config.DeclareText("paths.data", "Data", "Where cooked data is")),
          name(config.DeclareText("server.name", "engine:test_server", "The server's name")),
          listenPort(config.DeclareInt("server.listen.port", 7000, IntRange{1, 65535}, "A nested key")) {}

    IntSetting workers;
    IntSetting port;
    IntSetting offset;
    BoolSetting overlay;
    BoolSetting strict;
    TextSetting dataPath;
    TextSetting name;
    IntSetting listenPort;
};

std::vector<std::string> ProblemLines(const ProcessConfig &config) {
    std::vector<std::string> lines;
    for (const ConfigProblem &problem : config.Problems()) {
        lines.push_back(problem.source + ": " + problem.message);
    }
    return lines;
}

} // namespace

TEST(ProcessConfig, ASettingKeepsItsDefaultWhenNoSourceSetsIt) {
    ProcessConfig config;
    const TestSettings settings(config);
    EXPECT_FALSE(config.IsLoaded());

    ASSERT_TRUE(config.Load({}));

    EXPECT_TRUE(config.IsLoaded());
    EXPECT_EQ(config.Get(settings.workers), 1);
    EXPECT_EQ(config.Get(settings.port), 7777);
    EXPECT_FALSE(config.Get(settings.overlay));
    EXPECT_TRUE(config.Get(settings.strict));
    EXPECT_EQ(config.Get(settings.dataPath), "Data");
    EXPECT_EQ(config.SourceOf(settings.workers), ConfigSource::Default);
    EXPECT_EQ(config.SourceOf(settings.dataPath), ConfigSource::Default);
    EXPECT_TRUE(config.Problems().empty());
}

TEST(ProcessConfig, EachSourceWinsOverTheOnesBeforeIt) {
    ProcessConfig config;
    const TestSettings settings(config);

    // workers is set by the file and the command line, the path by the file alone, the name by nothing.
    const std::vector<std::string> arguments = {"RunicServer", "--simulation.workers=4"};
    const std::vector<SettingsFile> files = {
        {"simulation", "Settings/simulation.json", R"({"workers": 2})"},
        {"paths", "Settings/paths.json", R"({"data": "/srv/data"})"},
    };
    ConfigInputs inputs;
    inputs.files = files;
    inputs.arguments = arguments;

    ASSERT_TRUE(config.Load(inputs));

    EXPECT_EQ(config.Get(settings.workers), 4);
    EXPECT_EQ(config.SourceOf(settings.workers), ConfigSource::CommandLine);
    EXPECT_EQ(config.Get(settings.dataPath), "/srv/data");
    EXPECT_EQ(config.SourceOf(settings.dataPath), ConfigSource::File);
    EXPECT_EQ(config.Get(settings.name), "engine:test_server");
    EXPECT_EQ(config.SourceOf(settings.name), ConfigSource::Default);
}

TEST(ProcessConfig, EverySourceAloneSetsEveryKind) {
    {
        ProcessConfig config;
        const TestSettings settings(config);
        const std::vector<SettingsFile> files = {
            {"test", "test.json", R"({"offset": -42})"},
            {"development", "development.json", R"({"overlay": true, "strict": false})"},
            {"server", "server.json", R"({"name": "a b \"c\" é"})"},
        };
        ConfigInputs inputs;
        inputs.files = files;
        ASSERT_TRUE(config.Load(inputs));
        EXPECT_EQ(config.Get(settings.offset), -42);
        EXPECT_TRUE(config.Get(settings.overlay));
        EXPECT_FALSE(config.Get(settings.strict));
        EXPECT_EQ(config.Get(settings.name), "a b \"c\" \xc3\xa9"); // JSON's escapes, UTF-8 kept
    }
    {
        ProcessConfig config;
        const TestSettings settings(config);
        const std::vector<std::string> arguments = {"--test.offset=7", "--development.overlay=true",
                                                    "--paths.data=", "--server.name=a=b c"};
        ConfigInputs inputs;
        inputs.arguments = arguments;
        ASSERT_TRUE(config.Load(inputs));
        EXPECT_EQ(config.Get(settings.offset), 7);
        EXPECT_TRUE(config.Get(settings.overlay));
        EXPECT_EQ(config.Get(settings.dataPath), ""); // an empty text is a value
        EXPECT_EQ(config.SourceOf(settings.dataPath), ConfigSource::CommandLine);
        EXPECT_EQ(config.Get(settings.name), "a=b c"); // everything after the first '='
    }
}

TEST(ProcessConfig, ANestedObjectIsADeeperKey) {
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<SettingsFile> files = {
        {"server", "server.json", R"({"name": "engine:test", "listen": {"port": 9000}})"},
    };
    ConfigInputs inputs;
    inputs.files = files;
    ASSERT_TRUE(config.Load(inputs));
    EXPECT_EQ(config.Get(settings.listenPort), 9000);
    EXPECT_EQ(config.SourceOf(settings.listenPort), ConfigSource::File);
}

TEST(ProcessConfig, AnUnknownKeyIsReportedWithItsSource) {
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"--quit-after", "10", "--network.prot=1", "--headless"};
    const std::vector<SettingsFile> files = {
        {"simulation", "Settings/simulation.json", R"({"workers": 2, "wokers": 3})"},
        {"server", "Settings/server.json", R"({"listen": {"prot": 1}})"},
    };
    ConfigInputs inputs;
    inputs.files = files;
    inputs.arguments = arguments;

    const Result<void> loaded = config.Load(inputs);

    ASSERT_FALSE(loaded);
    EXPECT_EQ(ProblemLines(config),
              (std::vector<std::string>{"Settings/simulation.json (wokers): unknown setting 'simulation.wokers'",
                                        "Settings/server.json (listen.prot): unknown setting 'server.listen.prot'",
                                        "command line --network.prot=1: unknown setting 'network.prot'"}));
    // The error carries the same lines, so a program that only logs it says everything.
    const std::string &message = loaded.GetError().message;
    EXPECT_NE(message.find("3 configuration problem(s)"), std::string::npos);
    for (const std::string &line : ProblemLines(config)) {
        EXPECT_NE(message.find(line), std::string::npos) << line;
    }
    // What no problem touched is still resolved.
    EXPECT_EQ(config.Get(settings.workers), 2);
}

TEST(ProcessConfig, ABadValueIsReportedWithItsSource) {
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"--test.offset=1.5", "--development.strict=TRUE",
                                                "--network.port=99999999999999999999"};
    const std::vector<SettingsFile> files = {
        {"simulation", "simulation.json", R"({"workers": "many"})"},
        {"network", "network.json", R"({"port": 70000})"},
        {"development", "development.json", R"({"overlay": "yes", "strict": 1})"},
        {"test", "test.json", R"({"offset": 2.5})"},
        {"paths", "paths.json", R"({"data": {"cooked": "x"}})"},
    };
    ConfigInputs inputs;
    inputs.files = files;
    inputs.arguments = arguments;

    ASSERT_FALSE(config.Load(inputs));

    EXPECT_EQ(ProblemLines(config),
              (std::vector<std::string>{
                  "simulation.json (workers): simulation.workers: a string is not a whole number",
                  "network.json (port): network.port: 70000 is outside 1 to 65535",
                  "development.json (overlay): development.overlay: a string is not true or false",
                  "development.json (strict): development.strict: a number is not true or false",
                  "test.json (offset): test.offset: a number with a fraction is not a whole number",
                  "paths.json (data): paths.data: an object is not a string",
                  "command line --test.offset=1.5: test.offset: '1.5' is not a whole number",
                  "command line --development.strict=TRUE: development.strict: 'TRUE' is not true or false",
                  "command line --network.port=99999999999999999999: network.port: 99999999999999999999 is "
                  "outside 1 to 65535"}));
    // A bad value changes nothing: the setting keeps what an earlier source or its default gave.
    EXPECT_EQ(config.Get(settings.workers), 1);
    EXPECT_EQ(config.SourceOf(settings.workers), ConfigSource::Default);
    EXPECT_EQ(config.Get(settings.port), 7777);
    EXPECT_TRUE(config.Get(settings.strict));
}

TEST(ProcessConfig, MalformedFilesAndFlagsAreReported) {
    {
        ProcessConfig config;
        const TestSettings settings(config);
        const std::vector<SettingsFile> files = {
            {"simulation", "simulation.json", "{\n  \"workers\": 2,\n  \"workers\" 3\n}"},
            {"network", "network.json", "[1, 2]"},
            {"test", "test.json", R"({"offset": 1, "offset": 2})"},
        };
        ConfigInputs inputs;
        inputs.files = files;
        ASSERT_FALSE(config.Load(inputs));
        const std::vector<std::string> lines = ProblemLines(config);
        ASSERT_EQ(lines.size(), 3u);
        EXPECT_TRUE(lines[0].starts_with("simulation.json:3:")) << lines[0]; // the line of the error
        EXPECT_NE(lines[0].find("is not JSON"), std::string::npos) << lines[0];
        EXPECT_EQ(lines[1], "network.json: the file is not a JSON object");
        EXPECT_EQ(lines[2], "test.json (offset): test.offset is set twice in the file");
        EXPECT_EQ(config.Get(settings.workers), 1); // a file that is not JSON sets nothing
        EXPECT_EQ(config.Get(settings.offset), 1);  // the first stands
    }
    {
        ProcessConfig config;
        const TestSettings settings(config);
        const std::vector<std::string> arguments = {"--simulation.workers", "4", "--=3", "--settings"};
        ConfigInputs inputs;
        inputs.arguments = arguments;
        ASSERT_FALSE(config.Load(inputs));
        EXPECT_EQ(ProblemLines(config),
                  (std::vector<std::string>{"command line --simulation.workers: needs --key=value",
                                            "command line --=3: needs --key=value",
                                            "command line --settings: needs the folder of the settings files"}));
        EXPECT_EQ(config.Get(settings.workers), 1);
    }
}

TEST(ProcessConfig, TheLastSetOnTheCommandLineWins) {
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"--simulation.workers=2", "--settings", "ignored-by-load",
                                                "--simulation.workers=6"};
    ConfigInputs inputs;
    inputs.arguments = arguments;
    ASSERT_TRUE(config.Load(inputs));
    EXPECT_EQ(config.Get(settings.workers), 6);
}

TEST(ProcessConfig, DescribeListsEverySettingWithItsValueAndSource) {
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"--development.overlay=true"};
    const std::vector<SettingsFile> files = {{"simulation", "simulation.json", R"({"workers": 12})"}};
    ConfigInputs inputs;
    inputs.files = files;
    inputs.arguments = arguments;
    ASSERT_TRUE(config.Load(inputs));

    ASSERT_EQ(config.Count(), 8u);
    const SettingInfo workers = config.Describe(settings.workers.Index());
    EXPECT_EQ(workers.key, "simulation.workers");
    EXPECT_EQ(workers.help, "Worker threads");
    EXPECT_EQ(workers.kind, SettingKind::Int);
    EXPECT_EQ(workers.source, ConfigSource::File);
    EXPECT_EQ(workers.value, "12");
    EXPECT_EQ(workers.defaultValue, "1");
    const SettingInfo overlay = config.Describe(settings.overlay.Index());
    EXPECT_EQ(overlay.kind, SettingKind::Bool);
    EXPECT_EQ(overlay.source, ConfigSource::CommandLine);
    EXPECT_EQ(overlay.value, "true");
    EXPECT_EQ(overlay.defaultValue, "false");
    const SettingInfo name = config.Describe(settings.name.Index());
    EXPECT_EQ(name.kind, SettingKind::Text);
    EXPECT_EQ(name.value, "engine:test_server");
    EXPECT_EQ(name.source, ConfigSource::Default);

    EXPECT_EQ(config.Modules(),
              (std::vector<std::string>{"simulation", "network", "test", "development", "paths", "server"}));
    EXPECT_EQ(ConfigSourceName(ConfigSource::Default), "default");
    EXPECT_EQ(ConfigSourceName(ConfigSource::File), "file");
    EXPECT_EQ(ConfigSourceName(ConfigSource::CommandLine), "command line");
}

#if !defined(_WIN32)

#include <unistd.h> // getpid

namespace {

// A settings folder in the test's temporary folder, removed with the fixture.
class ProcessConfigFolder : public testing::Test {
  protected:
    void SetUp() override {
        m_Folder = std::filesystem::temp_directory_path() / ("runic_settings_test_" + std::to_string(::getpid()));
        std::filesystem::create_directories(m_Folder);
    }
    void TearDown() override {
        std::filesystem::remove_all(m_Folder);
        ::unsetenv("RUNIC_CFG_SIMULATION_WORKERS");
        ::unsetenv("SIMULATION_WORKERS");
        ::unsetenv("simulation.workers");
    }
    void Write(const std::string &module, const std::string &text) const {
        std::ofstream file(m_Folder / (module + ".json"), std::ios::binary);
        file << text;
    }

    std::filesystem::path m_Folder;
};

} // namespace

TEST_F(ProcessConfigFolder, LoadForProcessReadsEachModulesFileThenTheCommandLine) {
    Write("simulation", R"({"workers": 2})");
    Write("network", R"({"port": 8000})");
    Write("paths", R"({"data": "/srv/data"})");
    Write("unrelated", R"({"anything": 1})"); // another process's module: not read

    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"RunicServer", "--settings", m_Folder.string(),
                                                "--simulation.workers=4"};
    const Result<void> loaded = config.LoadForProcess(arguments);

    ASSERT_TRUE(loaded) << loaded.GetError().message;
    EXPECT_EQ(config.Get(settings.workers), 4);
    EXPECT_EQ(config.Get(settings.port), 8000);
    EXPECT_EQ(config.Get(settings.dataPath), "/srv/data");
    EXPECT_EQ(config.SourceOf(settings.dataPath), ConfigSource::File);
    EXPECT_EQ(config.SourceOf(settings.offset), ConfigSource::Default); // no test.json: its defaults
}

TEST_F(ProcessConfigFolder, AProblemInAFileNamesTheFile) {
    Write("simulation", R"({"workers": 0})");
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"--settings", m_Folder.string()};
    ASSERT_FALSE(config.LoadForProcess(arguments));
    EXPECT_EQ(ProblemLines(config), (std::vector<std::string>{(m_Folder / "simulation.json").string() +
                                                              " (workers): simulation.workers: 0 is outside 1 to 64"}));
}

// CORE-8's Done when: an environment variable changes nothing.
TEST_F(ProcessConfigFolder, AnEnvironmentVariableChangesNothing) {
    ::setenv("RUNIC_CFG_SIMULATION_WORKERS", "9", 1); // version 4's form
    ::setenv("SIMULATION_WORKERS", "9", 1);
    ::setenv("simulation.workers", "9", 1);
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"RunicServer", "--settings", m_Folder.string()};
    ASSERT_TRUE(config.LoadForProcess(arguments));
    EXPECT_EQ(config.Get(settings.workers), 1);
    EXPECT_EQ(config.SourceOf(settings.workers), ConfigSource::Default);
}

TEST_F(ProcessConfigFolder, AFolderThatDoesNotExistIsReported) {
    ProcessConfig config;
    const TestSettings settings(config);
    const std::filesystem::path missing = m_Folder / "missing";
    const std::vector<std::string> arguments = {"--settings", missing.string()};
    ASSERT_FALSE(config.LoadForProcess(arguments));
    EXPECT_EQ(ProblemLines(config), (std::vector<std::string>{"command line --settings " + missing.string() +
                                                              ": the folder does not exist"}));
}

TEST_F(ProcessConfigFolder, AFileThatCannotBeReadIsReported) {
    std::filesystem::create_directories(m_Folder / "simulation.json"); // a folder where the file should be
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"--settings", m_Folder.string()};
    ASSERT_FALSE(config.LoadForProcess(arguments));
    EXPECT_EQ(ProblemLines(config),
              (std::vector<std::string>{(m_Folder / "simulation.json").string() + ": the file cannot be read"}));
    EXPECT_EQ(config.Get(settings.workers), 1);
}

TEST_F(ProcessConfigFolder, NoFlagMeansNoFiles) {
    Write("simulation", R"({"workers": 2})");
    ProcessConfig config;
    const TestSettings settings(config);
    const std::vector<std::string> arguments = {"RunicServer", "--quit-after", "60"};
    ASSERT_TRUE(config.LoadForProcess(arguments));
    EXPECT_EQ(config.SourceOf(settings.workers), ConfigSource::Default);
}

#endif // !defined(_WIN32)

#if RUNIC_ASSERTS_ENABLED

TEST(ProcessConfigDeathTest, DeclaringAKeyTwiceIsAProgrammingError) {
    ProcessConfig config;
    config.DeclareBool("test.flag", false, "");
    EXPECT_DEATH(config.DeclareInt("test.flag", 0, IntRange{0, 1}, ""), "declared twice");
}

TEST(ProcessConfigDeathTest, DeclaringAfterLoadIsAProgrammingError) {
    ProcessConfig config;
    ASSERT_TRUE(config.Load({}));
    EXPECT_DEATH(config.DeclareBool("test.flag", false, ""), "after the configuration was loaded");
}

TEST(ProcessConfigDeathTest, AKeyMustBeLowercaseWordsJoinedByDots) {
    ProcessConfig config;
    EXPECT_DEATH(config.DeclareBool("Test.Flag", false, ""), "lowercase words");
    EXPECT_DEATH(config.DeclareBool("test..flag", false, ""), "lowercase words");
    EXPECT_DEATH(config.DeclareBool("test.", false, ""), "lowercase words");
}

TEST(ProcessConfigDeathTest, AKeyNamesItsModuleAndASetting) {
    ProcessConfig config;
    EXPECT_DEATH(config.DeclareBool("workers", false, ""), "lowercase words");
}

TEST(ProcessConfigDeathTest, ADefaultOutsideItsRangeIsAProgrammingError) {
    ProcessConfig config;
    EXPECT_DEATH(config.DeclareInt("test.count", 0, IntRange{1, 4}, ""), "outside its range");
}

#endif // RUNIC_ASSERTS_ENABLED
