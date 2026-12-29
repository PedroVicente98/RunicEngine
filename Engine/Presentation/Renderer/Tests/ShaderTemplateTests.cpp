// REN-2, REN-6: GLSL templates in Godot's format, the half of ShaderRD that needs no device: glsl_builders.py's
// sections and includes (BuildRdShaderCode), ShaderRD's markers (AddStage) and the code a variant gets
// (BuildVariantCode, BuildStageSources), with the lines errors name.

#include "Shaders/GlslCompiler.hpp"
#include "Shaders/ShaderIncludeDb.hpp"
#include "Shaders/ShaderTemplate.hpp"

#include <gtest/gtest.h>

#include <map>
#include <string>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;

namespace {

// Files an include loader serves from memory, by the path written in the directive.
ShaderIncludeLoader MemoryLoader(std::map<std::string, std::string> files) {
    return [files = std::move(files)](std::string_view path,
                                      std::string_view) -> std::optional<ShaderSource> {
        const auto found = files.find(std::string(path));
        if (found == files.end()) {
            return std::nullopt;
        }
        return ShaderSource{found->first, found->second};
    };
}

constexpr const char *kTemplate = R"(// A comment before the first section is allowed.
#[vertex]

#version 450

#VERSION_DEFINES

#include "common.glsl"

#GLOBALS

void main() {
#CODE : VERTEX
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
}

#[fragment]

#version 450

#VERSION_DEFINES

#include "common.glsl"

layout(location = 0) out vec4 color;

void main() {
    color = vec4(1.0);
#CODE : FRAGMENT
}
)";

RdShaderCode BuildOrFail(const std::string &code, std::map<std::string, std::string> includes,
                         const std::string &path = "engine/test_template.glsl") {
    RdShaderCode rdCode;
    ShaderDiagnostic diagnostic;
    const ShaderStatus status = BuildRdShaderCode({path, code}, MemoryLoader(std::move(includes)), rdCode, diagnostic);
    EXPECT_EQ(status, ShaderStatus::Ok) << diagnostic.file << ":" << diagnostic.line << ": " << diagnostic.message;
    return rdCode;
}

// What ShaderRD's setup does with the code: each stage the file has, cut at its markers.
ShaderTemplate TemplateOf(const RdShaderCode &rdCode) {
    ShaderTemplate shaderTemplate;
    for (int stage = 0; stage < STAGE_TYPE_MAX; stage++) {
        if (rdCode.stages[stage]) {
            shaderTemplate.AddStage(*rdCode.stages[stage], StageType(stage));
        }
    }
    return shaderTemplate;
}

const VariantDefines kNoDefines{{}, {}, "vulkan"};

const std::string &Source(const std::vector<std::string> &sources, ShaderStage stage) {
    return sources[static_cast<std::size_t>(stage)];
}

} // namespace

TEST(ShaderTemplate, SplitsTheStagesAndPutsTheCodeInItsMarkers) {
    const RdShaderCode rdCode = BuildOrFail(kTemplate, {{"common.glsl", "const float kCommon = 1.0;\n"}});
    EXPECT_FALSE(rdCode.raytracing);
    EXPECT_TRUE(rdCode.stages[STAGE_TYPE_VERTEX].has_value());
    EXPECT_TRUE(rdCode.stages[STAGE_TYPE_FRAGMENT].has_value());
    EXPECT_FALSE(rdCode.stages[STAGE_TYPE_COMPUTE].has_value());
    const ShaderTemplate shaderTemplate = TemplateOf(rdCode);

    VersionCode code;
    code.vertexGlobals = "float vertex_global;\n";
    code.codeSections["FRAGMENT"] = "    color.r = 0.5;\n";
    const VariantDefines defines{"#define ENGINE_TEST_GENERAL\n", "#define ENGINE_TEST_VARIANT\n", "vulkan"};
    const std::vector<std::string> sources =
        shaderTemplate.BuildStageSources(PipelineType::Rasterization, defines, code);
    ASSERT_EQ(sources.size(), kShaderStageCount);
    const std::string &vertex = Source(sources, ShaderStage::Vertex);
    const std::string &fragment = Source(sources, ShaderStage::Fragment);
    EXPECT_TRUE(Source(sources, ShaderStage::Compute).empty());
    EXPECT_NE(vertex.find("#define ENGINE_TEST_GENERAL\n#define ENGINE_TEST_VARIANT"), std::string::npos);
    EXPECT_NE(vertex.find("float vertex_global;"), std::string::npos);
    EXPECT_NE(vertex.find("kCommon"), std::string::npos);
    EXPECT_EQ(vertex.find("color.r = 0.5"), std::string::npos);
    EXPECT_NE(fragment.find("color.r = 0.5"), std::string::npos);
    EXPECT_NE(fragment.find("#define FRAGMENT_CODE_USED"), std::string::npos);
    EXPECT_NE(fragment.find("#define RENDER_DRIVER_VULKAN"), std::string::npos);
    for (const ShaderStage stage : {ShaderStage::Vertex, ShaderStage::Fragment}) {
        EXPECT_TRUE(CompileGlsl(stage, Source(sources, stage), rdCode.sourceNames).Succeeded())
            << Source(sources, stage);
    }
}

TEST(ShaderTemplate, TheVersionDefinesAreGodots) {
    ShaderTemplate shaderTemplate;
    shaderTemplate.AddStage("#version 450\n#VERSION_DEFINES\nvoid main() {}\n", STAGE_TYPE_VERTEX);
    VersionCode code;
    code.uniforms = "float engine_test_uniform;\n";
    code.customDefines = {"#define ENGINE_TEST_CUSTOM\n"};
    code.codeSections["VERTEX"] = "";
    code.codeSections["FRAGMENT"] = "";
    std::string builder;
    shaderTemplate.BuildVariantCode(builder,
                                    {"#define ENGINE_TEST_GENERAL\n", "#define ENGINE_TEST_VARIANT\n", "vulkan"}, code,
                                    shaderTemplate.GetStageTemplate(STAGE_TYPE_VERTEX));
    EXPECT_EQ(builder, "#version 450\n"
                       "\n#define ENGINE_TEST_GENERAL\n#define ENGINE_TEST_VARIANT\n#define ENGINE_TEST_CUSTOM\n\n"
                       "#define MATERIAL_UNIFORMS_USED\n"
                       "#define FRAGMENT_CODE_USED\n#define VERTEX_CODE_USED\n"
                       "#define RENDER_DRIVER_VULKAN\n"
                       "#define samplerExternalOES sampler2D\n#define textureExternalOES texture2D\n"
                       "void main() {}\n\n");
}

TEST(ShaderTemplate, AnErrorInAnIncludeNamesTheIncludedFileAndLine) {
    const RdShaderCode rdCode =
        BuildOrFail(kTemplate, {{"common.glsl", "// line 1\nconst float kBroken = missing_value;\n"}});
    const std::vector<std::string> sources =
        TemplateOf(rdCode).BuildStageSources(PipelineType::Rasterization, kNoDefines, {});
    const SpirvResult result =
        CompileGlsl(ShaderStage::Vertex, Source(sources, ShaderStage::Vertex), rdCode.sourceNames);
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_EQ(result.diagnostics.front().file, "common.glsl");
    EXPECT_EQ(result.diagnostics.front().line, 2);
}

TEST(ShaderTemplate, AnErrorInTheTemplateNamesItsLine) {
    std::string broken = kTemplate;
    broken.replace(broken.find("color = vec4(1.0);"), std::string("color = vec4(1.0);").size(),
                   "color = broken_value;");
    const RdShaderCode rdCode = BuildOrFail(broken, {{"common.glsl", "\n"}});
    const std::vector<std::string> sources =
        TemplateOf(rdCode).BuildStageSources(PipelineType::Rasterization, kNoDefines, {});
    const SpirvResult result =
        CompileGlsl(ShaderStage::Fragment, Source(sources, ShaderStage::Fragment), rdCode.sourceNames);
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_EQ(result.diagnostics.front().file, "engine/test_template.glsl");
    EXPECT_EQ(result.diagnostics.front().line, 28);
}

TEST(ShaderTemplate, AMissingIncludeIsADiagnostic) {
    RdShaderCode rdCode;
    ShaderDiagnostic diagnostic;
    EXPECT_NE(BuildRdShaderCode({"engine/test_template.glsl", kTemplate}, MemoryLoader({}), rdCode, diagnostic),
              ShaderStatus::Ok);
    EXPECT_EQ(diagnostic.file, "engine/test_template.glsl");
    EXPECT_EQ(diagnostic.line, 8);
    EXPECT_NE(diagnostic.message.find("common.glsl"), std::string::npos);
}

TEST(ShaderTemplate, TextBeforeTheFirstSectionIsDropped) {
    // glsl_builders.py reads no stage until a section starts: what comes before belongs to none.
    const RdShaderCode rdCode = BuildOrFail("#version 450\nfloat dropped;\n#[vertex]\nfloat kept;\n", {});
    ASSERT_TRUE(rdCode.stages[STAGE_TYPE_VERTEX].has_value());
    EXPECT_EQ(*rdCode.stages[STAGE_TYPE_VERTEX], "float kept;\n");
    // A file with no fragment section still gets one, of a single line end (build_rd_header joins no lines).
    ASSERT_TRUE(rdCode.stages[STAGE_TYPE_FRAGMENT].has_value());
    EXPECT_EQ(*rdCode.stages[STAGE_TYPE_FRAGMENT], "\n");
}

TEST(ShaderTemplate, CommentsAreCutAsGodotsBuildCutsThem) {
    const RdShaderCode rdCode = BuildOrFail("#[compute]\nfloat a; // a comment\n// a whole line\nfloat b;\n", {});
    ASSERT_TRUE(rdCode.stages[STAGE_TYPE_COMPUTE].has_value());
    EXPECT_EQ(*rdCode.stages[STAGE_TYPE_COMPUTE], "float a; \n\nfloat b;\n");
}

TEST(ShaderTemplate, AnIncludeIsPutInOncePerStage) {
    const RdShaderCode rdCode = BuildOrFail("#[vertex]\n#include \"common.glsl\"\n#include \"common.glsl\"\nfloat "
                                            "v;\n#[fragment]\n#include \"common.glsl\"\n",
                                            {{"common.glsl", "float shared_value;\n"}});
    const std::string &vertex = *rdCode.stages[STAGE_TYPE_VERTEX];
    const std::string &fragment = *rdCode.stages[STAGE_TYPE_FRAGMENT];
    EXPECT_EQ(vertex.find("shared_value"), vertex.rfind("shared_value"));
    EXPECT_NE(vertex.find("shared_value"), std::string::npos);
    EXPECT_NE(fragment.find("shared_value"), std::string::npos);
}

TEST(ShaderTemplate, TheLineAfterAnIncludeIsReadAsGodotsBuildReadsIt) {
    // glsl_builders.py reads the line after an #include inside its include loop: it is neither cut at a comment nor
    // checked for a section header, so this #[fragment] stays text of the vertex stage (a quirk of Godot's, kept).
    const RdShaderCode rdCode = BuildOrFail("#[vertex]\n#include \"common.glsl\"\n#[fragment]\nfloat f; // kept\n",
                                            {{"common.glsl", "float c;\n"}});
    const std::string &vertex = *rdCode.stages[STAGE_TYPE_VERTEX];
    EXPECT_NE(vertex.find("#[fragment]"), std::string::npos);
    EXPECT_EQ(*rdCode.stages[STAGE_TYPE_FRAGMENT], "\n");
}

TEST(ShaderTemplate, TheClassNameIsBuildRdHeaders) {
    EXPECT_EQ(BuildOrFail("#[compute]\n", {}, "forward_clustered/scene_forward_clustered.glsl").className,
              "SceneForwardClusteredShaderRD");
    EXPECT_EQ(BuildOrFail("#[compute]\n", {}, "effects/ssao_3d.glsl").className, "Ssao3DShaderRD");
    EXPECT_EQ(BuildOrFail("#[compute]\n", {}, "blit.glsl").className, "BlitShaderRD");
}

TEST(ShaderTemplate, AComputeTemplateHasOneStage) {
    const RdShaderCode rdCode = BuildOrFail(R"(#[compute]
#version 450
#VERSION_DEFINES
layout(local_size_x = 1) in;
void main() {}
)",
                                            {});
    EXPECT_FALSE(rdCode.stages[STAGE_TYPE_VERTEX].has_value());
    EXPECT_FALSE(rdCode.stages[STAGE_TYPE_FRAGMENT].has_value());
    ASSERT_TRUE(rdCode.stages[STAGE_TYPE_COMPUTE].has_value());
    const std::vector<std::string> sources =
        TemplateOf(rdCode).BuildStageSources(PipelineType::Compute, kNoDefines, {});
    for (std::size_t i = 0; i < sources.size(); i++) {
        EXPECT_EQ(sources[i].empty(), static_cast<ShaderStage>(i) != ShaderStage::Compute);
    }
    EXPECT_TRUE(
        CompileGlsl(ShaderStage::Compute, Source(sources, ShaderStage::Compute), rdCode.sourceNames).Succeeded());
}

TEST(ShaderTemplate, RayTracingSectionsMakeARayTracingShader) {
    const RdShaderCode rdCode = BuildOrFail(R"(#[raygen]
#version 460
#VERSION_DEFINES
#GLOBALS
void main() {}
#[miss]
#version 460
#GLOBALS
void main() {}
#[closest_hit]
#version 460
#GLOBALS
void main() {}
#[compute]
void main() {}
)",
                                            {});
    // A ray tracing section makes setup_raytracing's shader: the compute section is not passed.
    EXPECT_TRUE(rdCode.raytracing);
    EXPECT_TRUE(rdCode.stages[STAGE_TYPE_RAYGEN].has_value());
    EXPECT_TRUE(rdCode.stages[STAGE_TYPE_MISS].has_value());
    EXPECT_TRUE(rdCode.stages[STAGE_TYPE_CLOSEST_HIT].has_value());
    EXPECT_FALSE(rdCode.stages[STAGE_TYPE_ANY_HIT].has_value());
    EXPECT_FALSE(rdCode.stages[STAGE_TYPE_INTERSECTION].has_value());
    EXPECT_FALSE(rdCode.stages[STAGE_TYPE_COMPUTE].has_value());

    VersionCode code;
    code.raygenGlobals = "float raygen_global;\n";
    code.missGlobals = "float miss_global;\n";
    code.closestHitGlobals = "float closest_hit_global;\n";
    const std::vector<std::string> sources =
        TemplateOf(rdCode).BuildStageSources(PipelineType::Raytracing, kNoDefines, code);
    EXPECT_NE(Source(sources, ShaderStage::Raygen).find("raygen_global"), std::string::npos);
    EXPECT_NE(Source(sources, ShaderStage::Miss).find("miss_global"), std::string::npos);
    EXPECT_NE(Source(sources, ShaderStage::ClosestHit).find("closest_hit_global"), std::string::npos);
    EXPECT_TRUE(Source(sources, ShaderStage::AnyHit).empty());
    EXPECT_TRUE(Source(sources, ShaderStage::Intersection).empty());
    EXPECT_TRUE(Source(sources, ShaderStage::Vertex).empty());
}

TEST(ShaderTemplate, ABuiltInIncludeIsPutInWhereTheStageIsCut) {
    // _add_stage puts in a file of ShaderIncludeDB for an #include its build left (the runtime's built-in files).
    ShaderIncludeDb::RegisterBuiltInIncludeFile("engine/test_builtin_inc.glsl", "float builtin_value;\n#GLOBALS");
    ShaderTemplate shaderTemplate;
    shaderTemplate.AddStage(
        "#include \"engine/test_builtin_inc.glsl\"\n#include \"engine/test_unknown.glsl\"\nvoid main() {}\n",
        STAGE_TYPE_FRAGMENT);
    VersionCode code;
    code.fragmentGlobals = "float fragment_global;\n";
    std::string builder;
    shaderTemplate.BuildVariantCode(builder, kNoDefines, code, shaderTemplate.GetStageTemplate(STAGE_TYPE_FRAGMENT));
    EXPECT_EQ(
        builder,
        "float builtin_value;\nfloat fragment_global;\n#include \"engine/test_unknown.glsl\"\nvoid main() {}\n\n");
}
