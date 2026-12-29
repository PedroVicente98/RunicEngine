/**************************************************************************/
/*  renderer_scene_render.cpp                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_render.cpp; rewritten in Runic types.

// Godot's RendererSceneRender: the camera data of one view, and the compositor and environment calls, which the scene
// renderer forwards to the storages it holds. Contract: RendererSceneRender.hpp.

#include "Scene/RendererSceneRender.hpp"

#include <utility>

namespace Runic::Renderer::Detail {

RendererSceneRender::RendererSceneRender(std::string renderingMethod)
    : m_EnvironmentStorage(std::move(renderingMethod)) {}

/////////////////////////////////////////////////////////////////////////////
// CameraData

void RendererSceneRender::CameraData::SetCamera(const Math::Mat4 &transform, const Math::Mat4 &projection,
                                                bool isOrthogonalValue, bool vaspectValue,
                                                const Math::Vec2 &taaJitterValue, float taaFrameCountValue,
                                                std::uint32_t visibleLayersValue) {
    viewCount = 1;
    isOrthogonal = isOrthogonalValue;
    vaspect = vaspectValue;

    mainTransform = transform;
    mainProjection = projection;

    visibleLayers = visibleLayersValue;
    viewOffset[0] = Math::Mat4(1.0f);
    viewProjection[0] = projection;
    taaJitter = taaJitterValue;
    taaFrameCount = taaFrameCountValue;
}

/* Compositor effect API */

Core::Rid RendererSceneRender::CompositorEffectAllocate() { return m_CompositorStorage.CompositorEffectAllocate(); }

void RendererSceneRender::CompositorEffectInitialize(Core::Rid rid) {
    m_CompositorStorage.CompositorEffectInitialize(rid);
}

void RendererSceneRender::CompositorEffectFree(Core::Rid rid) { m_CompositorStorage.CompositorEffectFree(rid); }

bool RendererSceneRender::IsCompositorEffect(Core::Rid effect) const {
    return m_CompositorStorage.IsCompositorEffect(effect);
}

void RendererSceneRender::CompositorEffectSetEnabled(Core::Rid effect, bool enabled) {
    m_CompositorStorage.CompositorEffectSetEnabled(effect, enabled);
}

void RendererSceneRender::CompositorEffectSetCallback(Core::Rid effect, RSE::CompositorEffectCallbackType callbackType,
                                                      const CompositorEffectCallback &callback) {
    m_CompositorStorage.CompositorEffectSetCallback(effect, callbackType, callback);
}

void RendererSceneRender::CompositorEffectSetFlag(Core::Rid effect, RSE::CompositorEffectFlags flag, bool set) {
    m_CompositorStorage.CompositorEffectSetFlag(effect, flag, set);
}

/* Compositor API */

Core::Rid RendererSceneRender::CompositorAllocate() { return m_CompositorStorage.CompositorAllocate(); }

void RendererSceneRender::CompositorInitialize(Core::Rid rid) { m_CompositorStorage.CompositorInitialize(rid); }

void RendererSceneRender::CompositorFree(Core::Rid rid) { m_CompositorStorage.CompositorFree(rid); }

bool RendererSceneRender::IsCompositor(Core::Rid rid) const { return m_CompositorStorage.IsCompositor(rid); }

// Godot copies its TypedArray of RIDs into a Vector first.
void RendererSceneRender::CompositorSetCompositorEffects(Core::Rid compositor, const std::vector<Core::Rid> &effects) {
    m_CompositorStorage.CompositorSetCompositorEffects(compositor, effects);
}

/* Environment API */

Core::Rid RendererSceneRender::EnvironmentAllocate() { return m_EnvironmentStorage.EnvironmentAllocate(); }

void RendererSceneRender::EnvironmentInitialize(Core::Rid rid) { m_EnvironmentStorage.EnvironmentInitialize(rid); }

void RendererSceneRender::EnvironmentFree(Core::Rid rid) { m_EnvironmentStorage.EnvironmentFree(rid); }

bool RendererSceneRender::IsEnvironment(Core::Rid environment) const {
    return m_EnvironmentStorage.IsEnvironment(environment);
}

// background

void RendererSceneRender::EnvironmentSetBackground(Core::Rid env, RSE::EnvironmentBG bg) {
    m_EnvironmentStorage.EnvironmentSetBackground(env, bg);
}

void RendererSceneRender::EnvironmentSetSky(Core::Rid env, Core::Rid sky) {
    m_EnvironmentStorage.EnvironmentSetSky(env, sky);
}

void RendererSceneRender::EnvironmentSetSkyCustomFov(Core::Rid env, float scale) {
    m_EnvironmentStorage.EnvironmentSetSkyCustomFov(env, scale);
}

void RendererSceneRender::EnvironmentSetSkyOrientation(Core::Rid env, const Math::Basis &orientation) {
    m_EnvironmentStorage.EnvironmentSetSkyOrientation(env, orientation);
}

void RendererSceneRender::EnvironmentSetBgColor(Core::Rid env, const Color &color) {
    m_EnvironmentStorage.EnvironmentSetBgColor(env, color);
}

void RendererSceneRender::EnvironmentSetBgEnergy(Core::Rid env, float multiplier, float intensity) {
    m_EnvironmentStorage.EnvironmentSetBgEnergy(env, multiplier, intensity);
}

void RendererSceneRender::EnvironmentSetCanvasMaxLayer(Core::Rid env, int maxLayer) {
    m_EnvironmentStorage.EnvironmentSetCanvasMaxLayer(env, maxLayer);
}

void RendererSceneRender::EnvironmentSetAmbientLight(Core::Rid env, const Color &color,
                                                     RSE::EnvironmentAmbientSource ambient, float energy,
                                                     float skyContribution,
                                                     RSE::EnvironmentReflectionSource reflectionSource) {
    m_EnvironmentStorage.EnvironmentSetAmbientLight(env, color, ambient, energy, skyContribution, reflectionSource);
}

RSE::EnvironmentBG RendererSceneRender::EnvironmentGetBackground(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetBackground(env);
}

Core::Rid RendererSceneRender::EnvironmentGetSky(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSky(env);
}

float RendererSceneRender::EnvironmentGetSkyCustomFov(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSkyCustomFov(env);
}

Math::Basis RendererSceneRender::EnvironmentGetSkyOrientation(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSkyOrientation(env);
}

Color RendererSceneRender::EnvironmentGetBgColor(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetBgColor(env);
}

float RendererSceneRender::EnvironmentGetBgEnergyMultiplier(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetBgEnergyMultiplier(env);
}

float RendererSceneRender::EnvironmentGetBgIntensity(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetBgIntensity(env);
}

int RendererSceneRender::EnvironmentGetCanvasMaxLayer(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetCanvasMaxLayer(env);
}

RSE::EnvironmentAmbientSource RendererSceneRender::EnvironmentGetAmbientSource(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAmbientSource(env);
}

Color RendererSceneRender::EnvironmentGetAmbientLight(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAmbientLight(env);
}

float RendererSceneRender::EnvironmentGetAmbientLightEnergy(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAmbientLightEnergy(env);
}

float RendererSceneRender::EnvironmentGetAmbientSkyContribution(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAmbientSkyContribution(env);
}

RSE::EnvironmentReflectionSource RendererSceneRender::EnvironmentGetReflectionSource(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetReflectionSource(env);
}

void RendererSceneRender::EnvironmentSetCameraFeedId(Core::Rid env, int cameraFeedId) {
    m_EnvironmentStorage.EnvironmentSetCameraFeedId(env, cameraFeedId);
}

int RendererSceneRender::EnvironmentGetCameraFeedId(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetCameraFeedId(env);
}

// Tonemap

void RendererSceneRender::EnvironmentSetTonemap(Core::Rid env, RSE::EnvironmentToneMapper toneMapper, float exposure,
                                                float white) {
    m_EnvironmentStorage.EnvironmentSetTonemap(env, toneMapper, exposure, white);
}

RSE::EnvironmentToneMapper RendererSceneRender::EnvironmentGetToneMapper(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetToneMapper(env);
}

float RendererSceneRender::EnvironmentGetExposure(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetExposure(env);
}

float RendererSceneRender::EnvironmentGetWhite(Core::Rid env, bool limitAgxWhite, float outputMaxValue) const {
    return m_EnvironmentStorage.EnvironmentGetWhite(env, limitAgxWhite, outputMaxValue);
}

void RendererSceneRender::EnvironmentSetTonemapAgxContrast(Core::Rid env, float agxContrast) {
    m_EnvironmentStorage.EnvironmentSetTonemapAgxContrast(env, agxContrast);
}

float RendererSceneRender::EnvironmentGetTonemapAgxContrast(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetTonemapAgxContrast(env);
}

RendererEnvironmentStorage::TonemapParameters
RendererSceneRender::EnvironmentGetTonemapParameters(Core::Rid env, bool limitAgxWhite, float outputMaxValue) const {
    return m_EnvironmentStorage.EnvironmentGetTonemapParameters(env, limitAgxWhite, outputMaxValue);
}

// Fog

void RendererSceneRender::EnvironmentSetFog(Core::Rid env, bool enable, const Color &lightColor, float lightEnergy,
                                            float sunScatter, float density, float height, float heightDensity,
                                            float aerialPerspective, float skyAffect, RSE::EnvironmentFogMode mode) {
    m_EnvironmentStorage.EnvironmentSetFog(env, enable, lightColor, lightEnergy, sunScatter, density, height,
                                           heightDensity, aerialPerspective, skyAffect, mode);
}

bool RendererSceneRender::EnvironmentGetFogEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogEnabled(env);
}

RSE::EnvironmentFogMode RendererSceneRender::EnvironmentGetFogMode(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogMode(env);
}

Color RendererSceneRender::EnvironmentGetFogLightColor(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogLightColor(env);
}

float RendererSceneRender::EnvironmentGetFogLightEnergy(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogLightEnergy(env);
}

float RendererSceneRender::EnvironmentGetFogSunScatter(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogSunScatter(env);
}

float RendererSceneRender::EnvironmentGetFogDensity(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogDensity(env);
}

float RendererSceneRender::EnvironmentGetFogSkyAffect(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogSkyAffect(env);
}

float RendererSceneRender::EnvironmentGetFogHeight(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogHeight(env);
}

float RendererSceneRender::EnvironmentGetFogHeightDensity(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogHeightDensity(env);
}

float RendererSceneRender::EnvironmentGetFogAerialPerspective(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogAerialPerspective(env);
}

// Depth Fog

void RendererSceneRender::EnvironmentSetFogDepth(Core::Rid env, float curve, float begin, float end) {
    m_EnvironmentStorage.EnvironmentSetFogDepth(env, curve, begin, end);
}

float RendererSceneRender::EnvironmentGetFogDepthCurve(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogDepthCurve(env);
}

float RendererSceneRender::EnvironmentGetFogDepthBegin(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogDepthBegin(env);
}

float RendererSceneRender::EnvironmentGetFogDepthEnd(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetFogDepthEnd(env);
}

// Volumetric Fog

void RendererSceneRender::EnvironmentSetVolumetricFog(Core::Rid env, bool enable, float density, const Color &albedo,
                                                      const Color &emission, float emissionEnergy, float anisotropy,
                                                      float length, float detailSpread, float giInject,
                                                      bool temporalReprojection, float temporalReprojectionAmount,
                                                      float ambientInject, float skyAffect) {
    m_EnvironmentStorage.EnvironmentSetVolumetricFog(env, enable, density, albedo, emission, emissionEnergy, anisotropy,
                                                     length, detailSpread, giInject, temporalReprojection,
                                                     temporalReprojectionAmount, ambientInject, skyAffect);
}

bool RendererSceneRender::EnvironmentGetVolumetricFogEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogEnabled(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogDensity(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogDensity(env);
}

Color RendererSceneRender::EnvironmentGetVolumetricFogScattering(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogScattering(env);
}

Color RendererSceneRender::EnvironmentGetVolumetricFogEmission(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogEmission(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogEmissionEnergy(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogEmissionEnergy(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogAnisotropy(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogAnisotropy(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogLength(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogLength(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogDetailSpread(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogDetailSpread(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogGiInject(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogGiInject(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogSkyAffect(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogSkyAffect(env);
}

bool RendererSceneRender::EnvironmentGetVolumetricFogTemporalReprojection(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogTemporalReprojection(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogTemporalReprojectionAmount(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogTemporalReprojectionAmount(env);
}

float RendererSceneRender::EnvironmentGetVolumetricFogAmbientInject(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetVolumetricFogAmbientInject(env);
}

// GLOW

void RendererSceneRender::EnvironmentSetGlow(Core::Rid env, bool enable, std::vector<float> levels, float intensity,
                                             float strength, float mix, float bloomThreshold,
                                             RSE::EnvironmentGlowBlendMode blendMode, float hdrBleedThreshold,
                                             float hdrBleedScale, float hdrLuminanceCap, float glowMapStrength,
                                             Core::Rid glowMap) {
    m_EnvironmentStorage.EnvironmentSetGlow(env, enable, std::move(levels), intensity, strength, mix, bloomThreshold,
                                            blendMode, hdrBleedThreshold, hdrBleedScale, hdrLuminanceCap,
                                            glowMapStrength, glowMap);
}

bool RendererSceneRender::EnvironmentGetGlowEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowEnabled(env);
}

std::vector<float> RendererSceneRender::EnvironmentGetGlowLevels(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowLevels(env);
}

float RendererSceneRender::EnvironmentGetGlowIntensity(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowIntensity(env);
}

float RendererSceneRender::EnvironmentGetGlowStrength(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowStrength(env);
}

float RendererSceneRender::EnvironmentGetGlowBloom(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowBloom(env);
}

float RendererSceneRender::EnvironmentGetGlowMix(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowMix(env);
}

RSE::EnvironmentGlowBlendMode RendererSceneRender::EnvironmentGetGlowBlendMode(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowBlendMode(env);
}

float RendererSceneRender::EnvironmentGetGlowHdrBleedThreshold(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowHdrBleedThreshold(env);
}

float RendererSceneRender::EnvironmentGetGlowHdrLuminanceCap(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowHdrLuminanceCap(env);
}

float RendererSceneRender::EnvironmentGetGlowHdrBleedScale(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowHdrBleedScale(env);
}

float RendererSceneRender::EnvironmentGetGlowMapStrength(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowMapStrength(env);
}

Core::Rid RendererSceneRender::EnvironmentGetGlowMap(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetGlowMap(env);
}

// SSR

void RendererSceneRender::EnvironmentSetSsr(Core::Rid env, bool enable, int maxSteps, float fadeInt, float fadeOut,
                                            float depthTolerance) {
    m_EnvironmentStorage.EnvironmentSetSsr(env, enable, maxSteps, fadeInt, fadeOut, depthTolerance);
}

bool RendererSceneRender::EnvironmentGetSsrEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsrEnabled(env);
}

int RendererSceneRender::EnvironmentGetSsrMaxSteps(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsrMaxSteps(env);
}

float RendererSceneRender::EnvironmentGetSsrFadeIn(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsrFadeIn(env);
}

float RendererSceneRender::EnvironmentGetSsrFadeOut(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsrFadeOut(env);
}

float RendererSceneRender::EnvironmentGetSsrDepthTolerance(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsrDepthTolerance(env);
}

// SSAO

void RendererSceneRender::EnvironmentSetSsao(Core::Rid env, bool enable, float radius, float intensity, float power,
                                             float detail, float horizon, float sharpness, float lightAffect,
                                             float aoChannelAffect) {
    m_EnvironmentStorage.EnvironmentSetSsao(env, enable, radius, intensity, power, detail, horizon, sharpness,
                                            lightAffect, aoChannelAffect);
}

bool RendererSceneRender::EnvironmentGetSsaoEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoEnabled(env);
}

float RendererSceneRender::EnvironmentGetSsaoRadius(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoRadius(env);
}

float RendererSceneRender::EnvironmentGetSsaoIntensity(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoIntensity(env);
}

float RendererSceneRender::EnvironmentGetSsaoPower(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoPower(env);
}

float RendererSceneRender::EnvironmentGetSsaoDetail(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoDetail(env);
}

float RendererSceneRender::EnvironmentGetSsaoHorizon(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoHorizon(env);
}

float RendererSceneRender::EnvironmentGetSsaoSharpness(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoSharpness(env);
}

float RendererSceneRender::EnvironmentGetSsaoDirectLightAffect(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoDirectLightAffect(env);
}

float RendererSceneRender::EnvironmentGetSsaoAoChannelAffect(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsaoAoChannelAffect(env);
}

// SSIL

void RendererSceneRender::EnvironmentSetSsil(Core::Rid env, bool enable, float radius, float intensity, float sharpness,
                                             float normalRejection) {
    m_EnvironmentStorage.EnvironmentSetSsil(env, enable, radius, intensity, sharpness, normalRejection);
}

bool RendererSceneRender::EnvironmentGetSsilEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsilEnabled(env);
}

float RendererSceneRender::EnvironmentGetSsilRadius(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsilRadius(env);
}

float RendererSceneRender::EnvironmentGetSsilIntensity(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsilIntensity(env);
}

float RendererSceneRender::EnvironmentGetSsilSharpness(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsilSharpness(env);
}

float RendererSceneRender::EnvironmentGetSsilNormalRejection(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSsilNormalRejection(env);
}

// SDFGI

void RendererSceneRender::EnvironmentSetSdfgi(Core::Rid env, bool enable, int cascades, float minCellSize,
                                              RSE::EnvironmentSDFGIYScale yScale, bool useOcclusion,
                                              float bounceFeedback, bool readSky, float energy, float normalBias,
                                              float probeBias) {
    m_EnvironmentStorage.EnvironmentSetSdfgi(env, enable, cascades, minCellSize, yScale, useOcclusion, bounceFeedback,
                                             readSky, energy, normalBias, probeBias);
}

bool RendererSceneRender::EnvironmentGetSdfgiEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiEnabled(env);
}

int RendererSceneRender::EnvironmentGetSdfgiCascades(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiCascades(env);
}

float RendererSceneRender::EnvironmentGetSdfgiMinCellSize(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiMinCellSize(env);
}

bool RendererSceneRender::EnvironmentGetSdfgiUseOcclusion(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiUseOcclusion(env);
}

float RendererSceneRender::EnvironmentGetSdfgiBounceFeedback(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiBounceFeedback(env);
}

bool RendererSceneRender::EnvironmentGetSdfgiReadSkyLight(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiReadSkyLight(env);
}

float RendererSceneRender::EnvironmentGetSdfgiEnergy(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiEnergy(env);
}

float RendererSceneRender::EnvironmentGetSdfgiNormalBias(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiNormalBias(env);
}

float RendererSceneRender::EnvironmentGetSdfgiProbeBias(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiProbeBias(env);
}

RSE::EnvironmentSDFGIYScale RendererSceneRender::EnvironmentGetSdfgiYScale(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetSdfgiYScale(env);
}

// Adjustment

void RendererSceneRender::EnvironmentSetAdjustment(Core::Rid env, bool enable, float brightness, float contrast,
                                                   float saturation, bool use1dColorCorrection,
                                                   Core::Rid colorCorrection) {
    m_EnvironmentStorage.EnvironmentSetAdjustment(env, enable, brightness, contrast, saturation, use1dColorCorrection,
                                                  colorCorrection);
}

bool RendererSceneRender::EnvironmentGetAdjustmentsEnabled(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAdjustmentsEnabled(env);
}

float RendererSceneRender::EnvironmentGetAdjustmentsBrightness(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAdjustmentsBrightness(env);
}

float RendererSceneRender::EnvironmentGetAdjustmentsContrast(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAdjustmentsContrast(env);
}

float RendererSceneRender::EnvironmentGetAdjustmentsSaturation(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetAdjustmentsSaturation(env);
}

bool RendererSceneRender::EnvironmentGetUse1dColorCorrection(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetUse1dColorCorrection(env);
}

Core::Rid RendererSceneRender::EnvironmentGetColorCorrection(Core::Rid env) const {
    return m_EnvironmentStorage.EnvironmentGetColorCorrection(env);
}

} // namespace Runic::Renderer::Detail
