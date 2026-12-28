// REN-2: Godot's shading language parser and its GLSL compiler in Runic types.

#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderLanguage.hpp"
#include "Shaders/ShaderTypes.hpp"

#include <gtest/gtest.h>

#include <string>

using namespace Runic::Renderer::Detail;

namespace {

ShaderLanguage::ShaderCompileInfo SpatialInfo() {
    ShaderLanguage::ShaderCompileInfo info;
    info.functions = ShaderTypes::Get().GetFunctions(SHADER_SPATIAL);
    info.renderModes = ShaderTypes::Get().GetModes(SHADER_SPATIAL);
    info.stencilModes = ShaderTypes::Get().GetStencilModes(SHADER_SPATIAL);
    info.shaderTypes = ShaderTypes::Get().GetTypes();
    return info;
}

constexpr const char *kSpatial = R"(shader_type spatial;
render_mode unshaded;

uniform vec4 tint : source_color = vec4(1.0, 0.5, 0.25, 1.0);
const float kHalf = 0.5;

float halve(float value) {
    return value * kHalf;
}

void fragment() {
    ALBEDO = tint.rgb * halve(2.0);
}
)";

} // namespace

TEST(ShaderLanguage, ParsesASpatialShader) {
    ShaderLanguage parser;
    ASSERT_EQ(parser.Compile(kSpatial, SpatialInfo()), ShaderStatus::Ok) << parser.GetErrorText();
    const ShaderLanguage::ShaderNode *shader = parser.GetShader();
    ASSERT_NE(shader, nullptr);
    EXPECT_TRUE(shader->uniforms.contains("tint"));
    EXPECT_EQ(shader->renderModes.size(), 1u);
}

TEST(ShaderLanguage, ReportsTheLineOfAnError) {
    ShaderLanguage parser;
    const std::string broken =
        "shader_type spatial;\n\nvoid fragment() {\n    ALBEDO = vec3(1.0)\n}\n";
    EXPECT_NE(parser.Compile(broken, SpatialInfo()), ShaderStatus::Ok);
    EXPECT_EQ(parser.GetErrorLine(), 5); // the missing ';' is found at the '}'
    EXPECT_FALSE(parser.GetErrorText().empty());
}

TEST(ShaderLanguage, RefusesAnUnknownIdentifierAndAWrongType) {
    ShaderLanguage parser;
    EXPECT_NE(parser.Compile("shader_type spatial;\nvoid fragment() {\n    ALBEDO = missing;\n}\n",
                             SpatialInfo()),
              ShaderStatus::Ok);
    EXPECT_EQ(parser.GetErrorLine(), 3);
    ShaderLanguage second;
    EXPECT_NE(second.Compile("shader_type spatial;\nvoid fragment() {\n    ALBEDO = 1;\n}\n",
                             SpatialInfo()),
              ShaderStatus::Ok);
    EXPECT_EQ(second.GetErrorLine(), 3);
}

TEST(ShaderLanguage, WarnsAboutAnUnusedUniform) {
    ShaderLanguage parser;
    parser.EnableWarningChecking(true);
    parser.SetWarningFlags(ShaderWarning::UNUSED_UNIFORM_FLAG);
    ASSERT_EQ(
        parser.Compile("shader_type spatial;\nuniform float unused_value;\nvoid fragment() {}\n",
                       SpatialInfo()),
        ShaderStatus::Ok);
    ASSERT_EQ(parser.GetWarnings().size(), 1u);
    EXPECT_EQ(parser.GetWarnings().front().GetCode(), ShaderWarning::UNUSED_UNIFORM);
    EXPECT_EQ(parser.GetWarnings().front().GetLine(), 2);
}

TEST(ShaderLanguage, FoldsConstantMatrixTimesVector) {
    // Godot folded mat4 * vec4 with the wrong operand; this checks the corrected fold.
    ShaderLanguage parser;
    ASSERT_EQ(parser.Compile(
                  "shader_type spatial;\n"
                  "const vec4 kFolded = mat4(vec4(2.0, 0.0, 0.0, 0.0), vec4(0.0, 3.0, 0.0, 0.0),"
                  " vec4(0.0, 0.0, 4.0, 0.0), vec4(0.0, 0.0, 0.0, 5.0)) * vec4(1.0);\n"
                  "void fragment() { ALBEDO = kFolded.xyz; }\n",
                  SpatialInfo()),
              ShaderStatus::Ok)
        << parser.GetErrorText();
    const ShaderLanguage::ShaderNode::Constant &constant =
        parser.GetShader()->constants.at("kFolded");
    ASSERT_NE(constant.initializer, nullptr);
    const std::vector<ShaderLanguage::Scalar> values = constant.initializer->GetValues();
    // Folded at parse time: the product's values are the matrix's diagonal.
    ASSERT_EQ(values.size(), 4u);
    EXPECT_FLOAT_EQ(values[0].real, 2.0f);
    EXPECT_FLOAT_EQ(values[1].real, 3.0f);
    EXPECT_FLOAT_EQ(values[2].real, 4.0f);
    EXPECT_FLOAT_EQ(values[3].real, 5.0f);
}

TEST(ShaderCompiler, TranslatesASpatialShaderToGlsl) {
    ShaderCompiler compiler;
    ShaderCompiler::DefaultIdentifierActions actions;
    actions.renames["ALBEDO"] = "albedo";
    actions.baseUniformString = "material.";
    compiler.Initialize(actions);

    ShaderCompiler::IdentifierActions identifierActions;
    identifierActions.entryPointStages["vertex"] = ShaderCompiler::STAGE_VERTEX;
    identifierActions.entryPointStages["fragment"] = ShaderCompiler::STAGE_FRAGMENT;
    std::unordered_map<std::string, ShaderLanguage::ShaderNode::Uniform> uniforms;
    identifierActions.uniforms = &uniforms;

    ShaderCompiler::GeneratedCode generated;
    ASSERT_EQ(compiler.Compile(SHADER_SPATIAL, kSpatial, &identifierActions,
                               "engine:test_material.gdshader", generated),
              ShaderStatus::Ok)
        << compiler.GetDiagnostic().message;
    ASSERT_TRUE(generated.code.contains("fragment"));
    EXPECT_NE(generated.code.at("fragment").find("albedo"), std::string::npos);
    EXPECT_NE(generated.uniforms.find("m_tint"), std::string::npos);
    EXPECT_GT(generated.uniformTotalSize, 0u);
    EXPECT_TRUE(uniforms.contains("tint"));
}

TEST(ShaderCompiler, ADiagnosticNamesTheFileAndLine) {
    ShaderCompiler compiler;
    compiler.Initialize({});
    ShaderCompiler::IdentifierActions identifierActions;
    ShaderCompiler::GeneratedCode generated;
    EXPECT_NE(compiler.Compile(SHADER_SPATIAL, "shader_type spatial;\n\nvoid fragment() { bad }\n",
                               &identifierActions, "engine:test_material.gdshader", generated),
              ShaderStatus::Ok);
    EXPECT_EQ(compiler.GetDiagnostic().file, "engine:test_material.gdshader");
    EXPECT_EQ(compiler.GetDiagnostic().line, 3);
    EXPECT_FALSE(compiler.GetDiagnostic().message.empty());
}

TEST(ShaderLanguage, ConvertsBooleansAndFoldedOperatorsInVectorConstructors) {
    // Godot 4.8: a vector constructor takes a boolean scalar and a folded integer expression where a float goes.
    ShaderLanguage parser;
    EXPECT_EQ(parser.Compile("shader_type spatial;\n"
                             "void fragment() { ALBEDO = vec3(true); ALBEDO = vec3(1 + 1); }\n",
                             SpatialInfo()),
              ShaderStatus::Ok)
        << parser.GetErrorText();
    // Outside a constructor a boolean stays refused.
    ShaderLanguage refused;
    EXPECT_NE(
        refused.Compile("shader_type spatial;\nvoid fragment() { ALBEDO = vec3(max(true, 1.0)); }\n", SpatialInfo()),
        ShaderStatus::Ok);
}

TEST(ShaderLanguage, NoStorageAndNoEditorClearAUniformsPropertyUsage) {
    ShaderLanguage parser;
    ASSERT_EQ(parser.Compile("shader_type spatial;\nuniform float hidden : no_storage, no_editor;\n"
                             "uniform float kept;\nvoid fragment() { ALBEDO = vec3(hidden + kept); }\n",
                             SpatialInfo()),
              ShaderStatus::Ok)
        << parser.GetErrorText();
    EXPECT_EQ(parser.GetShader()->uniforms.at("hidden").propertyUsage, ShaderLanguage::PROPERTY_USAGE_NONE);
    EXPECT_EQ(parser.GetShader()->uniforms.at("kept").propertyUsage, ShaderLanguage::PROPERTY_USAGE_DEFAULT);

    ShaderLanguage duplicated;
    EXPECT_NE(duplicated.Compile("shader_type spatial;\nuniform float twice : no_storage, no_storage;\n"
                                 "void fragment() {}\n",
                                 SpatialInfo()),
              ShaderStatus::Ok);
    EXPECT_NE(duplicated.GetErrorText().find("no_storage"), std::string::npos) << duplicated.GetErrorText();
}

TEST(ShaderLanguage, AStructCannotTakeAFunctionsName) {
    ShaderLanguage parser;
    EXPECT_NE(parser.Compile("shader_type spatial;\nvoid shared_name() {}\nstruct shared_name { float x; };\n"
                             "void fragment() {}\n",
                             SpatialInfo()),
              ShaderStatus::Ok);
}

TEST(ShaderLanguage, ComparesStructsWithoutFolding) {
    // Godot 4.8: == and != on structs validate without being evaluated as constants.
    ShaderLanguage parser;
    EXPECT_EQ(parser.Compile("shader_type spatial;\nstruct Pair { float a; float b; };\n"
                             "void fragment() { Pair p = Pair(1.0, 2.0); Pair q = Pair(1.0, 2.0);"
                             " if (p == q) { ALBEDO = vec3(1.0); } }\n",
                             SpatialInfo()),
              ShaderStatus::Ok)
        << parser.GetErrorText();
}
