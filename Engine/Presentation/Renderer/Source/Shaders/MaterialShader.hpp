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
#pragma once

// A material shader translated at run time (REN-2): code in Godot's shading language ("shader_type spatial; void
// fragment() { ALBEDO = ...; }") preprocessed (its #include files through a loader), parsed and translated to GLSL by
// ShaderCompiler with a template's identifier actions: the front half of Godot's ShaderData::set_code. A shader that
// does not parse reports the file and line of its first error. The back half is ShaderRD's (Shaders/ShaderRd.hpp):
// version_set_code puts the translation into the template, version_get_shader compiles each variant (REN-6).

#include "RenderDeviceTypes.hpp"
#include "Shaders/ShaderCommon.hpp"
#include "Shaders/ShaderCompiler.hpp"

#include <cstdint>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

struct MaterialShaderSpec {
    ShaderMode mode = SHADER_SPATIAL; // must match the code's shader_type
    ShaderSource source;              // the material's file (path for diagnostics) and code
    ShaderIncludeLoader includes;     // resolves the code's #include directives
    ShaderCompiler::DefaultIdentifierActions actions;
};

// A material's code translated, before any template: the GLSL pieces, its uniforms by name, the
// parser's warnings; on failure the diagnostic.
struct MaterialShaderTranslation {
    ShaderCompiler::GeneratedCode code;
    std::unordered_map<std::string, ShaderLanguage::ShaderNode::Uniform> uniforms;
    std::list<ShaderWarning> warnings;
    ShaderDiagnostic diagnostic;
};

// Preprocess, check the shader_type, parse and translate with spec.actions. actions carries the caller's render-mode
// and usage pointers (Godot's ShaderData fills them); its entry points and uniforms are set here.
ShaderStatus TranslateMaterialShader(const MaterialShaderSpec &spec, ShaderCompiler::IdentifierActions &actions,
                                     MaterialShaderTranslation &outTranslation);

} // namespace Runic::Renderer::Detail
