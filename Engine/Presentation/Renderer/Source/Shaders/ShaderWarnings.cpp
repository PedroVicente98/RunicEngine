/**************************************************************************/
/*  shader_warnings.cpp                                                   */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/shader_warnings.cpp; rewritten in Runic types.
#include "Shaders/ShaderWarnings.hpp"

#include "Shaders/ShaderCommon.hpp"

#include <array>
#include <format>

namespace Runic::Renderer::Detail {

ShaderWarning::Code ShaderWarning::GetCode() const { return m_Code; }

int ShaderWarning::GetLine() const { return m_Line; }

const std::string &ShaderWarning::GetSubject() const { return m_Subject; }

namespace {

// The arguments of DEVICE_LIMIT_EXCEEDED: what was used, then the device's limit.
constexpr std::size_t kUsedArgument = 0;
constexpr std::size_t kLimitArgument = 1;

constexpr std::array<const char *, ShaderWarning::WARNING_MAX> kWarningNames = {
    "FLOAT_COMPARISON",      "UNUSED_CONSTANT",      "UNUSED_FUNCTION",       "UNUSED_STRUCT",
    "UNUSED_UNIFORM",        "UNUSED_VARYING",       "UNUSED_LOCAL_VARIABLE", "FORMATTING_ERROR",
    "DEVICE_LIMIT_EXCEEDED", "MAGIC_POSITION_WRITE",
};

constexpr std::array<ShaderWarning::CodeFlags, ShaderWarning::WARNING_MAX> kWarningFlags = {
    ShaderWarning::FLOAT_COMPARISON_FLAG,      ShaderWarning::UNUSED_CONSTANT_FLAG,
    ShaderWarning::UNUSED_FUNCTION_FLAG,       ShaderWarning::UNUSED_STRUCT_FLAG,
    ShaderWarning::UNUSED_UNIFORM_FLAG,        ShaderWarning::UNUSED_VARYING_FLAG,
    ShaderWarning::UNUSED_LOCAL_VARIABLE_FLAG, ShaderWarning::FORMATTING_ERROR_FLAG,
    ShaderWarning::DEVICE_LIMIT_EXCEEDED_FLAG, ShaderWarning::MAGIC_POSITION_WRITE_FLAG,
};

} // namespace

std::string ShaderWarning::GetMessage() const {
    switch (m_Code) {
    case FLOAT_COMPARISON:
        return "Direct floating-point comparison (this may not evaluate to `true` as you expect). "
               "Instead, use `abs(a - b) < 0.0001` for an approximate but predictable comparison.";
    case UNUSED_CONSTANT:
        return std::format("The const '{}' is declared but never used.", m_Subject);
    case UNUSED_FUNCTION:
        return std::format("The function '{}' is declared but never used.", m_Subject);
    case UNUSED_STRUCT:
        return std::format("The struct '{}' is declared but never used.", m_Subject);
    case UNUSED_UNIFORM:
        return std::format("The uniform '{}' is declared but never used.", m_Subject);
    case UNUSED_VARYING:
        return std::format("The varying '{}' is declared but never used.", m_Subject);
    case UNUSED_LOCAL_VARIABLE:
        return std::format("The local variable '{}' is declared but never used.", m_Subject);
    case FORMATTING_ERROR:
        return m_Subject;
    case DEVICE_LIMIT_EXCEEDED:
        return std::format("The total size of the {} for this shader on this device has been "
                           "exceeded ({}/{}). The shader may not work correctly.",
                           m_Subject, m_ExtraArgs.at(kUsedArgument),
                           m_ExtraArgs.at(kLimitArgument));
    case MAGIC_POSITION_WRITE:
        return "You are attempting to assign the VERTEX position in model space to the vertex "
               "POSITION in clip space. The definition of clip space changed in version 4.3, so if "
               "this code was written prior to 4.3, it will not continue to work. Consider "
               "specifying "
               "the clip space z-component directly i.e. use `vec4(VERTEX.xy, 1.0, 1.0)`.";
    default:
        break;
    }
    return std::string();
}

std::string ShaderWarning::GetName() const { return GetNameFromCode(m_Code); }

std::vector<std::string> ShaderWarning::GetExtraArgs() const { return m_ExtraArgs; }

std::string ShaderWarning::GetNameFromCode(Code code) {
    RUNIC_SHADER_FAIL_INDEX_V(code, WARNING_MAX, std::string());
    return kWarningNames[code];
}

ShaderWarning::Code ShaderWarning::GetCodeFromName(const std::string &name) {
    for (int i = 0; i < WARNING_MAX; i++) {
        if (GetNameFromCode(static_cast<Code>(i)) == name) {
            return static_cast<Code>(i);
        }
    }

    RUNIC_SHADER_FAIL_V_MSG(WARNING_MAX, "Invalid shader warning name: " + name);
}

ShaderWarning::CodeFlags
ShaderWarning::GetFlagsFromCodemap(const std::unordered_map<Code, bool> &map) {
    std::uint32_t result = NONE_FLAG;
    for (const auto &[code, enabled] : map) {
        if (enabled) {
            RUNIC_SHADER_FAIL_INDEX_V(code, WARNING_MAX, NONE_FLAG);
            result |= kWarningFlags[code];
        }
    }
    return static_cast<CodeFlags>(result);
}

ShaderWarning::ShaderWarning(Code code, int line, const std::string &subject,
                             const std::vector<std::string> &extraArgs)
    : m_Code(code), m_Line(line), m_Subject(subject), m_ExtraArgs(extraArgs) {}

} // namespace Runic::Renderer::Detail
