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
#pragma once

// GLSL to SPIR-V through glslang, as Godot's glslang module does it: Vulkan semantics, no optimizer.
// CompileGlsl (REN-2) targets Vulkan 1.1 and SPIR-V 1.3 and reports each error with its file and line, for material
// shaders at run time and the bake tool at build time; CompileGlslangShader (REN-6) is Godot's function, with the
// versions the device's driver names.

#include "RenderDeviceTypes.hpp"
#include "Shaders/ShaderCommon.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Renderer::Detail {

struct SpirvResult {
    std::vector<std::uint32_t> spirv;          // empty when the compile failed
    std::vector<ShaderDiagnostic> diagnostics; // every error glslang reported, in its order
    bool Succeeded() const { return !spirv.empty(); }
};

// Compiles one stage. sourceNames names the files a #line directive's source number stands for
// (index = number), so a diagnostic names the file the line came from; a number outside it leaves
// the file empty. Safe to call from any thread.
SpirvResult CompileGlsl(ShaderStage stage, std::string_view code,
                        std::span<const std::string> sourceNames = {});

// Godot's compile_glslang_shader: one stage to SPIR-V bytes, for the language and SPIR-V versions the driver's shader
// container format names (the device's ShaderCompileSpirvFromSource). Empty on failure, with glslang's logs in *error
// when error is given. Godot reads whether to emit debug info from its command line (--generate-spirv-debug-info);
// the caller passes it. Safe to call from any thread.
std::vector<std::uint8_t> CompileGlslangShader(ShaderStage stage, const std::string &sourceCode,
                                               ShaderLanguageVersion languageVersion, ShaderSpirvVersion spirvVersion,
                                               bool generateSpirvDebugInfo, std::string *error);

} // namespace Runic::Renderer::Detail
