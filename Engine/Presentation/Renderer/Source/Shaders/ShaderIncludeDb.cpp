/**************************************************************************/
/*  shader_include_db.cpp                                                 */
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

// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_include_db.cpp; rewritten in Runic types.
#include "Shaders/ShaderIncludeDb.hpp"

#include "Shaders/ShaderStrings.hpp"

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kInclude = "#include ";
constexpr std::string_view kLineSeparator = "\n";
constexpr char kQuote = '"';
// Where an include's file name starts: after its opening quote.
constexpr std::size_t kNameStart = 1;

} // namespace

std::unordered_map<std::string, std::string> ShaderIncludeDb::s_BuiltInIncludes;

void ShaderIncludeDb::RegisterBuiltInIncludeFile(const std::string &filename, const std::string &shaderCode) {
    s_BuiltInIncludes[filename] = shaderCode;
}

std::vector<std::string> ShaderIncludeDb::ListBuiltInIncludeFiles() {
    std::vector<std::string> ret;

    for (const auto &[key, value] : s_BuiltInIncludes) {
        ret.push_back(key);
    }

    return ret;
}

bool ShaderIncludeDb::HasBuiltInIncludeFile(const std::string &filename) {
    return s_BuiltInIncludes.contains(filename);
}

std::string ShaderIncludeDb::GetBuiltInIncludeFile(const std::string &filename) {
    const auto found = s_BuiltInIncludes.find(filename);

    return found != s_BuiltInIncludes.end() ? found->second : std::string();
}

std::string ShaderIncludeDb::ParseIncludeFiles(const std::string &code) {
    // Prevent needless processing if we don't have any includes.
    if (code.find(kInclude) == std::string::npos) {
        return code;
    }

    std::string parsedCode;

    std::vector<std::string> lines = Split(code, kLineSeparator);
    std::size_t lineCount = lines.size();
    for (std::size_t i = 0; i < lineCount; i++) {
        // A copy: inserting the included lines below moves the vector (Godot's Vector keeps the old buffer alive).
        const std::string l = lines[i];

        if (l.starts_with(kInclude)) {
            std::string includeFile = StripEdges(ReplaceAll(l, kInclude, std::string_view()));
            // Godot reads the first character of an empty name as its terminator, which is no quote.
            if (!includeFile.empty() && includeFile.front() == kQuote) {
                const std::size_t endPos = includeFile.find(kQuote, kNameStart);
                if (endPos != std::string::npos) {
                    includeFile = includeFile.substr(kNameStart, endPos - kNameStart);

                    const std::string includeCode = ShaderIncludeDb::GetBuiltInIncludeFile(includeFile);
                    if (!includeCode.empty()) {
                        // Add these lines into our parse list so we parse them as well.
                        const std::vector<std::string> includeLines = Split(includeCode, kLineSeparator);

                        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(i + 1), includeLines.begin(),
                                     includeLines.end());

                        lineCount = lines.size();
                    } else {
                        // Just add it back in, this will cause a compile error to alert the user.
                        parsedCode.append(l).append(kLineSeparator);
                    }
                } else {
                    // Include as is.
                    parsedCode.append(l).append(kLineSeparator);
                }
            } else {
                // Include as is.
                parsedCode.append(l).append(kLineSeparator);
            }
        } else {
            // Include as is.
            parsedCode.append(l).append(kLineSeparator);
        }
    }

    return parsedCode;
}

} // namespace Runic::Renderer::Detail
