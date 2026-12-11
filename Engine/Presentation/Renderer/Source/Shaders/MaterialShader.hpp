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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b),
// servers/rendering/renderer_rd/storage_rd/material_storage.cpp; rewritten in Runic types.
#pragma once

// A material shader compiled at run time (REN-2): code in Godot's shading language ("shader_type
// spatial; void fragment() { ALBEDO = ...; }") preprocessed (its #include files through a loader),
// parsed and translated to GLSL by ShaderCompiler with a template's identifier actions, put into
// the template and compiled to SPIR-V; Godot's ShaderData::set_code path. A shader that does not
// parse reports the file and line of its first error. The templates and actions of the scene and
// canvas renderers arrive with REN-3 and later; REN-2's tests bring their own.

#include "RenderDeviceTypes.hpp"
#include "Shaders/ShaderCommon.hpp"
#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderTemplate.hpp"

#include <cstdint>
#include <list>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

struct MaterialShaderSpec {
    ShaderMode mode = SHADER_SPATIAL; // must match the code's shader_type
    ShaderSource source;              // the material's file (path for diagnostics) and code
    ShaderIncludeLoader includes;     // resolves the code's #include directives
    const ShaderTemplate *shaderTemplate = nullptr;
    ShaderCompiler::DefaultIdentifierActions actions;
    std::string variantDefines; // the template's #VERSION_DEFINES text for this compile
};

struct MaterialShaderResult {
    std::vector<ShaderStage> stages;               // the stages compiled, in template order
    std::vector<std::vector<std::uint32_t>> spirv; // one per stage
    ShaderDiagnostic diagnostic;                   // why it failed (empty on success)
    std::list<ShaderWarning> warnings;             // the parser's warnings
    std::vector<std::string> textureUniforms; // the material's texture uniforms, in binding order
    std::uint32_t uniformTotalSize = 0;       // bytes of its material uniform buffer
    // A ShaderSpec over this result's SPIR-V (valid while the result lives).
    ShaderSpec Spec(std::string name) const;
};

ShaderStatus CompileMaterialShader(const MaterialShaderSpec &spec, MaterialShaderResult &outResult);

} // namespace Runic::Renderer::Detail
