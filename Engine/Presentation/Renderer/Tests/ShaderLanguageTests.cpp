// REN-2: Godot's shading language parser and its GLSL compiler in Runic types; REN-6 checkpoint 1, step 4: the
// editor's code completion (development builds).

#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderLanguage.hpp"
#include "Shaders/ShaderTypes.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <list>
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

#if RUNIC_DEVELOPMENT_BUILD
namespace {

struct Completion {
    ShaderStatus status = ShaderStatus::Ok;
    std::list<EditorLanguage::CompletionOption> options;
    std::string callHint;
};

// The cursor is the byte 0xFF in the code (Godot's U+FFFF).
Completion Complete(const std::string &code) {
    ShaderLanguage parser;
    Completion result;
    result.status = parser.Complete(code, SpatialInfo(), &result.options, result.callHint);
    return result;
}

const EditorLanguage::CompletionOption *FindOption(const Completion &completion, const std::string &name) {
    const auto found = std::ranges::find_if(
        completion.options, [&](const EditorLanguage::CompletionOption &option) { return option.display == name; });
    return found == completion.options.end() ? nullptr : &*found;
}

bool HasOption(const Completion &completion, const std::string &name, EditorLanguage::CompletionKind kind) {
    const EditorLanguage::CompletionOption *option = FindOption(completion, name);
    return option != nullptr && option->kind == kind;
}

} // namespace

TEST(ShaderLanguageCompletion, OffersTheShaderTypes) {
    const Completion completion = Complete("shader_type \xFF;\n");
    EXPECT_EQ(completion.status, ShaderStatus::Ok);
    EXPECT_TRUE(HasOption(completion, "spatial", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_TRUE(HasOption(completion, "sky", EditorLanguage::CompletionKind::PLAIN_TEXT));
}

TEST(ShaderLanguageCompletion, OffersTheRenderModesNotYetSet) {
    const Completion completion = Complete("shader_type spatial;\nrender_mode unshaded, blend_add, \xFF;\n");
    EXPECT_EQ(completion.status, ShaderStatus::Ok);
    EXPECT_TRUE(HasOption(completion, "cull_back", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_EQ(FindOption(completion, "unshaded"), nullptr);
    EXPECT_EQ(FindOption(completion, "blend_mix"), nullptr); // blend already has an option
}

TEST(ShaderLanguageCompletion, OffersTheEntryPointsNotYetWritten) {
    const Completion completion = Complete("shader_type spatial;\nvoid fragment() {}\nvoid \xFF");
    EXPECT_TRUE(HasOption(completion, "vertex", EditorLanguage::CompletionKind::FUNCTION));
    EXPECT_TRUE(HasOption(completion, "light", EditorLanguage::CompletionKind::FUNCTION));
    EXPECT_EQ(FindOption(completion, "fragment"), nullptr);
}

TEST(ShaderLanguageCompletion, OffersWhatAnIdentifierCanName) {
    const Completion completion = Complete("shader_type spatial;\n"
                                           "uniform float engine_test_value;\n"
                                           "const float ENGINE_TEST_HALF = 0.5;\n"
                                           "float engine_test_scale(float value) {\n    return value;\n}\n"
                                           "void fragment() {\n"
                                           "    float engine_test_local = 1.0;\n"
                                           "    float value = en\xFF;\n"
                                           "}\n");
    EXPECT_TRUE(HasOption(completion, "engine_test_local", EditorLanguage::CompletionKind::VARIABLE));
    EXPECT_TRUE(HasOption(completion, "engine_test_value", EditorLanguage::CompletionKind::MEMBER_VARIABLE));
    EXPECT_TRUE(HasOption(completion, "ENGINE_TEST_HALF", EditorLanguage::CompletionKind::CONSTANT));
    EXPECT_TRUE(HasOption(completion, "TIME", EditorLanguage::CompletionKind::CONSTANT)); // read-only built-in
    EXPECT_TRUE(HasOption(completion, "PI", EditorLanguage::CompletionKind::CONSTANT));
    EXPECT_TRUE(HasOption(completion, "ALBEDO", EditorLanguage::CompletionKind::MEMBER_VARIABLE));
    const EditorLanguage::CompletionOption *function = FindOption(completion, "engine_test_scale");
    ASSERT_NE(function, nullptr);
    EXPECT_EQ(function->kind, EditorLanguage::CompletionKind::FUNCTION);
    EXPECT_EQ(function->insertText, "engine_test_scale(");
    EXPECT_TRUE(HasOption(completion, "sin", EditorLanguage::CompletionKind::FUNCTION));
    // A vertex built-in is not offered in fragment().
    EXPECT_EQ(FindOption(completion, "VERTEX_ID"), nullptr);
}

TEST(ShaderLanguageCompletion, OffersAStructsMembers) {
    const Completion completion =
        Complete("shader_type spatial;\n"
                 "struct EngineTestPair {\n    float first;\n    float second;\n};\n"
                 "void fragment() {\n    EngineTestPair pair;\n    float value = pair.\xFF;\n}\n");
    EXPECT_TRUE(HasOption(completion, "first", EditorLanguage::CompletionKind::MEMBER_VARIABLE));
    EXPECT_TRUE(HasOption(completion, "second", EditorLanguage::CompletionKind::MEMBER_VARIABLE));
}

TEST(ShaderLanguageCompletion, OffersAVectorsComponents) {
    const Completion completion =
        Complete("shader_type spatial;\nvoid fragment() {\n    vec3 v = vec3(1.0);\n    ALBEDO = v.\xFF;\n}\n");
    EXPECT_EQ(completion.status, ShaderStatus::ParseError); // Godot's: the index and hint cases end the switch
    for (const char *name : {"r", "g", "b", "x", "y", "z", "s", "t", "p"}) {
        EXPECT_TRUE(HasOption(completion, name, EditorLanguage::CompletionKind::PLAIN_TEXT)) << name;
    }
    EXPECT_EQ(FindOption(completion, "w"), nullptr);
    EXPECT_EQ(FindOption(completion, "x")->themeColorName, "axis_x_color");
}

TEST(ShaderLanguageCompletion, GivesTheCallHintWithTheArgumentMarked) {
    const Completion completion = Complete("shader_type spatial;\n"
                                           "float engine_test_scale(float value, int count) {\n    return value;\n}\n"
                                           "void fragment() {\n    float a = engine_test_scale(1.0, \xFF);\n}\n");
    EXPECT_EQ(completion.status, ShaderStatus::Ok);
    EXPECT_EQ(completion.callHint, "float engine_test_scale( float value, \xFFint count\xFF )");
}

TEST(ShaderLanguageCompletion, GivesABuiltInsCallHint) {
    const Completion completion =
        Complete("shader_type spatial;\nvoid fragment() {\n    float a = mix(1.0, \xFF);\n}\n");
    EXPECT_NE(completion.callHint.find("mix("), std::string::npos) << completion.callHint;
    EXPECT_NE(completion.callHint.find("\xFF"), std::string::npos) << completion.callHint;
}

TEST(ShaderLanguageCompletion, OffersAUniformsHints) {
    const Completion color = Complete("shader_type spatial;\nuniform vec4 engine_test_color : \xFF;\n");
    EXPECT_TRUE(HasOption(color, "source_color", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_TRUE(HasOption(color, "color_conversion_disabled", EditorLanguage::CompletionKind::PLAIN_TEXT));
    const EditorLanguage::CompletionOption *instanceIndex = FindOption(color, "instance_index");
    ASSERT_NE(instanceIndex, nullptr);
    EXPECT_EQ(instanceIndex->insertText, "instance_index(0)");
    EXPECT_TRUE(HasOption(color, "no_storage", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_TRUE(HasOption(color, "no_editor", EditorLanguage::CompletionKind::PLAIN_TEXT));

    const Completion range = Complete("shader_type spatial;\nuniform float engine_test_amount : \xFF;\n");
    const EditorLanguage::CompletionOption *hintRange = FindOption(range, "hint_range");
    ASSERT_NE(hintRange, nullptr);
    EXPECT_EQ(hintRange->insertText, "hint_range(0.0, 1.0, 0.1)");

    const Completion sampler = Complete("shader_type spatial;\nuniform sampler2D engine_test_texture : \xFF;\n");
    EXPECT_TRUE(HasOption(sampler, "filter_linear_mipmap", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_TRUE(HasOption(sampler, "repeat_enable", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_TRUE(HasOption(sampler, "hint_normal", EditorLanguage::CompletionKind::PLAIN_TEXT));
}

TEST(ShaderLanguageCompletion, OffersTheKeywordsOfTheContext) {
    const Completion completion = Complete("shader_type spatial;\nvoid fragment() {\n    \xFF\n}\n");
    EXPECT_TRUE(HasOption(completion, "if", EditorLanguage::CompletionKind::KEYWORD));
    EXPECT_TRUE(HasOption(completion, "return", EditorLanguage::CompletionKind::KEYWORD));
    EXPECT_EQ(FindOption(completion, "uniform"), nullptr);
}
#endif // RUNIC_DEVELOPMENT_BUILD
