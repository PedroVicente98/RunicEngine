// Process configuration (ProcessConfig.hpp): the declared settings, which are the settings files' schema, the two
// sources (each module's JSON file, the command line) and the problems they report. Nothing reads the environment.

#include "ProcessConfig.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include "Assert.hpp"
#include "SettingsJson.hpp"

namespace Runic::Core {

namespace {

using Detail::JsonType;
using Detail::JsonValue;

constexpr std::string_view kDefaultName = "default";
constexpr std::string_view kFileName = "file";
constexpr std::string_view kCommandLineName = "command line";

constexpr char kAssign = '=';       // between a key and its value on the command line
constexpr char kKeySeparator = '.'; // between the words of a key, and of a member's path in a file
constexpr char kWordJoiner = '_';   // may join the parts of one word
constexpr char kLineEnd = '\n';
constexpr int kDecimal = 10;
constexpr std::size_t kModuleAndName = 2; // the fewest words of a key

bool IsLower(char character) noexcept { return character >= 'a' && character <= 'z'; }
bool IsDigit(char character) noexcept { return character >= '0' && character <= '9'; }

// A key is lowercase words joined by dots, at least the module's and the setting's; a word starts with a letter and
// may hold digits and underscores.
bool IsKey(std::string_view key) noexcept {
    bool wordStart = true;
    std::size_t words = 0;
    for (const char character : key) {
        if (wordStart) {
            if (!IsLower(character)) {
                return false;
            }
            wordStart = false;
            ++words;
        } else if (character == kKeySeparator) {
            wordStart = true;
        } else if (!IsLower(character) && !IsDigit(character) && character != kWordJoiner) {
            return false;
        }
    }
    return !wordStart && words >= kModuleAndName;
}

std::string_view ModuleOf(std::string_view key) noexcept { return key.substr(0, key.find(kKeySeparator)); }

std::string Join(std::string_view prefix, std::string_view word) {
    return prefix.empty() ? std::string(word) : std::format("{}{}{}", prefix, kKeySeparator, word);
}

} // namespace

std::string_view ConfigSourceName(ConfigSource source) noexcept {
    switch (source) {
    case ConfigSource::Default:
        return kDefaultName;
    case ConfigSource::File:
        return kFileName;
    case ConfigSource::CommandLine:
        return kCommandLineName;
    }
    return kDefaultName;
}

struct ProcessConfig::Entry {
    SettingKind kind = SettingKind::Bool;
    std::string key;
    std::string help;
    ConfigSource source = ConfigSource::Default;
    bool setByFile = false; // a key twice in one file is a problem

    bool boolValue = false;
    bool boolDefault = false;
    std::int64_t intValue = 0;
    std::int64_t intDefault = 0;
    IntRange range;
    std::string textValue;
    std::string textDefault;
};

struct ProcessConfig::State {
    std::vector<Entry> entries;
    std::vector<ConfigProblem> problems;
    bool loaded = false;

    Entry *Find(std::string_view key) noexcept {
        const auto found = std::ranges::find(entries, key, &Entry::key);
        return found != entries.end() ? &*found : nullptr;
    }

    // Whether a declared key lies under this path ("server.listen" holds "server.listen.port").
    bool HoldsKeys(std::string_view path) const noexcept {
        return std::ranges::any_of(entries, [path](const Entry &entry) {
            return entry.key.size() > path.size() && entry.key.starts_with(path) &&
                   entry.key[path.size()] == kKeySeparator;
        });
    }

    void Report(std::string source, std::string message) {
        problems.push_back(ConfigProblem{std::move(source), std::move(message)});
    }

    void RangeProblem(const Entry &entry, std::string_view written, const std::string &where) {
        Report(where, std::format("{}: {} is outside {} to {}", entry.key, written, entry.range.min, entry.range.max));
    }

    void TypeProblem(const Entry &entry, JsonType type, std::string_view expected, const std::string &where) {
        Report(where, std::format("{}: {} is not {}", entry.key, Detail::JsonTypeName(type), expected));
    }

    // A file's value for a setting: JSON's own type must be the setting's.
    void AssignJson(Entry &entry, const JsonValue &value, const std::string &where) {
        switch (entry.kind) {
        case SettingKind::Bool:
            if (value.type != JsonType::Boolean) {
                TypeProblem(entry, value.type, std::format("{} or {}", kConfigTrue, kConfigFalse), where);
                return;
            }
            entry.boolValue = value.boolean;
            break;
        case SettingKind::Int:
            if (value.type == JsonType::LargeNumber) {
                RangeProblem(entry, value.text, where);
                return;
            }
            if (value.type != JsonType::WholeNumber) {
                TypeProblem(entry, value.type, "a whole number", where);
                return;
            }
            if (value.wholeNumber < entry.range.min || value.wholeNumber > entry.range.max) {
                RangeProblem(entry, std::to_string(value.wholeNumber), where);
                return;
            }
            entry.intValue = value.wholeNumber;
            break;
        case SettingKind::Text:
            if (value.type != JsonType::String) {
                TypeProblem(entry, value.type, "a string", where);
                return;
            }
            entry.textValue = value.text;
            break;
        }
        entry.source = ConfigSource::File;
    }

    // A command line's value for a setting, as text.
    void AssignText(Entry &entry, std::string_view text, const std::string &where) {
        switch (entry.kind) {
        case SettingKind::Bool:
            if (text != kConfigTrue && text != kConfigFalse) {
                Report(where, std::format("{}: '{}' is not {} or {}", entry.key, text, kConfigTrue, kConfigFalse));
                return;
            }
            entry.boolValue = text == kConfigTrue;
            break;
        case SettingKind::Int: {
            std::int64_t value = 0;
            const char *end = text.data() + text.size();
            const auto parsed = std::from_chars(text.data(), end, value, kDecimal);
            if (text.empty() || parsed.ptr != end || parsed.ec == std::errc::invalid_argument) {
                Report(where, std::format("{}: '{}' is not a whole number", entry.key, text));
                return;
            }
            if (parsed.ec == std::errc::result_out_of_range || value < entry.range.min || value > entry.range.max) {
                RangeProblem(entry, text, where);
                return;
            }
            entry.intValue = value;
            break;
        }
        case SettingKind::Text:
            entry.textValue = text;
            break;
        }
        entry.source = ConfigSource::CommandLine;
    }

    // An object's members: a member whose key is declared is that setting's value; an object that holds declared keys
    // is read deeper; anything else is unknown.
    void LoadMembers(const JsonValue &object, std::string_view keyPrefix, std::string_view pathPrefix,
                     std::string_view fileName) {
        for (const auto &[name, value] : object.members) {
            const std::string key = Join(keyPrefix, name);
            const std::string path = Join(pathPrefix, name);
            const std::string where = std::format("{} ({})", fileName, path);
            if (Entry *entry = Find(key)) {
                if (entry->setByFile) {
                    Report(where, std::format("{} is set twice in the file", key));
                    continue;
                }
                entry->setByFile = true;
                AssignJson(*entry, value, where);
            } else if (value.type == JsonType::Object && HoldsKeys(key)) {
                LoadMembers(value, key, path, fileName);
            } else {
                Report(where, std::format("unknown setting '{}'", key));
            }
        }
    }

    void LoadFile(const SettingsFile &file) {
        const Detail::JsonDocument document = Detail::ReadJson(file.text);
        if (!document.parsed) {
            Report(std::format("{}:{}:{}", file.name, document.error.line, document.error.column),
                   std::format("is not JSON: {}", document.error.reason));
            return;
        }
        if (document.root.type != JsonType::Object) {
            Report(std::string(file.name), "the file is not a JSON object");
            return;
        }
        LoadMembers(document.root, file.module, {}, file.name);
    }

    // Reads --key=value arguments (a key always has a dot); every other argument is another part of the program's.
    void LoadCommandLine(std::span<const std::string> arguments) {
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const std::string_view argument = arguments[index];
            if (argument == kSettingsFolderFlag) {
                if (index + 1 == arguments.size()) {
                    Report(std::format("{} {}", kCommandLineName, argument), "needs the folder of the settings files");
                }
                ++index; // the folder was read by whoever gave the files
                continue;
            }
            if (!argument.starts_with(kSettingFlagPrefix)) {
                continue;
            }
            const std::string_view body = argument.substr(kSettingFlagPrefix.size());
            const std::size_t assign = body.find(kAssign);
            const std::string_view key = body.substr(0, assign);
            if (!key.empty() && key.find(kKeySeparator) == std::string_view::npos) {
                continue; // a flag such as --quit-after
            }
            const std::string where = std::format("{} {}", kCommandLineName, argument);
            if (assign == std::string_view::npos || key.empty()) {
                Report(where, std::format("needs {}key{}value", kSettingFlagPrefix, kAssign));
                continue;
            }
            Entry *entry = Find(key);
            if (entry == nullptr) {
                Report(where, std::format("unknown setting '{}'", key));
                continue;
            }
            AssignText(*entry, body.substr(assign + 1), where);
        }
    }
};

ProcessConfig::ProcessConfig() : m_State(std::make_unique<State>()) {}

ProcessConfig::~ProcessConfig() = default;

std::uint32_t ProcessConfig::Declare(SettingKind kind, std::string_view key,
                                     std::string_view help) {
    RUNIC_ASSERT_MSG(!m_State->loaded, "a setting was declared after the configuration was loaded");
    RUNIC_ASSERT_MSG(IsKey(key), "a setting's key is lowercase words joined by dots, the first naming its module");
    RUNIC_ASSERT_MSG(m_State->Find(key) == nullptr, "a setting was declared twice");
    Entry entry;
    entry.kind = kind;
    entry.key = key;
    entry.help = help;
    m_State->entries.push_back(std::move(entry));
    return static_cast<std::uint32_t>(m_State->entries.size() - 1);
}

BoolSetting ProcessConfig::DeclareBool(std::string_view key, bool defaultValue,
                                       std::string_view help) {
    const std::uint32_t index = Declare(SettingKind::Bool, key, help);
    m_State->entries[index].boolValue = m_State->entries[index].boolDefault = defaultValue;
    return BoolSetting(index);
}

IntSetting ProcessConfig::DeclareInt(std::string_view key, std::int64_t defaultValue,
                                     IntRange range, std::string_view help) {
    RUNIC_ASSERT_MSG(range.min <= defaultValue && defaultValue <= range.max,
                     "a setting's default is outside its range");
    const std::uint32_t index = Declare(SettingKind::Int, key, help);
    m_State->entries[index].intValue = m_State->entries[index].intDefault = defaultValue;
    m_State->entries[index].range = range;
    return IntSetting(index);
}

TextSetting ProcessConfig::DeclareText(std::string_view key, std::string_view defaultValue,
                                       std::string_view help) {
    const std::uint32_t index = Declare(SettingKind::Text, key, help);
    m_State->entries[index].textValue = m_State->entries[index].textDefault = defaultValue;
    return TextSetting(index);
}

Result<void> ProcessConfig::Load(const ConfigInputs &inputs) {
    RUNIC_ASSERT_MSG(!m_State->loaded, "a configuration is loaded once");
    m_State->loaded = true;
    // In the order of precedence: the command line overwrites what the files set.
    for (const SettingsFile &file : inputs.files) {
        m_State->LoadFile(file);
    }
    m_State->LoadCommandLine(inputs.arguments);
    if (m_State->problems.empty()) {
        return {};
    }
    std::string message = std::format("{} configuration problem(s)", m_State->problems.size());
    for (const ConfigProblem &problem : m_State->problems) {
        message += std::format("{}  {}: {}", kLineEnd, problem.source, problem.message);
    }
    return Fail(std::move(message));
}

Result<void> ProcessConfig::LoadForProcess(std::span<const std::string> arguments) {
    // Each file's name and text, kept alive for Load's views.
    struct ReadFile {
        std::string module;
        std::string name;
        std::string text;
    };
    std::vector<ReadFile> read;
    const auto flag = std::ranges::find(arguments, kSettingsFolderFlag);
    if (flag != arguments.end() && std::next(flag) != arguments.end()) {
        const std::filesystem::path folder = *std::next(flag);
        std::error_code error;
        if (!std::filesystem::is_directory(folder, error)) {
            m_State->Report(std::format("{} {} {}", kCommandLineName, kSettingsFolderFlag, folder.string()),
                            "the folder does not exist");
        } else {
            for (const std::string &module : Modules()) {
                const std::filesystem::path path = folder / (module + std::string(kSettingsFileExtension));
                if (!std::filesystem::exists(path, error)) {
                    continue; // the module keeps its defaults
                }
                std::ifstream file(path, std::ios::binary);
                if (!std::filesystem::is_regular_file(path, error) || !file) {
                    m_State->Report(path.string(), "the file cannot be read");
                    continue;
                }
                ReadFile entry{module, path.string(), {}};
                entry.text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
                if (file.bad()) {
                    m_State->Report(path.string(), "the file cannot be read");
                    continue;
                }
                read.push_back(std::move(entry));
            }
        }
    }
    std::vector<SettingsFile> files;
    files.reserve(read.size());
    for (const ReadFile &file : read) {
        files.push_back(SettingsFile{file.module, file.name, file.text});
    }
    ConfigInputs inputs;
    inputs.files = files;
    inputs.arguments = arguments;
    return Load(inputs);
}

std::vector<std::string> ProcessConfig::Modules() const {
    std::vector<std::string> modules;
    for (const Entry &entry : m_State->entries) {
        const std::string_view module = ModuleOf(entry.key);
        if (std::ranges::find(modules, module) == modules.end()) {
            modules.emplace_back(module);
        }
    }
    return modules;
}

bool ProcessConfig::IsLoaded() const noexcept { return m_State->loaded; }

std::span<const ConfigProblem> ProcessConfig::Problems() const noexcept {
    return m_State->problems;
}

bool ProcessConfig::Get(BoolSetting setting) const noexcept {
    RUNIC_ASSERT(setting.Index() < m_State->entries.size());
    return m_State->entries[setting.Index()].boolValue;
}

std::int64_t ProcessConfig::Get(IntSetting setting) const noexcept {
    RUNIC_ASSERT(setting.Index() < m_State->entries.size());
    return m_State->entries[setting.Index()].intValue;
}

std::string_view ProcessConfig::Get(TextSetting setting) const noexcept {
    RUNIC_ASSERT(setting.Index() < m_State->entries.size());
    return m_State->entries[setting.Index()].textValue;
}

ConfigSource ProcessConfig::SourceAt(std::uint32_t index) const noexcept {
    RUNIC_ASSERT(index < m_State->entries.size());
    return m_State->entries[index].source;
}

std::uint32_t ProcessConfig::Count() const noexcept {
    return static_cast<std::uint32_t>(m_State->entries.size());
}

SettingInfo ProcessConfig::Describe(std::uint32_t index) const {
    RUNIC_ASSERT(index < m_State->entries.size());
    const Entry &entry = m_State->entries[index];
    SettingInfo info;
    info.key = entry.key;
    info.help = entry.help;
    info.kind = entry.kind;
    info.source = entry.source;
    switch (entry.kind) {
    case SettingKind::Bool:
        info.value = entry.boolValue ? kConfigTrue : kConfigFalse;
        info.defaultValue = entry.boolDefault ? kConfigTrue : kConfigFalse;
        break;
    case SettingKind::Int:
        info.value = std::to_string(entry.intValue);
        info.defaultValue = std::to_string(entry.intDefault);
        break;
    case SettingKind::Text:
        info.value = entry.textValue;
        info.defaultValue = entry.textDefault;
        break;
    }
    return info;
}

} // namespace Runic::Core
