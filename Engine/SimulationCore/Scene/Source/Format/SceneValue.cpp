// A component's value as text (SceneValue.hpp): Flecs Script's value syntax, written canonically.

#include "SceneValue.hpp"

#include <array>
#include <charconv>
#include <format>
#include <system_error>

namespace Runic::Scene {

namespace {

constexpr std::string_view kTrue = "true";
constexpr std::string_view kFalse = "false";
constexpr std::string_view kItemSeparator = ", ";
constexpr std::string_view kFieldSeparator = ": ";
constexpr std::size_t kNumberChars = 64; // more than the longest shortest-form double

std::string_view KindName(SceneValue::Kind kind) {
    switch (kind) {
    case SceneValue::Kind::Bool:
        return "true or false";
    case SceneValue::Kind::Integer:
        return "an integer";
    case SceneValue::Kind::Number:
        return "a number";
    case SceneValue::Kind::Text:
        return "text";
    case SceneValue::Kind::List:
        return "a list";
    case SceneValue::Kind::Object:
        return "an object";
    }
    return "a value";
}

Core::Error WrongKind(SceneValue::Kind found, SceneValue::Kind wanted) {
    return Core::Error{std::format("is {}, not {}", KindName(found), KindName(wanted))};
}

template <class T> void AppendNumber(std::string &out, T value) {
    std::array<char, kNumberChars> buffer{};
    const auto [end, code] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    out.append(buffer.data(), code == std::errc() ? end : buffer.data());
}

void AppendText(std::string &out, std::string_view text) {
    out += '"';
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out += c;
        }
    }
    out += '"';
}

void Append(std::string &out, const SceneValue &value);

void AppendList(std::string &out, const SceneValue &value) {
    out += '[';
    bool first = true;
    for (const SceneValue &item : value.Items()) {
        if (!first) {
            out += kItemSeparator;
        }
        first = false;
        Append(out, item);
    }
    out += ']';
}

void AppendObject(std::string &out, const SceneValue &value) {
    out += '{';
    bool first = true;
    for (const auto &[name, field] : value.Fields()) {
        if (!first) {
            out += kItemSeparator;
        }
        first = false;
        out += name;
        out += kFieldSeparator;
        Append(out, field);
    }
    out += '}';
}

// ---- reading -------------------------------------------------------------------------------------------------

class ValueReader {
  public:
    explicit ValueReader(std::string_view text) : m_Text(text) {}

    Core::Result<SceneValue> ReadAll() {
        Core::Result<SceneValue> value = Read();
        if (!value) {
            return value;
        }
        SkipSpace();
        if (m_At != m_Text.size()) {
            return Fail("text after the value");
        }
        return value;
    }

  private:
    Core::Result<SceneValue> Read() {
        SkipSpace();
        if (m_At >= m_Text.size()) {
            return Fail("expected a value");
        }
        const char c = m_Text[m_At];
        if (c == '{') {
            return ReadObject();
        }
        if (c == '[') {
            return ReadList();
        }
        if (c == '"') {
            Core::Result<std::string> text = ReadText();
            if (!text) {
                return Core::Fail(text.GetError().message);
            }
            return SceneValue::Text(std::move(text).Value());
        }
        if (m_Text.substr(m_At, kTrue.size()) == kTrue) {
            m_At += kTrue.size();
            return SceneValue::Bool(true);
        }
        if (m_Text.substr(m_At, kFalse.size()) == kFalse) {
            m_At += kFalse.size();
            return SceneValue::Bool(false);
        }
        return ReadNumber();
    }

    Core::Result<SceneValue> ReadObject() {
        ++m_At; // '{'
        SceneValue object = SceneValue::Object();
        SkipSpace();
        if (Peek() == '}') {
            ++m_At;
            return object;
        }
        while (true) {
            SkipSpace();
            const std::size_t start = m_At;
            while (m_At < m_Text.size() && IsNameChar(m_Text[m_At])) {
                ++m_At;
            }
            if (m_At == start) {
                return Fail("expected a field name");
            }
            const std::string_view name = m_Text.substr(start, m_At - start);
            SkipSpace();
            if (Peek() != ':') {
                return Fail("expected ':' after a field name");
            }
            ++m_At;
            Core::Result<SceneValue> field = Read();
            if (!field) {
                return field;
            }
            object.Add(name, std::move(field).Value());
            SkipSpace();
            if (Peek() == ',') {
                ++m_At;
                continue;
            }
            if (Peek() == '}') {
                ++m_At;
                return object;
            }
            return Fail("expected ',' or '}' in an object");
        }
    }

    Core::Result<SceneValue> ReadList() {
        ++m_At; // '['
        SceneValue list = SceneValue::List();
        SkipSpace();
        if (Peek() == ']') {
            ++m_At;
            return list;
        }
        while (true) {
            Core::Result<SceneValue> item = Read();
            if (!item) {
                return item;
            }
            list.Append(std::move(item).Value());
            SkipSpace();
            if (Peek() == ',') {
                ++m_At;
                continue;
            }
            if (Peek() == ']') {
                ++m_At;
                return list;
            }
            return Fail("expected ',' or ']' in a list");
        }
    }

    Core::Result<std::string> ReadText() {
        ++m_At; // '"'
        std::string text;
        while (m_At < m_Text.size()) {
            const char c = m_Text[m_At++];
            if (c == '"') {
                return text;
            }
            if (c != '\\') {
                text += c;
                continue;
            }
            if (m_At >= m_Text.size()) {
                break;
            }
            const char escaped = m_Text[m_At++];
            switch (escaped) {
            case 'n':
                text += '\n';
                break;
            case 't':
                text += '\t';
                break;
            case '"':
            case '\\':
                text += escaped;
                break;
            default:
                --m_At;
                return Core::Fail(std::format("at {}: '\\{}' is no escape", m_At, escaped));
            }
        }
        return Core::Fail(std::format("at {}: the text is not closed", m_At));
    }

    Core::Result<SceneValue> ReadNumber() {
        const std::size_t start = m_At;
        bool fraction = false;
        while (m_At < m_Text.size()) {
            const char c = m_Text[m_At];
            if (c == '.' || c == 'e' || c == 'E') {
                fraction = true;
            } else if (!(c == '-' || c == '+' || (c >= '0' && c <= '9'))) {
                break;
            }
            ++m_At;
        }
        const char *first = m_Text.data() + start;
        const char *last = m_Text.data() + m_At;
        if (first == last) {
            m_At = start;
            return Fail("expected a value");
        }
        if (!fraction) {
            std::int64_t integer = 0;
            const auto [end, code] = std::from_chars(first, last, integer);
            if (code == std::errc() && end == last) {
                return SceneValue::Integer(integer);
            }
        }
        double number = 0.0;
        const auto [end, code] = std::from_chars(first, last, number);
        if (code != std::errc() || end != last) {
            m_At = start;
            return Fail("not a number");
        }
        return SceneValue::Number(number);
    }

    static bool IsNameChar(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }
    char Peek() const { return m_At < m_Text.size() ? m_Text[m_At] : '\0'; }
    void SkipSpace() {
        while (m_At < m_Text.size() &&
               (m_Text[m_At] == ' ' || m_Text[m_At] == '\t' || m_Text[m_At] == '\n' || m_Text[m_At] == '\r')) {
            ++m_At;
        }
    }
    Core::Error Fail(std::string_view why) const { return Core::Error{std::format("at {}: {}", m_At, why)}; }

    std::string_view m_Text;
    std::size_t m_At = 0;
};

void Append(std::string &out, const SceneValue &value) {
    switch (value.GetKind()) {
    case SceneValue::Kind::Bool:
        out += value.AsBool().Value() ? kTrue : kFalse;
        break;
    case SceneValue::Kind::Integer:
        AppendNumber(out, value.AsInteger().Value());
        break;
    case SceneValue::Kind::Number:
        value.WrittenAsFloat() ? AppendNumber(out, static_cast<float>(value.AsNumber().Value()))
                               : AppendNumber(out, value.AsNumber().Value());
        break;
    case SceneValue::Kind::Text:
        AppendText(out, value.AsText().Value());
        break;
    case SceneValue::Kind::List:
        AppendList(out, value);
        break;
    case SceneValue::Kind::Object:
        AppendObject(out, value);
        break;
    }
}

} // namespace

SceneValue SceneValue::Bool(bool value) {
    SceneValue made;
    made.m_Kind = Kind::Bool;
    made.m_Bool = value;
    return made;
}

SceneValue SceneValue::Integer(std::int64_t value) {
    SceneValue made;
    made.m_Kind = Kind::Integer;
    made.m_Integer = value;
    return made;
}

SceneValue SceneValue::Number(double value) {
    SceneValue made;
    made.m_Kind = Kind::Number;
    made.m_Number = value;
    return made;
}

SceneValue SceneValue::Float(float value) {
    SceneValue made = Number(value);
    made.m_WrittenAsFloat = true;
    return made;
}

SceneValue SceneValue::Text(std::string value) {
    SceneValue made;
    made.m_Kind = Kind::Text;
    made.m_Text = std::move(value);
    return made;
}

SceneValue SceneValue::List(std::vector<SceneValue> items) {
    SceneValue made;
    made.m_Kind = Kind::List;
    made.m_Items = std::move(items);
    return made;
}

SceneValue SceneValue::Object() { return SceneValue{}; }

SceneValue &SceneValue::Add(std::string_view field, SceneValue value) {
    m_Fields.emplace_back(std::string(field), std::move(value));
    return *this;
}

SceneValue &SceneValue::Append(SceneValue item) {
    m_Items.push_back(std::move(item));
    return *this;
}

Core::Result<bool> SceneValue::AsBool() const {
    if (m_Kind != Kind::Bool) {
        return WrongKind(m_Kind, Kind::Bool);
    }
    return m_Bool;
}

Core::Result<std::int64_t> SceneValue::AsInteger() const {
    if (m_Kind != Kind::Integer) {
        return WrongKind(m_Kind, Kind::Integer);
    }
    return m_Integer;
}

Core::Result<double> SceneValue::AsNumber() const {
    if (m_Kind == Kind::Integer) {
        return static_cast<double>(m_Integer);
    }
    if (m_Kind != Kind::Number) {
        return WrongKind(m_Kind, Kind::Number);
    }
    return m_Number;
}

Core::Result<std::string> SceneValue::AsText() const {
    if (m_Kind != Kind::Text) {
        return WrongKind(m_Kind, Kind::Text);
    }
    return m_Text;
}

const SceneValue *SceneValue::Field(std::string_view name) const noexcept {
    if (m_Kind != Kind::Object) {
        return nullptr;
    }
    for (const auto &[fieldName, value] : m_Fields) {
        if (fieldName == name) {
            return &value;
        }
    }
    return nullptr;
}

Core::Result<double> SceneValue::NumberField(std::string_view name) const {
    const SceneValue *field = Field(name);
    if (field == nullptr) {
        return Core::Fail(std::format("{}: missing", name));
    }
    Core::Result<double> number = field->AsNumber();
    if (!number) {
        return Core::Fail(std::format("{}: {}", name, number.GetError().message));
    }
    return number;
}

Core::Result<std::string> SceneValue::TextField(std::string_view name) const {
    const SceneValue *field = Field(name);
    if (field == nullptr) {
        return Core::Fail(std::format("{}: missing", name));
    }
    Core::Result<std::string> text = field->AsText();
    if (!text) {
        return Core::Fail(std::format("{}: {}", name, text.GetError().message));
    }
    return text;
}

std::string WriteValue(const SceneValue &value) {
    std::string out;
    Append(out, value);
    return out;
}

Core::Result<SceneValue> ParseValue(std::string_view text) { return ValueReader(text).ReadAll(); }

} // namespace Runic::Scene
