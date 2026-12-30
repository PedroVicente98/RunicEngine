/**************************************************************************/
/*  ustring.cpp                                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/string/ustring.cpp; rewritten in Runic types.
#include "Shaders/ShaderStrings.hpp"

#include "Shaders/ShaderCommon.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <format>

namespace Runic::Renderer::Detail {

namespace {

constexpr char kSpace = ' ';
constexpr char kFirstControlWhitespace = '\t'; // tab, line feed, vertical tab, form feed, return
constexpr char kLastControlWhitespace = '\r';
constexpr std::string_view kHexPrefix = "0x";
constexpr int kHexBase = 16;
constexpr int kBinaryBase = 2;
constexpr int kDecimalBase = 10;
// The bits a hexadecimal or binary digit adds.
constexpr int kHexBits = 4;
constexpr int kBinaryBits = 1;
// "0x" or "0b".
constexpr int kRadixPrefixLength = 2;
constexpr std::int64_t kPositive = 1;
constexpr std::int64_t kNegative = -1;
// Godot's _to_int checks for overflow from the 20th digit on.
constexpr std::uint8_t kDigitsBeforeOverflowCheck = 18;
constexpr std::size_t kSingleCharacter = 1;
constexpr int kEmptyStringSize = 0; // Godot's empty String holds no buffer, not even the null
constexpr int kTerminatorSize = 1;  // the null that ends a Godot String
constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

bool IsSign(char c) { return c == '+' || c == '-'; }

// Godot's lower_case on the ASCII letters (the bytes of UTF-8 text past them stay as they are).
char LowerCase(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// value * factor + addend as Godot's int64 arithmetic gives it on the machines it runs on: wrapped, which only the
// smallest value's last digit reaches (Godot's C++ leaves it undefined).
std::int64_t WrappingMultiplyAdd(std::int64_t value, std::int64_t factor, std::int64_t addend) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(value) * static_cast<std::uint64_t>(factor) +
                                     static_cast<std::uint64_t>(addend));
}

// Where the digits start: past a sign, unless the sign is all there is.
std::size_t SkipSign(std::string_view text) {
    return text.size() != kSingleCharacter && IsSign(text.front()) ? kSingleCharacter : 0;
}

} // namespace

bool IsWhitespace(char c) {
    return c == kSpace || (c >= kFirstControlWhitespace && c <= kLastControlWhitespace);
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsHexDigit(char c) { return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

bool IsAsciiIdentifierChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || IsDigit(c) || c == '_';
}

int SizeWithTerminator(std::string_view text) {
    return text.empty() ? kEmptyStringSize : static_cast<int>(text.size()) + kTerminatorSize;
}

std::string StripEdges(std::string_view text) {
    const auto isEdge = [](char c) { return static_cast<unsigned char>(c) <= kSpace; };
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && isEdge(text[begin])) {
        begin++;
    }
    while (end > begin && isEdge(text[end - 1])) {
        end--;
    }
    return std::string(text.substr(begin, end - begin));
}

bool IsValidAsciiIdentifier(std::string_view text) {
    return !text.empty() && !IsDigit(text.front()) &&
           std::ranges::all_of(text, IsAsciiIdentifierChar);
}

bool IsValidInt(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    return std::ranges::all_of(text.substr(SkipSign(text)), IsDigit);
}

bool IsValidHexNumber(std::string_view text, bool withPrefix) {
    if (text.empty()) {
        return false;
    }
    std::string_view digits = text.substr(SkipSign(text));
    if (withPrefix) {
        if (!digits.starts_with(kHexPrefix)) {
            return false;
        }
        digits.remove_prefix(kHexPrefix.size());
    }
    return !digits.empty() && std::ranges::all_of(digits, IsHexDigit);
}

bool IsValidFloat(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    bool exponentFound = false;
    bool periodFound = false;
    bool signFound = false;
    bool exponentValuesFound = false;
    bool numbersFound = false;
    for (const char c : text.substr(IsSign(text.front()) ? kSingleCharacter : 0)) {
        if (IsDigit(c)) {
            (exponentFound ? exponentValuesFound : numbersFound) = true;
        } else if (numbersFound && !exponentFound && c == 'e') {
            exponentFound = true;
        } else if (!periodFound && !exponentFound && c == '.') {
            periodFound = true;
        } else if (IsSign(c) && exponentFound && !exponentValuesFound && !signFound) {
            signFound = true;
        } else {
            return false;
        }
    }
    return numbersFound;
}

std::int64_t HexToInt(std::string_view text) {
    const int len = static_cast<int>(text.size());
    if (len == 0) {
        return 0;
    }

    std::string_view s = text;

    const std::int64_t sign = s[0] == '-' ? kNegative : kPositive;

    if (sign < 0) {
        s.remove_prefix(kSingleCharacter);
    }

    if (len > kRadixPrefixLength && s[0] == '0' && LowerCase(s[1]) == 'x') {
        s.remove_prefix(kRadixPrefixLength);
    }

    std::int64_t hex = 0;

    for (const char original : s) {
        const char c = LowerCase(original);
        std::int64_t n = 0;
        if (IsDigit(c)) {
            n = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            n = (c - 'a') + kDecimalBase;
        } else {
            RUNIC_SHADER_FAIL_V_MSG(0, std::format("Invalid hexadecimal notation character \"{}\" (U+{:04X}) in "
                                                   "string \"{}\".",
                                                   original, static_cast<unsigned char>(original), text));
        }
        // Check for overflow/underflow, with special case to ensure INT64_MIN does not result in error
        const bool overflow = ((hex > INT64_MAX / kHexBase) &&
                               (sign == kPositive || (sign == kNegative && hex != (INT64_MAX >> kHexBits) + 1))) ||
                              (sign == kNegative && hex == (INT64_MAX >> kHexBits) + 1 && c > '0');
        if (overflow) {
            RUNIC_SHADER_FAIL_V_MSG(sign == kPositive ? INT64_MAX : INT64_MIN,
                                    std::format("Cannot represent {} as a 64-bit signed integer, since the value is {}",
                                                text, sign == kPositive ? "too large." : "too small."));
        }
        hex = WrappingMultiplyAdd(hex, kHexBase, n);
    }

    return WrappingMultiplyAdd(hex, sign, 0);
}

std::int64_t BinToInt(std::string_view text) {
    const int len = static_cast<int>(text.size());
    if (len == 0) {
        return 0;
    }

    std::string_view s = text;

    const std::int64_t sign = s[0] == '-' ? kNegative : kPositive;

    if (sign < 0) {
        s.remove_prefix(kSingleCharacter);
    }

    if (len > kRadixPrefixLength && s[0] == '0' && LowerCase(s[1]) == 'b') {
        s.remove_prefix(kRadixPrefixLength);
    }

    std::int64_t binary = 0;

    for (const char original : s) {
        const char c = LowerCase(original);
        std::int64_t n = 0;
        if (c == '0' || c == '1') {
            n = c - '0';
        } else {
            return 0;
        }
        // Check for overflow/underflow, with special case to ensure INT64_MIN does not result in error
        const bool overflow =
            ((binary > INT64_MAX / kBinaryBase) &&
             (sign == kPositive || (sign == kNegative && binary != (INT64_MAX >> kBinaryBits) + 1))) ||
            (sign == kNegative && binary == (INT64_MAX >> kBinaryBits) + 1 && c > '0');
        if (overflow) {
            RUNIC_SHADER_FAIL_V_MSG(sign == kPositive ? INT64_MAX : INT64_MIN,
                                    std::format("Cannot represent {} as a 64-bit signed integer, since the value is {}",
                                                text, sign == kPositive ? "too large." : "too small."));
        }
        binary = WrappingMultiplyAdd(binary, kBinaryBase, n);
    }

    return WrappingMultiplyAdd(binary, sign, 0);
}

std::int64_t ToInt(std::string_view text) {
    if (text.empty()) {
        return 0;
    }

    const std::size_t period = text.find('.');
    const std::size_t to = period != std::string_view::npos ? period : text.size();

    // Godot's _to_int: Accumulate the total number in an unsigned integer as the range is:
    // +9223372036854775807 to -9223372036854775808 and the smallest negative
    // number does not fit inside an int64_t. So we accumulate the positive
    // number in an unsigned, and then at the very end convert to its signed
    // form.
    std::uint64_t integer = 0;
    std::uint8_t digits = 0;
    bool positive = true;

    for (std::size_t i = 0; i < to; i++) {
        const char c = text[i];
        if (IsDigit(c)) {
            // No need to do expensive checks unless we're approaching INT64_MAX / INT64_MIN.
            if (digits > kDigitsBeforeOverflowCheck) {
                const bool overflow =
                    (integer > INT64_MAX / kDecimalBase) ||
                    (integer == INT64_MAX / kDecimalBase && ((positive && c > '7') || (!positive && c > '8')));
                if (overflow) {
                    RUNIC_SHADER_FAIL_V_MSG(
                        positive ? INT64_MAX : INT64_MIN,
                        std::format("Cannot represent {} as a 64-bit signed integer, since the value is {}", text,
                                    positive ? "too large." : "too small."));
                }
            }

            integer *= kDecimalBase;
            integer += static_cast<std::uint64_t>(c - '0');
            ++digits;

        } else if (integer == 0 && c == '-') {
            positive = !positive;
        }
    }

    if (positive) {
        return static_cast<std::int64_t>(integer);
    }
    return static_cast<std::int64_t>(integer * static_cast<std::uint64_t>(kNegative));
}

double ToFloat(std::string_view text) {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(kSingleCharacter);
    }
    double value = 0.0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} ? value : 0.0;
}

std::string ToLower(std::string_view text) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    return lower;
}

std::string ToUpper(std::string_view text) {
    std::string upper(text);
    std::ranges::transform(upper, upper.begin(), [](char c) {
        return static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    });
    return upper;
}

std::vector<std::string> Split(std::string_view text, std::string_view separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t found = text.find(separator, start);
        if (found == std::string_view::npos) {
            parts.emplace_back(text.substr(start));
            return parts;
        }
        parts.emplace_back(text.substr(start, found - start));
        start = found + separator.size();
    }
}

std::string ReplaceAll(std::string_view text, std::string_view what, std::string_view with) {
    if (what.empty()) {
        return std::string(text);
    }
    std::string result;
    std::size_t start = 0;
    while (true) {
        const std::size_t found = text.find(what, start);
        if (found == std::string_view::npos) {
            result += text.substr(start);
            return result;
        }
        result += text.substr(start, found - start);
        result += with;
        start = found + what.size();
    }
}

std::string ReplaceFirst(std::string_view text, std::string_view what, std::string_view with) {
    std::string result(text);
    if (const std::size_t found = result.find(what); found != std::string::npos) {
        result.replace(found, what.size(), with);
    }
    return result;
}

std::string Repeat(std::string_view text, int count) {
    std::string result;
    for (int i = 0; i < count; i++) {
        result += text;
    }
    return result;
}

std::string FloatToString(double value) { return std::format("{}", value); }

std::string FloatToString(float value) { return std::format("{}", value); }

std::string Rtos(double value) {
    constexpr int kDefaultDecimals = 14;
    constexpr double kAlignAbove = 10;
    constexpr int kMaxDecimals = 32; // Godot's MAX_DECIMALS
    if (std::isnan(value)) {
        return "nan";
    }

    if (std::isinf(value)) {
        if (std::signbit(value)) {
            return "-inf";
        } else {
            return "inf";
        }
    }

    int decimals = kDefaultDecimals;
    const double absNum = std::abs(value);
    if (absNum > kAlignAbove) {
        // We want to align the digits to the above reasonable default, so we only
        // need to subtract log10 for numbers with a positive power of ten.
        decimals -= (int)std::floor(std::log10(absNum));
    }
    if (decimals > kMaxDecimals) {
        decimals = kMaxDecimals;
    }

    // Godot's "%.<decimals>lf", or "%lf" (six decimals) when the number leaves none.
    constexpr int kPrintfDefaultDecimals = 6;
    std::string buf = std::format("{:.{}f}", value, decimals < 0 ? kPrintfDefaultDecimals : decimals);

    // Destroy trailing zeroes, except one after period.
    if (buf.find('.') != std::string::npos) {
        std::size_t z = buf.size() - 1;
        while (z > 0) {
            if (buf[z] == '0') {
                buf.erase(z);
            } else if (buf[z] == '.') {
                buf += '0';
                break;
            } else {
                break;
            }

            z--;
        }
    }

    return buf;
}

std::string ValidateFilename(std::string_view text) {
    static constexpr std::string_view kInvalidFilenameCharacters[] = {":",  "/", "\\", "?", "*",
                                                                      "\"", "|", "%",  "<", ">"};
    constexpr std::string_view kReplacement = "_";
    std::string name = StripEdges(text);
    for (const std::string_view ch : kInvalidFilenameCharacters) {
        name = ReplaceAll(name, ch, kReplacement);
    }
    return name;
}

std::string PathJoin(std::string_view text, std::string_view file) {
    constexpr char kSeparator = '/';
    if (text.empty()) {
        return std::string(file);
    }
    if (text.back() == kSeparator || (!file.empty() && file.front() == kSeparator)) {
        return std::string(text) + std::string(file);
    }
    return std::string(text) + kSeparator + std::string(file);
}

std::string GetWithCodeLines(std::string_view text) {
    constexpr std::string_view kLineFormat = "{:4} | {}";
    constexpr std::string_view kLineEnd = "\n";
    const std::vector<std::string> lines = Split(text, kLineEnd);
    std::string ret;
    for (std::size_t i = 0; i < lines.size(); i++) {
        if (i > 0) {
            ret += kLineEnd;
        }
        ret += std::format(kLineFormat, i + 1, lines[i]);
    }
    return ret;
}

std::uint64_t Hash64(std::string_view text) {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= kFnvPrime;
    }
    return hash;
}

} // namespace Runic::Renderer::Detail
