/**************************************************************************/
/*  material_storage.cpp                                                  */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/material_storage.cpp; rewritten in Runic types.
#include "Shaders/MaterialShader.hpp"

#include "Shaders/ShaderPreprocessor.hpp"
#include "Shaders/ShaderStrings.hpp"
#include "Shaders/ShaderTypes.hpp"

#include <format>
#include <iterator>

namespace Runic::Renderer::Detail {

namespace {

using Stage = ShaderCompiler::Stage;

// Which stage each entry point of a shader mode runs in (what Godot's scene, canvas, particles, sky,
// fog and texture blit shaders give their compilers).
struct EntryPoint {
    std::string_view function;
    Stage stage;
};
constexpr EntryPoint kSpatialEntryPoints[] = {
    {"vertex", Stage::STAGE_VERTEX}, {"fragment", Stage::STAGE_FRAGMENT}, {"light", Stage::STAGE_FRAGMENT}};
constexpr EntryPoint kParticlesEntryPoints[] = {{"start", Stage::STAGE_COMPUTE},
                                                {"process", Stage::STAGE_COMPUTE}};
constexpr EntryPoint kSkyEntryPoints[] = {{"sky", Stage::STAGE_FRAGMENT}};
constexpr EntryPoint kFogEntryPoints[] = {{"fog", Stage::STAGE_COMPUTE}};
constexpr EntryPoint kTextureBlitEntryPoints[] = {{"blit", Stage::STAGE_FRAGMENT}};

std::span<const EntryPoint> EntryPoints(ShaderMode mode) {
    switch (mode) {
    case SHADER_SPATIAL:
    case SHADER_CANVAS_ITEM:
        return kSpatialEntryPoints;
    case SHADER_PARTICLES:
        return kParticlesEntryPoints;
    case SHADER_SKY:
        return kSkyEntryPoints;
    case SHADER_FOG:
        return kFogEntryPoints;
    case SHADER_TEXTURE_BLIT:
        return kTextureBlitEntryPoints;
    case SHADER_MAX:
        break;
    }
    return {};
}

constexpr int kShaderTypeLine = 1; // where a wrong shader_type is reported when it cannot be found
constexpr int kUnknownLine = 0;

} // namespace

ShaderStatus TranslateMaterialShader(const MaterialShaderSpec &spec, ShaderCompiler::IdentifierActions &actions,
                                     MaterialShaderTranslation &outTranslation) {
    outTranslation = MaterialShaderTranslation{};
    if (spec.mode >= SHADER_MAX) {
        outTranslation.diagnostic = {spec.source.path, kUnknownLine, "no such shader mode"};
        return ShaderStatus::InvalidParameter;
    }
    // Godot's Shader::set_code: the preprocessor first (its includes marked for the parser).
    ShaderPreprocessor preprocessor(spec.includes);
    std::string code;
    std::string errorText;
    std::list<ShaderPreprocessor::FilePosition> errorPositions;
    if (preprocessor.Preprocess(spec.source.code, spec.source.path, code, &errorText, &errorPositions) !=
        ShaderStatus::Ok) {
        ShaderDiagnostic diagnostic{spec.source.path, kUnknownLine, errorText};
        if (!errorPositions.empty()) {
            diagnostic.line = errorPositions.back().line;
            if (!errorPositions.back().file.empty()) {
                diagnostic.file = errorPositions.back().file;
            }
        }
        outTranslation.diagnostic = std::move(diagnostic);
        return ShaderStatus::ParseError;
    }
    // The code says what it is for; a material of another mode does not fit the template.
    const std::string type = ShaderLanguage::GetShaderType(code);
    const auto &types = ShaderTypes::Get().GetTypesList();
    const std::string &expected = *std::next(types.begin(), spec.mode);
    if (type != expected) {
        outTranslation.diagnostic = {
            spec.source.path, kShaderTypeLine,
            std::format("shader_type is \"{}\"; this material must be \"{}\"", type, expected)};
        return ShaderStatus::ParseError;
    }
    // Godot's ShaderData::set_code: the compiler with the template's actions.
    ShaderCompiler compiler;
    compiler.Initialize(spec.actions);
    for (const EntryPoint &entry : EntryPoints(spec.mode)) {
        actions.entryPointStages[std::string(entry.function)] = entry.stage;
    }
    actions.uniforms = &outTranslation.uniforms;
    const ShaderStatus status = compiler.Compile(spec.mode, code, &actions, spec.source.path, outTranslation.code);
    actions.uniforms = nullptr;
    if (status != ShaderStatus::Ok) {
        outTranslation.diagnostic = compiler.GetDiagnostic();
        return ShaderStatus::ParseError;
    }
    outTranslation.warnings = compiler.GetWarnings();
    return ShaderStatus::Ok;
}

} // namespace Runic::Renderer::Detail
