/**************************************************************************/
/*  shader_rd.h                                                           */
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
// servers/rendering/renderer_rd/shader_rd.h; rewritten in Runic types.
#pragma once

// A GLSL template in Godot's .glsl format and the code a variant or a material puts into it
// (REN-2). Parse does what Godot does at build time in glsl_builders.py (split the #[vertex],
// #[fragment] and #[compute] sections, include every #include "file" once per stage) and what
// ShaderRD::_add_stage does (cut each stage at #VERSION_DEFINES, #GLOBALS, #MATERIAL_UNIFORMS and
// #CODE : NAME). Build is ShaderRD::_build_variant_stage_sources: the GLSL of each stage, with
// #line directives so that glslang's errors name the template file and line.

#include "RenderDeviceTypes.hpp"
#include "Shaders/ShaderCommon.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

// What goes into the template's markers (Godot's ShaderRD version and its variant defines).
struct TemplateCode {
    std::string variantDefines;             // text at #VERSION_DEFINES ("#define USE_LAYER\n"...)
    std::vector<std::string> customDefines; // more text there, each a line or several
    std::string uniforms;        // at #MATERIAL_UNIFORMS (also defines MATERIAL_UNIFORMS_USED)
    std::string vertexGlobals;   // at #GLOBALS in the vertex stage
    std::string fragmentGlobals; // at #GLOBALS in the fragment stage
    std::string computeGlobals;  // at #GLOBALS in the compute stage
    std::map<std::string, std::string> code; // at #CODE : NAME, keyed by NAME in upper case
};

struct TemplateStageSource {
    ShaderStage stage = ShaderStage::Vertex;
    std::string glsl;
};

class ShaderTemplate {
  public:
    // Parses source; includes resolve through loader (each file once per stage). Fails with a
    // diagnostic naming the file and line of a missing include, of text before the first section,
    // or of a file with no section.
    static ShaderStatus Parse(const ShaderSource &source, const ShaderIncludeLoader &loader,
                              ShaderTemplate &outTemplate, ShaderDiagnostic &outDiagnostic);

    bool IsCompute() const { return m_Compute; }
    // The GLSL of each stage (vertex then fragment, or compute) with this code in its markers.
    std::vector<TemplateStageSource> Build(const TemplateCode &code) const;
    // The files #line source numbers stand for (index = number): the template, then its includes.
    const std::vector<std::string> &SourceNames() const { return m_SourceNames; }

  private:
    struct Chunk {
        enum Type : std::uint8_t {
            TYPE_VERSION_DEFINES,
            TYPE_MATERIAL_UNIFORMS,
            TYPE_GLOBALS,
            TYPE_CODE,
            TYPE_TEXT,
        };
        Type type = TYPE_TEXT;
        std::string code; // TYPE_CODE: the section's NAME
        std::string text; // TYPE_TEXT: the lines, with their #line directives
    };
    struct Stage {
        ShaderStage stage = ShaderStage::Vertex;
        std::vector<Chunk> chunks;
    };

    std::vector<Stage> m_Stages;
    std::vector<std::string> m_SourceNames;
    bool m_Compute = false;

    friend class ShaderTemplateParser;
};

} // namespace Runic::Renderer::Detail
