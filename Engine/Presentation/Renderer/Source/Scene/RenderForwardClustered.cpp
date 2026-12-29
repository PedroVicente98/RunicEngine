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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp, servers/rendering/renderer_rd/storage_rd/render_scene_data_rd.cpp, servers/rendering/renderer_rd/storage_rd/light_storage.cpp, servers/rendering/renderer_rd/effects/tone_mapper.cpp, servers/rendering/renderer_rd/renderer_scene_render_rd.cpp, servers/rendering/renderer_viewport.cpp; rewritten in Runic types.
#include "Scene/RenderForwardClustered.hpp"

#include "Device/MultiUmaBuffer.hpp"
#include "RendererDfgShaders.hpp"
#include "RendererTonemapShaders.hpp"
#include "Scene/SceneMath.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <memory>
#include <string>
#include <unordered_map>

namespace Runic::Renderer::Detail {

namespace {

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kDFGLookupName = "DFG lookup";
constexpr const char *kIntegrateDFGName = "integrate DFG";
constexpr const char *kDirectionalShadowAtlasName = "directional shadow atlas";
constexpr const char *kDirectionalShadowName = "directional shadow";
constexpr const char *kEmptySceneDataName = "empty scene data";
constexpr const char *kDirectionalLightsName = "directional lights";
constexpr const char *kSDFGIName = "SDFGI";
constexpr const char *kVoxelGIName = "voxel GI";
constexpr const char *kTonemapName = "tonemap";
constexpr const char *kSceneDataName = "scene data";
constexpr const char *kImplementationDataName = "implementation data";
constexpr const char *kInstanceDataName = "instance data";
constexpr const char *kClusterName = "cluster";

using SceneShader = SceneShaderForwardClustered;

// ---- the GPU structures (std140 and std430 layouts of scene_forward_clustered_inc.glsl) --------------

constexpr int kKernelSize = 128;  // 32 vec4s
constexpr int kMaxViews = 2;      // MAX_VIEWS
constexpr int kTransform3x4 = 12; // a transposed 3x4 transform's floats

// RenderSceneDataRD::UBO.
struct SceneUbo {
    float projectionMatrix[kMatrixSize * kMatrixSize];
    float invProjectionMatrix[kMatrixSize * kMatrixSize];
    float invViewMatrix[kTransform3x4];
    float viewMatrix[kTransform3x4];
    float projectionMatrixView[kMaxViews][kMatrixSize * kMatrixSize];
    float invProjectionMatrixView[kMaxViews][kMatrixSize * kMatrixSize];
    float eyeOffset[kMaxViews][kMatrixSize];
    float mainCamInvViewMatrix[kMatrixSize * kMatrixSize];
    float viewportSize[2];
    float screenPixelSize[2];
    float directionalPenumbraShadowKernel[kKernelSize];
    float directionalSoftShadowKernel[kKernelSize];
    float penumbraShadowKernel[kKernelSize];
    float softShadowKernel[kKernelSize];
    float shadowAtlasPixelSize[2];
    float directionalShadowPixelSize[2];
    float radiancePixelSize;
    float radianceBorderSize;
    float reflectionAtlasBorderSize[2];
    std::uint32_t directionalLightCount;
    float dualParaboloidSide;
    float zFar;
    float zNear;
    float roughnessLimiterAmount;
    float roughnessLimiterLimit;
    float opaquePrepassThreshold;
    std::uint32_t flags;
    float radianceInverseXform[kTransform3x4];
    float ambientLightColorEnergy[4];
    float reflectionColor[3]; // 4.8: the background color, for SCENE_DATA_FLAGS_USE_REFLECTION_COLOR
    std::uint32_t reflectionColorPad;
    float ambientColorSkyMix;
    float fogDensity;
    float fogHeight;
    float fogHeightDensity;
    float fogDepthCurve;
    float fogDepthBegin;
    float fogDepthEnd;
    float fogSunScatter;
    float fogLightColor[3];
    float fogAerialPerspective;
    float time;
    float taaFrameCount;
    float taaJitter[2];
    float emissiveExposureNormalization;
    float iblExposureNormalization;
    std::uint32_t cameraVisibleLayers;
    float passAlphaMultiplier;
};
constexpr std::size_t kSceneUboBytes = 2864;
static_assert(sizeof(SceneUbo) == kSceneUboBytes, "SceneData's std140 size");

struct SceneUboData { // the scene data block: this frame's data and the previous frame's
    SceneUbo ubo;
    SceneUbo prevUbo;
};

// SceneState::UBO (ImplementationData).
struct ImplementationUbo {
    std::uint32_t clusterShift;
    std::uint32_t clusterWidth;
    std::uint32_t clusterTypeSize;
    std::uint32_t maxClusterElementCountDiv32;
    std::uint32_t ssEffectsFlags;
    float ssaoLightAffect;
    float ssaoAoAffect;
    std::uint32_t pad1;
    float sdfToBounds[kMatrixSize * kMatrixSize];
    std::int32_t sdfOffset[3];
    std::uint32_t pad2;
    std::int32_t sdfSize[3];
    std::uint32_t giUpscaleForMsaa;
    std::uint32_t volumetricFogEnabled;
    float volumetricFogInvLength;
    float volumetricFogDetailSpread;
    std::uint32_t volumetricFogPad;
};
constexpr std::size_t kImplementationUboBytes = 144;
static_assert(sizeof(ImplementationUbo) == kImplementationUboBytes, "ImplementationData's std140 size");

// SceneState::InstanceData.
struct InstanceData {
    float transform[kTransform3x4];
    float compressedAabbPosition[4];
    float compressedAabbSize[3];
    std::uint32_t materialFeedbackIndex; // 4.8: into the material feedback buffer (texture streaming)
    float uvScale[4];
    std::uint32_t flags;
    std::uint32_t instanceUniformsOfs;
    std::uint32_t giOffset;
    std::uint32_t layerMask;
    float prevTransform[kTransform3x4];
    float lightmapUvScale[4];
};
constexpr std::size_t kInstanceDataBytes = 176;
static_assert(sizeof(InstanceData) == kInstanceDataBytes, "InstanceData's std430 size");

// LightStorage::DirectionalLightData.
constexpr int kShadowCascades = 4;
struct DirectionalLightData {
    float direction[3];
    float energy;
    float color[3];
    float size;
    float specular;
    std::uint32_t mask;
    float softshadowAngle;
    float softShadowScale;
    std::uint32_t blendSplits;
    float shadowOpacity;
    float fadeFrom;
    float fadeTo;
    std::uint32_t sscsIndex; // 4.8: the light's layer of the contact shadow buffer, or kNoContactShadow
    std::uint32_t pad;
    std::uint32_t bakeMode;
    float volumetricFogEnergy;
    float shadowBias[kShadowCascades];
    float shadowNormalBias[kShadowCascades];
    float shadowTransmittanceBias[kShadowCascades];
    float shadowZRange[kShadowCascades];
    float shadowRangeBegin[kShadowCascades];
    float shadowSplitOffsets[kShadowCascades];
    float shadowMatrices[kShadowCascades][kMatrixSize * kMatrixSize];
    float uvScale1[2];
    float uvScale2[2];
    float uvScale3[2];
    float uvScale4[2];
};
constexpr std::size_t kDirectionalLightDataBytes = 464;
static_assert(sizeof(DirectionalLightData) == kDirectionalLightDataBytes, "DirectionalLightData's std140 size");

// The tonemapper's push constant (TonemapPushConstant).
constexpr int kGlowLevels = 7;
struct TonemapPushConstant {
    float bcs[3];
    std::uint32_t flags;
    float pixelSize[2];
    std::uint32_t tonemapper;
    float outputMaxValue;
    std::uint32_t glowTextureSize[2];
    float glowIntensity;
    float glowMapStrength;
    std::uint32_t glowMode;
    float glowLevels[kGlowLevels];
    float exposure;
    float white;
    float autoExposureScale;
    float luminanceMultiplier;
    float tonemapperParams[4];
};
constexpr std::size_t kTonemapPushConstantBytes = 112;
static_assert(sizeof(TonemapPushConstant) == kTonemapPushConstantBytes, "the tonemapper's push constants");

// The scene shader's push constant (DrawCall, without the ubershader's words).
struct DrawCallPushConstant {
    std::uint32_t instanceIndex;
    std::uint32_t uvOffset;
    std::uint32_t multimeshMotionVectorsCurrentOffset;
    std::uint32_t multimeshMotionVectorsPreviousOffset;
};

// ---- Godot's values ---------------------------------------------------------------------------------

constexpr std::uint32_t kSceneDataFlagUseAmbientLight = 1u << 0;
constexpr std::uint32_t kSceneDataFlagUseReflectionColor = 1u << 2; // new in 4.8; the flags after it moved up one
constexpr std::uint32_t kSceneDataFlagUseRoughnessLimiter = 1u << 4;
constexpr std::uint32_t kSceneDataFlagUsePancakeShadows = 1u << 7;
constexpr std::uint32_t kSceneDataFlagInShadowPass = 1u << 8;
constexpr std::uint32_t kNoMaterialFeedback = UINT32_MAX; // _fill_instance_data without texture streaming
constexpr std::uint32_t kNoContactShadow = 0xffffffffu;   // DirectionalLightData::sscs_index
// Light::allow_contact_shadows' default (the per-light setting comes with the light's port, REN-6).
constexpr bool kAllowContactShadows = true;
// The last cascade an orthogonal directional shadow sets (LightInstance's split limit: one split).
constexpr int kOrthogonalShadowLastSplit = 0;
constexpr float kMinBiasSoftShadowScale = 1.0f; // 4.8: the bias scales by MAX(soft_shadow_scale, 1)
constexpr std::uint32_t kInstanceFlagNonUniformScale = 1u << 4;
constexpr std::uint32_t kInstanceFlagFadeShift = 24;
constexpr std::uint32_t kInstanceFadeOpaque = 255;             // fade alpha 1.0 * 255
constexpr std::uint32_t kNoGi = 0xFFFFFFFF;                    // gi_offset_cache with no lightmap or probe
constexpr std::uint32_t kDefaultLayerMask = 1;                 // VisualInstance3D's layers
constexpr std::uint32_t kCameraVisibleLayers = (1u << 20) - 1; // Camera3D's cull mask
constexpr std::uint32_t kAllLightLayers = 0xFFFFFFFF;          // Light3D's cull mask
constexpr std::uint32_t kLightBakeDynamic = 2;                 // Light3D::BAKE_DYNAMIC

// Project defaults (rendering/...): roughness limiter on (0.25, 0.18); hard directional shadows
// (the reference project's soft_shadow_filter_quality = 0: 4 penumbra samples, no soft ones,
// radius 1); positional shadows soft low (8 penumbra, 4 soft); decals and projectors with mipmaps;
// bicubic lightmaps; sky contribution 1.
constexpr bool kRoughnessLimiterEnabled = true;
constexpr float kRoughnessLimiterAmount = 0.25f;
constexpr float kRoughnessLimiterLimit = 0.18f;
constexpr int kDirectionalPenumbraSamples = 4;
constexpr int kDirectionalSoftSamples = 0;
constexpr float kDirectionalShadowQualityRadius = 1.0f;
constexpr int kPenumbraSamples = 8;
constexpr int kSoftSamples = 4;
constexpr float kAmbientSkyContribution = 1.0f;
constexpr float kBackgroundEnergyMultiplier = 1.0f;
constexpr float kExposureNormalization = 1.0f;
constexpr float kLuminanceMultiplier = 1.0f; // Forward+'s render buffers
constexpr float kOutputMaxValue = 1.0f;

// Light defaults Stage A's lights do not set: Light3D's fade start, transmittance bias, opacity,
// volumetric fog energy and range.
constexpr float kShadowFadeStart = 0.8f;
constexpr float kMaxFadeStart = 0.999f; // 1.0 would break smoothstep
constexpr float kTransmittanceBias = 0.05f;
constexpr float kShadowOpacity = 1.0f;
constexpr float kVolumetricFogEnergy = 1.0f;
constexpr float kDirectionalLightRange = 5.0f; // Light3D's range: the shadow pass's z_far
constexpr float kPercent = 100.0f;             // shadow biases are given in hundredths

// _update_shader_quality_settings' project defaults: decals and light projectors filtered with mipmaps
// (rendering/textures/decals/filter and rendering/textures/light_projectors/filter: linear, with mipmaps), bicubic
// lightmaps (rendering/lightmapping/lightmap_gi/use_bicubic_filter), fog without the legacy blending.
constexpr bool kDecalsUseMipmaps = true;
constexpr bool kProjectorsUseMipmaps = true;
constexpr bool kLightmapFilterBicubic = true;
constexpr bool kFogUseLegacyBlending = false;

// RenderForwardClustered's constructor: the scene shader's defines, with the project defaults (the roughness layers
// and the octahedral radiance arrays of rendering/reflections/sky_reflections, SDFGI::LIGHTPROBE_OCT_SIZE,
// MAX_LIGHTMAPS; MAX_DIRECTIONAL_LIGHTS is the cull's) and the project settings at their defaults:
// rendering/shading/overrides/force_vertex_shading, rendering/lights_and_shadows/multi_bounce_occlusion/enabled,
// rendering/reflections/specular_occlusion/enabled, rendering/textures/streaming/enabled (the texture streaming
// module comes with REN-6 checkpoint 6) and rendering/driver/depth_prepass/enable. Godot's REAL_T_IS_DOUBLE build adds
// USE_DOUBLE_PRECISION; Runic's math is single precision.
constexpr int kRoughnessLayers = 8;
constexpr bool kUseRadianceOctmapArray = true;
constexpr int kSdfgiLightprobeOctahedronSize = 6;
constexpr int kMaxLightmaps = 8;
constexpr bool kForceVertexShading = false;
constexpr bool kMultiBounceOcclusion = false;
constexpr bool kSpecularOcclusion = true;
constexpr bool kTextureStreaming = false;
constexpr bool kDepthPrepassEnable = true;

// Clusters: the main pass's builder (32-pixel tiles, 512 elements) and a shadow pass's (1, 32).
constexpr std::uint32_t kClusterSize = 32;
constexpr std::uint32_t kMaxClusteredElements = 512;
constexpr std::uint32_t kShadowClusterSize = 1;
constexpr std::uint32_t kShadowClusterMaxElements = 32;
constexpr std::uint32_t kElementsPerWord = 32;
constexpr std::uint32_t kClusterElementTypes = 5; // ClusterBuilderRD::ELEMENT_TYPE_MAX
// RendererSceneRenderRD::render_buffers_create with this renderer's _render_buffers_can_be_storage and
// _render_buffers_get_preferred_color_format.
constexpr bool kRenderBuffersCanBeStorage = true;
constexpr DataFormat kRenderBuffersPreferredColorFormat = DataFormat::R16G16B16A16Sfloat;
// RendererViewport::_configure_3d_render_buffers with a viewport's defaults: one view, no 3D scaling, MSAA,
// screen-space antialiasing, TAA or debanding, Godot's FSR sharpness, no mipmap bias, 4x anisotropy.
constexpr std::uint32_t kViewportViewCount = 1;
constexpr float kViewportFsrSharpness = 0.2f;
constexpr float kViewportTextureMipmapBias = 0.0f;
constexpr bool kViewportUseTaa = false;
constexpr bool kViewportUseDebanding = false;
constexpr float kDepthPrepassThreshold = 0.99f;
constexpr float kOpaquePassThreshold = 0.0f;
constexpr float kShadowPassThreshold = 0.1f;
constexpr float kDualParaboloidFront = 1.0f;
constexpr float kNoAlphaMultiplier = 1.0f;

constexpr float kReversedZFar = 0.0f; // the depth clear: reversed Z puts the far plane at 0
constexpr float kOpaqueAlpha = 1.0f;  // the scene's color target is opaque
constexpr float kUnshadedAmbient = 1.0f; // the unshaded view mode's ambient light, color and energy
const Math::Vec3 kOverdrawBackground{0.0f};
constexpr bool kOpaqueElements = false; // DrawList's transparent: the opaque passes' pipelines
constexpr bool kTransparentElements = true;
constexpr float kUnitAabbSize = 1.0f; // uncompressed vertices: the unit box
constexpr std::uint32_t kNoUvOffset = 0;
constexpr std::uint32_t kNoMotionVectors = 0;    // no multimesh motion vector offsets
constexpr std::uint32_t kBaseLod = 0;            // the surface's own indices (LOD 0)
// _render_list_template: a pipeline key with no color pass flags, the specialized pipeline (not the ubershader), and
// waiting for it to compile.
constexpr std::uint32_t kNoColorPassFlags = 0;
constexpr std::uint32_t kSpecializedPipeline = 0;
constexpr bool kWaitForCompilation = true;
const Math::Vec3 kLightBasisZ{0.0f, 0.0f, 1.0f}; // a light shines along its basis' -Z; the shader takes +Z

// Buffer sizes: the scene's storage buffers Stage A fills with nothing.
constexpr std::uint32_t kEmptyStorageBytes = 256;
constexpr std::uint32_t kSdfgiUboBytes = 496;       // the SDFGI block's std140 size
constexpr std::uint32_t kVoxelGiUboBytes = 8 * 112; // MAX_VOXEL_GI_INSTANCES VoxelGIData
// SceneState's INSTANCE_DATA_BUFFER_MIN_SIZE: the instances a pass's buffer holds at least.
constexpr std::uint32_t kInstanceDataBufferMinSize = 4096;
// SceneState::instance_buffer, a MultiUmaBuffer<1u>: its one buffer, and a pass's instances written from the start
// (Godot's p_append false).
constexpr std::uint32_t kInstanceBufferCount = 1;
constexpr std::uint32_t kInstanceBuffer = 0;
constexpr bool kNoAppend = false;
using InstanceBuffer = MultiUmaBuffer<kInstanceBufferCount>;
constexpr std::uint32_t kLightmapTextureCount = 16; // MAX_LIGHTMAP_TEXTURES * 2
constexpr std::uint32_t kVoxelGiTextureCount = 8;   // MAX_VOXEL_GI_INSTANCES

// The DFG lookup texture.
constexpr std::uint32_t kDfgSize = 128;
constexpr std::uint32_t kDfgLocalSize = 8;
constexpr std::uint32_t kDfgSet = 0;
constexpr std::uint32_t kDfgBinding = 0;
constexpr std::uint32_t kDfgGroupsDeep = 1; // a 2D texture: one layer of groups

constexpr std::uint32_t kTonemapVertexCount = 3; // one triangle covers the screen (procedural vertices)
constexpr std::uint32_t kTonemapperLinear = 0;
constexpr std::uint32_t kTonemapFlagConvertToSrgb = 1u << 6;
constexpr std::uint32_t kTonemapSourceSet = 0;
constexpr std::uint32_t kTonemapExposureSet = 1;
constexpr std::uint32_t kTonemapGlowSet = 2;
constexpr std::uint32_t kTonemapColorCorrectionSet = 3;
constexpr std::uint32_t kTonemapSetCount = 4;
constexpr std::uint32_t kFirstBinding = 0;
constexpr std::uint32_t kSecondBinding = 1;

// The base set's bindings (set 0).
enum BaseBinding : std::uint32_t {
    kBaseShadowSampler = 2,
    kBaseOmniLights = 3,
    kBaseSpotLights = 4,
    kBaseAreaLights = 5,
    kBaseReflections = 6,
    kBaseDirectionalLights = 7,
    kBaseLightmaps = 8,
    kBaseLightmapCaptures = 9,
    kBaseDecalAtlas = 10,
    kBaseDecalAtlasSrgb = 11,
    kBaseDecals = 12,
    kBaseGlobalShaderUniforms = 13,
    kBaseSdfgi = 14,
    kBaseLinearMipmapSampler = 15,
    kBaseBestFitNormal = 16,
    kBaseDfg = 17,
    kBaseLtcLut1 = 18,
    kBaseLtcLut2 = 19,
    kBaseAreaLightAtlas = 20,
};

// The render pass set's bindings (set 1).
enum RenderPassBinding : std::uint32_t {
    kPassSceneData = 0,
    kPassImplementation = 1,
    kPassInstances = 2,
    kPassRadiance = 3,
    kPassReflectionAtlas = 4,
    kPassShadowAtlas = 5,
    kPassDirectionalShadowAtlas = 6,
    kPassLightmapTextures = 7,
    kPassVoxelGiTextures = 8,
    kPassClusterBuffer = 9,
    kPassDecalSampler = 10,
    kPassProjectorSampler = 11,
    kPassSamplers = 12,
    kPassDepthBuffer = 24,
    kPassColorBuffer = 25,
    kPassNormalRoughness = 26,
    kPassAo = 27,
    kPassAmbient = 28,
    kPassReflection = 29,
    kPassSdfgiLightprobe = 30,
    kPassSdfgiOcclusion = 31,
    kPassVoxelGis = 32,
    kPassVolumetricFog = 33,
    kPassSsil = 34,
    kPassSsr = 35,
    kPassSsrMip = 36,
    kPassSscs = 37, // 4.8: the screen-space contact shadows
};

Uniform BufferUniform(std::uint32_t binding, UniformType type, BufferId buffer) {
    Uniform u;
    u.binding = binding;
    u.uniformType = type;
    u.AppendId(buffer);
    return u;
}

Uniform TextureUniform(std::uint32_t binding, TextureId texture) {
    Uniform u;
    u.binding = binding;
    u.uniformType = UniformType::Texture;
    u.AppendId(texture);
    return u;
}

Uniform TexturesUniform(std::uint32_t binding, TextureId texture, std::uint32_t count) {
    Uniform u;
    u.binding = binding;
    u.uniformType = UniformType::Texture;
    for (std::uint32_t i = 0; i < count; i++) {
        u.AppendId(texture);
    }
    return u;
}

Uniform SamplerUniform(std::uint32_t binding, SamplerId sampler) {
    Uniform u;
    u.binding = binding;
    u.uniformType = UniformType::Sampler;
    u.AppendId(sampler);
    return u;
}

// Godot's UNIFORM_TYPE_SAMPLER_WITH_TEXTURE takes the sampler, then the texture.
Uniform SamplerTextureUniform(std::uint32_t binding, SamplerId sampler, TextureId texture) {
    Uniform u;
    u.binding = binding;
    u.uniformType = UniformType::SamplerWithTexture;
    u.AppendId(sampler);
    u.AppendId(texture);
    return u;
}


// Math::division_round_up.
std::uint32_t DivideRoundUp(std::uint32_t value, std::uint32_t divisor) { return (value + divisor - 1) / divisor; }

std::uint32_t ShiftOfPowerOfTwo(std::uint32_t value) {
    std::uint32_t shift = 0;
    while ((1u << shift) < value) {
        shift++;
    }
    return shift;
}

} // namespace

// ---- the passes ------------------------------------------------------------------------------------

// What one pass binds in set 1: its scene data, implementation data, instances and clusters. The instances are
// Godot's SceneState::instance_buffer, a dynamic storage buffer (the scene shader's set 1, binding 2): a pass written
// again in the same frame writes the next of its buffers. Made at the pass's first use.
struct RenderForwardClustered::Pass {
    BufferId sceneUbo;
    BufferId implementationUbo;
    std::unique_ptr<InstanceBuffer> instanceBuffer;
    BufferId cluster;
    std::uint64_t clusterBytes = 0;
    UniformSetId renderPassSet;
    void Free(RenderDevice &device) {
        FreeRidIfValid(device, renderPassSet); // before what it uses
        FreeRidIfValid(device, cluster);
        if (instanceBuffer) {
            instanceBuffer->Uninit();
        }
        FreeRidIfValid(device, implementationUbo);
        FreeRidIfValid(device, sceneUbo);
    }
};

// RenderBufferDataForwardClustered for one render target: the internal HDR color, the depth, their
// framebuffers, and the tonemapper's source set.
// A render target's buffers: Godot's RenderSceneBuffersRD (the viewport's render_buffers) with the framebuffers and the
// tonemapper's set Phase A makes on its color and depth (Godot's RenderBufferDataForwardClustered and the tonemapper's
// uniform set cache, step 6).
struct RenderForwardClustered::RenderBuffers {
    Extent size;
    std::shared_ptr<RenderSceneBuffersRd> sceneBuffers;
    TextureId color; // the scene buffers' internal texture
    TextureId depth; // the scene buffers' depth texture
    FramebufferId depthFramebuffer;
    FramebufferId colorFramebuffer;
    UniformSetId tonemapSource;
    // The set and the framebuffers go before the textures they were made on.
    void FreeOnTextures(RenderDevice &device) {
        FreeRidIfValid(device, tonemapSource);
        FreeRidIfValid(device, colorFramebuffer);
        FreeRidIfValid(device, depthFramebuffer);
        tonemapSource = UniformSetId();
        colorFramebuffer = FramebufferId();
        depthFramebuffer = FramebufferId();
    }
    void Free(RenderDevice &device) {
        FreeOnTextures(device);
        sceneBuffers.reset(); // frees its textures and samplers
    }
};

struct RenderForwardClustered::Impl {
    TextureId dfg;
    ShaderId dfgShader;
    ComputePipelineId dfgPipeline;
    UniformSetId dfgSet;

    TextureId directionalShadowAtlas;
    FramebufferId directionalShadowFramebuffer;

    BufferId emptyStorage; // omni, spot, area, reflection, lightmap, capture and decal data
    BufferId directionalLights;
    BufferId sdfgiUbo;
    BufferId voxelGiUbo;
    UniformSetId baseSet;

    ShaderId tonemapShader;
    std::unordered_map<FramebufferFormatId, RenderPipelineId> tonemapPipelines; // PipelineCacheRD's, by format
    std::array<UniformSetId, kTonemapSetCount> tonemapSets{}; // set 0 is per render target

    Pass depthPass; // the depth prepass and the opaque pass share its instances and clusters
    Pass opaquePass;
    Pass alphaPass;
    std::vector<Pass> shadowPasses;

    std::unordered_map<Core::Rid, RenderBuffers, Core::RidHash> buffers; // by the texture storage's render target
    std::array<float, kKernelSize> directionalPenumbraKernel{};
    std::array<float, kKernelSize> directionalSoftKernel{};
    std::array<float, kKernelSize> penumbraKernel{};
    std::array<float, kKernelSize> softKernel{};
};

RenderForwardClustered::RenderForwardClustered(RenderDevice &device, TextureStorage &textures,
                                               MaterialStorage &materials, MeshStorage &meshes,
                                               SceneShaderForwardClustered &sceneShader)
    : m_Device(device), m_Textures(textures), m_Materials(materials), m_Meshes(meshes), m_SceneShader(sceneShader),
      m_Impl(std::make_unique<Impl>()) {}

RenderForwardClustered::~RenderForwardClustered() {
    Impl &d = *m_Impl;
    for (auto &[key, buffers] : d.buffers) {
        buffers.Free(m_Device);
    }
    for (Pass &pass : d.shadowPasses) {
        pass.Free(m_Device);
    }
    d.opaquePass.Free(m_Device);
    d.alphaPass.Free(m_Device);
    d.depthPass.Free(m_Device);
    for (UniformSetId &set : d.tonemapSets) {
        FreeRidIfValid(m_Device, set);
    }
    for (auto &[format, pipeline] : d.tonemapPipelines) {
        FreeRidIfValid(m_Device, pipeline);
    }
    FreeRidIfValid(m_Device, d.tonemapShader);
    FreeRidIfValid(m_Device, d.baseSet);
    FreeRidIfValid(m_Device, d.voxelGiUbo);
    FreeRidIfValid(m_Device, d.sdfgiUbo);
    FreeRidIfValid(m_Device, d.directionalLights);
    FreeRidIfValid(m_Device, d.emptyStorage);
    FreeRidIfValid(m_Device, d.directionalShadowFramebuffer);
    FreeRidIfValid(m_Device, d.directionalShadowAtlas);
    FreeRidIfValid(m_Device, d.dfgSet);
    FreeRidIfValid(m_Device, d.dfgPipeline);
    FreeRidIfValid(m_Device, d.dfgShader);
    FreeRidIfValid(m_Device, d.dfg);
}

Core::Result<void> RenderForwardClustered::Initialize() {
    Impl &d = *m_Impl;
    const MaterialStorage::Samplers &samplers = m_Materials.SamplersRdGetDefault();

    VogelDisk(d.directionalPenumbraKernel.data(), kDirectionalPenumbraSamples);
    VogelDisk(d.directionalSoftKernel.data(), kDirectionalSoftSamples);
    VogelDisk(d.penumbraKernel.data(), kPenumbraSamples);
    VogelDisk(d.softKernel.data(), kSoftSamples);

    UpdateShaderQualitySettings();

    // DFG LUT: integrate_dfg.glsl into a 128 x 128 RG16F texture (RGBA16F until 4.8), once.
    {
        TextureFormat format;
        format.format = DataFormat::R16G16Sfloat;
        format.width = kDfgSize;
        format.height = kDfgSize;
        format.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::Storage);
        d.dfg = m_Device.TextureCreate(format, TextureView());
        if (d.dfg) {
            m_Device.SetResourceName(d.dfg, kDFGLookupName);
        }
        const std::optional<BakedShaderSource> shader = kIntegrateDfg.Source();
        d.dfgShader = shader ? m_Device.ShaderCreateFromSpirv(shader->stages, shader->name) : ShaderId{};
        if (!d.dfg || !d.dfgShader) {
            return Core::Fail("the DFG lookup texture or its shader");
        }
        d.dfgPipeline = m_Device.ComputePipelineCreate(d.dfgShader);
        if (d.dfgPipeline) {
            m_Device.SetResourceName(d.dfgPipeline, kIntegrateDFGName);
        }
        Uniform image;
        image.binding = kDfgBinding;
        image.uniformType = UniformType::StorageImage;
        image.AppendId(d.dfg);
        d.dfgSet = m_Device.UniformSetCreate(SpanOfOne(image), d.dfgShader, kDfgSet);
        if (!d.dfgPipeline || !d.dfgSet) {
            return Core::Fail("the DFG pipeline or its uniform set");
        }
        const ComputeListId list = m_Device.ComputeListBegin();
        m_Device.ComputeListBindComputePipeline(list, d.dfgPipeline);
        m_Device.ComputeListBindUniformSet(list, d.dfgSet, kDfgSet);
        const std::uint32_t groups = DivideRoundUp(kDfgSize, kDfgLocalSize);
        m_Device.ComputeListDispatch(list, groups, groups, kDfgGroupsDeep);
        m_Device.ComputeListEnd();
    }

    // The directional shadow atlas (16-bit depth); the shadow sampler the base set binds is the scene shader's.
    {
        TextureFormat format;
        format.format = DataFormat::D16Unorm;
        format.width = SceneCull::kDirectionalShadowSize;
        format.height = SceneCull::kDirectionalShadowSize;
        format.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::DepthStencilAttachment);
        d.directionalShadowAtlas = m_Device.TextureCreate(format, TextureView());
        if (d.directionalShadowAtlas) {
            m_Device.SetResourceName(d.directionalShadowAtlas, kDirectionalShadowAtlasName);
            d.directionalShadowFramebuffer = m_Device.FramebufferCreate({d.directionalShadowAtlas});
        }
        if (d.directionalShadowFramebuffer) {
            m_Device.SetResourceName(d.directionalShadowFramebuffer, kDirectionalShadowName);
        }
        if (!d.directionalShadowFramebuffer) {
            return Core::Fail("the directional shadow atlas");
        }
    }

    // _update_render_base_uniform_set.
    {
        const std::vector<std::uint8_t> zeros(kEmptyStorageBytes);
        d.emptyStorage = m_Device.StorageBufferCreate(kEmptyStorageBytes, zeros);
        d.directionalLights =
            m_Device.UniformBufferCreate(std::uint32_t(SceneCull::kMaxDirectionalLights * kDirectionalLightDataBytes));
        d.sdfgiUbo = m_Device.UniformBufferCreate(kSdfgiUboBytes);
        d.voxelGiUbo = m_Device.UniformBufferCreate(kVoxelGiUboBytes);
        if (!d.emptyStorage || !d.directionalLights || !d.sdfgiUbo || !d.voxelGiUbo) {
            return Core::Fail("the scene's base buffers");
        }
        m_Device.SetResourceName(d.emptyStorage, kEmptySceneDataName);
        m_Device.SetResourceName(d.directionalLights, kDirectionalLightsName);
        m_Device.SetResourceName(d.sdfgiUbo, kSDFGIName);
        m_Device.SetResourceName(d.voxelGiUbo, kVoxelGIName);
        const TextureId white = m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
        const TextureId black = m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        std::vector<Uniform> uniforms = {
            SamplerUniform(kBaseShadowSampler, m_SceneShader.shadowSampler),
            BufferUniform(kBaseOmniLights, UniformType::StorageBuffer, d.emptyStorage),
            BufferUniform(kBaseSpotLights, UniformType::StorageBuffer, d.emptyStorage),
            BufferUniform(kBaseAreaLights, UniformType::StorageBuffer, d.emptyStorage),
            BufferUniform(kBaseReflections, UniformType::StorageBuffer, d.emptyStorage),
            BufferUniform(kBaseDirectionalLights, UniformType::UniformBuffer, d.directionalLights),
            BufferUniform(kBaseLightmaps, UniformType::StorageBuffer, d.emptyStorage),
            BufferUniform(kBaseLightmapCaptures, UniformType::StorageBuffer, d.emptyStorage),
            TextureUniform(kBaseDecalAtlas, white),
            TextureUniform(kBaseDecalAtlasSrgb, white),
            BufferUniform(kBaseDecals, UniformType::StorageBuffer, d.emptyStorage),
            BufferUniform(kBaseGlobalShaderUniforms, UniformType::StorageBuffer,
                          m_Materials.GlobalShaderUniformsGetStorageBuffer()),
            BufferUniform(kBaseSdfgi, UniformType::UniformBuffer, d.sdfgiUbo),
            SamplerUniform(kBaseLinearMipmapSampler,
                           samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                               RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED)),
            TextureUniform(kBaseBestFitNormal, white), // read by the normal-roughness pass only (REN-6)
            TextureUniform(kBaseDfg, d.dfg),
            TextureUniform(kBaseLtcLut1, white), // area lights only (REN-6); 4.8: a texture, not a sampler
            TextureUniform(kBaseLtcLut2, white),
            TextureUniform(kBaseAreaLightAtlas, black),
        };
        d.baseSet = m_Device.UniformSetCreate(uniforms, m_SceneShader.defaultShaderRd, SCENE_UNIFORM_SET);
        if (!d.baseSet) {
            return Core::Fail("the scene's base uniform set");
        }
    }

    // The tonemapper: its shader and the sets that do not change (its pipelines are made per target format).
    {
        const std::optional<BakedShaderSource> shader = kTonemap.Source();
        d.tonemapShader = shader ? m_Device.ShaderCreateFromSpirv(shader->stages, shader->name) : ShaderId{};
        if (!d.tonemapShader) {
            return Core::Fail("the tonemapper's shader");
        }
        const SamplerId linearClamp =
            samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        const SamplerId linearMipmapClamp = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                                                RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        const Uniform exposure = SamplerTextureUniform(
            kFirstBinding, linearClamp, m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE));
        d.tonemapSets[kTonemapExposureSet] =
            m_Device.UniformSetCreate(SpanOfOne(exposure), d.tonemapShader, kTonemapExposureSet);
        const std::vector<Uniform> glow = {
            SamplerTextureUniform(kFirstBinding, linearMipmapClamp,
                                  m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_BLACK)),
            SamplerTextureUniform(kSecondBinding, linearMipmapClamp,
                                  m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE))};
        d.tonemapSets[kTonemapGlowSet] = m_Device.UniformSetCreate(glow, d.tonemapShader, kTonemapGlowSet);
        const Uniform colorCorrection = SamplerTextureUniform(
            kFirstBinding, linearClamp, m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE));
        d.tonemapSets[kTonemapColorCorrectionSet] =
            m_Device.UniformSetCreate(SpanOfOne(colorCorrection), d.tonemapShader, kTonemapColorCorrectionSet);
        if (!d.tonemapSets[kTonemapExposureSet] || !d.tonemapSets[kTonemapGlowSet] ||
            !d.tonemapSets[kTonemapColorCorrectionSet]) {
            return Core::Fail("the tonemapper's uniform sets");
        }
    }
    return {};
}

RenderForwardClustered::RenderBuffers *RenderForwardClustered::BuffersFor(Core::Rid renderTarget, Extent size) {
    Impl &d = *m_Impl;
    auto found = d.buffers.find(renderTarget);
    if (found != d.buffers.end()) {
        if (found->second.size == size) {
            return &found->second;
        }
        // The render target was resized: its buffers are configured again, as Godot's viewport configures its render
        // buffers again, after the framebuffers and the set made on their textures.
        found->second.FreeOnTextures(m_Device);
    } else {
        // RendererSceneRenderRD::render_buffers_create. Its set_vrs comes with VRS (checkpoint 5), and its
        // setup_render_buffer_data, which gives the buffers this renderer's RenderBufferDataForwardClustered and GI's
        // RenderBuffersGI, with the rest of this renderer (step 6) and GI (checkpoint 4).
        RenderBuffers made;
        made.sceneBuffers =
            std::make_shared<RenderSceneBuffersRd>(m_Device.GetRenderingDevice(), m_Textures, m_Materials);
        made.sceneBuffers->SetCanBeStorage(kRenderBuffersCanBeStorage);
        made.sceneBuffers->SetMaxClusterElements(kMaxClusteredElements);
        made.sceneBuffers->SetPreferredDataFormat(kRenderBuffersPreferredColorFormat);
        found = d.buffers.emplace(renderTarget, std::move(made)).first;
    }
    RenderBuffers &buffers = found->second;
    buffers.size = size;

    // RendererViewport::_configure_3d_render_buffers with a viewport's defaults: its bilinear scaling at a scale of 1
    // is no scaling, so the internal size is the target's and the mipmap bias the viewport's. The viewports come with
    // step 6.
    const Math::IVec2 targetSize(static_cast<int>(size.width), static_cast<int>(size.height));
    RenderSceneBuffersConfiguration config;
    config.SetRenderTarget(renderTarget);
    config.SetInternalSize(targetSize);
    config.SetTargetSize(targetSize);
    config.SetViewCount(kViewportViewCount);
    config.SetScaling3dMode(RSE::VIEWPORT_SCALING_3D_MODE_OFF);
    config.SetMsaa3d(RSE::VIEWPORT_MSAA_DISABLED);
    config.SetScreenSpaceAa(RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED);
    config.SetFsrSharpness(kViewportFsrSharpness);
    config.SetTextureMipmapBias(kViewportTextureMipmapBias);
    config.SetAnisotropicFilteringLevel(RSE::VIEWPORT_ANISOTROPY_4X);
    config.SetUseTaa(kViewportUseTaa);
    config.SetUseDebanding(kViewportUseDebanding);
    buffers.sceneBuffers->Configure(&config);

    buffers.color = buffers.sceneBuffers->GetInternalTexture();
    buffers.depth = buffers.sceneBuffers->GetDepthTexture();
    if (buffers.color && buffers.depth) {
        buffers.depthFramebuffer = m_Device.FramebufferCreate({buffers.depth});
        buffers.colorFramebuffer = m_Device.FramebufferCreate({buffers.color, buffers.depth});
        const Uniform source =
            SamplerTextureUniform(kFirstBinding,
                                  m_Materials.SamplersRdGetDefault().GetSampler(
                                      RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED),
                                  buffers.color);
        buffers.tonemapSource = m_Device.UniformSetCreate(SpanOfOne(source), d.tonemapShader, kTonemapSourceSet);
    }
    if (!buffers.depthFramebuffer || !buffers.colorFramebuffer || !buffers.tonemapSource) {
        buffers.Free(m_Device);
        d.buffers.erase(found);
        return nullptr;
    }
    return &buffers;
}

void RenderForwardClustered::ForgetRenderTarget(Core::Rid renderTarget) {
    Impl &d = *m_Impl;
    if (const auto found = d.buffers.find(renderTarget); found != d.buffers.end()) {
        found->second.Free(m_Device);
        d.buffers.erase(found);
    }
}

// LightStorage::update_light_buffers, the directional lights.
bool RenderForwardClustered::UpdateLights(const CulledScene &data) {
    std::vector<DirectionalLightData> lights(SceneCull::kMaxDirectionalLights);
    std::memset(lights.data(), 0, lights.size() * sizeof(DirectionalLightData));
    const Math::Mat4 inverseTransform = AffineInverse(data.camTransform);
    std::uint32_t directionalContactShadowsCount = 0;
    for (std::size_t i = 0; i < data.lights.size(); i++) {
        const RenderLight &light = data.lights[i];
        DirectionalLightData &l = lights[i];
        const Math::Vec3 direction =
            Math::Normalize(Math::Mat3(inverseTransform) * (Math::Mat3(light.transform) * kLightBasisZ));
        l.direction[0] = direction.x;
        l.direction[1] = direction.y;
        l.direction[2] = direction.z;
        l.energy = light.spec.energy * Math::kPi;
        const Math::Vec3 color = SrgbToLinear(light.spec.color);
        l.color[0] = color.x;
        l.color[1] = color.y;
        l.color[2] = color.z;
        l.specular = light.spec.specular;
        l.volumetricFogEnergy = kVolumetricFogEnergy;
        l.mask = kAllLightLayers;
        l.size = 0.0f; // 1 - cos(0): Stage A's lights have no angular size
        l.shadowOpacity = light.shadow ? kShadowOpacity : 0.0f;
        l.sscsIndex = (light.shadow && kAllowContactShadows) ? directionalContactShadowsCount++ : kNoContactShadow;
        l.bakeMode = kLightBakeDynamic;
        if (!light.shadow) {
            continue;
        }
        const DirectionalShadow &shadow = *light.shadow;
        l.softShadowScale = light.spec.shadowBlur * kDirectionalShadowQualityRadius; // PCF: no angle
        l.softshadowAngle = 0.0f;
        l.blendSplits = 0;
        for (int j = 0; j < kShadowCascades; j++) {
            // Orthogonal: cascade 0 is set; the others keep Godot's empty ShadowTransform.
            const bool set = j <= kOrthogonalShadowLastSplit;
            const Math::Mat4 camera = set ? shadow.projection : Math::Mat4(1.0f);
            const Math::Mat4 transform = set ? shadow.transform : Math::Mat4(1.0f);
            const Math::Rect atlasRect = set ? shadow.atlasRectNorm : Math::Rect{};
            const Math::Mat4 matrix = DepthCorrection(false, true, false) * camera;
            const Math::Mat4 modelview = Math::Inverse(inverseTransform * transform);
            const Math::Mat4 shadowMatrix = LightAtlasRect(atlasRect) * LightBias() * matrix * modelview;
            l.shadowSplitOffsets[j] = set ? shadow.split : 0.0f; // 4.8: j <= limit ? split[j] : 0
            const float biasScale =
                (set ? shadow.biasScale : 0.0f) * std::max(l.softShadowScale, kMinBiasSoftShadowScale);
            l.shadowBias[j] = light.spec.shadowBias / kPercent * biasScale;
            l.shadowNormalBias[j] = light.spec.shadowNormalBias * (set ? shadow.shadowTexelSize : 0.0f);
            l.shadowTransmittanceBias[j] = kTransmittanceBias / kPercent * biasScale;
            l.shadowZRange[j] = set ? shadow.zFar : 0.0f;
            l.shadowRangeBegin[j] = set ? shadow.rangeBegin : 0.0f;
            StoreCamera(shadowMatrix, l.shadowMatrices[j]);
            const Math::Vec2 uvScale = (set ? shadow.uvScale : Math::Vec2(0.0f)) * atlasRect.size;
            float *uv = j == 0 ? l.uvScale1 : j == 1 ? l.uvScale2 : j == 2 ? l.uvScale3 : l.uvScale4;
            uv[0] = uvScale.x;
            uv[1] = uvScale.y;
        }
        // 4.8: the fade follows the last split the light uses.
        l.fadeFrom = -l.shadowSplitOffsets[kOrthogonalShadowLastSplit] * std::min(kShadowFadeStart, kMaxFadeStart);
        l.fadeTo = -l.shadowSplitOffsets[kOrthogonalShadowLastSplit];
    }
    return static_cast<bool>(m_Device.BufferUpdate(m_Impl->directionalLights, kBufferStart,
                                                   std::uint32_t(lights.size() * sizeof(DirectionalLightData)),
                                                   lights.data()));
}

// _setup_environment (update_ubo and the implementation data), _fill_instance_data and
// _setup_render_pass_uniform_set for one pass.
bool RenderForwardClustered::PreparePass(Pass &pass, const std::vector<RenderSurface> &surfaces,
                                         const SceneDataInput &scene, Extent screenSize, std::uint32_t clusterSize,
                                         std::uint32_t clusterMaxElements, bool useDirectionalShadowAtlas,
                                         const RenderBuffers *buffers) {
    Impl &d = *m_Impl;
    // RenderSceneDataRD::update_ubo.
    SceneUboData data;
    std::memset(&data, 0, sizeof(data));
    SceneUbo &ubo = data.ubo;
    const Math::Mat4 projection = DepthCorrection(scene.flipY) * scene.camProjection;
    StoreCamera(projection, ubo.projectionMatrix);
    StoreCamera(Math::Inverse(projection), ubo.invProjectionMatrix);
    StoreTransformTransposed3x4(scene.camTransform, ubo.invViewMatrix);
    StoreTransformTransposed3x4(AffineInverse(scene.camTransform), ubo.viewMatrix);
    StoreCamera(projection, ubo.projectionMatrixView[0]); // view_count 1: view_projection[0] is the camera's
    StoreCamera(Math::Inverse(projection), ubo.invProjectionMatrixView[0]);
    StoreTransform(scene.mainCamTransform, ubo.mainCamInvViewMatrix);
    ubo.zFar = scene.zFar;
    ubo.zNear = scene.zNear;
    ubo.flags = scene.pancakeShadows ? kSceneDataFlagUsePancakeShadows : 0;
    std::memcpy(ubo.directionalPenumbraShadowKernel, d.directionalPenumbraKernel.data(),
                sizeof(ubo.directionalPenumbraShadowKernel));
    std::memcpy(ubo.directionalSoftShadowKernel, d.directionalSoftKernel.data(),
                sizeof(ubo.directionalSoftShadowKernel));
    std::memcpy(ubo.penumbraShadowKernel, d.penumbraKernel.data(), sizeof(ubo.penumbraShadowKernel));
    std::memcpy(ubo.softShadowKernel, d.softKernel.data(), sizeof(ubo.softShadowKernel));
    ubo.cameraVisibleLayers = kCameraVisibleLayers;
    ubo.passAlphaMultiplier = kNoAlphaMultiplier; // opaque buffers without a motion pass
    ubo.viewportSize[0] = float(screenSize.width);
    ubo.viewportSize[1] = float(screenSize.height);
    ubo.screenPixelSize[0] = 1.0f / float(screenSize.width);
    ubo.screenPixelSize[1] = 1.0f / float(screenSize.height);
    ubo.directionalShadowPixelSize[0] = scene.directionalShadowPixelSize.x;
    ubo.directionalShadowPixelSize[1] = scene.directionalShadowPixelSize.y;
    ubo.directionalLightCount = scene.directionalLightCount;
    ubo.dualParaboloidSide = scene.dualParaboloidSide;
    ubo.opaquePrepassThreshold = scene.opaquePrepassThreshold;
    ubo.flags |= scene.shadowPass ? kSceneDataFlagInShadowPass : 0;
    if (scene.unshaded) {
        // VIEWPORT_DEBUG_DRAW_UNSHADED: an ambient light of 1 in place of the environment's.
        ubo.flags |= kSceneDataFlagUseAmbientLight;
        ubo.ambientLightColorEnergy[0] = kUnshadedAmbient;
        ubo.ambientLightColorEnergy[1] = kUnshadedAmbient;
        ubo.ambientLightColorEnergy[2] = kUnshadedAmbient;
        ubo.ambientLightColorEnergy[3] = kUnshadedAmbient;
        ubo.fogDepthEnd = ubo.zFar;
    } else if (scene.environment != nullptr) {
        // BG_COLOR with AMBIENT_SOURCE_COLOR.
        ubo.ambientLightColorEnergy[3] = kBackgroundEnergyMultiplier;
        ubo.ambientColorSkyMix = kAmbientSkyContribution;
        const Math::Vec3 ambient = SrgbToLinear(scene.environment->ambientColor) * scene.environment->ambientEnergy;
        ubo.ambientLightColorEnergy[0] = ambient.x;
        ubo.ambientLightColorEnergy[1] = ambient.y;
        ubo.ambientLightColorEnergy[2] = ambient.z;
        ubo.flags |= kSceneDataFlagUseAmbientLight;
        // 4.8: REFLECTION_SOURCE_BG with BG_COLOR reflects the background color.
        ubo.flags |= kSceneDataFlagUseReflectionColor;
        const Math::Vec3 reflection = SrgbToLinear(scene.environment->backgroundColor) * kBackgroundEnergyMultiplier;
        ubo.reflectionColor[0] = reflection.x;
        ubo.reflectionColor[1] = reflection.y;
        ubo.reflectionColor[2] = reflection.z;
        ubo.fogDepthEnd = ubo.zFar; // fog is off; its depth end follows z_far as Godot's does
    } else {
        // No environment: the default clear color (black for a shadow pass) as the ambient light.
        ubo.flags |= kSceneDataFlagUseAmbientLight;
        ubo.ambientLightColorEnergy[3] = kBackgroundEnergyMultiplier;
    }
    ubo.emissiveExposureNormalization = kExposureNormalization;
    ubo.iblExposureNormalization = kExposureNormalization;
    const bool roughnessLimiter = scene.opaqueRenderBuffers && kRoughnessLimiterEnabled;
    ubo.flags |= roughnessLimiter ? kSceneDataFlagUseRoughnessLimiter : 0;
    ubo.roughnessLimiterAmount = kRoughnessLimiterAmount;
    ubo.roughnessLimiterLimit = kRoughnessLimiterLimit;

    // The implementation data.
    ImplementationUbo implementation;
    std::memset(&implementation, 0, sizeof(implementation));
    implementation.clusterShift = ShiftOfPowerOfTwo(clusterSize);
    implementation.maxClusterElementCountDiv32 = clusterMaxElements / kElementsPerWord;
    const std::uint32_t clusterWidth = DivideRoundUp(screenSize.width, clusterSize);
    const std::uint32_t clusterHeight = DivideRoundUp(screenSize.height, clusterSize);
    implementation.clusterTypeSize =
        clusterWidth * clusterHeight * (implementation.maxClusterElementCountDiv32 + kElementsPerWord);
    implementation.clusterWidth = clusterWidth;

    if (!pass.sceneUbo) {
        pass.sceneUbo = m_Device.UniformBufferCreate(sizeof(SceneUboData));
        pass.implementationUbo = m_Device.UniformBufferCreate(sizeof(ImplementationUbo));
        if (pass.sceneUbo && pass.implementationUbo) {
            m_Device.SetResourceName(pass.sceneUbo, kSceneDataName);
            m_Device.SetResourceName(pass.implementationUbo, kImplementationDataName);
        }
    }
    if (!pass.sceneUbo || !pass.implementationUbo ||
        !m_Device.BufferUpdate(pass.sceneUbo, kBufferStart, sizeof(data), &data) ||
        !m_Device.BufferUpdate(pass.implementationUbo, kBufferStart, sizeof(implementation), &implementation)) {
        return false;
    }

    // _fill_instance_data.
    std::vector<InstanceData> instances(std::max<std::size_t>(surfaces.size(), 1));
    std::memset(instances.data(), 0, instances.size() * sizeof(InstanceData));
    for (std::size_t i = 0; i < surfaces.size(); i++) {
        const RenderSurface &surface = surfaces[i];
        InstanceData &instance = instances[i];
        StoreTransformTransposed3x4(surface.transform, instance.transform);
        StoreTransformTransposed3x4(surface.transform, instance.prevTransform);
        instance.flags = (surface.nonUniformScale ? kInstanceFlagNonUniformScale : 0) |
                         (kInstanceFadeOpaque << kInstanceFlagFadeShift);
        instance.giOffset = kNoGi;
        instance.layerMask = kDefaultLayerMask;
        // Uncompressed attributes: the unit box and no uv scale.
        instance.compressedAabbSize[0] = instance.compressedAabbSize[1] = instance.compressedAabbSize[2] =
            kUnitAabbSize;
        instance.materialFeedbackIndex = kNoMaterialFeedback;
    }
    // SceneState::grow_instance_buffer, and _fill_instance_data's copy into the mapped buffer.
    if (!pass.instanceBuffer) {
        pass.instanceBuffer = std::make_unique<InstanceBuffer>(m_Device.GetRenderingDevice(), kInstanceDataName);
    }
    InstanceBuffer &instanceBuffer = *pass.instanceBuffer;
    const std::uint32_t elementTotal = std::uint32_t(surfaces.size());
    if (elementTotal > 0) {
        if (instanceBuffer.GetSize(kInstanceBuffer) < elementTotal * sizeof(InstanceData)) {
            FreeRidIfValid(m_Device, pass.renderPassSet); // it uses the buffer
            instanceBuffer.Uninit();
            const std::uint32_t newSize = std::bit_ceil(std::max(kInstanceDataBufferMinSize, elementTotal));
            instanceBuffer.SetStorageSize(kInstanceBuffer, std::uint32_t(newSize * sizeof(InstanceData)));
        }

        instanceBuffer.PrepareForMap(kNoAppend);
        void *gpuData = instanceBuffer.MapRawForUpload(kInstanceBuffer);
        if (gpuData == nullptr) {
            return false;
        }
        std::memcpy(gpuData, instances.data(), elementTotal * sizeof(InstanceData));
        m_Device.GetRenderingDevice().BufferFlush(instanceBuffer.Get(kInstanceBuffer));
    }

    // The cluster buffer: ClusterBuilderRD's for the main passes (empty: Stage A has no positional
    // lights, decals or probes), default_vec4_xform_buffer's stand-in for a shadow pass.
    BufferId cluster = d.emptyStorage;
    if (buffers != nullptr) {
        const std::uint64_t bytes = std::uint64_t(clusterWidth) * clusterHeight *
                                    (kMaxClusteredElements / kElementsPerWord + kElementsPerWord) *
                                    kClusterElementTypes * sizeof(std::uint32_t);
        if (pass.clusterBytes != bytes) {
            FreeRidIfValid(m_Device, pass.renderPassSet); // it uses the buffer (Godot frees it with the buffer)
            FreeRidIfValid(m_Device, pass.cluster);
            const std::vector<std::uint8_t> zeros(bytes);
            pass.cluster = m_Device.StorageBufferCreate(std::uint32_t(bytes), zeros);
            if (pass.cluster) {
                m_Device.SetResourceName(pass.cluster, kClusterName);
            }
            pass.clusterBytes = bytes;
        }
        cluster = pass.cluster;
    }

    // _setup_render_pass_uniform_set.
    if (instanceBuffer.GetSize(kInstanceBuffer) == 0) {
        // Any buffer will do since it's not used, so just create one.
        // We can't use scene_shader.default_vec4_xform_buffer because it's not dynamic.
        instanceBuffer.SetStorageSize(kInstanceBuffer,
                                      std::uint32_t(kInstanceDataBufferMinSize * sizeof(InstanceData)));
        instanceBuffer.PrepareForUpload();
    }
    const BufferId instanceBufferRd(instanceBuffer.Get(kInstanceBuffer));
    const TextureId black = m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
    const TextureId depthDefault = m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
    const MaterialStorage::Samplers &samplers = m_Materials.SamplersRdGetDefault();
    const SamplerId linearMipmapClamp = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                                            RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
    std::vector<Uniform> uniforms = {
        BufferUniform(kPassSceneData, UniformType::UniformBuffer, pass.sceneUbo),
        BufferUniform(kPassImplementation, UniformType::UniformBuffer, pass.implementationUbo),
        BufferUniform(kPassInstances, UniformType::StorageBufferDynamic, instanceBufferRd),
        TextureUniform(kPassRadiance,
                       m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK)),
        TextureUniform(kPassReflectionAtlas,
                       m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK)),
        TextureUniform(kPassShadowAtlas, depthDefault),
        TextureUniform(kPassDirectionalShadowAtlas,
                       useDirectionalShadowAtlas ? d.directionalShadowAtlas : depthDefault),
        TexturesUniform(kPassLightmapTextures,
                        m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE),
                        kLightmapTextureCount),
        TexturesUniform(kPassVoxelGiTextures,
                        m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE),
                        kVoxelGiTextureCount),
        BufferUniform(kPassClusterBuffer, UniformType::StorageBuffer, cluster),
        SamplerUniform(kPassDecalSampler, linearMipmapClamp),
        SamplerUniform(kPassProjectorSampler, linearMipmapClamp),
        TextureUniform(kPassDepthBuffer, depthDefault),
        TextureUniform(kPassColorBuffer, black),
        TextureUniform(kPassNormalRoughness, m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_NORMAL)),
        TextureUniform(kPassAo, black),
        TextureUniform(kPassAmbient, black),
        TextureUniform(kPassReflection, black),
        TextureUniform(kPassSdfgiLightprobe,
                       m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE)),
        TextureUniform(kPassSdfgiOcclusion,
                       m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE)),
        BufferUniform(kPassVoxelGis, UniformType::UniformBuffer, d.voxelGiUbo),
        TextureUniform(kPassVolumetricFog, m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE)),
        TextureUniform(kPassSsil, black),
        TextureUniform(kPassSsr, black),
        TextureUniform(kPassSsrMip, black),
        TextureUniform(kPassSscs, m_Textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK)),
    };
    samplers.AppendUniforms(uniforms, kPassSamplers);
    FreeRidIfValid(m_Device, pass.renderPassSet);
    pass.renderPassSet = m_Device.UniformSetCreate(uniforms, m_SceneShader.defaultShaderRd, RENDER_PASS_UNIFORM_SET);
    return static_cast<bool>(pass.renderPassSet);
}

// _render_list_template: each element with its pipeline, sets, vertex array and instance index.
void RenderForwardClustered::DrawList(const Pass &pass, const std::vector<RenderSurface> &surfaces, std::size_t first,
                                      std::size_t count, SceneShader::PipelineVersion version, bool reverseCull,
                                      FramebufferFormatId format, bool transparent) {
    Impl &d = *m_Impl;
    for (std::size_t i = first; i < first + count; i++) {
        const RenderSurface &element = surfaces[i];
        // The material storage updated the queued materials before the frame (Godot's
        // Utilities::update_dirty_resources); the cull gave a material whose shader compiled (else the default).
        SceneShader::ShaderData &shader = *element.material->shaderData;

        // Determine the cull variant (the double-sided shadows and the material and SDF passes come with the rest
        // of the template, step 6, part 3).
        bool mirror = element.mirror;
        if (reverseCull) {
            mirror = !mirror;
        }
        const SceneShader::ShaderData::CullVariant cullVariant =
            mirror ? SceneShader::ShaderData::CULL_VARIANT_REVERSED : SceneShader::ShaderData::CULL_VARIANT_NORMAL;

        SceneShader::ShaderData::PipelineKey pipelineKey;
        pipelineKey.primitiveType = m_Meshes.MeshSurfaceGetPrimitive(element.surface);

        // The base specialization as is: the multimesh, material feedback, soft shadow, projector, lightmap and
        // forward GI bits of each element come with the rest of the template.
        const SceneShader::ShaderSpecialization pipelineSpecialization = m_SceneShader.defaultSpecialization;

        pipelineKey.colorPassFlags = kNoColorPassFlags;
        if (version == SceneShader::PIPELINE_VERSION_COLOR_PASS && transparent) {
            pipelineKey.colorPassFlags |= SceneShader::PIPELINE_COLOR_PASS_FLAG_TRANSPARENT;
        }
        pipelineKey.version = version;

        pipelineKey.framebufferFormatId = format;
        pipelineKey.wireframe = m_Wireframe;
        pipelineKey.ubershader = kSpecializedPipeline;

        const bool emulatePointSize = shader.usesPointSize && m_SceneShader.emulatePointSize;

        const CullMode cullMode = shader.GetCullModeFromCullVariant(cullVariant);
        // Skeleton and blend shape: the mesh instances come with REN-6 checkpoint 6, the surface's own arrays here.
        VertexArrayId vertexArrayRd;
        VertexFormatId vertexFormat = kInvalidFormatId;
        const bool pipelineMotionVectors =
            pipelineKey.colorPassFlags & SceneShader::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
        const std::uint64_t inputMask =
            shader.GetVertexInputMask(pipelineKey.version, pipelineKey.colorPassFlags, pipelineKey.ubershader);
        m_Meshes.MeshSurfaceGetVertexArraysAndFormat(element.surface, inputMask, pipelineMotionVectors,
                                                     emulatePointSize, vertexArrayRd, vertexFormat);

        pipelineKey.vertexFormatId = vertexFormat;
        pipelineKey.shaderSpecialization = pipelineSpecialization;
        pipelineKey.cullMode = cullMode;

        // The specialized pipeline, waited for: Godot tries it without waiting and falls back to the ubershader,
        // whose push constant comes with the rest of the template (step 6, part 3).
        const RenderPipelineId pipeline = shader.pipelineHashMap.GetPipeline(
            pipelineKey, pipelineKey.Hash(), kWaitForCompilation, RSE::PIPELINE_SOURCE_SPECIALIZATION);
        if (!pipeline) {
            continue;
        }
        m_Device.DrawListBindRenderPipeline(m_CurrentList, pipeline);
        m_Device.DrawListBindUniformSet(m_CurrentList, d.baseSet, SCENE_UNIFORM_SET);
        m_Device.DrawListBindUniformSet(m_CurrentList, pass.renderPassSet, RENDER_PASS_UNIFORM_SET);
        m_Device.DrawListBindUniformSet(m_CurrentList, m_SceneShader.defaultVec4XformUniformSet,
                                        TRANSFORMS_UNIFORM_SET);
        if (element.material->uniformSet) {
            m_Device.DrawListBindUniformSet(m_CurrentList, element.material->uniformSet, MATERIAL_UNIFORM_SET);
        }
        // The LODs (mesh_surface_get_lod) come with the rest of the pass (step 6): the surface's own indices.
        const IndexArrayId indexArrayRd = m_Meshes.MeshSurfaceGetIndexArray(element.surface, kBaseLod);
        m_Device.DrawListBindVertexArray(m_CurrentList, vertexArrayRd);
        if (indexArrayRd.IsValid()) {
            m_Device.DrawListBindIndexArray(m_CurrentList, indexArrayRd);
        }
        const DrawCallPushConstant push{std::uint32_t(i), kNoUvOffset, kNoMotionVectors, kNoMotionVectors};
        m_Device.DrawListSetPushConstant(m_CurrentList, &push, sizeof(push));
        m_Device.DrawListDraw(m_CurrentList, indexArrayRd.IsValid());
    }
}

std::uint32_t RenderForwardClustered::IndicesToPrimitives(RSE::PrimitiveType primitive, std::uint32_t indices) {
    static const std::uint32_t divisor[RSE::PRIMITIVE_MAX] = {1, 2, 1, 3, 1};
    static const std::uint32_t subtractor[RSE::PRIMITIVE_MAX] = {0, 0, 1, 0, 2};
    return (indices - subtractor[primitive]) / divisor[primitive];
}

void RenderForwardClustered::UpdateShaderQualitySettings() {
    SceneShader::ShaderSpecialization specialization = {};
    specialization.bits0.decalUseMipmaps = kDecalsUseMipmaps;
    specialization.bits0.projectorUseMipmaps = kProjectorsUseMipmaps;

    specialization.bits0.softShadowSamples = std::uint32_t(kSoftSamples);
    specialization.bits0.penumbraShadowSamples = std::uint32_t(kPenumbraSamples);
    specialization.bits0.directionalSoftShadowSamples = std::uint32_t(kDirectionalSoftSamples);
    specialization.bits0.directionalPenumbraShadowSamples = std::uint32_t(kDirectionalPenumbraSamples);
    specialization.bits0.useLightmapBicubicFilter = kLightmapFilterBicubic;
    specialization.bits1.fogUseLegacyBlending = kFogUseLegacyBlending;
    m_SceneShader.SetDefaultSpecialization(specialization);
}

std::string RenderForwardClustered::SceneShaderDefines() {
    std::string defines;
    defines += std::format("\n#define MAX_ROUGHNESS_LOD {}.0\n", kRoughnessLayers - 1);
    if (kUseRadianceOctmapArray) {
        defines += "\n#define USE_RADIANCE_OCTMAP_ARRAY \n";
    }
    defines += std::format("\n#define SDFGI_OCT_SIZE {}\n", kSdfgiLightprobeOctahedronSize);
    defines += std::format("\n#define MAX_DIRECTIONAL_LIGHT_DATA_STRUCTS {}\n", SceneCull::kMaxDirectionalLights);

    const bool forceVertexShading = kForceVertexShading;
    if (forceVertexShading) {
        defines += "\n#define USE_VERTEX_LIGHTING\n";
    }

    const bool multiBounceOcclusion = kMultiBounceOcclusion;
    if (multiBounceOcclusion) {
        defines += "\n#define MULTI_BOUNCE_OCCLUSION_ENABLED\n";
    }

    const bool specularOcclusion = kSpecularOcclusion;
    if (!specularOcclusion) {
        defines += "\n#define SPECULAR_OCCLUSION_DISABLED\n";
    }

    const bool textureStreaming = kTextureStreaming;
    if (textureStreaming) {
        defines += "\n#define TEXTURE_STREAMING\n";

        const bool prepassEnabled = kDepthPrepassEnable;
        if (prepassEnabled) {
            defines += "\n#define TEXTURE_STREAMING_DEPTH_PREPASS\n";
        }
    }

    // lightmaps
    defines += std::format("\n#define MAX_LIGHTMAP_TEXTURES {}\n", kMaxLightmaps);
    defines += std::format("\n#define MAX_LIGHTMAPS {}\n", kMaxLightmaps);

    defines += std::format("\n#define MATERIAL_UNIFORM_SET {}\n", std::uint32_t(MATERIAL_UNIFORM_SET));
    return defines;
}

// _fill_instance_data and _fill_render_list's render info: each element of a list is an object and a
// draw call (Stage A repeats none), and its surface's primitives (the vertices it draws, as primitives).
static void CountRenderInfo(MeshStorage &meshes, const std::vector<RenderSurface> &surfaces, RenderInfo &info) {
    info.objects += std::uint32_t(surfaces.size());
    info.drawCalls += std::uint32_t(surfaces.size());
    for (const RenderSurface &surface : surfaces) {
        std::uint32_t toDraw = meshes.MeshSurfaceGetVerticesDrawnCount(surface.surface);
        toDraw = RenderForwardClustered::IndicesToPrimitives(meshes.MeshSurfaceGetPrimitive(surface.surface), toDraw);
        info.primitives += toDraw;
    }
}

void RenderForwardClustered::Render(const CulledScene &data, Core::Rid renderTarget, ViewMode mode,
                                    RenderStats &stats) {
    Impl &d = *m_Impl;
    m_Wireframe = mode == ViewMode::Wireframe;
    // VIEWPORT_DEBUG_DRAW_OVERDRAW: every element in the alpha list with the overdraw material.
    const bool overdraw = mode == ViewMode::Overdraw;
    const std::vector<RenderSurface> noSurfaces;
    const std::vector<RenderSurface> &opaque = overdraw ? noSurfaces : data.opaque;
    std::vector<RenderSurface> alpha = data.alpha;
    if (overdraw) {
        // The scene shader's overdraw material (Godot's _render_list_template binds its shader and uniform set).
        auto *overdrawMaterial = static_cast<SceneShader::MaterialData *>(
            m_Materials.MaterialGetData(m_SceneShader.overdrawMaterial, MaterialStorage::SHADER_TYPE_3D));
        alpha.insert(alpha.end(), data.opaque.begin(), data.opaque.end());
        for (RenderSurface &element : alpha) {
            element.material = overdrawMaterial;
        }
    }
    // sort_by_reverse_depth_and_priority: by priority, then the farthest first.
    std::stable_sort(alpha.begin(), alpha.end(), [](const RenderSurface &a, const RenderSurface &b) {
        return a.priority == b.priority ? a.depth > b.depth : a.priority < b.priority;
    });
    const Math::IVec2 targetSize = m_Textures.RenderTargetGetSize(renderTarget);
    const Extent screen{std::uint32_t(targetSize.x), std::uint32_t(targetSize.y)};
    RenderBuffers *buffers = BuffersFor(renderTarget, screen);
    if (buffers == nullptr || !UpdateLights(data)) {
        return;
    }
    const std::uint32_t lightCount = std::uint32_t(data.lights.size());
    const float zNear = ZNear(data.camProjection);
    const float zFar = ZFar(data.camProjection);
    const bool reverseCull = Math::Dot(Math::Cross(Math::Vec3(data.camTransform[0]), Math::Vec3(data.camTransform[1])),
                                       Math::Vec3(data.camTransform[2])) < 0.0f;

    // Shadows: _render_shadow_append, _process and _end for each shadowed light.
    std::size_t shadowIndex = 0;
    for (const RenderLight &light : data.lights) {
        if (!light.shadow) {
            continue;
        }
        if (d.shadowPasses.size() <= shadowIndex) {
            d.shadowPasses.emplace_back();
        }
        Pass &pass = d.shadowPasses[shadowIndex++];
        const DirectionalShadow &shadow = *light.shadow;
        SceneDataInput scene;
        scene.flipY = false; // !p_flip_y: the directional pass flips y
        scene.camProjection = shadow.projection;
        scene.camTransform = shadow.transform;
        scene.mainCamTransform = data.camTransform;
        scene.zFar = kDirectionalLightRange;
        scene.zNear = 0.0f;
        scene.dualParaboloidSide = kDualParaboloidFront;
        scene.opaquePrepassThreshold = kShadowPassThreshold;
        scene.shadowPass = true;
        scene.pancakeShadows = true; // the pancake size is above 0
        const Extent atlas{SceneCull::kDirectionalShadowSize, SceneCull::kDirectionalShadowSize};
        if (!PreparePass(pass, shadow.casters, scene, atlas, kShadowClusterSize, kShadowClusterMaxElements, false,
                         nullptr)) {
            continue;
        }
        stats.shadowCasters += std::uint32_t(shadow.casters.size());
        CountRenderInfo(m_Meshes, shadow.casters, stats.shadow);
        // _render_shadow_end: DRAW_CLEAR_DEPTH over the light's rectangle of the atlas.
        m_CurrentList = m_Device.DrawListBegin(d.directionalShadowFramebuffer, DrawFlags::ClearDepth, {}, kReversedZFar,
                                               kDefaultClearStencil, shadow.atlasRect.ToRect());
        const bool flipCull = true; // flip_y, not reversed by the light's cull mode
        DrawList(pass, shadow.casters, 0, shadow.casters.size(), SceneShader::PIPELINE_VERSION_DEPTH_PASS, flipCull,
                 m_Device.FramebufferGetFormat(d.directionalShadowFramebuffer), kOpaqueElements);
        m_Device.DrawListEnd();
    }

    SceneDataInput scene;
    scene.flipY = true;
    scene.camProjection = data.camProjection;
    scene.camTransform = data.camTransform;
    scene.mainCamTransform = data.camTransform;
    scene.zNear = zNear;
    scene.zFar = zFar;
    scene.environment = &data.environment;
    scene.directionalShadowPixelSize = Math::Vec2(1.0f / float(SceneCull::kDirectionalShadowSize));
    scene.unshaded = mode == ViewMode::Unshaded;
    CountRenderInfo(m_Meshes, opaque, stats.visible);
    CountRenderInfo(m_Meshes, alpha, stats.visible);

    // The depth prepass.
    scene.directionalLightCount = 0;
    scene.opaquePrepassThreshold = kDepthPrepassThreshold;
    scene.opaqueRenderBuffers = false;
    if (PreparePass(d.depthPass, opaque, scene, screen, kClusterSize, kMaxClusteredElements, true, buffers)) {
        m_CurrentList = m_Device.DrawListBegin(buffers->depthFramebuffer, DrawFlags::ClearAll, {}, kReversedZFar);
        DrawList(d.depthPass, opaque, 0, opaque.size(), SceneShader::PIPELINE_VERSION_DEPTH_PASS, reverseCull,
                 m_Device.FramebufferGetFormat(buffers->depthFramebuffer), kOpaqueElements);
        m_Device.DrawListEnd();
    }

    // The opaque pass, over the background color.
    scene.directionalLightCount = lightCount;
    scene.opaquePrepassThreshold = kOpaquePassThreshold;
    scene.opaqueRenderBuffers = true;
    if (PreparePass(d.opaquePass, opaque, scene, screen, kClusterSize, kMaxClusteredElements, true, buffers)) {
        // In overdraw mode the background is always black.
        const Math::Vec3 background =
            overdraw ? kOverdrawBackground
                     : SrgbToLinear(data.environment.backgroundColor) * kBackgroundEnergyMultiplier;
        const ClearColor clear{background, kOpaqueAlpha};
        // The depth prepass ran: DRAW_CLEAR_COLOR_ALL, the depth loaded.
        m_CurrentList = m_Device.DrawListBegin(buffers->colorFramebuffer, DrawFlags::ClearColorAll, SpanOfOne(clear),
                                               kReversedZFar);
        DrawList(d.opaquePass, opaque, 0, opaque.size(), SceneShader::PIPELINE_VERSION_COLOR_PASS, reverseCull,
                 m_Device.FramebufferGetFormat(buffers->colorFramebuffer), kOpaqueElements);
        m_Device.DrawListEnd();
    }

    // The alpha pass over the opaque image, testing the prepass's depth.
    scene.opaqueRenderBuffers = false;
    if (!alpha.empty() &&
        PreparePass(d.alphaPass, alpha, scene, screen, kClusterSize, kMaxClusteredElements, true, buffers)) {
        m_CurrentList = m_Device.DrawListBegin(buffers->colorFramebuffer, DrawFlags::DefaultAll, {}, kReversedZFar);
        DrawList(d.alphaPass, alpha, 0, alpha.size(), SceneShader::PIPELINE_VERSION_COLOR_PASS, reverseCull,
                 m_Device.FramebufferGetFormat(buffers->colorFramebuffer), kTransparentElements);
        m_Device.DrawListEnd();
    }

    // The tonemapper into the render target.
    TonemapPushConstant push;
    std::memset(&push, 0, sizeof(push));
    push.tonemapper = kTonemapperLinear;
    push.exposure = data.environment.exposure;
    push.white = data.environment.white;
    push.luminanceMultiplier = kLuminanceMultiplier;
    push.outputMaxValue = kOutputMaxValue;
    push.pixelSize[0] = 1.0f / float(screen.width);
    push.pixelSize[1] = 1.0f / float(screen.height);
    push.flags = kTonemapFlagConvertToSrgb;
    const FramebufferId targetFramebuffer = m_Textures.RenderTargetGetRdFramebuffer(renderTarget);
    const RenderPipelineId tonemapPipeline = TonemapPipeline(m_Device.FramebufferGetFormat(targetFramebuffer));
    if (!tonemapPipeline) {
        return;
    }
    m_CurrentList = m_Device.DrawListBegin(targetFramebuffer);
    m_Device.DrawListBindRenderPipeline(m_CurrentList, tonemapPipeline);
    m_Device.DrawListBindUniformSet(m_CurrentList, buffers->tonemapSource, kTonemapSourceSet);
    for (std::uint32_t set = kTonemapExposureSet; set < kTonemapSetCount; set++) {
        m_Device.DrawListBindUniformSet(m_CurrentList, d.tonemapSets[set], set);
    }
    m_Device.DrawListSetPushConstant(m_CurrentList, &push, sizeof(push));
    m_Device.DrawListDraw(m_CurrentList, kNoIndices, kSingleInstance, kTonemapVertexCount);
    m_Device.DrawListEnd();
}

RenderPipelineId RenderForwardClustered::TonemapPipeline(FramebufferFormatId format) {
    Impl &d = *m_Impl;
    if (const auto found = d.tonemapPipelines.find(format); found != d.tonemapPipelines.end()) {
        return found->second;
    }
    // ToneMapper's pipelines[i].setup: triangles, default states, blending disabled.
    const RenderPipelineId pipeline = m_Device.RenderPipelineCreate(
        d.tonemapShader, format, kInvalidId, PrimitiveTopology::Triangles, PipelineRasterizationState(),
        PipelineMultisampleState(), PipelineDepthStencilState(), PipelineColorBlendState::CreateDisabled());
    if (pipeline) {
        m_Device.SetResourceName(pipeline, kTonemapName);
        d.tonemapPipelines.emplace(format, pipeline);
    }
    return pipeline;
}

} // namespace Runic::Renderer::Detail
