/**************************************************************************/
/*  shader_rd.cpp                                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/shader_rd.cpp; rewritten in Runic types.
#include "Shaders/ShaderTemplate.hpp"

#include "Shaders/ShaderStrings.hpp"

#include <algorithm>
#include <format>
#include <set>

namespace Runic::Renderer::Detail {

namespace {

// Godot's section headers (glsl_builders.py) and ShaderRD's markers.
constexpr std::string_view kVertexSection = "#[vertex]";
constexpr std::string_view kFragmentSection = "#[fragment]";
constexpr std::string_view kComputeSection = "#[compute]";
constexpr std::string_view kSectionPrefix = "#[";
constexpr std::string_view kVersionDefinesMarker = "#VERSION_DEFINES";
constexpr std::string_view kGlobalsMarker = "#GLOBALS";
constexpr std::string_view kMaterialUniformsMarker = "#MATERIAL_UNIFORMS";
constexpr std::string_view kCodeMarker = "#CODE";
constexpr std::string_view kCodeNameSeparator = ":";
constexpr std::string_view kIncludeDirective = "#include ";
constexpr std::string_view kVersionDirective = "#version";
constexpr std::string_view kCommentPrefix = "//";
constexpr std::string_view kBlockCommentStart = "/*";
constexpr std::string_view kBlockCommentEnd = "*/";
constexpr char kQuote = '"';
constexpr char kCarriageReturn = '\r';
constexpr std::string_view kNewLine = "\n";

// What ShaderRD::_build_variant_code adds at #VERSION_DEFINES besides the variant's defines.
constexpr std::string_view kMaterialUniformsUsedDefine = "#define MATERIAL_UNIFORMS_USED\n";
constexpr std::string_view kCodeUsedDefineFormat = "#define {}_CODE_USED\n";
constexpr std::string_view kDriverDefines = "#define RENDER_DRIVER_VULKAN\n"
                                            "#define samplerExternalOES sampler2D\n"
                                            "#define textureExternalOES texture2D\n";

// A #line directive: the next line is <line> of source string <source> (SourceNames' index).
constexpr std::string_view kLineDirectiveFormat = "#line {} {}\n";

constexpr int kFirstLine = 1;
constexpr int kNoLine = 0;
constexpr int kTopLevelDepth = 0;

} // namespace

// Reads a template and its includes into ShaderTemplate's stages (Godot's glsl_builders.py and
// ShaderRD::_add_stage in one pass), keeping where every line came from so the text carries #line
// directives from its #version on.
class ShaderTemplateParser {
  public:
    ShaderTemplateParser(const ShaderIncludeLoader &loader, ShaderTemplate &out,
                         ShaderDiagnostic &diagnostic)
        : m_Loader(loader), m_Out(out), m_Diagnostic(diagnostic) {}

    ShaderStatus Parse(const ShaderSource &source) {
        m_Out = ShaderTemplate{};
        const ShaderStatus status = ParseFile(source, AddSource(source.path), kTopLevelDepth);
        if (status != ShaderStatus::Ok) {
            return status;
        }
        if (m_Out.m_Stages.empty()) {
            return Fail(source.path, kFirstLine,
                        "no section: a template has #[vertex] and #[fragment], or #[compute]");
        }
        const bool hasVertex =
            std::ranges::any_of(m_Out.m_Stages, [](const ShaderTemplate::Stage &stage) {
                return stage.stage == ShaderStage::Vertex;
            });
        if (!m_Out.m_Compute && !hasVertex) {
            return Fail(source.path, kFirstLine, "a #[fragment] section needs a #[vertex] section");
        }
        std::ranges::stable_sort(m_Out.m_Stages, {}, [](const ShaderTemplate::Stage &stage) {
            return static_cast<int>(stage.stage);
        });
        return ShaderStatus::Ok;
    }

  private:
    struct Position {
        int source = kNoLine;
        int line = kNoLine;
        bool operator==(const Position &) const = default;
    };

    // The state of the stage being read.
    struct StageState {
        std::set<std::string> included; // Godot includes a file once per stage
        bool versionSeen = false;
        std::optional<Position> next; // where the text continues without a #line; none: unknown
        std::string text;             // the text chunk being gathered
    };

    int AddSource(const std::string &path) {
        const auto found = std::ranges::find(m_Out.m_SourceNames, path);
        if (found != m_Out.m_SourceNames.end()) {
            return static_cast<int>(found - m_Out.m_SourceNames.begin());
        }
        m_Out.m_SourceNames.push_back(path);
        return static_cast<int>(m_Out.m_SourceNames.size()) - 1;
    }

    ShaderStatus Fail(const std::string &file, int line, std::string message) {
        m_Diagnostic = {file, line, std::move(message)};
        return ShaderStatus::ParseError;
    }

    ShaderTemplate::Stage *Current() {
        return m_Out.m_Stages.empty() ? nullptr : &m_Out.m_Stages.back();
    }

    void FlushText() {
        ShaderTemplate::Stage *stage = Current();
        if (stage != nullptr && !m_State.text.empty()) {
            ShaderTemplate::Chunk chunk;
            chunk.type = ShaderTemplate::Chunk::TYPE_TEXT;
            chunk.text = std::move(m_State.text);
            stage->chunks.push_back(std::move(chunk));
        }
        m_State.text.clear();
    }

    void PushMarker(ShaderTemplate::Chunk chunk) {
        FlushText();
        Current()->chunks.push_back(std::move(chunk));
        m_State.next.reset(); // the marker's text has lines of its own
    }

    void EmitLine(std::string_view line, Position position) {
        if (m_State.versionSeen && m_State.next != position) {
            m_State.text += std::format(kLineDirectiveFormat, position.line, position.source);
        }
        m_State.text += line;
        m_State.text += kNewLine;
        m_State.next = Position{position.source, position.line + 1};
        if (StripEdges(line).starts_with(kVersionDirective)) {
            m_State.versionSeen = true;
            m_State.next.reset(); // what follows #version is numbered by a #line
        }
    }

    ShaderStatus BeginSection(std::string_view header, const std::string &file, int line) {
        ShaderStage stage = ShaderStage::Vertex;
        if (header == kVertexSection) {
            stage = ShaderStage::Vertex;
        } else if (header == kFragmentSection) {
            stage = ShaderStage::Fragment;
        } else if (header == kComputeSection) {
            stage = ShaderStage::Compute;
        } else {
            return Fail(file, line, std::format("unknown section {}", header));
        }
        const bool compute = stage == ShaderStage::Compute;
        for (const ShaderTemplate::Stage &existing : m_Out.m_Stages) {
            if (existing.stage == stage) {
                return Fail(file, line, std::format("a second {} section", header));
            }
            if ((existing.stage == ShaderStage::Compute) != compute) {
                return Fail(file, line, "#[compute] cannot share a template with other sections");
            }
        }
        FlushText();
        m_Out.m_Compute = compute;
        m_Out.m_Stages.push_back({stage, {}});
        m_State = StageState{};
        return ShaderStatus::Ok;
    }

    ShaderStatus Include(std::string_view directive, const ShaderSource &file, int line,
                         int depth) {
        const std::string argument = StripEdges(directive.substr(kIncludeDirective.size()));
        const std::size_t end = argument.find(kQuote, 1);
        if (argument.empty() || argument.front() != kQuote || end == std::string::npos) {
            return Fail(file.path, line, "#include needs a \"file\"");
        }
        const std::string path = argument.substr(1, end - 1);
        if (depth >= kMaxIncludeDepth) {
            return Fail(file.path, line,
                        std::format("#include \"{}\": more than {} nested includes", path,
                                    kMaxIncludeDepth));
        }
        std::optional<ShaderSource> included = m_Loader ? m_Loader(path, file.path) : std::nullopt;
        if (!included) {
            return Fail(file.path, line, std::format("#include \"{}\" could not be found", path));
        }
        if (!m_State.included.insert(included->path).second) {
            m_State.next.reset();
            return ShaderStatus::Ok;
        }
        const ShaderStatus status = ParseFile(*included, AddSource(included->path), depth + 1);
        m_State.next.reset();
        return status;
    }

    ShaderStatus ParseFile(const ShaderSource &file, int source, int depth) {
        std::vector<std::string> lines = Split(file.code, kNewLine);
        if (!lines.empty() && lines.back().empty()) {
            lines.pop_back(); // the text after the last newline
        }
        for (std::size_t i = 0; i < lines.size(); i++) {
            std::string_view line = lines[i];
            if (line.ends_with(kCarriageReturn)) {
                line.remove_suffix(1);
            }
            const int number = static_cast<int>(i) + kFirstLine;
            const std::string stripped = StripEdges(line);

            if (depth == kTopLevelDepth && stripped.starts_with(kSectionPrefix)) {
                const ShaderStatus status = BeginSection(stripped, file.path, number);
                if (status != ShaderStatus::Ok) {
                    return status;
                }
                continue;
            }
            if (Current() == nullptr) {
                // Comments may come first (a license header, a description).
                if (m_InBlockComment || stripped.starts_with(kBlockCommentStart)) {
                    const std::size_t from = m_InBlockComment ? 0 : kBlockCommentStart.size();
                    m_InBlockComment = stripped.find(kBlockCommentEnd, from) == std::string::npos;
                    continue;
                }
                if (stripped.empty() || stripped.starts_with(kCommentPrefix)) {
                    continue;
                }
                return Fail(file.path, number,
                            "text before the first section (#[vertex], #[fragment] or #[compute])");
            }

            ShaderTemplate::Chunk chunk;
            if (line.starts_with(kVersionDefinesMarker)) {
                chunk.type = ShaderTemplate::Chunk::TYPE_VERSION_DEFINES;
                PushMarker(std::move(chunk));
            } else if (line.starts_with(kGlobalsMarker)) {
                chunk.type = ShaderTemplate::Chunk::TYPE_GLOBALS;
                PushMarker(std::move(chunk));
            } else if (line.starts_with(kMaterialUniformsMarker)) {
                chunk.type = ShaderTemplate::Chunk::TYPE_MATERIAL_UNIFORMS;
                PushMarker(std::move(chunk));
            } else if (line.starts_with(kCodeMarker)) {
                chunk.type = ShaderTemplate::Chunk::TYPE_CODE;
                chunk.code = ToUpper(
                    StripEdges(ReplaceAll(line.substr(kCodeMarker.size()), kCodeNameSeparator, {})));
                PushMarker(std::move(chunk));
            } else if (line.starts_with(kIncludeDirective)) {
                const ShaderStatus status = Include(line, file, number, depth);
                if (status != ShaderStatus::Ok) {
                    return status;
                }
            } else {
                EmitLine(line, {source, number});
            }
        }
        if (depth == kTopLevelDepth) {
            FlushText();
        }
        return ShaderStatus::Ok;
    }

    const ShaderIncludeLoader &m_Loader;
    ShaderTemplate &m_Out;
    ShaderDiagnostic &m_Diagnostic;
    StageState m_State;
    bool m_InBlockComment = false; // inside a /* */ comment before the first section
};

ShaderStatus ShaderTemplate::Parse(const ShaderSource &source, const ShaderIncludeLoader &loader,
                                   ShaderTemplate &outTemplate, ShaderDiagnostic &outDiagnostic) {
    ShaderTemplateParser parser(loader, outTemplate, outDiagnostic);
    const ShaderStatus status = parser.Parse(source);
    if (status != ShaderStatus::Ok) {
        outTemplate = ShaderTemplate{};
    }
    return status;
}

std::vector<TemplateStageSource> ShaderTemplate::Build(const TemplateCode &code) const {
    std::vector<TemplateStageSource> stages;
    for (const Stage &stage : m_Stages) {
        std::string glsl;
        for (const Chunk &chunk : stage.chunks) {
            switch (chunk.type) {
            case Chunk::TYPE_VERSION_DEFINES:
                glsl += kNewLine; // the defines begin on a line of their own
                glsl += code.variantDefines;
                for (const std::string &define : code.customDefines) {
                    glsl += define;
                }
                glsl += kNewLine;
                if (!code.uniforms.empty()) {
                    glsl += kMaterialUniformsUsedDefine;
                }
                for (const auto &[name, text] : code.code) {
                    glsl += std::format(kCodeUsedDefineFormat, name);
                }
                glsl += kDriverDefines;
                break;
            case Chunk::TYPE_MATERIAL_UNIFORMS:
                glsl += code.uniforms;
                break;
            case Chunk::TYPE_GLOBALS:
                switch (stage.stage) {
                case ShaderStage::Vertex:
                    glsl += code.vertexGlobals;
                    break;
                case ShaderStage::Fragment:
                    glsl += code.fragmentGlobals;
                    break;
                case ShaderStage::Compute:
                    glsl += code.computeGlobals;
                    break;
                case ShaderStage::TesselationControl:
                case ShaderStage::TesselationEvaluation:
                case ShaderStage::Raygen:
                case ShaderStage::AnyHit:
                case ShaderStage::ClosestHit:
                case ShaderStage::Miss:
                case ShaderStage::Intersection:
                    break; // their globals come with ShaderRD's ray tracing stages: REN-6 checkpoint 1, step 4
                }
                break;
            case Chunk::TYPE_CODE:
                if (const auto found = code.code.find(chunk.code); found != code.code.end()) {
                    glsl += found->second;
                }
                break;
            case Chunk::TYPE_TEXT:
                glsl += chunk.text;
                break;
            }
            if (!glsl.empty() && !glsl.ends_with(kNewLine)) {
                glsl += kNewLine; // inserted code ends its line before the template goes on
            }
        }
        stages.push_back({stage.stage, std::move(glsl)});
    }
    return stages;
}

} // namespace Runic::Renderer::Detail
