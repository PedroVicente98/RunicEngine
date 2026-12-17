// The settings files' JSON (SettingsJson.hpp): yyjson's document copied into plain values. The only file of Runic::Core
// that includes yyjson.

#include "SettingsJson.hpp"

#include <limits>

#include <yyjson.h>

namespace Runic::Core::Detail {

namespace {

// Whole numbers past 64 bits are kept as written (they are reported as outside a range, not as a fraction).
constexpr yyjson_read_flag kReadFlags = YYJSON_READ_BIGNUM_AS_RAW;
constexpr std::uint64_t kLargestWholeNumber = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

constexpr std::string_view kNullName = "null";
constexpr std::string_view kBooleanName = "a boolean";
constexpr std::string_view kNumberName = "a number";
constexpr std::string_view kFractionName = "a number with a fraction";
constexpr std::string_view kStringName = "a string";
constexpr std::string_view kArrayName = "an array";
constexpr std::string_view kObjectName = "an object";

JsonValue Copy(yyjson_val *value) {
    JsonValue copy;
    if (yyjson_is_bool(value)) {
        copy.type = JsonType::Boolean;
        copy.boolean = yyjson_get_bool(value);
    } else if (yyjson_is_sint(value)) {
        copy.type = JsonType::WholeNumber;
        copy.wholeNumber = yyjson_get_sint(value);
    } else if (yyjson_is_uint(value)) {
        const std::uint64_t whole = yyjson_get_uint(value);
        if (whole > kLargestWholeNumber) {
            copy.type = JsonType::LargeNumber;
            copy.text = std::to_string(whole);
        } else {
            copy.type = JsonType::WholeNumber;
            copy.wholeNumber = static_cast<std::int64_t>(whole);
        }
    } else if (yyjson_is_raw(value)) { // a number past 64 bits (kReadFlags)
        const std::string_view raw(yyjson_get_raw(value), yyjson_get_len(value));
        const bool whole = raw.find_first_of(".eE") == std::string_view::npos;
        copy.type = whole ? JsonType::LargeNumber : JsonType::FractionNumber;
        copy.text = raw;
    } else if (yyjson_is_real(value)) {
        copy.type = JsonType::FractionNumber;
    } else if (yyjson_is_str(value)) {
        copy.type = JsonType::String;
        copy.text.assign(yyjson_get_str(value), yyjson_get_len(value));
    } else if (yyjson_is_arr(value)) {
        copy.type = JsonType::Array;
    } else if (yyjson_is_obj(value)) {
        copy.type = JsonType::Object;
        std::size_t index = 0;
        std::size_t count = 0;
        yyjson_val *key = nullptr;
        yyjson_val *member = nullptr;
        yyjson_obj_foreach(value, index, count, key, member) {
            copy.members.push_back(JsonMember{std::string(yyjson_get_str(key), yyjson_get_len(key)), Copy(member)});
        }
    }
    return copy;
}

} // namespace

JsonDocument ReadJson(std::string_view text) {
    JsonDocument document;
    yyjson_read_err error{};
    // yyjson writes to the text only with YYJSON_READ_INSITU, which kReadFlags does not hold.
    yyjson_doc *parsed = yyjson_read_opts(const_cast<char *>(text.data()), text.size(), kReadFlags, nullptr, &error);
    if (parsed == nullptr) {
        document.error.reason = error.msg != nullptr ? error.msg : "";
        std::size_t character = 0;
        yyjson_locate_pos(text.data(), text.size(), error.pos, &document.error.line, &document.error.column,
                          &character);
        return document;
    }
    document.parsed = true;
    document.root = Copy(yyjson_doc_get_root(parsed));
    yyjson_doc_free(parsed);
    return document;
}

std::string_view JsonTypeName(JsonType type) noexcept {
    switch (type) {
    case JsonType::Null:
        return kNullName;
    case JsonType::Boolean:
        return kBooleanName;
    case JsonType::WholeNumber:
    case JsonType::LargeNumber:
        return kNumberName;
    case JsonType::FractionNumber:
        return kFractionName;
    case JsonType::String:
        return kStringName;
    case JsonType::Array:
        return kArrayName;
    case JsonType::Object:
        return kObjectName;
    }
    return kNullName;
}

} // namespace Runic::Core::Detail
