// REN-6 checkpoint 1, step 1: rendering_device_commons ported one to one. The expected values are
// Godot 4.8's own (servers/rendering/rendering_device_commons.cpp and drivers/vulkan's RD_TO_VK_FORMAT),
// read from its source: the tables are data, so the reference is Godot's table itself.

#include "RenderDeviceTypes.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <set>
#include <string>

using namespace Runic::Renderer;

TEST(DeviceCommons, EveryGodotFormatHasItsNameInOrder) {
    EXPECT_EQ(kDataFormatCount, 232u);
    EXPECT_STREQ(FormatName(DataFormat::R4G4UnormPack8), "R4G4_Unorm_Pack8");
    EXPECT_STREQ(FormatName(DataFormat::R8G8B8A8Unorm), "R8G8B8A8_Unorm");
    EXPECT_STREQ(FormatName(DataFormat::Bc7SrgbBlock), "Bc7_Srgb_Block");
    EXPECT_STREQ(FormatName(DataFormat::Astc12x12SfloatBlock), "Astc_12X12_Sfloat_Block");
    EXPECT_STREQ(FormatName(DataFormat::Undefined), "Undefined");
    // Godot's indices: R8G8B8A8_UNORM is 36, D32_SFLOAT 125, BC1_RGB_UNORM 130.
    EXPECT_EQ(static_cast<int>(DataFormat::R8G8B8A8Unorm), 36);
    EXPECT_EQ(static_cast<int>(DataFormat::D32Sfloat), 125);
    EXPECT_EQ(static_cast<int>(DataFormat::Bc1RgbUnormBlock), 130);
    std::set<std::string> names;
    for (std::size_t i = 0; i < kDataFormatCount; i++) {
        names.insert(FormatName(static_cast<DataFormat>(i)));
    }
    EXPECT_EQ(names.size(), kDataFormatCount);
}

TEST(DeviceCommons, PixelSizesAreGodots) {
    EXPECT_EQ(FormatPixelSize(DataFormat::R4G4UnormPack8), 1u);
    EXPECT_EQ(FormatPixelSize(DataFormat::R5G6B5UnormPack16), 2u);
    EXPECT_EQ(FormatPixelSize(DataFormat::R8G8B8A8Unorm), 4u);
    EXPECT_EQ(FormatPixelSize(DataFormat::R8G8B8Srgb), 3u);
    EXPECT_EQ(FormatPixelSize(DataFormat::R16G16B16Sfloat), 6u);
    EXPECT_EQ(FormatPixelSize(DataFormat::R32G32B32A32Sfloat), 16u);
    EXPECT_EQ(FormatPixelSize(DataFormat::R64G64B64A64Sfloat), 32u);
    EXPECT_EQ(FormatPixelSize(DataFormat::D32SfloatS8Uint), 5u); // Godot's "// ?"
    EXPECT_EQ(FormatPixelSize(DataFormat::Bc1RgbUnormBlock), 1u);
    EXPECT_EQ(FormatPixelSize(DataFormat::G16B16G16R16422Unorm), 8u);
    EXPECT_EQ(FormatPixelSize(DataFormat::Undefined), 1u); // Godot's "Format not handled" fallback
}

TEST(DeviceCommons, BlocksAreGodots) {
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    FormatBlockDimensions(DataFormat::Bc1RgbaUnormBlock, w, h);
    EXPECT_EQ(w, 4u);
    EXPECT_EQ(h, 4u);
    FormatBlockDimensions(DataFormat::Astc6x6UnormBlock, w, h);
    EXPECT_EQ(w, 6u);
    FormatBlockDimensions(DataFormat::Astc8x8SrgbBlock, w, h);
    EXPECT_EQ(w, 8u);
    FormatBlockDimensions(DataFormat::Astc10x5UnormBlock, w, h); // Godot: unsupported, 4 x 4
    EXPECT_EQ(w, 4u);
    EXPECT_EQ(h, 4u);
    FormatBlockDimensions(DataFormat::R8G8B8A8Unorm, w, h);
    EXPECT_EQ(w, 1u);
    EXPECT_EQ(h, 1u);
    EXPECT_EQ(FormatBlockByteSize(DataFormat::Bc1RgbUnormBlock), 8u);
    EXPECT_EQ(FormatBlockByteSize(DataFormat::Bc7UnormBlock), 16u);
    EXPECT_EQ(FormatBlockByteSize(DataFormat::R8Unorm), 1u);
    EXPECT_EQ(FormatPixelsShifted(DataFormat::Bc1RgbUnormBlock, 16), 8u);
    EXPECT_EQ(FormatPixelsShifted(DataFormat::Astc6x6UnormBlock, 36), 16u);
    EXPECT_EQ(FormatPixelsShifted(DataFormat::Astc8x8UnormBlock, 64), 16u);
    EXPECT_EQ(FormatPixelsShifted(DataFormat::Bc3UnormBlock, 16), 16u);
}

TEST(DeviceCommons, RequiredSizesAndMipmapsAreGodots) {
    // RGBA8 4 x 4 with 3 mipmaps: 64 + 16 + 4.
    EXPECT_EQ(ImageFormatRequiredSize(DataFormat::R8G8B8A8Unorm, 4, 4, 1, 3), 84u);
    // BC1 256 x 256 with 9 mipmaps: the blocks stop shrinking at 4 x 4 (8 bytes each from there).
    std::uint32_t bw = 0;
    std::uint32_t bh = 0;
    std::uint32_t d = 0;
    EXPECT_EQ(ImageFormatRequiredSize(DataFormat::Bc1RgbUnormBlock, 256, 256, 1, 9, &bw, &bh, &d), 43704u);
    EXPECT_EQ(bw, 4u);
    EXPECT_EQ(bh, 4u);
    EXPECT_EQ(d, 1u);
    // A 3D texture halves its depth per mipmap: 8^3 * 4, 4^3 * 4, 2^3 * 4, 1 * 4.
    EXPECT_EQ(ImageFormatRequiredSize(DataFormat::R8G8B8A8Unorm, 8, 8, 8, 4), 2048u + 256u + 32u + 4u);
    EXPECT_EQ(ImageFormatRequiredSize(DataFormat::R8G8B8A8Unorm, 4, 4, 1, 0), 0u);
    EXPECT_EQ(ImageRequiredMipmaps(1, 1, 1), 1u);
    EXPECT_EQ(ImageRequiredMipmaps(256, 64, 1), 9u);
    EXPECT_EQ(ImageRequiredMipmaps(3, 5, 17), 5u);
}

TEST(DeviceCommons, DepthStencilPlanesAndVertexSizesAreGodots) {
    EXPECT_TRUE(FormatHasDepth(DataFormat::D16Unorm));
    EXPECT_TRUE(FormatHasDepth(DataFormat::X8D24UnormPack32));
    EXPECT_TRUE(FormatHasDepth(DataFormat::D24UnormS8Uint));
    EXPECT_FALSE(FormatHasDepth(DataFormat::S8Uint));
    EXPECT_FALSE(FormatHasDepth(DataFormat::B8G8R8A8Unorm));
    EXPECT_TRUE(FormatHasStencil(DataFormat::S8Uint));
    EXPECT_TRUE(FormatHasStencil(DataFormat::D32SfloatS8Uint));
    EXPECT_FALSE(FormatHasStencil(DataFormat::D32Sfloat));
    EXPECT_EQ(FormatPlaneCount(DataFormat::D24UnormS8Uint), 2u);
    EXPECT_EQ(FormatPlaneCount(DataFormat::D32Sfloat), 1u);
    EXPECT_LE(FormatPlaneCount(DataFormat::D16UnormS8Uint), kMaxImageFormatPlanes);
    EXPECT_EQ(FormatVertexSize(DataFormat::R8G8B8A8Unorm), 4u);
    EXPECT_EQ(FormatVertexSize(DataFormat::R16G16Sfloat), 4u);
    EXPECT_EQ(FormatVertexSize(DataFormat::R32G32B32Sfloat), 12u);
    EXPECT_EQ(FormatVertexSize(DataFormat::R64G64B64Sfloat), 24u);
    EXPECT_EQ(FormatVertexSize(DataFormat::D32Sfloat), 0u);
    EXPECT_EQ(FormatVertexSize(DataFormat::Bc1RgbUnormBlock), 0u);
}

TEST(DeviceCommons, TablesAndStatesAreGodots) {
    EXPECT_STREQ(TextureTypeName(TextureType::Texture1DArray), "1DArray");
    EXPECT_STREQ(TextureTypeName(TextureType::TextureCubeArray), "CubeArray");
    EXPECT_STREQ(ShaderStageName(ShaderStage::TesselationEvaluation), "TesselationEvaluation");
    EXPECT_EQ(TextureSamplesCount(TextureSamples::Samples64), 64u);
    EXPECT_EQ(SamplerBorderColorValue(SamplerBorderColor::IntOpaqueWhite), Runic::Math::Vec4(1.0f));
    EXPECT_EQ(SamplerBorderColorValue(SamplerBorderColor::FloatOpaqueBlack), Runic::Math::Vec4(0, 0, 0, 1));
    EXPECT_EQ(static_cast<std::uint32_t>(StageBit(ShaderStage::Compute)), 1u << 4);
    EXPECT_EQ(static_cast<std::uint32_t>(TextureUsage::DepthResolveAttachment), 1u << 12);
    EXPECT_EQ(static_cast<int>(Limit::MaxShaderVaryings), 48);

    const PipelineColorBlendState disabled = PipelineColorBlendState::CreateDisabled(2);
    ASSERT_EQ(disabled.attachments.size(), 2u);
    EXPECT_FALSE(disabled.attachments[0].enableBlend);
    EXPECT_EQ(disabled.blendConstant, Runic::Math::Vec4(0, 0, 0, 1));
    const PipelineColorBlendState blend = PipelineColorBlendState::CreateBlend();
    ASSERT_EQ(blend.attachments.size(), 1u);
    EXPECT_TRUE(blend.attachments[0].enableBlend);
    EXPECT_EQ(blend.attachments[0].srcColorBlendFactor, BlendFactor::SrcAlpha);
    EXPECT_EQ(blend.attachments[0].dstAlphaBlendFactor, BlendFactor::OneMinusSrcAlpha);
    EXPECT_EQ(blend.attachments[0].colorBlendOp, BlendOp::Add);

    const PipelineDepthStencilState depth;
    EXPECT_EQ(depth.depthCompareOperator, CompareOp::Always);
    EXPECT_EQ(depth.frontOp.fail, StencilOp::Zero);
    const SamplerState sampler;
    EXPECT_EQ(sampler.borderColor, SamplerBorderColor::FloatOpaqueBlack);
    EXPECT_FALSE(sampler.unnormalizedUvw);
}
