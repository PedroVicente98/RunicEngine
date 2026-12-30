#pragma once

/**************************************************************************/
/*  renderer_scene_render_rd.h                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/renderer_scene_render_rd.h; rewritten in Runic types.

// Godot's RendererSceneRenderRD, the scene renderer over the RenderingDevice that Forward+ derives from: the frame's
// entry (render_scene builds the scene data and the render data from the camera data, the culled instances and the
// viewport's render buffers, then calls the renderer's _render_scene), the render buffers it creates, the compositor
// effects' callbacks, the screen and depth texture copies, the post process and tonemap, the soft shadow filter
// qualities and their kernels, the decal, projector, lightmap and debanding filters, the roughness limiter, the UV2
// bake and its settings read once in init (the project settings at their defaults, D-values below). Godot reaches the
// storages and the camera attributes through singletons; here the renderer is given them (D58), and update_ubo reads
// this renderer instead of its singleton. What calls a later checkpoint's module comes with that checkpoint, named in
// place (D97): the sky, GI and fog (checkpoint 4), the light storage (checkpoint 3), the effects (checkpoint 5) and
// the particles storage (checkpoint 6); the interface's functions whose whole body is such a call wait there too
// (D131). The tone mapper comes forward from checkpoint 5 (D132). Godot's singleton is not kept (D58). Contract:
// ARCHITECTURE.md.

#include "Color.hpp"
#include "Device/RenderingShaderLibrary.hpp"
#include "Effects/ToneMapper.hpp"
#include "Image.hpp"
#include "Math.hpp"
#include "Rect2i.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Storage/ForwardIdStorage.hpp"
#include "Storage/RenderDataRd.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

class FramebufferCacheRd;
class MaterialStorage;
class MeshStorage;
class RendererCameraAttributes;
class RenderingDevice;
class TextureStorage;
class Utilities;

// GI's render buffer scopes and textures (gi.h's RB_SCOPE_GI, RB_SCOPE_SDFGI, RB_TEX_AMBIENT and RB_TEX_REFLECTION) and
// the volumetric fog's scope (fog.h's RB_SCOPE_FOG): the scene renderers ask whether a frame's render buffers hold
// them; GI and the fog, which make them, come with checkpoint 4.
inline constexpr const char *kRbScopeGi = "rbgi";
inline constexpr const char *kRbScopeSdfgi = "sdfgi";
inline constexpr const char *kRbTexAmbient = "ambient";
inline constexpr const char *kRbTexReflection = "reflection";
inline constexpr const char *kRbScopeFog = "Fog";

// get_vogel_disk: sample_count points of a Vogel disk into a kernel of vec4s (x and y set).
void GetVogelDisk(float *kernel, int sampleCount);

class RendererSceneRenderRd : public RendererSceneRender, public RenderingShaderLibrary {
    // friend RendererRD::SkyRD and RendererRD::GI: they come with checkpoint 4.

  public:
    // The soft shadow kernels' size: 32 vec4s (Godot's memnew_arr(float, 128)).
    static constexpr std::size_t kShadowKernelFloats = 128;

    // Godot's constructor sets the singleton; the storages, the camera attributes and the framebuffer cache it reads
    // through singletons are given here (D58). The rendering method names the environment storage's warnings.
    RendererSceneRenderRd(RenderDevice &device, TextureStorage &textureStorage, MaterialStorage &materialStorage,
                          MeshStorage &meshStorage, Utilities &utilities, RendererCameraAttributes &cameraAttributes,
                          FramebufferCacheRd &framebufferCache, std::string renderingMethod);
    ~RendererSceneRenderRd() override;
    RendererSceneRenderRd(const RendererSceneRenderRd &) = delete;
    RendererSceneRenderRd &operator=(const RendererSceneRenderRd &) = delete;

  protected:
    RenderDevice &m_Device;
    TextureStorage &m_TextureStorage;
    MaterialStorage &m_MaterialStorage;
    MeshStorage &m_MeshStorage;
    Utilities &m_Utilities;                       // RSG::utilities: the render timestamps
    RendererCameraAttributes &m_CameraAttributes; // RSG::camera_attributes
    FramebufferCacheRd &m_FramebufferCache;       // FramebufferCacheRD::get_singleton()

    std::unique_ptr<ForwardIdStorage> m_ForwardIdStorage;
    // bokeh_dof, copy_effects, debug_effects, luminance, smaa, fsr, vrs and resolve_effects come with checkpoint 5;
    // mfx_spatial (METAL_ENABLED) is not taken (the parity table's Metal row).
    std::unique_ptr<ToneMapper> m_ToneMapper; // tone_mapper (D132)

    double m_Time = 0.0;
    double m_TimeStep = 0.0;

    /* ENVIRONMENT */

    bool m_GlowBicubicUpscale = false;
    bool m_UsePhysicalLightUnits = false;

    ////////////////////////////////

    virtual std::unique_ptr<ForwardIdStorage> CreateForwardIdStorage() { return std::make_unique<ForwardIdStorage>(); }

    // _update_vrs comes with the VRS effect (checkpoint 5).

    virtual void SetupRenderBufferData(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) = 0;

    virtual void RenderSceneInternal(RenderDataRd *renderData, const Color &defaultColor) = 0;
    // _render_buffers_debug_draw draws with the copy and debug effects: it comes with them (checkpoint 5).

    virtual void RenderMaterialInternal(const Math::Mat4 &camTransform, const Math::Mat4 &camProjection,
                                        bool camOrthogonal, const std::vector<RenderGeometryInstance *> &instances,
                                        FramebufferId framebuffer, const Math::Rect2i &region,
                                        float exposureNormalization) = 0;
    virtual void RenderUv2(const std::vector<RenderGeometryInstance *> &instances, FramebufferId framebuffer,
                           const Math::Rect2i &region) = 0;
    virtual void RenderSdfgi(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers, const Math::IVec3 &from,
                             const Math::IVec3 &size, const Math::AABB &bounds,
                             const std::vector<RenderGeometryInstance *> &instances, TextureId albedoTexture,
                             TextureId emissionTexture, TextureId emissionAnisoTexture, TextureId geomFacingTexture,
                             float exposureNormalization) = 0;
    virtual void RenderParticleColliderHeightfieldInternal(FramebufferId framebuffer, const Math::Mat4 &camTransform,
                                                           const Math::Mat4 &camProjection,
                                                           const std::vector<RenderGeometryInstance *> &instances) = 0;

    // _debug_sdfgi_probes draws the SDFGI's probes: it comes with GI (checkpoint 4).

    virtual TextureId RenderBuffersGetNormalTexture(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) = 0;
    virtual TextureId RenderBuffersGetVelocityTexture(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) = 0;

    bool NeedsPostPrepassRender(RenderDataRd *renderData, bool useGi);
    void PostPrepassRender(RenderDataRd *renderData, bool useGi);

    bool
    CompositorEffectsHasFlag(const RenderDataRd *renderData, RSE::CompositorEffectFlags flag,
                             RSE::CompositorEffectCallbackType callbackType = RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_ANY);
    bool HasCompositorEffect(RSE::CompositorEffectCallbackType callbackType, const RenderDataRd *renderData);
    void ProcessCompositorEffects(RSE::CompositorEffectCallbackType callbackType, const RenderDataRd *renderData);
    void RenderBuffersEnsureScreenTexture(const RenderDataRd *renderData);
    // _render_buffers_copy_screen_texture copies with the copy effects: it comes with them (checkpoint 5).
    void RenderBuffersEnsureDepthTexture(const RenderDataRd *renderData);
    // _render_buffers_copy_depth_texture copies with the copy and resolve effects: it comes with them (checkpoint 5).
    void RenderBuffersPostProcessAndTonemap(const RenderDataRd *renderData, bool useMsaa = false);
    // _post_process_subpass is the mobile renderer's (its subpass tonemapper): it comes with the mobile renderer
    // (the parity table's Mobile row).
    void DisableClearRequest(const RenderDataRd *renderData);

    // needed for a single argument calls (material and uv2)
    std::vector<RenderGeometryInstance *> m_CullArgument; // need this to exist

    // The sky (RendererRD::SkyRD) and GI (RendererRD::GI) members come with checkpoint 4.

    virtual void UpdateShaderQualitySettings() {}
    static bool DebugDrawCanUseEffects(RSE::ViewportDebugDraw debugDraw);

  private:
    RSE::ViewportDebugDraw m_DebugDraw = RSE::VIEWPORT_DEBUG_DRAW_DISABLED;
    // Godot's WARN_PRINT_ONCE static in _render_buffers_post_process_and_tonemap.
    bool m_WarnedDofTransparentBackground = false;

    /* Shadow atlas */
    RSE::ShadowQuality m_ShadowsQuality = RSE::SHADOW_QUALITY_MAX; // So it always updates when first set
    RSE::ShadowQuality m_DirectionalShadowQuality = RSE::SHADOW_QUALITY_MAX;
    float m_ShadowsQualityRadius = 1.0f;
    float m_DirectionalShadowQualityRadius = 1.0f;

    std::unique_ptr<float[]> m_DirectionalPenumbraShadowKernel;
    std::unique_ptr<float[]> m_DirectionalSoftShadowKernel;
    std::unique_ptr<float[]> m_PenumbraShadowKernel;
    std::unique_ptr<float[]> m_SoftShadowKernel;
    bool m_LightmapFilterBicubic = false;
    int m_DirectionalPenumbraShadowSamples = 0;
    int m_DirectionalSoftShadowSamples = 0;
    int m_PenumbraShadowSamples = 0;
    int m_SoftShadowSamples = 0;
    RSE::DecalFilter m_DecalsFilter = RSE::DECAL_FILTER_LINEAR_MIPMAPS;
    RSE::LightProjectorFilter m_LightProjectorsFilter = RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS;
    bool m_MaterialUseDebanding = false;

    /* RENDER BUFFERS */

    /* GI */
    bool m_ScreenSpaceRoughnessLimiter = false;
    float m_ScreenSpaceRoughnessLimiterAmount = 0.25f;
    float m_ScreenSpaceRoughnessLimiterLimit = 0.18f;

    /* Light data */

    std::uint64_t m_ScenePass = 0;

    std::uint32_t m_MaxClusterElements = 512;

    /* Fog */
    bool m_FogUseLegacyBlending = false;

    /* Volumetric Fog */
    std::uint32_t m_VolumetricFogSize = 128;
    std::uint32_t m_VolumetricFogDepth = 128;
    bool m_VolumetricFogFilterActive = true;

  public:
    /* LIGHTING */

    virtual void SetupAddedReflectionProbe(const Math::Mat4 & /*transform*/, const Math::Vec3 & /*halfSize*/) {}
    virtual void SetupAddedLight(const RSE::LightType /*type*/, const Math::Mat4 & /*transform*/, float /*radius*/,
                                 float /*spotAperture*/, const Math::Vec2 & /*areaSize*/) {}
    virtual void SetupAddedDecal(const Math::Mat4 & /*transform*/, const Math::Vec3 & /*halfSize*/) {}

    /* GI */

    // get_gi comes with GI (checkpoint 4).

    /* SKY */

    // get_sky comes with the sky (checkpoint 4).

    /* SKY API */

    // sky_allocate, sky_initialize, sky_set_radiance_size, sky_set_mode, sky_set_material and sky_bake_panorama call
    // the sky: they come with it (checkpoint 4, D131).

    /* ENVIRONMENT API */

    void EnvironmentGlowSetUseBicubicUpscale(bool enable) override;

    void EnvironmentSetVolumetricFogVolumeSize(int size, int depth) override;
    void EnvironmentSetVolumetricFogFilterActive(bool enable) override;

    // environment_set_sdfgi_ray_count, environment_set_sdfgi_frames_to_converge and
    // environment_set_sdfgi_frames_to_update_light set GI's settings: they come with it (checkpoint 4, D131).

    Core::Image EnvironmentBakePanorama(Core::Rid env, bool bakeIrradiance, const Math::IVec2 &size) override;

    bool IsUsingPhysicalLightUnits() { return m_UsePhysicalLightUnits; }

    /* REFLECTION PROBE */

    virtual FramebufferId ReflectionProbeCreateFramebuffer(TextureId color, TextureId depth);

    /* FOG VOLUMES */

    std::uint32_t GetVolumetricFogSize() const { return m_VolumetricFogSize; }
    std::uint32_t GetVolumetricFogDepth() const { return m_VolumetricFogDepth; }
    bool GetVolumetricFogFilterActive() const { return m_VolumetricFogFilterActive; }

    // fog_volume_instance_create, _set_transform, _set_active, _get_volume and _get_position call the fog: they come
    // with it (checkpoint 4, D131).

    /* gi light probes */

    // voxel_gi_instance_create, voxel_gi_instance_set_transform_to_data, voxel_gi_needs_update, voxel_gi_update and
    // voxel_gi_set_quality call GI: they come with it (checkpoint 4, D131).

    /* render buffers */

    virtual DataFormat RenderBuffersGetPreferredColorFormat();
    virtual bool RenderBuffersCanBeStorage();
    std::shared_ptr<RenderSceneBuffers> RenderBuffersCreate() override;
    // gi_set_use_half_resolution and render_buffers_get_default_voxel_gi_buffer are GI's (checkpoint 4, D131).

    virtual void BaseUniformsChanged() = 0;

    void RenderScene(const std::shared_ptr<RenderSceneBuffers> &renderBuffers, const CameraData *cameraData,
                     const CameraData *prevCameraData, const std::vector<RenderGeometryInstance *> &instances,
                     const std::vector<Core::Rid> &lights, const std::vector<Core::Rid> &reflectionProbes,
                     const std::vector<Core::Rid> &voxelGiInstances, const std::vector<Core::Rid> &decals,
                     const std::vector<Core::Rid> &lightmaps, const std::vector<Core::Rid> &fogVolumes,
                     Core::Rid environment, Core::Rid cameraAttributes, Core::Rid compositor, Core::Rid shadowAtlas,
                     Core::Rid occluderDebugTex, Core::Rid reflectionAtlas, Core::Rid reflectionProbe,
                     int reflectionProbePass, float screenMeshLodThreshold, const RenderShadowData *renderShadows,
                     int renderShadowCount, const RenderSDFGIData *renderSdfgiRegions, int renderSdfgiRegionCount,
                     float windowOutputMaxValue, const RenderSDFGIUpdateData *sdfgiUpdateData = nullptr,
                     RenderingServerTypes::RenderInfo *renderInfo = nullptr) override;

    void RenderMaterial(const Math::Mat4 &camTransform, const Math::Mat4 &camProjection, bool camOrthogonal,
                        const std::vector<RenderGeometryInstance *> &instances, Core::Rid framebuffer,
                        const Math::Rect2i &region) override;

    // render_particle_collider_heightfield reads the particles storage's collider: it comes with it (checkpoint 6,
    // D131); _render_particle_collider_heightfield, the pass it calls, is the forward renderer's.

    void SetScenePass(std::uint64_t pass) override { m_ScenePass = pass; }
    std::uint64_t GetScenePass() { return m_ScenePass; }

    void ScreenSpaceRoughnessLimiterSetActive(bool enable, float amount, float limit) override;
    bool ScreenSpaceRoughnessLimiterIsActive() const override;
    virtual float ScreenSpaceRoughnessLimiterGetAmount() const;
    virtual float ScreenSpaceRoughnessLimiterGetLimit() const;

    void PositionalSoftShadowFilterSetQuality(RSE::ShadowQuality quality) override;
    void DirectionalSoftShadowFilterSetQuality(RSE::ShadowQuality quality) override;

    void DecalsSetFilter(RSE::DecalFilter filter) override;
    void LightProjectorsSetFilter(RSE::LightProjectorFilter filter) override;
    void LightmapsSetBicubicFilter(bool enable) override;
    void MaterialSetUseDebanding(bool enable) override;

    RSE::ShadowQuality ShadowsQualityGet() const { return m_ShadowsQuality; }
    RSE::ShadowQuality DirectionalShadowQualityGet() const { return m_DirectionalShadowQuality; }
    float ShadowsQualityRadiusGet() const { return m_ShadowsQualityRadius; }
    float DirectionalShadowQualityRadiusGet() const { return m_DirectionalShadowQualityRadius; }

    float *DirectionalPenumbraShadowKernelGet() { return m_DirectionalPenumbraShadowKernel.get(); }
    float *DirectionalSoftShadowKernelGet() { return m_DirectionalSoftShadowKernel.get(); }
    float *PenumbraShadowKernelGet() { return m_PenumbraShadowKernel.get(); }
    float *SoftShadowKernelGet() { return m_SoftShadowKernel.get(); }

    int DirectionalPenumbraShadowSamplesGet() const { return m_DirectionalPenumbraShadowSamples; }
    bool LightmapFilterBicubicGet() const { return m_LightmapFilterBicubic; }
    int DirectionalSoftShadowSamplesGet() const { return m_DirectionalSoftShadowSamples; }
    int PenumbraShadowSamplesGet() const { return m_PenumbraShadowSamples; }
    int SoftShadowSamplesGet() const { return m_SoftShadowSamples; }

    RSE::LightProjectorFilter LightProjectorsGetFilter() const { return m_LightProjectorsFilter; }
    RSE::DecalFilter DecalsGetFilter() const { return m_DecalsFilter; }
    bool MaterialUseDebandingGet() const { return m_MaterialUseDebanding; }
    bool FogUseLegacyBlendingGet() const { return m_FogUseLegacyBlending; }

    int GetRoughnessLayers() const;
    bool IsUsingRadianceOctmapArray() const;

    std::vector<Core::Image> BakeRenderUv2(Core::Rid base, const std::vector<Core::Rid> &materialOverrides,
                                           const Math::IVec2 &imageSize) override;
    // bake_render_area_light_atlas copies with the copy effects: it comes with them (checkpoint 5, D131).

    bool Free(Core::Rid rid) override;

    // update updates the sky's dirty skies: it comes with the sky (checkpoint 4, D131); the forward renderer's update
    // names it in place.

    void SetDebugDrawMode(RSE::ViewportDebugDraw debugDraw) override;
    RSE::ViewportDebugDraw GetDebugDrawMode() const { return m_DebugDraw; }

    void SetTime(double time, double step) override;

    // sdfgi_set_debug_probe_select sets GI's debug probe: it comes with GI (checkpoint 4, D131).

    virtual bool IsVrsSupported() const;
    virtual bool IsDynamicGiSupported() const;
    virtual bool IsVolumetricSupported() const;
    virtual std::uint32_t GetMaxElements() const;

    // The camera attributes the renderer reads (RSG::camera_attributes, D58).
    RendererCameraAttributes &GetCameraAttributes() { return m_CameraAttributes; }

    void Init();
};

} // namespace Runic::Renderer::Detail
