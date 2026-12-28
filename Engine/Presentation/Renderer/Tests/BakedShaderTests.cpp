// REN-2's Done when, build time half: every built-in shader was compiled to SPIR-V by the build (a
// variant per set of defines), and its layout is reflected from that SPIR-V. REN-6 (step 3): the reflection is
// Godot's (the shader container's reflect_spirv), and the device takes the stages as shader_create_from_spirv does.

#include "BakedShader.hpp"
#include "Drivers/Vulkan/VulkanShaderContainer.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererBuiltInShaders.hpp"
#include "RendererTestComputeShaders.hpp"
#include "RendererTestShaders.hpp"

#include <gtest/gtest.h>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr std::uint32_t kSpirvMagic = 0x07230203;
constexpr std::uint32_t kBlitPushConstantBytes = 96;
constexpr std::uint32_t kTintBlockBytes = 16; // triangle.glsl's Tint: one vec4

// Godot's RenderingShaderContainer::reflect_spirv, through the Vulkan container (set_code_from_spirv).
ShaderReflection Reflect(const BakedShader &shader, std::string_view defines = {}) {
    const std::optional<BakedShaderSource> source = shader.Source(defines);
    EXPECT_TRUE(source.has_value());
    if (!source) {
        return {};
    }
    Detail::VulkanShaderContainerFormat format;
    std::unique_ptr<Detail::ShaderContainer> container = format.CreateContainer();
    EXPECT_TRUE(container->SetCodeFromSpirv(source->name, source->stages));
    return container->GetShaderReflection();
}

} // namespace

TEST(BakedShader, EveryBuiltInVariantIsSpirv) {
    const BakedShader &blit = Detail::kBlit;
    EXPECT_EQ(blit.name, "blit");
    ASSERT_EQ(blit.variants.size(), 3u);
    for (const BakedVariant &variant : blit.variants) {
        ASSERT_EQ(variant.stages.size(), 2u) << variant.defines;
        for (const BakedStage &stage : variant.stages) {
            ASSERT_FALSE(stage.spirv.empty());
            EXPECT_EQ(stage.spirv.front(), kSpirvMagic);
        }
    }
    EXPECT_NE(blit.Find(""), nullptr);
    EXPECT_NE(blit.Find("USE_LAYER"), nullptr);
    EXPECT_NE(blit.Find("USE_LAYER,APPLY_LENS_DISTORTION"), nullptr);
    EXPECT_EQ(blit.Find("APPLY_LENS_DISTORTION"), nullptr);
    EXPECT_FALSE(blit.Source("NO_SUCH_VARIANT").has_value());
    const std::optional<BakedShaderSource> layer = blit.Source("USE_LAYER");
    ASSERT_TRUE(layer.has_value());
    EXPECT_EQ(layer->name, "blit[USE_LAYER]");
    ASSERT_EQ(layer->stages.size(), 2u);
    EXPECT_EQ(layer->stages[0].shaderStage, ShaderStage::Vertex);
    EXPECT_EQ(layer->stages[1].shaderStage, ShaderStage::Fragment);
    // The words as bytes, as Godot's ShaderStageSPIRVData holds them.
    EXPECT_EQ(layer->stages[0].spirv.size(), blit.Find("USE_LAYER")->stages[0].spirv.size() * sizeof(std::uint32_t));
}

TEST(ShaderReflection, ReadsTheBuiltInBlitLayout) {
    const ShaderReflection reflection = Reflect(Detail::kBlit);
    ASSERT_EQ(reflection.uniformSets.size(), 1u);
    ASSERT_EQ(reflection.uniformSets[0].size(), 1u);
    const ShaderUniform &source = reflection.uniformSets[0][0];
    EXPECT_EQ(source.binding, 0u);
    EXPECT_EQ(source.type, UniformType::SamplerWithTexture);
    EXPECT_EQ(source.stages, ShaderStages::Fragment);
    EXPECT_EQ(source.length, 1u); // one texture, not an array
    EXPECT_EQ(reflection.pushConstantSize, kBlitPushConstantBytes);
    EXPECT_EQ(reflection.pipelineType, PipelineType::Rasterization);
    EXPECT_EQ(reflection.stagesBits, ShaderStages::Vertex | ShaderStages::Fragment);
}

TEST(ShaderReflection, ReadsTheTestShadersLayouts) {
    const ShaderReflection triangle = Reflect(kTriangle);
    ASSERT_EQ(triangle.uniformSets.size(), 1u);
    ASSERT_EQ(triangle.uniformSets[0].size(), 1u);
    const ShaderUniform &tint = triangle.uniformSets[0][0];
    EXPECT_EQ(tint.binding, 0u);
    EXPECT_EQ(tint.type, UniformType::UniformBuffer);
    EXPECT_EQ(tint.stages, ShaderStages::Fragment);
    EXPECT_FALSE(tint.writable);
    EXPECT_EQ(tint.length, kTintBlockBytes); // a buffer's length is its block's bytes
    EXPECT_EQ(triangle.pushConstantSize, 0u);
    EXPECT_EQ(triangle.vertexInputMask, 1u);    // inPosition at location 0
    EXPECT_EQ(triangle.fragmentOutputMask, 1u); // outColor at location 0

    const ShaderReflection scale = Reflect(kScale);
    ASSERT_EQ(scale.uniformSets.size(), 1u);
    ASSERT_EQ(scale.uniformSets[0].size(), 2u);
    EXPECT_EQ(scale.uniformSets[0][0].binding, 0u);
    EXPECT_EQ(scale.uniformSets[0][0].type, UniformType::StorageBuffer);
    EXPECT_EQ(scale.uniformSets[0][0].stages, ShaderStages::Compute);
    EXPECT_FALSE(scale.uniformSets[0][0].writable); // readonly
    EXPECT_EQ(scale.uniformSets[0][1].binding, 1u);
    EXPECT_EQ(scale.uniformSets[0][1].type, UniformType::StorageBuffer);
    EXPECT_TRUE(scale.uniformSets[0][1].writable); // writeonly
    EXPECT_EQ(scale.pushConstantSize, 8u);
    EXPECT_EQ(scale.pipelineType, PipelineType::Compute);
    EXPECT_EQ(scale.computeLocalSize[0], 64u);
    EXPECT_EQ(scale.computeLocalSize[1], 1u);
    EXPECT_EQ(scale.computeLocalSize[2], 1u);
}

TEST(ShaderReflection, RefusesWhatIsNotSpirv) {
    const std::uint32_t garbage[] = {1, 2, 3, 4, 5};
    ShaderStageSpirvData stage;
    stage.shaderStage = ShaderStage::Vertex;
    const auto *bytes = reinterpret_cast<const std::uint8_t *>(garbage);
    stage.spirv.assign(bytes, bytes + sizeof(garbage));
    Detail::VulkanShaderContainerFormat format;
    std::unique_ptr<Detail::ShaderContainer> container = format.CreateContainer();
    EXPECT_FALSE(container->SetCodeFromSpirv("engine:test_garbage", SpanOfOne(stage)));
}

TEST(BakedShader, EveryBuiltInVariantCreatesAShader) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    for (const BakedVariant &variant : Detail::kBlit.variants) {
        const std::optional<BakedShaderSource> source = Detail::kBlit.Source(variant.defines);
        ASSERT_TRUE(source.has_value()) << variant.defines;
        const ShaderId shader = test.device->ShaderCreateFromSpirv(source->stages, source->name);
        EXPECT_TRUE(shader) << variant.defines;
        EXPECT_EQ(test.device->ShaderGetVertexInputAttributeMask(shader), 0u); // the quad comes from its indices

        // shader_compile_binary_from_spirv: the container's bytes read back give the same layout.
        const std::vector<std::uint8_t> binary =
            test.device->ShaderCompileBinaryFromSpirv(source->stages, source->name);
        ASSERT_FALSE(binary.empty()) << variant.defines;
        Detail::VulkanShaderContainerFormat format;
        std::unique_ptr<Detail::ShaderContainer> container = format.CreateContainer();
        ASSERT_TRUE(container->FromBytes(binary));
        EXPECT_EQ(container->GetShaderReflection().pushConstantSize, kBlitPushConstantBytes);
        ShaderId fromBytes = test.device->ShaderCreateFromBytecode(binary);
        EXPECT_TRUE(fromBytes) << variant.defines;
        FreeRidIfValid(*test.device, fromBytes);
        test.device->FreeRid(shader);
    }
    ExpectValidationClean(*test.device);
}
