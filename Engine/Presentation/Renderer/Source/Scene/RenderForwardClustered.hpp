#pragma once
/**************************************************************************/
/*  render_forward_clustered.h                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.h, servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp; rewritten in Runic types.
// Godot's RenderForwardClustered (Forward+), ported in six parts (D125): the geometry instances (Godot's
// GeometryInstanceForwardClustered, made from the scene cull's instances), their surface caches with the flags and sort
// keys of each surface and material pass, the render lists and their sorts, the instance data and the repeats that draw
// equal surfaces as one instanced call, the render list template that binds and draws each element (with the
// ubershader fallback), the pipelines compiled ahead for each surface and mesh, the dependency callbacks that mark an
// instance dirty when its mesh or material changes and the shadow passes (part 3); the frame (_render_scene and
// _pre_opaque_render), the render buffers' data, the base and pass uniform sets, the material, UV2, SDFGI and
// heightfield passes and the constructor (part 4). What they read of the light storage and the cluster builder
// (checkpoint 3), the sky, GI and the fog (checkpoint 4), the effects (checkpoint 5) and the decals (checkpoint 6) is
// named in place (D97): until checkpoint 3, Phase A's directional lights and their shadow atlas stand for the light
// storage's, and an empty cluster buffer for the cluster builder's. The scene shader is the scene renderer's, given
// here (Godot's constructor gives its init the defines SceneShaderDefines builds). Godot's singleton becomes a back
// pointer in each geometry instance, the rasterizer's frame number a source this renderer is given and the redraw
// request a sink (D127). A Godot Transform3D and Projection are Math::Mat4s (SceneMath.hpp), its Rect2 a Math::Rect,
// its Rect2i a Math::Rect2i, its LocalVector, Vector and PagedArray std::vectors, its PagedAllocator
// Core::PagedAllocator, its Pair a std::pair, its Ref a std::shared_ptr. Godot names the bits of a packed word in
// anonymous structs, which -Wpedantic refuses: each is named here (D38). Contract: ARCHITECTURE.md.

#include "Color.hpp"
#include "Device/MultiUmaBuffer.hpp"
#include "Device/RenderingShaderLibrary.hpp"
#include "Math.hpp"
#include "PagedAllocator.hpp"
#include "Rect.hpp"
#include "Rect2i.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Scene/RendererSceneRenderRd.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneMath.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "SceneTypes.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/RenderBufferCustomDataRd.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/RendererUtilities.hpp"
#include "Storage/SelfList.hpp"
#include "Storage/SortArray.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/Utilities.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

class FramebufferCacheRd;
class RenderDataRd;
class RendererCameraAttributes;
class RenderingDevice;

// The render buffers' scope of this renderer's data and its textures (Godot's RB_SCOPE_FORWARD_CLUSTERED and RB_TEX_*).
inline constexpr const char *kRbScopeForwardClustered = "forward_clustered";
inline constexpr const char *kRbTexSpecular = "specular";
inline constexpr const char *kRbTexSpecularMsaa = "specular_msaa";
inline constexpr const char *kRbTexNormalRoughness = "normal_roughness";
inline constexpr const char *kRbTexNormalRoughnessMsaa = "normal_roughness_msaa";
inline constexpr const char *kRbTexVoxelGi = "voxel_gi";
inline constexpr const char *kRbTexVoxelGiMsaa = "voxel_gi_msaa";

class RenderForwardClustered : public RendererSceneRenderRd {
    friend class SceneShaderForwardClustered;
    // The tests' view of Godot's private state (Tests/RenderForwardClusteredTests.cpp, D130).
    friend struct RenderForwardClusteredTestAccess;

    enum : std::uint32_t {
        SCENE_UNIFORM_SET = 0,
        RENDER_PASS_UNIFORM_SET = 1,
        TRANSFORMS_UNIFORM_SET = 2,
        MATERIAL_UNIFORM_SET = 3,
    };

    enum : std::uint32_t {
        SDFGI_MAX_CASCADES = 8,
        MAX_VOXEL_GI_INSTANCESS = 8,
        MAX_LIGHTMAPS = 8,
        MAX_VOXEL_GI_INSTANCESS_PER_INSTANCE = 2,
        INSTANCE_DATA_BUFFER_MIN_SIZE = 4096
    };

    enum RenderListType {
        RENDER_LIST_OPAQUE,    // used for opaque objects
        RENDER_LIST_MOTION,    // used for opaque objects with motion
        RENDER_LIST_ALPHA,     // used for transparent objects
        RENDER_LIST_SECONDARY, // used for shadows and other objects
        RENDER_LIST_MAX
    };

    /* Scene Shader */

    // Godot's scene_shader member: the scene renderer's, given to the constructor (m_SceneShader), whose init it calls
    // with SceneShaderDefines before Initialize.

  public:
    // Godot's constructor builds the scene shader's defines and calls its init, then makes its GPU state; here the
    // scene shader is given, already initialized, and Initialize makes the GPU state. The storages, the camera
    // attributes and the framebuffer cache Godot reaches through singletons are given (D58).
    RenderForwardClustered(RenderDevice &device, TextureStorage &textures, MaterialStorage &materials,
                           MeshStorage &meshes, Utilities &utilities, RendererCameraAttributes &cameraAttributes,
                           FramebufferCacheRd &framebufferCache, SceneShaderForwardClustered &sceneShader);
    ~RenderForwardClustered() override;
    RenderForwardClustered(const RenderForwardClustered &) = delete;
    RenderForwardClustered &operator=(const RenderForwardClustered &) = delete;

    /* Framebuffer */

    class RenderBufferDataForwardClustered : public RenderBufferCustomDataRd {
      private:
        RenderSceneBuffersRd *m_RenderBuffers = nullptr;
        // fsr2_context comes with the FSR2 effect (checkpoint 5); mfx_temporal_context is Metal's
        // (METAL_MFXTEMPORAL_ENABLED: the parity table's Metal row).

        // The singletons Godot's functions reach (D58); the material storage's nearest sampler goes to the cluster
        // builder (checkpoint 3).
        RenderDevice &m_Device;
        FramebufferCacheRd &m_FramebufferCache;

      public:
        RenderBufferDataForwardClustered(RenderDevice &device, FramebufferCacheRd &framebufferCache);

        // cluster_builder: the cluster builder comes with checkpoint 3. Until then its cluster buffer stands for it:
        // Phase A's, empty (no positional light, decal or probe is clustered), sized as the builder sizes its own for
        // the internal size.
        BufferId clusterBuffer;

        // ss_effects_data (the last frames' projections and transforms, and the SSIL, SSAO, SSR and SSCS buffers)
        // comes with the screen-space effects (checkpoint 5).

        enum DepthFrameBufferType { DEPTH_FB, DEPTH_FB_ROUGHNESS, DEPTH_FB_ROUGHNESS_VOXELGI };

        UniformSetId renderSdfgiUniformSet;

        void EnsureSpecular();
        bool HasSpecular() const { return m_RenderBuffers->HasTexture(kRbScopeForwardClustered, kRbTexSpecular); }
        TextureId GetSpecular() const { return m_RenderBuffers->GetTexture(kRbScopeForwardClustered, kRbTexSpecular); }
        TextureId GetSpecular(std::uint32_t layer) {
            return m_RenderBuffers->GetTextureSlice(kRbScopeForwardClustered, kRbTexSpecular, layer,
                                                    RenderSceneBuffersRd::kBaseMipmap);
        }
        TextureId GetSpecularMsaa(std::uint32_t layer) {
            return m_RenderBuffers->GetTextureSlice(kRbScopeForwardClustered, kRbTexSpecularMsaa, layer,
                                                    RenderSceneBuffersRd::kBaseMipmap);
        }

        void EnsureNormalRoughnessTexture();
        bool HasNormalRoughness() const {
            return m_RenderBuffers->HasTexture(kRbScopeForwardClustered, kRbTexNormalRoughness);
        }
        TextureId GetNormalRoughness() const {
            return m_RenderBuffers->GetTexture(kRbScopeForwardClustered, kRbTexNormalRoughness);
        }
        TextureId GetNormalRoughness(std::uint32_t layer) {
            return m_RenderBuffers->GetTextureSlice(kRbScopeForwardClustered, kRbTexNormalRoughness, layer,
                                                    RenderSceneBuffersRd::kBaseMipmap);
        }
        TextureId GetNormalRoughnessMsaa() const {
            return m_RenderBuffers->GetTexture(kRbScopeForwardClustered, kRbTexNormalRoughnessMsaa);
        }
        TextureId GetNormalRoughnessMsaa(std::uint32_t layer) {
            return m_RenderBuffers->GetTextureSlice(kRbScopeForwardClustered, kRbTexNormalRoughnessMsaa, layer,
                                                    RenderSceneBuffersRd::kBaseMipmap);
        }

        void EnsureVoxelgi();
        bool HasVoxelgi() const { return m_RenderBuffers->HasTexture(kRbScopeForwardClustered, kRbTexVoxelGi); }
        TextureId GetVoxelgi() const { return m_RenderBuffers->GetTexture(kRbScopeForwardClustered, kRbTexVoxelGi); }
        TextureId GetVoxelgi(std::uint32_t layer) {
            return m_RenderBuffers->GetTextureSlice(kRbScopeForwardClustered, kRbTexVoxelGi, layer,
                                                    RenderSceneBuffersRd::kBaseMipmap);
        }
        TextureId GetVoxelgiMsaa(std::uint32_t layer) {
            return m_RenderBuffers->GetTextureSlice(kRbScopeForwardClustered, kRbTexVoxelGiMsaa, layer,
                                                    RenderSceneBuffersRd::kBaseMipmap);
        }

        // ensure_fsr2 and get_fsr2_context come with the FSR2 effect (checkpoint 5); ensure_mfx_temporal and
        // get_mfx_temporal_context are Metal's.

        FramebufferId GetColorOnlyFb();
        FramebufferId GetColorPassFb(std::uint32_t colorPassFlags);
        FramebufferId GetDepthFb(DepthFrameBufferType type = DEPTH_FB);
        FramebufferId GetSpecularOnlyFb();
        FramebufferId GetVelocityOnlyFb();

        void Configure(RenderSceneBuffersRd *renderBuffers) override;
        void FreeData() override;

        static DataFormat GetSpecularFormat();
        static std::uint32_t GetSpecularUsageBits(bool resolve, bool msaa, bool storage);
        static DataFormat GetNormalRoughnessFormat();
        static std::uint32_t GetNormalRoughnessUsageBits(bool resolve, bool msaa, bool storage);
        static DataFormat GetVoxelgiFormat();
        static std::uint32_t GetVoxelgiUsageBits(bool resolve, bool msaa, bool storage);
    };

    // The constructor's GPU state: the lightmap and capture buffers, the shadow sampler, the best fit normal and DFG
    // lookup textures, then _update_shader_quality_settings and the pipeline requirements from the project. The
    // effects it makes (TAA, FSR2, the screen-space effects) come with checkpoint 5; until checkpoint 3, the stand-ins
    // for the light storage's directional shadow atlas and buffers and for GI's buffers are made here too.
    Core::Result<void> Initialize();

    // The light storage's directional lights (light_storage->update_light_buffers and the directional shadows its
    // light instances give _pre_opaque_render) until checkpoint 3: Phase A's lights with their shadow cameras, from
    // the scene cull. The scene renderer sets them before each render_scene; nullptr, or empty, for none.
    void SetDirectionalLightsStandIn(const std::vector<RenderLight> *lights) { m_DirectionalLightsStandIn = lights; }

    // _indices_to_primitives: the primitives a surface's indices (or vertices) draw.
    static std::uint32_t IndicesToPrimitives(RSE::PrimitiveType primitive, std::uint32_t indices);

    // The defines Godot's constructor gives the scene shader's init (every variant gets them), with the project
    // settings at their defaults: the scene renderer, which holds the scene shader, passes them on.
    static std::string SceneShaderDefines();

    // RSG::rasterizer->get_frame_number(), which the geometry instances and the lists read to tell a moved instance
    // from a still one; the compositor gives it (part 5). Until then the frame number is kInitialFrameNumber (D127).
    static constexpr std::uint64_t kInitialFrameNumber = 1;
    void SetFrameNumberSource(std::function<std::uint64_t()> frameNumber);
    std::uint64_t GetFrameNumber() const;
    // RenderingServerDefault::redraw_request, which a frame that drew a shader using TIME calls; the rendering server
    // listens (part 5). None until then (D127).
    void SetRedrawRequestSink(std::function<void()> redrawRequest);

    /* GEOMETRY INSTANCE */

    RenderGeometryInstance *GeometryInstanceCreate(Core::Rid base) override;
    void GeometryInstanceFree(RenderGeometryInstance *geometryInstance) override;

    std::uint32_t GeometryInstanceGetPairMask() override;

    // These are not used in the Forward+ path, it has different light clustering tech.
    std::uint32_t GetMaxLightsTotal() override { return 0; }
    std::uint32_t GetMaxLightsPerMesh() override { return 0; }

    /* PIPELINES */

    void MeshGeneratePipelines(Core::Rid mesh, bool backgroundCompilation) override;
    std::uint32_t GetPipelineCompilations(RSE::PipelineSource source) override;

    /* SHADER LIBRARY */

    void EnableFeatures(RenderingShaderLibrary::FeatureBits featureBits) override;
    std::string GetName() const override;

    bool Free(Core::Rid rid) override;

    // RendererSceneRenderRD::update (its dirty skies: the sky, checkpoint 4), then the pipeline requirements from the
    // project and the light storage.
    void Update() override;

    // get_singleton: not kept (D58). get_cluster_builder_shared comes with the cluster builder (checkpoint 3) and
    // get_ss_effects with the screen-space effects (checkpoint 5).

    /* callback from updating our lighting UBOs, used to populate cluster builder */

    // setup_added_reflection_probe, setup_added_light and setup_added_decal add to the cluster builder: they come with
    // it (checkpoint 3); the base's empty ones stand until then.

    void BaseUniformsChanged() override;

    /* SDFGI UPDATE */

    // sdfgi_update, sdfgi_get_pending_region_count, sdfgi_get_pending_region_bounds and
    // sdfgi_get_pending_region_cascade come with GI (checkpoint 4, D131). sdfgi_get_ubo is GI's uniform buffer
    // (checkpoint 4): a zeroed one of its size stands for it until then.
    BufferId SdfgiGetUbo() const;

  protected:
    /* setup */

    TextureId RenderBuffersGetNormalTexture(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) override;
    TextureId RenderBuffersGetVelocityTexture(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) override;

    // environment_set_ssao_quality, environment_set_ssil_quality and environment_set_ssr_half_size set the screen-space
    // effects' settings: they come with them (checkpoint 5, D131).
    void EnvironmentSetSsrRoughnessQuality(RSE::EnvironmentSSRRoughnessQuality quality) override;

    // sub_surface_scattering_set_quality and sub_surface_scattering_set_scale come with the screen-space effects
    // (checkpoint 5, D131).

    /* Rendering */

    void RenderSceneInternal(RenderDataRd *renderData, const Color &defaultBgColor) override;
    // _render_buffers_debug_draw draws the SSAO, SSIL and GI buffers with the copy effects after the base's debug
    // draw: it comes with them (checkpoint 5).

    void RenderMaterialInternal(const Math::Mat4 &camTransform, const Math::Mat4 &camProjection, bool camOrthogonal,
                                const std::vector<RenderGeometryInstance *> &instances, FramebufferId framebuffer,
                                const Math::Rect2i &region, float exposureNormalization) override;
    void RenderUv2(const std::vector<RenderGeometryInstance *> &instances, FramebufferId framebuffer,
                   const Math::Rect2i &region) override;
    void RenderSdfgi(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers, const Math::IVec3 &from,
                     const Math::IVec3 &size, const Math::AABB &bounds,
                     const std::vector<RenderGeometryInstance *> &instances, TextureId albedoTexture,
                     TextureId emissionTexture, TextureId emissionAnisoTexture, TextureId geomFacingTexture,
                     float exposureNormalization) override;
    void RenderParticleColliderHeightfieldInternal(FramebufferId framebuffer, const Math::Mat4 &camTransform,
                                                   const Math::Mat4 &camProjection,
                                                   const std::vector<RenderGeometryInstance *> &instances) override;

  private:
    void SetupRenderBufferData(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) override;

    UniformSetId m_RenderBaseUniformSet;

    // lightmap_texture_array_version: the light storage's lightmap array version (checkpoint 3) when the base set was
    // made; Godot's starts at 0xFFFFFFFF, which no version is, so the first frame makes the set.
    static constexpr std::uint64_t kNoLightmapTextureArrayVersion = 0xFFFFFFFF;
    std::uint64_t m_LightmapTextureArrayVersion = kNoLightmapTextureArrayVersion;

    void UpdateRenderBaseUniformSet();
    UniformSetId SetupSdfgiRenderPassUniformSet(TextureId albedoTexture, TextureId emissionTexture,
                                                TextureId emissionAnisoTexture, TextureId geomFacingTexture,
                                                const MaterialStorage::Samplers &samplers,
                                                std::uint32_t uniformBufferIndex);
    // _setup_render_pass_uniform_set is declared with the scene state below.

    // Godot's BestFitNormalShaderRD and its version: the shader is baked (Source/Shaders/BuiltIn), one variant.
    struct BestFitNormal {
        ShaderId shader;
        ComputePipelineId pipeline;
        TextureId texture;
    } m_BestFitNormal;

    // Godot's IntegrateDfgShaderRD and its version: the shader is baked, one variant.
    struct IntegrateDfg {
        ShaderId shader;
        ComputePipelineId pipeline;
        TextureId texture;
    } m_DfgLut;

    // The texture storage's textures of the lookup tables of the area lights (linearly transformed cosines).
    struct Ltc {
        Core::Rid lut1Texture;
        Core::Rid lut2Texture;
    } m_Ltc;

    enum PassMode {
        PASS_MODE_COLOR,
        PASS_MODE_SHADOW,
        PASS_MODE_SHADOW_DP,
        PASS_MODE_DEPTH,
        PASS_MODE_DEPTH_NORMAL_ROUGHNESS,
        PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI,
        PASS_MODE_DEPTH_MATERIAL,
        PASS_MODE_SDF,
        PASS_MODE_MAX
    };

    enum ColorPassFlags : std::uint32_t {
        COLOR_PASS_FLAG_TRANSPARENT = 1 << 0,
        COLOR_PASS_FLAG_SEPARATE_SPECULAR = 1 << 1,
        COLOR_PASS_FLAG_MULTIVIEW = 1 << 2,
        COLOR_PASS_FLAG_MOTION_VECTORS = 1 << 3,
    };

    struct GeometryInstanceSurfaceDataCache;
    struct RenderElementInfo;

    struct RenderListParameters {
        GeometryInstanceSurfaceDataCache **elements = nullptr;
        RenderElementInfo *elementInfo = nullptr;
        int elementCount = 0;
        bool reverseCull = false;
        PassMode passMode = PASS_MODE_COLOR;
        std::uint32_t colorPassFlags = 0;
        bool noGi = false;
        std::uint32_t viewCount = 1;
        UniformSetId renderPassUniformSet;
        bool forceWireframe = false;
        Math::Vec2 uvOffset{0.0f};
        float lodDistanceMultiplier = 0.0f;
        float screenMeshLodThreshold = 0.0f;
        FramebufferFormatId framebufferFormat = 0;
        std::uint32_t elementOffset = 0;
        bool useDirectionalSoftShadow = false;
        SceneShaderForwardClustered::ShaderSpecialization baseSpecialization = {};
        bool useMaterialFeedback = false;

        RenderListParameters(GeometryInstanceSurfaceDataCache **elementsValue, RenderElementInfo *elementInfoValue,
                             int elementCountValue, bool reverseCullValue, PassMode passModeValue,
                             std::uint32_t colorPassFlagsValue, bool noGiValue, bool useDirectionalSoftShadows,
                             UniformSetId renderPassUniformSetValue, bool forceWireframeValue = false,
                             const Math::Vec2 &uvOffsetValue = Math::Vec2(0.0f),
                             float lodDistanceMultiplierValue = 0.0f, float screenMeshLodThresholdValue = 0.0f,
                             std::uint32_t viewCountValue = 1, std::uint32_t elementOffsetValue = 0,
                             SceneShaderForwardClustered::ShaderSpecialization baseSpecializationValue = {},
                             bool useMaterialFeedbackValue = false) {
            elements = elementsValue;
            elementInfo = elementInfoValue;
            elementCount = elementCountValue;
            reverseCull = reverseCullValue;
            passMode = passModeValue;
            colorPassFlags = colorPassFlagsValue;
            noGi = noGiValue;
            viewCount = viewCountValue;
            renderPassUniformSet = renderPassUniformSetValue;
            forceWireframe = forceWireframeValue;
            uvOffset = uvOffsetValue;
            lodDistanceMultiplier = lodDistanceMultiplierValue;
            screenMeshLodThreshold = screenMeshLodThresholdValue;
            elementOffset = elementOffsetValue;
            useDirectionalSoftShadow = useDirectionalSoftShadows;
            baseSpecialization = baseSpecializationValue;
            useMaterialFeedback = useMaterialFeedbackValue;
        }
    };

    // The spherical harmonics a lightmap capture holds (9 colors) and a color's channels; a transposed 3x4 transform's
    // floats are SceneMath's kTransform3x4Floats.
    static constexpr int kShCoefficients = 9;
    static constexpr int kColorChannels = 4;

    struct LightmapData {
        float normalXformAndSpecularIntensity[kTransform3x4Floats];
        float textureSize[2];
        float exposureNormalization;
        std::uint32_t flags;
    };

    struct LightmapCaptureData {
        float sh[kShCoefficients * kColorChannels];
    };

    // When changing any of these enums, remember to change the corresponding enums in the shader files as well.
    enum : std::uint32_t {
        INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT = 1 << 2,
        INSTANCE_DATA_FLAGS_DYNAMIC = 1 << 3,
        INSTANCE_DATA_FLAGS_NON_UNIFORM_SCALE = 1 << 4,
        INSTANCE_DATA_FLAG_USE_GI_BUFFERS = 1 << 5,
        INSTANCE_DATA_FLAG_USE_SDFGI = 1 << 6,
        INSTANCE_DATA_FLAG_USE_LIGHTMAP_CAPTURE = 1 << 7,
        INSTANCE_DATA_FLAG_USE_LIGHTMAP = 1 << 8,
        INSTANCE_DATA_FLAG_USE_SH_LIGHTMAP = 1 << 9,
        INSTANCE_DATA_FLAG_USE_VOXEL_GI = 1 << 10,
        INSTANCE_DATA_FLAG_PARTICLES = 1 << 11,
        INSTANCE_DATA_FLAG_MULTIMESH = 1 << 12,
        INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D = 1 << 13,
        INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR = 1 << 14,
        INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA = 1 << 15,
        INSTANCE_DATA_FLAGS_PARTICLE_TRAIL_SHIFT = 16,
        INSTANCE_DATA_FLAGS_PARTICLE_TRAIL_MASK = 0xFF,
        INSTANCE_DATA_FLAGS_FADE_SHIFT = 24,
        INSTANCE_DATA_FLAGS_FADE_MASK = 0xFFU << INSTANCE_DATA_FLAGS_FADE_SHIFT
    };

    // When changing any of these enums, remember to change the corresponding enums in the shader files as well.
    enum : std::uint32_t {
        SCREEN_SPACE_EFFECTS_FLAGS_USE_SSAO = (1 << 0),
        SCREEN_SPACE_EFFECTS_FLAGS_USE_SSIL = (1 << 1),
        SCREEN_SPACE_EFFECTS_FLAGS_USE_SSR = (1 << 2),
        SCREEN_SPACE_EFFECTS_FLAGS_RESOLVE_SSR = (1 << 3),
        SCREEN_SPACE_EFFECTS_FLAGS_USE_SSCS = (1 << 4),
    };

    // SceneState::instance_buffer: one buffer per list, written from the CPU every frame (a MultiUmaBuffer<1u>).
    using InstanceBuffer = MultiUmaBuffer<1U>;

    struct SceneState {
        // This struct is loaded into Set 1 - Binding 1, populated at start of rendering a frame, must match with
        // shader code
        struct UBO {
            std::uint32_t clusterShift;
            std::uint32_t clusterWidth;
            std::uint32_t clusterTypeSize;
            std::uint32_t maxClusterElementCountDiv32;

            std::uint32_t ssEffectsFlags;
            float ssaoLightAffect;
            float ssaoAoAffect;
            std::uint32_t pad1;

            float sdfToBounds[16];

            std::int32_t sdfOffset[3];
            std::uint32_t pad2;

            std::int32_t sdfSize[3];
            std::uint32_t giUpscaleForMsaa;

            std::uint32_t volumetricFogEnabled;
            float volumetricFogInvLength;
            float volumetricFogDetailSpread;
            std::uint32_t volumetricFogPad;
        };
        static constexpr std::size_t kUboBytes = 144; // Runic: the std140 size of the shader's ImplementationData
        static_assert(sizeof(UBO) == kUboBytes, "SceneState::UBO must match the shader's ImplementationData block");

        struct PushConstantUbershader {
            SceneShaderForwardClustered::ShaderSpecialization specialization;
            SceneShaderForwardClustered::UbershaderConstants constants;
        };

        struct PushConstant {
            std::uint32_t baseIndex; //
            std::uint32_t uvOffset;  // packed
            std::uint32_t multimeshMotionVectorsCurrentOffset;
            std::uint32_t multimeshMotionVectorsPreviousOffset;
            PushConstantUbershader ubershader;
        };
        static constexpr std::size_t kPushConstantBytes =
            32; // Runic: the shader's DrawCall block with the ubershader's
        static_assert(sizeof(PushConstant) == kPushConstantBytes, "SceneState::PushConstant must match DrawCall");

        struct InstanceData {
            float transform[kTransform3x4Floats];
            float compressedAabbPosition[4];
            float compressedAabbSize[3];
            std::uint32_t materialFeedbackIndex;
            float uvScale[4];
            std::uint32_t flags;
            std::uint32_t instanceUniformsOfs; // base offset in global buffer for instance variables
            std::uint32_t giOffset;            // GI information when using lightmapping (VCT or lightmap index)
            std::uint32_t layerMask;
            float prevTransform[kTransform3x4Floats];
            float lightmapUvScale[4];
            // Godot's REAL_T_IS_DOUBLE build adds model_precision and prev_model_precision; Runic's math is single
            // precision.

            // These setters allow us to copy the data over with operation when using floats.
            void SetLightmapUvScale(const Math::Rect &rect) {
                lightmapUvScale[0] = rect.position.x;
                lightmapUvScale[1] = rect.position.y;
                lightmapUvScale[2] = rect.size.x;
                lightmapUvScale[3] = rect.size.y;
            }

            void SetCompressedAabb(const Math::AABB &aabb) {
                compressedAabbPosition[0] = aabb.position.x;
                compressedAabbPosition[1] = aabb.position.y;
                compressedAabbPosition[2] = aabb.position.z;

                compressedAabbSize[0] = aabb.size.x;
                compressedAabbSize[1] = aabb.size.y;
                compressedAabbSize[2] = aabb.size.z;
            }

            void SetUvScale(const Math::Vec4 &uvScaleValue) {
                uvScale[0] = uvScaleValue.x;
                uvScale[1] = uvScaleValue.y;
                uvScale[2] = uvScaleValue.z;
                uvScale[3] = uvScaleValue.w;
            }
        };

        static_assert(std::is_trivially_destructible_v<InstanceData>);
        static_assert(std::is_trivially_constructible_v<InstanceData>);
        static constexpr std::size_t kInstanceDataBytes = 176; // Runic: the std430 size of the shader's InstanceData
        static_assert(sizeof(InstanceData) == kInstanceDataBytes, "SceneState::InstanceData must match the shader's");

        UBO ubo = {}; // Runic: zero before the first frame (Godot leaves it unset)

        std::vector<BufferId> uniformBuffers;
        std::vector<BufferId> implementationUniformBuffers;
        std::uint32_t usedUniformBufferCount = 0;

        LightmapData lightmaps[MAX_LIGHTMAPS];
        Core::Rid lightmapIds[MAX_LIGHTMAPS];
        bool lightmapHasSh[MAX_LIGHTMAPS];
        bool lightmapHasSpecular[MAX_LIGHTMAPS];
        std::uint32_t lightmapsUsed = 0;
        std::uint32_t maxLightmaps = 0;
        BufferId lightmapBuffer;

        InstanceBuffer instanceBuffer[RENDER_LIST_MAX];
        InstanceData *currGpuPtr[RENDER_LIST_MAX] = {};

        LightmapCaptureData *lightmapCaptures = nullptr;
        std::uint32_t maxLightmapCaptures = 0;
        BufferId lightmapCaptureBuffer;

        Core::Rid voxelgiIds[MAX_VOXEL_GI_INSTANCESS];
        std::uint32_t voxelgisUsed = 0;

        bool usedScreenTexture = false;
        bool usedNormalTexture = false;
        bool usedDepthTexture = false;
        bool usedSss = false;
        bool usedLightmap = false;
        bool usedOpaqueStencil = false;

        struct ShadowPass {
            std::uint32_t elementFrom;
            std::uint32_t elementCount;
            PassMode passMode;

            UniformSetId rpUniformSet;
            float lodDistanceMultiplier;
            float screenMeshLodThreshold;

            FramebufferId framebuffer;
            Math::Rect2i rect;
            bool clearDepth;
            bool flipCull;

            std::uint32_t uniformBufferIndex;
        };

        std::vector<ShadowPass> shadowPasses;

        void GrowInstanceBuffer(RenderListType renderList, std::uint32_t reqElementCount, bool append);

        // Godot names each list's buffer in the member's initializer; the device comes from the renderer.
        explicit SceneState(RenderingDevice &device);
    } m_SceneState;

    // RenderForwardClustered's singleton: not kept (D58).

    // _setup_environment for one pass: the scene data's update_ubo, then the implementation's data; it takes the next
    // of SceneState's uniform buffers, as Godot's does.
    std::uint32_t SetupEnvironment(const RenderDataRd *renderData, bool noFog, const Math::IVec2 &screenSize,
                                   const Math::Vec2 &viewportSize, const Color &defaultBgColor,
                                   bool opaqueRenderBuffers = false, bool applyAlphaMultiplier = false,
                                   bool pancakeShadows = false);
    void SetupVoxelgis(const std::vector<Core::Rid> &voxelgis);
    void SetupLightmaps(const RenderDataRd *renderData, const std::vector<Core::Rid> &lightmaps,
                        const Math::Mat4 &camTransform);

    // _setup_render_pass_uniform_set, through the uniform set cache: the bindings of the storages and effects that come
    // later take Godot's defaults, and the directional shadow atlas is Phase A's, until they come.
    UniformSetId SetupRenderPassUniformSet(RenderListType renderList, const RenderDataRd *renderData, bool isMultiview,
                                           Core::Rid radianceTexture, const MaterialStorage::Samplers &samplers,
                                           std::uint32_t uniformBufferIndex, bool useDirectionalShadowAtlas = false);

    // The widths of the bit-fields below: a switch, a LOD index, a depth layer and the parts of the sort keys.
    static constexpr int kSwitchBits = 1;
    static constexpr int kLodIndexBits = 8;
    static constexpr int kDepthLayerBits = 4;
    static constexpr int kSurfaceIndexBits = 8;
    static constexpr int kGeometryIdBits = 32;
    static constexpr int kMaterialIdHiBits = 8;
    static constexpr int kMaterialIdLoBits = 24;
    static constexpr int kShaderIdBits = 32;
    static constexpr int kPriorityBits = 8;
    static constexpr int kTextureSamplesBits = 3;

    struct RenderElementInfo {
        enum : std::uint32_t { MAX_REPEATS = (1 << 20) - 1 };

        struct Bits {
            std::uint32_t lodIndex : kLodIndexBits;
            std::uint32_t usesSoftshadow : kSwitchBits;
            std::uint32_t usesProjector : kSwitchBits;
            std::uint32_t usesForwardGi : kSwitchBits;
            std::uint32_t usesLightmap : kSwitchBits;

            // This value is not part of the sort key as there are no more available bits.
            std::uint32_t usesLightmapSpecular : kSwitchBits;
        };

        union {
            Bits bits;
            std::uint32_t value;
        };
        std::uint32_t repeat;
    };

    static_assert(std::is_trivially_destructible_v<RenderElementInfo>);
    static_assert(std::is_trivially_constructible_v<RenderElementInfo>);

    template <PassMode kPassMode, std::uint32_t kColorPassFlags = 0>
    void RenderListTemplate(DrawListId drawList, FramebufferFormatId framebufferFormat, RenderListParameters *params,
                            std::uint32_t fromElement, std::uint32_t toElement);
    // Godot's _render_list (Godot's RenderList struct below keeps its name): the template for the pass mode and the
    // color pass flags.
    void RenderListForPassMode(DrawListId drawList, FramebufferFormatId framebufferFormat, RenderListParameters *params,
                               std::uint32_t fromElement, std::uint32_t toElement);
    // The depth clear: reversed Z puts the far plane at 0.
    static constexpr float kReversedZFar = 0.0f;
    void RenderListWithDrawList(RenderListParameters *params, FramebufferId framebuffer,
                                DrawFlags drawFlags = DrawFlags::DefaultAll,
                                std::span<const ClearColor> clearColorValues = {},
                                float clearDepthValue = kReversedZFar,
                                std::uint32_t clearStencilValue = kDefaultClearStencil,
                                const Math::Rect &region = Math::Rect());

    // Godot's p_max_elements -1: every element of the list.
    static constexpr std::int32_t kAllElements = -1;
    void FillInstanceData(RenderListType renderList, int *renderInfo = nullptr, std::uint32_t offset = 0,
                          std::int32_t maxElements = kAllElements, bool updateBuffer = true);
    void FillRenderList(RenderListType renderList, const RenderDataRd *renderData, PassMode passMode,
                        bool usingSdfgi = false, bool usingOpaqueGi = false, bool usingMotionPass = false,
                        bool append = false);

    class GeometryInstanceForwardClustered;

    struct GeometryInstanceLightmapSH {
        Color sh[kShCoefficients];
    };

    // Cached data for drawing surfaces
    struct GeometryInstanceSurfaceDataCache {
        enum : std::uint32_t {
            FLAG_PASS_DEPTH = 1,
            FLAG_PASS_OPAQUE = 2,
            FLAG_PASS_ALPHA = 4,
            FLAG_PASS_SHADOW = 8,
            FLAG_USES_SHARED_SHADOW_MATERIAL = 128,
            FLAG_USES_SUBSURFACE_SCATTERING = 2048,
            FLAG_USES_SCREEN_TEXTURE = 4096,
            FLAG_USES_DEPTH_TEXTURE = 8192,
            FLAG_USES_NORMAL_TEXTURE = 16384,
            FLAG_USES_DOUBLE_SIDED_SHADOWS = 32768,
            FLAG_USES_PARTICLE_TRAILS = 65536,
            FLAG_USES_MOTION_VECTOR = 131072,
            FLAG_USES_STENCIL = 262144,
        };

        struct Keys {
            std::uint64_t sortKey1;
            std::uint64_t sortKey2;
        };

        struct Fields {
            // Needs to be grouped together to be used in RenderElementInfo, as the value is masked directly.
            std::uint64_t lodIndex : kLodIndexBits;
            std::uint64_t usesSoftshadow : kSwitchBits;
            std::uint64_t usesProjector : kSwitchBits;
            std::uint64_t usesForwardGi : kSwitchBits;
            std::uint64_t usesLightmap : kSwitchBits;
            // "uses_lightmap_specular" is excluded as there are no more available bits.

            // Sorted based on optimal order for respecting priority and reducing the amount of rebinding of shaders,
            // materials, and geometry. This current order was found to be the most optimal in large projects. If you
            // wish to measure differences, refer to RenderingDeviceGraph and the methods available to print
            // statistics for draw lists.
            std::uint64_t depthLayer : kDepthLayerBits;
            std::uint64_t surfaceIndex : kSurfaceIndexBits;
            std::uint64_t geometryId : kGeometryIdBits;
            std::uint64_t materialIdHi : kMaterialIdHiBits;

            std::uint64_t materialIdLo : kMaterialIdLoBits;
            std::uint64_t shaderId : kShaderIdBits;
            std::uint64_t priority : kPriorityBits;
        };

        union Sort {
            Keys keys;
            Fields fields;
        } sort;

        RSE::PrimitiveType primitive = RSE::PRIMITIVE_MAX;
        std::uint32_t flags = 0;
        std::uint32_t surfaceIndex = 0;
        bool usesLightmapSpecular = false;
        std::uint32_t colorPassInclusionMask = 0;

        void *surface = nullptr;
        UniformSetId materialUniformSet;
        SceneShaderForwardClustered::ShaderData *shader = nullptr;
        SceneShaderForwardClustered::MaterialData *material = nullptr;

        void *surfaceShadow = nullptr;
        UniformSetId materialUniformSetShadow;
        SceneShaderForwardClustered::ShaderData *shaderShadow = nullptr;

        GeometryInstanceSurfaceDataCache *next = nullptr;
        GeometryInstanceForwardClustered *owner = nullptr;
        SelfList<GeometryInstanceSurfaceDataCache> compilationDirtyElement;
        SelfList<GeometryInstanceSurfaceDataCache> compilationAllElement;

        GeometryInstanceSurfaceDataCache() : compilationDirtyElement(this), compilationAllElement(this) {}
    };

    class GeometryInstanceForwardClustered : public RenderGeometryInstanceBase {
      public:
        // Godot's prev_transform_change_frame before the first set_transform.
        static constexpr std::uint64_t kNoTransformChangeFrame = 0xFFFFFFFF;

        // The renderer that made the instance: Godot reaches it through its singleton (D127).
        RenderForwardClustered *renderer = nullptr;

        // lightmap
        Core::Rid lightmapInstance;
        Math::Rect lightmapUvScale;
        std::uint32_t lightmapSliceIndex = 0; // Runic: a value before set_use_lightmap (Godot leaves it unset)
        GeometryInstanceLightmapSH *lightmapSh = nullptr;

        // used during rendering

        std::uint32_t giOffsetCache = 0;
        bool storeTransformCache = true;
        UniformSetId transformsUniformSet;
        std::uint32_t instanceCount = 0;
        std::uint32_t trailSteps = 1;
        bool canSdfgi = false;
        bool usingProjectors = false;
        bool usingSoftshadows = false;

        // used during setup
        std::uint64_t prevTransformChangeFrame = kNoTransformChangeFrame;
        enum TransformStatus {
            NONE,
            MOVED,
            TELEPORTED,
        } transformStatus = TransformStatus::MOVED;
        Math::Mat4 prevTransform{1.0f};
        Core::Rid voxelGiInstances[MAX_VOXEL_GI_INSTANCESS_PER_INSTANCE];
        GeometryInstanceSurfaceDataCache *surfaceCaches = nullptr;
        SelfList<GeometryInstanceForwardClustered> dirtyListElement;

        GeometryInstanceForwardClustered() : dirtyListElement(this) {}

        void MarkDirty() override;

        void SetTransform(const Math::Mat4 &transformValue, const Math::AABB &aabb,
                          const Math::AABB &transformedAabbValue) override;
        void ResetMotionVectors() override;
        void SetUseLightmap(Core::Rid lightmapInstanceValue, const Math::Rect &lightmapUvScaleValue,
                            int lightmapSliceIndexValue) override;
        void SetLightmapCapture(const Color *sh9) override;

        void ClearLightInstances() override {}
        void PairLightInstance(const Core::Rid /*lightInstance*/, RSE::LightType /*lightType*/,
                               std::uint32_t /*placementIdx*/) override {}
        void PairReflectionProbeInstances(const Core::Rid * /*reflectionProbeInstances*/,
                                          std::uint32_t /*reflectionProbeInstanceCount*/) override {}
        void PairDecalInstances(const Core::Rid * /*decalInstances*/, std::uint32_t /*decalInstanceCount*/) override {}
        void PairVoxelGiInstances(const Core::Rid *voxelGiInstancesValue, std::uint32_t voxelGiInstanceCount) override;

        void SetSoftshadowProjectorPairing(bool softshadow, bool projector) override;
    };

    static void GeometryInstanceDependencyChanged(Dependency::DependencyChangedNotification notification,
                                                  DependencyTracker *tracker);
    static void GeometryInstanceDependencyDeleted(const Core::Rid &dependency, DependencyTracker *tracker);

    SelfList<GeometryInstanceForwardClustered>::List m_GeometryInstanceDirtyList;
    SelfList<GeometryInstanceSurfaceDataCache>::List m_GeometrySurfaceCompilationDirtyList;
    SelfList<GeometryInstanceSurfaceDataCache>::List m_GeometrySurfaceCompilationAllList;

    Core::PagedAllocator<GeometryInstanceForwardClustered> m_GeometryInstanceAlloc;
    Core::PagedAllocator<GeometryInstanceSurfaceDataCache> m_GeometryInstanceSurfaceAlloc;
    Core::PagedAllocator<GeometryInstanceLightmapSH> m_GeometryInstanceLightmapSh;

    struct SurfacePipelineData {
        void *meshSurface = nullptr;
        void *meshSurfaceShadow = nullptr;
        SceneShaderForwardClustered::ShaderData *shader = nullptr;
        SceneShaderForwardClustered::ShaderData *shaderShadow = nullptr;
        bool instanced = false;
        bool usesOpaque = false;
        bool usesTransparent = false;
        bool usesDepth = false;
        bool canUseLightmap = false;
    };

    struct GlobalPipelineData {
        struct Bits {
            std::uint32_t textureSamples : kTextureSamplesBits;
            std::uint32_t useReflectionProbes : kSwitchBits;
            std::uint32_t useSeparateSpecular : kSwitchBits;
            std::uint32_t useMotionVectors : kSwitchBits;
            std::uint32_t useNormalAndRoughness : kSwitchBits;
            std::uint32_t useLightmaps : kSwitchBits;
            std::uint32_t useVoxelgi : kSwitchBits;
            std::uint32_t useSdfgi : kSwitchBits;
            std::uint32_t useMultiview : kSwitchBits;
            std::uint32_t use16BitShadows : kSwitchBits;
            std::uint32_t use32BitShadows : kSwitchBits;
            std::uint32_t useShadowCubemaps : kSwitchBits;
            std::uint32_t useShadowDualParaboloid : kSwitchBits;
        };

        union {
            std::uint32_t key;
            Bits bits;
        };
    };

    GlobalPipelineData m_GlobalPipelineDataCompiled = {};
    GlobalPipelineData m_GlobalPipelineDataRequired = {};

    using ShaderPipelinePair =
        std::pair<SceneShaderForwardClustered::ShaderData *, SceneShaderForwardClustered::ShaderData::PipelineKey>;

    void UpdateGlobalPipelineDataRequirementsFromProject();
    void UpdateGlobalPipelineDataRequirementsFromLightStorage();
    void GeometryInstanceAddSurfaceWithMaterial(GeometryInstanceForwardClustered *ginstance, std::uint32_t surface,
                                                SceneShaderForwardClustered::MaterialData *material,
                                                std::uint32_t materialId, std::uint32_t shaderId, Core::Rid mesh);
    void GeometryInstanceAddSurfaceWithMaterialChain(GeometryInstanceForwardClustered *ginstance, std::uint32_t surface,
                                                     SceneShaderForwardClustered::MaterialData *material,
                                                     Core::Rid matSrc, Core::Rid mesh);
    void GeometryInstanceAddSurface(GeometryInstanceForwardClustered *ginstance, std::uint32_t surface,
                                    Core::Rid material, Core::Rid mesh);
    void GeometryInstanceUpdate(RenderGeometryInstance *geometryInstance);
    void MeshCompilePipelineForSurface(SceneShaderForwardClustered::ShaderData *shader, void *meshSurface,
                                       bool ubershader, bool instancedSurface, RSE::PipelineSource source,
                                       SceneShaderForwardClustered::ShaderData::PipelineKey &rPipelineKey,
                                       std::vector<ShaderPipelinePair> *rPipelinePairs = nullptr);
    void MeshCompilePipelinesForSurface(const SurfacePipelineData &surface, const GlobalPipelineData &global,
                                        RSE::PipelineSource source,
                                        std::vector<ShaderPipelinePair> *rPipelinePairs = nullptr);
    void MeshGenerateAllPipelinesForSurfaceCache(GeometryInstanceSurfaceDataCache *surfaceCache,
                                                 const GlobalPipelineData &global);
    void UpdateDirtyGeometryInstances();
    void UpdateDirtyGeometryPipelines();

    // Global data about the scene that can be used to pre-allocate resources without relying on culling.
    struct GlobalSurfaceData {
        bool screenTextureUsed = false;
        bool normalTextureUsed = false;
        bool depthTextureUsed = false;
        bool sssUsed = false;
    } m_GlobalSurfaceData;

    /* Render List */

    // Godot names each sort's comparator as the sort itself (SortByKey and sort_by_key); here the comparators end in
    // Compare.
    struct RenderList {
        std::vector<GeometryInstanceSurfaceDataCache *> elements;
        std::vector<RenderElementInfo> elementInfo;

        void Clear() {
            elements.clear();
            elementInfo.clear();
        }

        // should eventually be replaced by radix

        struct SortByKeyCompare {
            bool operator()(const GeometryInstanceSurfaceDataCache *a,
                            const GeometryInstanceSurfaceDataCache *b) const {
                return (a->sort.keys.sortKey2 == b->sort.keys.sortKey2)
                           ? (a->sort.keys.sortKey1 < b->sort.keys.sortKey1)
                           : (a->sort.keys.sortKey2 < b->sort.keys.sortKey2);
            }
        };

        void SortByKey() {
            SortArray<GeometryInstanceSurfaceDataCache *, SortByKeyCompare> sorter;
            sorter.Sort(elements.data(), std::int64_t(elements.size()));
        }

        void SortByKeyRange(std::uint32_t from, std::uint32_t size) {
            SortArray<GeometryInstanceSurfaceDataCache *, SortByKeyCompare> sorter;
            sorter.Sort(elements.data() + from, size);
        }

        struct SortByDepthCompare {
            bool operator()(const GeometryInstanceSurfaceDataCache *a,
                            const GeometryInstanceSurfaceDataCache *b) const {
                return (a->owner->depth < b->owner->depth);
            }
        };

        void SortByDepth() { // used for shadows

            SortArray<GeometryInstanceSurfaceDataCache *, SortByDepthCompare> sorter;
            sorter.Sort(elements.data(), std::int64_t(elements.size()));
        }

        struct SortByReverseDepthAndPriorityCompare {
            bool operator()(const GeometryInstanceSurfaceDataCache *a,
                            const GeometryInstanceSurfaceDataCache *b) const {
                return (a->sort.fields.priority == b->sort.fields.priority)
                           ? (a->owner->depth > b->owner->depth)
                           : (a->sort.fields.priority < b->sort.fields.priority);
            }
        };

        void SortByReverseDepthAndPriority() { // used for alpha

            SortArray<GeometryInstanceSurfaceDataCache *, SortByReverseDepthAndPriorityCompare> sorter;
            sorter.Sort(elements.data(), std::int64_t(elements.size()));
        }

        void AddElement(GeometryInstanceSurfaceDataCache *element) { elements.push_back(element); }
    };

    RenderList m_RenderList[RENDER_LIST_MAX];

    // _update_shader_quality_settings: the scene shader's default specialization from the scene renderer's settings.
    void UpdateShaderQualitySettings() override;

    /* Effects */

    // taa, fsr2_effect, ss_effects and motion_vectors_store come with checkpoint 5; mfx_temporal_effect is Metal's.

    /* Cluster builder */

    // cluster_builder_shared and current_cluster_builder come with checkpoint 3.

    /* SDFGI */
    void UpdateSdfgi(RenderDataRd *renderData);

    /* Volumetric fog */
    SamplerId m_ShadowSampler;

    // _update_volumetric_fog comes with the fog (checkpoint 4).

    /* Render shadows */

    // Godot's Size2i(1, 1): the viewport size of a shadow pass given none.
    static constexpr int kUnitViewportExtent = 1;

    // _render_shadow_pass, which reads the light storage's light instances and shadow atlases, comes with it
    // (checkpoint 3); until then _pre_opaque_render appends Phase A's directional shadows with the scene cull's shadow
    // cameras.
    void RenderShadowBegin();
    void RenderShadowAppend(FramebufferId framebuffer, const std::vector<RenderGeometryInstance *> &instances,
                            const Math::Mat4 &projection, const Math::Mat4 &transform, float zfar, float bias,
                            float normalBias, bool reverseCullFace, bool useDp, bool useDpFlip, bool usePancake,
                            float lodDistanceMultiplier = 0.0f, float screenMeshLodThreshold = 0.0f,
                            const Math::Rect2i &rect = Math::Rect2i(), bool flipY = false, bool clearRegion = true,
                            bool begin = true, bool end = true, RenderingServerTypes::RenderInfo *renderInfo = nullptr,
                            const Math::IVec2 &viewportSize = Math::IVec2(kUnitViewportExtent),
                            const Math::Mat4 &mainCamTransform = Math::Mat4(1.0f));
    void RenderShadowProcess();
    void RenderShadowEnd();

    /* Render Scene */

    // _process_ssao, _process_ssil, _process_ssr, _process_sscs, _copy_framebuffer_to_ss_effects and _process_sss
    // run the screen-space effects: they come with them (checkpoint 5).
    void PreOpaqueRender(RenderDataRd *renderData, bool useSsao, bool useSsil, bool useSsr, bool useSscs, bool useGi,
                         const TextureId *normalRoughnessSlices, const TextureId *voxelGiBufferSlices);
    // RD::texture_resolve_multisample, its error printed.
    void ResolveMultisample(TextureId fromTexture, TextureId toTexture);

    /* Debug */

    // _debug_draw_cluster draws the cluster builder's debug view: it comes with it (checkpoint 3).

    // sdfgi_framebuffer_size_cache: the empty framebuffers of the SDFGI pass, by size.
    struct SizeHash {
        std::size_t operator()(const Math::IVec2 &size) const;
    };
    std::unordered_map<Math::IVec2, FramebufferId, SizeHash> m_SdfgiFramebufferSizeCache;

    // _copy_effects' raster flags: RendererSceneRenderRD's constructor gives the copy effects RASTER_EFFECT_OCTMAP when
    // the render buffers cannot be storage (CopyEffects comes with checkpoint 5); otherwise the octahedral maps are
    // made with compute.
    bool OctmapUseStorage();

    // The storages Godot reaches through singletons (D58); the device is the base's.
    TextureStorage &m_Textures;
    MaterialStorage &m_Materials;
    MeshStorage &m_Meshes;
    Utilities &m_Utilities;
    SceneShaderForwardClustered &m_SceneShader;

    std::function<std::uint64_t()> m_FrameNumber;
    std::function<void()> m_RedrawRequest;

    // The light storage's directional lights until checkpoint 3 (SetDirectionalLightsStandIn): their buffer is
    // filled as update_light_buffers fills the light storage's.
    const std::vector<RenderLight> *m_DirectionalLightsStandIn = nullptr;
    bool UpdateLights(const std::vector<RenderLight> &lights, const Math::Mat4 &camTransform,
                      std::uint32_t &directionalLightCount);

    // The stand-ins of the later checkpoints' storages: the light storage's directional shadow atlas, its light,
    // probe and decal buffers, and GI's uniform buffers (checkpoints 3, 4 and 6).
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

} // namespace Runic::Renderer::Detail
