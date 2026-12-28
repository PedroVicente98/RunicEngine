/**************************************************************************/
/*  register_types.cpp                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/glslang/register_types.cpp; rewritten in Runic types.
#include "Shaders/GlslCompiler.hpp"

#include "Shaders/ShaderStrings.hpp"

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/SPIRV/GlslangToSpv.h>

#include <array>
#include <charconv>
#include <cstring>
#include <mutex>

namespace Runic::Renderer::Detail {

namespace {

// Godot's settings: Vulkan semantics (#define VULKAN 100), Vulkan 1.1 and SPIR-V 1.3, GLSL 100 when a
// stage names no #version.
constexpr int kClientInputSemanticsVersion = 100;
constexpr glslang::EShTargetClientVersion kClientVersion = glslang::EShTargetVulkan_1_1;
constexpr glslang::EShTargetLanguageVersion kTargetVersion = glslang::EShTargetSpv_1_3;
constexpr int kDefaultVersion = 100;
constexpr bool kForwardCompatible = false;
constexpr EShMessages kMessages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
constexpr int kOneString = 1;

// glslang's log names an error "ERROR: <source>:<line>: <message>"; other lines (the count of
// errors, warnings) are not diagnostics.
constexpr std::string_view kErrorPrefix = "ERROR: ";
constexpr char kFieldSeparator = ':';

// Godot's stage table (modules/glslang/register_types.cpp, compile_glslang_shader): ShaderStage in order.
constexpr std::array<EShLanguage, kShaderStageCount> kGlslangStages = {
    EShLangVertex, EShLangFragment, EShLangTessControl, EShLangTessEvaluation, EShLangCompute,
    EShLangRayGen, EShLangAnyHit,   EShLangClosestHit,  EShLangMiss,           EShLangIntersect,
};

EShLanguage ToGlslang(ShaderStage stage) { return kGlslangStages[static_cast<std::size_t>(stage)]; }

// glslang keeps process-wide tables: initialized once, for every thread (Godot does it at startup).
void InitializeGlslang() {
    static std::once_flag once;
    std::call_once(once, [] { glslang::InitializeProcess(); });
}

std::optional<int> ParseInt(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

void AddDiagnostics(std::string_view log, std::span<const std::string> sourceNames,
                    std::vector<ShaderDiagnostic> &out) {
    for (const std::string &line : Split(log, "\n")) {
        std::string_view rest = line;
        if (!rest.starts_with(kErrorPrefix)) {
            continue;
        }
        rest.remove_prefix(kErrorPrefix.size());
        const std::size_t sourceEnd = rest.find(kFieldSeparator);
        const std::size_t lineEnd =
            sourceEnd == std::string_view::npos ? sourceEnd : rest.find(kFieldSeparator, sourceEnd + 1);
        if (lineEnd == std::string_view::npos) {
            ShaderDiagnostic diagnostic;
            diagnostic.message = StripEdges(rest);
            if (!diagnostic.message.empty() && out.empty()) {
                out.push_back(std::move(diagnostic)); // a link error has no line
            }
            continue;
        }
        const std::optional<int> source = ParseInt(rest.substr(0, sourceEnd));
        const std::optional<int> number = ParseInt(rest.substr(sourceEnd + 1, lineEnd - sourceEnd - 1));
        if (!source || !number) {
            continue;
        }
        ShaderDiagnostic diagnostic;
        if (*source >= 0 && static_cast<std::size_t>(*source) < sourceNames.size()) {
            diagnostic.file = sourceNames[static_cast<std::size_t>(*source)];
        }
        diagnostic.line = *number;
        diagnostic.message = StripEdges(rest.substr(lineEnd + 1));
        out.push_back(std::move(diagnostic));
    }
}

} // namespace

SpirvResult CompileGlsl(ShaderStage stage, std::string_view code,
                        std::span<const std::string> sourceNames) {
    InitializeGlslang();
    SpirvResult result;
    const EShLanguage language = ToGlslang(stage);

    const std::string text(code);
    const char *strings = text.c_str();
    glslang::TShader shader(language);
    shader.setStrings(&strings, kOneString);
    shader.setEnvInput(glslang::EShSourceGlsl, language, glslang::EShClientVulkan,
                       kClientInputSemanticsVersion);
    shader.setEnvClient(glslang::EShClientVulkan, kClientVersion);
    shader.setEnvTarget(glslang::EShTargetSpv, kTargetVersion);

    if (!shader.parse(GetDefaultResources(), kDefaultVersion, kForwardCompatible, kMessages)) {
        AddDiagnostics(shader.getInfoLog(), sourceNames, result.diagnostics);
        return result;
    }

    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(kMessages)) {
        AddDiagnostics(program.getInfoLog(), sourceNames, result.diagnostics);
        return result;
    }

    spv::SpvBuildLogger logger;
    glslang::SpvOptions options;
    glslang::GlslangToSpv(*program.getIntermediate(language), result.spirv, &logger, &options);
    return result;
}

std::vector<std::uint8_t> CompileGlslangShader(ShaderStage stage, const std::string &sourceCode,
                                               ShaderLanguageVersion languageVersion, ShaderSpirvVersion spirvVersion,
                                               bool generateSpirvDebugInfo, std::string *error) {
    InitializeGlslang();
    std::vector<std::uint8_t> ret;
    const EShLanguage language = ToGlslang(stage);

    // The enum values can be converted directly.
    const auto clientVersion = static_cast<glslang::EShTargetClientVersion>(languageVersion);
    const auto targetVersion = static_cast<glslang::EShTargetLanguageVersion>(spirvVersion);

    glslang::TShader shader(language);
    const char *csStrings = sourceCode.c_str();
    const std::string preamble;

    shader.setStrings(&csStrings, kOneString);
    shader.setEnvInput(glslang::EShSourceGlsl, language, glslang::EShClientVulkan, kClientInputSemanticsVersion);
    shader.setEnvClient(glslang::EShClientVulkan, clientVersion);
    shader.setEnvTarget(glslang::EShTargetSpv, targetVersion);

    if (!preamble.empty()) {
        shader.setPreamble(preamble.c_str());
    }

    // Godot turns debug info off under D3D12 (its SPIR-V to DXIL conversion has none); Runic has no D3D12 driver.
    EShMessages messages = kMessages;
    if (generateSpirvDebugInfo) {
        messages = static_cast<EShMessages>(messages | EShMsgDebugInfo);
    }

    // parse
    if (!shader.parse(GetDefaultResources(), kDefaultVersion, kForwardCompatible, messages)) {
        if (error) {
            (*error) = "Failed parse:\n";
            (*error) += shader.getInfoLog();
            (*error) += "\n";
            (*error) += shader.getInfoDebugLog();
        }
        return ret;
    }

    // link
    glslang::TProgram program;
    program.addShader(&shader);

    if (!program.link(messages)) {
        if (error) {
            (*error) = "Failed link:\n";
            (*error) += program.getInfoLog();
            (*error) += "\n";
            (*error) += program.getInfoDebugLog();
        }

        return ret;
    }

    std::vector<std::uint32_t> spirv;
    spv::SpvBuildLogger logger;
    glslang::SpvOptions spvOptions;

    if (generateSpirvDebugInfo) {
        spvOptions.generateDebugInfo = true;
        spvOptions.emitNonSemanticShaderDebugInfo = true;
        spvOptions.emitNonSemanticShaderDebugSource = true;
    }

    glslang::GlslangToSpv(*program.getIntermediate(language), spirv, &logger, &spvOptions);

    ret.resize(spirv.size() * sizeof(std::uint32_t));
    std::memcpy(ret.data(), spirv.data(), spirv.size() * sizeof(std::uint32_t));

    return ret;
}

} // namespace Runic::Renderer::Detail
