// The scene file (SceneFile.hpp): read line by line, checked, and written canonically.

#include "SceneFile.hpp"

#include "ContentId.hpp"
#include "Format/SceneText.hpp"

#include <charconv>
#include <format>
#include <unordered_map>

namespace Runic::Scene {

namespace {

constexpr std::string_view kSectionMark = "===";
constexpr std::string_view kSectionOpen = "=== ";
constexpr std::string_view kSectionClose = " ===";
constexpr char kSyntaxOpen = '(';
constexpr char kSyntaxClose = ')';
constexpr std::string_view kHeaderAssign = " = ";
constexpr std::string_view kIdMark = "@id ";
constexpr std::string_view kEntityOpen = " {";
constexpr std::string_view kEntityClose = "}";
constexpr std::string_view kComponentIndent = "  ";
constexpr std::string_view kComponentSeparator = ": ";
constexpr char kLineEnd = '\n';
constexpr std::uint32_t kFirstLine = 1;
constexpr int kDecimal = 10;

struct Line {
    std::string_view text; // without its line end
    std::size_t start = 0; // offset of the line in the file
    std::size_t next = 0;  // offset of the next line
    std::uint32_t number = 0;
};

std::vector<Line> SplitLines(std::string_view text) {
    std::vector<Line> lines;
    std::size_t at = 0;
    std::uint32_t number = kFirstLine;
    while (at < text.size()) {
        const std::size_t end = text.find(kLineEnd, at);
        const std::size_t stop = end == std::string_view::npos ? text.size() : end;
        std::string_view line = text.substr(at, stop - at);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const std::size_t next = end == std::string_view::npos ? text.size() : end + 1;
        lines.push_back(Line{line, at, next, number++});
        at = next;
    }
    return lines;
}

std::string_view Trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    return text;
}

// "=== entities (flecs) ===": the name and the syntax, or nothing when the line is no section line.
bool ReadSectionLine(std::string_view line, std::string &name, std::string &syntax) {
    if (!line.starts_with(kSectionOpen) || !line.ends_with(kSectionClose)) {
        return false;
    }
    std::string_view inner = line.substr(kSectionOpen.size(), line.size() - kSectionOpen.size() - kSectionClose.size());
    const std::size_t open = inner.find(kSyntaxOpen);
    if (open == std::string_view::npos || inner.back() != kSyntaxClose) {
        return false;
    }
    name = std::string(Trim(inner.substr(0, open)));
    syntax = std::string(inner.substr(open + 1, inner.size() - open - 2));
    return !name.empty();
}

template <class T> bool ReadNumber(std::string_view text, T &value) {
    const auto [end, code] = std::from_chars(text.data(), text.data() + text.size(), value, kDecimal);
    return code == std::errc() && end == text.data() + text.size();
}

bool IsEntityName(std::string_view name) {
    if (name.empty()) {
        return false;
    }
    for (const char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

class Problems {
  public:
    Problems(std::vector<SceneProblem> &out, std::string_view file) : m_Out(out), m_File(file) {}

    void Add(std::uint32_t line, const std::string &sentence) {
        const Content::ContentSource source = Detail::SourceIn(m_File, line);
        m_Out.push_back(SceneProblem{std::format("{}: {}", source.ToText(), sentence), source});
    }
    std::string At(std::uint32_t line) const { return Detail::SourceIn(m_File, line).ToText(); }

  private:
    std::vector<SceneProblem> &m_Out;
    std::string_view m_File;
};

// The entities section: "@id N", "name {", one component per line, "}".
void ReadEntities(std::span<const Line> lines, SceneDocument &scene, Problems &problems) {
    std::unordered_map<std::uint64_t, std::uint32_t> idLines;
    std::unordered_map<std::string, std::uint32_t> nameLines;
    std::optional<std::uint64_t> pendingId;
    std::uint32_t pendingLine = Content::kNoLine;
    std::optional<SceneEntityRecord> open;
    bool skipOpen = false;

    const auto close = [&] {
        if (open && !skipOpen) {
            scene.entities.push_back(std::move(*open));
        }
        open.reset();
        skipOpen = false;
    };

    for (const Line &line : lines) {
        const std::string_view text = Trim(line.text);
        if (open) {
            if (text == kEntityClose) {
                close();
                continue;
            }
            if (text.empty()) {
                continue;
            }
            const std::size_t separator = text.find(kComponentSeparator);
            if (separator == std::string_view::npos) {
                problems.Add(line.number, std::format("\"{}\" is no component line (component: value)", text));
                continue;
            }
            const std::string component = Detail::ComponentIdFromDotted(text.substr(0, separator));
            const Core::Result<Content::ContentId> id = Content::ContentId::Parse(component);
            if (!id) {
                problems.Add(line.number, std::format("{} is not a component's content ID ({}); the component is "
                                                      "skipped",
                                                      text.substr(0, separator), id.GetError().message));
                continue;
            }
            Core::Result<SceneValue> value = ParseValue(text.substr(separator + kComponentSeparator.size()));
            if (!value) {
                problems.Add(line.number, std::format("{}: the value does not read ({}); the component is skipped",
                                                      component, value.GetError().message));
                continue;
            }
            open->components.push_back(SceneComponentRecord{component, std::move(value).Value(), line.number});
            continue;
        }
        if (text.empty()) {
            continue;
        }
        if (text.starts_with(kIdMark)) {
            std::uint64_t id = 0;
            if (!ReadNumber(Trim(text.substr(kIdMark.size())), id) || id < kFirstStableId) {
                problems.Add(line.number, std::format("\"{}\" is no stable ID", text));
                continue;
            }
            pendingId = id;
            pendingLine = line.number;
            continue;
        }
        if (text.ends_with(kEntityOpen)) {
            const std::string name(Trim(text.substr(0, text.size() - kEntityOpen.size())));
            open = SceneEntityRecord{};
            open->name = name;
            open->line = pendingId ? pendingLine : line.number;
            if (pendingId) {
                open->stableId = *pendingId;
            } else {
                open->stableId = scene.nextStableId++;
            }
            pendingId.reset();
            if (!IsEntityName(name)) {
                problems.Add(open->line, std::format("\"{}\" is no entity name (letters, digits and '_'); the entity "
                                                     "is skipped",
                                                     name));
                skipOpen = true;
            } else if (const auto seen = idLines.find(open->stableId); seen != idLines.end()) {
                problems.Add(open->line, std::format("stable ID {} is used twice (first at {}); the entity {} is "
                                                     "skipped",
                                                     open->stableId, problems.At(seen->second), name));
                skipOpen = true;
            } else if (const auto named = nameLines.find(name); named != nameLines.end()) {
                problems.Add(open->line, std::format("the name {} is used twice (first at {}); the entity with "
                                                     "stable ID {} is skipped",
                                                     name, problems.At(named->second), open->stableId));
                skipOpen = true;
            } else {
                idLines.emplace(open->stableId, open->line);
                nameLines.emplace(name, open->line);
                if (open->stableId >= scene.nextStableId) {
                    scene.nextStableId = open->stableId + 1;
                }
            }
            continue;
        }
        problems.Add(line.number, std::format("\"{}\" is neither an @id nor an entity", text));
    }
    if (open) {
        problems.Add(open->line, std::format("the entity {} is not closed; it is skipped", open->name));
    }
}

} // namespace

namespace Detail {

Content::ContentSource SourceIn(std::string_view file, std::uint32_t line) {
    constexpr std::string_view kNoFile = "the scene text";
    return file.empty() ? Content::FromCode(kNoFile) : Content::FromFile(file, line);
}

std::string ComponentIdFromDotted(std::string_view dotted) {
    std::string id(dotted);
    const std::size_t first = id.find('.');
    if (first == std::string::npos) {
        return id;
    }
    id[first] = Content::kNamespaceSeparator;
    for (std::size_t i = first + 1; i < id.size(); ++i) {
        if (id[i] == '.') {
            id[i] = Content::kNamePartSeparator;
        }
    }
    return id;
}

std::string DottedFromComponentId(std::string_view id) {
    std::string dotted(id);
    for (char &c : dotted) {
        if (c == Content::kNamespaceSeparator || c == Content::kNamePartSeparator) {
            c = '.';
        }
    }
    return dotted;
}

} // namespace Detail

std::optional<std::string_view> SceneDocument::Header(std::string_view key) const {
    for (const SceneHeaderEntry &entry : header) {
        if (entry.key == key) {
            return std::string_view(entry.valueText);
        }
    }
    return std::nullopt;
}

Core::Result<SceneRead> ParseScene(std::string_view text, std::string_view file) {
    const std::vector<Line> lines = SplitLines(text);
    const std::string_view first = lines.empty() ? std::string_view() : lines.front().text;
    std::uint32_t format = 0;
    if (!first.starts_with(kSceneMagic) || first.size() <= kSceneMagic.size() || first[kSceneMagic.size()] != ' ' ||
        !ReadNumber(first.substr(kSceneMagic.size() + 1), format)) {
        return Core::Fail(std::format("{}: not a scene: the first line is not \"{} <format>\"",
                                      Detail::SourceIn(file, kFirstLine).ToText(), kSceneMagic));
    }
    if (format > kSceneFormat) {
        return Core::Fail(
            std::format("{} {} is a newer format than this Engine reads ({})", kSceneMagic, format, kSceneFormat));
    }
    SceneRead read;
    SceneDocument &scene = read.document;
    scene.format = format;
    scene.file = std::string(file);
    Problems problems(read.problems, file);

    std::size_t index = 1;
    for (; index < lines.size(); ++index) {
        const Line &line = lines[index];
        if (line.text.starts_with(kSectionMark)) {
            break;
        }
        const std::string_view entry = Trim(line.text);
        if (entry.empty()) {
            continue;
        }
        const std::size_t assign = entry.find(kHeaderAssign);
        if (assign == std::string_view::npos) {
            problems.Add(line.number, std::format("\"{}\" is no header line (key = value)", entry));
            continue;
        }
        const std::string_view key = Trim(entry.substr(0, assign));
        const std::string_view value = Trim(entry.substr(assign + kHeaderAssign.size()));
        if (key == kNextIdKey) {
            if (!ReadNumber(value, scene.nextStableId) || scene.nextStableId < kFirstStableId) {
                problems.Add(line.number, std::format("{} = {} is no stable ID", kNextIdKey, value));
                scene.nextStableId = kFirstStableId;
            }
            continue;
        }
        scene.header.push_back(SceneHeaderEntry{std::string(key), std::string(value)});
    }

    // The sections, each to the next section line.
    while (index < lines.size()) {
        SceneSection section;
        if (!ReadSectionLine(lines[index].text, section.name, section.syntax)) {
            problems.Add(lines[index].number, std::format("\"{}\" is no section line", lines[index].text));
            ++index;
            continue;
        }
        section.line = lines[index].number;
        const std::size_t body = ++index;
        std::string name;
        std::string syntax;
        while (index < lines.size() && !ReadSectionLine(lines[index].text, name, syntax)) {
            ++index;
        }
        if (section.name == kEntitiesSection) {
            ReadEntities(std::span<const Line>(lines).subspan(body, index - body), scene, problems);
        } else {
            const std::size_t start = body < lines.size() ? lines[body].start : text.size();
            const std::size_t end = index < lines.size() ? lines[index].start : text.size();
            section.text = std::string(text.substr(start, end - start));
        }
        scene.sections.push_back(std::move(section));
    }
    return read;
}

std::string WriteScene(const SceneDocument &scene) {
    std::string out = std::format("{} {}\n", kSceneMagic, scene.format);
    for (const SceneHeaderEntry &entry : scene.header) {
        out += std::format("{}{}{}\n", entry.key, kHeaderAssign, entry.valueText);
    }
    out += std::format("{}{}{}\n\n", kNextIdKey, kHeaderAssign, scene.nextStableId);

    const auto writeEntities = [&] {
        out += std::format("{}{} {}{}{}{}\n", kSectionOpen, kEntitiesSection, kSyntaxOpen, kEntitiesSyntax,
                           kSyntaxClose, kSectionClose);
        for (const SceneEntityRecord &entity : scene.entities) {
            out += std::format("{}{}\n{}{}\n", kIdMark, entity.stableId, entity.name, kEntityOpen);
            for (const SceneComponentRecord &component : entity.components) {
                out += std::format("{}{}{}{}\n", kComponentIndent, Detail::DottedFromComponentId(component.component),
                                   kComponentSeparator, WriteValue(component.value));
            }
            out += std::format("{}\n\n", kEntityClose);
        }
    };
    bool entitiesWritten = false;
    for (const SceneSection &section : scene.sections) {
        if (section.name == kEntitiesSection) {
            writeEntities();
            entitiesWritten = true;
            continue;
        }
        out += std::format("{}{} {}{}{}{}\n", kSectionOpen, section.name, kSyntaxOpen, section.syntax, kSyntaxClose,
                           kSectionClose);
        out += section.text;
    }
    if (!entitiesWritten && !scene.entities.empty()) {
        writeEntities();
    }
    return out;
}

} // namespace Runic::Scene
