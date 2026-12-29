// REN-6 (checkpoint 1, step 6, part 2): the scene renderer's interface and data, with no GPU code: Godot's
// environment, camera attributes and compositor storages (brought forward, D126), the scene render interface
// (renderer_scene_render: the camera data and the calls it forwards to the storages it holds), the geometry instance
// base (renderer_geometry_instance) and the frame's render data (render_data, render_data_rd).
#include "Rid.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Storage/RenderDataRd.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/RendererCompositorStorage.hpp"
#include "Storage/RendererEnvironmentStorage.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;

namespace {

constexpr const char *kForwardPlus = "forward_plus";
constexpr float kTolerance = 1e-5f;

// ---- The environment storage ----------------------------------------------------------------------------------------

TEST(EnvironmentStorage, ANewEnvironmentHasGodotsDefaults) {
    RendererEnvironmentStorage storage(kForwardPlus);
    const Core::Rid env = storage.EnvironmentAllocate();
    storage.EnvironmentInitialize(env);
    ASSERT_TRUE(storage.IsEnvironment(env));

    EXPECT_EQ(storage.EnvironmentGetBackground(env), RSE::ENV_BG_CLEAR_COLOR);
    EXPECT_FALSE(storage.EnvironmentGetSky(env).IsValid());
    EXPECT_EQ(storage.EnvironmentGetBgColor(env), Color(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetBgEnergyMultiplier(env), 1.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetBgIntensity(env), 1.0f);
    EXPECT_EQ(storage.EnvironmentGetAmbientSource(env), RSE::ENV_AMBIENT_SOURCE_BG);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetAmbientSkyContribution(env), 1.0f);
    EXPECT_EQ(storage.EnvironmentGetReflectionSource(env), RSE::ENV_REFLECTION_SOURCE_BG);
    EXPECT_EQ(storage.EnvironmentGetCameraFeedId(env), 0);
    EXPECT_EQ(storage.EnvironmentGetSkyOrientation(env), Math::Basis());

    // Environment() value-initializes the tonemapper Godot declares without a value: linear.
    EXPECT_EQ(storage.EnvironmentGetToneMapper(env), RSE::ENV_TONE_MAPPER_LINEAR);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetExposure(env), 1.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetTonemapAgxContrast(env), 1.25f);

    EXPECT_FALSE(storage.EnvironmentGetFogEnabled(env));
    EXPECT_EQ(storage.EnvironmentGetFogLightColor(env), Color(0.518f, 0.553f, 0.608f));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDensity(env), 0.01f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogSkyAffect(env), 1.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDepthCurve(env), 1.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDepthBegin(env), 10.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDepthEnd(env), 100.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetVolumetricFogGiInject(env), 1.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetVolumetricFogLength(env), 64.0f);
    EXPECT_TRUE(storage.EnvironmentGetVolumetricFogTemporalReprojection(env));

    EXPECT_FLOAT_EQ(storage.EnvironmentGetGlowIntensity(env), 0.3f);
    EXPECT_EQ(storage.EnvironmentGetGlowBlendMode(env), RSE::ENV_GLOW_BLEND_MODE_SCREEN);
    EXPECT_TRUE(storage.EnvironmentGetGlowLevels(env).empty());
    EXPECT_EQ(storage.EnvironmentGetSsrMaxSteps(env), 64);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetSsaoHorizon(env), 0.06f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetSsilRadius(env), 5.0f);
    EXPECT_EQ(storage.EnvironmentGetSdfgiCascades(env), 4);
    EXPECT_EQ(storage.EnvironmentGetSdfgiYScale(env), RSE::ENV_SDFGI_Y_SCALE_75_PERCENT);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetAdjustmentsBrightness(env), 1.0f);

    storage.EnvironmentFree(env);
    EXPECT_FALSE(storage.IsEnvironment(env));
}

TEST(EnvironmentStorage, SettersStoreWhatTheyAreGiven) {
    RendererEnvironmentStorage storage(kForwardPlus);
    const Core::Rid env = storage.EnvironmentAllocate();
    storage.EnvironmentInitialize(env);

    storage.EnvironmentSetBackground(env, RSE::ENV_BG_COLOR);
    storage.EnvironmentSetBgColor(env, Color(0.25f, 0.5f, 0.75f));
    storage.EnvironmentSetBgEnergy(env, 2.0f, 30000.0f);
    storage.EnvironmentSetAmbientLight(env, Color(0.1f, 0.2f, 0.3f), RSE::ENV_AMBIENT_SOURCE_COLOR, 0.5f);
    EXPECT_EQ(storage.EnvironmentGetBackground(env), RSE::ENV_BG_COLOR);
    EXPECT_EQ(storage.EnvironmentGetBgColor(env), Color(0.25f, 0.5f, 0.75f));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetBgEnergyMultiplier(env), 2.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetBgIntensity(env), 30000.0f);
    EXPECT_EQ(storage.EnvironmentGetAmbientLight(env), Color(0.1f, 0.2f, 0.3f));
    EXPECT_EQ(storage.EnvironmentGetAmbientSource(env), RSE::ENV_AMBIENT_SOURCE_COLOR);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetAmbientLightEnergy(env), 0.5f);
    // Godot's set_ambient_light defaults: no sky contribution, the background's reflection.
    EXPECT_FLOAT_EQ(storage.EnvironmentGetAmbientSkyContribution(env), 0.0f);
    EXPECT_EQ(storage.EnvironmentGetReflectionSource(env), RSE::ENV_REFLECTION_SOURCE_BG);

    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_FILMIC, 1.5f, 6.0f);
    EXPECT_EQ(storage.EnvironmentGetToneMapper(env), RSE::ENV_TONE_MAPPER_FILMIC);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetExposure(env), 1.5f);

    storage.EnvironmentSetFog(env, true, Color(1.0f, 0.0f, 0.0f), 2.0f, 0.5f, 0.02f, 3.0f, 0.1f, 0.25f, 0.75f,
                              RSE::ENV_FOG_MODE_DEPTH);
    EXPECT_TRUE(storage.EnvironmentGetFogEnabled(env));
    EXPECT_EQ(storage.EnvironmentGetFogMode(env), RSE::ENV_FOG_MODE_DEPTH);
    EXPECT_EQ(storage.EnvironmentGetFogLightColor(env), Color(1.0f, 0.0f, 0.0f));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogSunScatter(env), 0.5f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDensity(env), 0.02f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogHeight(env), 3.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogAerialPerspective(env), 0.25f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogSkyAffect(env), 0.75f);

    storage.EnvironmentSetSdfgi(env, true, 6, 0.4f, RSE::ENV_SDFGI_Y_SCALE_50_PERCENT, true, 0.25f, false, 2.0f, 1.5f,
                                1.2f);
    EXPECT_TRUE(storage.EnvironmentGetSdfgiEnabled(env));
    EXPECT_EQ(storage.EnvironmentGetSdfgiCascades(env), 6);
    EXPECT_EQ(storage.EnvironmentGetSdfgiYScale(env), RSE::ENV_SDFGI_Y_SCALE_50_PERCENT);
    EXPECT_FALSE(storage.EnvironmentGetSdfgiReadSkyLight(env));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetSdfgiProbeBias(env), 1.2f);
    storage.EnvironmentFree(env);
}

TEST(EnvironmentStorage, AMissingEnvironmentReadsGodotsFallbacks) {
    RendererEnvironmentStorage storage(kForwardPlus);
    const Core::Rid missing;

    // Where Godot's fallback differs from an environment's default.
    EXPECT_EQ(storage.EnvironmentGetCameraFeedId(missing), -1);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetTonemapAgxContrast(missing), 1.0f);
    EXPECT_EQ(storage.EnvironmentGetFogLightColor(missing), Color(0.5f, 0.6f, 0.7f));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDensity(missing), 0.001f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogSkyAffect(missing), 0.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDepthCurve(missing), 0.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDepthBegin(missing), 0.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDepthEnd(missing), 0.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetVolumetricFogGiInject(missing), 0.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetVolumetricFogSkyAffect(missing), 0.0f);

    // Where it is the default.
    EXPECT_EQ(storage.EnvironmentGetBackground(missing), RSE::ENV_BG_CLEAR_COLOR);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetBgEnergyMultiplier(missing), 1.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(missing, false, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetGlowMix(missing), 0.01f);
    EXPECT_TRUE(storage.EnvironmentGetSdfgiReadSkyLight(missing));
    const RendererEnvironmentStorage::TonemapParameters none =
        storage.EnvironmentGetTonemapParameters(missing, false, 1.0f);
    for (float parameter : none.tonemapperParams) {
        EXPECT_EQ(parameter, 0.0f);
    }

    // A setter on a missing environment does nothing.
    storage.EnvironmentSetFogDepth(missing, 2.0f, 3.0f, 4.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetFogDepthEnd(missing), 0.0f);
}

TEST(EnvironmentStorage, TheWhiteFollowsEachTonemapper) {
    RendererEnvironmentStorage storage(kForwardPlus);
    const Core::Rid env = storage.EnvironmentAllocate();
    storage.EnvironmentInitialize(env);

    // Linear: the output's maximum.
    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_LINEAR, 1.0f, 6.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(env, false, 2.5f), 2.5f);
    // Filmic and ACES: at least 1, whatever the output.
    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_FILMIC, 1.0f, 0.5f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(env, false, 4.0f), 1.0f);
    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_ACES, 1.0f, 6.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(env, false, 4.0f), 6.0f);
    // AgX: 2 when limited; at least 2, scaled by the output, when not.
    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_AGX, 1.0f, 1.5f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(env, true, 3.0f), 2.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(env, false, 3.0f), 6.0f);
    // Reinhard: never below the output's maximum.
    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_REINHARD, 1.0f, 2.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(env, false, 3.0f), 3.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetWhite(env, false, 1.0f), 2.0f);
    storage.EnvironmentFree(env);
}

TEST(EnvironmentStorage, TonemapParametersAreGodots) {
    RendererEnvironmentStorage storage(kForwardPlus);
    const Core::Rid env = storage.EnvironmentAllocate();
    storage.EnvironmentInitialize(env);

    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_REINHARD, 1.0f, 4.0f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetTonemapParameters(env, false, 1.0f).reinhard.whiteSquared, 16.0f);

    // The expected values are Godot's formulas computed apart, in float32 (and the AgX toe and slope with the
    // C library's double pow, which Godot's unqualified call takes).
    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_FILMIC, 1.0f, 2.0f);
    EXPECT_NEAR(storage.EnvironmentGetTonemapParameters(env, false, 1.0f).filmicAces.whiteTonemapped, 0.7285913f,
                kTolerance);
    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_ACES, 1.0f, 2.0f);
    EXPECT_NEAR(storage.EnvironmentGetTonemapParameters(env, false, 1.0f).filmicAces.whiteTonemapped, 0.89705366f,
                kTolerance);

    storage.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_AGX, 1.0f, 4.0f);
    const RendererEnvironmentStorage::TonemapParameters agx = storage.EnvironmentGetTonemapParameters(env, false, 1.0f);
    EXPECT_FLOAT_EQ(agx.agx.awpContrast, 1.25f);
    EXPECT_NEAR(agx.agx.awpToeA, 0.53411156f, kTolerance);
    EXPECT_NEAR(agx.agx.awpSlope, 1.025f, kTolerance); // the contrast times (1 - the crossover point)
    EXPECT_NEAR(agx.agx.awpW, 18.240498f, 1e-3f);
    // The shader reads the union as one vec4.
    EXPECT_EQ(agx.tonemapperParams[1], agx.agx.awpToeA);
    EXPECT_EQ(agx.tonemapperParams[3], agx.agx.awpW);
    storage.EnvironmentFree(env);
}

TEST(EnvironmentStorage, BrightnessGoesThroughTheSrgbTransferFunction) {
    RendererEnvironmentStorage storage(kForwardPlus);
    const Core::Rid env = storage.EnvironmentAllocate();
    storage.EnvironmentInitialize(env);

    storage.EnvironmentSetAdjustment(env, true, 0.5f, 1.1f, 0.9f, false, Core::Rid());
    EXPECT_TRUE(storage.EnvironmentGetAdjustmentsEnabled(env));
    EXPECT_NEAR(storage.EnvironmentGetAdjustmentsBrightness(env), 0.21404114f, kTolerance);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetAdjustmentsContrast(env), 1.1f);
    EXPECT_FLOAT_EQ(storage.EnvironmentGetAdjustmentsSaturation(env), 0.9f);

    storage.EnvironmentSetAdjustment(env, true, 0.02f, 1.0f, 1.0f, false, Core::Rid());
    EXPECT_NEAR(storage.EnvironmentGetAdjustmentsBrightness(env), 0.0015479876f, kTolerance);
    storage.EnvironmentFree(env);
}

TEST(EnvironmentStorage, GlowTakesExactlySevenLevels) {
    RendererEnvironmentStorage storage(kForwardPlus);
    const Core::Rid env = storage.EnvironmentAllocate();
    storage.EnvironmentInitialize(env);

    const std::vector<float> seven = {1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    storage.EnvironmentSetGlow(env, true, seven, 0.8f, 1.0f, 0.05f, 0.0f, RSE::ENV_GLOW_BLEND_MODE_ADDITIVE, 1.0f, 2.0f,
                               12.0f, 0.0f, Core::Rid());
    EXPECT_TRUE(storage.EnvironmentGetGlowEnabled(env));
    EXPECT_EQ(storage.EnvironmentGetGlowLevels(env), seven);
    EXPECT_EQ(storage.EnvironmentGetGlowBlendMode(env), RSE::ENV_GLOW_BLEND_MODE_ADDITIVE);

    // Any other count is refused, and nothing changes.
    storage.EnvironmentSetGlow(env, false, {1.0f, 2.0f}, 0.1f, 1.0f, 0.05f, 0.0f, RSE::ENV_GLOW_BLEND_MODE_MIX, 1.0f,
                               2.0f, 12.0f, 0.0f, Core::Rid());
    EXPECT_TRUE(storage.EnvironmentGetGlowEnabled(env));
    EXPECT_EQ(storage.EnvironmentGetGlowLevels(env), seven);
    storage.EnvironmentFree(env);
}

TEST(EnvironmentStorage, EffectsAnotherMethodLacksAreStillStored) {
    // Godot only warns, in debug builds, when the rendering method lacks an effect; it stores the setting anyway.
    RendererEnvironmentStorage storage("mobile");
    const Core::Rid env = storage.EnvironmentAllocate();
    storage.EnvironmentInitialize(env);
    for (int twice = 0; twice < 2; ++twice) { // the second warning is not printed
        storage.EnvironmentSetSsao(env, true, 2.0f, 1.0f, 1.5f, 0.5f, 0.06f, 0.98f, 0.0f, 0.0f);
        storage.EnvironmentSetVolumetricFog(env, true, 0.05f, Color(1.0f, 1.0f, 1.0f), Color(), 0.0f, 0.2f, 64.0f, 2.0f,
                                            1.0f, true, 0.9f, 0.0f, 1.0f);
    }
    EXPECT_TRUE(storage.EnvironmentGetSsaoEnabled(env));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetSsaoRadius(env), 2.0f);
    EXPECT_TRUE(storage.EnvironmentGetVolumetricFogEnabled(env));
    EXPECT_FLOAT_EQ(storage.EnvironmentGetVolumetricFogDensity(env), 0.05f);
    storage.EnvironmentFree(env);
}

// ---- The camera attributes ------------------------------------------------------------------------------------------

TEST(CameraAttributes, ExposureIsTheMultiplierTimesTheNormalization) {
    RendererCameraAttributes attributes(kForwardPlus);
    const Core::Rid camera = attributes.CameraAttributesAllocate();
    attributes.CameraAttributesInitialize(camera);
    ASSERT_TRUE(attributes.OwnsCameraAttributes(camera));

    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetExposureNormalizationFactor(camera), 1.0f);
    attributes.CameraAttributesSetExposure(camera, 3.0f, 0.5f);
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetExposureNormalizationFactor(camera), 1.5f);
    // Missing camera attributes read as no exposure change.
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetExposureNormalizationFactor(Core::Rid()), 1.0f);

    attributes.CameraAttributesFree(camera);
    EXPECT_FALSE(attributes.OwnsCameraAttributes(camera));
}

TEST(CameraAttributes, DepthOfFieldNeedsABlurredSideAndAnAmount) {
    RendererCameraAttributes attributes(kForwardPlus);
    const Core::Rid camera = attributes.CameraAttributesAllocate();
    attributes.CameraAttributesInitialize(camera);

    EXPECT_FALSE(attributes.CameraAttributesUsesDof(camera));
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetDofFarDistance(camera), 10.0f);
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetDofNearTransition(camera), 1.0f);
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetDofBlurAmount(camera), 0.1f);

    attributes.CameraAttributesSetDofBlur(camera, true, 20.0f, 4.0f, false, 2.0f, 1.0f, 0.2f);
    EXPECT_TRUE(attributes.CameraAttributesUsesDof(camera));
    EXPECT_TRUE(attributes.CameraAttributesGetDofFarEnabled(camera));
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetDofFarDistance(camera), 20.0f);
    attributes.CameraAttributesSetDofBlur(camera, true, 20.0f, 4.0f, false, 2.0f, 1.0f, 0.0f);
    EXPECT_FALSE(attributes.CameraAttributesUsesDof(camera));
    EXPECT_FALSE(attributes.CameraAttributesUsesDof(Core::Rid()));
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetDofFarDistance(Core::Rid()), 0.0f);

    // The quality, bokeh shape and jitter are every camera's.
    EXPECT_EQ(attributes.CameraAttributesGetDofBlurQuality(), RSE::DOF_BLUR_QUALITY_MEDIUM);
    EXPECT_EQ(attributes.CameraAttributesGetDofBlurBokehShape(), RSE::DOF_BOKEH_HEXAGON);
    attributes.CameraAttributesSetDofBlurQuality(RSE::DOF_BLUR_QUALITY_HIGH, true);
    attributes.CameraAttributesSetDofBlurBokehShape(RSE::DOF_BOKEH_CIRCLE);
    EXPECT_EQ(attributes.CameraAttributesGetDofBlurQuality(), RSE::DOF_BLUR_QUALITY_HIGH);
    EXPECT_TRUE(attributes.CameraAttributesGetDofBlurUseJitter());
    EXPECT_EQ(attributes.CameraAttributesGetDofBlurBokehShape(), RSE::DOF_BOKEH_CIRCLE);
    attributes.CameraAttributesFree(camera);
}

TEST(CameraAttributes, TurningAutoExposureOnGivesANewVersion) {
    RendererCameraAttributes attributes(kForwardPlus);
    const Core::Rid first = attributes.CameraAttributesAllocate();
    attributes.CameraAttributesInitialize(first);
    const Core::Rid second = attributes.CameraAttributesAllocate();
    attributes.CameraAttributesInitialize(second);

    EXPECT_EQ(attributes.CameraAttributesGetAutoExposureVersion(first), 0u);
    EXPECT_FALSE(attributes.CameraAttributesUsesAutoExposure(first));
    // Godot's counter starts at 2 and is incremented first.
    attributes.CameraAttributesSetAutoExposure(first, true, 100.0f, 400.0f, 0.5f, 0.4f);
    EXPECT_EQ(attributes.CameraAttributesGetAutoExposureVersion(first), 3u);
    EXPECT_TRUE(attributes.CameraAttributesUsesAutoExposure(first));
    EXPECT_FLOAT_EQ(attributes.CameraAttributesGetAutoExposureMaxSensitivity(first), 400.0f);
    // Changing it while on keeps the version; turning it off and on again gives a new one.
    attributes.CameraAttributesSetAutoExposure(first, true, 50.0f, 800.0f, 1.0f, 1.0f);
    EXPECT_EQ(attributes.CameraAttributesGetAutoExposureVersion(first), 3u);
    attributes.CameraAttributesSetAutoExposure(second, true, 50.0f, 800.0f, 1.0f, 1.0f);
    EXPECT_EQ(attributes.CameraAttributesGetAutoExposureVersion(second), 4u);
    attributes.CameraAttributesSetAutoExposure(first, false, 50.0f, 800.0f, 1.0f, 1.0f);
    attributes.CameraAttributesSetAutoExposure(first, true, 50.0f, 800.0f, 1.0f, 1.0f);
    EXPECT_EQ(attributes.CameraAttributesGetAutoExposureVersion(first), 5u);
    EXPECT_EQ(attributes.CameraAttributesGetAutoExposureVersion(Core::Rid()), 0u);
    attributes.CameraAttributesFree(first);
    attributes.CameraAttributesFree(second);
}

// ---- The compositor storage -----------------------------------------------------------------------------------------

TEST(CompositorStorage, CountsTheEnabledEffectsThatNeedMotionVectors) {
    RendererCompositorStorage storage;
    const Core::Rid effect = storage.CompositorEffectAllocate();
    storage.CompositorEffectInitialize(effect);
    ASSERT_TRUE(storage.IsCompositorEffect(effect));
    EXPECT_TRUE(storage.CompositorEffectGetEnabled(effect));
    EXPECT_EQ(storage.CompositorEffectGetCallbackType(effect), RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE);
    EXPECT_EQ(storage.GetNumCompositorEffectsWithMotionVectors(), 0);

    storage.CompositorEffectSetFlag(effect, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS, true);
    EXPECT_TRUE(storage.CompositorEffectGetFlag(effect, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS));
    EXPECT_EQ(storage.GetNumCompositorEffectsWithMotionVectors(), 1);
    storage.CompositorEffectSetFlag(effect, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS, true); // no change
    EXPECT_EQ(storage.GetNumCompositorEffectsWithMotionVectors(), 1);
    storage.CompositorEffectSetEnabled(effect, false);
    EXPECT_EQ(storage.GetNumCompositorEffectsWithMotionVectors(), 0);
    // A disabled effect's flag is not counted until it is enabled.
    storage.CompositorEffectSetFlag(effect, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_ROUGHNESS, true);
    storage.CompositorEffectSetEnabled(effect, true);
    EXPECT_EQ(storage.GetNumCompositorEffectsWithMotionVectors(), 1);
    EXPECT_TRUE(storage.CompositorEffectGetFlag(effect, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_ROUGHNESS));

    storage.CompositorEffectFree(effect);
    EXPECT_EQ(storage.GetNumCompositorEffectsWithMotionVectors(), 0);
    EXPECT_FALSE(storage.IsCompositorEffect(effect));
}

TEST(CompositorStorage, ACompositorListsItsEffectsByTypeAndState) {
    RendererCompositorStorage storage;
    std::vector<Core::Rid> effects;
    for (int i = 0; i < 3; ++i) {
        effects.push_back(storage.CompositorEffectAllocate());
        storage.CompositorEffectInitialize(effects.back());
    }
    int calls = 0;
    RSE::CompositorEffectCallbackType calledWith = RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_MAX;
    storage.CompositorEffectSetCallback(effects[1], RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_SKY,
                                        [&](RSE::CompositorEffectCallbackType type, const RenderData *) {
                                            ++calls;
                                            calledWith = type;
                                        });
    storage.CompositorEffectSetEnabled(effects[2], false);

    const Core::Rid compositor = storage.CompositorAllocate();
    storage.CompositorInitialize(compositor);
    ASSERT_TRUE(storage.IsCompositor(compositor));
    // What is not an effect is left out.
    storage.CompositorSetCompositorEffects(compositor, {effects[0], compositor, effects[1], effects[2]});

    EXPECT_EQ(storage.CompositorGetCompositorEffects(compositor, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_ANY, false),
              (std::vector<Core::Rid>{effects[0], effects[1], effects[2]}));
    EXPECT_EQ(storage.CompositorGetCompositorEffects(compositor), (std::vector<Core::Rid>{effects[0], effects[1]}));
    EXPECT_EQ(storage.CompositorGetCompositorEffects(compositor, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_SKY),
              (std::vector<Core::Rid>{effects[1]}));

    const CompositorEffectCallback callback = storage.CompositorEffectGetCallback(effects[1]);
    ASSERT_TRUE(callback);
    callback(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_SKY, nullptr);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(calledWith, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_SKY);
    EXPECT_FALSE(storage.CompositorEffectGetCallback(effects[0]));

    // A freed effect leaves the compositors that ran it.
    storage.CompositorEffectFree(effects[0]);
    EXPECT_EQ(storage.CompositorGetCompositorEffects(compositor, RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_ANY, false),
              (std::vector<Core::Rid>{effects[1], effects[2]}));
    EXPECT_TRUE(storage.CompositorGetCompositorEffects(Core::Rid()).empty());
    storage.CompositorEffectFree(effects[1]);
    storage.CompositorEffectFree(effects[2]);
    storage.CompositorFree(compositor);
}

// ---- The scene render interface -------------------------------------------------------------------------------------

// The interface with its renderer's part left empty: what is tested is the part Godot's interface implements.
class InterfaceOnly final : public RendererSceneRender {
  public:
    InterfaceOnly() : RendererSceneRender(kForwardPlus) {}

    RenderGeometryInstance *GeometryInstanceCreate(Core::Rid) override { return nullptr; }
    void GeometryInstanceFree(RenderGeometryInstance *) override {}
    std::uint32_t GeometryInstanceGetPairMask() override { return 0; }
    std::uint32_t GetMaxLightsTotal() override { return 0; }
    std::uint32_t GetMaxLightsPerMesh() override { return 0; }
    void MeshGeneratePipelines(Core::Rid, bool) override {}
    std::uint32_t GetPipelineCompilations(RSE::PipelineSource) override { return 0; }
    void SdfgiUpdate(const std::shared_ptr<RenderSceneBuffers> &, Core::Rid, const Math::Vec3 &) override {}
    int SdfgiGetPendingRegionCount(const std::shared_ptr<RenderSceneBuffers> &) const override { return 0; }
    Math::AABB SdfgiGetPendingRegionBounds(const std::shared_ptr<RenderSceneBuffers> &, int) const override {
        return {};
    }
    std::uint32_t SdfgiGetPendingRegionCascade(const std::shared_ptr<RenderSceneBuffers> &, int) const override {
        return 0;
    }
    Core::Rid SkyAllocate() override { return {}; }
    void SkyInitialize(Core::Rid) override {}
    void SkySetRadianceSize(Core::Rid, int) override {}
    void SkySetMode(Core::Rid, RSE::SkyMode) override {}
    void SkySetMaterial(Core::Rid, Core::Rid) override {}
    Core::Image SkyBakePanorama(Core::Rid, float, bool, const Math::IVec2 &) override { return {}; }
    void EnvironmentSetVolumetricFogVolumeSize(int, int) override {}
    void EnvironmentSetVolumetricFogFilterActive(bool) override {}
    void EnvironmentGlowSetUseBicubicUpscale(bool) override {}
    void EnvironmentSetSsrHalfSize(bool) override {}
    void EnvironmentSetSsrRoughnessQuality(RSE::EnvironmentSSRRoughnessQuality) override {}
    void EnvironmentSetSsaoQuality(RSE::EnvironmentSSAOQuality, bool, float, int, float, float) override {}
    void EnvironmentSetSsilQuality(RSE::EnvironmentSSILQuality, bool, float, int, float, float) override {}
    void EnvironmentSetSdfgiRayCount(RSE::EnvironmentSDFGIRayCount) override {}
    void EnvironmentSetSdfgiFramesToConverge(RSE::EnvironmentSDFGIFramesToConverge) override {}
    void EnvironmentSetSdfgiFramesToUpdateLight(RSE::EnvironmentSDFGIFramesToUpdateLight) override {}
    Core::Image EnvironmentBakePanorama(Core::Rid, bool, const Math::IVec2 &) override { return {}; }
    void PositionalSoftShadowFilterSetQuality(RSE::ShadowQuality) override {}
    void DirectionalSoftShadowFilterSetQuality(RSE::ShadowQuality) override {}
    Core::Rid FogVolumeInstanceCreate(Core::Rid) override { return {}; }
    void FogVolumeInstanceSetTransform(Core::Rid, const Math::Mat4 &) override {}
    void FogVolumeInstanceSetActive(Core::Rid, bool) override {}
    Core::Rid FogVolumeInstanceGetVolume(Core::Rid) const override { return {}; }
    Math::Vec3 FogVolumeInstanceGetPosition(Core::Rid) const override { return Math::Vec3(0.0f); }
    Core::Rid VoxelGiInstanceCreate(Core::Rid) override { return {}; }
    void VoxelGiInstanceSetTransformToData(Core::Rid, const Math::Mat4 &) override {}
    bool VoxelGiNeedsUpdate(Core::Rid) const override { return false; }
    void VoxelGiUpdate(Core::Rid, bool, const std::vector<Core::Rid> &,
                       const std::vector<RenderGeometryInstance *> &) override {}
    void VoxelGiSetQuality(RSE::VoxelGIQuality) override {}
    void RenderScene(const std::shared_ptr<RenderSceneBuffers> &, const CameraData *, const CameraData *,
                     const std::vector<RenderGeometryInstance *> &, const std::vector<Core::Rid> &,
                     const std::vector<Core::Rid> &, const std::vector<Core::Rid> &, const std::vector<Core::Rid> &,
                     const std::vector<Core::Rid> &, const std::vector<Core::Rid> &, Core::Rid, Core::Rid, Core::Rid,
                     Core::Rid, Core::Rid, Core::Rid, Core::Rid, int, float, const RenderShadowData *, int,
                     const RenderSDFGIData *, int, float, const RenderSDFGIUpdateData *,
                     RenderingServerTypes::RenderInfo *) override {}
    void RenderMaterial(const Math::Mat4 &, const Math::Mat4 &, bool, const std::vector<RenderGeometryInstance *> &,
                        Core::Rid, const Math::Rect2i &) override {}
    void RenderParticleColliderHeightfield(Core::Rid, const Math::Mat4 &,
                                           const std::vector<RenderGeometryInstance *> &) override {}
    void SetScenePass(std::uint64_t) override {}
    void SetTime(double, double) override {}
    void SetDebugDrawMode(RSE::ViewportDebugDraw) override {}
    std::shared_ptr<RenderSceneBuffers> RenderBuffersCreate() override { return nullptr; }
    void GiSetUseHalfResolution(bool) override {}
    void ScreenSpaceRoughnessLimiterSetActive(bool, float, float) override {}
    bool ScreenSpaceRoughnessLimiterIsActive() const override { return false; }
    void SubSurfaceScatteringSetQuality(RSE::SubSurfaceScatteringQuality) override {}
    void SubSurfaceScatteringSetScale(float, float) override {}
    std::vector<Core::Image> BakeRenderUv2(Core::Rid, const std::vector<Core::Rid> &, const Math::IVec2 &) override {
        return {};
    }
    std::vector<std::uint8_t> BakeRenderAreaLightAtlas(const std::vector<Core::Rid> &, const std::vector<Math::Rect> &,
                                                       const Math::IVec2 &, int) override {
        return {};
    }
    bool Free(Core::Rid) override { return false; }
    void SdfgiSetDebugProbeSelect(const Math::Vec3 &, const Math::Vec3 &) override {}
    void DecalsSetFilter(RSE::DecalFilter) override {}
    void LightProjectorsSetFilter(RSE::LightProjectorFilter) override {}
    void LightmapsSetBicubicFilter(bool) override {}
    void MaterialSetUseDebanding(bool) override {}
    void Update() override {}
};

TEST(SceneRenderInterface, ForwardsTheEnvironmentAndCompositorCallsToItsStorages) {
    InterfaceOnly scene;
    const Core::Rid env = scene.EnvironmentAllocate();
    scene.EnvironmentInitialize(env);
    ASSERT_TRUE(scene.IsEnvironment(env));
    ASSERT_TRUE(scene.GetEnvironmentStorage().IsEnvironment(env));

    scene.EnvironmentSetBackground(env, RSE::ENV_BG_COLOR);
    scene.EnvironmentSetBgColor(env, Color(0.2f, 0.4f, 0.6f));
    scene.EnvironmentSetTonemap(env, RSE::ENV_TONE_MAPPER_REINHARD, 1.0f, 3.0f);
    EXPECT_EQ(scene.GetEnvironmentStorage().EnvironmentGetBackground(env), RSE::ENV_BG_COLOR);
    EXPECT_EQ(scene.EnvironmentGetBgColor(env), Color(0.2f, 0.4f, 0.6f));
    EXPECT_FLOAT_EQ(scene.EnvironmentGetTonemapParameters(env, false, 1.0f).reinhard.whiteSquared, 9.0f);
    scene.EnvironmentSetGlow(env, true, std::vector<float>(RSE::MAX_GLOW_LEVELS, 1.0f), 0.5f, 1.0f, 0.05f, 0.0f,
                             RSE::ENV_GLOW_BLEND_MODE_SOFTLIGHT, 1.0f, 2.0f, 12.0f, 0.0f, Core::Rid());
    EXPECT_EQ(scene.GetEnvironmentStorage().EnvironmentGetGlowLevels(env).size(), std::size_t(RSE::MAX_GLOW_LEVELS));
    scene.EnvironmentFree(env);
    EXPECT_FALSE(scene.IsEnvironment(env));

    const Core::Rid effect = scene.CompositorEffectAllocate();
    scene.CompositorEffectInitialize(effect);
    scene.CompositorEffectSetFlag(effect, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS, true);
    EXPECT_EQ(scene.GetCompositorStorage().GetNumCompositorEffectsWithMotionVectors(), 1);
    const Core::Rid compositor = scene.CompositorAllocate();
    scene.CompositorInitialize(compositor);
    scene.CompositorSetCompositorEffects(compositor, {effect});
    EXPECT_EQ(scene.GetCompositorStorage().CompositorGetCompositorEffects(compositor),
              (std::vector<Core::Rid>{effect}));
    scene.CompositorEffectFree(effect);
    EXPECT_FALSE(scene.IsCompositorEffect(effect));
    scene.CompositorFree(compositor);
    EXPECT_FALSE(scene.IsCompositor(compositor));
}

TEST(SceneRenderInterface, ACameraIsOneViewWithTheMainProjection) {
    RendererSceneRender::CameraData camera;
    Math::Mat4 transform(1.0f);
    transform[3] = Math::Vec4(1.0f, 2.0f, 3.0f, 1.0f);
    Math::Mat4 projection(1.0f);
    projection[0][0] = 2.0f;
    camera.SetCamera(transform, projection, false, true, Math::Vec2(0.25f, -0.5f), 7.0f);

    EXPECT_EQ(camera.viewCount, 1u);
    EXPECT_FALSE(camera.isOrthogonal);
    EXPECT_TRUE(camera.vaspect);
    EXPECT_EQ(camera.mainTransform, transform);
    EXPECT_EQ(camera.mainProjection, projection);
    EXPECT_EQ(camera.viewOffset[0], Math::Mat4(1.0f));
    EXPECT_EQ(camera.viewProjection[0], projection);
    EXPECT_EQ(camera.taaJitter, Math::Vec2(0.25f, -0.5f));
    EXPECT_FLOAT_EQ(camera.taaFrameCount, 7.0f);
    EXPECT_EQ(camera.visibleLayers, RendererSceneRender::CameraData::kAllVisibleLayers);
    EXPECT_EQ(int(RendererSceneRender::MAX_RENDER_VIEWS), 2);
    EXPECT_EQ(int(RendererSceneRender::MAX_DIRECTIONAL_LIGHTS), 8);
}

// ---- The geometry instance base -------------------------------------------------------------------------------------

// The base with the parts a renderer adds left empty, counting what marks it dirty.
class CountingInstance final : public RenderGeometryInstanceBase {
  public:
    CountingInstance() { data = std::make_unique<Data>(); }

    int dirtyMarks = 0;
    void MarkDirty() override { ++dirtyMarks; }

    void SetUseLightmap(Core::Rid, const Math::Rect &, int) override {}
    void SetLightmapCapture(const Color *) override {}
    void ClearLightInstances() override {}
    void PairLightInstance(const Core::Rid, RSE::LightType, std::uint32_t) override {}
    void PairReflectionProbeInstances(const Core::Rid *, std::uint32_t) override {}
    void PairDecalInstances(const Core::Rid *, std::uint32_t) override {}
    void PairVoxelGiInstances(const Core::Rid *, std::uint32_t) override {}
    void SetSoftshadowProjectorPairing(bool, bool) override {}
};

Math::Mat4 Scaled(float x, float y, float z) {
    Math::Mat4 m(1.0f);
    m[0][0] = x;
    m[1][1] = y;
    m[2][2] = z;
    return m;
}

TEST(GeometryInstance, TheTransformGivesTheMirrorTheScaleAndTheLodScale) {
    CountingInstance instance;
    const Math::AABB box{Math::Vec3(-1.0f), Math::Vec3(2.0f)};
    const Math::AABB moved{Math::Vec3(4.0f), Math::Vec3(2.0f)};

    instance.SetTransform(Scaled(2.0f, 2.0f, 2.0f), box, moved);
    EXPECT_FALSE(instance.mirror);
    EXPECT_FALSE(instance.nonUniformScale);
    EXPECT_FLOAT_EQ(instance.lodModelScale, 2.0f);
    EXPECT_EQ(instance.GetAabb().position, box.position);
    EXPECT_EQ(instance.transformedAabb.position, moved.position);
    EXPECT_EQ(instance.GetTransform(), Scaled(2.0f, 2.0f, 2.0f));
    // The transform does not mark the instance dirty: the renderer reads it each frame.
    EXPECT_EQ(instance.dirtyMarks, 0);

    instance.SetTransform(Scaled(-1.0f, 1.0f, 1.0f), box, moved);
    EXPECT_TRUE(instance.mirror);
    EXPECT_FALSE(instance.nonUniformScale); // the absolute scale is uniform

    instance.SetTransform(Scaled(1.0f, 1.0f, 0.9995f), box, moved);
    EXPECT_FALSE(instance.nonUniformScale); // within Godot's 0.999 ratio
    instance.SetTransform(Scaled(1.0f, 3.0f, 0.5f), box, moved);
    EXPECT_TRUE(instance.nonUniformScale);
    EXPECT_FLOAT_EQ(instance.lodModelScale, 3.0f);
}

TEST(GeometryInstance, SettersMarkWhatGodotsMark) {
    CountingInstance instance;
    instance.SetSkeleton(Core::Rid());
    EXPECT_EQ(instance.dirtyMarks, 1);
    EXPECT_TRUE(instance.data->dirtyDependencies);

    instance.data->dirtyDependencies = false;
    instance.SetMeshInstance(Core::Rid());
    instance.SetUseBakedLight(true);
    instance.SetUseDynamicGi(true);
    instance.SetCastDoubleSidedShadows(true);
    instance.SetInstanceShaderUniformsOffset(16);
    EXPECT_EQ(instance.dirtyMarks, 6);
    EXPECT_FALSE(instance.data->dirtyDependencies); // none of these change the dependencies
    EXPECT_TRUE(instance.data->useBakedLight);
    EXPECT_EQ(instance.shaderUniformsOffset, 16);

    instance.SetSurfaceMaterials({Core::Rid(), Core::Rid()});
    EXPECT_EQ(instance.dirtyMarks, 7);
    EXPECT_TRUE(instance.data->dirtyDependencies);
    EXPECT_EQ(instance.data->surfaceMaterials.size(), 2u);

    // What the renderer reads each frame marks nothing.
    instance.SetLodBias(2.0f);
    instance.SetLayerMask(5);
    instance.SetPivotData(1.5f, false);
    instance.SetFadeRange(true, 1.0f, 2.0f, true, 10.0f, 20.0f);
    instance.SetParentFadeAlpha(0.5f);
    EXPECT_EQ(instance.dirtyMarks, 7);
    EXPECT_FLOAT_EQ(instance.lodBias, 2.0f);
    EXPECT_EQ(instance.layerMask, 5u);
    EXPECT_FLOAT_EQ(instance.sortingOffset, 1.5f);
    EXPECT_FALSE(instance.useAabbCenter);
    EXPECT_TRUE(instance.fadeFar);
    EXPECT_FLOAT_EQ(instance.fadeFarEnd, 20.0f);
    EXPECT_FLOAT_EQ(instance.parentFadeAlpha, 0.5f);
}

TEST(GeometryInstance, TransparencyIsTheForcedAlphasComplement) {
    CountingInstance instance;
    EXPECT_EQ(instance.shaderUniformsOffset, RenderGeometryInstanceBase::kNoShaderUniforms);
    EXPECT_FLOAT_EQ(instance.forceAlpha, 1.0f);
    instance.SetTransparency(0.25f);
    EXPECT_FLOAT_EQ(instance.forceAlpha, 0.75f);
    instance.SetTransparency(-1.0f);
    EXPECT_FLOAT_EQ(instance.forceAlpha, 1.0f);
    instance.SetTransparency(2.0f);
    EXPECT_FLOAT_EQ(instance.forceAlpha, 0.0f);
}

// ---- The render data ------------------------------------------------------------------------------------------------

TEST(RenderData, TheRdFrameDataAnswersForItsFields) {
    RenderDataRd data;
    RenderSceneDataRd sceneData;
    Core::RidOwner<int> owner;
    const Core::Rid environment = owner.MakeRid(1);
    const Core::Rid cameraAttributes = owner.MakeRid(2);
    data.sceneData = &sceneData;
    data.environment = environment;
    data.cameraAttributes = cameraAttributes;

    const RenderData &asCallbacksSeeIt = data;
    EXPECT_EQ(asCallbacksSeeIt.GetRenderSceneData(), &sceneData);
    EXPECT_EQ(asCallbacksSeeIt.GetEnvironment(), environment);
    EXPECT_EQ(asCallbacksSeeIt.GetCameraAttributes(), cameraAttributes);
    EXPECT_EQ(asCallbacksSeeIt.GetRenderSceneBuffers(), nullptr);
    EXPECT_FLOAT_EQ(data.windowOutputMaxValue, 1.0f);
    EXPECT_EQ(data.renderInfo, nullptr);

    RenderingServerTypes::RenderInfo info;
    for (const auto &type : info.info) {
        for (int value : type) {
            EXPECT_EQ(value, 0);
        }
    }
    owner.Free(environment);
    owner.Free(cameraAttributes);
}

} // namespace
