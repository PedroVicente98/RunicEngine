#pragma once
/**************************************************************************/
/*  renderer_scene_render.h                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_render.h, servers/rendering/rendering_server_types.h (RenderInfo); rewritten in Runic types.

// Godot's RendererSceneRender, the interface a scene renderer implements for the scene cull and the viewport: its
// geometry instances, pipelines, sky, fog volumes, voxel GI, the frame (render_scene with the camera data, the culled
// instances and lights, the shadows and the GI regions), the material and heightfield passes and its settings; with
// the environment and compositor storages it holds, whose calls it forwards (D126). The RD scene renderer and the
// forward renderer implement it (step 6, part 4); the scene cull (checkpoint 2) and the viewport (part 5) drive it.
// Godot's set_multiview_camera, which only XR's stereo views call, is not ported: XR is excluded (the parity table's
// XR row). Godot's RenderingServerTypes::RenderInfo, what render_scene counts, comes with it under its name. The
// storages, which Godot reaches through their singletons, are reached through the scene renderer here (D58). A Godot
// Transform3D and Projection are Math::Mat4s, its Size2i a Math::IVec2, its Rect2i a Math::Rect2i, its Ref a
// std::shared_ptr and its Ref<Image> a Core::Image (D96), its PagedArray, TypedArray and LocalVector std::vectors, its
// PackedByteArray a std::vector of bytes. Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Basis.hpp"
#include "Color.hpp"
#include "Image.hpp"
#include "Math.hpp"
#include "Rect.hpp"
#include "Rect2i.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "Storage/RenderSceneBuffers.hpp"
#include "Storage/RendererCompositorStorage.hpp"
#include "Storage/RendererEnvironmentStorage.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

namespace RenderingServerTypes {

struct RenderInfo {
    int info[RSE::VIEWPORT_RENDER_INFO_TYPE_MAX][RSE::VIEWPORT_RENDER_INFO_MAX] = {};
};

} // namespace RenderingServerTypes

class RendererSceneRender {
  private:
    RendererEnvironmentStorage m_EnvironmentStorage;
    RendererCompositorStorage m_CompositorStorage;

  public:
    enum { MAX_DIRECTIONAL_LIGHTS = 8, MAX_DIRECTIONAL_LIGHT_CASCADES = 4, MAX_RENDER_VIEWS = 2 };

    // Godot's environment storage reads the rendering method for its warnings (RendererEnvironmentStorage.hpp).
    explicit RendererSceneRender(std::string renderingMethod);

    // Godot reaches the two storages through their singletons (D58).
    RendererEnvironmentStorage &GetEnvironmentStorage() { return m_EnvironmentStorage; }
    const RendererEnvironmentStorage &GetEnvironmentStorage() const { return m_EnvironmentStorage; }
    RendererCompositorStorage &GetCompositorStorage() { return m_CompositorStorage; }
    const RendererCompositorStorage &GetCompositorStorage() const { return m_CompositorStorage; }

    /* Geometry Instance */

    virtual RenderGeometryInstance *GeometryInstanceCreate(Core::Rid base) = 0;
    virtual void GeometryInstanceFree(RenderGeometryInstance *geometryInstance) = 0;
    virtual std::uint32_t GeometryInstanceGetPairMask() = 0;

    /* Lights matched up to Geometry Instances */
    virtual std::uint32_t GetMaxLightsTotal() = 0;
    virtual std::uint32_t GetMaxLightsPerMesh() = 0;

    /* PIPELINES */

    virtual void MeshGeneratePipelines(Core::Rid mesh, bool backgroundCompilation) = 0;
    virtual std::uint32_t GetPipelineCompilations(RSE::PipelineSource source) = 0;

    /* SDFGI UPDATE */

    virtual void SdfgiUpdate(const std::shared_ptr<RenderSceneBuffers> &renderBuffers, Core::Rid environment,
                             const Math::Vec3 &worldPosition) = 0;
    virtual int SdfgiGetPendingRegionCount(const std::shared_ptr<RenderSceneBuffers> &renderBuffers) const = 0;
    virtual Math::AABB SdfgiGetPendingRegionBounds(const std::shared_ptr<RenderSceneBuffers> &renderBuffers,
                                                   int region) const = 0;
    virtual std::uint32_t SdfgiGetPendingRegionCascade(const std::shared_ptr<RenderSceneBuffers> &renderBuffers,
                                                       int region) const = 0;

    /* SKY API */

    virtual Core::Rid SkyAllocate() = 0;
    virtual void SkyInitialize(Core::Rid rid) = 0;

    virtual void SkySetRadianceSize(Core::Rid sky, int radianceSize) = 0;
    virtual void SkySetMode(Core::Rid sky, RSE::SkyMode samples) = 0;
    virtual void SkySetMaterial(Core::Rid sky, Core::Rid material) = 0;
    virtual Core::Image SkyBakePanorama(Core::Rid sky, float energy, bool bakeIrradiance, const Math::IVec2 &size) = 0;

    /* COMPOSITOR EFFECT API */

    Core::Rid CompositorEffectAllocate();
    void CompositorEffectInitialize(Core::Rid rid);
    void CompositorEffectFree(Core::Rid rid);

    bool IsCompositorEffect(Core::Rid effect) const;
    void CompositorEffectSetEnabled(Core::Rid effect, bool enabled);
    void CompositorEffectSetCallback(Core::Rid effect, RSE::CompositorEffectCallbackType callbackType,
                                     const CompositorEffectCallback &callback);
    void CompositorEffectSetFlag(Core::Rid effect, RSE::CompositorEffectFlags flag, bool set);

    /* COMPOSITOR API */

    Core::Rid CompositorAllocate();
    void CompositorInitialize(Core::Rid rid);
    void CompositorFree(Core::Rid rid);

    bool IsCompositor(Core::Rid compositor) const;

    void CompositorSetCompositorEffects(Core::Rid compositor, const std::vector<Core::Rid> &effects);

    /* ENVIRONMENT API */

    Core::Rid EnvironmentAllocate();
    void EnvironmentInitialize(Core::Rid rid);
    void EnvironmentFree(Core::Rid rid);
    bool IsEnvironment(Core::Rid environment) const;

    // Background
    void EnvironmentSetBackground(Core::Rid env, RSE::EnvironmentBG bg);
    void EnvironmentSetSky(Core::Rid env, Core::Rid sky);
    void EnvironmentSetSkyCustomFov(Core::Rid env, float scale);
    void EnvironmentSetSkyOrientation(Core::Rid env, const Math::Basis &orientation);
    void EnvironmentSetBgColor(Core::Rid env, const Color &color);
    void EnvironmentSetBgEnergy(Core::Rid env, float multiplier, float intensity);
    void EnvironmentSetCanvasMaxLayer(Core::Rid env, int maxLayer);
    void EnvironmentSetAmbientLight(Core::Rid env, const Color &color,
                                    RSE::EnvironmentAmbientSource ambient = RSE::ENV_AMBIENT_SOURCE_BG,
                                    float energy = 1.0f, float skyContribution = 0.0f,
                                    RSE::EnvironmentReflectionSource reflectionSource = RSE::ENV_REFLECTION_SOURCE_BG);
    void EnvironmentSetCameraFeedId(Core::Rid env, int cameraFeedId);
    RSE::EnvironmentBG EnvironmentGetBackground(Core::Rid env) const;
    Core::Rid EnvironmentGetSky(Core::Rid env) const;
    float EnvironmentGetSkyCustomFov(Core::Rid env) const;
    Math::Basis EnvironmentGetSkyOrientation(Core::Rid env) const;
    Color EnvironmentGetBgColor(Core::Rid env) const;
    float EnvironmentGetBgEnergyMultiplier(Core::Rid env) const;
    float EnvironmentGetBgIntensity(Core::Rid env) const;
    int EnvironmentGetCanvasMaxLayer(Core::Rid env) const;
    RSE::EnvironmentAmbientSource EnvironmentGetAmbientSource(Core::Rid env) const;
    Color EnvironmentGetAmbientLight(Core::Rid env) const;
    float EnvironmentGetAmbientLightEnergy(Core::Rid env) const;
    float EnvironmentGetAmbientSkyContribution(Core::Rid env) const;
    RSE::EnvironmentReflectionSource EnvironmentGetReflectionSource(Core::Rid env) const;
    int EnvironmentGetCameraFeedId(Core::Rid env) const;

    // Tonemap
    void EnvironmentSetTonemap(Core::Rid env, RSE::EnvironmentToneMapper toneMapper, float exposure, float white);
    RSE::EnvironmentToneMapper EnvironmentGetToneMapper(Core::Rid env) const;
    float EnvironmentGetExposure(Core::Rid env) const;
    float EnvironmentGetWhite(Core::Rid env, bool limitAgxWhite, float outputMaxValue) const;
    void EnvironmentSetTonemapAgxContrast(Core::Rid env, float agxContrast);
    float EnvironmentGetTonemapAgxContrast(Core::Rid env) const;
    RendererEnvironmentStorage::TonemapParameters EnvironmentGetTonemapParameters(Core::Rid env, bool limitAgxWhite,
                                                                                  float outputMaxValue) const;

    // Fog
    void EnvironmentSetFog(Core::Rid env, bool enable, const Color &lightColor, float lightEnergy, float sunScatter,
                           float density, float height, float heightDensity, float aerialPerspective, float skyAffect,
                           RSE::EnvironmentFogMode mode);
    bool EnvironmentGetFogEnabled(Core::Rid env) const;
    RSE::EnvironmentFogMode EnvironmentGetFogMode(Core::Rid env) const;
    Color EnvironmentGetFogLightColor(Core::Rid env) const;
    float EnvironmentGetFogLightEnergy(Core::Rid env) const;
    float EnvironmentGetFogSunScatter(Core::Rid env) const;
    float EnvironmentGetFogDensity(Core::Rid env) const;
    float EnvironmentGetFogSkyAffect(Core::Rid env) const;
    float EnvironmentGetFogHeight(Core::Rid env) const;
    float EnvironmentGetFogHeightDensity(Core::Rid env) const;
    float EnvironmentGetFogAerialPerspective(Core::Rid env) const;

    // Depth Fog
    void EnvironmentSetFogDepth(Core::Rid env, float curve, float begin, float end);
    float EnvironmentGetFogDepthCurve(Core::Rid env) const;
    float EnvironmentGetFogDepthBegin(Core::Rid env) const;
    float EnvironmentGetFogDepthEnd(Core::Rid env) const;

    // Volumetric Fog
    void EnvironmentSetVolumetricFog(Core::Rid env, bool enable, float density, const Color &albedo,
                                     const Color &emission, float emissionEnergy, float anisotropy, float length,
                                     float detailSpread, float giInject, bool temporalReprojection,
                                     float temporalReprojectionAmount, float ambientInject, float skyAffect);
    bool EnvironmentGetVolumetricFogEnabled(Core::Rid env) const;
    float EnvironmentGetVolumetricFogDensity(Core::Rid env) const;
    Color EnvironmentGetVolumetricFogScattering(Core::Rid env) const;
    Color EnvironmentGetVolumetricFogEmission(Core::Rid env) const;
    float EnvironmentGetVolumetricFogEmissionEnergy(Core::Rid env) const;
    float EnvironmentGetVolumetricFogAnisotropy(Core::Rid env) const;
    float EnvironmentGetVolumetricFogLength(Core::Rid env) const;
    float EnvironmentGetVolumetricFogDetailSpread(Core::Rid env) const;
    float EnvironmentGetVolumetricFogGiInject(Core::Rid env) const;
    float EnvironmentGetVolumetricFogSkyAffect(Core::Rid env) const;
    bool EnvironmentGetVolumetricFogTemporalReprojection(Core::Rid env) const;
    float EnvironmentGetVolumetricFogTemporalReprojectionAmount(Core::Rid env) const;
    float EnvironmentGetVolumetricFogAmbientInject(Core::Rid env) const;
    virtual void EnvironmentSetVolumetricFogVolumeSize(int size, int depth) = 0;
    virtual void EnvironmentSetVolumetricFogFilterActive(bool enable) = 0;

    // GLOW
    void EnvironmentSetGlow(Core::Rid env, bool enable, std::vector<float> levels, float intensity, float strength,
                            float mix, float bloomThreshold, RSE::EnvironmentGlowBlendMode blendMode,
                            float hdrBleedThreshold, float hdrBleedScale, float hdrLuminanceCap, float glowMapStrength,
                            Core::Rid glowMap);
    bool EnvironmentGetGlowEnabled(Core::Rid env) const;
    std::vector<float> EnvironmentGetGlowLevels(Core::Rid env) const;
    float EnvironmentGetGlowIntensity(Core::Rid env) const;
    float EnvironmentGetGlowStrength(Core::Rid env) const;
    float EnvironmentGetGlowBloom(Core::Rid env) const;
    float EnvironmentGetGlowMix(Core::Rid env) const;
    RSE::EnvironmentGlowBlendMode EnvironmentGetGlowBlendMode(Core::Rid env) const;
    float EnvironmentGetGlowHdrBleedThreshold(Core::Rid env) const;
    float EnvironmentGetGlowHdrLuminanceCap(Core::Rid env) const;
    float EnvironmentGetGlowHdrBleedScale(Core::Rid env) const;
    float EnvironmentGetGlowMapStrength(Core::Rid env) const;
    Core::Rid EnvironmentGetGlowMap(Core::Rid env) const;
    virtual void EnvironmentGlowSetUseBicubicUpscale(bool enable) = 0;

    // SSR
    void EnvironmentSetSsr(Core::Rid env, bool enable, int maxSteps, float fadeInt, float fadeOut,
                           float depthTolerance);
    bool EnvironmentGetSsrEnabled(Core::Rid env) const;
    int EnvironmentGetSsrMaxSteps(Core::Rid env) const;
    float EnvironmentGetSsrFadeIn(Core::Rid env) const;
    float EnvironmentGetSsrFadeOut(Core::Rid env) const;
    float EnvironmentGetSsrDepthTolerance(Core::Rid env) const;
    virtual void EnvironmentSetSsrHalfSize(bool halfSize) = 0;
    virtual void EnvironmentSetSsrRoughnessQuality(RSE::EnvironmentSSRRoughnessQuality quality) = 0;

    // SSAO
    void EnvironmentSetSsao(Core::Rid env, bool enable, float radius, float intensity, float power, float detail,
                            float horizon, float sharpness, float lightAffect, float aoChannelAffect);
    bool EnvironmentGetSsaoEnabled(Core::Rid env) const;
    float EnvironmentGetSsaoRadius(Core::Rid env) const;
    float EnvironmentGetSsaoIntensity(Core::Rid env) const;
    float EnvironmentGetSsaoPower(Core::Rid env) const;
    float EnvironmentGetSsaoDetail(Core::Rid env) const;
    float EnvironmentGetSsaoHorizon(Core::Rid env) const;
    float EnvironmentGetSsaoSharpness(Core::Rid env) const;
    float EnvironmentGetSsaoDirectLightAffect(Core::Rid env) const;
    float EnvironmentGetSsaoAoChannelAffect(Core::Rid env) const;
    virtual void EnvironmentSetSsaoQuality(RSE::EnvironmentSSAOQuality quality, bool halfSize, float adaptiveTarget,
                                           int blurPasses, float fadeoutFrom, float fadeoutTo) = 0;

    // SSIL
    void EnvironmentSetSsil(Core::Rid env, bool enable, float radius, float intensity, float sharpness,
                            float normalRejection);
    bool EnvironmentGetSsilEnabled(Core::Rid env) const;
    float EnvironmentGetSsilRadius(Core::Rid env) const;
    float EnvironmentGetSsilIntensity(Core::Rid env) const;
    float EnvironmentGetSsilSharpness(Core::Rid env) const;
    float EnvironmentGetSsilNormalRejection(Core::Rid env) const;
    virtual void EnvironmentSetSsilQuality(RSE::EnvironmentSSILQuality quality, bool halfSize, float adaptiveTarget,
                                           int blurPasses, float fadeoutFrom, float fadeoutTo) = 0;

    // SDFGI
    void EnvironmentSetSdfgi(Core::Rid env, bool enable, int cascades, float minCellSize,
                             RSE::EnvironmentSDFGIYScale yScale, bool useOcclusion, float bounceFeedback, bool readSky,
                             float energy, float normalBias, float probeBias);
    bool EnvironmentGetSdfgiEnabled(Core::Rid env) const;
    int EnvironmentGetSdfgiCascades(Core::Rid env) const;
    float EnvironmentGetSdfgiMinCellSize(Core::Rid env) const;
    bool EnvironmentGetSdfgiUseOcclusion(Core::Rid env) const;
    float EnvironmentGetSdfgiBounceFeedback(Core::Rid env) const;
    bool EnvironmentGetSdfgiReadSkyLight(Core::Rid env) const;
    float EnvironmentGetSdfgiEnergy(Core::Rid env) const;
    float EnvironmentGetSdfgiNormalBias(Core::Rid env) const;
    float EnvironmentGetSdfgiProbeBias(Core::Rid env) const;
    RSE::EnvironmentSDFGIYScale EnvironmentGetSdfgiYScale(Core::Rid env) const;
    virtual void EnvironmentSetSdfgiRayCount(RSE::EnvironmentSDFGIRayCount rayCount) = 0;
    virtual void EnvironmentSetSdfgiFramesToConverge(RSE::EnvironmentSDFGIFramesToConverge frames) = 0;
    virtual void EnvironmentSetSdfgiFramesToUpdateLight(RSE::EnvironmentSDFGIFramesToUpdateLight update) = 0;

    // Adjustment
    void EnvironmentSetAdjustment(Core::Rid env, bool enable, float brightness, float contrast, float saturation,
                                  bool use1dColorCorrection, Core::Rid colorCorrection);
    bool EnvironmentGetAdjustmentsEnabled(Core::Rid env) const;
    float EnvironmentGetAdjustmentsBrightness(Core::Rid env) const;
    float EnvironmentGetAdjustmentsContrast(Core::Rid env) const;
    float EnvironmentGetAdjustmentsSaturation(Core::Rid env) const;
    bool EnvironmentGetUse1dColorCorrection(Core::Rid env) const;
    Core::Rid EnvironmentGetColorCorrection(Core::Rid env) const;
    virtual Core::Image EnvironmentBakePanorama(Core::Rid env, bool bakeIrradiance, const Math::IVec2 &size) = 0;

    virtual void PositionalSoftShadowFilterSetQuality(RSE::ShadowQuality quality) = 0;
    virtual void DirectionalSoftShadowFilterSetQuality(RSE::ShadowQuality quality) = 0;

    virtual Core::Rid FogVolumeInstanceCreate(Core::Rid fogVolume) = 0;
    virtual void FogVolumeInstanceSetTransform(Core::Rid fogVolumeInstance, const Math::Mat4 &transform) = 0;
    virtual void FogVolumeInstanceSetActive(Core::Rid fogVolumeInstance, bool active) = 0;
    virtual Core::Rid FogVolumeInstanceGetVolume(Core::Rid fogVolumeInstance) const = 0;
    virtual Math::Vec3 FogVolumeInstanceGetPosition(Core::Rid fogVolumeInstance) const = 0;

    virtual Core::Rid VoxelGiInstanceCreate(Core::Rid voxelGi) = 0;
    virtual void VoxelGiInstanceSetTransformToData(Core::Rid probe, const Math::Mat4 &xform) = 0;
    virtual bool VoxelGiNeedsUpdate(Core::Rid probe) const = 0;
    virtual void VoxelGiUpdate(Core::Rid probe, bool updateLightInstances, const std::vector<Core::Rid> &lightInstances,
                               const std::vector<RenderGeometryInstance *> &dynamicObjects) = 0;

    virtual void VoxelGiSetQuality(RSE::VoxelGIQuality quality) = 0;

    struct RenderShadowData {
        Core::Rid light;
        int pass = 0;
        std::vector<RenderGeometryInstance *> instances;
    };

    struct RenderSDFGIData {
        int region = 0;
        std::vector<RenderGeometryInstance *> instances;
    };

    // Godot leaves the fields with no value uninitialized; they start at zero here.
    struct RenderSDFGIUpdateData {
        bool updateStatic = false;
        std::uint32_t staticCascadeCount = 0;
        std::uint32_t *staticCascadeIndices = nullptr;
        std::vector<Core::Rid> *staticPositionalLights = nullptr;

        const std::vector<Core::Rid> *directionalLights = nullptr;
        const Core::Rid *positionalLightInstances = nullptr;
        std::uint32_t positionalLightCount = 0;
    };

    // Godot leaves the flags uninitialized until set_camera; they start at zero here.
    struct CameraData {
        static constexpr std::uint32_t kAllVisibleLayers = 0xFFFFFFFF;

        // flags
        std::uint32_t viewCount = 0;
        bool isOrthogonal = false;
        std::uint32_t visibleLayers = 0;
        bool vaspect = false;

        // Main/center projection
        Math::Mat4 mainTransform{1.0f};
        Math::Mat4 mainProjection{1.0f};

        Math::Mat4 viewOffset[RendererSceneRender::MAX_RENDER_VIEWS] = {Math::Mat4(1.0f), Math::Mat4(1.0f)};
        Math::Mat4 viewProjection[RendererSceneRender::MAX_RENDER_VIEWS] = {Math::Mat4(1.0f), Math::Mat4(1.0f)};
        Math::Vec2 taaJitter{0.0f};
        float taaFrameCount = 0.0f;

        void SetCamera(const Math::Mat4 &transform, const Math::Mat4 &projection, bool isOrthogonalValue,
                       bool vaspectValue, const Math::Vec2 &taaJitterValue = Math::Vec2(0.0f),
                       float taaFrameCountValue = 0.0f, std::uint32_t visibleLayersValue = kAllVisibleLayers);
    };

    virtual void RenderScene(const std::shared_ptr<RenderSceneBuffers> &renderBuffers, const CameraData *cameraData,
                             const CameraData *prevCameraData, const std::vector<RenderGeometryInstance *> &instances,
                             const std::vector<Core::Rid> &lights, const std::vector<Core::Rid> &reflectionProbes,
                             const std::vector<Core::Rid> &voxelGiInstances, const std::vector<Core::Rid> &decals,
                             const std::vector<Core::Rid> &lightmaps, const std::vector<Core::Rid> &fogVolumes,
                             Core::Rid environment, Core::Rid cameraAttributes, Core::Rid compositor,
                             Core::Rid shadowAtlas, Core::Rid occluderDebugTex, Core::Rid reflectionAtlas,
                             Core::Rid reflectionProbe, int reflectionProbePass, float screenMeshLodThreshold,
                             const RenderShadowData *renderShadows, int renderShadowCount,
                             const RenderSDFGIData *renderSdfgiRegions, int renderSdfgiRegionCount,
                             float windowOutputMaxValue, const RenderSDFGIUpdateData *sdfgiUpdateData = nullptr,
                             RenderingServerTypes::RenderInfo *renderInfo = nullptr) = 0;

    virtual void RenderMaterial(const Math::Mat4 &camTransform, const Math::Mat4 &camProjection, bool camOrthogonal,
                                const std::vector<RenderGeometryInstance *> &instances, Core::Rid framebuffer,
                                const Math::Rect2i &region) = 0;
    virtual void RenderParticleColliderHeightfield(Core::Rid collider, const Math::Mat4 &transform,
                                                   const std::vector<RenderGeometryInstance *> &instances) = 0;

    virtual void SetScenePass(std::uint64_t pass) = 0;
    virtual void SetTime(double time, double step) = 0;
    virtual void SetDebugDrawMode(RSE::ViewportDebugDraw debugDraw) = 0;

    virtual std::shared_ptr<RenderSceneBuffers> RenderBuffersCreate() = 0;
    virtual void GiSetUseHalfResolution(bool enable) = 0;

    virtual void ScreenSpaceRoughnessLimiterSetActive(bool enable, float amount, float limit) = 0;
    virtual bool ScreenSpaceRoughnessLimiterIsActive() const = 0;

    virtual void SubSurfaceScatteringSetQuality(RSE::SubSurfaceScatteringQuality quality) = 0;
    virtual void SubSurfaceScatteringSetScale(float scale, float depthScale) = 0;

    virtual std::vector<Core::Image> BakeRenderUv2(Core::Rid base, const std::vector<Core::Rid> &materialOverrides,
                                                   const Math::IVec2 &imageSize) = 0;

    virtual std::vector<std::uint8_t>
    BakeRenderAreaLightAtlas(const std::vector<Core::Rid> &areaLightTextures,
                             const std::vector<Math::Rect> &areaLightAtlasTextureRects, const Math::IVec2 &size,
                             int mipmaps) = 0;

    virtual bool Free(Core::Rid rid) = 0;

    virtual void SdfgiSetDebugProbeSelect(const Math::Vec3 &position, const Math::Vec3 &dir) = 0;

    virtual void DecalsSetFilter(RSE::DecalFilter filter) = 0;
    virtual void LightProjectorsSetFilter(RSE::LightProjectorFilter filter) = 0;
    virtual void LightmapsSetBicubicFilter(bool enable) = 0;
    virtual void MaterialSetUseDebanding(bool enable) = 0;

    virtual void Update() = 0;
    virtual ~RendererSceneRender() {}
};

} // namespace Runic::Renderer::Detail
