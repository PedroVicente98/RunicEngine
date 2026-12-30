/**************************************************************************/
/*  render_scene_data_rd.cpp                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_scene_data_rd.cpp; rewritten in Runic types.

// Godot's RenderSceneDataRD: the camera and the views with the depth correction and the TAA jitter, and the uniform
// buffer update_ubo fills (D117). Contract: RenderSceneDataRd.hpp.

#include "Storage/RenderSceneDataRd.hpp"

#include "Device/ErrorChecks.hpp"
#include "Device/RenderingDevice.hpp"
#include "Scene/RendererSceneRenderRd.hpp"
#include "Scene/SceneMath.hpp"
#include "Storage/RendererCameraAttributes.hpp"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "render scene data";

constexpr std::uint32_t kNoSceneDataFlags = 0;
// An eye offset's w.
constexpr float kOffsetW = 0.0f;
// The unshaded view mode's ambient light: its color and energy.
constexpr float kUnshadedAmbient = 1.0f;
// The alpha multiplier of an opaque pass a motion pass follows, and of every other pass.
constexpr float kMotionPassAlphaMultiplier = 0.0f;
constexpr float kNoAlphaMultiplier = 1.0f;
// The ambient energy of the clear color (no environment).
constexpr float kClearColorAmbientEnergy = 1.0f;
// The exposure normalizations without camera attributes, and an emissive one not set (render_material sets one).
constexpr float kDefaultExposureNormalization = 1.0f;
constexpr float kUnsetExposureNormalization = 0.0f;
// A fog depth end not set: the fog ends at z_far. The fog's begin stays this short of its end.
constexpr float kUnsetFogDepthEnd = 0.0f;
constexpr float kFogDepthBeginMargin = 0.001f;
// The lowest baked exposure the IBL exposure normalization divides by.
constexpr float kMinBakedExposure = 0.001f;
// The previous frame's projection is always flipped.
constexpr bool kMotionVectorsFlipY = true;
// reflection_probe_is_interior: the light storage comes with checkpoint 3; until then no Rid is a reflection probe
// instance, so none is interior.
constexpr bool kReflectionProbeIsInterior = false;
// sky_get_baked_exposure: the sky comes with checkpoint 4; until then no Rid is a sky, and Godot's answer for one that
// is not is 1.0.
constexpr float kSkyBakedExposure = 1.0f;

} // namespace

Math::Mat4 RenderSceneDataRd::GetCamTransform() const { return camTransform; }

Math::Mat4 RenderSceneDataRd::GetCamProjection() const {
    Math::Mat4 correction = DepthCorrection(flipY);
    AddJitterOffset(correction, taaJitter);

    return correction * camProjection;
}

std::uint32_t RenderSceneDataRd::GetViewCount() const { return viewCount; }

Math::Vec3 RenderSceneDataRd::GetViewEyeOffset(std::uint32_t view) const {
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(view, viewCount, Math::Vec3(0.0f));

    return viewEyeOffset[view];
}

Math::Mat4 RenderSceneDataRd::GetViewProjection(std::uint32_t view) const {
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(view, viewCount, Math::Mat4(1.0f));

    Math::Mat4 correction = DepthCorrection(flipY);
    AddJitterOffset(correction, taaJitter);

    return correction * viewProjection[view];
}

BufferId RenderSceneDataRd::CreateUniformBuffer(RenderingDevice &device) {
    return device.UniformBufferCreate(sizeof(UboData));
}

void RenderSceneDataRd::UpdateUbo(RendererSceneRenderRd &renderSceneRender, RenderingDevice &device,
                                  BufferId uniformBuffer, RSE::ViewportDebugDraw debugMode, Core::Rid env,
                                  Core::Rid reflectionProbeInstance, Core::Rid cameraAttributes, bool pancakeShadows,
                                  const Math::IVec2 &screenSize, const Math::Vec2 &viewportSize,
                                  const Color &defaultBgColor, float luminanceMultiplier, bool opaqueRenderBuffers,
                                  bool applyAlphaMultiplier) {
    RendererSceneRenderRd *renderSceneRenderRd = &renderSceneRender;
    RendererCameraAttributes &cameraAttributesStorage = renderSceneRenderRd->GetCameraAttributes();

    UboData uboData;
    std::memset(&uboData, 0, sizeof(UboData));

    // just for easy access..
    Ubo &ubo = uboData.ubo;
    Ubo &prevUbo = uboData.prevUbo;

    Math::Mat4 correction = DepthCorrection(flipY);
    AddJitterOffset(correction, taaJitter);
    Math::Mat4 projection = correction * camProjection;

    // store camera into ubo
    StoreCamera(projection, ubo.projectionMatrix);
    StoreCamera(Math::Inverse(projection), ubo.invProjectionMatrix);
    StoreTransformTransposed3x4(camTransform, ubo.invViewMatrix);
    StoreTransformTransposed3x4(AffineInverse(camTransform), ubo.viewMatrix);

    // REAL_T_IS_DOUBLE's split_double: Runic builds Godot's single-precision math.

    for (std::uint32_t v = 0; v < viewCount; v++) {
        projection = correction * viewProjection[v];
        StoreCamera(projection, ubo.projectionMatrixView[v]);
        StoreCamera(Math::Inverse(projection), ubo.invProjectionMatrixView[v]);

        ubo.eyeOffset[v][0] = viewEyeOffset[v].x;
        ubo.eyeOffset[v][1] = viewEyeOffset[v].y;
        ubo.eyeOffset[v][2] = viewEyeOffset[v].z;
        ubo.eyeOffset[v][3] = kOffsetW;
    }

    StoreTransform(mainCamTransform, ubo.mainCamInvViewMatrix);

    ubo.taaJitter[0] = taaJitter.x;
    ubo.taaJitter[1] = taaJitter.y;
    ubo.taaFrameCount = taaFrameCount;

    ubo.zFar = zFar;
    ubo.zNear = zNear;

    ubo.flags = kNoSceneDataFlags;

    ubo.flags |= pancakeShadows ? std::uint32_t(SCENE_DATA_FLAGS_USE_PANCAKE_SHADOWS) : kNoSceneDataFlags;

    StoreSoftShadowKernel(renderSceneRenderRd->DirectionalPenumbraShadowKernelGet(),
                          ubo.directionalPenumbraShadowKernel);
    StoreSoftShadowKernel(renderSceneRenderRd->DirectionalSoftShadowKernelGet(), ubo.directionalSoftShadowKernel);
    StoreSoftShadowKernel(renderSceneRenderRd->PenumbraShadowKernelGet(), ubo.penumbraShadowKernel);
    StoreSoftShadowKernel(renderSceneRenderRd->SoftShadowKernelGet(), ubo.softShadowKernel);
    ubo.cameraVisibleLayers = cameraVisibleLayers;
    ubo.passAlphaMultiplier =
        opaqueRenderBuffers && applyAlphaMultiplier ? kMotionPassAlphaMultiplier : kNoAlphaMultiplier;

    ubo.viewportSize[0] = viewportSize.x;
    ubo.viewportSize[1] = viewportSize.y;

    Math::Vec2 screenPixelSize = Math::Vec2(1.0f, 1.0f) / Math::Vec2(screenSize);
    ubo.screenPixelSize[0] = screenPixelSize.x;
    ubo.screenPixelSize[1] = screenPixelSize.y;

    ubo.shadowAtlasPixelSize[0] = shadowAtlasPixelSize.x;
    ubo.shadowAtlasPixelSize[1] = shadowAtlasPixelSize.y;

    ubo.directionalShadowPixelSize[0] = directionalShadowPixelSize.x;
    ubo.directionalShadowPixelSize[1] = directionalShadowPixelSize.y;

    ubo.radiancePixelSize = radiancePixelSize;
    ubo.radianceBorderSize = radianceBorderSize;

    ubo.reflectionAtlasBorderSize[0] = reflectionAtlasBorderSize.x;
    ubo.reflectionAtlasBorderSize[1] = reflectionAtlasBorderSize.y;

    ubo.time = time;

    ubo.directionalLightCount = directionalLightCount;
    ubo.dualParaboloidSide = dualParaboloidSide;
    ubo.opaquePrepassThreshold = opaquePrepassThreshold;
    ubo.flags |= materialUv2Mode ? std::uint32_t(SCENE_DATA_FLAGS_USE_UV2_MATERIAL) : kNoSceneDataFlags;
    ubo.flags |= shadowPass ? std::uint32_t(SCENE_DATA_FLAGS_IN_SHADOW_PASS) : kNoSceneDataFlags;

    if (debugMode == RSE::VIEWPORT_DEBUG_DRAW_UNSHADED) {
        ubo.flags |= SCENE_DATA_FLAGS_USE_AMBIENT_LIGHT;
        ubo.ambientLightColorEnergy[0] = kUnshadedAmbient;
        ubo.ambientLightColorEnergy[1] = kUnshadedAmbient;
        ubo.ambientLightColorEnergy[2] = kUnshadedAmbient;
        ubo.ambientLightColorEnergy[3] = kUnshadedAmbient;
    } else if (env.IsValid()) {
        RSE::EnvironmentBG envBg = renderSceneRenderRd->EnvironmentGetBackground(env);
        RSE::EnvironmentAmbientSource ambientSrc = renderSceneRenderRd->EnvironmentGetAmbientSource(env);

        float bgEnergyMultiplier = renderSceneRenderRd->EnvironmentGetBgEnergyMultiplier(env);

        ubo.ambientLightColorEnergy[3] = bgEnergyMultiplier;

        ubo.ambientColorSkyMix = renderSceneRenderRd->EnvironmentGetAmbientSkyContribution(env);

        // ambient
        if (ambientSrc == RSE::ENV_AMBIENT_SOURCE_BG &&
            (envBg == RSE::ENV_BG_CLEAR_COLOR || envBg == RSE::ENV_BG_COLOR)) {
            Color color =
                envBg == RSE::ENV_BG_CLEAR_COLOR ? defaultBgColor : renderSceneRenderRd->EnvironmentGetBgColor(env);
            color = color.SrgbToLinear();

            ubo.ambientLightColorEnergy[0] = color.r * bgEnergyMultiplier;
            ubo.ambientLightColorEnergy[1] = color.g * bgEnergyMultiplier;
            ubo.ambientLightColorEnergy[2] = color.b * bgEnergyMultiplier;
            ubo.flags |= SCENE_DATA_FLAGS_USE_AMBIENT_LIGHT;
        } else {
            float energy = renderSceneRenderRd->EnvironmentGetAmbientLightEnergy(env);
            Color color = renderSceneRenderRd->EnvironmentGetAmbientLight(env);
            color = color.SrgbToLinear();
            ubo.ambientLightColorEnergy[0] = color.r * energy;
            ubo.ambientLightColorEnergy[1] = color.g * energy;
            ubo.ambientLightColorEnergy[2] = color.b * energy;

            bool useAmbientCubemap = (ambientSrc == RSE::ENV_AMBIENT_SOURCE_BG && envBg == RSE::ENV_BG_SKY) ||
                                     ambientSrc == RSE::ENV_AMBIENT_SOURCE_SKY;
            bool useAmbientLight = useAmbientCubemap || ambientSrc == RSE::ENV_AMBIENT_SOURCE_COLOR;
            ubo.flags |= useAmbientCubemap ? std::uint32_t(SCENE_DATA_FLAGS_USE_AMBIENT_CUBEMAP) : kNoSceneDataFlags;
            ubo.flags |= useAmbientLight ? std::uint32_t(SCENE_DATA_FLAGS_USE_AMBIENT_LIGHT) : kNoSceneDataFlags;
        }

        // specular
        RSE::EnvironmentReflectionSource refSrc = renderSceneRenderRd->EnvironmentGetReflectionSource(env);
        if ((refSrc == RSE::ENV_REFLECTION_SOURCE_BG && envBg == RSE::ENV_BG_SKY) ||
            refSrc == RSE::ENV_REFLECTION_SOURCE_SKY) {
            ubo.flags |= SCENE_DATA_FLAGS_USE_REFLECTION_CUBEMAP;
        } else if ((refSrc == RSE::ENV_REFLECTION_SOURCE_BG && envBg == RSE::ENV_BG_COLOR) ||
                   (refSrc == RSE::ENV_REFLECTION_SOURCE_BG && envBg == RSE::ENV_BG_CLEAR_COLOR)) {
            ubo.flags |= SCENE_DATA_FLAGS_USE_REFLECTION_COLOR;

            Color color =
                envBg == RSE::ENV_BG_CLEAR_COLOR ? defaultBgColor : renderSceneRenderRd->EnvironmentGetBgColor(env);
            color = color.SrgbToLinear();
            // Color's operator*: every channel scaled.
            color = Color(color.r * bgEnergyMultiplier, color.g * bgEnergyMultiplier, color.b * bgEnergyMultiplier,
                          color.a * bgEnergyMultiplier);

            ubo.reflectionColor[0] = color.r;
            ubo.reflectionColor[1] = color.g;
            ubo.reflectionColor[2] = color.b;
        }

        if ((ubo.flags & SCENE_DATA_FLAGS_USE_AMBIENT_CUBEMAP) ||
            (ubo.flags & SCENE_DATA_FLAGS_USE_REFLECTION_CUBEMAP)) {
            Math::Basis skyTransform = renderSceneRenderRd->EnvironmentGetSkyOrientation(env);
            skyTransform = skyTransform.Inverse() * Math::Basis::FromMat3(Math::Mat3(camTransform));
            StoreTransform3x3(skyTransform.ToMat3(), ubo.radianceInverseXform);
        }

        ubo.flags |= renderSceneRenderRd->EnvironmentGetFogEnabled(env) ? std::uint32_t(SCENE_DATA_FLAGS_USE_FOG)
                                                                        : kNoSceneDataFlags;
        ubo.fogDensity = renderSceneRenderRd->EnvironmentGetFogDensity(env);
        ubo.fogHeight = renderSceneRenderRd->EnvironmentGetFogHeight(env);
        ubo.fogHeightDensity = renderSceneRenderRd->EnvironmentGetFogHeightDensity(env);
        ubo.fogAerialPerspective = renderSceneRenderRd->EnvironmentGetFogAerialPerspective(env);

        ubo.fogDepthCurve = renderSceneRenderRd->EnvironmentGetFogDepthCurve(env);
        ubo.fogDepthEnd = renderSceneRenderRd->EnvironmentGetFogDepthEnd(env) > kUnsetFogDepthEnd
                              ? renderSceneRenderRd->EnvironmentGetFogDepthEnd(env)
                              : ubo.zFar;
        ubo.fogDepthBegin =
            std::min(renderSceneRenderRd->EnvironmentGetFogDepthBegin(env), ubo.fogDepthEnd - kFogDepthBeginMargin);

        Color fogColor = renderSceneRenderRd->EnvironmentGetFogLightColor(env).SrgbToLinear();
        float fogEnergy = renderSceneRenderRd->EnvironmentGetFogLightEnergy(env);

        ubo.fogLightColor[0] = fogColor.r * fogEnergy;
        ubo.fogLightColor[1] = fogColor.g * fogEnergy;
        ubo.fogLightColor[2] = fogColor.b * fogEnergy;

        ubo.fogSunScatter = renderSceneRenderRd->EnvironmentGetFogSunScatter(env);
    } else {
        if (!(reflectionProbeInstance.IsValid() && kReflectionProbeIsInterior)) {
            ubo.flags |= SCENE_DATA_FLAGS_USE_AMBIENT_LIGHT;
            Color clearColor = defaultBgColor;
            clearColor = clearColor.SrgbToLinear();
            ubo.ambientLightColorEnergy[0] = clearColor.r;
            ubo.ambientLightColorEnergy[1] = clearColor.g;
            ubo.ambientLightColorEnergy[2] = clearColor.b;
            ubo.ambientLightColorEnergy[3] = kClearColorAmbientEnergy;
        }
    }

    if (cameraAttributes.IsValid()) {
        ubo.emissiveExposureNormalization =
            cameraAttributesStorage.CameraAttributesGetExposureNormalizationFactor(cameraAttributes);
        ubo.iblExposureNormalization = kDefaultExposureNormalization;
        if (env.IsValid()) {
            Core::Rid skyRid = renderSceneRenderRd->EnvironmentGetSky(env);
            if (skyRid.IsValid()) {
                float currentExposure =
                    cameraAttributesStorage.CameraAttributesGetExposureNormalizationFactor(cameraAttributes) *
                    renderSceneRenderRd->EnvironmentGetBgIntensity(env) / luminanceMultiplier;
                ubo.iblExposureNormalization = currentExposure / std::max(kMinBakedExposure, kSkyBakedExposure);
            }
        }
    } else if (emissiveExposureNormalization > kUnsetExposureNormalization) {
        // This branch is triggered when using render_material().
        // Emissive is set outside the function.
        ubo.emissiveExposureNormalization = emissiveExposureNormalization;
        // IBL isn't used don't set it.
    } else {
        ubo.emissiveExposureNormalization = kDefaultExposureNormalization;
        ubo.iblExposureNormalization = kDefaultExposureNormalization;
    }

    bool roughnessLimiterEnabled = opaqueRenderBuffers && renderSceneRenderRd->ScreenSpaceRoughnessLimiterIsActive();
    ubo.flags |= roughnessLimiterEnabled ? std::uint32_t(SCENE_DATA_FLAGS_USE_ROUGHNESS_LIMITER) : kNoSceneDataFlags;
    ubo.roughnessLimiterAmount = renderSceneRenderRd->ScreenSpaceRoughnessLimiterGetAmount();
    ubo.roughnessLimiterLimit = renderSceneRenderRd->ScreenSpaceRoughnessLimiterGetLimit();

    if (calculateMotionVectors) {
        // Q : Should we make a complete copy or should we define a separate UBO with just the components we need?
        std::memcpy(&prevUbo, &ubo, sizeof(Ubo));

        Math::Mat4 prevCorrection = DepthCorrection(kMotionVectorsFlipY);
        AddJitterOffset(prevCorrection, prevTaaJitter);
        Math::Mat4 prevProjection = prevCorrection * prevCamProjection;

        // store camera into ubo
        StoreCamera(prevProjection, prevUbo.projectionMatrix);
        StoreCamera(Math::Inverse(prevProjection), prevUbo.invProjectionMatrix);
        StoreTransformTransposed3x4(prevCamTransform, prevUbo.invViewMatrix);
        StoreTransformTransposed3x4(AffineInverse(prevCamTransform), prevUbo.viewMatrix);

        // REAL_T_IS_DOUBLE's split_double: Runic builds Godot's single-precision math.

        for (std::uint32_t v = 0; v < viewCount; v++) {
            // Godot's: this frame's view projection, not prev_view_projection (P73).
            prevProjection = prevCorrection * viewProjection[v];
            StoreCamera(prevProjection, prevUbo.projectionMatrixView[v]);
            StoreCamera(Math::Inverse(prevProjection), prevUbo.invProjectionMatrixView[v]);
        }
        prevUbo.taaJitter[0] = prevTaaJitter.x;
        prevUbo.taaJitter[1] = prevTaaJitter.y;
        prevUbo.time -= timeStep;
    }

    m_UniformBuffer = uniformBuffer;
    if (!device.BufferUpdate(m_UniformBuffer, kBufferStart, sizeof(UboData), &ubo)) {
        RUNIC_ERR_PRINT("the scene data's uniform buffer was not updated");
    }
}

BufferId RenderSceneDataRd::GetUniformBuffer() const { return m_UniformBuffer; }

} // namespace Runic::Renderer::Detail
