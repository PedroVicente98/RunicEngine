// REN-2's Done when, run time half, on REN-6's ShaderRD: a material shader in Godot's shading language translates at
// run time, goes into a template as ShaderRD's version code and draws (pixels read back on a GPU); a broken one reports
// its line.

#include "Drivers/Vulkan/VulkanShaderContainer.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "Shaders/GlslCompiler.hpp"
#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderPreprocessor.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Shaders/ShaderStrings.hpp"
#include "Shaders/ShaderTemplate.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

const std::filesystem::path kTemplateDir =
    std::filesystem::path(RUNIC_RENDERER_TEST_SHADERS_DIR) / "Material";

std::optional<ShaderSource> ReadFile(const std::filesystem::path &path) {
    std::ifstream file(path);
    if (!file) {
        return std::nullopt;
    }
    std::stringstream text;
    text << file.rdbuf();
    return ShaderSource{path.filename().string(), text.str()};
}

// Template includes resolve beside the template; material includes from memory.
ShaderIncludeLoader TemplateLoader() {
    return [](std::string_view path, std::string_view) { return ReadFile(kTemplateDir / path); };
}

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

// glsl_builders.py's part of the test template, made once.
const RdShaderCode &TestTemplateCode() {
    static const RdShaderCode kCode = [] {
        RdShaderCode code;
        ShaderDiagnostic diagnostic;
        const std::optional<ShaderSource> source = ReadFile(kTemplateDir / "spatial_template.glsl");
        EXPECT_TRUE(source.has_value());
        EXPECT_EQ(BuildRdShaderCode(*source, TemplateLoader(), code, diagnostic), ShaderStatus::Ok)
            << diagnostic.message;
        return code;
    }();
    return kCode;
}

// A spatial material for the test template: its file, its includes and the template's identifier actions.
struct MaterialShaderSpec {
    ShaderSource source;
    ShaderIncludeLoader includes;
    ShaderCompiler::DefaultIdentifierActions actions;
};

// A material's code translated, before any template: the GLSL pieces, its uniforms by name; on failure the diagnostic.
struct MaterialShaderTranslation {
    ShaderCompiler::GeneratedCode code;
    std::unordered_map<std::string, Detail::ShaderLanguage::ShaderNode::Uniform> uniforms;
    ShaderDiagnostic diagnostic;
};

MaterialShaderSpec SpatialMaterial(std::string code,
                                   std::map<std::string, std::string> includes = {}) {
    MaterialShaderSpec spec;
    spec.source = {"engine:test_material.gdshader", std::move(code)};
    spec.includes = MemoryLoader(std::move(includes));
    spec.actions.renames["ALBEDO"] = "albedo";
    spec.actions.renames["ALPHA"] = "alpha";
    spec.actions.renames["VERTEX"] = "vertex";
    spec.actions.baseUniformString = "material.";
    return spec;
}

constexpr const char *kRedMaterial = R"(shader_type spatial;

void fragment() {
    ALBEDO = vec3(1.0, 0.0, 0.0);
}
)";

// What a spatial material goes through in the material storage, with the test template's actions: Godot's Shader
// resource preprocesses the code (when the preprocessor fails, the code goes on as written, D85), then the scene
// shader's ShaderData::set_code compiles it with its entry points and keeps its uniforms.
ShaderStatus Translate(const MaterialShaderSpec &spec, MaterialShaderTranslation &translation) {
    translation = MaterialShaderTranslation{};
    ShaderPreprocessor preprocessor(spec.includes);
    std::string code = spec.source.code;
    preprocessor.Preprocess(spec.source.code, spec.source.path, code);
    ShaderCompiler compiler;
    compiler.Initialize(spec.actions);
    ShaderCompiler::IdentifierActions actions;
    actions.entryPointStages["vertex"] = ShaderCompiler::STAGE_VERTEX;
    actions.entryPointStages["fragment"] = ShaderCompiler::STAGE_FRAGMENT;
    actions.entryPointStages["light"] = ShaderCompiler::STAGE_FRAGMENT;
    actions.uniforms = &translation.uniforms;
    const ShaderStatus status = compiler.Compile(SHADER_SPATIAL, code, &actions, spec.source.path, translation.code);
    if (status != ShaderStatus::Ok) {
        translation.diagnostic = compiler.GetDiagnostic();
    }
    return status;
}

// What ShaderRD's version_set_code keeps of a translation.
VersionCode VersionCodeOf(const ShaderCompiler::GeneratedCode &code) {
    VersionCode version;
    version.uniforms = code.uniforms;
    version.vertexGlobals = code.stageGlobals[ShaderCompiler::STAGE_VERTEX];
    version.fragmentGlobals = code.stageGlobals[ShaderCompiler::STAGE_FRAGMENT];
    for (const auto &[name, text] : code.code) {
        version.codeSections[ToUpper(name)] = text;
    }
    version.customDefines = code.defines;
    return version;
}

// The test template's ShaderRD, with one variant and no general defines.
class TestShaderRd : public GeneratedShaderRd {
  public:
    explicit TestShaderRd(RenderDevice &device) : GeneratedShaderRd(device, TestTemplateCode()) {
        Initialize(std::vector<std::string>{std::string()});
    }
};

} // namespace

TEST(MaterialShader, CompilesToSpirv) {
    MaterialShaderTranslation translation;
    ASSERT_EQ(Translate(SpatialMaterial(kRedMaterial), translation), ShaderStatus::Ok)
        << translation.diagnostic.file << ":" << translation.diagnostic.line << ": " << translation.diagnostic.message;
    EXPECT_TRUE(translation.diagnostic.message.empty());

    // The device-free half of ShaderRD: the template's stages with the translation in their markers.
    const RdShaderCode &rdCode = TestTemplateCode();
    ShaderTemplate shaderTemplate;
    shaderTemplate.AddStage(*rdCode.stages[STAGE_TYPE_VERTEX], STAGE_TYPE_VERTEX);
    shaderTemplate.AddStage(*rdCode.stages[STAGE_TYPE_FRAGMENT], STAGE_TYPE_FRAGMENT);
    const std::vector<std::string> sources = shaderTemplate.BuildStageSources(
        PipelineType::Rasterization, {{}, {}, kRenderingDriverVulkan}, VersionCodeOf(translation.code));
    EXPECT_NE(sources[static_cast<std::size_t>(ShaderStage::Fragment)].find("albedo=vec3(1.0,0.0,0.0);"),
              std::string::npos)
        << sources[static_cast<std::size_t>(ShaderStage::Fragment)];
    for (const ShaderStage stage : {ShaderStage::Vertex, ShaderStage::Fragment}) {
        const SpirvResult result = CompileGlsl(stage, sources[static_cast<std::size_t>(stage)], rdCode.sourceNames);
        EXPECT_TRUE(result.Succeeded());
        EXPECT_FALSE(result.spirv.empty());
    }
}

TEST(MaterialShader, ABrokenShaderReportsItsLine) {
    MaterialShaderTranslation translation;
    EXPECT_NE(Translate(SpatialMaterial("shader_type spatial;\n\nvoid fragment() {\n"
                                        "    ALBEDO = vec3(1.0, 0.0);\n}\n"),
                        translation),
              ShaderStatus::Ok);
    EXPECT_EQ(translation.diagnostic.file, "engine:test_material.gdshader");
    EXPECT_EQ(translation.diagnostic.line, 4);
    EXPECT_FALSE(translation.diagnostic.message.empty());
}

TEST(MaterialShader, AnErrorInAnIncludeNamesTheIncludedFile) {
    MaterialShaderTranslation translation;
    EXPECT_NE(Translate(SpatialMaterial("shader_type spatial;\n#include \"engine:test_inc.gdshaderinc\"\n"
                                        "void fragment() { ALBEDO = helper(); }\n",
                                        {{"engine:test_inc.gdshaderinc",
                                          "vec3 helper() {\n    return vec3(1.0) + undefined_value;\n}\n"}}),
                        translation),
              ShaderStatus::Ok);
    EXPECT_EQ(translation.diagnostic.file, "engine:test_inc.gdshaderinc");
    EXPECT_EQ(translation.diagnostic.line, 2);
}

// Godot's Shader::set_code: when the preprocessor fails, the code goes on as written and the shading language reports
// the error, at the first directive (D85).
TEST(MaterialShader, APreprocessorErrorIsReportedAtTheDirective) {
    MaterialShaderTranslation translation;
    EXPECT_NE(Translate(SpatialMaterial("shader_type spatial;\n#include \"engine:test_missing.gdshaderinc\"\n"
                                        "void fragment() {}\n"),
                        translation),
              ShaderStatus::Ok);
    EXPECT_EQ(translation.diagnostic.file, "engine:test_material.gdshader");
    EXPECT_EQ(translation.diagnostic.line, 2);
    EXPECT_NE(translation.diagnostic.message.find("'#'"), std::string::npos) << translation.diagnostic.message;
}

TEST(MaterialShader, DrawsWithItsUniforms) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    MaterialShaderTranslation translation;
    ASSERT_EQ(Translate(SpatialMaterial(R"(shader_type spatial;
uniform vec4 tint = vec4(0.0, 1.0, 0.0, 1.0);
void fragment() {
    ALBEDO = tint.rgb;
}
)"),
                        translation),
              ShaderStatus::Ok)
        << translation.diagnostic.message;
    ASSERT_EQ(translation.code.uniformTotalSize, 16u);

    // ShaderRD's version of the template with the material's code: version_get_shader compiles its variant.
    TestShaderRd shaderRd(device);
    const Runic::Core::Rid version = shaderRd.VersionCreate();
    ASSERT_TRUE(version.IsValid());
    shaderRd.VersionSetCode(version, translation.code.code, translation.code.uniforms,
                            translation.code.stageGlobals[ShaderCompiler::STAGE_VERTEX],
                            translation.code.stageGlobals[ShaderCompiler::STAGE_FRAGMENT], translation.code.defines);
    const ShaderId shader = shaderRd.VersionGetShader(version, 0);
    ASSERT_TRUE(shader);
    EXPECT_TRUE(shaderRd.VersionIsValid(version));

    // The layout Godot's reflection reads (the device's shader container), from the stages ShaderRD compiles.
    const std::vector<ShaderStageSpirvData> stages =
        ShaderRd::CompileStages(device, shaderRd.VersionBuildVariantStageSources(version, 0), {});
    ASSERT_EQ(stages.size(), 2u);
    VulkanShaderContainerFormat containerFormat;
    std::unique_ptr<ShaderContainer> container = containerFormat.CreateContainer();
    ASSERT_TRUE(container->SetCodeFromSpirv("engine:test_material", stages));
    const ShaderReflection layout = container->GetShaderReflection();
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    ASSERT_EQ(layout.uniformSets[0].size(), 1u);
    EXPECT_EQ(layout.uniformSets[0][0].type, UniformType::UniformBuffer);
    EXPECT_TRUE(HasAll(layout.uniformSets[0][0].stages, ShaderStages::Fragment));
    EXPECT_EQ(layout.vertexInputMask, 0u); // the template makes its triangle from the vertex index

    constexpr std::uint32_t kSize = 8;
    TextureFormat targetFormat;
    targetFormat.format = DataFormat::R8G8B8A8Unorm;
    targetFormat.width = kSize;
    targetFormat.height = kSize;
    targetFormat.usageBits = TextureUsageBits(TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom);
    TextureId target = device.TextureCreate(targetFormat, TextureView());
    ASSERT_TRUE(target);
    FramebufferId framebuffer = device.FramebufferCreate({target});
    ASSERT_TRUE(framebuffer);
    const RenderPipelineId pipeline = device.RenderPipelineCreate(
        shader, device.FramebufferGetFormat(framebuffer), kInvalidId, PrimitiveTopology::Triangles,
        PipelineRasterizationState(), PipelineMultisampleState(), PipelineDepthStencilState(),
        PipelineColorBlendState::CreateDisabled());
    ASSERT_TRUE(pipeline);

    const Runic::Math::Vec4 tint{0.0f, 0.0f, 1.0f, 1.0f}; // the uniform's value: blue
    BufferId uniforms = device.UniformBufferCreate(sizeof(tint), Bytes(tint));
    ASSERT_TRUE(uniforms);
    Uniform uniform;
    uniform.binding = 0;
    uniform.uniformType = UniformType::UniformBuffer;
    uniform.AppendId(uniforms);
    const UniformSetId set = device.UniformSetCreate(SpanOfOne(uniform), shader, 0);
    ASSERT_TRUE(set);

    const ClearColor black{0.0f, 0.0f, 0.0f, 1.0f};
    const DrawListId list = device.DrawListBegin(framebuffer, DrawFlags::ClearColorAll, SpanOfOne(black));
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListDraw(list, kNoIndices, kSingleInstance, 3);
    device.DrawListEnd();

    const std::vector<std::uint8_t> pixels = device.TextureGetData(target, 0); // flushes and waits
    ASSERT_EQ(pixels.size(), static_cast<std::size_t>(kSize) * kSize * 4);
    std::uint8_t center[4];
    std::memcpy(center, pixels.data() + ((kSize / 2) * kSize + kSize / 2) * 4, 4);
    EXPECT_EQ(center[0], 0);
    EXPECT_EQ(center[1], 0);
    EXPECT_EQ(center[2], 255);
    EXPECT_EQ(center[3], 255);
    // Dependents first: the set and the pipeline go with their uniforms' buffer and their shader anyway.
    FreeRidIfValid(device, uniforms);
    FreeRidIfValid(device, framebuffer);
    FreeRidIfValid(device, target);
    EXPECT_TRUE(shaderRd.VersionFree(version)); // the version's shaders, and the pipeline with them
    ExpectValidationClean(device);
}
