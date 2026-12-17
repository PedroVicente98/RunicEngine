#pragma once

// A component's value as a scene writes it (SCENE-1): numbers, text, true or false, lists and objects with named
// fields, in the Flecs Script value syntax of RunicDocs › Scenes, prefabs and the project file:
//
//   {position: [1204.5, 12, -380.25], name: "gate", open: true}
//
// Until ECS-3 describes component fields, each component a scene saves turns itself into a SceneValue and back
// (SceneCodecs.hpp). Writing is canonical: the same value always gives the same text, and a value read back from that
// text writes the same text again. Numbers keep their exact value: a float is written in the shortest form that reads
// back to the same float, a double in the shortest form for a double, an integer in full.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Result.hpp"

namespace Runic::Scene {

class SceneValue {
  public:
    enum class Kind : std::uint8_t { Bool, Integer, Number, Text, List, Object };

    // An empty object.
    SceneValue() = default;

    static SceneValue Bool(bool value);
    static SceneValue Integer(std::int64_t value);
    static SceneValue Number(double value);
    // A number written in a float's shortest form ("0.1", not "0.10000000149011612").
    static SceneValue Float(float value);
    static SceneValue Text(std::string value);
    static SceneValue List(std::vector<SceneValue> items = {});
    static SceneValue Object();

    Kind GetKind() const noexcept { return m_Kind; }

    // Building: a field of an object, in the order added; an item of a list.
    SceneValue &Add(std::string_view field, SceneValue value);
    SceneValue &Append(SceneValue item);

    // Reading. Each fails with a sentence naming what it found instead ("is text, not a number").
    Core::Result<bool> AsBool() const;
    Core::Result<std::int64_t> AsInteger() const;
    // An integer reads as a number too ("2" is the float 2).
    Core::Result<double> AsNumber() const;
    Core::Result<std::string> AsText() const;
    std::span<const SceneValue> Items() const noexcept { return m_Items; }
    std::span<const std::pair<std::string, SceneValue>> Fields() const noexcept { return m_Fields; }
    // A field of an object; nullptr when the value is no object or lacks it.
    const SceneValue *Field(std::string_view name) const noexcept;
    // A field read as a number or text; fails naming the field ("x: missing", "x: is text, not a number").
    Core::Result<double> NumberField(std::string_view name) const;
    Core::Result<std::string> TextField(std::string_view name) const;
    // Whether the number is written in a float's shortest form.
    bool WrittenAsFloat() const noexcept { return m_WrittenAsFloat; }

  private:
    Kind m_Kind = Kind::Object;
    bool m_Bool = false;
    bool m_WrittenAsFloat = false;
    std::int64_t m_Integer = 0;
    double m_Number = 0.0;
    std::string m_Text;
    std::vector<SceneValue> m_Items;
    std::vector<std::pair<std::string, SceneValue>> m_Fields;
};

// The canonical text of a value: "{x: 1, y: [true, \"a\"]}" (fields as added, ", " between items).
std::string WriteValue(const SceneValue &value);
// A value from its text, or where it stops being one ("at 7: expected ':' after a field name").
Core::Result<SceneValue> ParseValue(std::string_view text);

} // namespace Runic::Scene
