// REN-2's Done when, build time half: every built-in shader was compiled to SPIR-V by the build (a
// variant per set of defines), and its layout is reflected from that SPIR-V.

#include "BakedShader.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererBuiltInShaders.hpp"
#include "RendererTestComputeShaders.hpp"
#include "RendererTestShaders.hpp"
#include "Shaders/ShaderReflection.hpp"

#include <gtest/gtest.h>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr std::uint32_t kSpirvMagic = 0x07230203;
constexpr std::uint32_t kBlitPushConstantBytes = 96;

ShaderLayout Reflect(const BakedShader &shader, std::string_view defines = {}) {
    const std::optional<ShaderSpec> spec = shader.Spec(defines);
    EXPECT_TRUE(spec.has_value());
    auto layout = Detail::ReflectShader(spec->stages);
    EXPECT_TRUE(layout) << (layout ? "" : layout.GetError().message);
    return layout ? layout.Value() : ShaderLayout{};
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
    EXPECT_FALSE(blit.Spec("NO_SUCH_VARIANT").has_value());
    EXPECT_EQ(blit.Spec("USE_LAYER")->name, "blit[USE_LAYER]");
}

TEST(ShaderReflection, ReadsTheBuiltInBlitLayout) {
    const ShaderLayout layout = Reflect(Detail::kBlit);
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    ASSERT_EQ(layout.uniformSets[0].size(), 1u);
    EXPECT_EQ(layout.uniformSets[0][0].binding, 0u);
    EXPECT_EQ(layout.uniformSets[0][0].type, UniformType::SamplerWithTexture);
    EXPECT_EQ(layout.uniformSets[0][0].stages, ShaderStages::Fragment);
    EXPECT_EQ(layout.pushConstantBytes, kBlitPushConstantBytes);
}

TEST(ShaderReflection, ReadsTheTestShadersLayouts) {
    const ShaderLayout triangle = Reflect(kTriangle);
    ASSERT_EQ(triangle.uniformSets.size(), 1u);
    EXPECT_EQ(triangle.uniformSets[0], (std::vector<UniformBinding>{{0, UniformType::UniformBuffer,
                                                                     ShaderStages::Fragment, false, 1, std::nullopt}}));
    EXPECT_EQ(triangle.pushConstantBytes, 0u);

    const ShaderLayout scale = Reflect(kScale);
    ASSERT_EQ(scale.uniformSets.size(), 1u);
    EXPECT_EQ(
        scale.uniformSets[0],
        (std::vector<UniformBinding>{{0, UniformType::StorageBuffer, ShaderStages::Compute, false, 1, std::nullopt},
                                     {1, UniformType::StorageBuffer, ShaderStages::Compute, true, 1, std::nullopt}}));
    EXPECT_EQ(scale.pushConstantBytes, 8u);
}

TEST(ShaderReflection, RefusesWhatIsNotSpirv) {
    const std::uint32_t garbage[] = {1, 2, 3, 4, 5};
    const ShaderStageCode stage{ShaderStage::Vertex, garbage};
    EXPECT_FALSE(Detail::ReflectShader({&stage, 1}));
}

TEST(BakedShader, EveryBuiltInVariantCreatesAShader) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    for (const BakedVariant &variant : Detail::kBlit.variants) {
        const ShaderId shader = test.device->CreateShader(*Detail::kBlit.Spec(variant.defines));
        EXPECT_TRUE(shader) << variant.defines;
        EXPECT_EQ(test.device->GetShaderLayout(shader).pushConstantBytes, kBlitPushConstantBytes);
        test.device->Free(shader);
    }
    EXPECT_EQ(test.device->GetShaderLayout(ShaderId{}), ShaderLayout{});
    ExpectValidationClean(*test.device);
}
