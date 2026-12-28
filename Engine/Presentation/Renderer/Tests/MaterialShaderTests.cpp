// REN-2's Done when, run time half: a material shader in Godot's shading language compiles at run
// time through a template and draws (pixels read back on a GPU); a broken one reports its line.

#include "Drivers/Vulkan/VulkanShaderContainer.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "Shaders/MaterialShader.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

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

const ShaderTemplate &TestTemplate() {
    static const ShaderTemplate kTemplate = [] {
        ShaderTemplate shaderTemplate;
        ShaderDiagnostic diagnostic;
        const std::optional<ShaderSource> source = ReadFile(kTemplateDir / "spatial_template.glsl");
        EXPECT_TRUE(source.has_value());
        EXPECT_EQ(ShaderTemplate::Parse(*source, TemplateLoader(), shaderTemplate, diagnostic),
                  ShaderStatus::Ok)
            << diagnostic.message;
        return shaderTemplate;
    }();
    return kTemplate;
}

MaterialShaderSpec SpatialMaterial(std::string code,
                                   std::map<std::string, std::string> includes = {}) {
    MaterialShaderSpec spec;
    spec.mode = SHADER_SPATIAL;
    spec.source = {"engine:test_material.gdshader", std::move(code)};
    spec.includes = MemoryLoader(std::move(includes));
    spec.shaderTemplate = &TestTemplate();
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

} // namespace

TEST(MaterialShader, CompilesToSpirv) {
    MaterialShaderResult result;
    ASSERT_EQ(CompileMaterialShader(SpatialMaterial(kRedMaterial), result), ShaderStatus::Ok)
        << result.diagnostic.file << ":" << result.diagnostic.line << ": "
        << result.diagnostic.message;
    ASSERT_EQ(result.stages.size(), 2u);
    EXPECT_EQ(result.stages[0], ShaderStage::Vertex);
    EXPECT_EQ(result.stages[1], ShaderStage::Fragment);
    EXPECT_FALSE(result.spirv[0].empty());
    EXPECT_FALSE(result.spirv[1].empty());
    EXPECT_TRUE(result.diagnostic.message.empty());
}

TEST(MaterialShader, ABrokenShaderReportsItsLine) {
    MaterialShaderResult result;
    EXPECT_NE(CompileMaterialShader(SpatialMaterial("shader_type spatial;\n\nvoid fragment() {\n"
                                                    "    ALBEDO = vec3(1.0, 0.0);\n}\n"),
                                    result),
              ShaderStatus::Ok);
    EXPECT_EQ(result.diagnostic.file, "engine:test_material.gdshader");
    EXPECT_EQ(result.diagnostic.line, 4);
    EXPECT_FALSE(result.diagnostic.message.empty());
    EXPECT_TRUE(result.spirv.empty());
}

TEST(MaterialShader, AnErrorInAnIncludeNamesTheIncludedFile) {
    MaterialShaderResult result;
    EXPECT_NE(
        CompileMaterialShader(
            SpatialMaterial("shader_type spatial;\n#include \"engine:test_inc.gdshaderinc\"\n"
                            "void fragment() { ALBEDO = helper(); }\n",
                            {{"engine:test_inc.gdshaderinc",
                              "vec3 helper() {\n    return vec3(1.0) + undefined_value;\n}\n"}}),
            result),
        ShaderStatus::Ok);
    EXPECT_EQ(result.diagnostic.file, "engine:test_inc.gdshaderinc");
    EXPECT_EQ(result.diagnostic.line, 2);
}

TEST(MaterialShader, AModeThatDoesNotMatchTheCodeFails) {
    MaterialShaderSpec spec = SpatialMaterial("shader_type canvas_item;\nvoid fragment() {}\n");
    MaterialShaderResult result;
    EXPECT_NE(CompileMaterialShader(spec, result), ShaderStatus::Ok);
    EXPECT_EQ(result.diagnostic.line, 1);
}

TEST(MaterialShader, DrawsWithItsUniforms) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    MaterialShaderResult result;
    ASSERT_EQ(CompileMaterialShader(SpatialMaterial(R"(shader_type spatial;
uniform vec4 tint = vec4(0.0, 1.0, 0.0, 1.0);
void fragment() {
    ALBEDO = tint.rgb;
}
)"),
                                    result),
              ShaderStatus::Ok)
        << result.diagnostic.message;
    ASSERT_EQ(result.uniformTotalSize, 16u);

    // The layout Godot's reflection reads (the device's shader container).
    Runic::Renderer::Detail::VulkanShaderContainerFormat containerFormat;
    std::unique_ptr<Runic::Renderer::Detail::ShaderContainer> container = containerFormat.CreateContainer();
    ASSERT_TRUE(container->SetCodeFromSpirv("engine:test_material", result.SpirvStages()));
    const ShaderReflection layout = container->GetShaderReflection();
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    ASSERT_EQ(layout.uniformSets[0].size(), 1u);
    EXPECT_EQ(layout.uniformSets[0][0].type, UniformType::UniformBuffer);
    EXPECT_TRUE(HasAll(layout.uniformSets[0][0].stages, ShaderStages::Fragment));
    EXPECT_EQ(layout.vertexInputMask, 0u); // the template makes its triangle from the vertex index

    ShaderId shader = device.ShaderCreateFromSpirv(result.SpirvStages(), "engine:test_material");
    ASSERT_TRUE(shader);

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
    FreeRidIfValid(device, shader);
    ExpectValidationClean(device);
}
