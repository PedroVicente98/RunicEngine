// REN-2: GLSL templates in Godot's format: sections, includes, markers and the lines errors name.

#include "Shaders/GlslCompiler.hpp"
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

ShaderTemplate ParseOrFail(const std::string &code, std::map<std::string, std::string> includes) {
    ShaderTemplate shaderTemplate;
    ShaderDiagnostic diagnostic;
    const ShaderStatus status =
        ShaderTemplate::Parse({"engine:test_template.glsl", code},
                              MemoryLoader(std::move(includes)), shaderTemplate, diagnostic);
    EXPECT_EQ(status, ShaderStatus::Ok)
        << diagnostic.file << ":" << diagnostic.line << ": " << diagnostic.message;
    return shaderTemplate;
}

} // namespace

TEST(ShaderTemplate, SplitsTheStagesAndPutsTheCodeInItsMarkers) {
    const ShaderTemplate shaderTemplate =
        ParseOrFail(kTemplate, {{"common.glsl", "const float kCommon = 1.0;\n"}});
    EXPECT_FALSE(shaderTemplate.IsCompute());

    TemplateCode code;
    code.variantDefines = "#define ENGINE_TEST_VARIANT\n";
    code.vertexGlobals = "float vertex_global;\n";
    code.code["FRAGMENT"] = "    color.r = 0.5;\n";
    const std::vector<TemplateStageSource> stages = shaderTemplate.Build(code);
    ASSERT_EQ(stages.size(), 2u);
    EXPECT_EQ(stages[0].stage, ShaderStage::Vertex);
    EXPECT_EQ(stages[1].stage, ShaderStage::Fragment);
    EXPECT_NE(stages[0].glsl.find("#define ENGINE_TEST_VARIANT"), std::string::npos);
    EXPECT_NE(stages[0].glsl.find("float vertex_global;"), std::string::npos);
    EXPECT_NE(stages[0].glsl.find("kCommon"), std::string::npos);
    EXPECT_EQ(stages[0].glsl.find("color.r = 0.5"), std::string::npos);
    EXPECT_NE(stages[1].glsl.find("color.r = 0.5"), std::string::npos);
    EXPECT_NE(stages[1].glsl.find("#define FRAGMENT_CODE_USED"), std::string::npos);
    for (const TemplateStageSource &stage : stages) {
        EXPECT_TRUE(CompileGlsl(stage.stage, stage.glsl, shaderTemplate.SourceNames()).Succeeded())
            << stage.glsl;
    }
}

TEST(ShaderTemplate, AnErrorInAnIncludeNamesTheIncludedFileAndLine) {
    const ShaderTemplate shaderTemplate = ParseOrFail(
        kTemplate, {{"common.glsl", "// line 1\nconst float kBroken = missing_value;\n"}});
    const std::vector<TemplateStageSource> stages = shaderTemplate.Build({});
    const SpirvResult result =
        CompileGlsl(stages[0].stage, stages[0].glsl, shaderTemplate.SourceNames());
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_EQ(result.diagnostics.front().file, "common.glsl");
    EXPECT_EQ(result.diagnostics.front().line, 2);
}

TEST(ShaderTemplate, AnErrorInTheTemplateNamesItsLine) {
    std::string broken = kTemplate;
    broken.replace(broken.find("color = vec4(1.0);"), std::string("color = vec4(1.0);").size(),
                   "color = broken_value;");
    const ShaderTemplate shaderTemplate = ParseOrFail(broken, {{"common.glsl", "\n"}});
    const std::vector<TemplateStageSource> stages = shaderTemplate.Build({});
    const SpirvResult result =
        CompileGlsl(stages[1].stage, stages[1].glsl, shaderTemplate.SourceNames());
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_EQ(result.diagnostics.front().file, "engine:test_template.glsl");
    EXPECT_EQ(result.diagnostics.front().line, 28);
}

TEST(ShaderTemplate, AMissingIncludeIsADiagnostic) {
    ShaderTemplate shaderTemplate;
    ShaderDiagnostic diagnostic;
    EXPECT_NE(ShaderTemplate::Parse({"engine:test_template.glsl", kTemplate}, MemoryLoader({}),
                                    shaderTemplate, diagnostic),
              ShaderStatus::Ok);
    EXPECT_EQ(diagnostic.file, "engine:test_template.glsl");
    EXPECT_EQ(diagnostic.line, 8);
    EXPECT_NE(diagnostic.message.find("common.glsl"), std::string::npos);
}

TEST(ShaderTemplate, CodeBeforeTheFirstSectionIsADiagnostic) {
    ShaderTemplate shaderTemplate;
    ShaderDiagnostic diagnostic;
    EXPECT_NE(ShaderTemplate::Parse({"engine:test_template.glsl", "#version 450\n#[vertex]\n"},
                                    MemoryLoader({}), shaderTemplate, diagnostic),
              ShaderStatus::Ok);
    EXPECT_EQ(diagnostic.line, 1);
}

TEST(ShaderTemplate, AComputeTemplateHasOneStage) {
    const ShaderTemplate shaderTemplate = ParseOrFail(R"(#[compute]
#version 450
#VERSION_DEFINES
layout(local_size_x = 1) in;
void main() {}
)",
                                                      {});
    EXPECT_TRUE(shaderTemplate.IsCompute());
    const std::vector<TemplateStageSource> stages = shaderTemplate.Build({});
    ASSERT_EQ(stages.size(), 1u);
    EXPECT_EQ(stages[0].stage, ShaderStage::Compute);
    EXPECT_TRUE(
        CompileGlsl(stages[0].stage, stages[0].glsl, shaderTemplate.SourceNames()).Succeeded());
}
