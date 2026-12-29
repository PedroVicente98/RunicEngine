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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/shader_rd.h (StageTemplate, _add_stage, _build_variant_code), glsl_builders.py (include_file_in_rd_header, build_rd_header); rewritten in Runic types.
#pragma once

// The half of Godot's shader templates that needs no device, which ShaderRd (Shaders/ShaderRd.hpp) runs when the
// program runs and the bake tool (Bake/) when the Renderer builds:
//
// - BuildRdShaderCode is glsl_builders.py's include_file_in_rd_header and build_rd_header: a .glsl file's sections
//   (#[vertex], #[fragment], #[compute] and the ray tracing stages #[raygen], #[any_hit], #[closest_hit], #[miss],
//   #[intersection]), each with its #include files put in once per stage, and the code build_rd_header gives the
//   ShaderRD class it generates. Godot does it when Godot builds; Runic when a file is used (the Renderer embeds its
//   .glsl files), so a missing include fails then (Godot's build prints the error and goes on). Runic adds #line
//   directives from each stage's #version on, so glslang's errors name the file (SourceNames' index) and its line.
// - ShaderTemplate is ShaderRD's stage templates: AddStage is _add_stage (each stage cut at #VERSION_DEFINES,
//   #GLOBALS, #MATERIAL_UNIFORMS and #CODE : NAME, and a built-in include file put in), BuildVariantCode is
//   _build_variant_code, BuildStageSources the stages' loop of _build_variant_stage_sources.

#include "RenderDeviceTypes.hpp"
#include "Shaders/ShaderCommon.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Renderer::Detail {

// Godot's ShaderRD::StageType.
enum StageType : std::uint8_t {
    STAGE_TYPE_VERTEX,
    STAGE_TYPE_FRAGMENT,
    STAGE_TYPE_COMPUTE,
    STAGE_TYPE_RAYGEN,
    STAGE_TYPE_ANY_HIT,
    STAGE_TYPE_CLOSEST_HIT,
    STAGE_TYPE_MISS,
    STAGE_TYPE_INTERSECTION,
    STAGE_TYPE_MAX,
};

// What glsl_builders.py's build_rd_header writes into the class it generates for a .glsl file: the class's name, the
// setup function its constructor calls (setup, or setup_raytracing when the file has a ray tracing stage) and the code
// of each stage it passes, none where Godot passes nullptr. setup takes the vertex, fragment and compute stages;
// setup_raytracing the raygen, any hit, closest hit, miss and intersection stages.
struct RdShaderCode {
    std::string className;
    bool raytracing = false;
    std::array<std::optional<std::string>, STAGE_TYPE_MAX> stages;
    // The files #line source numbers stand for (index = number): the file, then its includes as they were met.
    std::vector<std::string> sourceNames;
};

// glsl_builders.py's include_file_in_rd_header on source, then build_rd_header. Includes resolve through loader; one
// it cannot find fails with a diagnostic naming the including file and line.
ShaderStatus BuildRdShaderCode(const ShaderSource &source, const ShaderIncludeLoader &loader, RdShaderCode &outCode,
                               ShaderDiagnostic &outDiagnostic);

// The code ShaderRD's _build_variant_code puts into a template besides the shader's defines: Godot's ShaderRD::Version
// fields it reads (ShaderRd's Version adds its compile state to them).
struct VersionCode {
    std::string uniforms;
    std::string vertexGlobals;
    std::string computeGlobals;
    std::string fragmentGlobals;
    std::string raygenGlobals;
    std::string anyHitGlobals;
    std::string closestHitGlobals;
    std::string missGlobals;
    std::string intersectionGlobals;
    // Keyed by the section's name in upper case. Godot's map keeps the order the code came in, which only orders
    // the _CODE_USED defines; this one is sorted.
    std::map<std::string, std::string> codeSections;
    std::vector<std::string> customDefines;
};

// What _build_variant_code adds at #VERSION_DEFINES besides the version's code: ShaderRD's general defines, the
// variant's define and OS::get_current_rendering_driver_name.
struct VariantDefines {
    std::string_view generalDefines;
    std::string_view variantDefine;
    std::string_view renderingDriverName;
};

class ShaderTemplate {
  public:
    struct StageTemplate {
        struct Chunk {
            enum Type : std::uint8_t {
                TYPE_VERSION_DEFINES,
                TYPE_MATERIAL_UNIFORMS,
                TYPE_VERTEX_GLOBALS,
                TYPE_FRAGMENT_GLOBALS,
                TYPE_COMPUTE_GLOBALS,
                TYPE_RAYGEN_GLOBALS,
                TYPE_ANY_HIT_GLOBALS,
                TYPE_CLOSEST_HIT_GLOBALS,
                TYPE_MISS_GLOBALS,
                TYPE_INTERSECTION_GLOBALS,
                TYPE_CODE,
                TYPE_TEXT
            };

            Type type = TYPE_TEXT;
            std::string code;
            std::string text;
        };
        std::vector<Chunk> chunks;
    };

    // Godot's _add_stage: code cut into the stage's chunks.
    void AddStage(std::string_view code, StageType stageType);

    // Godot's _build_variant_code: the stage's text with the defines and the version's code in its markers, appended
    // to builder. Runic ends an inserted text that does not end its line, so a #line directive after it starts one.
    void BuildVariantCode(std::string &builder, const VariantDefines &defines, const VersionCode &version,
                          const StageTemplate &stageTemplate) const;

    // The stages' loop of _build_variant_stage_sources: each stage of the pipeline type built, at its ShaderStage's
    // index (kShaderStageCount texts, empty for a stage the type does not have).
    std::vector<std::string> BuildStageSources(PipelineType pipelineType, const VariantDefines &defines,
                                               const VersionCode &version) const;

    const StageTemplate &GetStageTemplate(StageType stageType) const { return m_StageTemplates[stageType]; }

  private:
    StageTemplate m_StageTemplates[STAGE_TYPE_MAX];
};

} // namespace Runic::Renderer::Detail
