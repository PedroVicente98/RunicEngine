#pragma once

/**************************************************************************/
/*  tone_mapper.h                                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/effects/tone_mapper.h; rewritten in Runic types.

// Godot's RendererRD::ToneMapper (REN-6, checkpoint 1, step 6, part 4, brought forward from checkpoint 5, D132): the
// tonemapper that draws the scene's color into a framebuffer, with its settings, its push constant and its pipelines
// per variant. Its shader's variants (Godot's TonemapShaderRD, compiled when the renderer starts) are baked when the
// Renderer builds (Source/Shaders/BuiltIn, as Phase A's shaders are); the multiview variants are disabled as Godot
// disables them without XR (the parity table's XR row). The mobile version (tonemapper_mobile, its push constant and
// its shader) is the mobile renderer's (the parity table's Mobile row). Godot reaches the uniform set cache and the
// material storage through singletons; here through the device and the material storage given (D58).

#include "Device/RenderingDevice.hpp"
#include "Math.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Storage/PipelineCacheRd.hpp"

#include <array>
#include <cstdint>

namespace Runic::Renderer::Detail {

class MaterialStorage;

class ToneMapper {
  private:
    enum TonemapMode {
        TONEMAP_MODE_NORMAL,
        TONEMAP_MODE_BICUBIC_GLOW_FILTER,
        TONEMAP_MODE_1D_LUT,
        TONEMAP_MODE_BICUBIC_GLOW_FILTER_1D_LUT,
        TONEMAP_MODE_NORMAL_MULTIVIEW,
        TONEMAP_MODE_BICUBIC_GLOW_FILTER_MULTIVIEW,
        TONEMAP_MODE_1D_LUT_MULTIVIEW,
        TONEMAP_MODE_BICUBIC_GLOW_FILTER_1D_LUT_MULTIVIEW,
        TONEMAP_MODE_MAX
    };

    enum Flags {
        TONEMAP_FLAG_USE_BCS = (1 << 0),
        TONEMAP_FLAG_USE_GLOW = (1 << 1),
        TONEMAP_FLAG_USE_AUTO_EXPOSURE = (1 << 2),
        TONEMAP_FLAG_USE_COLOR_CORRECTION = (1 << 3),
        TONEMAP_FLAG_USE_FXAA = (1 << 4),
        TONEMAP_FLAG_USE_8_BIT_DEBANDING = (1 << 5),
        TONEMAP_FLAG_CONVERT_TO_SRGB = (1 << 6),
    };

    static constexpr int kGlowLevels = 7;
    static constexpr int kTonemapperParams = 4;

    struct TonemapPushConstant {
        float bcs[3];                              // 12 - 12
        std::uint32_t flags;                       //  4 - 16
        float pixelSize[2];                        //  8 - 24
        std::uint32_t tonemapper;                  //  4 - 28
        float outputMaxValue;                      //  4 - 32
        std::uint32_t glowTextureSize[2];          //  8 - 40
        float glowIntensity;                       //  4 - 44
        float glowMapStrength;                     //  4 - 48
        std::uint32_t glowMode;                    //  4 - 52
        float glowLevels[kGlowLevels];             // 28 - 80
        float exposure;                            //  4 - 84
        float white;                               //  4 - 88
        float autoExposureScale;                   //  4 - 92
        float luminanceMultiplier;                 //  4 - 96
        float tonemapperParams[kTonemapperParams]; //  16 - 112
    };

    /* tonemap actually writes to a framebuffer, which is
     * better to do using the raster pipeline rather than
     * compute, as that framebuffer might be in different formats
     */
    struct Tonemap {
        TonemapPushConstant pushConstant;
        // TonemapShaderRD's variants, baked: a shader per enabled variant (none for a disabled one).
        std::array<ShaderId, TONEMAP_MODE_MAX> shader{};
        std::array<PipelineCacheRd, TONEMAP_MODE_MAX> pipelines;
    } m_Tonemap;

    RenderingDevice &m_Device;
    MaterialStorage &m_MaterialStorage;

  public:
    ToneMapper(RenderingDevice &device, MaterialStorage &materialStorage);
    ~ToneMapper();
    ToneMapper(const ToneMapper &) = delete;
    ToneMapper &operator=(const ToneMapper &) = delete;

    struct TonemapSettings {
        bool useGlow = false;
        RSE::EnvironmentGlowBlendMode glowMode = RSE::ENV_GLOW_BLEND_MODE_SCREEN;
        float glowIntensity = 0.3f;
        float glowMapStrength = 0.0f;
        float glowLevels[kGlowLevels] = {1.0f, 0.8f, 0.4f, 0.1f, 0.0f, 0.0f, 0.0f};
        Math::IVec2 glowTextureSize{0, 0};
        bool glowUseBicubicUpscale = false;
        TextureId glowTexture;
        TextureId glowMap;

        RSE::EnvironmentToneMapper tonemapMode = RSE::ENV_TONE_MAPPER_LINEAR;
        float tonemapperParams[kTonemapperParams] = {0.0f, 0.0f, 0.0f, 0.0f};
        float exposure = 1.0f;
        float white = 1.0f;
        float maxValue = 1.0f;

        bool useAutoExposure = false;
        float autoExposureScale = 0.5f;
        TextureId exposureTexture;
        float luminanceMultiplier = 1.0f;

        bool useBcs = false;
        float brightness = 1.0f;
        float contrast = 1.0f;
        float saturation = 1.0f;

        bool useColorCorrection = false;
        bool use1dColorCorrection = false;
        TextureId colorCorrectionTexture;

        bool useFxaa = false;
        enum DebandingMode {
            DEBANDING_MODE_DISABLED,
            DEBANDING_MODE_8_BIT,
            DEBANDING_MODE_10_BIT,
        };
        DebandingMode debandingMode = DEBANDING_MODE_DISABLED;
        Math::IVec2 textureSize{0, 0};
        Math::IVec2 destTextureSize{0, 0};
        std::uint32_t viewCount = 1;
        bool bilinearFiltering = true;

        bool convertToSrgb = false;
    };

    void Tonemapper(TextureId sourceColor, FramebufferId dstFramebuffer, const TonemapSettings &settings);
    // tonemapper_mobile is the mobile renderer's (the parity table's Mobile row).
};

} // namespace Runic::Renderer::Detail
