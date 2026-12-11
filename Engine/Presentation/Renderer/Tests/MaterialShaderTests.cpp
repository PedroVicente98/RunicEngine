// REN-2's Done when, run time half: a material shader in Godot's shading language compiles at run
// time through a template and draws (pixels read back on a GPU); a broken one reports its line.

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

    const ShaderId shader = device.CreateShader(result.Spec("engine:test_material"));
    ASSERT_TRUE(shader);
    const ShaderLayout layout = device.GetShaderLayout(shader);
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    ASSERT_EQ(layout.uniformSets[0].size(), 1u);
    EXPECT_EQ(layout.uniformSets[0][0].type, UniformType::UniformBuffer);
    EXPECT_TRUE(HasAll(layout.uniformSets[0][0].stages, ShaderStages::Fragment));

    constexpr Extent kSize{8, 8};
    const TextureId target = device.CreateTexture(
        {DataFormat::R8G8B8A8Unorm, kSize,
         TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom, "engine:test_material_target"});
    const FramebufferId framebuffer =
        device.CreateFramebuffer({{target}, "engine:test_material_fb"});
    RenderPipelineSpec pipelineSpec;
    pipelineSpec.shader = shader;
    pipelineSpec.framebufferFormat = device.GetFramebufferFormat(framebuffer);
    pipelineSpec.name = "engine:test_material";
    const RenderPipelineId pipeline = device.CreateRenderPipeline(pipelineSpec);
    ASSERT_TRUE(pipeline);

    const Runic::Math::Vec4 tint{0.0f, 0.0f, 1.0f, 1.0f}; // the uniform's value: blue
    const BufferId uniforms = device.CreateBuffer(
        {sizeof(tint), BufferUsage::Uniform, "engine:test_material_uniforms", Bytes(tint)});
    const Uniform uniform{0, UniformType::UniformBuffer, uniforms, {}};
    const UniformSetId set = device.CreateUniformSet({&uniform, 1}, shader, 0);
    ASSERT_TRUE(set);

    const ClearColor black{0.0f, 0.0f, 0.0f, 1.0f};
    const DrawListId list = device.DrawListBegin(framebuffer, AttachmentLoad::Clear, {&black, 1});
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListDraw(list, 3);
    device.DrawListEnd();

    const std::vector<std::byte> pixels = device.GetTextureData(target);
    ASSERT_EQ(pixels.size(), static_cast<std::size_t>(kSize.width) * kSize.height * 4);
    std::uint8_t center[4];
    std::memcpy(center, pixels.data() + ((kSize.height / 2) * kSize.width + kSize.width / 2) * 4,
                4);
    EXPECT_EQ(center[0], 0);
    EXPECT_EQ(center[1], 0);
    EXPECT_EQ(center[2], 255);
    EXPECT_EQ(center[3], 255);
    ExpectValidationClean(device);
}
