/**************************************************************************/
/*  tone_mapper.cpp                                                       */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/effects/tone_mapper.cpp; rewritten in Runic types.

// Godot's RendererRD::ToneMapper: the constructor's variants and pipelines, and tonemapper. Contract: ToneMapper.hpp.

#include "Effects/ToneMapper.hpp"

#include "Device/ErrorChecks.hpp"
#include "RendererTonemapShaders.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"

#include <cstring>
#include <optional>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "tone mapper";

// Each variant's defines, as the bake compiled them (Godot's tonemap_modes): the multiview ones, which XR alone
// enables, are not baked.
constexpr std::string_view kTonemapModes[] = {
    "",
    "USE_GLOW_FILTER_BICUBIC",
    "USE_1D_LUT",
    "USE_GLOW_FILTER_BICUBIC,USE_1D_LUT",
};
constexpr int kFirstMultiviewMode = 4;
// is_xr_enabled is kXrEnabled (ShaderCommon.hpp): XR is excluded (the parity table's XR row), so the multiview variants
// are disabled.

// The variant a multiview draw adds to its mode, and the 1D LUT's.
constexpr int kMultiviewModeOffset = 4;
constexpr int k1dLutModeOffset = 2;

constexpr std::uint32_t kNoFlags = 0;
// A tonemap draws a triangle covering the screen from three procedural vertices.
constexpr std::uint32_t kTonemapVertexCount = 3;
constexpr std::uint32_t kSourceColorSet = 0;
constexpr std::uint32_t kExposureSet = 1;
constexpr std::uint32_t kGlowSet = 2;
constexpr std::uint32_t kColorCorrectionSet = 3;
constexpr std::uint32_t kFirstBinding = 0;
constexpr std::uint32_t kSecondBinding = 1;
// The pipeline's vertex format: none (procedural vertices); not wireframe.
constexpr bool kNoWireframe = false;
// The lowest output range the push constant takes (MAX(max_value, 1.0)).
constexpr float kMinOutputMaxValue = 1.0f;

Uniform SamplerWithTexture(std::uint32_t binding, SamplerId sampler, TextureId texture) {
    Uniform u;
    u.uniformType = UniformType::SamplerWithTexture;
    u.binding = binding;
    u.AppendId(sampler);
    u.AppendId(texture);
    return u;
}

} // namespace

ToneMapper::ToneMapper(RenderingDevice &device, MaterialStorage &materialStorage)
    : m_Device(device), m_MaterialStorage(materialStorage) {
    // using_mobile_version: the mobile renderer's (the parity table's Mobile row).

    // Initialize tonemapper: the variants are baked (Source/Shaders/BuiltIn); the multiview versions of our shaders
    // are disabled without XR.
    for (int i = 0; i < TONEMAP_MODE_MAX; i++) {
        const bool variantEnabled = i < kFirstMultiviewMode || kXrEnabled;
        if (variantEnabled) {
            const std::optional<BakedShaderSource> source = kTonemap.Source(kTonemapModes[i]);
            m_Tonemap.shader[i] = source ? m_Device.ShaderCreateFromSpirv(source->stages, source->name) : ShaderId();
            RUNIC_ERR_CONTINUE(!m_Tonemap.shader[i].IsValid());
            m_Tonemap.pipelines[i].Setup(m_Device, m_Tonemap.shader[i], PrimitiveTopology::Triangles,
                                         PipelineRasterizationState(), PipelineMultisampleState(),
                                         PipelineDepthStencilState(), PipelineColorBlendState::CreateDisabled());
        } else {
            m_Tonemap.pipelines[i].Clear();
        }
    }
}

ToneMapper::~ToneMapper() {
    // version_free: the pipelines go with their shader.
    for (int i = 0; i < TONEMAP_MODE_MAX; i++) {
        m_Tonemap.pipelines[i].Clear();
        if (m_Tonemap.shader[i].IsValid()) {
            m_Device.FreeRid(m_Tonemap.shader[i]);
        }
    }
}

void ToneMapper::Tonemapper(TextureId sourceColor, FramebufferId dstFramebuffer, const TonemapSettings &settings) {
    // The mobile version's check (using_mobile_version) is the mobile renderer's.
    UniformSetCacheRd *uniformSetCache = m_Device.GetUniformSetCache();
    RUNIC_ERR_FAIL_NULL(uniformSetCache);
    MaterialStorage *materialStorage = &m_MaterialStorage;

    std::memset(&m_Tonemap.pushConstant, 0, sizeof(TonemapPushConstant));

    m_Tonemap.pushConstant.flags |= settings.useBcs ? std::uint32_t(TONEMAP_FLAG_USE_BCS) : kNoFlags;
    m_Tonemap.pushConstant.bcs[0] = settings.brightness;
    m_Tonemap.pushConstant.bcs[1] = settings.contrast;
    m_Tonemap.pushConstant.bcs[2] = settings.saturation;

    m_Tonemap.pushConstant.flags |= settings.useGlow ? std::uint32_t(TONEMAP_FLAG_USE_GLOW) : kNoFlags;
    m_Tonemap.pushConstant.glowIntensity = settings.glowIntensity;
    m_Tonemap.pushConstant.glowMapStrength = settings.glowMapStrength;
    m_Tonemap.pushConstant.glowLevels[0] = settings.glowLevels[0]; // clean this up to just pass by pointer or something
    m_Tonemap.pushConstant.glowLevels[1] = settings.glowLevels[1];
    m_Tonemap.pushConstant.glowLevels[2] = settings.glowLevels[2];
    m_Tonemap.pushConstant.glowLevels[3] = settings.glowLevels[3];
    m_Tonemap.pushConstant.glowLevels[4] = settings.glowLevels[4];
    m_Tonemap.pushConstant.glowLevels[5] = settings.glowLevels[5];
    m_Tonemap.pushConstant.glowLevels[6] = settings.glowLevels[6];
    m_Tonemap.pushConstant.glowTextureSize[0] = std::uint32_t(settings.glowTextureSize.x);
    m_Tonemap.pushConstant.glowTextureSize[1] = std::uint32_t(settings.glowTextureSize.y);
    m_Tonemap.pushConstant.glowMode = std::uint32_t(settings.glowMode);

    int mode = settings.glowUseBicubicUpscale ? TONEMAP_MODE_BICUBIC_GLOW_FILTER : TONEMAP_MODE_NORMAL;
    if (settings.use1dColorCorrection) {
        mode += k1dLutModeOffset;
    }

    m_Tonemap.pushConstant.tonemapper = std::uint32_t(settings.tonemapMode);
    m_Tonemap.pushConstant.tonemapperParams[0] = settings.tonemapperParams[0];
    m_Tonemap.pushConstant.tonemapperParams[1] = settings.tonemapperParams[1];
    m_Tonemap.pushConstant.tonemapperParams[2] = settings.tonemapperParams[2];
    m_Tonemap.pushConstant.tonemapperParams[3] = settings.tonemapperParams[3];
    m_Tonemap.pushConstant.flags |= settings.useAutoExposure ? std::uint32_t(TONEMAP_FLAG_USE_AUTO_EXPOSURE) : kNoFlags;
    m_Tonemap.pushConstant.exposure = settings.exposure;
    m_Tonemap.pushConstant.white = settings.white;
    m_Tonemap.pushConstant.autoExposureScale = settings.autoExposureScale;
    m_Tonemap.pushConstant.luminanceMultiplier = settings.luminanceMultiplier;
    m_Tonemap.pushConstant.outputMaxValue = std::max(settings.maxValue, kMinOutputMaxValue);

    m_Tonemap.pushConstant.flags |=
        settings.useColorCorrection ? std::uint32_t(TONEMAP_FLAG_USE_COLOR_CORRECTION) : kNoFlags;

    m_Tonemap.pushConstant.flags |= settings.useFxaa ? std::uint32_t(TONEMAP_FLAG_USE_FXAA) : kNoFlags;
    if (settings.debandingMode == TonemapSettings::DEBANDING_MODE_8_BIT) {
        m_Tonemap.pushConstant.flags |= TONEMAP_FLAG_USE_8_BIT_DEBANDING;
    }
    m_Tonemap.pushConstant.pixelSize[0] = 1.0f / float(settings.textureSize.x);
    m_Tonemap.pushConstant.pixelSize[1] = 1.0f / float(settings.textureSize.y);

    m_Tonemap.pushConstant.flags |= settings.convertToSrgb ? std::uint32_t(TONEMAP_FLAG_CONVERT_TO_SRGB) : kNoFlags;

    if (settings.viewCount > 1) {
        // Use USE_MULTIVIEW versions
        mode += kMultiviewModeOffset;
    }

    SamplerId defaultSampler = materialStorage->SamplerRdGetDefault(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR,
                                                                    RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
    SamplerId defaultMipmapSampler = materialStorage->SamplerRdGetDefault(
        RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
    SamplerId nearestSampler = materialStorage->SamplerRdGetDefault(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST,
                                                                    RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);

    Uniform uSourceColor =
        SamplerWithTexture(kFirstBinding, settings.bilinearFiltering ? defaultSampler : nearestSampler, sourceColor);

    Uniform uExposureTexture = SamplerWithTexture(kFirstBinding, defaultSampler, settings.exposureTexture);

    Uniform uGlowTexture = SamplerWithTexture(kFirstBinding, defaultMipmapSampler, settings.glowTexture);

    Uniform uGlowMap = SamplerWithTexture(kSecondBinding, defaultMipmapSampler, settings.glowMap);

    Uniform uColorCorrectionTexture =
        SamplerWithTexture(kFirstBinding, defaultSampler, settings.colorCorrectionTexture);

    ShaderId shader = m_Tonemap.shader[mode];
    RUNIC_ERR_FAIL_COND(shader.IsNull());

    DrawListId drawList = m_Device.DrawListBegin(dstFramebuffer);
    m_Device.DrawListBindRenderPipeline(
        drawList, m_Tonemap.pipelines[mode].GetRenderPipeline(VertexFormatId(kInvalidId),
                                                              m_Device.FramebufferGetFormat(dstFramebuffer),
                                                              kNoWireframe, m_Device.DrawListGetCurrentPass()));
    m_Device.DrawListBindUniformSet(drawList, uniformSetCache->GetCache(shader, kSourceColorSet, uSourceColor),
                                    kSourceColorSet);
    m_Device.DrawListBindUniformSet(drawList, uniformSetCache->GetCache(shader, kExposureSet, uExposureTexture),
                                    kExposureSet);
    m_Device.DrawListBindUniformSet(drawList, uniformSetCache->GetCache(shader, kGlowSet, uGlowTexture, uGlowMap),
                                    kGlowSet);
    m_Device.DrawListBindUniformSet(
        drawList, uniformSetCache->GetCache(shader, kColorCorrectionSet, uColorCorrectionTexture), kColorCorrectionSet);

    m_Device.DrawListSetPushConstant(drawList, &m_Tonemap.pushConstant, sizeof(TonemapPushConstant));
    m_Device.DrawListDraw(drawList, kNoIndices, kSingleInstance, kTonemapVertexCount);
    m_Device.DrawListEnd();
}

// tonemapper_mobile is the mobile renderer's (the parity table's Mobile row).

} // namespace Runic::Renderer::Detail
