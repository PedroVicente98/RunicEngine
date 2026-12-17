#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Result.hpp"

// Process configuration: the typed settings a process reads once at start (RunicDocs › Modules, work packages ›
// CORE-8; Scenes, prefabs and the project file › JSON with a schema, 8 December 2026). Each setting has a default and
// may be set by its module's JSON settings file, then by the command line; a later source wins over an earlier one.
// The declared settings are the files' schema: an unknown key, a value of the wrong JSON type or outside its range is
// reported with where it came from (the file and the key's path, a command-line argument), all at once, so a typo
// never becomes a silent default. Nothing is read from environment variables.
//
//   settings files   one JSON object per module, named after the key's first word: "simulation.workers" is
//                    {"workers": 4} in simulation.json; a nested object is a deeper key ({"net": {"port": 1}} in
//                    server.json is "server.net.port"); bool, whole number and string are JSON's own types
//   command line     --key=value, as often as needed ("--simulation.workers=4"); --settings <folder> names the
//                    folder of the settings files

namespace Runic::Core {

// Where a setting's value came from, in the order of precedence: each wins over the ones before.
enum class ConfigSource : std::uint8_t { Default, File, CommandLine };

// "default", "file" or "command line".
std::string_view ConfigSourceName(ConfigSource source) noexcept;

enum class SettingKind : std::uint8_t {
    Bool, // true or false
    Int,  // a whole number in decimal, inside the range the setting declares
    Text, // any text
};

// The flag that names the folder of the settings files, and the start of a setting on the command line.
inline constexpr std::string_view kSettingsFolderFlag = "--settings";
inline constexpr std::string_view kSettingFlagPrefix = "--";
// A settings file's extension: the module's name, then this.
inline constexpr std::string_view kSettingsFileExtension = ".json";

// How a Bool is written on the command line (JSON writes its own true and false).
inline constexpr std::string_view kConfigTrue = "true";
inline constexpr std::string_view kConfigFalse = "false";

// The handle of a declared setting; reading through it needs no lookup by name.
template <SettingKind Kind> class Setting {
  public:
    constexpr Setting() noexcept = default;
    constexpr bool IsValid() const noexcept { return m_Index != kInvalidIndex; }
    constexpr std::uint32_t Index() const noexcept { return m_Index; }

  private:
    friend class ProcessConfig;

    static constexpr std::uint32_t kInvalidIndex = 0xFFFF'FFFF;

    constexpr explicit Setting(std::uint32_t index) noexcept : m_Index(index) {}

    std::uint32_t m_Index = kInvalidIndex;
};

using BoolSetting = Setting<SettingKind::Bool>;
using IntSetting = Setting<SettingKind::Int>;
using TextSetting = Setting<SettingKind::Text>;

// The values an Int setting accepts, both ends included.
struct IntRange {
    std::int64_t min = 0;
    std::int64_t max = 0;
};

// One thing wrong in the sources: where it is and what is wrong with it.
struct ConfigProblem {
    std::string source;  // "Settings/simulation.json (workers)", "command line --simulation.workers=0"
    std::string message; // "unknown setting 'a'", "simulation.workers: 0 is outside 1 to 64"
};

// One module's settings file, as read.
struct SettingsFile {
    std::string_view module; // the keys' first word: "simulation"
    std::string_view name;   // how problems name the file: "Settings/simulation.json"
    std::string_view text;   // its JSON
};

// What Load reads. Each part may be empty.
struct ConfigInputs {
    std::span<const SettingsFile> files;    // at most one per module
    std::span<const std::string> arguments; // the command line; the program's name may be first
};

// A setting as a tool or a start-up log lists it.
struct SettingInfo {
    std::string_view key;
    std::string_view help;
    SettingKind kind = SettingKind::Bool;
    ConfigSource source = ConfigSource::Default;
    std::string value;        // as it would be written in a source
    std::string defaultValue; // the same for the default
};

class ProcessConfig {
  public:
    ProcessConfig();
    ~ProcessConfig();

    ProcessConfig(const ProcessConfig &) = delete;
    ProcessConfig &operator=(const ProcessConfig &) = delete;

    // Declares a setting, before Load. A key is at least two lowercase words joined by dots, with digits and
    // underscores; the first names the module and its settings file ("simulation.workers"). Declaring one twice is a
    // programming error.
    BoolSetting DeclareBool(std::string_view key, bool defaultValue, std::string_view help);
    IntSetting DeclareInt(std::string_view key, std::int64_t defaultValue, IntRange range,
                          std::string_view help);
    TextSetting DeclareText(std::string_view key, std::string_view defaultValue,
                            std::string_view help);

    // Resolves every setting from the inputs, once. On failure the error lists every problem, one
    // per line, and Problems() has them one by one; settings no problem touched are resolved.
    Result<void> Load(const ConfigInputs &inputs);

    // The same for the running process: reads, from the folder --settings names (no flag, no files), the settings
    // file of every module that declared a setting (a module without its file keeps its defaults), then loads with
    // the given command line.
    Result<void> LoadForProcess(std::span<const std::string> arguments);

    // The modules that declared settings (each key's first word), in the order of their first declaration.
    std::vector<std::string> Modules() const;

    bool IsLoaded() const noexcept;
    std::span<const ConfigProblem> Problems() const noexcept;

    // The resolved values; the defaults before Load. Thread-safe once loaded. The text stays
    // valid while the configuration lives.
    bool Get(BoolSetting setting) const noexcept;
    std::int64_t Get(IntSetting setting) const noexcept;
    std::string_view Get(TextSetting setting) const noexcept;

    template <SettingKind Kind> ConfigSource SourceOf(Setting<Kind> setting) const noexcept {
        return SourceAt(setting.Index());
    }

    // Every setting in the order it was declared, for a start-up log or a listing.
    std::uint32_t Count() const noexcept;
    SettingInfo Describe(std::uint32_t index) const;

  private:
    struct Entry;
    struct State;

    std::uint32_t Declare(SettingKind kind, std::string_view key, std::string_view help);
    ConfigSource SourceAt(std::uint32_t index) const noexcept;

    std::unique_ptr<State> m_State;
};

} // namespace Runic::Core
