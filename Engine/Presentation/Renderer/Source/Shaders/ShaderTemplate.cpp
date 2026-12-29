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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/shader_rd.cpp (_add_stage, _build_variant_code, _build_variant_stage_sources), glsl_builders.py (include_file_in_rd_header, build_rd_header); rewritten in Runic types.
#include "Shaders/ShaderTemplate.hpp"

#include "Shaders/ShaderIncludeDb.hpp"
#include "Shaders/ShaderStrings.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <vector>

namespace Runic::Renderer::Detail {

namespace {

// glsl_builders.py's section headers, in StageType's order.
constexpr std::string_view kSectionHeaders[STAGE_TYPE_MAX] = {
    "#[vertex]", "#[fragment]", "#[compute]", "#[raygen]", "#[any_hit]", "#[closest_hit]", "#[miss]", "#[intersection]",
};
constexpr std::string_view kComment = "//";
constexpr std::string_view kIncludeDirective = "#include ";
constexpr std::string_view kCarriageReturn = "\r";
constexpr std::string_view kNewLine = "\n";
constexpr std::string_view kGlslExtension = ".glsl";
constexpr std::string_view kUnderscore = "_";
constexpr std::string_view kDot = ".";
constexpr std::string_view kClassNameSuffix = "ShaderRD";
constexpr char kPathSeparator = '/';
// What an include's name has around it (its quotes), which glsl_builders.py cuts off.
constexpr std::size_t kIncludeQuoteLength = 1;

// ShaderRD's markers.
constexpr std::string_view kVersionDefinesMarker = "#VERSION_DEFINES";
constexpr std::string_view kGlobalsMarker = "#GLOBALS";
constexpr std::string_view kMaterialUniformsMarker = "#MATERIAL_UNIFORMS";
constexpr std::string_view kCodeMarker = "#CODE";
constexpr std::string_view kCodeNameSeparator = ":";
constexpr char kQuote = '"';
// Where an include's file name starts: after its opening quote.
constexpr std::size_t kIncludeNameStart = 1;

// What _build_variant_code adds at #VERSION_DEFINES.
constexpr std::string_view kMaterialUniformsUsedDefine = "#define MATERIAL_UNIFORMS_USED\n";
constexpr std::string_view kCodeUsedDefineFormat = "#define {}_CODE_USED\n";
constexpr std::string_view kRenderDriverDefineFormat = "#define RENDER_DRIVER_{}\n";
constexpr std::string_view kExternalSamplerDefine = "#define samplerExternalOES sampler2D\n";
constexpr std::string_view kExternalTextureDefine = "#define textureExternalOES texture2D\n";

// Runic's #line directives: the next line is <line> of source string <source> (RdShaderCode::sourceNames' index).
constexpr std::string_view kLineDirectiveFormat = "#line {} {}";
constexpr std::string_view kVersionDirective = "#version";
constexpr int kFirstLine = 1;
constexpr int kNoSource = -1;

constexpr int kNotReading = -1;

// Python's str.title(): a letter after a letter in lower case, any other letter in upper case.
std::string Title(std::string_view text) {
    std::string titled;
    bool previousIsCased = false;
    for (const char c : text) {
        const bool cased = std::isalpha(static_cast<unsigned char>(c)) != 0;
        if (cased) {
            titled += static_cast<char>(previousIsCased ? std::tolower(static_cast<unsigned char>(c))
                                                        : std::toupper(static_cast<unsigned char>(c)));
        } else {
            titled += c;
        }
        previousIsCased = cased;
    }
    return titled;
}

// Whether a line starts one of ShaderRD's markers, after which _add_stage starts a chunk of its own.
bool IsMarker(std::string_view line) {
    return line.starts_with(kVersionDefinesMarker) || line.starts_with(kGlobalsMarker) ||
           line.starts_with(kMaterialUniformsMarker) || line.starts_with(kCodeMarker);
}

// glsl_builders.py's RDHeaderStruct: each stage's lines and the files it has included, and the stage being read.
// line_offset and the stage offsets Godot counts are not kept: build_rd_header never reads them (the #line
// directives say where each line came from).
struct RdHeaderStruct {
    std::vector<std::string> lines[STAGE_TYPE_MAX];
    std::vector<std::string> includedFiles[STAGE_TYPE_MAX];
    int reading = kNotReading;

    // Runic: where each stage's next line is expected to come from, so a jump gets a #line directive.
    struct Position {
        int source = kNoSource;
        int line = 0;
        bool operator==(const Position &) const = default;
    };
    std::optional<Position> next[STAGE_TYPE_MAX];
    bool versionSeen[STAGE_TYPE_MAX] = {};
    std::vector<std::string> sourceNames;
};

int AddSourceName(RdHeaderStruct &headerData, const std::string &path) {
    const auto found = std::ranges::find(headerData.sourceNames, path);
    if (found != headerData.sourceNames.end()) {
        return static_cast<int>(found - headerData.sourceNames.begin());
    }
    headerData.sourceNames.push_back(path);
    return static_cast<int>(headerData.sourceNames.size()) - 1;
}

// Adds line to the stage being read (none: dropped, as Godot's lines before the first section are), with a #line
// directive first when it does not follow the stage's previous line.
void AddLine(RdHeaderStruct &headerData, const std::string &line, RdHeaderStruct::Position position) {
    if (headerData.reading == kNotReading) {
        return;
    }
    const int stage = headerData.reading;
    if (headerData.versionSeen[stage] && headerData.next[stage] != position) {
        headerData.lines[stage].push_back(std::format(kLineDirectiveFormat, position.line, position.source));
    }
    headerData.lines[stage].push_back(line);
    headerData.next[stage] = RdHeaderStruct::Position{position.source, position.line + 1};
    if (StripEdges(line).starts_with(kVersionDirective)) {
        headerData.versionSeen[stage] = true;
        headerData.next[stage].reset(); // the line after #version is numbered by a #line
    } else if (IsMarker(line)) {
        headerData.next[stage].reset(); // the marker's text has lines of its own
    }
}

// Python's "\n".join.
std::string JoinLines(const std::vector<std::string> &lines) {
    std::string joined;
    for (std::size_t i = 0; i < lines.size(); i++) {
        if (i > 0) {
            joined += kNewLine;
        }
        joined += lines[i];
    }
    return joined;
}

// The file's lines as Python's readline gives them, without their line ends.
std::vector<std::string> ReadLines(const std::string &code) {
    std::vector<std::string> lines = Split(code, kNewLine);
    if (!lines.empty() && lines.back().empty()) {
        lines.pop_back(); // the text after the last newline
    }
    return lines;
}

ShaderStatus IncludeFileInRdHeader(const ShaderSource &file, const ShaderIncludeLoader &loader,
                                   RdHeaderStruct &headerData, int depth, ShaderDiagnostic &outDiagnostic) {
    const int source = AddSourceName(headerData, file.path);
    const std::vector<std::string> fileLines = ReadLines(file.code);
    std::size_t next = 0; // the line readline gives next
    const auto readline = [&](std::string &line, int &number) {
        if (next >= fileLines.size()) {
            line.clear();
            number = static_cast<int>(fileLines.size()) + kFirstLine;
            return false; // the end of the file: Python's readline gives ""
        }
        line = fileLines[next];
        number = static_cast<int>(next) + kFirstLine;
        next++;
        return true;
    };

    std::string line;
    int number = 0;
    bool more = readline(line, number);
    while (more) {
        const std::size_t index = line.find(kComment);
        if (index != std::string::npos) {
            line = line.substr(0, index);
        }

        bool section = false;
        for (int stage = 0; stage < STAGE_TYPE_MAX; stage++) {
            if (line.find(kSectionHeaders[stage]) != std::string::npos) {
                headerData.reading = stage;
                more = readline(line, number);
                section = true;
                break;
            }
        }
        if (section) {
            continue;
        }

        while (line.find(kIncludeDirective) != std::string::npos) {
            const std::string stripped = StripEdges(ReplaceAll(line, kIncludeDirective, {}));
            const std::string includeline =
                stripped.size() < 2 * kIncludeQuoteLength
                    ? std::string()
                    : stripped.substr(kIncludeQuoteLength, stripped.size() - 2 * kIncludeQuoteLength);

            if (headerData.reading != kNotReading) {
                // The loader resolves the name beside the including file (Godot's thirdparty/ names, from Godot's
                // root, are the loader's to resolve too).
                const std::optional<ShaderSource> included = loader ? loader(includeline, file.path) : std::nullopt;
                if (!included) {
                    outDiagnostic = {file.path, number,
                                     std::format("#include \"{}\" could not be found!", includeline)};
                    return ShaderStatus::ParseError;
                }
                std::vector<std::string> &includedFiles = headerData.includedFiles[headerData.reading];
                if (std::ranges::find(includedFiles, included->path) == includedFiles.end()) {
                    includedFiles.push_back(included->path);
                    const ShaderStatus status =
                        IncludeFileInRdHeader(*included, loader, headerData, depth + 1, outDiagnostic);
                    if (status != ShaderStatus::Ok) {
                        return status;
                    }
                    if (headerData.reading != kNotReading) {
                        headerData.next[headerData.reading].reset(); // the includer's lines go on
                    }
                }
            }

            more = readline(line, number);
        }

        // After an include on the file's last line, this is the "" Python's readline gives at the end, added as is.
        line = ReplaceAll(ReplaceAll(line, kCarriageReturn, {}), kNewLine, {});
        AddLine(headerData, line, {source, number});

        more = readline(line, number);
    }
    return ShaderStatus::Ok;
}

} // namespace

ShaderStatus BuildRdShaderCode(const ShaderSource &source, const ShaderIncludeLoader &loader, RdShaderCode &outCode,
                               ShaderDiagnostic &outDiagnostic) {
    outCode = RdShaderCode{};
    RdHeaderStruct headerData;
    constexpr int kTopLevelDepth = 0;
    const ShaderStatus status = IncludeFileInRdHeader(source, loader, headerData, kTopLevelDepth, outDiagnostic);
    if (status != ShaderStatus::Ok) {
        return status;
    }

    const std::size_t baseNameStart = source.path.rfind(kPathSeparator);
    const std::string baseName =
        baseNameStart == std::string::npos ? source.path : source.path.substr(baseNameStart + 1);
    outCode.className =
        ReplaceAll(ReplaceAll(Title(ReplaceAll(baseName, kGlslExtension, {})), kUnderscore, {}), kDot, {}) +
        std::string(kClassNameSuffix);

    const auto code = [&](StageType stage) { return JoinLines(headerData.lines[stage]) + std::string(kNewLine); };
    const auto codeOrNone = [&](StageType stage) -> std::optional<std::string> {
        if (headerData.lines[stage].empty()) {
            return std::nullopt;
        }
        return code(stage);
    };
    if (!headerData.lines[STAGE_TYPE_RAYGEN].empty() || !headerData.lines[STAGE_TYPE_ANY_HIT].empty() ||
        !headerData.lines[STAGE_TYPE_CLOSEST_HIT].empty() || !headerData.lines[STAGE_TYPE_MISS].empty() ||
        !headerData.lines[STAGE_TYPE_INTERSECTION].empty()) { // Raytracing
        outCode.raytracing = true;
        for (const StageType stage : {STAGE_TYPE_RAYGEN, STAGE_TYPE_ANY_HIT, STAGE_TYPE_CLOSEST_HIT, STAGE_TYPE_MISS,
                                      STAGE_TYPE_INTERSECTION}) {
            outCode.stages[stage] = codeOrNone(stage);
        }
    } else if (!headerData.lines[STAGE_TYPE_COMPUTE].empty()) { // Compute
        outCode.stages[STAGE_TYPE_COMPUTE] = code(STAGE_TYPE_COMPUTE);
    } else { // Vertex/Fragment
        outCode.stages[STAGE_TYPE_VERTEX] = code(STAGE_TYPE_VERTEX);
        outCode.stages[STAGE_TYPE_FRAGMENT] = code(STAGE_TYPE_FRAGMENT);
    }
    outCode.sourceNames = std::move(headerData.sourceNames);
    return ShaderStatus::Ok;
}

void ShaderTemplate::AddStage(std::string_view code, StageType stageType) {
    std::vector<std::string> lines = Split(code, kNewLine);

    std::string text;

    std::size_t lineCount = lines.size();
    for (std::size_t i = 0; i < lineCount; i++) {
        const std::string l = lines[i];
        bool pushChunk = false;

        StageTemplate::Chunk chunk;

        if (l.starts_with(kVersionDefinesMarker)) {
            chunk.type = StageTemplate::Chunk::TYPE_VERSION_DEFINES;
            pushChunk = true;
        } else if (l.starts_with(kGlobalsMarker)) {
            switch (stageType) {
            case STAGE_TYPE_VERTEX:
                chunk.type = StageTemplate::Chunk::TYPE_VERTEX_GLOBALS;
                break;
            case STAGE_TYPE_FRAGMENT:
                chunk.type = StageTemplate::Chunk::TYPE_FRAGMENT_GLOBALS;
                break;
            case STAGE_TYPE_COMPUTE:
                chunk.type = StageTemplate::Chunk::TYPE_COMPUTE_GLOBALS;
                break;
            case STAGE_TYPE_RAYGEN:
                chunk.type = StageTemplate::Chunk::TYPE_RAYGEN_GLOBALS;
                break;
            case STAGE_TYPE_ANY_HIT:
                chunk.type = StageTemplate::Chunk::TYPE_ANY_HIT_GLOBALS;
                break;
            case STAGE_TYPE_CLOSEST_HIT:
                chunk.type = StageTemplate::Chunk::TYPE_CLOSEST_HIT_GLOBALS;
                break;
            case STAGE_TYPE_MISS:
                chunk.type = StageTemplate::Chunk::TYPE_MISS_GLOBALS;
                break;
            case STAGE_TYPE_INTERSECTION:
                chunk.type = StageTemplate::Chunk::TYPE_INTERSECTION_GLOBALS;
                break;
            default: {
            }
            }

            pushChunk = true;
        } else if (l.starts_with(kMaterialUniformsMarker)) {
            chunk.type = StageTemplate::Chunk::TYPE_MATERIAL_UNIFORMS;
            pushChunk = true;
        } else if (l.starts_with(kCodeMarker)) {
            chunk.type = StageTemplate::Chunk::TYPE_CODE;
            pushChunk = true;
            chunk.code = ToUpper(StripEdges(ReplaceAll(ReplaceFirst(l, kCodeMarker, {}), kCodeNameSeparator, {})));
        } else if (l.starts_with(kIncludeDirective)) {
            std::string includeFile = StripEdges(ReplaceAll(l, kIncludeDirective, {}));
            if (!includeFile.empty() && includeFile[0] == kQuote) {
                const std::size_t endPos = includeFile.find(kQuote, kIncludeNameStart);
                if (endPos != std::string::npos) {
                    includeFile = includeFile.substr(kIncludeNameStart, endPos - kIncludeNameStart);

                    const std::string includeCode = ShaderIncludeDb::GetBuiltInIncludeFile(includeFile);
                    if (!includeCode.empty()) {
                        // Add these lines into our parse list so we parse them as well.
                        const std::vector<std::string> includeLines = Split(includeCode, kNewLine);
                        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(i) + 1, includeLines.begin(),
                                     includeLines.end());

                        lineCount = lines.size();
                    } else {
                        // Add it in as is.
                        text += l + std::string(kNewLine);
                    }
                } else {
                    // Add it in as is.
                    text += l + std::string(kNewLine);
                }
            } else {
                // Add it in as is.
                text += l + std::string(kNewLine);
            }
        } else {
            text += l + std::string(kNewLine);
        }

        if (pushChunk) {
            if (!text.empty()) {
                StageTemplate::Chunk textChunk;
                textChunk.type = StageTemplate::Chunk::TYPE_TEXT;
                textChunk.text = text;
                m_StageTemplates[stageType].chunks.push_back(textChunk);
                text.clear();
            }
            m_StageTemplates[stageType].chunks.push_back(chunk);
        }
    }

    if (!text.empty()) {
        StageTemplate::Chunk textChunk;
        textChunk.type = StageTemplate::Chunk::TYPE_TEXT;
        textChunk.text = text;
        m_StageTemplates[stageType].chunks.push_back(textChunk);
        text.clear();
    }
}

void ShaderTemplate::BuildVariantCode(std::string &builder, const VariantDefines &defines, const VersionCode &version,
                                      const StageTemplate &stageTemplate) const {
    for (const StageTemplate::Chunk &chunk : stageTemplate.chunks) {
        switch (chunk.type) {
        case StageTemplate::Chunk::TYPE_VERSION_DEFINES: {
            builder += kNewLine; // make sure defines begin at newline
            builder += defines.generalDefines;
            builder += defines.variantDefine;
            for (const std::string &customDefine : version.customDefines) {
                builder += customDefine;
            }
            builder += kNewLine; // make sure defines begin at newline
            if (!version.uniforms.empty()) {
                builder += kMaterialUniformsUsedDefine;
            }
            for (const auto &[name, code] : version.codeSections) {
                builder += std::format(kCodeUsedDefineFormat, name);
            }
            builder += std::format(kRenderDriverDefineFormat, ToUpper(defines.renderingDriverName));
            builder += kExternalSamplerDefine;
            builder += kExternalTextureDefine;
        } break;
        case StageTemplate::Chunk::TYPE_MATERIAL_UNIFORMS: {
            builder += version.uniforms; // uniforms (same for vertex and fragment)
        } break;
        case StageTemplate::Chunk::TYPE_VERTEX_GLOBALS: {
            builder += version.vertexGlobals; // vertex globals
        } break;
        case StageTemplate::Chunk::TYPE_FRAGMENT_GLOBALS: {
            builder += version.fragmentGlobals; // fragment globals
        } break;
        case StageTemplate::Chunk::TYPE_COMPUTE_GLOBALS: {
            builder += version.computeGlobals; // compute globals
        } break;
        case StageTemplate::Chunk::TYPE_RAYGEN_GLOBALS: {
            builder += version.raygenGlobals; // raygen globals
        } break;
        case StageTemplate::Chunk::TYPE_ANY_HIT_GLOBALS: {
            builder += version.anyHitGlobals; // any_hit globals
        } break;
        case StageTemplate::Chunk::TYPE_CLOSEST_HIT_GLOBALS: {
            builder += version.closestHitGlobals; // closest_hit globals
        } break;
        case StageTemplate::Chunk::TYPE_MISS_GLOBALS: {
            builder += version.missGlobals; // miss globals
        } break;
        case StageTemplate::Chunk::TYPE_INTERSECTION_GLOBALS: {
            builder += version.intersectionGlobals; // intersection globals
        } break;
        case StageTemplate::Chunk::TYPE_CODE: {
            if (const auto found = version.codeSections.find(chunk.code); found != version.codeSections.end()) {
                builder += found->second;
            }
        } break;
        case StageTemplate::Chunk::TYPE_TEXT: {
            builder += chunk.text;
        } break;
        }
        if (!builder.empty() && !builder.ends_with(kNewLine)) {
            builder += kNewLine; // Runic: the template goes on on a line of its own (it may start with a #line)
        }
    }
}

std::vector<std::string> ShaderTemplate::BuildStageSources(PipelineType pipelineType, const VariantDefines &defines,
                                                           const VersionCode &version) const {
    std::vector<std::string> stageSources(kShaderStageCount);
    const auto build = [&](StageType stageType, ShaderStage stage) {
        std::string builder;
        BuildVariantCode(builder, defines, version, m_StageTemplates[stageType]);
        stageSources[static_cast<std::size_t>(stage)] = std::move(builder);
    };

    if (pipelineType == PipelineType::Compute) {
        // Compute stage.
        build(STAGE_TYPE_COMPUTE, ShaderStage::Compute);
    } else if (pipelineType == PipelineType::Raytracing) {
        // Raygen stage.
        build(STAGE_TYPE_RAYGEN, ShaderStage::Raygen);
        // Any hit stage.
        build(STAGE_TYPE_ANY_HIT, ShaderStage::AnyHit);
        // Closest hit stage.
        build(STAGE_TYPE_CLOSEST_HIT, ShaderStage::ClosestHit);
        // Miss stage.
        build(STAGE_TYPE_MISS, ShaderStage::Miss);
        // Intersection stage.
        build(STAGE_TYPE_INTERSECTION, ShaderStage::Intersection);
    } else {
        // Vertex stage.
        build(STAGE_TYPE_VERTEX, ShaderStage::Vertex);
        // Fragment stage.
        build(STAGE_TYPE_FRAGMENT, ShaderStage::Fragment);
    }

    return stageSources;
}

} // namespace Runic::Renderer::Detail
