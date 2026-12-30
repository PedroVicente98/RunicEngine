/**************************************************************************/
/*  ustring.h                                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/string/ustring.h; rewritten in Runic types.
#pragma once

// The few of Godot's String and char helpers the shader code calls, as functions over std::string
// (REN-2). Shader code is ASCII for these purposes: identifiers, numbers and whitespace are, and
// any other byte (UTF-8 in a comment, say) passes through untouched.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Renderer::Detail {

bool IsWhitespace(char c);
bool IsDigit(char c);
bool IsHexDigit(char c);
bool IsAsciiIdentifierChar(char c);

// Godot's String::size(): the characters and the null that ends them (0 for an empty string). Godot's preprocessor
// walks its text up to that null, which ends the last line as a line feed ends the others (P39); a std::string reads
// '\0' at its size().
int SizeWithTerminator(std::string_view text);
// The text without the bytes up to and including a space at either end (Godot's strip_edges).
std::string StripEdges(std::string_view text);
bool IsValidAsciiIdentifier(std::string_view text);
// An optional sign, then digits.
bool IsValidInt(std::string_view text);
// An optional sign, the 0x prefix when withPrefix, then hexadecimal digits.
bool IsValidHexNumber(std::string_view text, bool withPrefix);
// An optional sign, digits with at most one '.', and an optional exponent ("e", a sign, digits).
bool IsValidFloat(std::string_view text);
// Godot's String::hex_to_int: an optional '-', an optional 0x prefix and hexadecimal digits; 0 and an error logged for
// another character, the largest or smallest value and an error logged when it does not fit 64 bits.
std::int64_t HexToInt(std::string_view text);
// Godot's String::bin_to_int: the same with an optional 0b prefix and binary digits; 0 for another character.
std::int64_t BinToInt(std::string_view text);
// Godot's String::to_int: the digits up to the first '.', any other character skipped and a '-' before the first
// nonzero digit flipping the sign; the largest or smallest value and an error logged past them (from the 20th digit:
// Godot checks no sooner, so a 19-digit value past them wraps).
std::int64_t ToInt(std::string_view text);
// The value of a valid float text (0 when invalid).
double ToFloat(std::string_view text);
std::string ToLower(std::string_view text);
std::string ToUpper(std::string_view text);
std::vector<std::string> Split(std::string_view text, std::string_view separator);
// Every occurrence of what replaced (Godot's String::replace).
std::string ReplaceAll(std::string_view text, std::string_view what, std::string_view with);
std::string ReplaceFirst(std::string_view text, std::string_view what, std::string_view with);
std::string Repeat(std::string_view text, int count);
// The shortest text that reads back as value (Godot's rtos, which prints 14 digits instead).
std::string FloatToString(double value);
// The same for a float, the shortest text that reads back as that float (so 0.1F prints 0.1).
std::string FloatToString(float value);
// Godot's rtos (String::num with its default decimals): 14 decimals, fewer above 10, the trailing zeros dropped but one
// after the point ("1.0", "0.00999999977648" for 0.01F), "nan", "inf" and "-inf". The shading language's property
// hints print with it.
std::string Rtos(double value);
// The text stripped at both ends, each of Godot's invalid file name characters (: / \\ ? * " | % < >) replaced with
// '_' (Godot's String::validate_filename).
std::string ValidateFilename(std::string_view text);
// Godot's String::path_join: file after text and a '/', unless text is empty (file alone) or one side has the '/'.
std::string PathJoin(std::string_view text, std::string_view file);
// Godot's String::get_with_code_lines: each line after its number ("%4d | %s"), for an error report.
std::string GetWithCodeLines(std::string_view text);

} // namespace Runic::Renderer::Detail
