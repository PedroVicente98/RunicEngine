// A settings file's JSON as plain values (CORE-8): the only interface to yyjson, so ProcessConfig.cpp reads no library
// type. Private to Runic::Core.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Core::Detail {

// JSON's types, with a number told apart by what a setting can hold.
enum class JsonType : std::uint8_t {
    Null,
    Boolean,
    WholeNumber,    // fits a signed 64-bit integer
    LargeNumber,    // a whole number outside the signed 64-bit range, kept as written
    FractionNumber, // a fraction or an exponent
    String,
    Array,
    Object,
};

struct JsonMember;

struct JsonValue {
    JsonType type = JsonType::Null;
    bool boolean = false;
    std::int64_t wholeNumber = 0;
    std::string text;                                       // a String's text, or a LargeNumber as written
    std::vector<JsonMember> members; // an Object's, in the file's order, repeats kept
};

struct JsonMember {
    std::string name;
    JsonValue value;
};

// Where a text stops being JSON: 1-based, and yyjson's reason.
struct JsonError {
    std::size_t line = 0;
    std::size_t column = 0;
    std::string reason;
};

struct JsonDocument {
    bool parsed = false;
    JsonValue root;  // when parsed
    JsonError error; // when not
};

JsonDocument ReadJson(std::string_view text);

// "a string", "a number", "an object"... as a problem names a value's type.
std::string_view JsonTypeName(JsonType type) noexcept;

} // namespace Runic::Core::Detail
