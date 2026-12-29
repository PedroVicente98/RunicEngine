#pragma once
/**************************************************************************/
/*  environment_storage.h                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/environment_storage.h; rewritten in Runic types.

// Godot's RendererEnvironmentStorage: every parameter of an environment (the background, the ambient and reflected
// light, the tonemap, the fog, the depth and volumetric fog, the glow, SSR, SSAO, SSIL, SDFGI and the adjustments),
// stored as it is given; each renderer reads what it supports. The scene renderer holds it (RendererSceneRender's
// environment_storage) and forwards its calls; it comes with step 6, part 2, ahead of checkpoint 4 (D126). Godot's
// singleton is not ported (D58). The warnings Godot prints in debug builds when an effect needs another rendering
// method are in every build (D27): they compare the rendering method the storage is made with (the device's), and each
// is printed once per storage (Godot's WARN_PRINT_ONCE_ED keeps a static). Godot's Basis is a Math::Basis, its Vector a
// std::vector. Contract: ARCHITECTURE.md.

#include "Basis.hpp"
#include "Color.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"

#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

class RendererEnvironmentStorage {
  public:
    static constexpr int kTonemapperParams = 4; // a shader vec4

    // Godot's anonymous structs are named members here (D38), with Godot's layout.
    union TonemapParameters {
        // Shader vec4:
        float tonemapperParams[kTonemapperParams];

        // Reinhard:
        struct {
            float whiteSquared;
        } reinhard;

        // Filmic and ACES:
        struct {
            float whiteTonemapped;
        } filmicAces;

        // AgX:
        struct {
            float awpContrast;
            float awpToeA;
            float awpSlope;
            float awpW;
        } agx;
    };

  private:
    // Environment
    struct Environment {
        // Note, we capture and store all environment parameters received from Godot here.
        // Not all renderers support all effects and should just ignore the bits they don't support.

        // Background
        RSE::EnvironmentBG background = RSE::ENV_BG_CLEAR_COLOR;
        Core::Rid sky;
        float skyCustomFov = 0.0f;
        Math::Basis skyOrientation;
        Color bgColor;
        float bgEnergyMultiplier = 1.0f;
        float bgIntensity = 1.0f; // Measured in nits or candela/m^2. Default to 1.0 so this doesn't impact rendering
                                  // when Physical Light Units disabled.
        int canvasMaxLayer = 0;
        RSE::EnvironmentAmbientSource ambientSource = RSE::ENV_AMBIENT_SOURCE_BG;
        Color ambientLight;
        float ambientLightEnergy = 1.0f;
        float ambientSkyContribution = 1.0f;
        RSE::EnvironmentReflectionSource reflectionSource = RSE::ENV_REFLECTION_SOURCE_BG;
        int cameraFeedId = 0;

        // Tonemap
        // Godot declares it without a value; Environment() value-initializes it to zero, the linear tonemapper.
        RSE::EnvironmentToneMapper toneMapper = RSE::ENV_TONE_MAPPER_LINEAR;
        float exposure = 1.0f;
        float white = 1.0f;
        float tonemapAgxContrast = 1.25f; // Default to approximately Blender's AgX contrast
        float maxValue = 1.0f;

        // Fog
        bool fogEnabled = false;
        RSE::EnvironmentFogMode fogMode = RSE::ENV_FOG_MODE_EXPONENTIAL;
        Color fogLightColor = Color(0.518f, 0.553f, 0.608f);
        float fogLightEnergy = 1.0f;
        float fogSunScatter = 0.0f;
        float fogDensity = 0.01f;
        float fogSkyAffect = 1.0f;
        float fogHeight = 0.0f;
        float fogHeightDensity = 0.0f; // can be negative to invert effect
        float fogAerialPerspective = 0.0f;

        // Depth Fog
        float fogDepthCurve = 1.0f;
        float fogDepthBegin = 10.0f;
        float fogDepthEnd = 100.0f;

        // Volumetric Fog
        bool volumetricFogEnabled = false;
        float volumetricFogDensity = 0.01f;
        Color volumetricFogScattering = Color(1.0f, 1.0f, 1.0f);
        Color volumetricFogEmission = Color(0.0f, 0.0f, 0.0f);
        float volumetricFogEmissionEnergy = 0.0f;
        float volumetricFogAnisotropy = 0.2f;
        float volumetricFogLength = 64.0f;
        float volumetricFogDetailSpread = 2.0f;
        float volumetricFogGiInject = 1.0f;
        float volumetricFogAmbientInject = 0.0f;
        float volumetricFogSkyAffect = 1.0f;
        bool volumetricFogTemporalReprojection = true;
        float volumetricFogTemporalReprojectionAmount = 0.9f;

        // Glow
        bool glowEnabled = false;
        std::vector<float> glowLevels;
        float glowIntensity = 0.3f;
        float glowStrength = 1.0f;
        float glowBloom = 0.0f;
        float glowMix = 0.01f;
        RSE::EnvironmentGlowBlendMode glowBlendMode = RSE::ENV_GLOW_BLEND_MODE_SCREEN;
        float glowHdrBleedThreshold = 1.0f;
        float glowHdrLuminanceCap = 12.0f;
        float glowHdrBleedScale = 2.0f;
        float glowMapStrength = 0.0f; // 1.0f in GLES3 ??
        Core::Rid glowMap;

        // SSR
        bool ssrEnabled = false;
        int ssrMaxSteps = 64;
        float ssrFadeIn = 0.15f;
        float ssrFadeOut = 2.0f;
        float ssrDepthTolerance = 0.5f;

        // SSAO
        bool ssaoEnabled = false;
        float ssaoRadius = 1.0f;
        float ssaoIntensity = 2.0f;
        float ssaoPower = 1.5f;
        float ssaoDetail = 0.5f;
        float ssaoHorizon = 0.06f;
        float ssaoSharpness = 0.98f;
        float ssaoDirectLightAffect = 0.0f;
        float ssaoAoChannelAffect = 0.0f;

        // SSIL
        bool ssilEnabled = false;
        float ssilRadius = 5.0f;
        float ssilIntensity = 1.0f;
        float ssilSharpness = 0.98f;
        float ssilNormalRejection = 1.0f;

        // SDFGI
        bool sdfgiEnabled = false;
        int sdfgiCascades = 4;
        float sdfgiMinCellSize = 0.2f;
        bool sdfgiUseOcclusion = false;
        float sdfgiBounceFeedback = 0.5f;
        bool sdfgiReadSkyLight = true;
        float sdfgiEnergy = 1.0f;
        float sdfgiNormalBias = 1.1f;
        float sdfgiProbeBias = 1.1f;
        RSE::EnvironmentSDFGIYScale sdfgiYScale = RSE::ENV_SDFGI_Y_SCALE_75_PERCENT;

        // Adjustments
        bool adjustmentsEnabled = false;
        float adjustmentsBrightness = 1.0f;
        float adjustmentsContrast = 1.0f;
        float adjustmentsSaturation = 1.0f;
        bool use1dColorCorrection = false;
        Core::Rid colorCorrection;
    };

    mutable Core::RidOwner<Environment, true> m_EnvironmentOwner;

    // What each getter returns for an environment that does not exist: Godot's values, an environment's defaults but
    // for the camera feed, the AgX contrast, the fog's light color, density and sky affect, the depth fog, and the
    // volumetric fog's GI injection and sky affect.
    static const Environment &MissingEnvironment();

    // Godot's OS::get_current_rendering_method, which its debug builds read for the warnings below.
    std::string m_RenderingMethod;
    // Godot's WARN_PRINT_ONCE_ED statics, one per warning.
    bool m_VolumetricFogWarningShown = false;
    bool m_SsrWarningShown = false;
    bool m_SsaoWarningShown = false;
    bool m_SsilWarningShown = false;
    bool m_SdfgiWarningShown = false;

  public:
    explicit RendererEnvironmentStorage(std::string renderingMethod);
    virtual ~RendererEnvironmentStorage();

    // Environment
    Core::Rid EnvironmentAllocate();
    void EnvironmentInitialize(Core::Rid rid);
    void EnvironmentFree(Core::Rid rid);

    bool IsEnvironment(Core::Rid environment) const { return m_EnvironmentOwner.Owns(environment); }

    // Background
    void EnvironmentSetBackground(Core::Rid envRid, RSE::EnvironmentBG bg);
    void EnvironmentSetSky(Core::Rid envRid, Core::Rid sky);
    void EnvironmentSetSkyCustomFov(Core::Rid envRid, float scale);
    void EnvironmentSetSkyOrientation(Core::Rid envRid, const Math::Basis &orientation);
    void EnvironmentSetBgColor(Core::Rid envRid, const Color &color);
    void EnvironmentSetBgEnergy(Core::Rid envRid, float multiplier, float intensity);
    void EnvironmentSetCanvasMaxLayer(Core::Rid envRid, int maxLayer);
    void EnvironmentSetAmbientLight(Core::Rid envRid, const Color &color,
                                    RSE::EnvironmentAmbientSource ambient = RSE::ENV_AMBIENT_SOURCE_BG,
                                    float energy = 1.0f, float skyContribution = 0.0f,
                                    RSE::EnvironmentReflectionSource reflectionSource = RSE::ENV_REFLECTION_SOURCE_BG);
    void EnvironmentSetCameraFeedId(Core::Rid envRid, int cameraFeedId);
    int EnvironmentGetCameraFeedId(Core::Rid envRid) const;

    RSE::EnvironmentBG EnvironmentGetBackground(Core::Rid envRid) const;
    Core::Rid EnvironmentGetSky(Core::Rid envRid) const;
    float EnvironmentGetSkyCustomFov(Core::Rid envRid) const;
    Math::Basis EnvironmentGetSkyOrientation(Core::Rid envRid) const;
    Color EnvironmentGetBgColor(Core::Rid envRid) const;
    float EnvironmentGetBgEnergyMultiplier(Core::Rid envRid) const;
    float EnvironmentGetBgIntensity(Core::Rid envRid) const;
    int EnvironmentGetCanvasMaxLayer(Core::Rid envRid) const;
    RSE::EnvironmentAmbientSource EnvironmentGetAmbientSource(Core::Rid envRid) const;
    Color EnvironmentGetAmbientLight(Core::Rid envRid) const;
    float EnvironmentGetAmbientLightEnergy(Core::Rid envRid) const;
    float EnvironmentGetAmbientSkyContribution(Core::Rid envRid) const;
    RSE::EnvironmentReflectionSource EnvironmentGetReflectionSource(Core::Rid envRid) const;

    // Tonemap
    void EnvironmentSetTonemap(Core::Rid envRid, RSE::EnvironmentToneMapper toneMapper, float exposure, float white);
    RSE::EnvironmentToneMapper EnvironmentGetToneMapper(Core::Rid envRid) const;
    float EnvironmentGetExposure(Core::Rid envRid) const;
    float EnvironmentGetWhite(Core::Rid envRid, bool limitAgxWhite, float outputMaxValue) const;
    void EnvironmentSetTonemapAgxContrast(Core::Rid envRid, float agxContrast);
    float EnvironmentGetTonemapAgxContrast(Core::Rid envRid) const;
    TonemapParameters EnvironmentGetTonemapParameters(Core::Rid envRid, bool limitAgxWhite, float outputMaxValue) const;

    // Fog
    void EnvironmentSetFog(Core::Rid envRid, bool enable, const Color &lightColor, float lightEnergy, float sunScatter,
                           float density, float height, float heightDensity, float aerialPerspective, float skyAffect,
                           RSE::EnvironmentFogMode mode);
    bool EnvironmentGetFogEnabled(Core::Rid envRid) const;
    RSE::EnvironmentFogMode EnvironmentGetFogMode(Core::Rid envRid) const;
    Color EnvironmentGetFogLightColor(Core::Rid envRid) const;
    float EnvironmentGetFogLightEnergy(Core::Rid envRid) const;
    float EnvironmentGetFogSunScatter(Core::Rid envRid) const;
    float EnvironmentGetFogDensity(Core::Rid envRid) const;
    float EnvironmentGetFogSkyAffect(Core::Rid envRid) const;
    float EnvironmentGetFogHeight(Core::Rid envRid) const;
    float EnvironmentGetFogHeightDensity(Core::Rid envRid) const;
    float EnvironmentGetFogAerialPerspective(Core::Rid envRid) const;

    // Depth Fog
    void EnvironmentSetFogDepth(Core::Rid envRid, float curve, float begin, float end);
    float EnvironmentGetFogDepthCurve(Core::Rid envRid) const;
    float EnvironmentGetFogDepthBegin(Core::Rid envRid) const;
    float EnvironmentGetFogDepthEnd(Core::Rid envRid) const;

    // Volumetric Fog
    void EnvironmentSetVolumetricFog(Core::Rid envRid, bool enable, float density, const Color &albedo,
                                     const Color &emission, float emissionEnergy, float anisotropy, float length,
                                     float detailSpread, float giInject, bool temporalReprojection,
                                     float temporalReprojectionAmount, float ambientInject, float skyAffect);
    bool EnvironmentGetVolumetricFogEnabled(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogDensity(Core::Rid envRid) const;
    Color EnvironmentGetVolumetricFogScattering(Core::Rid envRid) const;
    Color EnvironmentGetVolumetricFogEmission(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogEmissionEnergy(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogAnisotropy(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogLength(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogDetailSpread(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogGiInject(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogSkyAffect(Core::Rid envRid) const;
    bool EnvironmentGetVolumetricFogTemporalReprojection(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogTemporalReprojectionAmount(Core::Rid envRid) const;
    float EnvironmentGetVolumetricFogAmbientInject(Core::Rid envRid) const;

    // GLOW
    void EnvironmentSetGlow(Core::Rid envRid, bool enable, std::vector<float> levels, float intensity, float strength,
                            float mix, float bloomThreshold, RSE::EnvironmentGlowBlendMode blendMode,
                            float hdrBleedThreshold, float hdrBleedScale, float hdrLuminanceCap, float glowMapStrength,
                            Core::Rid glowMap);
    bool EnvironmentGetGlowEnabled(Core::Rid envRid) const;
    std::vector<float> EnvironmentGetGlowLevels(Core::Rid envRid) const;
    float EnvironmentGetGlowIntensity(Core::Rid envRid) const;
    float EnvironmentGetGlowStrength(Core::Rid envRid) const;
    float EnvironmentGetGlowBloom(Core::Rid envRid) const;
    float EnvironmentGetGlowMix(Core::Rid envRid) const;
    RSE::EnvironmentGlowBlendMode EnvironmentGetGlowBlendMode(Core::Rid envRid) const;
    float EnvironmentGetGlowHdrBleedThreshold(Core::Rid envRid) const;
    float EnvironmentGetGlowHdrLuminanceCap(Core::Rid envRid) const;
    float EnvironmentGetGlowHdrBleedScale(Core::Rid envRid) const;
    float EnvironmentGetGlowMapStrength(Core::Rid envRid) const;
    Core::Rid EnvironmentGetGlowMap(Core::Rid envRid) const;

    // SSR
    void EnvironmentSetSsr(Core::Rid envRid, bool enable, int maxSteps, float fadeInt, float fadeOut,
                           float depthTolerance);
    bool EnvironmentGetSsrEnabled(Core::Rid envRid) const;
    int EnvironmentGetSsrMaxSteps(Core::Rid envRid) const;
    float EnvironmentGetSsrFadeIn(Core::Rid envRid) const;
    float EnvironmentGetSsrFadeOut(Core::Rid envRid) const;
    float EnvironmentGetSsrDepthTolerance(Core::Rid envRid) const;

    // SSAO
    void EnvironmentSetSsao(Core::Rid envRid, bool enable, float radius, float intensity, float power, float detail,
                            float horizon, float sharpness, float lightAffect, float aoChannelAffect);
    bool EnvironmentGetSsaoEnabled(Core::Rid envRid) const;
    float EnvironmentGetSsaoRadius(Core::Rid envRid) const;
    float EnvironmentGetSsaoIntensity(Core::Rid envRid) const;
    float EnvironmentGetSsaoPower(Core::Rid envRid) const;
    float EnvironmentGetSsaoDetail(Core::Rid envRid) const;
    float EnvironmentGetSsaoHorizon(Core::Rid envRid) const;
    float EnvironmentGetSsaoSharpness(Core::Rid envRid) const;
    float EnvironmentGetSsaoDirectLightAffect(Core::Rid envRid) const;
    float EnvironmentGetSsaoAoChannelAffect(Core::Rid envRid) const;

    // SSIL
    void EnvironmentSetSsil(Core::Rid envRid, bool enable, float radius, float intensity, float sharpness,
                            float normalRejection);
    bool EnvironmentGetSsilEnabled(Core::Rid envRid) const;
    float EnvironmentGetSsilRadius(Core::Rid envRid) const;
    float EnvironmentGetSsilIntensity(Core::Rid envRid) const;
    float EnvironmentGetSsilSharpness(Core::Rid envRid) const;
    float EnvironmentGetSsilNormalRejection(Core::Rid envRid) const;

    // SDFGI
    void EnvironmentSetSdfgi(Core::Rid envRid, bool enable, int cascades, float minCellSize,
                             RSE::EnvironmentSDFGIYScale yScale, bool useOcclusion, float bounceFeedback, bool readSky,
                             float energy, float normalBias, float probeBias);
    bool EnvironmentGetSdfgiEnabled(Core::Rid envRid) const;
    int EnvironmentGetSdfgiCascades(Core::Rid envRid) const;
    float EnvironmentGetSdfgiMinCellSize(Core::Rid envRid) const;
    bool EnvironmentGetSdfgiUseOcclusion(Core::Rid envRid) const;
    float EnvironmentGetSdfgiBounceFeedback(Core::Rid envRid) const;
    bool EnvironmentGetSdfgiReadSkyLight(Core::Rid envRid) const;
    float EnvironmentGetSdfgiEnergy(Core::Rid envRid) const;
    float EnvironmentGetSdfgiNormalBias(Core::Rid envRid) const;
    float EnvironmentGetSdfgiProbeBias(Core::Rid envRid) const;
    RSE::EnvironmentSDFGIYScale EnvironmentGetSdfgiYScale(Core::Rid envRid) const;

    // Adjustment
    void EnvironmentSetAdjustment(Core::Rid envRid, bool enable, float brightness, float contrast, float saturation,
                                  bool use1dColorCorrection, Core::Rid colorCorrection);
    bool EnvironmentGetAdjustmentsEnabled(Core::Rid envRid) const;
    float EnvironmentGetAdjustmentsBrightness(Core::Rid envRid) const;
    float EnvironmentGetAdjustmentsContrast(Core::Rid envRid) const;
    float EnvironmentGetAdjustmentsSaturation(Core::Rid envRid) const;
    bool EnvironmentGetUse1dColorCorrection(Core::Rid envRid) const;
    Core::Rid EnvironmentGetColorCorrection(Core::Rid envRid) const;
};

} // namespace Runic::Renderer::Detail
