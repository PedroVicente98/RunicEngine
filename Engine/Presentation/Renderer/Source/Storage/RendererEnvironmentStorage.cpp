/**************************************************************************/
/*  environment_storage.cpp                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/environment_storage.cpp; rewritten in Runic types.

// Godot's RendererEnvironmentStorage: an environment's parameters, stored as given, with Godot's values for an
// environment that does not exist, the white and the tonemap parameters of each tonemapper, and the adjustments'
// brightness through the sRGB transfer function. Contract: RendererEnvironmentStorage.hpp.

#include "Storage/RendererEnvironmentStorage.hpp"

#include "Device/ErrorChecks.hpp"
#include "RenderDevice.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "environment storage";

constexpr int kNoCameraFeed = -1;

// environment_get_white: glow with the screen blend mode needs a white of 1 at least; AgX needs 2 at least (the
// minimum for good behavior with the Mobile rendering method).
constexpr float kMinWhite = 1.0f;
constexpr float kAgxMinWhite = 2.0f;

// The adjustments' brightness goes through the nonlinear sRGB transfer function (in float, as Godot computes it).
constexpr float kSrgbLinearLimit = 0.04045f;
constexpr float kSrgbLinearSlope = 1.0f / 12.92f;
constexpr float kSrgbOffset = 0.055f;
constexpr float kSrgbGamma = 2.4f;

} // namespace

// Storage

RendererEnvironmentStorage::RendererEnvironmentStorage(std::string renderingMethod)
    : m_RenderingMethod(std::move(renderingMethod)) {}

RendererEnvironmentStorage::~RendererEnvironmentStorage() = default;

const RendererEnvironmentStorage::Environment &RendererEnvironmentStorage::MissingEnvironment() {
    static const Environment missing = [] {
        Environment env;
        env.cameraFeedId = kNoCameraFeed;
        env.tonemapAgxContrast = 1.0f;
        env.fogLightColor = Color(0.5f, 0.6f, 0.7f);
        env.fogDensity = 0.001f;
        env.fogSkyAffect = 0.0f;
        env.fogDepthCurve = 0.0f;
        env.fogDepthBegin = 0.0f;
        env.fogDepthEnd = 0.0f;
        env.volumetricFogGiInject = 0.0f;
        env.volumetricFogSkyAffect = 0.0f;
        return env;
    }();
    return missing;
}

// Environment

Core::Rid RendererEnvironmentStorage::EnvironmentAllocate() { return m_EnvironmentOwner.AllocateRid(); }

void RendererEnvironmentStorage::EnvironmentInitialize(Core::Rid rid) {
    m_EnvironmentOwner.InitializeRid(rid, Environment());
}

void RendererEnvironmentStorage::EnvironmentFree(Core::Rid rid) { m_EnvironmentOwner.Free(rid); }

// Background

void RendererEnvironmentStorage::EnvironmentSetBackground(Core::Rid envRid, RSE::EnvironmentBG bg) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->background = bg;
}

void RendererEnvironmentStorage::EnvironmentSetSky(Core::Rid envRid, Core::Rid sky) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->sky = sky;
}

void RendererEnvironmentStorage::EnvironmentSetSkyCustomFov(Core::Rid envRid, float scale) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->skyCustomFov = scale;
}

void RendererEnvironmentStorage::EnvironmentSetSkyOrientation(Core::Rid envRid, const Math::Basis &orientation) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->skyOrientation = orientation;
}

void RendererEnvironmentStorage::EnvironmentSetBgColor(Core::Rid envRid, const Color &color) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->bgColor = color;
}

void RendererEnvironmentStorage::EnvironmentSetBgEnergy(Core::Rid envRid, float multiplier, float intensity) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->bgEnergyMultiplier = multiplier;
    env->bgIntensity = intensity;
}

void RendererEnvironmentStorage::EnvironmentSetCanvasMaxLayer(Core::Rid envRid, int maxLayer) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->canvasMaxLayer = maxLayer;
}

void RendererEnvironmentStorage::EnvironmentSetAmbientLight(Core::Rid envRid, const Color &color,
                                                            RSE::EnvironmentAmbientSource ambient, float energy,
                                                            float skyContribution,
                                                            RSE::EnvironmentReflectionSource reflectionSource) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->ambientLight = color;
    env->ambientSource = ambient;
    env->ambientLightEnergy = energy;
    env->ambientSkyContribution = skyContribution;
    env->reflectionSource = reflectionSource;
}

RSE::EnvironmentBG RendererEnvironmentStorage::EnvironmentGetBackground(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().background);
    return env->background;
}

Core::Rid RendererEnvironmentStorage::EnvironmentGetSky(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sky);
    return env->sky;
}

float RendererEnvironmentStorage::EnvironmentGetSkyCustomFov(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().skyCustomFov);
    return env->skyCustomFov;
}

Math::Basis RendererEnvironmentStorage::EnvironmentGetSkyOrientation(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().skyOrientation);
    return env->skyOrientation;
}

Color RendererEnvironmentStorage::EnvironmentGetBgColor(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().bgColor);
    return env->bgColor;
}

float RendererEnvironmentStorage::EnvironmentGetBgEnergyMultiplier(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().bgEnergyMultiplier);
    return env->bgEnergyMultiplier;
}

float RendererEnvironmentStorage::EnvironmentGetBgIntensity(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().bgIntensity);
    return env->bgIntensity;
}

int RendererEnvironmentStorage::EnvironmentGetCanvasMaxLayer(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().canvasMaxLayer);
    return env->canvasMaxLayer;
}

RSE::EnvironmentAmbientSource RendererEnvironmentStorage::EnvironmentGetAmbientSource(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ambientSource);
    return env->ambientSource;
}

Color RendererEnvironmentStorage::EnvironmentGetAmbientLight(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ambientLight);
    return env->ambientLight;
}

float RendererEnvironmentStorage::EnvironmentGetAmbientLightEnergy(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ambientLightEnergy);
    return env->ambientLightEnergy;
}

float RendererEnvironmentStorage::EnvironmentGetAmbientSkyContribution(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ambientSkyContribution);
    return env->ambientSkyContribution;
}

RSE::EnvironmentReflectionSource RendererEnvironmentStorage::EnvironmentGetReflectionSource(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().reflectionSource);
    return env->reflectionSource;
}

void RendererEnvironmentStorage::EnvironmentSetCameraFeedId(Core::Rid envRid, int cameraFeedId) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->cameraFeedId = cameraFeedId;
}

int RendererEnvironmentStorage::EnvironmentGetCameraFeedId(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().cameraFeedId);
    return env->cameraFeedId;
}

// Tonemap

void RendererEnvironmentStorage::EnvironmentSetTonemap(Core::Rid envRid, RSE::EnvironmentToneMapper toneMapper,
                                                       float exposure, float white) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->exposure = exposure;
    env->toneMapper = toneMapper;
    env->white = white;
}

RSE::EnvironmentToneMapper RendererEnvironmentStorage::EnvironmentGetToneMapper(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().toneMapper);
    return env->toneMapper;
}

float RendererEnvironmentStorage::EnvironmentGetExposure(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().exposure);
    return env->exposure;
}

float RendererEnvironmentStorage::EnvironmentGetWhite(Core::Rid envRid, bool limitAgxWhite,
                                                      float outputMaxValue) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().white);

    // Glow with screen blend mode does not work when white < 1.0, so make sure
    // it is at least 1.0 for all tonemappers:
    if (env->toneMapper == RSE::ENV_TONE_MAPPER_LINEAR) {
        return outputMaxValue;
    } else if (env->toneMapper == RSE::ENV_TONE_MAPPER_FILMIC || env->toneMapper == RSE::ENV_TONE_MAPPER_ACES) {
        // Filmic and ACES only support SDR; their white is stable regardless
        // of output_max_value.
        return std::max(kMinWhite, env->white);
    } else if (env->toneMapper == RSE::ENV_TONE_MAPPER_AGX) {
        // AgX works best with a high white. 2.0 is the minimum required for
        // good behavior with Mobile rendering method.
        if (limitAgxWhite) {
            return kAgxMinWhite;
        } else {
            float agxWhite = std::max(kAgxMinWhite, env->white);
            // Instead of constraining by matching the output_max_value, constrain
            // by multiplying to ensure the desired non-uniform scaling behavior
            // is maintained in the shoulder.
            return agxWhite * outputMaxValue;
        }
    } else { // Reinhard
        // The Reinhard tonemapper is not designed to have a white parameter
        // that is less than the output max value. This is especially important
        // in the variable Extended Dynamic Range (EDR) paradigm where the
        // output max value may change to be greater or less than the white
        // parameter, depending on the available dynamic range.
        return std::max(outputMaxValue, env->white);
    }
}

void RendererEnvironmentStorage::EnvironmentSetTonemapAgxContrast(Core::Rid envRid, float agxContrast) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->tonemapAgxContrast = agxContrast;
}

float RendererEnvironmentStorage::EnvironmentGetTonemapAgxContrast(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().tonemapAgxContrast);
    return env->tonemapAgxContrast;
}

RendererEnvironmentStorage::TonemapParameters
RendererEnvironmentStorage::EnvironmentGetTonemapParameters(Core::Rid envRid, bool limitAgxWhite,
                                                            float outputMaxValue) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, TonemapParameters());

    float white = EnvironmentGetWhite(envRid, limitAgxWhite, outputMaxValue);
    TonemapParameters tonemapParameters = TonemapParameters();

    if (env->toneMapper == RSE::ENV_TONE_MAPPER_LINEAR) {
        // Linear has no tonemapping parameters
    } else if (env->toneMapper == RSE::ENV_TONE_MAPPER_REINHARD) {
        tonemapParameters.reinhard.whiteSquared = (white * white) / outputMaxValue;
    } else if (env->toneMapper == RSE::ENV_TONE_MAPPER_FILMIC) {
        // These constants must match those in the shader code.
        // exposure_bias: Input scale (color *= bias, white *= bias) to make the brightness consistent with other
        // tonemappers also useful to scale the input to the range that the tonemapper is designed for (some require
        // very high input values). Has no effect on the curve's general shape or visual properties.
        constexpr float kExposureBias = 2.0f;
        constexpr float kA = 0.22f * kExposureBias * kExposureBias; // bias baked into constants for performance
        constexpr float kB = 0.30f * kExposureBias;
        constexpr float kC = 0.10f;
        constexpr float kD = 0.20f;
        constexpr float kE = 0.01f;
        constexpr float kF = 0.30f;

        tonemapParameters.filmicAces.whiteTonemapped =
            ((white * (kA * white + kC * kB) + kD * kE) / (white * (kA * white + kB) + kD * kF)) - kE / kF;
    } else if (env->toneMapper == RSE::ENV_TONE_MAPPER_ACES) {
        // These constants must match those in the shader code.
        constexpr float kExposureBias = 1.8f;
        constexpr float kA = 0.0245786f;
        constexpr float kB = 0.000090537f;
        constexpr float kC = 0.983729f;
        constexpr float kD = 0.432951f;
        constexpr float kE = 0.238081f;

        white *= kExposureBias;
        float whiteTonemapped = (white * (white + kA) - kB) / (white * (kC * white + kD) + kE);
        tonemapParameters.filmicAces.whiteTonemapped = whiteTonemapped;
    } else if (env->toneMapper == RSE::ENV_TONE_MAPPER_AGX) {
        // Calculate allenwp tonemapping curve parameters on the CPU to improve shader performance.
        // Source and details: https://allenwp.com/blog/2025/05/29/allenwp-tonemapping-curve/

        // These constants must match the those in the shader code.
        // 18% "middle gray" is perceptually 50% of the brightness of reference white.
        constexpr float kAwpCrossoverPoint = 0.18f;
        // When output_max_value and/or awp_crossover_point are no longer constant, awp_shoulder_max can
        // be calculated on the CPU and passed in as tonemap_parameters.tonemap_e.
        const float awpShoulderMax = outputMaxValue - kAwpCrossoverPoint;

        float awpHighClip = white;

        // Godot's unqualified pow takes these floats to the C library's double pow, and its 1.0 is a double: the
        // terms are computed in double as there.
        const double contrast = double(env->tonemapAgxContrast);
        // awp_toe_a is a solution generated by Mathematica that ensures intersection at awp_crossover_point.
        float awpToeA =
            float(((1.0 / double(kAwpCrossoverPoint)) - 1.0) * std::pow(double(kAwpCrossoverPoint), contrast));
        // Slope formula is simply the derivative of the toe function with an input of awp_crossover_point.
        float awpSlopeDenom = float(std::pow(double(kAwpCrossoverPoint), contrast) + double(awpToeA));
        float awpSlope = float((contrast * std::pow(double(kAwpCrossoverPoint), contrast - 1.0) * double(awpToeA)) /
                               double(awpSlopeDenom * awpSlopeDenom));

        float awpW = awpHighClip - kAwpCrossoverPoint;
        awpW = awpW * awpW;
        awpW = awpW / awpShoulderMax;
        awpW = awpW * awpSlope;

        tonemapParameters.agx.awpContrast = env->tonemapAgxContrast;
        tonemapParameters.agx.awpToeA = awpToeA;
        tonemapParameters.agx.awpSlope = awpSlope;
        tonemapParameters.agx.awpW = awpW;
    }

    return tonemapParameters;
}

// Fog

void RendererEnvironmentStorage::EnvironmentSetFog(Core::Rid envRid, bool enable, const Color &lightColor,
                                                   float lightEnergy, float sunScatter, float density, float height,
                                                   float heightDensity, float aerialPerspective, float skyAffect,
                                                   RSE::EnvironmentFogMode mode) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->fogEnabled = enable;
    env->fogMode = mode;
    env->fogLightColor = lightColor;
    env->fogLightEnergy = lightEnergy;
    env->fogSunScatter = sunScatter;
    env->fogDensity = density;
    env->fogHeight = height;
    env->fogHeightDensity = heightDensity;
    env->fogAerialPerspective = aerialPerspective;
    env->fogSkyAffect = skyAffect;
}

bool RendererEnvironmentStorage::EnvironmentGetFogEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogEnabled);
    return env->fogEnabled;
}

RSE::EnvironmentFogMode RendererEnvironmentStorage::EnvironmentGetFogMode(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogMode);
    return env->fogMode;
}

Color RendererEnvironmentStorage::EnvironmentGetFogLightColor(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogLightColor);
    return env->fogLightColor;
}

float RendererEnvironmentStorage::EnvironmentGetFogLightEnergy(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogLightEnergy);
    return env->fogLightEnergy;
}

float RendererEnvironmentStorage::EnvironmentGetFogSunScatter(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogSunScatter);
    return env->fogSunScatter;
}

float RendererEnvironmentStorage::EnvironmentGetFogDensity(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogDensity);
    return env->fogDensity;
}

float RendererEnvironmentStorage::EnvironmentGetFogHeight(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogHeight);
    return env->fogHeight;
}

float RendererEnvironmentStorage::EnvironmentGetFogHeightDensity(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogHeightDensity);
    return env->fogHeightDensity;
}

float RendererEnvironmentStorage::EnvironmentGetFogAerialPerspective(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogAerialPerspective);
    return env->fogAerialPerspective;
}

float RendererEnvironmentStorage::EnvironmentGetFogSkyAffect(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogSkyAffect);
    return env->fogSkyAffect;
}

// Depth Fog

void RendererEnvironmentStorage::EnvironmentSetFogDepth(Core::Rid envRid, float curve, float begin, float end) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    env->fogDepthCurve = curve;
    env->fogDepthBegin = begin;
    env->fogDepthEnd = end;
}

float RendererEnvironmentStorage::EnvironmentGetFogDepthCurve(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogDepthCurve);
    return env->fogDepthCurve;
}

float RendererEnvironmentStorage::EnvironmentGetFogDepthBegin(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogDepthBegin);
    return env->fogDepthBegin;
}

float RendererEnvironmentStorage::EnvironmentGetFogDepthEnd(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().fogDepthEnd);
    return env->fogDepthEnd;
}

// Volumetric Fog

void RendererEnvironmentStorage::EnvironmentSetVolumetricFog(
    Core::Rid envRid, bool enable, float density, const Color &albedo, const Color &emission, float emissionEnergy,
    float anisotropy, float length, float detailSpread, float giInject, bool temporalReprojection,
    float temporalReprojectionAmount, float ambientInject, float skyAffect) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    if (m_RenderingMethod != kRenderingMethodForwardPlus && enable && !m_VolumetricFogWarningShown) {
        m_VolumetricFogWarningShown = true;
        RUNIC_WARN_PRINT("Volumetric fog is only available when using the Forward+ renderer.");
    }
    env->volumetricFogEnabled = enable;
    env->volumetricFogDensity = density;
    env->volumetricFogScattering = albedo;
    env->volumetricFogEmission = emission;
    env->volumetricFogEmissionEnergy = emissionEnergy;
    env->volumetricFogAnisotropy = anisotropy;
    env->volumetricFogLength = length;
    env->volumetricFogDetailSpread = detailSpread;
    env->volumetricFogGiInject = giInject;
    env->volumetricFogTemporalReprojection = temporalReprojection;
    env->volumetricFogTemporalReprojectionAmount = temporalReprojectionAmount;
    env->volumetricFogAmbientInject = ambientInject;
    env->volumetricFogSkyAffect = skyAffect;
}

bool RendererEnvironmentStorage::EnvironmentGetVolumetricFogEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogEnabled);
    return env->volumetricFogEnabled;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogDensity(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogDensity);
    return env->volumetricFogDensity;
}

Color RendererEnvironmentStorage::EnvironmentGetVolumetricFogScattering(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogScattering);
    return env->volumetricFogScattering;
}

Color RendererEnvironmentStorage::EnvironmentGetVolumetricFogEmission(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogEmission);
    return env->volumetricFogEmission;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogEmissionEnergy(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogEmissionEnergy);
    return env->volumetricFogEmissionEnergy;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogAnisotropy(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogAnisotropy);
    return env->volumetricFogAnisotropy;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogLength(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogLength);
    return env->volumetricFogLength;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogDetailSpread(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogDetailSpread);
    return env->volumetricFogDetailSpread;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogGiInject(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogGiInject);
    return env->volumetricFogGiInject;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogSkyAffect(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogSkyAffect);
    return env->volumetricFogSkyAffect;
}

bool RendererEnvironmentStorage::EnvironmentGetVolumetricFogTemporalReprojection(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogTemporalReprojection);
    return env->volumetricFogTemporalReprojection;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogTemporalReprojectionAmount(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogTemporalReprojectionAmount);
    return env->volumetricFogTemporalReprojectionAmount;
}

float RendererEnvironmentStorage::EnvironmentGetVolumetricFogAmbientInject(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().volumetricFogAmbientInject);
    return env->volumetricFogAmbientInject;
}

// GLOW

void RendererEnvironmentStorage::EnvironmentSetGlow(Core::Rid envRid, bool enable, std::vector<float> levels,
                                                    float intensity, float strength, float mix, float bloomThreshold,
                                                    RSE::EnvironmentGlowBlendMode blendMode, float hdrBleedThreshold,
                                                    float hdrBleedScale, float hdrLuminanceCap, float glowMapStrength,
                                                    Core::Rid glowMap) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    RUNIC_ERR_FAIL_COND_MSG(levels.size() != std::size_t(RSE::MAX_GLOW_LEVELS),
                            "Size of array of glow levels must be 7");
    env->glowEnabled = enable;
    env->glowLevels = std::move(levels);
    env->glowIntensity = intensity;
    env->glowStrength = strength;
    env->glowMix = mix;
    env->glowBloom = bloomThreshold;
    env->glowBlendMode = blendMode;
    env->glowHdrBleedThreshold = hdrBleedThreshold;
    env->glowHdrBleedScale = hdrBleedScale;
    env->glowHdrLuminanceCap = hdrLuminanceCap;
    env->glowMapStrength = glowMapStrength;
    env->glowMap = glowMap;
}

bool RendererEnvironmentStorage::EnvironmentGetGlowEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowEnabled);
    return env->glowEnabled;
}

std::vector<float> RendererEnvironmentStorage::EnvironmentGetGlowLevels(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowLevels);
    return env->glowLevels;
}

float RendererEnvironmentStorage::EnvironmentGetGlowIntensity(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowIntensity);
    return env->glowIntensity;
}

float RendererEnvironmentStorage::EnvironmentGetGlowStrength(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowStrength);
    return env->glowStrength;
}

float RendererEnvironmentStorage::EnvironmentGetGlowBloom(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowBloom);
    return env->glowBloom;
}

float RendererEnvironmentStorage::EnvironmentGetGlowMix(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowMix);
    return env->glowMix;
}

RSE::EnvironmentGlowBlendMode RendererEnvironmentStorage::EnvironmentGetGlowBlendMode(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowBlendMode);
    return env->glowBlendMode;
}

float RendererEnvironmentStorage::EnvironmentGetGlowHdrBleedThreshold(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowHdrBleedThreshold);
    return env->glowHdrBleedThreshold;
}

float RendererEnvironmentStorage::EnvironmentGetGlowHdrLuminanceCap(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowHdrLuminanceCap);
    return env->glowHdrLuminanceCap;
}

float RendererEnvironmentStorage::EnvironmentGetGlowHdrBleedScale(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowHdrBleedScale);
    return env->glowHdrBleedScale;
}

float RendererEnvironmentStorage::EnvironmentGetGlowMapStrength(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowMapStrength);
    return env->glowMapStrength;
}

Core::Rid RendererEnvironmentStorage::EnvironmentGetGlowMap(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().glowMap);
    return env->glowMap;
}

// SSR

void RendererEnvironmentStorage::EnvironmentSetSsr(Core::Rid envRid, bool enable, int maxSteps, float fadeInt,
                                                   float fadeOut, float depthTolerance) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    if (m_RenderingMethod != kRenderingMethodForwardPlus && enable && !m_SsrWarningShown) {
        m_SsrWarningShown = true;
        RUNIC_WARN_PRINT("Screen-space reflections (SSR) are only available when using the Forward+ renderer.");
    }
    env->ssrEnabled = enable;
    env->ssrMaxSteps = maxSteps;
    env->ssrFadeIn = fadeInt;
    env->ssrFadeOut = fadeOut;
    env->ssrDepthTolerance = depthTolerance;
}

bool RendererEnvironmentStorage::EnvironmentGetSsrEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssrEnabled);
    return env->ssrEnabled;
}

int RendererEnvironmentStorage::EnvironmentGetSsrMaxSteps(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssrMaxSteps);
    return env->ssrMaxSteps;
}

float RendererEnvironmentStorage::EnvironmentGetSsrFadeIn(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssrFadeIn);
    return env->ssrFadeIn;
}

float RendererEnvironmentStorage::EnvironmentGetSsrFadeOut(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssrFadeOut);
    return env->ssrFadeOut;
}

float RendererEnvironmentStorage::EnvironmentGetSsrDepthTolerance(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssrDepthTolerance);
    return env->ssrDepthTolerance;
}

// SSAO

void RendererEnvironmentStorage::EnvironmentSetSsao(Core::Rid envRid, bool enable, float radius, float intensity,
                                                    float power, float detail, float horizon, float sharpness,
                                                    float lightAffect, float aoChannelAffect) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    if (m_RenderingMethod == kRenderingMethodMobile && enable && !m_SsaoWarningShown) {
        m_SsaoWarningShown = true;
        RUNIC_WARN_PRINT("Screen-space ambient occlusion (SSAO) is only available when using the Forward+ or "
                         "Compatibility renderers.");
    }
    env->ssaoEnabled = enable;
    env->ssaoRadius = radius;
    env->ssaoIntensity = intensity;
    env->ssaoPower = power;
    env->ssaoDetail = detail;
    env->ssaoHorizon = horizon;
    env->ssaoSharpness = sharpness;
    env->ssaoDirectLightAffect = lightAffect;
    env->ssaoAoChannelAffect = aoChannelAffect;
}

bool RendererEnvironmentStorage::EnvironmentGetSsaoEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoEnabled);
    return env->ssaoEnabled;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoRadius(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoRadius);
    return env->ssaoRadius;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoIntensity(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoIntensity);
    return env->ssaoIntensity;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoPower(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoPower);
    return env->ssaoPower;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoDetail(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoDetail);
    return env->ssaoDetail;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoHorizon(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoHorizon);
    return env->ssaoHorizon;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoSharpness(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoSharpness);
    return env->ssaoSharpness;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoDirectLightAffect(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoDirectLightAffect);
    return env->ssaoDirectLightAffect;
}

float RendererEnvironmentStorage::EnvironmentGetSsaoAoChannelAffect(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssaoAoChannelAffect);
    return env->ssaoAoChannelAffect;
}

// SSIL

void RendererEnvironmentStorage::EnvironmentSetSsil(Core::Rid envRid, bool enable, float radius, float intensity,
                                                    float sharpness, float normalRejection) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    if (m_RenderingMethod != kRenderingMethodForwardPlus && enable && !m_SsilWarningShown) {
        m_SsilWarningShown = true;
        RUNIC_WARN_PRINT("Screen-space indirect lighting (SSIL) is only available when using the Forward+ renderer.");
    }
    env->ssilEnabled = enable;
    env->ssilRadius = radius;
    env->ssilIntensity = intensity;
    env->ssilSharpness = sharpness;
    env->ssilNormalRejection = normalRejection;
}

bool RendererEnvironmentStorage::EnvironmentGetSsilEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssilEnabled);
    return env->ssilEnabled;
}

float RendererEnvironmentStorage::EnvironmentGetSsilRadius(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssilRadius);
    return env->ssilRadius;
}

float RendererEnvironmentStorage::EnvironmentGetSsilIntensity(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssilIntensity);
    return env->ssilIntensity;
}

float RendererEnvironmentStorage::EnvironmentGetSsilSharpness(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssilSharpness);
    return env->ssilSharpness;
}

float RendererEnvironmentStorage::EnvironmentGetSsilNormalRejection(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().ssilNormalRejection);
    return env->ssilNormalRejection;
}

// SDFGI

void RendererEnvironmentStorage::EnvironmentSetSdfgi(Core::Rid envRid, bool enable, int cascades, float minCellSize,
                                                     RSE::EnvironmentSDFGIYScale yScale, bool useOcclusion,
                                                     float bounceFeedback, bool readSky, float energy, float normalBias,
                                                     float probeBias) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);
    if (m_RenderingMethod != kRenderingMethodForwardPlus && enable && !m_SdfgiWarningShown) {
        m_SdfgiWarningShown = true;
        RUNIC_WARN_PRINT("SDFGI is only available when using the Forward+ renderer.");
    }
    env->sdfgiEnabled = enable;
    env->sdfgiCascades = cascades;
    env->sdfgiMinCellSize = minCellSize;
    env->sdfgiUseOcclusion = useOcclusion;
    env->sdfgiBounceFeedback = bounceFeedback;
    env->sdfgiReadSkyLight = readSky;
    env->sdfgiEnergy = energy;
    env->sdfgiNormalBias = normalBias;
    env->sdfgiProbeBias = probeBias;
    env->sdfgiYScale = yScale;
}

bool RendererEnvironmentStorage::EnvironmentGetSdfgiEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiEnabled);
    return env->sdfgiEnabled;
}

int RendererEnvironmentStorage::EnvironmentGetSdfgiCascades(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiCascades);
    return env->sdfgiCascades;
}

float RendererEnvironmentStorage::EnvironmentGetSdfgiMinCellSize(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiMinCellSize);
    return env->sdfgiMinCellSize;
}

bool RendererEnvironmentStorage::EnvironmentGetSdfgiUseOcclusion(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiUseOcclusion);
    return env->sdfgiUseOcclusion;
}

float RendererEnvironmentStorage::EnvironmentGetSdfgiBounceFeedback(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiBounceFeedback);
    return env->sdfgiBounceFeedback;
}

bool RendererEnvironmentStorage::EnvironmentGetSdfgiReadSkyLight(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiReadSkyLight);
    return env->sdfgiReadSkyLight;
}

float RendererEnvironmentStorage::EnvironmentGetSdfgiEnergy(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiEnergy);
    return env->sdfgiEnergy;
}

float RendererEnvironmentStorage::EnvironmentGetSdfgiNormalBias(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiNormalBias);
    return env->sdfgiNormalBias;
}

float RendererEnvironmentStorage::EnvironmentGetSdfgiProbeBias(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiProbeBias);
    return env->sdfgiProbeBias;
}

RSE::EnvironmentSDFGIYScale RendererEnvironmentStorage::EnvironmentGetSdfgiYScale(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().sdfgiYScale);
    return env->sdfgiYScale;
}

// Adjustments

void RendererEnvironmentStorage::EnvironmentSetAdjustment(Core::Rid envRid, bool enable, float brightness,
                                                          float contrast, float saturation, bool use1dColorCorrection,
                                                          Core::Rid colorCorrection) {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL(env);

    env->adjustmentsEnabled = enable;
    // Scale brightness via the nonlinear sRGB transfer function to provide a
    // somewhat perceptually uniform brightness adjustment.
    env->adjustmentsBrightness =
        brightness < kSrgbLinearLimit
            ? brightness * kSrgbLinearSlope
            : std::pow(float((brightness + kSrgbOffset) * (1.0f / (1.0f + kSrgbOffset))), kSrgbGamma);
    env->adjustmentsContrast = contrast;
    env->adjustmentsSaturation = saturation;
    env->use1dColorCorrection = use1dColorCorrection;
    env->colorCorrection = colorCorrection;
}

bool RendererEnvironmentStorage::EnvironmentGetAdjustmentsEnabled(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().adjustmentsEnabled);
    return env->adjustmentsEnabled;
}

float RendererEnvironmentStorage::EnvironmentGetAdjustmentsBrightness(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().adjustmentsBrightness);
    return env->adjustmentsBrightness;
}

float RendererEnvironmentStorage::EnvironmentGetAdjustmentsContrast(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().adjustmentsContrast);
    return env->adjustmentsContrast;
}

float RendererEnvironmentStorage::EnvironmentGetAdjustmentsSaturation(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().adjustmentsSaturation);
    return env->adjustmentsSaturation;
}

bool RendererEnvironmentStorage::EnvironmentGetUse1dColorCorrection(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().use1dColorCorrection);
    return env->use1dColorCorrection;
}

Core::Rid RendererEnvironmentStorage::EnvironmentGetColorCorrection(Core::Rid envRid) const {
    Environment *env = m_EnvironmentOwner.GetOrNull(envRid);
    RUNIC_ERR_FAIL_NULL_V(env, MissingEnvironment().colorCorrection);
    return env->colorCorrection;
}

} // namespace Runic::Renderer::Detail
