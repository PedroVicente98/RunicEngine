/**************************************************************************/
/*  render_forward_clustered.cpp                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp, servers/rendering/renderer_rd/storage_rd/light_storage.cpp; rewritten in Runic types.
#include "Scene/RenderForwardClustered.hpp"

#include "Device/ErrorChecks.hpp"
#include "Device/MultiUmaBuffer.hpp"
#include "Device/RenderingDevice.hpp"
#include "HalfFloat.hpp"
#include "RendererBestFitNormalShaders.hpp"
#include "RendererDfgShaders.hpp"
#include "RendererLtcLut.hpp"
#include "Scene/SceneMath.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/LightStorage.hpp"
#include "Storage/RenderDataRd.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/RenderSceneDataRd.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/UniformSetCacheRd.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <memory>
#include <string>
#include <string_view>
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
constexpr const char *kBestFitNormalName = "best fit normal";
constexpr const char *kClusterName = "cluster";
// SceneState::instance_buffer's names, one per render list (Godot's).
constexpr const char *kRenderListOpaqueName = "RENDER_LIST_OPAQUE";
constexpr const char *kRenderListMotionName = "RENDER_LIST_MOTION";
constexpr const char *kRenderListAlphaName = "RENDER_LIST_ALPHA";
constexpr const char *kRenderListSecondaryName = "RENDER_LIST_SECONDARY";

constexpr std::string_view kErrorArea = "forward renderer";

using SceneShader = SceneShaderForwardClustered;

// ---- the GPU structures (std140 and std430 layouts of scene_forward_clustered_inc.glsl) --------------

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

// ---- Godot's values ---------------------------------------------------------------------------------

// _setup_environment: the luminance multiplier without render buffers, and no screen-space effects.
constexpr float kNoBuffersLuminanceMultiplier = 1.0f;
constexpr std::uint32_t kNoScreenSpaceEffects = 0;
// rendering/lights_and_shadows/contact_shadow/enabled's default.
constexpr bool kContactShadowEnabled = false;
// SSRRenderBuffers::half_size's default: only the screen-space effects (checkpoint 5) set it.
constexpr bool kSsrRenderBuffersHalfSize = false;
constexpr std::uint32_t kNoMaterialFeedback = UINT32_MAX; // _fill_instance_data without texture streaming
constexpr std::uint32_t kNoContactShadow = 0xffffffffu;   // DirectionalLightData::sscs_index
// Light::allow_contact_shadows' default (the per-light setting comes with the light's port, REN-6).
constexpr bool kAllowContactShadows = true;
// The last cascade an orthogonal directional shadow sets (LightInstance's split limit: one split).
constexpr int kOrthogonalShadowLastSplit = 0;
constexpr float kMinBiasSoftShadowScale = 1.0f; // 4.8: the bias scales by MAX(soft_shadow_scale, 1)
constexpr std::uint32_t kAllLightLayers = 0xFFFFFFFF;          // Light3D's cull mask
constexpr std::uint32_t kLightBakeDynamic = 2;                 // Light3D::BAKE_DYNAMIC

// Light defaults Stage A's lights do not set: Light3D's fade start, transmittance bias, opacity,
// volumetric fog energy and range.
constexpr float kShadowFadeStart = 0.8f;
constexpr float kMaxFadeStart = 0.999f; // 1.0 would break smoothstep
constexpr float kTransmittanceBias = 0.05f;
constexpr float kShadowOpacity = 1.0f;
constexpr float kVolumetricFogEnergy = 1.0f;
constexpr float kDirectionalLightRange = 5.0f; // Light3D's range: the shadow pass's z_far
constexpr float kPercent = 100.0f;             // shadow biases are given in hundredths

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

// Clusters: the main pass's builder (32-pixel tiles) and the secondary list's passes' (the shadows, the material, UV2,
// SDFGI and heightfield passes: 1-pixel clusters of 32 elements).
constexpr std::uint32_t kClusterSize = 32;
constexpr std::uint32_t kSecondaryPassClusterSize = 1;
constexpr std::uint32_t kSecondaryPassClusterMaxElements = 32;
constexpr std::uint32_t kElementsPerWord = 32;
constexpr std::uint32_t kClusterElementTypes = 5; // ClusterBuilderRD::ELEMENT_TYPE_MAX
constexpr float kDepthPrepassThreshold = 0.99f;
constexpr float kOpaquePassThreshold = 0.0f;
// _render_shadow_append: the opaque prepass threshold of a shadow pass, and the dual paraboloid's sides.
constexpr float kShadowPassThreshold = 0.1f;
constexpr float kDualParaboloidFront = 1.0f;
constexpr float kDualParaboloidBack = -1.0f;
// The secondary list's passes (the material, UV2, SDFGI and heightfield passes): the near plane, and no dual
// paraboloid side.
constexpr float kSecondaryPassZNear = 0.0f;
constexpr float kNoDualParaboloidSide = 0.0f;

const Math::Vec3 kLightBasisZ{0.0f, 0.0f, 1.0f}; // a light shines along its basis' -Z; the shader takes +Z

// ---- the render lists (step 6, part 3) ----------------------------------------------------------------------

// Godot's defines: a surface cache compiles its pipelines when it is made, and an instance faded below this alpha
// draws in the alpha pass (a double, as Godot's literal).
constexpr bool kPreloadPipelinesOnSurfaceCacheConstruction = true;
constexpr double kFadeAlphaPassThreshold = 0.999;
// _fill_render_list: an instance's depth falls in one of 16 layers of the camera's range, and its fade alpha is kept
// as a byte.
constexpr int kDepthLayers = 16;
constexpr int kLastDepthLayer = kDepthLayers - 1;
constexpr double kFadeAlphaScale = 255.0;
// gi_offset_cache: none, a voxel GI probe slot not found, and the shift of its high half (the lightmap slice or the
// second probe).
constexpr std::uint32_t kNoGiOffset = 0xFFFFFFFF;
constexpr std::uint32_t kNoVoxelGiProbe = 0xFFFF;
constexpr std::uint32_t kGiOffsetHighShift = 16;
// _fill_instance_data: the bits of the first sort key RenderElementInfo keeps (the LOD index and the four switches),
// and where uses_lightmap_specular goes after them.
constexpr std::uint64_t kElementInfoSortMask = 0xFFF;
constexpr std::uint32_t kUsesLightmapSpecularShift = 12;
// The material ID's high byte and low 24 bits, which the two sort keys hold.
constexpr std::uint32_t kMaterialIdHiMask = 0xFF000000;
constexpr std::uint32_t kMaterialIdLoMask = 0x00FFFFFF;
// Uncompressed attributes: the unit box (and no uv scale).
constexpr float kUnitAabbSize = 1.0f;
// _render_list_template: the uv offset packs two half floats; no offset and no motion vectors are 0; the
// specialized pipeline is tried before the ubershader (two tries, Godot's ubershader_iterations); an emulated point
// draws two triangles; an indirect draw is one command, its commands packed.
constexpr std::uint32_t kHalfFloatBits = 16;
constexpr std::uint32_t kNoUvOffset = 0;
constexpr std::uint32_t kNoMotionVectors = 0;
constexpr std::uint32_t kSpecializedPipeline = 0;
constexpr std::uint32_t kUbershaderIterations = 2;
constexpr std::uint32_t kPointSizeVertices = 6;
// _mesh_compile_pipelines_for_surface's loops over an option: from the variant without it or the one with it, run
// once (the option is off) or twice (on).
constexpr std::uint32_t kWithoutOption = 0;
constexpr std::uint32_t kWithOption = 1;
constexpr std::uint32_t kOptionOff = 1;
constexpr std::uint32_t kOptionOn = 2;
// The views Godot assumes for a multiview pipeline ("a safe assumption for stereo rendering"); one is kSingleView.
constexpr std::uint32_t kStereoViewCount = 2;
// The framebuffer formats of the pipelines compiled ahead: a pass's attachments are not resolve targets; one pass;
// the depth attachment first in a depth pass's formats.
constexpr bool kNoResolve = false;
constexpr std::size_t kSinglePass = 1;
constexpr std::int32_t kDepthFirstAttachment = 0;
// Godot's p_append: a list appended to rather than filled from the start.
constexpr bool kAppend = true;
// _fill_render_list: the first depth layer; an instance without a fade draws at full alpha; no uv scale, no lightmap
// slice to cull with; an orthogonal camera's LOD distance; a surface drawn in every color pass (no inclusion mask).
constexpr int kFirstDepthLayer = 0;
constexpr float kNoFade = 1.0f;
constexpr float kNoUvScale = 0.0f;
constexpr std::int32_t kNoLightmapCullIndex = -1;
constexpr float kOrthogonalLodDistance = 1.0f;
constexpr std::uint32_t kEveryColorPass = 0;
// A pass with no color pass flag, and one with no uv offset (a material's depth pass gives one).
constexpr std::uint32_t kNoColorPassFlags = 0;
const Math::Vec2 kNoMaterialUvOffset{0.0f};
// RenderListParameters' element offset when the list's elements start at its first.
constexpr std::uint32_t kNoElementOffset = 0;
// The LOD threshold of VIEWPORT_DEBUG_DRAW_DISABLE_LOD: every surface draws its full mesh.
constexpr float kLodDisabledThreshold = 0.0f;

// The shadow passes: their labels, a shadow camera's near plane, and what _render_shadow_pass gives a directional
// light's append (no bias: the light's biases reach the shader through its light data; the light's cull face is not
// reversed; LIGHT_PARAM_SHADOW_PANCAKE_SIZE's default, 20, is above 0, so the pancake is used).
constexpr std::string_view kShadowSetupLabel = "Shadow Setup";
constexpr std::string_view kShadowRenderLabel = "Shadow Render";
constexpr float kShadowZNear = 0.0f;
constexpr float kNoShadowBias = 0.0f;
constexpr bool kReverseCullFace = false;
constexpr bool kUsePancakeShadows = true;

// The frame's labels (Godot's draw_command_begin_label in _render_scene).
constexpr std::string_view kRenderSetupLabel = "Render Setup";
constexpr std::string_view kDepthPrePassLabel = "Render Depth Pre-Pass";
constexpr std::string_view kOpaquePassLabel = "Render Opaque Pass";
constexpr std::string_view kTransparentPassLabel = "Render 3D Transparent Pass";
constexpr std::string_view kSetupSkyLabel = "Setup Sky";
constexpr std::string_view kResolveDepthPrePassLabel = "Resolve Depth Pre-Pass (MSAA)";
constexpr std::string_view kMotionPassLabel = "Render Motion Pass";
constexpr std::string_view kDebugVoxelGisLabel = "Debug VoxelGIs";
constexpr std::string_view kDrawSkyLabel = "Draw Sky";
constexpr std::string_view kResolveMsaaPostTransparentLabel = "Resolve MSAA (Post-Transparent)";
constexpr std::string_view kCopyFramebufferForSsLabel = "Copy Framebuffer for SSIL/SSR";
constexpr std::string_view kProcessSssLabel = "Process Sub-Surface Scattering";
constexpr std::string_view kFsr2Label = "FSR2";
constexpr std::string_view kTaaLabel = "TAA";
// The secondary passes' labels.
constexpr std::string_view kRenderColliderHeightfieldLabel = "Render Collider Heightfield";
constexpr std::string_view kRender3dMaterialLabel = "Render 3D Material";
constexpr std::string_view kRenderUv2Label = "Render UV2";
constexpr std::string_view kRenderSdfgiVoxelLabel = "Render SDFGI Voxel";
// _render_scene: the depth prepass lights nothing; the emissive exposure normalization is reset before the passes
// (update_ubo then uses the camera attributes' or 1); a clear alpha of zero for effects that need it.
constexpr std::uint32_t kNoDirectionalLights = 0;
constexpr float kResetEmissiveExposureNormalization = -1.0f;
constexpr float kTransparentClearAlpha = 0.0f;
// The clear colors: transparent black (a separate specular, motion vector, normal-roughness or material attachment),
// opaque black (the separate specular after a canvas background) and "no motion" (the velocity-only clear).
const ClearColor kTransparentBlack(0.0f, 0.0f, 0.0f, 0.0f);
const ClearColor kOpaqueBlack(0.0f, 0.0f, 0.0f, 1.0f);
const ClearColor kNoMotionClearColor(-1.0f, -1.0f, 0.0f, 0.0f);
// The sky draws behind the scene: its draw list's clear depth is the near plane (it clears nothing).
constexpr float kSkyClearDepth = 1.0f;
// The material and UV2 passes clear their five attachments (Godot's five transparent blacks).
constexpr std::size_t kMaterialPassAttachments = 5;
// _render_sdfgi renders along each of the three axes; a unit axis.
constexpr int kSdfAxes = 3;
constexpr float kUnitAxis = 1.0f;
// _render_scene's waits (D97): the light storage owns no reflection probe instance before it comes (checkpoint 3); the
// screen-space effects' sss_get_quality before they come (checkpoint 5), whose default is disabled.
constexpr bool kNoReflectionProbeInstances = false;
constexpr RSE::SubSurfaceScatteringQuality kSubSurfaceScatteringQuality = RSE::SUB_SURFACE_SCATTERING_QUALITY_DISABLED;

// The project settings the pipeline requirements read: rendering/anti_aliasing/quality/msaa_3d and the 16-bit
// directional and positional shadow atlases.
constexpr int kProjectMsaa3d = RSE::VIEWPORT_MSAA_DISABLED;
constexpr bool kDirectionalShadow16Bits = true;
constexpr bool kPositionalShadowAtlas16Bits = true;
// The light storage's get_shadow_cubemaps_used and get_shadow_dual_paraboloid_used until it comes (checkpoint 3): no
// omni light has drawn a shadow.
constexpr bool kShadowCubemapsUsed = false;
constexpr bool kShadowDualParaboloidUsed = false;

// ss_effects.h's render buffer names (RB_SCOPE_SSAO, RB_SCOPE_SSIL, RB_SCOPE_SSR, RB_SCOPE_SSCS, RB_FINAL, RB_SSR,
// RB_MIP_LEVEL and RB_SSCS): the render pass set reads the screen-space effects' textures by them; the effects, which
// make them, come with checkpoint 5.
constexpr const char *kRbScopeSsao = "rb_ssao";
constexpr const char *kRbScopeSsil = "rb_ssil";
constexpr const char *kRbScopeSsr = "rb_ssr";
constexpr const char *kRbScopeSscs = "rb_sscs";
constexpr const char *kRbFinal = "final";
constexpr const char *kRbSsr = "ssr";
constexpr const char *kRbMipLevel = "mip_level";
constexpr const char *kRbSscs = "sscs";

// RendererSceneRender::get_name.
constexpr std::string_view kRendererName = "forward_clustered";

// Buffer sizes: the scene's storage buffers Stage A fills with nothing.
constexpr std::uint32_t kEmptyStorageBytes = 256;
constexpr std::uint32_t kSdfgiUboBytes = 496;       // the SDFGI block's std140 size
constexpr std::uint32_t kVoxelGiUboBytes = 8 * 112; // MAX_VOXEL_GI_INSTANCES VoxelGIData
// SceneState::instance_buffer, a MultiUmaBuffer<1u>: its one buffer.
constexpr std::uint32_t kInstanceBuffer = 0;
// _setup_render_pass_uniform_set's lightmap textures: each lightmap's and its shadowmask's.
constexpr std::uint32_t kTexturesPerLightmap = 2;

// The constructor's textures: the best fit normal (1024 x 1024 R8) and the DFG lookup (128 x 128 RG16F), each written
// by a compute shader with one uniform set (set 0, its image at binding 0), dispatched over its pixels, one layer deep.
constexpr std::uint32_t kBestFitNormalSize = 1024;
constexpr std::uint32_t kDfgSize = 128;
constexpr std::uint32_t kComputeSet = 0;
constexpr std::uint32_t kFirstBinding = 0;
constexpr std::uint32_t kOneThreadDeep = 1;
// The lightmap captures' limit (2048).
constexpr std::uint32_t kMaxLightmapCaptures = 2048;
// The LTC lookup tables: RGBA float pixels, without mipmaps.
constexpr int kLtcLutChannels = 4;
constexpr bool kLtcLutMipmaps = false;
// lightmap_array_get_version until the light storage comes (checkpoint 3): its initial version.
constexpr std::uint64_t kNoLightmapArrayVersion = 0;
// SizeHash: the high half of a 64-bit hash holds the width.
constexpr std::size_t kHalfWordShift = 32;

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
    kPassMaterialFeedback = 38,
};

// The SDFGI pass's own bindings of set 1 (its images where the color pass binds its buffers).
enum SdfgiRenderPassBinding : std::uint32_t {
    kPassSdfgiAlbedo = 24,
    kPassSdfgiEmission = 25,
    kPassSdfgiEmissionAniso = 26,
    kPassSdfgiGeomFacing = 27,
};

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

// ---- the framebuffer formats of the pipelines compiled ahead ----------------------------------------------------

namespace {

// Godot's static functions reach the device through its singleton, and the reflection probe's color format through the
// scene renderer's; here they are arguments. Their attachment and pass vectors are thread_local, as Godot's, to keep
// their storage between calls.

FramebufferFormatId GetColorFramebufferFormatForPipeline(RenderDevice &device, DataFormat colorFormat,
                                                         bool canBeStorage, TextureSamples samples, bool specular,
                                                         bool velocity, std::uint32_t viewCount) {
    const bool multisampling = samples > TextureSamples::Samples1;
    AttachmentFormat attachment;
    attachment.samples = samples;

    AttachmentFormat unusedAttachment;
    unusedAttachment.usageFlags = kUnusedAttachmentFormat;

    thread_local std::vector<AttachmentFormat> attachments;
    attachments.clear();

    // Color attachment.
    attachment.format = colorFormat;
    attachment.usageFlags = RenderSceneBuffersRd::GetColorUsageBits(kNoResolve, multisampling, canBeStorage);
    attachments.push_back(attachment);

    if (specular) {
        attachment.format = RenderForwardClustered::RenderBufferDataForwardClustered::GetSpecularFormat();
        attachment.usageFlags = RenderForwardClustered::RenderBufferDataForwardClustered::GetSpecularUsageBits(
            kNoResolve, multisampling, canBeStorage);
        attachments.push_back(attachment);
    } else {
        attachments.push_back(unusedAttachment);
    }

    if (velocity) {
        attachment.format = RenderSceneBuffersRd::GetVelocityFormat();
        attachment.usageFlags = RenderSceneBuffersRd::GetVelocityUsageBits(kNoResolve, multisampling, canBeStorage);
        attachments.push_back(attachment);
    } else {
        attachments.push_back(unusedAttachment);
    }

    // Depth attachment.
    attachment.format =
        RenderSceneBuffersRd::GetDepthFormat(device.GetRenderingDevice(), kNoResolve, multisampling, canBeStorage);
    attachment.usageFlags =
        RenderSceneBuffersRd::GetDepthUsageBits(device.GetRenderingDevice(), kNoResolve, multisampling, canBeStorage);
    attachments.push_back(attachment);

    thread_local std::vector<FramebufferPass> passes;
    passes.resize(kSinglePass);
    passes[0].colorAttachments.resize(attachments.size() - 1);

    std::int32_t *colorAttachments = passes[0].colorAttachments.data();
    for (std::int64_t i = 0; i < std::int64_t(attachments.size()) - 1; i++) {
        colorAttachments[i] =
            (attachments[i].usageFlags == kUnusedAttachmentFormat) ? kAttachmentUnused : std::int32_t(i);
    }

    passes[0].depthAttachment = std::int32_t(attachments.size()) - 1;

    return device.FramebufferFormatCreateMultipass(attachments, passes, viewCount);
}

FramebufferFormatId GetReflectionProbeColorFramebufferFormatForPipeline(RenderDevice &device, bool storage,
                                                                        DataFormat preferredColorFormat) {
    AttachmentFormat attachment;
    thread_local std::vector<AttachmentFormat> attachments;
    attachments.clear();

    attachment.format = LightStorage::GetReflectionProbeColorFormat(preferredColorFormat);
    attachment.usageFlags = LightStorage::GetReflectionProbeColorUsageBits(storage);
    attachments.push_back(attachment);

    attachment.format = LightStorage::GetReflectionProbeDepthFormat(device.GetRenderingDevice());
    attachment.usageFlags = LightStorage::GetReflectionProbeDepthUsageBits();
    attachments.push_back(attachment);

    return device.FramebufferFormatCreate(attachments);
}

FramebufferFormatId GetDepthFramebufferFormatForPipeline(RenderDevice &device, bool canBeStorage,
                                                         TextureSamples samples, bool normalRoughness, bool voxelgi) {
    const bool multisampling = samples > TextureSamples::Samples1;
    AttachmentFormat attachment;
    attachment.samples = samples;

    thread_local std::vector<AttachmentFormat> attachments;
    attachments.clear();

    attachment.format =
        RenderSceneBuffersRd::GetDepthFormat(device.GetRenderingDevice(), kNoResolve, multisampling, canBeStorage);
    attachment.usageFlags =
        RenderSceneBuffersRd::GetDepthUsageBits(device.GetRenderingDevice(), kNoResolve, multisampling, canBeStorage);
    attachments.push_back(attachment);

    if (normalRoughness) {
        attachment.format = RenderForwardClustered::RenderBufferDataForwardClustered::GetNormalRoughnessFormat();
        attachment.usageFlags = RenderForwardClustered::RenderBufferDataForwardClustered::GetNormalRoughnessUsageBits(
            kNoResolve, multisampling, canBeStorage);
        attachments.push_back(attachment);
    }

    if (voxelgi) {
        attachment.format = RenderForwardClustered::RenderBufferDataForwardClustered::GetVoxelgiFormat();
        attachment.usageFlags = RenderForwardClustered::RenderBufferDataForwardClustered::GetVoxelgiUsageBits(
            kNoResolve, multisampling, canBeStorage);
        attachments.push_back(attachment);
    }

    thread_local std::vector<FramebufferPass> passes;
    passes.resize(kSinglePass);
    passes[0].colorAttachments.resize(attachments.size() - 1);

    std::int32_t *colorAttachments = passes[0].colorAttachments.data();
    for (std::int64_t i = 1; i < std::int64_t(attachments.size()); i++) {
        colorAttachments[i - 1] =
            (attachments[i].usageFlags == kUnusedAttachmentFormat) ? kAttachmentUnused : std::int32_t(i);
    }

    passes[0].depthAttachment = kDepthFirstAttachment;

    return device.FramebufferFormatCreateMultipass(attachments, passes);
}

FramebufferFormatId GetShadowCubemapFramebufferFormatForPipeline(RenderDevice &device) {
    thread_local std::vector<AttachmentFormat> attachments;
    attachments.clear();

    AttachmentFormat attachment;
    attachment.format = LightStorage::GetCubemapDepthFormat(device.GetRenderingDevice());
    attachment.usageFlags = LightStorage::GetCubemapDepthUsageBits();
    attachments.push_back(attachment);

    return device.FramebufferFormatCreate(attachments);
}

FramebufferFormatId GetShadowAtlasFramebufferFormatForPipeline(RenderDevice &device, bool use16Bits) {
    thread_local std::vector<AttachmentFormat> attachments;
    attachments.clear();

    AttachmentFormat attachment;
    attachment.format = LightStorage::GetShadowAtlasDepthFormat(use16Bits);
    attachment.usageFlags = LightStorage::GetShadowAtlasDepthUsageBits();
    attachments.push_back(attachment);

    return device.FramebufferFormatCreate(attachments);
}

FramebufferFormatId GetReflectionProbeDepthFramebufferFormatForPipeline(RenderDevice &device) {
    thread_local std::vector<AttachmentFormat> attachments;
    attachments.clear();

    AttachmentFormat attachment;
    attachment.format = LightStorage::GetReflectionProbeDepthFormat(device.GetRenderingDevice());
    attachment.usageFlags = LightStorage::GetReflectionProbeDepthUsageBits();
    attachments.push_back(attachment);

    return device.FramebufferFormatCreate(attachments);
}

} // namespace

// The stand-ins of the later checkpoints' storages (D97): the light storage's directional shadow atlas and its
// framebuffer (update_directional_shadow_atlas and direction_shadow_get_fb), made by Initialize at the scene cull's
// shadow size, its directional light buffer, filled from Phase A's lights, and its omni, spot, area light and
// reflection probe buffers, until checkpoint 3; GI's SDFGI and voxel GI uniform buffers until checkpoint 4; the texture
// storage's decal buffer until checkpoint 6. The empty buffers are one storage buffer of zeros. Godot's WARN_PRINT_ONCE
// statics are flags here.
struct RenderForwardClustered::Impl {
    TextureId directionalShadowAtlas;
    FramebufferId directionalShadowFramebuffer;

    BufferId emptyStorage;
    BufferId directionalLights;
    BufferId sdfgiUbo;   // GI's sdfgi_ubo (sdfgi_get_ubo)
    BufferId voxelGiUbo; // GI's voxel_gi_buffer (render_buffers_get_default_voxel_gi_buffer)

    bool warnedSsrTransparentBackground = false;
    bool warnedSssTransparentBackground = false;
    bool warnedPreOpaqueResolvedColor = false;
    bool warnedPreOpaqueResolvedDepth = false;
    bool warnedSsrRoughnessQuality = false;
};

RenderForwardClustered::SceneState::SceneState(RenderingDevice &device)
    : instanceBuffer{InstanceBuffer(device, kRenderListOpaqueName), InstanceBuffer(device, kRenderListMotionName),
                     InstanceBuffer(device, kRenderListAlphaName), InstanceBuffer(device, kRenderListSecondaryName)} {}

RenderForwardClustered::RenderForwardClustered(RenderDevice &device, TextureStorage &textures,
                                               MaterialStorage &materials, MeshStorage &meshes, Utilities &utilities,
                                               RendererCameraAttributes &cameraAttributes,
                                               FramebufferCacheRd &framebufferCache,
                                               SceneShaderForwardClustered &sceneShader)
    : RendererSceneRenderRd(device, textures, materials, meshes, utilities, cameraAttributes, framebufferCache,
                            std::string(kRenderingMethodForwardPlus)),
      m_SceneState(device.GetRenderingDevice()), m_Textures(textures), m_Materials(materials), m_Meshes(meshes),
      m_SceneShader(sceneShader), m_Impl(std::make_unique<Impl>()) {}

RenderForwardClustered::~RenderForwardClustered() {
    // ss_effects, taa and fsr2_effect come with checkpoint 5; mfx_temporal_effect and motion_vectors_store are Metal's.

    FreeRidIfValid(m_Device, m_ShadowSampler);
    // RSG::light_storage->directional_shadow_atlas_set_size(0) frees the light storage's atlas (checkpoint 3): Phase
    // A's goes with the stand-ins below.

    FreeRidIfValid(m_Device, m_BestFitNormal.pipeline);
    FreeRidIfValid(m_Device, m_BestFitNormal.texture);
    FreeRidIfValid(m_Device, m_BestFitNormal.shader);

    FreeRidIfValid(m_Device, m_DfgLut.pipeline);
    FreeRidIfValid(m_Device, m_DfgLut.texture);
    FreeRidIfValid(m_Device, m_DfgLut.shader);

    if (m_Ltc.lut1Texture.IsValid()) {
        m_Textures.TextureFree(m_Ltc.lut1Texture);
    }
    if (m_Ltc.lut2Texture.IsValid()) {
        m_Textures.TextureFree(m_Ltc.lut2Texture);
    }

    {
        for (BufferId &rid : m_SceneState.uniformBuffers) {
            FreeRidIfValid(m_Device, rid);
        }
        for (BufferId &rid : m_SceneState.implementationUniformBuffers) {
            FreeRidIfValid(m_Device, rid);
        }
        FreeRidIfValid(m_Device, m_SceneState.lightmapBuffer);
        FreeRidIfValid(m_Device, m_SceneState.lightmapCaptureBuffer);
        for (std::uint32_t i = 0; i < RENDER_LIST_MAX; i++) {
            m_SceneState.instanceBuffer[i].Uninit();
        }
        delete[] m_SceneState.lightmapCaptures;
    }

    for (auto &[size, framebuffer] : m_SdfgiFramebufferSizeCache) {
        FreeRidIfValid(m_Device, framebuffer);
    }
    m_SdfgiFramebufferSizeCache.clear();

    // The stand-ins (the base uniform set that binds them went with the textures above, its dependencies).
    Impl &d = *m_Impl;
    FreeRidIfValid(m_Device, d.voxelGiUbo);
    FreeRidIfValid(m_Device, d.sdfgiUbo);
    FreeRidIfValid(m_Device, d.directionalLights);
    FreeRidIfValid(m_Device, d.emptyStorage);
    FreeRidIfValid(m_Device, d.directionalShadowFramebuffer);
    FreeRidIfValid(m_Device, d.directionalShadowAtlas);
}

/* Framebuffer */

RenderForwardClustered::RenderBufferDataForwardClustered::RenderBufferDataForwardClustered(
    RenderDevice &device, FramebufferCacheRd &framebufferCache)
    : m_Device(device), m_FramebufferCache(framebufferCache) {}

void RenderForwardClustered::RenderBufferDataForwardClustered::EnsureSpecular() {
    RUNIC_ERR_FAIL_NULL(m_RenderBuffers);

    if (!m_RenderBuffers->HasTexture(kRbScopeForwardClustered, kRbTexSpecular)) {
        bool msaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;
        m_RenderBuffers->CreateTexture(kRbScopeForwardClustered, kRbTexSpecular, GetSpecularFormat(),
                                       GetSpecularUsageBits(msaa, false, m_RenderBuffers->GetCanBeStorage()));
        if (msaa) {
            m_RenderBuffers->CreateTexture(kRbScopeForwardClustered, kRbTexSpecularMsaa, GetSpecularFormat(),
                                           GetSpecularUsageBits(false, msaa, m_RenderBuffers->GetCanBeStorage()),
                                           m_RenderBuffers->GetTextureSamples());
        }
    }
}

void RenderForwardClustered::RenderBufferDataForwardClustered::EnsureNormalRoughnessTexture() {
    RUNIC_ERR_FAIL_NULL(m_RenderBuffers);

    if (!m_RenderBuffers->HasTexture(kRbScopeForwardClustered, kRbTexNormalRoughness)) {
        bool msaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;
        m_RenderBuffers->CreateTexture(kRbScopeForwardClustered, kRbTexNormalRoughness, GetNormalRoughnessFormat(),
                                       GetNormalRoughnessUsageBits(msaa, false, m_RenderBuffers->GetCanBeStorage()));
        if (msaa) {
            m_RenderBuffers->CreateTexture(kRbScopeForwardClustered, kRbTexNormalRoughnessMsaa,
                                           GetNormalRoughnessFormat(),
                                           GetNormalRoughnessUsageBits(false, msaa, m_RenderBuffers->GetCanBeStorage()),
                                           m_RenderBuffers->GetTextureSamples());
        }
    }
}

void RenderForwardClustered::RenderBufferDataForwardClustered::EnsureVoxelgi() {
    RUNIC_ERR_FAIL_NULL(m_RenderBuffers);

    if (!m_RenderBuffers->HasTexture(kRbScopeForwardClustered, kRbTexVoxelGi)) {
        bool msaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;
        m_RenderBuffers->CreateTexture(kRbScopeForwardClustered, kRbTexVoxelGi, GetVoxelgiFormat(),
                                       GetVoxelgiUsageBits(msaa, false, m_RenderBuffers->GetCanBeStorage()));
        if (msaa) {
            m_RenderBuffers->CreateTexture(kRbScopeForwardClustered, kRbTexVoxelGiMsaa, GetVoxelgiFormat(),
                                           GetVoxelgiUsageBits(false, msaa, m_RenderBuffers->GetCanBeStorage()),
                                           m_RenderBuffers->GetTextureSamples());
        }
    }
}

// ensure_fsr2 makes the FSR2 effect's context: it comes with the effect (checkpoint 5). ensure_mfx_temporal is Metal's.

void RenderForwardClustered::RenderBufferDataForwardClustered::FreeData() {
    // JIC, should already have been cleared
    if (m_RenderBuffers) {
        m_RenderBuffers->ClearContext(kRbScopeForwardClustered);
        // The screen-space effects' contexts (RB_SCOPE_SSDS, RB_SCOPE_SSIL, RB_SCOPE_SSAO, RB_SCOPE_SSR and
        // RB_SCOPE_SSCS) come with them (checkpoint 5): nothing makes them before.
    }

    // The cluster builder (checkpoint 3): the stand-in's cluster buffer.
    FreeRidIfValid(m_Device, clusterBuffer);

    // fsr2_context comes with the FSR2 effect (checkpoint 5); mfx_temporal_context is Metal's.

    // if (!render_sdfgi_uniform_set.is_null() && RD::get_singleton()->uniform_set_is_valid(render_sdfgi_uniform_set))
    FreeRidIfValid(m_Device, renderSdfgiUniformSet);
}

void RenderForwardClustered::RenderBufferDataForwardClustered::Configure(RenderSceneBuffersRd *renderBuffers) {
    if (m_RenderBuffers) {
        // JIC
        FreeData();
    }

    m_RenderBuffers = renderBuffers;
    RUNIC_ERR_FAIL_NULL(m_RenderBuffers);

    // The cluster builder (ClusterBuilderRD with the renderer's shared data, its setup over the internal size, the max
    // cluster elements, the depth and the internal texture, with a nearest sampler, for its debug mode) comes with
    // checkpoint 3. Its cluster buffer stands for it: sized as setup sizes the builder's (one cluster per
    // kClusterSize pixels, each with the max cluster elements' bits and their z ranges, for each element type), empty.
    const Math::IVec2 internalSize = renderBuffers->GetInternalSize();
    const std::uint32_t clusterWidth = DivideRoundUp(std::uint32_t(internalSize.x), kClusterSize);
    const std::uint32_t clusterHeight = DivideRoundUp(std::uint32_t(internalSize.y), kClusterSize);
    const std::uint64_t clusterBytes = std::uint64_t(clusterWidth) * clusterHeight *
                                       (renderBuffers->GetMaxClusterElements() / kElementsPerWord + kElementsPerWord) *
                                       kClusterElementTypes * sizeof(std::uint32_t);
    const std::vector<std::uint8_t> zeros(clusterBytes);
    clusterBuffer = m_Device.StorageBufferCreate(std::uint32_t(clusterBytes), zeros);
    if (clusterBuffer) {
        m_Device.SetResourceName(clusterBuffer, kClusterName);
    }
}

FramebufferId RenderForwardClustered::RenderBufferDataForwardClustered::GetColorOnlyFb() {
    RUNIC_ERR_FAIL_NULL_V(m_RenderBuffers, FramebufferId());

    bool useMsaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;

    TextureId color =
        useMsaa ? m_RenderBuffers->GetTexture(kRbScopeBuffers, kRbTexColorMsaa) : m_RenderBuffers->GetInternalTexture();
    TextureId depth =
        useMsaa ? m_RenderBuffers->GetTexture(kRbScopeBuffers, kRbTexDepthMsaa) : m_RenderBuffers->GetDepthTexture();

    if (m_RenderBuffers->HasTexture(kRbScopeVrs, kRbTexture)) {
        TextureId vrsTexture = m_RenderBuffers->GetTexture(kRbScopeVrs, kRbTexture);
        return m_FramebufferCache.GetCacheMultiview(m_RenderBuffers->GetViewCount(), color, depth, vrsTexture);
    } else {
        return m_FramebufferCache.GetCacheMultiview(m_RenderBuffers->GetViewCount(), color, depth);
    }
}

FramebufferId RenderForwardClustered::RenderBufferDataForwardClustered::GetColorPassFb(std::uint32_t colorPassFlags) {
    RUNIC_ERR_FAIL_NULL_V(m_RenderBuffers, FramebufferId());
    bool useMsaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;

    std::uint32_t vCount = (colorPassFlags & COLOR_PASS_FLAG_MULTIVIEW) ? m_RenderBuffers->GetViewCount() : kSingleView;
    TextureId color =
        useMsaa ? m_RenderBuffers->GetTexture(kRbScopeBuffers, kRbTexColorMsaa) : m_RenderBuffers->GetInternalTexture();

    TextureId specular;
    if (colorPassFlags & COLOR_PASS_FLAG_SEPARATE_SPECULAR) {
        EnsureSpecular();
        specular = m_RenderBuffers->GetTexture(kRbScopeForwardClustered, useMsaa ? kRbTexSpecularMsaa : kRbTexSpecular);
    }

    TextureId velocityBuffer;
    if (colorPassFlags & COLOR_PASS_FLAG_MOTION_VECTORS) {
        m_RenderBuffers->EnsureVelocity();
        velocityBuffer = m_RenderBuffers->GetVelocityBuffer(useMsaa);
    }

    TextureId depth =
        useMsaa ? m_RenderBuffers->GetTexture(kRbScopeBuffers, kRbTexDepthMsaa) : m_RenderBuffers->GetDepthTexture();

    if (m_RenderBuffers->HasTexture(kRbScopeVrs, kRbTexture)) {
        TextureId vrsTexture = m_RenderBuffers->GetTexture(kRbScopeVrs, kRbTexture);
        return m_FramebufferCache.GetCacheMultiview(vCount, color, specular, velocityBuffer, depth, vrsTexture);
    } else {
        return m_FramebufferCache.GetCacheMultiview(vCount, color, specular, velocityBuffer, depth);
    }
}

FramebufferId RenderForwardClustered::RenderBufferDataForwardClustered::GetDepthFb(DepthFrameBufferType type) {
    RUNIC_ERR_FAIL_NULL_V(m_RenderBuffers, FramebufferId());
    bool useMsaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;

    TextureId depth =
        useMsaa ? m_RenderBuffers->GetTexture(kRbScopeBuffers, kRbTexDepthMsaa) : m_RenderBuffers->GetDepthTexture();

    switch (type) {
    case DEPTH_FB: {
        return m_FramebufferCache.GetCacheMultiview(m_RenderBuffers->GetViewCount(), depth);
    } break;
    case DEPTH_FB_ROUGHNESS: {
        EnsureNormalRoughnessTexture();

        TextureId normalRoughnessBuffer = m_RenderBuffers->GetTexture(
            kRbScopeForwardClustered, useMsaa ? kRbTexNormalRoughnessMsaa : kRbTexNormalRoughness);

        return m_FramebufferCache.GetCacheMultiview(m_RenderBuffers->GetViewCount(), depth, normalRoughnessBuffer);
    } break;
    case DEPTH_FB_ROUGHNESS_VOXELGI: {
        EnsureNormalRoughnessTexture();
        EnsureVoxelgi();

        TextureId normalRoughnessBuffer = m_RenderBuffers->GetTexture(
            kRbScopeForwardClustered, useMsaa ? kRbTexNormalRoughnessMsaa : kRbTexNormalRoughness);
        TextureId voxelgiBuffer =
            m_RenderBuffers->GetTexture(kRbScopeForwardClustered, useMsaa ? kRbTexVoxelGiMsaa : kRbTexVoxelGi);

        return m_FramebufferCache.GetCacheMultiview(m_RenderBuffers->GetViewCount(), depth, normalRoughnessBuffer,
                                                    voxelgiBuffer);
    } break;
    default: {
        RUNIC_ERR_FAIL_V(FramebufferId());
    } break;
    }
}

FramebufferId RenderForwardClustered::RenderBufferDataForwardClustered::GetSpecularOnlyFb() {
    bool useMsaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;

    TextureId specular =
        m_RenderBuffers->GetTexture(kRbScopeForwardClustered, useMsaa ? kRbTexSpecularMsaa : kRbTexSpecular);

    return m_FramebufferCache.GetCacheMultiview(m_RenderBuffers->GetViewCount(), specular);
}

FramebufferId RenderForwardClustered::RenderBufferDataForwardClustered::GetVelocityOnlyFb() {
    bool useMsaa = m_RenderBuffers->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED;

    TextureId velocity = m_RenderBuffers->GetTexture(kRbScopeBuffers, useMsaa ? kRbTexVelocityMsaa : kRbTexVelocity);

    return m_FramebufferCache.GetCacheMultiview(m_RenderBuffers->GetViewCount(), velocity);
}

DataFormat RenderForwardClustered::RenderBufferDataForwardClustered::GetSpecularFormat() {
    return DataFormat::R16G16B16A16Sfloat;
}

std::uint32_t RenderForwardClustered::RenderBufferDataForwardClustered::GetSpecularUsageBits(bool resolve, bool msaa,
                                                                                             bool storage) {
    return RenderSceneBuffersRd::GetColorUsageBits(resolve, msaa, storage);
}

DataFormat RenderForwardClustered::RenderBufferDataForwardClustered::GetNormalRoughnessFormat() {
    return DataFormat::R8G8B8A8Unorm;
}

std::uint32_t RenderForwardClustered::RenderBufferDataForwardClustered::GetNormalRoughnessUsageBits(bool resolve,
                                                                                                    bool msaa,
                                                                                                    bool storage) {
    return RenderSceneBuffersRd::GetColorUsageBits(resolve, msaa, storage);
}

DataFormat RenderForwardClustered::RenderBufferDataForwardClustered::GetVoxelgiFormat() { return DataFormat::R8G8Uint; }

std::uint32_t RenderForwardClustered::RenderBufferDataForwardClustered::GetVoxelgiUsageBits(bool resolve, bool msaa,
                                                                                            bool storage) {
    return RenderSceneBuffersRd::GetColorUsageBits(resolve, msaa, storage);
}

void RenderForwardClustered::SetupRenderBufferData(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) {
    std::shared_ptr<RenderBufferDataForwardClustered> data =
        std::make_shared<RenderBufferDataForwardClustered>(m_Device, m_FramebufferCache);
    renderBuffers->SetCustomData(kRbScopeForwardClustered, data);

    // GI's RenderBuffersGI (RB_SCOPE_GI) comes with GI (checkpoint 4).
}

bool RenderForwardClustered::Free(Core::Rid rid) {
    if (RendererSceneRenderRd::Free(rid)) {
        return true;
    }
    return false;
}

TextureId
RenderForwardClustered::RenderBuffersGetNormalTexture(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) {
    std::shared_ptr<RenderBufferDataForwardClustered> rbData =
        std::static_pointer_cast<RenderBufferDataForwardClustered>(
            renderBuffers->GetCustomData(kRbScopeForwardClustered));

    return rbData->GetNormalRoughness();
}

TextureId
RenderForwardClustered::RenderBuffersGetVelocityTexture(const std::shared_ptr<RenderSceneBuffersRd> &renderBuffers) {
    return renderBuffers->GetVelocityBuffer(false);
}

void RenderForwardClustered::EnvironmentSetSsrRoughnessQuality(RSE::EnvironmentSSRRoughnessQuality /*quality*/) {
    if (!m_Impl->warnedSsrRoughnessQuality) {
        m_Impl->warnedSsrRoughnessQuality = true;
        RUNIC_WARN_PRINT("environment_set_ssr_roughness_quality has been deprecated and no longer does anything.");
    }
}

BufferId RenderForwardClustered::SdfgiGetUbo() const { return m_Impl->sdfgiUbo; }

std::size_t RenderForwardClustered::SizeHash::operator()(const Math::IVec2 &size) const {
    return (std::size_t(std::uint32_t(size.x)) << kHalfWordShift) ^ std::size_t(std::uint32_t(size.y));
}

// The rasterizer's frame number and the rendering server's redraw request (D127).

void RenderForwardClustered::SetFrameNumberSource(std::function<std::uint64_t()> frameNumber) {
    m_FrameNumber = std::move(frameNumber);
}

std::uint64_t RenderForwardClustered::GetFrameNumber() const {
    return m_FrameNumber ? m_FrameNumber() : kInitialFrameNumber;
}

void RenderForwardClustered::SetRedrawRequestSink(std::function<void()> redrawRequest) {
    m_RedrawRequest = std::move(redrawRequest);
}

void RenderForwardClustered::Update() {
    // RendererSceneRenderRD::update updates the sky's dirty skies (checkpoint 4).
    UpdateGlobalPipelineDataRequirementsFromProject();
    UpdateGlobalPipelineDataRequirementsFromLightStorage();
}

/// RENDERING ///

template <RenderForwardClustered::PassMode kPassMode, std::uint32_t kColorPassFlags>
void RenderForwardClustered::RenderListTemplate(DrawListId drawList, FramebufferFormatId framebufferFormat,
                                                RenderListParameters *params, std::uint32_t fromElement,
                                                std::uint32_t toElement) {
    MeshStorage *meshStorage = &m_Meshes;
    // ParticlesStorage comes with checkpoint 6: an instance with INSTANCE_DATA_FLAG_PARTICLES is not made until then.

    // global scope bindings
    m_Device.DrawListBindUniformSet(drawList, m_RenderBaseUniformSet, SCENE_UNIFORM_SET);
    m_Device.DrawListBindUniformSet(drawList, params->renderPassUniformSet, RENDER_PASS_UNIFORM_SET);
    m_Device.DrawListBindUniformSet(drawList, m_SceneShader.defaultVec4XformUniformSet, TRANSFORMS_UNIFORM_SET);

    UniformSetId prevMaterialUniformSet;

    VertexArrayId prevVertexArrayRd;
    IndexArrayId prevIndexArrayRd;
    UniformSetId prevXformsUniformSet;

    SceneShaderForwardClustered::ShaderData *shader = nullptr;
    SceneShaderForwardClustered::ShaderData *prevShader = nullptr;
    SceneShaderForwardClustered::ShaderData::PipelineKey pipelineKey;
    std::uint32_t pipelineHash = 0;
    std::uint32_t prevPipelineHash = 0;

    bool shadowPass = (kPassMode == PASS_MODE_SHADOW) || (kPassMode == PASS_MODE_SHADOW_DP);

    SceneState::PushConstant pushConstant;

    if constexpr (kPassMode == PASS_MODE_DEPTH_MATERIAL) {
        pushConstant.uvOffset = std::uint32_t(Core::MakeHalfFloat(params->uvOffset.y)) << kHalfFloatBits;
        pushConstant.uvOffset |= Core::MakeHalfFloat(params->uvOffset.x);
    } else {
        pushConstant.uvOffset = kNoUvOffset;
    }

    bool shouldRequestRedraw = false;

    for (std::uint32_t i = fromElement; i < toElement; i++) {
        const GeometryInstanceSurfaceDataCache *surf = params->elements[i];
        const RenderElementInfo &elementInfo = params->elementInfo[i];

        if (kPassMode == PASS_MODE_COLOR && surf->colorPassInclusionMask &&
            (kColorPassFlags & surf->colorPassInclusionMask) == 0) {
            // Some surfaces can be repeated in multiple render lists. We exclude them from being rendered on the color
            // pass based on the features supported by the pass compared to the exclusion mask.
            continue;
        }

        if (surf->owner->instanceCount == 0) {
            continue;
        }

        pushConstant.baseIndex = i + params->elementOffset;

        UniformSetId materialUniformSet;
        void *meshSurface;

        if (shadowPass || kPassMode == PASS_MODE_DEPTH) { // regular depth pass can use these too
            materialUniformSet = surf->materialUniformSetShadow;
            shader = surf->shaderShadow;
            meshSurface = surf->surfaceShadow;

        } else {
            // Godot's DEBUG_ENABLED branch runs in every build (D27).
            if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_LIGHTING) [[unlikely]] {
                materialUniformSet = m_SceneShader.defaultMaterialUniformSet;
                shader = m_SceneShader.defaultMaterialShaderPtr;
            } else if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW) [[unlikely]] {
                materialUniformSet = m_SceneShader.overdrawMaterialUniformSet;
                shader = m_SceneShader.overdrawMaterialShaderPtr;
            } else if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_PSSM_SPLITS) [[unlikely]] {
                materialUniformSet = m_SceneShader.debugShadowSplitsMaterialUniformSet;
                shader = m_SceneShader.debugShadowSplitsMaterialShaderPtr;
            } else {
                materialUniformSet = surf->materialUniformSet;
                shader = surf->shader;
                surf->material->SetAsUsed();
            }
            meshSurface = surf->surface;
        }

        if (!meshSurface) {
            continue;
        }

        // request a redraw if one of the shaders uses TIME
        if (shader->usesTime) {
            shouldRequestRedraw = true;
        }

        // Determine the cull variant.
        SceneShaderForwardClustered::ShaderData::CullVariant cullVariant =
            SceneShaderForwardClustered::ShaderData::CULL_VARIANT_MAX;
        if constexpr (kPassMode == PASS_MODE_DEPTH_MATERIAL || kPassMode == PASS_MODE_SDF) {
            cullVariant = SceneShaderForwardClustered::ShaderData::CULL_VARIANT_DOUBLE_SIDED;
        } else {
            if constexpr (kPassMode == PASS_MODE_SHADOW || kPassMode == PASS_MODE_SHADOW_DP) {
                if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_DOUBLE_SIDED_SHADOWS) {
                    cullVariant = SceneShaderForwardClustered::ShaderData::CULL_VARIANT_DOUBLE_SIDED;
                }
            }

            if (cullVariant == SceneShaderForwardClustered::ShaderData::CULL_VARIANT_MAX) {
                bool mirror = surf->owner->mirror;
                if (params->reverseCull) {
                    mirror = !mirror;
                }

                cullVariant = mirror ? SceneShaderForwardClustered::ShaderData::CULL_VARIANT_REVERSED
                                     : SceneShaderForwardClustered::ShaderData::CULL_VARIANT_NORMAL;
            }
        }

        pipelineKey.primitiveType = surf->primitive;

        UniformSetId xformsUniformSet = surf->owner->transformsUniformSet;

        SceneShaderForwardClustered::ShaderSpecialization pipelineSpecialization = params->baseSpecialization;
        pipelineSpecialization.bits1.multimesh = bool(surf->owner->baseFlags & INSTANCE_DATA_FLAG_MULTIMESH);
        pipelineSpecialization.bits1.multimeshFormat2d =
            bool(surf->owner->baseFlags & INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D);
        pipelineSpecialization.bits1.multimeshHasColor =
            bool(surf->owner->baseFlags & INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR);
        pipelineSpecialization.bits1.multimeshHasCustomData =
            bool(surf->owner->baseFlags & INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA);
        pipelineSpecialization.bits1.materialFeedback =
            params->useMaterialFeedback && surf->material->materialFeedbackRid.IsValid();

        if constexpr (kPassMode == PASS_MODE_COLOR) {
            pipelineSpecialization.bits0.useLightSoftShadows = elementInfo.bits.usesSoftshadow;
            pipelineSpecialization.bits0.useLightProjector = elementInfo.bits.usesProjector;
            pipelineSpecialization.bits0.useDirectionalSoftShadows = params->useDirectionalSoftShadow;
            pipelineSpecialization.bits1.useLightmapSpecular = elementInfo.bits.usesLightmapSpecular;
        }

        pipelineKey.colorPassFlags = 0;

        switch (kPassMode) {
        case PASS_MODE_COLOR: {
            if (elementInfo.bits.usesLightmap) {
                pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_LIGHTMAP;
            } else {
                pipelineSpecialization.bits0.useForwardGi = elementInfo.bits.usesForwardGi;
            }

            if constexpr ((kColorPassFlags & COLOR_PASS_FLAG_SEPARATE_SPECULAR) != 0) {
                pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_SEPARATE_SPECULAR;
            }

            if constexpr ((kColorPassFlags & COLOR_PASS_FLAG_MOTION_VECTORS) != 0) {
                pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
            }

            if constexpr ((kColorPassFlags & COLOR_PASS_FLAG_TRANSPARENT) != 0) {
                pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_TRANSPARENT;
            }

            if constexpr ((kColorPassFlags & COLOR_PASS_FLAG_MULTIVIEW) != 0) {
                pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MULTIVIEW;
            }

            pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_COLOR_PASS;
        } break;
        case PASS_MODE_SHADOW:
        case PASS_MODE_DEPTH: {
            pipelineKey.version = params->viewCount > kSingleView
                                      ? SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_MULTIVIEW
                                      : SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
        } break;
        case PASS_MODE_SHADOW_DP: {
            RUNIC_ERR_FAIL_COND_MSG(params->viewCount > kSingleView, "Multiview not supported for shadow DP pass");
            pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_DP;
        } break;
        case PASS_MODE_DEPTH_NORMAL_ROUGHNESS: {
            pipelineKey.version =
                params->viewCount > kSingleView
                    ? SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW
                    : SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS;
        } break;
        case PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI: {
            pipelineKey.version =
                params->viewCount > kSingleView
                    ? SceneShaderForwardClustered::
                          PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW
                    : SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI;
        } break;
        case PASS_MODE_DEPTH_MATERIAL: {
            RUNIC_ERR_FAIL_COND_MSG(params->viewCount > kSingleView, "Multiview not supported for material pass");
            pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_MATERIAL;
        } break;
        case PASS_MODE_SDF: {
            // Note, SDF is prepared in world space, this shouldn't be a multiview buffer even when stereoscopic
            // rendering is used.
            RUNIC_ERR_FAIL_COND_MSG(params->viewCount > kSingleView, "Multiview not supported for SDF pass");
            pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_SDF;
        } break;
        case PASS_MODE_MAX:
            // Runic: the switch names every value (-Wswitch); Godot's has no case for it.
            break;
        }

        pipelineKey.framebufferFormatId = framebufferFormat;
        pipelineKey.wireframe = params->forceWireframe;
        pipelineKey.ubershader = kSpecializedPipeline;

        bool emulatePointSize = shader->usesPointSize && m_SceneShader.emulatePointSize;

        const CullMode cullMode = shader->GetCullModeFromCullVariant(cullVariant);
        VertexArrayId vertexArrayRd;
        IndexArrayId indexArrayRd;
        RenderPipelineId pipelineRd;
        const std::uint32_t ubershaderIterations = kUbershaderIterations;
        bool pipelineValid = false;
        while (pipelineKey.ubershader < ubershaderIterations) {
            // Skeleton and blend shape.
            VertexFormatId vertexFormat = kInvalidFormatId;
            bool pipelineMotionVectors =
                pipelineKey.colorPassFlags & SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
            std::uint64_t inputMask =
                shader->GetVertexInputMask(pipelineKey.version, pipelineKey.colorPassFlags, pipelineKey.ubershader);
            if (surf->owner->meshInstance.IsValid()) {
                // mesh_instance_surface_get_vertex_arrays_and_format: the mesh instances come with checkpoint 6, and
                // an instance has none until then (MeshNeedsInstance makes none without a skeleton or blend shapes'
                // instance, which the cull's checkpoint 2 sets).
            } else {
                meshStorage->MeshSurfaceGetVertexArraysAndFormat(meshSurface, inputMask, pipelineMotionVectors,
                                                                 emulatePointSize, vertexArrayRd, vertexFormat);
            }

            pipelineKey.vertexFormatId = vertexFormat;

            if (pipelineKey.ubershader) {
                pipelineKey.shaderSpecialization = {};
                pipelineKey.cullMode = CullMode::None;
            } else {
                pipelineKey.shaderSpecialization = pipelineSpecialization;
                pipelineKey.cullMode = cullMode;
            }

            pipelineHash = pipelineKey.Hash();

            if (shader != prevShader || pipelineHash != prevPipelineHash) {
                RSE::PipelineSource pipelineSource =
                    pipelineKey.ubershader ? RSE::PIPELINE_SOURCE_DRAW : RSE::PIPELINE_SOURCE_SPECIALIZATION;
                pipelineRd = shader->pipelineHashMap.GetPipeline(pipelineKey, pipelineHash, pipelineKey.ubershader,
                                                                 pipelineSource);

                if (pipelineRd.IsValid()) {
                    pipelineValid = true;
                    prevShader = shader;
                    prevPipelineHash = pipelineHash;
                    break;
                } else {
                    pipelineKey.ubershader++;
                }
            } else {
                // The same pipeline is bound already.
                pipelineValid = true;
                break;
            }
        }

        if (pipelineValid) {
            if (!emulatePointSize) {
                indexArrayRd = meshStorage->MeshSurfaceGetIndexArray(meshSurface, elementInfo.bits.lodIndex);
            } else {
                indexArrayRd = IndexArrayId();
            }

            if (prevVertexArrayRd != vertexArrayRd) {
                m_Device.DrawListBindVertexArray(drawList, vertexArrayRd);
                prevVertexArrayRd = vertexArrayRd;
            }

            if (prevIndexArrayRd != indexArrayRd) {
                if (indexArrayRd.IsValid()) {
                    m_Device.DrawListBindIndexArray(drawList, indexArrayRd);
                }
                prevIndexArrayRd = indexArrayRd;
            }

            if (!pipelineRd.IsNull()) {
                m_Device.DrawListBindRenderPipeline(drawList, pipelineRd);
            }

            if (xformsUniformSet.IsValid() && prevXformsUniformSet != xformsUniformSet) {
                m_Device.DrawListBindUniformSet(drawList, xformsUniformSet, TRANSFORMS_UNIFORM_SET);
                prevXformsUniformSet = xformsUniformSet;
            }

            if (materialUniformSet != prevMaterialUniformSet) {
                // Update uniform set.
                if (materialUniformSet.IsValid() &&
                    m_Device.UniformSetIsValid(materialUniformSet)) { // Material may not have a uniform set.
                    m_Device.DrawListBindUniformSet(drawList, materialUniformSet, MATERIAL_UNIFORM_SET);
                }

                prevMaterialUniformSet = materialUniformSet;
            }

            if (surf->owner->baseFlags & INSTANCE_DATA_FLAG_PARTICLES) {
                // particles_get_instance_buffer_motion_vectors_offsets: the particles come with checkpoint 6, and no
                // instance has this flag until then.
            } else if (surf->owner->baseFlags & INSTANCE_DATA_FLAG_MULTIMESH) {
                meshStorage->MultimeshGetMotionVectorsOffsets(surf->owner->data->base,
                                                              pushConstant.multimeshMotionVectorsCurrentOffset,
                                                              pushConstant.multimeshMotionVectorsPreviousOffset);
            } else {
                pushConstant.multimeshMotionVectorsCurrentOffset = kNoMotionVectors;
                pushConstant.multimeshMotionVectorsPreviousOffset = kNoMotionVectors;
            }

            std::size_t pushConstantSize = 0;
            if (pipelineKey.ubershader) {
                pushConstantSize = sizeof(SceneState::PushConstant);
                pushConstant.ubershader.specialization = pipelineSpecialization;
                pushConstant.ubershader.constants = {};
                pushConstant.ubershader.constants.bits0.cullMode = static_cast<std::uint32_t>(cullMode);
            } else {
                pushConstantSize = sizeof(SceneState::PushConstant) - sizeof(SceneState::PushConstantUbershader);
            }

            m_Device.DrawListSetPushConstant(drawList, &pushConstant, std::uint32_t(pushConstantSize));

            std::uint32_t instanceCount =
                surf->owner->instanceCount > kSingleInstance ? surf->owner->instanceCount : elementInfo.repeat;
            if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_PARTICLE_TRAILS) {
                instanceCount /= surf->owner->trailSteps;
            }

            bool indirect = bool(surf->owner->baseFlags & INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT);

            if (emulatePointSize) {
                if (indirect) {
                    RUNIC_WARN_PRINT("Indirect draws are not supported when emulating point size.");
                }
                m_Device.DrawListDraw(drawList, kNoIndices, meshStorage->MeshSurfaceGetVertexCount(meshSurface),
                                      instanceCount * kPointSizeVertices);
            } else if (indirect) {
                m_Device.DrawListDrawIndirect(
                    drawList, indexArrayRd.IsValid(),
                    meshStorage->MultimeshGetCommandBufferRdRidInternal(surf->owner->data->base),
                    surf->surfaceIndex * std::uint32_t(sizeof(std::uint32_t)) *
                        MeshStorage::INDIRECT_MULTIMESH_COMMAND_STRIDE,
                    kSingleDraw, kPackedStride);
            } else {
                m_Device.DrawListDraw(drawList, indexArrayRd.IsValid(), instanceCount);
            }
        }

        i += elementInfo.repeat - 1; // skip equal elements
    }

    // Make the actual redraw request
    if (shouldRequestRedraw) {
        if (m_RedrawRequest) {
            m_RedrawRequest();
        }
    }
}

void RenderForwardClustered::RenderListForPassMode(DrawListId drawList, FramebufferFormatId framebufferFormat,
                                                   RenderListParameters *params, std::uint32_t fromElement,
                                                   std::uint32_t toElement) {
    // use template for faster performance (pass mode comparisons are inlined)

    // Godot's VALID_FLAG_COMBINATION macro: a case per valid combination of color pass flags.
    switch (params->passMode) {
    case PASS_MODE_COLOR: {
        switch (params->colorPassFlags) {
        case 0: {
            RenderListTemplate<PASS_MODE_COLOR, 0>(drawList, framebufferFormat, params, fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_TRANSPARENT: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_TRANSPARENT>(drawList, framebufferFormat, params,
                                                                             fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MULTIVIEW: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MULTIVIEW>(
                drawList, framebufferFormat, params, fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MOTION_VECTORS: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MOTION_VECTORS>(
                drawList, framebufferFormat, params, fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_SEPARATE_SPECULAR: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_SEPARATE_SPECULAR>(drawList, framebufferFormat, params,
                                                                                   fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MULTIVIEW: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MULTIVIEW>(
                drawList, framebufferFormat, params, fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MOTION_VECTORS: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MOTION_VECTORS>(
                drawList, framebufferFormat, params, fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_MULTIVIEW: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_MULTIVIEW>(drawList, framebufferFormat, params,
                                                                           fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_MULTIVIEW | COLOR_PASS_FLAG_MOTION_VECTORS: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_MULTIVIEW | COLOR_PASS_FLAG_MOTION_VECTORS>(
                drawList, framebufferFormat, params, fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_MOTION_VECTORS: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_MOTION_VECTORS>(drawList, framebufferFormat, params,
                                                                                fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MULTIVIEW | COLOR_PASS_FLAG_MOTION_VECTORS: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_SEPARATE_SPECULAR | COLOR_PASS_FLAG_MULTIVIEW |
                                                    COLOR_PASS_FLAG_MOTION_VECTORS>(drawList, framebufferFormat, params,
                                                                                    fromElement, toElement);
        } break;
        case COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MULTIVIEW | COLOR_PASS_FLAG_MOTION_VECTORS: {
            RenderListTemplate<PASS_MODE_COLOR, COLOR_PASS_FLAG_TRANSPARENT | COLOR_PASS_FLAG_MULTIVIEW |
                                                    COLOR_PASS_FLAG_MOTION_VECTORS>(drawList, framebufferFormat, params,
                                                                                    fromElement, toElement);
        } break;
        default: {
            RUNIC_ERR_FAIL_MSG(std::format("Invalid color pass flag combination {}", params->colorPassFlags));
        }
        }

    } break;
    case PASS_MODE_SHADOW: {
        RenderListTemplate<PASS_MODE_SHADOW>(drawList, framebufferFormat, params, fromElement, toElement);
    } break;
    case PASS_MODE_SHADOW_DP: {
        RenderListTemplate<PASS_MODE_SHADOW_DP>(drawList, framebufferFormat, params, fromElement, toElement);
    } break;
    case PASS_MODE_DEPTH: {
        RenderListTemplate<PASS_MODE_DEPTH>(drawList, framebufferFormat, params, fromElement, toElement);
    } break;
    case PASS_MODE_DEPTH_NORMAL_ROUGHNESS: {
        RenderListTemplate<PASS_MODE_DEPTH_NORMAL_ROUGHNESS>(drawList, framebufferFormat, params, fromElement,
                                                             toElement);
    } break;
    case PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI: {
        RenderListTemplate<PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI>(drawList, framebufferFormat, params, fromElement,
                                                                      toElement);
    } break;
    case PASS_MODE_DEPTH_MATERIAL: {
        RenderListTemplate<PASS_MODE_DEPTH_MATERIAL>(drawList, framebufferFormat, params, fromElement, toElement);
    } break;
    case PASS_MODE_SDF: {
        RenderListTemplate<PASS_MODE_SDF>(drawList, framebufferFormat, params, fromElement, toElement);
    } break;
    default: {
        // Unknown pass mode.
    } break;
    }
}

void RenderForwardClustered::RenderListWithDrawList(RenderListParameters *params, FramebufferId framebuffer,
                                                    DrawFlags drawFlags, std::span<const ClearColor> clearColorValues,
                                                    float clearDepthValue, std::uint32_t clearStencilValue,
                                                    const Math::Rect &region) {
    FramebufferFormatId fbFormat = m_Device.FramebufferGetFormat(framebuffer);
    params->framebufferFormat = fbFormat;

    DrawListId drawList =
        m_Device.DrawListBegin(framebuffer, drawFlags, clearColorValues, clearDepthValue, clearStencilValue, region);
    RenderListForPassMode(drawList, fbFormat, params, 0, std::uint32_t(params->elementCount));
    m_Device.DrawListEnd();
}

// Godot's constructor after scene_shader.init (which the scene renderer calls first, with SceneShaderDefines): the
// lightmap and capture buffers, the shadow sampler, the best fit normal and DFG lookup textures, the quality settings
// and the pipeline requirements; then the stand-ins of the later checkpoints' storages. The effects it makes (TAA,
// FSR2, the screen-space effects) come with checkpoint 5.
Core::Result<void> RenderForwardClustered::Initialize() {
    Impl &d = *m_Impl;

    {
        // lightmaps
        m_SceneState.maxLightmaps = MAX_LIGHTMAPS;
        m_SceneState.lightmapBuffer =
            m_Device.StorageBufferCreate(std::uint32_t(sizeof(LightmapData) * m_SceneState.maxLightmaps));
    }
    {
        // captures
        m_SceneState.maxLightmapCaptures = kMaxLightmapCaptures;
        m_SceneState.lightmapCaptures = new LightmapCaptureData[m_SceneState.maxLightmapCaptures];
        m_SceneState.lightmapCaptureBuffer =
            m_Device.StorageBufferCreate(std::uint32_t(sizeof(LightmapCaptureData) * m_SceneState.maxLightmapCaptures));
    }
    if (!m_SceneState.lightmapBuffer || !m_SceneState.lightmapCaptureBuffer) {
        return Core::Fail("the lightmap and capture buffers");
    }

    /* shadow sampler */
    {
        SamplerState sampler;
        sampler.magFilter = SamplerFilter::Nearest;
        sampler.minFilter = SamplerFilter::Nearest;
        sampler.enableCompare = true;
        sampler.compareOp = CompareOp::Greater;
        m_ShadowSampler = m_Device.SamplerCreate(sampler);
    }

    {
        // best_fit_normal.shader with one mode ("\n"): the baked shader's one variant.
        const std::optional<BakedShaderSource> source = kBestFitNormal.Source();
        m_BestFitNormal.shader = source ? m_Device.ShaderCreateFromSpirv(source->stages, source->name) : ShaderId{};
        if (m_BestFitNormal.shader) {
            m_BestFitNormal.pipeline = m_Device.ComputePipelineCreate(m_BestFitNormal.shader);
        }

        TextureFormat tformat;
        tformat.format = DataFormat::R8Unorm;
        tformat.width = kBestFitNormalSize;
        tformat.height = kBestFitNormalSize;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::Storage);
        tformat.textureType = TextureType::Texture2D;
        m_BestFitNormal.texture = m_Device.TextureCreate(tformat, TextureView());

        ShaderId shader = m_BestFitNormal.shader;
        if (shader.IsNull() || !m_BestFitNormal.pipeline || !m_BestFitNormal.texture) {
            return Core::Fail("the best fit normal texture or its shader");
        }
        m_Device.SetResourceName(m_BestFitNormal.texture, kBestFitNormalName);

        std::vector<Uniform> uniforms;

        {
            Uniform u;
            u.binding = kFirstBinding;
            u.uniformType = UniformType::StorageImage;
            u.AppendId(m_BestFitNormal.texture);
            uniforms.push_back(u);
        }
        UniformSetId uniformSet = m_Device.UniformSetCreate(uniforms, shader, kComputeSet);

        ComputeListId computeList = m_Device.ComputeListBegin();
        m_Device.ComputeListBindComputePipeline(computeList, m_BestFitNormal.pipeline);
        m_Device.ComputeListBindUniformSet(computeList, uniformSet, kComputeSet);
        m_Device.ComputeListDispatchThreads(computeList, tformat.width, tformat.height, kOneThreadDeep);
        m_Device.ComputeListEnd();
    }

    /* DFG LUT */
    {
        const std::optional<BakedShaderSource> source = kIntegrateDfg.Source();
        m_DfgLut.shader = source ? m_Device.ShaderCreateFromSpirv(source->stages, source->name) : ShaderId{};
        if (m_DfgLut.shader) {
            m_DfgLut.pipeline = m_Device.ComputePipelineCreate(m_DfgLut.shader);
        }

        TextureFormat tformat;
        tformat.format = DataFormat::R16G16Sfloat;
        tformat.width = kDfgSize;
        tformat.height = kDfgSize;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::Storage);
        tformat.textureType = TextureType::Texture2D;
        m_DfgLut.texture = m_Device.TextureCreate(tformat, TextureView());

        ShaderId shader = m_DfgLut.shader;
        if (shader.IsNull() || !m_DfgLut.pipeline || !m_DfgLut.texture) {
            return Core::Fail("the DFG lookup texture or its shader");
        }
        m_Device.SetResourceName(m_DfgLut.texture, kDFGLookupName);
        m_Device.SetResourceName(m_DfgLut.pipeline, kIntegrateDFGName);

        std::vector<Uniform> uniforms;

        {
            Uniform u;
            u.binding = kFirstBinding;
            u.uniformType = UniformType::StorageImage;
            u.AppendId(m_DfgLut.texture);
            uniforms.push_back(u);
        }
        UniformSetId uniformSet = m_Device.UniformSetCreate(uniforms, shader, kComputeSet);

        ComputeListId computeList = m_Device.ComputeListBegin();
        m_Device.ComputeListBindComputePipeline(computeList, m_DfgLut.pipeline);
        m_Device.ComputeListBindUniformSet(computeList, uniformSet, kComputeSet);
        m_Device.ComputeListDispatchThreads(computeList, tformat.width, tformat.height, kOneThreadDeep);
        m_Device.ComputeListEnd();
    }

    UpdateShaderQualitySettings();
    UpdateGlobalPipelineDataRequirementsFromProject();

    // taa, fsr2_effect and ss_effects come with checkpoint 5; motion_vectors_store and mfx_temporal_effect are Metal's.

    // The light storage's directional shadow atlas (checkpoint 3): Phase A's, 16-bit depth, at the scene cull's size.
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

    // The light storage's and the decals' buffers (checkpoints 3 and 6) and GI's (checkpoint 4) the base and render
    // pass sets bind.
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
    }
    return {};
}

void RenderForwardClustered::BaseUniformsChanged() {
    if (!m_RenderBaseUniformSet.IsNull() && m_Device.UniformSetIsValid(m_RenderBaseUniformSet)) {
        m_Device.FreeRid(m_RenderBaseUniformSet);
    }
    m_RenderBaseUniformSet = UniformSetId();
}

void RenderForwardClustered::UpdateRenderBaseUniformSet() {
    Impl &d = *m_Impl;
    // lightmap_array_get_version: the light storage's (checkpoint 3); no lightmap texture array is made before.
    const std::uint64_t lightmapArrayVersion = kNoLightmapArrayVersion;

    if (m_RenderBaseUniformSet.IsNull() || !m_Device.UniformSetIsValid(m_RenderBaseUniformSet) ||
        (m_LightmapTextureArrayVersion != lightmapArrayVersion)) {
        if (m_RenderBaseUniformSet.IsValid() && m_Device.UniformSetIsValid(m_RenderBaseUniformSet)) {
            m_Device.FreeRid(m_RenderBaseUniformSet);
        }

        m_LightmapTextureArrayVersion = lightmapArrayVersion;

        std::vector<Uniform> uniforms;

        {
            Uniform u;
            u.binding = kBaseShadowSampler;
            u.uniformType = UniformType::Sampler;
            u.AppendId(m_SceneShader.shadowSampler);
            uniforms.push_back(u);
        }

        // The light storage's omni, spot and area light and reflection probe buffers (checkpoint 3): empty.
        {
            Uniform u;
            u.binding = kBaseOmniLights;
            u.uniformType = UniformType::StorageBuffer;
            u.AppendId(d.emptyStorage);
            uniforms.push_back(u);
        }
        {
            Uniform u;
            u.binding = kBaseSpotLights;
            u.uniformType = UniformType::StorageBuffer;
            u.AppendId(d.emptyStorage);
            uniforms.push_back(u);
        }
        {
            Uniform u;
            u.binding = kBaseAreaLights;
            u.uniformType = UniformType::StorageBuffer;
            u.AppendId(d.emptyStorage);
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.binding = kBaseReflections;
            u.uniformType = UniformType::StorageBuffer;
            u.AppendId(d.emptyStorage);
            uniforms.push_back(u);
        }
        {
            // The light storage's directional light buffer (checkpoint 3): Phase A's lights.
            Uniform u;
            u.binding = kBaseDirectionalLights;
            u.uniformType = UniformType::UniformBuffer;
            u.AppendId(d.directionalLights);
            uniforms.push_back(u);
        }
        {
            Uniform u;
            u.binding = kBaseLightmaps;
            u.uniformType = UniformType::StorageBuffer;
            u.AppendId(m_SceneState.lightmapBuffer);
            uniforms.push_back(u);
        }
        {
            Uniform u;
            u.binding = kBaseLightmapCaptures;
            u.uniformType = UniformType::StorageBuffer;
            u.AppendId(m_SceneState.lightmapCaptureBuffer);
            uniforms.push_back(u);
        }
        {
            Uniform u;
            u.binding = kBaseDecalAtlas;
            u.uniformType = UniformType::Texture;
            TextureId decalAtlas = m_Textures.DecalAtlasGetTexture();
            u.AppendId(decalAtlas);
            uniforms.push_back(u);
        }
        {
            Uniform u;
            u.binding = kBaseDecalAtlasSrgb;
            u.uniformType = UniformType::Texture;
            TextureId decalAtlas = m_Textures.DecalAtlasGetTextureSrgb();
            u.AppendId(decalAtlas);
            uniforms.push_back(u);
        }
        {
            // The texture storage's decal buffer (checkpoint 6): empty.
            Uniform u;
            u.binding = kBaseDecals;
            u.uniformType = UniformType::StorageBuffer;
            u.AppendId(d.emptyStorage);
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.uniformType = UniformType::StorageBuffer;
            u.binding = kBaseGlobalShaderUniforms;
            u.AppendId(m_Materials.GlobalShaderUniformsGetStorageBuffer());
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.uniformType = UniformType::UniformBuffer;
            u.binding = kBaseSdfgi;
            u.AppendId(SdfgiGetUbo());
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.binding = kBaseLinearMipmapSampler;
            u.uniformType = UniformType::Sampler;
            u.AppendId(m_Materials.SamplerRdGetDefault(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                                       RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED));
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.binding = kBaseBestFitNormal;
            u.uniformType = UniformType::Texture;
            u.AppendId(m_BestFitNormal.texture);
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.binding = kBaseDfg;
            u.uniformType = UniformType::Texture;
            u.AppendId(m_DfgLut.texture);
            uniforms.push_back(u);
        }

        { // Lookup-table for Area Lights - Linearly transformed cosines (LTC)
            if (m_Ltc.lut1Texture.IsNull() || m_Ltc.lut2Texture.IsNull()) {
                int dimensions = kLtcLutDimensions;
                int lut1Bytes = kLtcLutChannels * dimensions * dimensions;
                std::size_t lut1Size = std::size_t(lut1Bytes) * sizeof(float);

                std::vector<std::uint8_t> lut1Data;
                lut1Data.resize(lut1Size);

                std::memcpy(lut1Data.data(), kLtcLut1, lut1Size);
                Core::Result<Core::Image> lut1Image =
                    Core::Image::FromData(std::uint32_t(dimensions), std::uint32_t(dimensions), kLtcLutMipmaps,
                                          Core::ImageFormat::Rgbaf, std::move(lut1Data));

                // RS::texture_2d_create: the texture storage's texture_allocate, then texture_2d_initialize.
                if (lut1Image) {
                    m_Ltc.lut1Texture = m_Textures.TextureAllocate();
                    m_Textures.Texture2dInitialize(m_Ltc.lut1Texture, lut1Image.Value());
                }

                int lut2Bytes = kLtcLutChannels * dimensions * dimensions;
                std::size_t lut2Size = std::size_t(lut2Bytes) * sizeof(float);

                std::vector<std::uint8_t> lut2Data;
                lut2Data.resize(lut2Size);

                std::memcpy(lut2Data.data(), kLtcLut2, lut2Size);
                Core::Result<Core::Image> lut2Image =
                    Core::Image::FromData(std::uint32_t(dimensions), std::uint32_t(dimensions), kLtcLutMipmaps,
                                          Core::ImageFormat::Rgbaf, std::move(lut2Data));

                if (lut2Image) {
                    m_Ltc.lut2Texture = m_Textures.TextureAllocate();
                    m_Textures.Texture2dInitialize(m_Ltc.lut2Texture, lut2Image.Value());
                }
            }
        }

        {
            Uniform u;
            u.binding = kBaseLtcLut1;
            u.uniformType = UniformType::Texture;
            u.AppendId(m_Textures.TextureGetRdTexture(m_Ltc.lut1Texture));
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.binding = kBaseLtcLut2;
            u.uniformType = UniformType::Texture;
            u.AppendId(m_Textures.TextureGetRdTexture(m_Ltc.lut2Texture));
            uniforms.push_back(u);
        }

        {
            Uniform u;
            u.binding = kBaseAreaLightAtlas;
            u.uniformType = UniformType::Texture;
            TextureId areaLightAtlas = m_Textures.AreaLightAtlasGetTexture();
            u.AppendId(areaLightAtlas);
            uniforms.push_back(u);
        }

        m_RenderBaseUniformSet = m_Device.UniformSetCreate(uniforms, m_SceneShader.defaultShaderRd, SCENE_UNIFORM_SET);
    }
}

// LightStorage::update_light_buffers, the directional lights: the stand-in's (D97), until the light storage
// (checkpoint 3).
bool RenderForwardClustered::UpdateLights(const std::vector<RenderLight> &renderLights, const Math::Mat4 &camTransform,
                                          std::uint32_t &directionalLightCount) {
    std::vector<DirectionalLightData> lights(SceneCull::kMaxDirectionalLights);
    std::memset(lights.data(), 0, lights.size() * sizeof(DirectionalLightData));
    const Math::Mat4 inverseTransform = AffineInverse(camTransform);
    std::uint32_t directionalContactShadowsCount = 0;
    directionalLightCount = 0;
    for (std::size_t i = 0; i < renderLights.size() && i < lights.size(); i++) {
        const RenderLight &light = renderLights[i];
        directionalLightCount++;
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
        l.softShadowScale = light.spec.shadowBlur * DirectionalShadowQualityRadiusGet(); // PCF: no angle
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

// _setup_environment. The reflection probe instance's probe comes from the light storage (checkpoint 3), which makes
// the instances: none before. Godot reads p_no_fog nowhere.
std::uint32_t RenderForwardClustered::SetupEnvironment(const RenderDataRd *renderData, bool /*noFog*/,
                                                       const Math::IVec2 &screenSize, const Math::Vec2 &viewportSize,
                                                       const Color &defaultBgColor, bool opaqueRenderBuffers,
                                                       bool applyAlphaMultiplier, bool pancakeShadows) {
    std::shared_ptr<RenderSceneBuffersRd> rd = renderData->renderBuffers;
    Core::Rid env = IsEnvironment(renderData->environment) ? renderData->environment : Core::Rid();
    // light_storage->reflection_probe_instance_get_probe (checkpoint 3).
    Core::Rid reflectionProbeInstance;

    // May do this earlier in RenderSceneRenderRD::render_scene
    std::uint32_t uniformBufferIndex = m_SceneState.usedUniformBufferCount;
    ++m_SceneState.usedUniformBufferCount;

    if (uniformBufferIndex >= m_SceneState.uniformBuffers.size()) {
        std::size_t from = m_SceneState.uniformBuffers.size();
        m_SceneState.uniformBuffers.resize(uniformBufferIndex + 1);
        for (std::size_t i = from; i < m_SceneState.uniformBuffers.size(); i++) {
            m_SceneState.uniformBuffers[i] = renderData->sceneData->CreateUniformBuffer(m_Device.GetRenderingDevice());
        }
    }

    float luminanceMultiplier = rd ? rd->GetLuminanceMultiplier() : kNoBuffersLuminanceMultiplier;

    renderData->sceneData->UpdateUbo(
        *this, m_Device.GetRenderingDevice(), m_SceneState.uniformBuffers[uniformBufferIndex], GetDebugDrawMode(), env,
        reflectionProbeInstance, renderData->cameraAttributes, pancakeShadows, screenSize, viewportSize, defaultBgColor,
        luminanceMultiplier, opaqueRenderBuffers, applyAlphaMultiplier);

    // now do implementation UBO

    m_SceneState.ubo.clusterShift = ShiftOfPowerOfTwo(renderData->clusterSize);
    m_SceneState.ubo.maxClusterElementCountDiv32 = renderData->clusterMaxElements / kElementsPerWord;
    {
        std::uint32_t clusterScreenWidth = DivideRoundUp(std::uint32_t(screenSize.x), renderData->clusterSize);
        std::uint32_t clusterScreenHeight = DivideRoundUp(std::uint32_t(screenSize.y), renderData->clusterSize);
        m_SceneState.ubo.clusterTypeSize = clusterScreenWidth * clusterScreenHeight *
                                           (m_SceneState.ubo.maxClusterElementCountDiv32 + kElementsPerWord);
        m_SceneState.ubo.clusterWidth = clusterScreenWidth;
    }

    m_SceneState.ubo.giUpscaleForMsaa = false;
    m_SceneState.ubo.volumetricFogEnabled = false;

    if (rd) {
        if (rd->GetMsaa3d() != RSE::VIEWPORT_MSAA_DISABLED) {
            m_SceneState.ubo.giUpscaleForMsaa = true;
        }

        // The volumetric fog's custom data (RB_SCOPE_FOG), with its length and detail spread, comes with the fog
        // (checkpoint 4), which makes it.
    }

    if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_UNSHADED) {
        m_SceneState.ubo.ssEffectsFlags = kNoScreenSpaceEffects;
    } else if (renderData->reflectionProbe.IsNull() && IsEnvironment(renderData->environment)) {
        m_SceneState.ubo.ssaoAoAffect = EnvironmentGetSsaoAoChannelAffect(renderData->environment);
        m_SceneState.ubo.ssaoLightAffect = EnvironmentGetSsaoDirectLightAffect(renderData->environment);
        std::uint32_t ssFlags = kNoScreenSpaceEffects;
        if (opaqueRenderBuffers) {
            ssFlags |= EnvironmentGetSsaoEnabled(renderData->environment) ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSAO
                                                                          : kNoScreenSpaceEffects;
            ssFlags |= EnvironmentGetSsilEnabled(renderData->environment) ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSIL
                                                                          : kNoScreenSpaceEffects;
            ssFlags |= EnvironmentGetSsrEnabled(renderData->environment) ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSR
                                                                         : kNoScreenSpaceEffects;
            ssFlags |= kContactShadowEnabled ? SCREEN_SPACE_EFFECTS_FLAGS_USE_SSCS : kNoScreenSpaceEffects;

            if (rd) {
                if (rd->HasCustomData(kRbScopeForwardClustered)) {
                    // rb_data->ss_effects_data.ssr.half_size: the screen-space effects' data (checkpoint 5), whose
                    // SSR is not half size until they set it.
                    const bool ssrHalfSize = kSsrRenderBuffersHalfSize;
                    ssFlags |= !ssrHalfSize ? SCREEN_SPACE_EFFECTS_FLAGS_RESOLVE_SSR : kNoScreenSpaceEffects;
                }
            }
        }
        m_SceneState.ubo.ssEffectsFlags = ssFlags;
    } else {
        m_SceneState.ubo.ssEffectsFlags = kNoScreenSpaceEffects;
    }

    if (uniformBufferIndex >= m_SceneState.implementationUniformBuffers.size()) {
        std::size_t from = m_SceneState.implementationUniformBuffers.size();
        m_SceneState.implementationUniformBuffers.resize(uniformBufferIndex + 1);
        for (std::size_t i = from; i < m_SceneState.implementationUniformBuffers.size(); i++) {
            m_SceneState.implementationUniformBuffers[i] = m_Device.UniformBufferCreate(sizeof(SceneState::UBO));
        }
    }

    if (!m_Device.BufferUpdate(m_SceneState.implementationUniformBuffers[uniformBufferIndex], kBufferStart,
                               sizeof(SceneState::UBO), &m_SceneState.ubo)) {
        RUNIC_ERR_PRINT("the implementation's uniform buffer was not updated");
    }

    return uniformBufferIndex;
}

void RenderForwardClustered::SetupVoxelgis(const std::vector<Core::Rid> &voxelgis) {
    m_SceneState.voxelgisUsed = std::min(std::uint32_t(voxelgis.size()), std::uint32_t(MAX_VOXEL_GI_INSTANCESS));
    for (std::uint32_t i = 0; i < m_SceneState.voxelgisUsed; i++) {
        m_SceneState.voxelgiIds[i] = voxelgis[i];
    }
}

// _setup_lightmaps: each lightmap instance's lightmap, transform, light texture size, shadowmask mode, baked exposure,
// spherical harmonics and specular intensity come from the light storage (checkpoint 3), which makes the lightmap
// instances: the frame has none before, so no lightmap is used and the lightmap buffer is not updated.
void RenderForwardClustered::SetupLightmaps(const RenderDataRd * /*renderData*/,
                                            const std::vector<Core::Rid> & /*lightmaps*/,
                                            const Math::Mat4 & /*camTransform*/) {
    m_SceneState.lightmapsUsed = 0;
}

/* SDFGI */

void RenderForwardClustered::UpdateSdfgi(RenderDataRd *renderData) {
    if (renderData->sdfgiUpdateData == nullptr) {
        return;
    }

    std::shared_ptr<RenderSceneBuffersRd> rb;
    if (renderData && renderData->renderBuffers) {
        rb = renderData->renderBuffers;
    }

    if (rb && rb->HasCustomData(kRbScopeSdfgi)) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Render SDFGI");
        // The SDFGI data's render_region for each of the frame's SDFGI regions and its
        // render_static_lights, with the camera attributes' exposure normalization, come with GI (checkpoint 4), which
        // makes the data.
    }
}

void RenderForwardClustered::SceneState::GrowInstanceBuffer(RenderListType renderList, std::uint32_t reqElementCount,
                                                            bool append) {
    if (reqElementCount > 0) {
        if (instanceBuffer[renderList].GetSize(kInstanceBuffer) < reqElementCount * sizeof(SceneState::InstanceData)) {
            instanceBuffer[renderList].Uninit();
            std::uint32_t newSize =
                std::bit_ceil(std::max(std::uint32_t(INSTANCE_DATA_BUFFER_MIN_SIZE), reqElementCount));
            instanceBuffer[renderList].SetStorageSize(kInstanceBuffer,
                                                      std::uint32_t(newSize * sizeof(SceneState::InstanceData)));
            currGpuPtr[renderList] = nullptr;
        }

        const bool mustRemap = instanceBuffer[renderList].PrepareForMap(append);
        if (mustRemap) {
            currGpuPtr[renderList] = nullptr;
        }
    }
}

// _setup_render_pass_uniform_set. The bindings Godot fills from the light storage (the reflection and shadow atlases,
// the lightmaps; checkpoint 3), GI (the voxel GI textures, SDFGI; checkpoint 4) and the render buffers' effects (SSAO,
// SSIL, SSR, the screen-space contact shadows, the volumetric fog, GI's ambient and reflection; checkpoint 4) take
// Godot's defaults until those come: Phase A has none of them. The directional shadow atlas is Phase A's (the light
// storage's comes with checkpoint 3).
UniformSetId RenderForwardClustered::SetupRenderPassUniformSet(
    RenderListType renderList, const RenderDataRd *renderData, bool isMultiview, Core::Rid radianceTexture,
    const MaterialStorage::Samplers &samplers, std::uint32_t uniformBufferIndex, bool useDirectionalShadowAtlas) {
    TextureStorage *textureStorage = &m_Textures;

    // handy for not having to fully type out renderData->renderBuffers all the time...
    std::shared_ptr<RenderSceneBuffersRd> rb;
    std::shared_ptr<RenderBufferDataForwardClustered> rbData;
    if (renderData && renderData->renderBuffers) {
        rb = renderData->renderBuffers;
        if (rb->HasCustomData(kRbScopeForwardClustered)) {
            // Our forward clustered custom data buffer will only be available when we're rendering our normal view.
            // This will not be available when rendering reflection probes.
            rbData =
                std::static_pointer_cast<RenderBufferDataForwardClustered>(rb->GetCustomData(kRbScopeForwardClustered));
        }
    }

    // default render buffer and scene state uniform set

    thread_local std::vector<Uniform> uniforms;
    uniforms.clear();

    {
        Uniform u;
        u.binding = kPassSceneData;
        u.uniformType = UniformType::UniformBuffer;
        u.AppendId(m_SceneState.uniformBuffers[uniformBufferIndex]);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassImplementation;
        u.uniformType = UniformType::UniformBuffer;
        u.AppendId(m_SceneState.implementationUniformBuffers[uniformBufferIndex]);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassInstances;
        u.uniformType = UniformType::StorageBufferDynamic;
        if (m_SceneState.instanceBuffer[renderList].GetSize(kInstanceBuffer) == 0U) {
            // Any buffer will do since it's not used, so just create one.
            // We can't use scene_shader.default_vec4_xform_buffer because it's not dynamic.
            m_SceneState.instanceBuffer[renderList].SetStorageSize(
                kInstanceBuffer, std::uint32_t(INSTANCE_DATA_BUFFER_MIN_SIZE * sizeof(SceneState::InstanceData)));
            m_SceneState.instanceBuffer[renderList].PrepareForUpload();
        }
        Core::Rid instanceBuffer = m_SceneState.instanceBuffer[renderList].Get(kInstanceBuffer);
        u.AppendId(BufferId(instanceBuffer));
        uniforms.push_back(u);
    }
    {
        TextureId radiance;
        if (radianceTexture.IsValid()) {
            radiance = TextureId(radianceTexture);
        } else {
            radiance = textureStorage->TextureRdGetDefault(IsUsingRadianceOctmapArray()
                                                               ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                               : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        }
        Uniform u;
        u.binding = kPassRadiance;
        u.uniformType = UniformType::Texture;
        u.AppendId(radiance);
        uniforms.push_back(u);
    }
    {
        // The reflection atlas comes with the light storage (checkpoint 3).
        Uniform u;
        u.binding = kPassReflectionAtlas;
        u.uniformType = UniformType::Texture;
        u.AppendId(textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK));
        uniforms.push_back(u);
    }
    {
        // The shadow atlas comes with the light storage (checkpoint 3).
        Uniform u;
        u.binding = kPassShadowAtlas;
        u.uniformType = UniformType::Texture;
        TextureId texture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassDirectionalShadowAtlas;
        u.uniformType = UniformType::Texture;
        if (useDirectionalShadowAtlas && m_Impl->directionalShadowAtlas.IsValid()) {
            u.AppendId(m_Impl->directionalShadowAtlas);
        } else {
            u.AppendId(textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_DEPTH));
        }
        uniforms.push_back(u);
    }
    {
        // Each lightmap's texture, then its shadowmask's: the light storage's lightmaps come with checkpoint 3.
        Uniform u;
        u.binding = kPassLightmapTextures;
        u.uniformType = UniformType::Texture;
        TextureId defaultTex = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
        for (std::uint32_t i = 0; i < m_SceneState.maxLightmaps * kTexturesPerLightmap; i++) {
            u.AppendId(defaultTex);
        }
        uniforms.push_back(u);
    }
    {
        // GI's voxel GI instances come with checkpoint 4.
        Uniform u;
        u.binding = kPassVoxelGiTextures;
        u.uniformType = UniformType::Texture;
        TextureId defaultTex = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
        for (std::uint32_t i = 0; i < MAX_VOXEL_GI_INSTANCESS; i++) {
            u.AppendId(defaultTex);
        }

        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassClusterBuffer;
        u.uniformType = UniformType::StorageBuffer;
        BufferId cb = (renderData && renderData->clusterBuffer.IsValid()) ? BufferId(renderData->clusterBuffer)
                                                                          : m_SceneShader.defaultVec4XformBuffer;
        u.AppendId(cb);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassDecalSampler;
        u.uniformType = UniformType::Sampler;
        SamplerId sampler;
        switch (DecalsGetFilter()) {
        case RSE::DECAL_FILTER_NEAREST: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_LINEAR: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_NEAREST_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_LINEAR_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        }
        u.AppendId(sampler);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassProjectorSampler;
        u.uniformType = UniformType::Sampler;
        SamplerId sampler;
        switch (LightProjectorsGetFilter()) {
        case RSE::LIGHT_PROJECTOR_FILTER_NEAREST: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_LINEAR: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        }
        u.AppendId(sampler);
        uniforms.push_back(u);
    }

    samplers.AppendUniforms(uniforms, kPassSamplers);

    {
        Uniform u;
        u.binding = kPassDepthBuffer;
        u.uniformType = UniformType::Texture;
        TextureId texture;
        if (rb && rb->HasTexture(kRbScopeBuffers, kRbTexBackDepth)) {
            texture = rb->GetTexture(kRbScopeBuffers, kRbTexBackDepth);
        } else {
            texture =
                textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_DEPTH
                                                                : TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
        }
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassColorBuffer;
        u.uniformType = UniformType::Texture;
        TextureId bbt = rbData ? rb->GetBackBufferTexture() : TextureId();
        TextureId texture =
            bbt.IsValid()
                ? bbt
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassNormalRoughness;
        u.uniformType = UniformType::Texture;
        TextureId texture =
            rbData && rbData->HasNormalRoughness()
                ? rbData->GetNormalRoughness()
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_NORMAL
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
        u.AppendId(texture);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassAo;
        u.uniformType = UniformType::Texture;
        TextureId aot =
            rb && rb->HasTexture(kRbScopeSsao, kRbFinal) ? rb->GetTexture(kRbScopeSsao, kRbFinal) : TextureId();
        TextureId texture =
            aot.IsValid()
                ? aot
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassAmbient;
        u.uniformType = UniformType::Texture;
        TextureId texture =
            rbData && rb->HasTexture(kRbScopeGi, kRbTexAmbient)
                ? rb->GetTexture(kRbScopeGi, kRbTexAmbient)
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassReflection;
        u.uniformType = UniformType::Texture;
        TextureId texture =
            rbData && rb->HasTexture(kRbScopeGi, kRbTexReflection)
                ? rb->GetTexture(kRbScopeGi, kRbTexReflection)
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassSdfgiLightprobe;
        u.uniformType = UniformType::Texture;
        TextureId t;
        if (rb && rb->HasCustomData(kRbScopeSdfgi)) {
            // The SDFGI data's lightprobe_texture: GI (checkpoint 4) makes the data.
        }
        if (t.IsNull()) {
            t = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
        }
        u.AppendId(t);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassSdfgiOcclusion;
        u.uniformType = UniformType::Texture;
        TextureId t;
        if (rb && rb->HasCustomData(kRbScopeSdfgi)) {
            // The SDFGI data's occlusion_texture: GI (checkpoint 4) makes the data.
        }
        if (t.IsNull()) {
            t = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
        }
        u.AppendId(t);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassVoxelGis;
        u.uniformType = UniformType::UniformBuffer;
        BufferId voxelGi;
        if (rb && rb->HasCustomData(kRbScopeGi)) {
            // RenderBuffersGI's get_voxel_gi_buffer: GI (checkpoint 4) makes the data.
        }
        // render_buffers_get_default_voxel_gi_buffer is GI's default voxel GI buffer (checkpoint 4): the stand-in's.
        u.AppendId(voxelGi.IsValid() ? voxelGi : m_Impl->voxelGiUbo);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassVolumetricFog;
        u.uniformType = UniformType::Texture;
        TextureId vfog;
        if (rbData && rb->HasCustomData(kRbScopeFog)) {
            // The volumetric fog's fog_map: the fog (checkpoint 4) makes the data.
            if (vfog.IsNull()) {
                vfog = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
            }
        } else {
            vfog = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
        }
        u.AppendId(vfog);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassSsil;
        u.uniformType = UniformType::Texture;
        TextureId ssil =
            rb && rb->HasTexture(kRbScopeSsil, kRbFinal) ? rb->GetTexture(kRbScopeSsil, kRbFinal) : TextureId();
        TextureId texture =
            ssil.IsValid()
                ? ssil
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassSsr;
        u.uniformType = UniformType::Texture;

        TextureId ssr;
        if (rbData) {
            if (kSsrRenderBuffersHalfSize) {
                if (rb->HasTexture(kRbScopeSsr, kRbFinal)) {
                    ssr = rb->GetTexture(kRbScopeSsr, kRbFinal);
                }
            } else {
                if (rb->HasTexture(kRbScopeSsr, kRbSsr)) {
                    ssr = rb->GetTexture(kRbScopeSsr, kRbSsr);
                }
            }
        }

        TextureId texture =
            ssr.IsValid()
                ? ssr
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassSsrMip;
        u.uniformType = UniformType::Texture;

        TextureId ssrMipLevel = (rbData && !kSsrRenderBuffersHalfSize && rb->HasTexture(kRbScopeSsr, kRbMipLevel))
                                    ? rb->GetTexture(kRbScopeSsr, kRbMipLevel)
                                    : TextureId();
        TextureId texture =
            ssrMipLevel.IsValid()
                ? ssrMipLevel
                : textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                                  : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassSscs;
        u.uniformType = UniformType::Texture;

        TextureId sscs;
        if (rbData) {
            if (rb->HasTexture(kRbScopeSscs, kRbSscs)) {
                sscs = rb->GetTexture(kRbScopeSscs, kRbSscs);
            }
        }

        TextureId texture =
            sscs.IsValid() ? sscs
                           : textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    // Binding 38, the texture streaming's material feedback, comes with the module (checkpoint 6; kTextureStreaming).
    return UniformSetId(m_Device.GetRenderingDevice().GetUniformSetCache()->GetCacheVec(
        m_SceneShader.GetDefaultShaderRd(isMultiview), RENDER_PASS_UNIFORM_SET, uniforms));
}

void RenderForwardClustered::FillInstanceData(RenderListType renderList, int *renderInfo, std::uint32_t offset,
                                              std::int32_t maxElements, bool updateBuffer) {
    RenderList *rl = &m_RenderList[renderList];
    std::uint32_t elementTotal = maxElements >= 0 ? std::uint32_t(maxElements) : std::uint32_t(rl->elements.size());

    rl->elementInfo.resize(offset + elementTotal);

    // If offset == 0, GrowInstanceBuffer resets and increment the buffer.
    // If this behavior ever changes, RenderShadowBegin may need to change.
    m_SceneState.GrowInstanceBuffer(renderList, offset + elementTotal, offset != 0U);
    if (!m_SceneState.currGpuPtr[renderList] && elementTotal > 0U) {
        // The old buffer was replaced for another larger one. We must start copying from scratch.
        elementTotal += offset;
        offset = 0U;
        m_SceneState.currGpuPtr[renderList] = static_cast<SceneState::InstanceData *>(
            m_SceneState.instanceBuffer[renderList].MapRawForUpload(kInstanceBuffer));
    }

    if (renderInfo) {
        renderInfo[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME] += elementTotal;
    }

    std::uint32_t repeats = 0;
    GeometryInstanceSurfaceDataCache *prevSurface = nullptr;
    for (std::uint32_t i = 0; i < elementTotal; i++) {
        GeometryInstanceSurfaceDataCache *surface = rl->elements[i + offset];
        GeometryInstanceForwardClustered *inst = surface->owner;

        SceneState::InstanceData instanceData;

        if (inst->storeTransformCache) [[likely]] {
            StoreTransformTransposed3x4(inst->transform, instanceData.transform);
            StoreTransformTransposed3x4(inst->prevTransform, instanceData.prevTransform);
            // Godot's REAL_T_IS_DOUBLE build splits the origins here; Runic's math is single precision.
        } else {
            StoreTransformTransposed3x4(Math::Mat4(1.0f), instanceData.transform);
            StoreTransformTransposed3x4(Math::Mat4(1.0f), instanceData.prevTransform);
        }

        instanceData.flags = inst->flagsCache;
        instanceData.giOffset = inst->giOffsetCache;
        instanceData.layerMask = inst->layerMask;
        instanceData.instanceUniformsOfs = std::uint32_t(inst->shaderUniformsOffset);
        instanceData.SetLightmapUvScale(inst->lightmapUvScale);

        Math::AABB surfaceAabb{Math::kZero3, Math::Vec3(kUnitAabbSize)};
        std::uint64_t format = m_Meshes.MeshSurfaceGetFormat(surface->surface);
        Math::Vec4 uvScale(kNoUvScale);

        if (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
            surfaceAabb = m_Meshes.MeshSurfaceGetAabb(surface->surface);
            uvScale = m_Meshes.MeshSurfaceGetUvScale(surface->surface);
        }

        // The texture streaming's feedback index comes with the module (checkpoint 6; kTextureStreaming).
        std::uint32_t materialFeedbackIndex = kNoMaterialFeedback;

        instanceData.SetCompressedAabb(surfaceAabb);
        instanceData.materialFeedbackIndex = materialFeedbackIndex;
        instanceData.SetUvScale(uvScale);

        m_SceneState.currGpuPtr[renderList][i + offset] = instanceData;

        const bool cantRepeat = instanceData.flags & INSTANCE_DATA_FLAG_MULTIMESH || inst->meshInstance.IsValid();

        if (prevSurface != nullptr && !cantRepeat && prevSurface->sort.keys.sortKey1 == surface->sort.keys.sortKey1 &&
            prevSurface->sort.keys.sortKey2 == surface->sort.keys.sortKey2 &&
            prevSurface->usesLightmapSpecular == surface->usesLightmapSpecular &&
            inst->mirror == prevSurface->owner->mirror && repeats < RenderElementInfo::MAX_REPEATS) {
            // this element is the same as the previous one, count repeats to draw it using instancing
            repeats++;
        } else {
            if (repeats > 0) {
                for (std::uint32_t j = 1; j <= repeats; j++) {
                    rl->elementInfo[offset + i - j].repeat = j;
                }
            }
            repeats = 1;
            if (renderInfo) {
                renderInfo[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME]++;
            }
        }

        RenderElementInfo &elementInfo = rl->elementInfo[offset + i];

        // Manually bit shift and OR the "uses_lightmap_specular" value to avoid redundant memory stores generated by
        // the compiler.
        elementInfo.value = std::uint32_t(surface->sort.keys.sortKey1 & kElementInfoSortMask) |
                            (std::uint32_t(surface->usesLightmapSpecular) << kUsesLightmapSpecularShift);

        if (cantRepeat) {
            prevSurface = nullptr;
        } else {
            prevSurface = surface;
        }
    }

    if (repeats > 0) {
        for (std::uint32_t j = 1; j <= repeats; j++) {
            rl->elementInfo[offset + elementTotal - j].repeat = j;
        }
    }

    if (updateBuffer && elementTotal > 0U) {
        m_Device.GetRenderingDevice().BufferFlush(m_SceneState.instanceBuffer[renderList].Get(kInstanceBuffer));
    }
}

void RenderForwardClustered::FillRenderList(RenderListType renderList, const RenderDataRd *renderData,
                                            PassMode passMode, bool usingSdfgi, bool usingOpaqueGi,
                                            bool usingMotionPass, bool append) {
    MeshStorage *meshStorage = &m_Meshes;
    std::uint64_t frame = GetFrameNumber();

    if (renderList == RENDER_LIST_OPAQUE) {
        m_SceneState.usedSss = false;
        m_SceneState.usedScreenTexture = false;
        m_SceneState.usedNormalTexture = false;
        m_SceneState.usedDepthTexture = false;
        m_SceneState.usedLightmap = false;
        m_SceneState.usedOpaqueStencil = false;
    }
    std::uint32_t lightmapCapturesUsed = 0;

    const RenderSceneDataRd &sceneData = *renderData->sceneData;
    // Plane(normal, point): the camera's -Z through its origin.
    Math::Plane nearPlane =
        Math::Plane::FromPointNormal(Math::Vec3(sceneData.camTransform[3]), -Math::Vec3(sceneData.camTransform[2]));
    nearPlane.d += ZNear(sceneData.camProjection);
    float zMax = ZFar(sceneData.camProjection) - ZNear(sceneData.camProjection);

    RenderList *rl = &m_RenderList[renderList];
    UpdateDirtyGeometryInstances();

    if (!append) {
        rl->Clear();
        if (renderList == RENDER_LIST_OPAQUE) {
            // Opaque fills motion and alpha lists.
            m_RenderList[RENDER_LIST_MOTION].Clear();
            m_RenderList[RENDER_LIST_ALPHA].Clear();
        }
    }

    // fill list

    for (int i = 0; i < int(renderData->instances->size()); i++) {
        GeometryInstanceForwardClustered *inst =
            static_cast<GeometryInstanceForwardClustered *>((*renderData->instances)[std::size_t(i)]);

        Math::Vec3 center = Math::Vec3(inst->transform[3]);
        if (sceneData.camOrthogonal) {
            if (inst->useAabbCenter) {
                center = inst->transformedAabb.Support(-nearPlane.normal);
            }
            inst->depth = nearPlane.SignedDistance(center) - inst->sortingOffset;
        } else {
            if (inst->useAabbCenter) {
                center = inst->transformedAabb.position + (inst->transformedAabb.size * 0.5f);
            }
            inst->depth = Math::Distance(Math::Vec3(sceneData.camTransform[3]), center) - inst->sortingOffset;
        }
        std::uint32_t depthLayer =
            std::uint32_t(std::clamp(int(inst->depth * kDepthLayers / zMax), kFirstDepthLayer, kLastDepthLayer));

        std::uint32_t flags = inst->baseFlags; // fill flags if appropriate

        if (inst->nonUniformScale) {
            flags |= INSTANCE_DATA_FLAGS_NON_UNIFORM_SCALE;
        }
        bool usesLightmap = false;
        bool usesLightmapSpecular = false;
        bool usesGi = false;
        bool usesMotion = false;
        float fadeAlpha = kNoFade;

        if (inst->fadeNear || inst->fadeFar) {
            float fadeDist = Math::Distance(inst->transformedAabb.Center(), Math::Vec3(sceneData.camTransform[3]));
            // Use `smoothstep()` to make opacity changes more gradual and less noticeable to the player.
            if (inst->fadeFar && fadeDist > inst->fadeFarBegin) {
                fadeAlpha = Smoothstep(
                    0.0f, 1.0f, 1.0f - (fadeDist - inst->fadeFarBegin) / (inst->fadeFarEnd - inst->fadeFarBegin));
            } else if (inst->fadeNear && fadeDist < inst->fadeNearEnd) {
                fadeAlpha = Smoothstep(0.0f, 1.0f,
                                       (fadeDist - inst->fadeNearBegin) / (inst->fadeNearEnd - inst->fadeNearBegin));
            }
        }

        fadeAlpha *= inst->forceAlpha * inst->parentFadeAlpha;

        flags = (flags & ~std::uint32_t(INSTANCE_DATA_FLAGS_FADE_MASK)) |
                (std::uint32_t(fadeAlpha * kFadeAlphaScale) << INSTANCE_DATA_FLAGS_FADE_SHIFT);

        if (renderList == RENDER_LIST_OPAQUE) {
            // Setup GI
            if (inst->lightmapInstance.IsValid()) {
                // find index of the lightmap_instance of the instance being rendered
                std::int32_t lightmapCullIndex = kNoLightmapCullIndex;
                for (std::uint32_t j = 0; j < m_SceneState.lightmapsUsed; j++) {
                    if (m_SceneState.lightmapIds[j] == inst->lightmapInstance) {
                        lightmapCullIndex = std::int32_t(j);
                        break;
                    }
                }
                if (lightmapCullIndex >= 0) {
                    inst->giOffsetCache = inst->lightmapSliceIndex << kGiOffsetHighShift;
                    inst->giOffsetCache |= std::uint32_t(lightmapCullIndex);
                    flags |= INSTANCE_DATA_FLAG_USE_LIGHTMAP;
                    if (m_SceneState.lightmapHasSh[lightmapCullIndex]) {
                        flags |= INSTANCE_DATA_FLAG_USE_SH_LIGHTMAP;
                        usesLightmapSpecular = m_SceneState.lightmapHasSpecular[lightmapCullIndex];
                    }
                    usesLightmap = true;
                } else {
                    inst->giOffsetCache = kNoGiOffset;
                }

            } else if (inst->lightmapSh) {
                if (lightmapCapturesUsed < m_SceneState.maxLightmapCaptures) {
                    const Color *srcCapture = inst->lightmapSh->sh;
                    LightmapCaptureData &lcd = m_SceneState.lightmapCaptures[lightmapCapturesUsed];
                    for (int j = 0; j < kShCoefficients; j++) {
                        lcd.sh[j * kColorChannels + 0] = srcCapture[j].r;
                        lcd.sh[j * kColorChannels + 1] = srcCapture[j].g;
                        lcd.sh[j * kColorChannels + 2] = srcCapture[j].b;
                        lcd.sh[j * kColorChannels + 3] = srcCapture[j].a;
                    }
                    flags |= INSTANCE_DATA_FLAG_USE_LIGHTMAP_CAPTURE;
                    inst->giOffsetCache = lightmapCapturesUsed;
                    lightmapCapturesUsed++;
                    usesLightmap = true;
                }

            } else {
                if (usingOpaqueGi) {
                    flags |= INSTANCE_DATA_FLAG_USE_GI_BUFFERS;
                }

                if (inst->voxelGiInstances[0].IsValid()) {
                    std::uint32_t probe0Index = kNoVoxelGiProbe;
                    std::uint32_t probe1Index = kNoVoxelGiProbe;

                    for (std::uint32_t j = 0; j < m_SceneState.voxelgisUsed; j++) {
                        if (m_SceneState.voxelgiIds[j] == inst->voxelGiInstances[0]) {
                            probe0Index = j;
                        } else if (m_SceneState.voxelgiIds[j] == inst->voxelGiInstances[1]) {
                            probe1Index = j;
                        }
                    }

                    if (probe0Index == kNoVoxelGiProbe && probe1Index != kNoVoxelGiProbe) {
                        // 0 must always exist if a probe exists
                        std::swap(probe0Index, probe1Index);
                    }

                    inst->giOffsetCache = probe0Index | (probe1Index << kGiOffsetHighShift);
                    flags |= INSTANCE_DATA_FLAG_USE_VOXEL_GI;
                    usesGi = true;
                } else {
                    if (usingSdfgi && inst->canSdfgi) {
                        flags |= INSTANCE_DATA_FLAG_USE_SDFGI;
                        usesGi = true;
                    }
                    inst->giOffsetCache = kNoGiOffset;
                }
            }
            if (passMode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS || passMode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI ||
                passMode == PASS_MODE_COLOR) {
                bool transformChanged =
                    inst->transformStatus == GeometryInstanceForwardClustered::TransformStatus::MOVED;
                bool hasMeshInstance = inst->meshInstance.IsValid();
                bool usesParticles = inst->baseFlags & INSTANCE_DATA_FLAG_PARTICLES;
                bool isMultimeshWithMotion = !usesParticles && (inst->baseFlags & INSTANCE_DATA_FLAG_MULTIMESH) &&
                                             meshStorage->MultimeshUsesMotionVectorsOffsets(inst->data->base);
                bool isDynamic = transformChanged || hasMeshInstance || usesParticles || isMultimeshWithMotion;
                if (passMode == PASS_MODE_COLOR && usingMotionPass) {
                    usesMotion = isDynamic;
                } else if (isDynamic) {
                    flags |= INSTANCE_DATA_FLAGS_DYNAMIC;
                }
            }
        }
        inst->flagsCache = flags;

        GeometryInstanceSurfaceDataCache *surf = inst->surfaceCaches;

        float lodDistance;

        if (sceneData.camOrthogonal) {
            lodDistance = kOrthogonalLodDistance;
        } else {
            Math::Vec3 aabbMin = inst->transformedAabb.position;
            Math::Vec3 aabbMax = inst->transformedAabb.position + inst->transformedAabb.size;
            Math::Vec3 cameraPosition = Math::Vec3(sceneData.mainCamTransform[3]);
            Math::Vec3 surfaceDistance =
                Math::Max(Math::Max(Math::kZero3, aabbMin - cameraPosition), cameraPosition - aabbMax);

            lodDistance = Math::Length(surfaceDistance);
        }

        if (inst->transformStatus != GeometryInstanceForwardClustered::TransformStatus::NONE &&
            frame > inst->prevTransformChangeFrame && inst->prevTransformChangeFrame) [[unlikely]] {
            inst->prevTransform = inst->transform;
            inst->transformStatus = GeometryInstanceForwardClustered::TransformStatus::NONE;
        }

        while (surf) {
            surf->sort.fields.usesForwardGi = 0;
            surf->sort.fields.usesLightmap = 0;
            surf->usesLightmapSpecular = false;

            // LOD
            if (sceneData.screenMeshLodThreshold > 0.0f && meshStorage->MeshSurfaceHasLod(surf->surface)) {
                std::uint32_t indices = 0;
                surf->sort.fields.lodIndex = meshStorage->MeshSurfaceGetLod(
                    surf->surface, inst->lodModelScale * inst->lodBias, lodDistance * sceneData.lodDistanceMultiplier,
                    sceneData.screenMeshLodThreshold, indices);
                if (renderData->renderInfo) {
                    indices = IndicesToPrimitives(surf->primitive, indices);
                    if (renderList == RENDER_LIST_OPAQUE) { // opaque
                        renderData->renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE]
                                                    [RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += indices;
                    } else if (renderList == RENDER_LIST_SECONDARY) { // shadow
                        renderData->renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW]
                                                    [RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += indices;
                    }
                }
            } else {
                surf->sort.fields.lodIndex = 0;
                if (renderData->renderInfo) {
                    // This does not include primitives rendered via indirect draw calls.
                    std::uint32_t toDraw = meshStorage->MeshSurfaceGetVerticesDrawnCount(surf->surface);
                    toDraw = IndicesToPrimitives(surf->primitive, toDraw);
                    toDraw *= inst->instanceCount;
                    if (renderList == RENDER_LIST_OPAQUE) { // opaque
                        renderData->renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE]
                                                    [RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += toDraw;
                    } else if (renderList == RENDER_LIST_SECONDARY) { // shadow
                        renderData->renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW]
                                                    [RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] += toDraw;
                    }
                }
            }

            // ADD Element
            if (passMode == PASS_MODE_COLOR) {
                // Godot's DEBUG_ENABLED branch runs in every build (D27).
                bool forceAlpha = GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW;

                if (fadeAlpha < kFadeAlphaPassThreshold) {
                    forceAlpha = true;
                }

                if (!forceAlpha && (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH |
                                                   GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE))) {
                    rl->AddElement(surf);
                }

                if (forceAlpha || (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA)) {
                    surf->colorPassInclusionMask = COLOR_PASS_FLAG_TRANSPARENT;
                    m_RenderList[RENDER_LIST_ALPHA].AddElement(surf);
                    if (usesGi) {
                        surf->sort.fields.usesForwardGi = 1;
                    }
                } else if (usingMotionPass &&
                           (usesMotion || (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_MOTION_VECTOR))) {
                    surf->colorPassInclusionMask = COLOR_PASS_FLAG_MOTION_VECTORS;
                    m_RenderList[RENDER_LIST_MOTION].AddElement(surf);
                } else {
                    surf->colorPassInclusionMask = kEveryColorPass;
                }

                if (usesLightmap) {
                    surf->sort.fields.usesLightmap = 1;
                    surf->usesLightmapSpecular = usesLightmapSpecular;
                    m_SceneState.usedLightmap = true;
                }

                if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_SUBSURFACE_SCATTERING) {
                    m_SceneState.usedSss = true;
                }
                if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_SCREEN_TEXTURE) {
                    m_SceneState.usedScreenTexture = true;
                }
                if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_NORMAL_TEXTURE) {
                    m_SceneState.usedNormalTexture = true;
                }
                if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_DEPTH_TEXTURE) {
                    m_SceneState.usedDepthTexture = true;
                }
                if ((surf->flags & GeometryInstanceSurfaceDataCache::FLAG_USES_STENCIL) && !forceAlpha &&
                    (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH |
                                    GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE))) {
                    m_SceneState.usedOpaqueStencil = true;
                }
            } else if (passMode == PASS_MODE_SHADOW || passMode == PASS_MODE_SHADOW_DP) {
                if (surf->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW) {
                    rl->AddElement(surf);
                }
            } else if (passMode == PASS_MODE_DEPTH_MATERIAL) {
                if (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH |
                                   GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE |
                                   GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA)) {
                    rl->AddElement(surf);
                }
            } else {
                if (surf->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH |
                                   GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE)) {
                    rl->AddElement(surf);
                }
            }

            surf->sort.fields.depthLayer = depthLayer;

            surf = surf->next;
        }
    }

    if (renderList == RENDER_LIST_OPAQUE && lightmapCapturesUsed) {
        if (!m_Device.BufferUpdate(m_SceneState.lightmapCaptureBuffer, kBufferStart,
                                   std::uint32_t(sizeof(LightmapCaptureData) * lightmapCapturesUsed),
                                   m_SceneState.lightmapCaptures)) {
            RUNIC_ERR_PRINT("the lightmap captures' buffer was not updated");
        }
    }
}

/* Render shadows */

void RenderForwardClustered::RenderShadowBegin() {
    m_SceneState.shadowPasses.clear();
    m_Device.DrawCommandBeginLabel(kShadowSetupLabel);
    UpdateRenderBaseUniformSet();

    m_RenderList[RENDER_LIST_SECONDARY].Clear();
    // No need to reset scene_state.curr_gpu_ptr or scene_state.instance_buffer[RENDER_LIST_SECONDARY]
    // because FillInstanceData will do that if it detects offset == 0u.
}

// Godot reads p_bias and p_normal_bias nowhere: the light's biases reach the shader through its light data.
void RenderForwardClustered::RenderShadowAppend(
    FramebufferId framebuffer, const std::vector<RenderGeometryInstance *> &instances, const Math::Mat4 &projection,
    const Math::Mat4 &transform, float zfar, float /*bias*/, float /*normalBias*/, bool reverseCullFace, bool useDp,
    bool useDpFlip, bool usePancake, float lodDistanceMultiplier, float screenMeshLodThreshold,
    const Math::Rect2i &rect, bool flipY, bool clearRegion, bool begin, bool /*end*/,
    RenderingServerTypes::RenderInfo *renderInfo, const Math::IVec2 & /*viewportSize*/,
    const Math::Mat4 &mainCamTransform) {
    SceneState::ShadowPass shadowPass;

    RenderSceneDataRd sceneData;
    sceneData.flipY = !flipY; // Q: Why is this inverted? Do we assume flip in shadow logic?
    sceneData.camProjection = projection;
    sceneData.camTransform = transform;
    sceneData.viewProjection[0] = projection;
    sceneData.zFar = zfar;
    sceneData.zNear = kShadowZNear;
    sceneData.lodDistanceMultiplier = lodDistanceMultiplier;
    sceneData.dualParaboloidSide = useDpFlip ? kDualParaboloidBack : kDualParaboloidFront;
    sceneData.opaquePrepassThreshold = kShadowPassThreshold;
    sceneData.time = float(m_Time);
    sceneData.timeStep = float(m_TimeStep);
    sceneData.mainCamTransform = mainCamTransform;
    sceneData.shadowPass = true;

    RenderDataRd renderData;
    renderData.sceneData = &sceneData;
    renderData.clusterSize = kSecondaryPassClusterSize;
    renderData.clusterMaxElements = kSecondaryPassClusterMaxElements;
    renderData.instances = &instances;
    renderData.renderInfo = renderInfo;

    const Math::Vec2 framebufferSize = m_Device.FramebufferGetSize(framebuffer);
    Math::IVec2 screenSize = Math::IVec2(framebufferSize);
    Math::IVec2 shadowViewportSize = rect.size;
    if (Math::Vec2(shadowViewportSize) == Math::Vec2(0.0f)) {
        shadowViewportSize = screenSize;
    }
    std::uint32_t uniformBufferIndex = SetupEnvironment(&renderData, true, screenSize, Math::Vec2(shadowViewportSize),
                                                        Color(), false, false, usePancake);

    if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_DISABLE_LOD) {
        sceneData.screenMeshLodThreshold = kLodDisabledThreshold;
    } else {
        sceneData.screenMeshLodThreshold = screenMeshLodThreshold;
    }

    PassMode passMode = useDp ? PASS_MODE_SHADOW_DP : PASS_MODE_SHADOW;

    std::uint32_t renderListFrom = std::uint32_t(m_RenderList[RENDER_LIST_SECONDARY].elements.size());
    FillRenderList(RENDER_LIST_SECONDARY, &renderData, passMode, false, false, false, kAppend);
    std::uint32_t renderListSize = std::uint32_t(m_RenderList[RENDER_LIST_SECONDARY].elements.size()) - renderListFrom;
    m_RenderList[RENDER_LIST_SECONDARY].SortByKeyRange(renderListFrom, renderListSize);
    FillInstanceData(RENDER_LIST_SECONDARY,
                     renderInfo ? renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW] : static_cast<int *>(nullptr),
                     renderListFrom, std::int32_t(renderListSize), false);

    {
        // regular forward for now
        bool flipCull = useDpFlip;
        if (flipY) {
            flipCull = !flipCull;
        }

        if (reverseCullFace) {
            flipCull = !flipCull;
        }

        shadowPass.elementFrom = renderListFrom;
        shadowPass.elementCount = renderListSize;
        shadowPass.flipCull = flipCull;
        shadowPass.passMode = passMode;

        shadowPass.rpUniformSet = UniformSetId(); // will be filled later when instance buffer is complete
        shadowPass.screenMeshLodThreshold = sceneData.screenMeshLodThreshold;
        shadowPass.lodDistanceMultiplier = sceneData.lodDistanceMultiplier;

        shadowPass.framebuffer = framebuffer;
        shadowPass.clearDepth = begin || clearRegion;
        shadowPass.rect = rect;

        shadowPass.uniformBufferIndex = uniformBufferIndex;

        m_SceneState.shadowPasses.push_back(shadowPass);
    }
}

void RenderForwardClustered::RenderShadowProcess() {
    RenderingDevice *rd = &m_Device.GetRenderingDevice();
    if (m_SceneState.instanceBuffer[RENDER_LIST_SECONDARY].GetSize(kInstanceBuffer) > 0U) {
        rd->BufferFlush(m_SceneState.instanceBuffer[RENDER_LIST_SECONDARY].Get(kInstanceBuffer));
    }

    // render shadows one after the other, so this can be done un-barriered and the driver can optimize (as well as
    // allow us to run compute at the same time)

    for (std::size_t i = 0; i < m_SceneState.shadowPasses.size(); i++) {
        // render passes need to be configured after instance buffer is done, since they need the latest version
        SceneState::ShadowPass &shadowPass = m_SceneState.shadowPasses[i];
        shadowPass.rpUniformSet =
            SetupRenderPassUniformSet(RENDER_LIST_SECONDARY, nullptr, false, Core::Rid(),
                                      m_Materials.SamplersRdGetDefault(), shadowPass.uniformBufferIndex, false);
    }

    m_Device.DrawCommandEndLabel();
}

void RenderForwardClustered::RenderShadowEnd() {
    m_Device.DrawCommandBeginLabel(kShadowRenderLabel);

    for (SceneState::ShadowPass &shadowPass : m_SceneState.shadowPasses) {
        RenderListParameters renderListParameters(
            m_RenderList[RENDER_LIST_SECONDARY].elements.data() + shadowPass.elementFrom,
            m_RenderList[RENDER_LIST_SECONDARY].elementInfo.data() + shadowPass.elementFrom,
            int(shadowPass.elementCount), shadowPass.flipCull, shadowPass.passMode, kNoColorPassFlags, true, false,
            shadowPass.rpUniformSet, false, Math::Vec2(0.0f), shadowPass.lodDistanceMultiplier,
            shadowPass.screenMeshLodThreshold, kSingleView, shadowPass.elementFrom);
        RenderListWithDrawList(&renderListParameters, shadowPass.framebuffer,
                               shadowPass.clearDepth ? DrawFlags::ClearDepth : DrawFlags::DefaultAll, {}, kReversedZFar,
                               kDefaultClearStencil,
                               Math::Rect{Math::Vec2(shadowPass.rect.position), Math::Vec2(shadowPass.rect.size)});
    }

    m_Device.DrawCommandEndLabel();
}

void RenderForwardClustered::GeometryInstanceForwardClustered::MarkDirty() {
    if (dirtyListElement.InList()) {
        return;
    }

    // clear surface caches
    GeometryInstanceSurfaceDataCache *surf = surfaceCaches;

    while (surf) {
        GeometryInstanceSurfaceDataCache *next = surf->next;
        renderer->m_GeometryInstanceSurfaceAlloc.Free(surf);
        surf = next;
    }

    surfaceCaches = nullptr;

    renderer->m_GeometryInstanceDirtyList.Add(&dirtyListElement);
}

void RenderForwardClustered::UpdateGlobalPipelineDataRequirementsFromProject() {
    const int msaa3dMode = kProjectMsaa3d;
    const bool directionalShadow16Bits = kDirectionalShadow16Bits;
    const bool positionalShadow16Bits = kPositionalShadowAtlas16Bits;
    m_GlobalPipelineDataRequired.bits.use16BitShadows = directionalShadow16Bits || positionalShadow16Bits;
    m_GlobalPipelineDataRequired.bits.use32BitShadows = !directionalShadow16Bits || !positionalShadow16Bits;
    m_GlobalPipelineDataRequired.bits.textureSamples =
        static_cast<std::uint32_t>(RenderSceneBuffersRd::MsaaToSamples(RenderSceneBuffersRd::GetNearestSupportedMsaa3d(
            m_Device.GetRenderingDevice(), RSE::ViewportMSAA(msaa3dMode), RenderBuffersCanBeStorage())));
}

void RenderForwardClustered::UpdateGlobalPipelineDataRequirementsFromLightStorage() {
    // The light storage's get_shadow_cubemaps_used and get_shadow_dual_paraboloid_used come with it (checkpoint 3):
    // until then no omni light has rendered a cubemap or dual paraboloid shadow.
    m_GlobalPipelineDataRequired.bits.useShadowCubemaps = kShadowCubemapsUsed;
    m_GlobalPipelineDataRequired.bits.useShadowDualParaboloid = kShadowDualParaboloidUsed;
}

void RenderForwardClustered::GeometryInstanceAddSurfaceWithMaterial(GeometryInstanceForwardClustered *ginstance,
                                                                    std::uint32_t surface,
                                                                    SceneShaderForwardClustered::MaterialData *material,
                                                                    std::uint32_t materialId, std::uint32_t shaderId,
                                                                    Core::Rid mesh) {
    MeshStorage *meshStorage = &m_Meshes;
    std::uint32_t flags = 0;

    if (material->shaderData->usesSss) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_SUBSURFACE_SCATTERING;
        m_GlobalSurfaceData.sssUsed = true;
    }

    if (material->shaderData->usesScreenTexture) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_SCREEN_TEXTURE;
        m_GlobalSurfaceData.screenTextureUsed = true;
    }

    if (material->shaderData->usesDepthTexture) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_DEPTH_TEXTURE;
        m_GlobalSurfaceData.depthTextureUsed = true;
    }

    if (material->shaderData->usesNormalTexture) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_NORMAL_TEXTURE;
        m_GlobalSurfaceData.normalTextureUsed = true;
    }

    if (ginstance->data->castDoubleSidedShadows) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_DOUBLE_SIDED_SHADOWS;
    }

    if (material->shaderData->stencilEnabled) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_STENCIL;
    }

    if (material->shaderData->UsesAlphaPass()) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA;
        if (material->shaderData->UsesDepthInAlphaPass()) {
            flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH;
            flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW;
        }
    } else {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE;
        flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH;
        flags |= GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW;
    }

    if (material->shaderData->usesParticleTrails) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_PARTICLE_TRAILS;
    }

    if (material->shaderData->IsAnimated()) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_MOTION_VECTOR;
    }

    if (material->shaderData->stencilEnabled) {
        if (material->shaderData->stencilFlags & SceneShaderForwardClustered::ShaderData::STENCIL_FLAG_READ) {
            // Stencil materials which read from the stencil buffer must be in the alpha pass.
            // This is critical to preserve compatibility once we'll have the compositor.
            if (!(flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA)) {
                std::string shaderPath =
                    material->shaderData->path.empty() ? std::string() : "(" + material->shaderData->path + ")";
                RUNIC_ERR_PRINT(std::format("Attempting to use a shader {} that reads stencil but is not in the alpha "
                                            "queue. Ensure the material uses alpha blending or has depth_draw disabled "
                                            "or depth_test disabled.",
                                            shaderPath));
            }
        }
    }

    SceneShaderForwardClustered::MaterialData *materialShadow = nullptr;
    void *surfaceShadow = nullptr;
    if (material->shaderData->UsesSharedShadowMaterial()) {
        flags |= GeometryInstanceSurfaceDataCache::FLAG_USES_SHARED_SHADOW_MATERIAL;
        materialShadow = static_cast<SceneShaderForwardClustered::MaterialData *>(
            m_Materials.MaterialGetData(m_SceneShader.defaultMaterial, MaterialStorage::SHADER_TYPE_3D));

        Core::Rid shadowMesh = meshStorage->MeshGetShadowMesh(mesh);
        if (shadowMesh.IsValid()) {
            surfaceShadow = meshStorage->MeshGetSurface(shadowMesh, surface);
        }
    } else {
        materialShadow = material;
    }

    GeometryInstanceSurfaceDataCache *sdcache = m_GeometryInstanceSurfaceAlloc.Allocate();

    sdcache->flags = flags;

    sdcache->shader = material->shaderData;
    sdcache->material = material;
    sdcache->materialUniformSet = material->uniformSet;
    sdcache->surface = meshStorage->MeshGetSurface(mesh, surface);
    sdcache->primitive = meshStorage->MeshSurfaceGetPrimitive(sdcache->surface);
    sdcache->surfaceIndex = surface;

    if (ginstance->data->dirtyDependencies) {
        m_Utilities.BaseUpdateDependency(mesh, &ginstance->data->dependencyTracker);
    }

    // shadow
    sdcache->shaderShadow = materialShadow->shaderData;
    sdcache->materialUniformSetShadow = materialShadow->uniformSet;

    sdcache->surfaceShadow = surfaceShadow ? surfaceShadow : sdcache->surface;

    sdcache->owner = ginstance;

    sdcache->next = ginstance->surfaceCaches;
    ginstance->surfaceCaches = sdcache;

    // sortkey
    sdcache->sort.keys.sortKey1 = 0;
    sdcache->sort.keys.sortKey2 = 0;

    sdcache->sort.fields.surfaceIndex = surface;
    sdcache->sort.fields.materialIdHi = (materialId & kMaterialIdHiMask) >> kMaterialIdLoBits;
    sdcache->sort.fields.materialIdLo = (materialId & kMaterialIdLoMask);
    sdcache->sort.fields.shaderId = shaderId;
    sdcache->sort.fields.geometryId = mesh.GetLocalIndex(); // only meshes can repeat anyway
    sdcache->sort.fields.usesForwardGi = ginstance->canSdfgi;
    sdcache->sort.fields.priority = material->priority;
    sdcache->sort.fields.usesProjector = ginstance->usingProjectors;
    sdcache->sort.fields.usesSoftshadow = ginstance->usingSoftshadows;

    std::uint64_t format = m_Meshes.MeshSurfaceGetFormat(sdcache->surface);
    if (material->shaderData->usesTangent && !material->shaderData->writesTangent &&
        !(format & RSE::ARRAY_FORMAT_TANGENT)) {
        std::string shaderPath =
            material->shaderData->path.empty() ? std::string() : "(" + material->shaderData->path + ")";
        std::string meshPath =
            meshStorage->MeshGetPath(mesh).empty() ? std::string() : "(" + meshStorage->MeshGetPath(mesh) + ")";
        RUNIC_WARN_PRINT(std::format(
            "Attempting to use a shader {} that requires tangents with a mesh {} that doesn't contain tangents. "
            "Ensure that meshes are imported with the 'ensure_tangents' option. If creating your own meshes, add an "
            "`ARRAY_TANGENT` array (when using ArrayMesh) or call `generate_tangents()` (when using SurfaceTool).",
            shaderPath, meshPath));
    }

    if constexpr (kPreloadPipelinesOnSurfaceCacheConstruction) {
        if (!sdcache->compilationDirtyElement.InList()) {
            m_GeometrySurfaceCompilationDirtyList.Add(&sdcache->compilationDirtyElement);
        }

        if (!sdcache->compilationAllElement.InList()) {
            m_GeometrySurfaceCompilationAllList.Add(&sdcache->compilationAllElement);
        }
    }
}

void RenderForwardClustered::GeometryInstanceAddSurfaceWithMaterialChain(
    GeometryInstanceForwardClustered *ginstance, std::uint32_t surface,
    SceneShaderForwardClustered::MaterialData *materialValue, Core::Rid matSrc, Core::Rid mesh) {
    SceneShaderForwardClustered::MaterialData *material = materialValue;
    MaterialStorage *materialStorage = &m_Materials;

    GeometryInstanceAddSurfaceWithMaterial(ginstance, surface, material, matSrc.GetLocalIndex(),
                                           materialStorage->MaterialGetShaderId(matSrc), mesh);

    while (material->nextPass.IsValid()) {
        Core::Rid nextPass = material->nextPass;
        material = static_cast<SceneShaderForwardClustered::MaterialData *>(
            materialStorage->MaterialGetData(nextPass, MaterialStorage::SHADER_TYPE_3D));
        if (!material || !material->shaderData->IsValid()) {
            break;
        }
        if (ginstance->data->dirtyDependencies) {
            materialStorage->MaterialUpdateDependency(nextPass, &ginstance->data->dependencyTracker);
        }
        GeometryInstanceAddSurfaceWithMaterial(ginstance, surface, material, nextPass.GetLocalIndex(),
                                               materialStorage->MaterialGetShaderId(nextPass), mesh);
    }
}

void RenderForwardClustered::GeometryInstanceAddSurface(GeometryInstanceForwardClustered *ginstance,
                                                        std::uint32_t surface, Core::Rid materialRid, Core::Rid mesh) {
    MaterialStorage *materialStorage = &m_Materials;
    Core::Rid mSrc;

    mSrc = ginstance->data->materialOverride.IsValid() ? ginstance->data->materialOverride : materialRid;

    SceneShaderForwardClustered::MaterialData *material = nullptr;

    if (mSrc.IsValid()) {
        material = static_cast<SceneShaderForwardClustered::MaterialData *>(
            materialStorage->MaterialGetData(mSrc, MaterialStorage::SHADER_TYPE_3D));
        if (!material || !material->shaderData->IsValid()) {
            material = nullptr;
        }
    }

    if (material) {
        if (ginstance->data->dirtyDependencies) {
            materialStorage->MaterialUpdateDependency(mSrc, &ginstance->data->dependencyTracker);
        }
    } else {
        material = static_cast<SceneShaderForwardClustered::MaterialData *>(
            materialStorage->MaterialGetData(m_SceneShader.defaultMaterial, MaterialStorage::SHADER_TYPE_3D));
        mSrc = m_SceneShader.defaultMaterial;
    }

    RUNIC_ERR_FAIL_NULL(material);

    GeometryInstanceAddSurfaceWithMaterialChain(ginstance, surface, material, mSrc, mesh);

    if (ginstance->data->materialOverlay.IsValid()) {
        mSrc = ginstance->data->materialOverlay;

        material = static_cast<SceneShaderForwardClustered::MaterialData *>(
            materialStorage->MaterialGetData(mSrc, MaterialStorage::SHADER_TYPE_3D));
        if (material && material->shaderData->IsValid()) {
            if (ginstance->data->dirtyDependencies) {
                materialStorage->MaterialUpdateDependency(mSrc, &ginstance->data->dependencyTracker);
            }

            GeometryInstanceAddSurfaceWithMaterialChain(ginstance, surface, material, mSrc, mesh);
        }
    }
}

void RenderForwardClustered::GeometryInstanceUpdate(RenderGeometryInstance *geometryInstance) {
    MeshStorage *meshStorage = &m_Meshes;
    // ParticlesStorage comes with checkpoint 6.
    GeometryInstanceForwardClustered *ginstance = static_cast<GeometryInstanceForwardClustered *>(geometryInstance);

    if (ginstance->data->dirtyDependencies) {
        ginstance->data->dependencyTracker.UpdateBegin();
    }

    // add geometry for drawing
    switch (ginstance->data->baseType) {
    case RSE::INSTANCE_MESH: {
        const Core::Rid *materials = nullptr;
        std::uint32_t surfaceCount;
        Core::Rid mesh = ginstance->data->base;

        materials = meshStorage->MeshGetSurfaceCountAndMaterials(mesh, surfaceCount);
        if (materials) {
            // if no materials, no surfaces.
            const Core::Rid *instMaterials = ginstance->data->surfaceMaterials.data();
            std::uint32_t surfMatCount = std::uint32_t(ginstance->data->surfaceMaterials.size());

            for (std::uint32_t j = 0; j < surfaceCount; j++) {
                Core::Rid material = (j < surfMatCount && instMaterials[j].IsValid()) ? instMaterials[j] : materials[j];
                GeometryInstanceAddSurface(ginstance, j, material, mesh);
            }
        }

        ginstance->instanceCount = kSingleInstance;

    } break;

    case RSE::INSTANCE_MULTIMESH: {
        Core::Rid mesh = meshStorage->MultimeshGetMesh(ginstance->data->base);
        if (mesh.IsValid()) {
            const Core::Rid *materials = nullptr;
            std::uint32_t surfaceCount;

            materials = meshStorage->MeshGetSurfaceCountAndMaterials(mesh, surfaceCount);
            if (materials) {
                for (std::uint32_t j = 0; j < surfaceCount; j++) {
                    GeometryInstanceAddSurface(ginstance, j, materials[j], mesh);
                }
            }

            ginstance->instanceCount = meshStorage->MultimeshGetInstancesToDraw(ginstance->data->base);
        }

    } break;
    case RSE::INSTANCE_PARTICLES: {
        // The particles' draw passes and amount (particles_get_draw_passes, particles_get_draw_pass_mesh,
        // particles_get_amount) come with the particles storage (checkpoint 6); the utilities report no particles
        // until then.
    } break;

    default: {
    }
    }

    // Fill push constant

    ginstance->baseFlags = 0;

    bool storeTransform = true;
    if (ginstance->data->baseType == RSE::INSTANCE_MULTIMESH) {
        ginstance->baseFlags |= INSTANCE_DATA_FLAG_MULTIMESH;

        if (meshStorage->MultimeshGetTransformFormat(ginstance->data->base) == RSE::MULTIMESH_TRANSFORM_2D) {
            ginstance->baseFlags |= INSTANCE_DATA_FLAG_MULTIMESH_FORMAT_2D;
        }
        if (meshStorage->MultimeshUsesColors(ginstance->data->base)) {
            ginstance->baseFlags |= INSTANCE_DATA_FLAG_MULTIMESH_HAS_COLOR;
        }
        if (meshStorage->MultimeshUsesCustomData(ginstance->data->base)) {
            ginstance->baseFlags |= INSTANCE_DATA_FLAG_MULTIMESH_HAS_CUSTOM_DATA;
        }
        if (meshStorage->MultimeshUsesIndirect(ginstance->data->base)) {
            ginstance->baseFlags |= INSTANCE_DATA_FLAG_MULTIMESH_INDIRECT;
        }

        ginstance->transformsUniformSet = meshStorage->MultimeshGet3dUniformSet(
            ginstance->data->base, m_SceneShader.defaultShaderRd, TRANSFORMS_UNIFORM_SET);

    } else if (ginstance->data->baseType == RSE::INSTANCE_PARTICLES) {
        // The particles' flags, trail stride, local coordinates, first update, instance buffer set and dependency
        // come with the particles storage (checkpoint 6).
    } else if (ginstance->data->baseType == RSE::INSTANCE_MESH) {
        // The skeletons (skeleton_is_valid, skeleton_get_3d_uniform_set, skeleton_update_dependency) come with
        // checkpoint 6: until then no skeleton is valid.
        ginstance->transformsUniformSet = UniformSetId();
    }

    ginstance->storeTransformCache = storeTransform;
    ginstance->canSdfgi = false;

    // LightStorage::lightmap_instance_is_valid comes with the light storage (checkpoint 3): until then no lightmap
    // instance is valid.
    const bool lightmapInstanceIsValid = false;
    if (!lightmapInstanceIsValid) {
        if (ginstance->voxelGiInstances[0].IsNull() &&
            (ginstance->data->useBakedLight || ginstance->data->useDynamicGi)) {
            ginstance->canSdfgi = true;
        }
    }

    if (ginstance->data->dirtyDependencies) {
        ginstance->data->dependencyTracker.UpdateEnd();
        ginstance->data->dirtyDependencies = false;
    }

    ginstance->dirtyListElement.RemoveFromList();
}

void RenderForwardClustered::MeshCompilePipelineForSurface(
    SceneShaderForwardClustered::ShaderData *shader, void *meshSurface, bool ubershader, bool instancedSurface,
    RSE::PipelineSource source, SceneShaderForwardClustered::ShaderData::PipelineKey &rPipelineKey,
    std::vector<ShaderPipelinePair> *rPipelinePairs) {
    MeshStorage *meshStorage = &m_Meshes;
    std::uint64_t inputMask = shader->GetVertexInputMask(rPipelineKey.version, rPipelineKey.colorPassFlags, ubershader);
    bool pipelineMotionVectors =
        rPipelineKey.colorPassFlags & SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
    bool emulatePointSize = shader->usesPointSize && m_SceneShader.emulatePointSize;
    rPipelineKey.vertexFormatId = meshStorage->MeshSurfaceGetVertexFormat(meshSurface, inputMask, instancedSurface,
                                                                          pipelineMotionVectors, emulatePointSize);
    rPipelineKey.ubershader = ubershader;

    shader->pipelineHashMap.CompilePipeline(rPipelineKey, rPipelineKey.Hash(), source, ubershader);

    if (rPipelinePairs != nullptr) {
        rPipelinePairs->push_back({shader, rPipelineKey});
    }
}

void RenderForwardClustered::MeshCompilePipelinesForSurface(const SurfacePipelineData &surface,
                                                            const GlobalPipelineData &global,
                                                            RSE::PipelineSource source,
                                                            std::vector<ShaderPipelinePair> *rPipelinePairs) {
    MeshStorage *meshStorage = &m_Meshes;
    bool octmapUseStorage = OctmapUseStorage();

    // Retrieve from the scene shader which groups are currently enabled.
    const bool multiviewEnabled = global.bits.useMultiview && m_SceneShader.IsMultiviewShaderGroupEnabled();
    const DataFormat buffersColorFormat = RenderBuffersGetPreferredColorFormat();
    const bool buffersCanBeStorage = RenderBuffersCanBeStorage();
    const TextureSamples textureSamples = TextureSamples(global.bits.textureSamples);

    // Set the attributes common to all pipelines.
    SceneShaderForwardClustered::ShaderData::PipelineKey pipelineKey;
    pipelineKey.cullMode = CullMode::None;
    pipelineKey.primitiveType = meshStorage->MeshSurfaceGetPrimitive(surface.meshSurface);
    pipelineKey.wireframe = false;

    // Grab the shader and surface used for most passes.
    const std::uint32_t multiviewIterations = multiviewEnabled ? kOptionOn : kOptionOff;
    const std::uint32_t lightmapIterations =
        global.bits.useLightmaps && surface.canUseLightmap ? kOptionOn : kOptionOff;
    const std::uint32_t alphaIterations = surface.usesTransparent ? kOptionOn : kOptionOff;
    for (std::uint32_t multiview = kWithoutOption; multiview < multiviewIterations; multiview++) {
        for (std::uint32_t lightmap = kWithoutOption; lightmap < lightmapIterations; lightmap++) {
            for (std::uint32_t alpha = surface.usesOpaque ? kWithoutOption : kWithOption; alpha < alphaIterations;
                 alpha++) {
                // Generate all the possible variants used during the color pass.
                pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_COLOR_PASS;
                pipelineKey.colorPassFlags = 0;

                if (lightmap) {
                    pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_LIGHTMAP;
                }

                if (alpha) {
                    pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_TRANSPARENT;
                }

                if (multiview) {
                    pipelineKey.colorPassFlags |= SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MULTIVIEW;
                } else if (global.bits.useReflectionProbes) {
                    // Reflection probe can't be rendered in multiview.
                    pipelineKey.framebufferFormatId = GetReflectionProbeColorFramebufferFormatForPipeline(
                        m_Device, octmapUseStorage, RenderBuffersGetPreferredColorFormat());
                    MeshCompilePipelineForSurface(surface.shader, surface.meshSurface, true, surface.instanced, source,
                                                  pipelineKey, rPipelinePairs);
                }

                // View count is assumed to be 2 as the configuration is dependent on the viewport. It's likely a safe
                // assumption for stereo rendering.
                std::uint32_t viewCount = multiview ? kStereoViewCount : kSingleView;
                pipelineKey.framebufferFormatId = GetColorFramebufferFormatForPipeline(
                    m_Device, buffersColorFormat, buffersCanBeStorage, textureSamples, false, false, viewCount);
                MeshCompilePipelineForSurface(surface.shader, surface.meshSurface, true, surface.instanced, source,
                                              pipelineKey, rPipelinePairs);

                // Generate all the possible variants used during the advanced color passes.
                const std::uint32_t separateSpecularIterations =
                    global.bits.useSeparateSpecular ? kOptionOn : kOptionOff;
                const std::uint32_t motionVectorsIterations = global.bits.useMotionVectors ? kOptionOn : kOptionOff;
                std::uint32_t baseColorPassFlags = pipelineKey.colorPassFlags;
                for (std::uint32_t separateSpecular = kWithoutOption; separateSpecular < separateSpecularIterations;
                     separateSpecular++) {
                    for (std::uint32_t motionVectors = kWithoutOption; motionVectors < motionVectorsIterations;
                         motionVectors++) {
                        if (!separateSpecular && !motionVectors) {
                            // This case was already generated.
                            continue;
                        }

                        pipelineKey.colorPassFlags = baseColorPassFlags;

                        if (separateSpecular) {
                            pipelineKey.colorPassFlags |=
                                SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_SEPARATE_SPECULAR;
                        }

                        if (motionVectors) {
                            pipelineKey.colorPassFlags |=
                                SceneShaderForwardClustered::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
                        }

                        pipelineKey.framebufferFormatId = GetColorFramebufferFormatForPipeline(
                            m_Device, buffersColorFormat, buffersCanBeStorage, textureSamples, separateSpecular,
                            motionVectors, viewCount);
                        MeshCompilePipelineForSurface(surface.shader, surface.meshSurface, true, surface.instanced,
                                                      source, pipelineKey, rPipelinePairs);
                    }
                }
            }
        }
    }

    if (!surface.usesDepth) {
        return;
    }

    // Generate the depth pipelines if the material supports depth or it must be part of the shadow pass.
    pipelineKey.colorPassFlags = 0;

    if (global.bits.useNormalAndRoughness) {
        // A lot of different effects rely on normal and roughness being written to during the depth pass.
        pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS;
        pipelineKey.framebufferFormatId =
            GetDepthFramebufferFormatForPipeline(m_Device, buffersCanBeStorage, textureSamples, true, false);
        MeshCompilePipelineForSurface(surface.shader, surface.meshSurface, true, surface.instanced, source, pipelineKey,
                                      rPipelinePairs);
    }

    if (global.bits.useVoxelgi) {
        // Depth pass with VoxelGI support.
        pipelineKey.version =
            SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI;
        pipelineKey.framebufferFormatId =
            GetDepthFramebufferFormatForPipeline(m_Device, buffersCanBeStorage, textureSamples, true, true);
        MeshCompilePipelineForSurface(surface.shader, surface.meshSurface, true, surface.instanced, source, pipelineKey,
                                      rPipelinePairs);
    }

    if (global.bits.useSdfgi) {
        // Depth pass with SDFGI support.
        pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_SDF;
        pipelineKey.framebufferFormatId =
            GetDepthFramebufferFormatForPipeline(m_Device, buffersCanBeStorage, textureSamples, false, false);
        MeshCompilePipelineForSurface(surface.shader, surface.meshSurface, true, surface.instanced, source, pipelineKey,
                                      rPipelinePairs);

        // Depth pass with SDFGI support for an empty framebuffer.
        pipelineKey.framebufferFormatId = m_Device.FramebufferFormatCreateEmpty();
        MeshCompilePipelineForSurface(surface.shader, surface.meshSurface, true, surface.instanced, source, pipelineKey,
                                      rPipelinePairs);
    }

    // The dedicated depth passes use a different version of the surface and the shader.
    pipelineKey.primitiveType = meshStorage->MeshSurfaceGetPrimitive(surface.meshSurfaceShadow);
    pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
    pipelineKey.framebufferFormatId =
        GetDepthFramebufferFormatForPipeline(m_Device, buffersCanBeStorage, textureSamples, false, false);
    MeshCompilePipelineForSurface(surface.shaderShadow, surface.meshSurfaceShadow, true, surface.instanced, source,
                                  pipelineKey, rPipelinePairs);

    if (global.bits.useShadowDualParaboloid) {
        pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_DP;
        MeshCompilePipelineForSurface(surface.shaderShadow, surface.meshSurfaceShadow, true, surface.instanced, source,
                                      pipelineKey, rPipelinePairs);
    }

    if (global.bits.useShadowCubemaps) {
        pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
        pipelineKey.framebufferFormatId = GetShadowCubemapFramebufferFormatForPipeline(m_Device);
        MeshCompilePipelineForSurface(surface.shaderShadow, surface.meshSurfaceShadow, true, surface.instanced, source,
                                      pipelineKey, rPipelinePairs);
    }

    // Atlas shadowmaps (omni lights) can be in both 16-bit and 32-bit versions.
    const std::uint32_t use16BitsStart = global.bits.use32BitShadows ? kWithoutOption : kWithOption;
    const std::uint32_t use16BitsIterations = global.bits.use16BitShadows ? kOptionOn : kOptionOff;
    for (std::uint32_t use16Bits = use16BitsStart; use16Bits < use16BitsIterations; use16Bits++) {
        pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
        pipelineKey.framebufferFormatId = GetShadowAtlasFramebufferFormatForPipeline(m_Device, use16Bits);
        MeshCompilePipelineForSurface(surface.shaderShadow, surface.meshSurfaceShadow, true, surface.instanced, source,
                                      pipelineKey, rPipelinePairs);

        if (global.bits.useShadowDualParaboloid) {
            pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_DP;
            MeshCompilePipelineForSurface(surface.shaderShadow, surface.meshSurfaceShadow, true, surface.instanced,
                                          source, pipelineKey, rPipelinePairs);
        }
    }

    if (global.bits.useReflectionProbes) {
        // Depth pass for reflection probes. Normally this will be redundant as the format is the exact same as the
        // shadow cubemap.
        pipelineKey.version = SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS;
        pipelineKey.framebufferFormatId = GetReflectionProbeDepthFramebufferFormatForPipeline(m_Device);
        MeshCompilePipelineForSurface(surface.shaderShadow, surface.meshSurfaceShadow, true, surface.instanced, source,
                                      pipelineKey, rPipelinePairs);
    }
}

void RenderForwardClustered::MeshGenerateAllPipelinesForSurfaceCache(GeometryInstanceSurfaceDataCache *surfaceCache,
                                                                     const GlobalPipelineData &global) {
    bool usesAlphaPass = (surfaceCache->flags & GeometryInstanceSurfaceDataCache::FLAG_PASS_ALPHA) != 0;
    float multipliedFadeAlpha = surfaceCache->owner->forceAlpha * surfaceCache->owner->parentFadeAlpha;
    bool usesFade = (multipliedFadeAlpha < kFadeAlphaPassThreshold) || surfaceCache->owner->fadeNear ||
                    surfaceCache->owner->fadeFar;
    SurfacePipelineData surface;
    surface.meshSurface = surfaceCache->surface;
    surface.meshSurfaceShadow = surfaceCache->surfaceShadow;
    surface.shader = surfaceCache->shader;
    surface.shaderShadow = surfaceCache->shaderShadow;
    surface.instanced = surfaceCache->owner->meshInstance.IsValid();
    surface.usesOpaque = !usesAlphaPass;
    surface.usesTransparent = usesAlphaPass || usesFade;
    surface.usesDepth = (surfaceCache->flags & (GeometryInstanceSurfaceDataCache::FLAG_PASS_DEPTH |
                                                GeometryInstanceSurfaceDataCache::FLAG_PASS_OPAQUE |
                                                GeometryInstanceSurfaceDataCache::FLAG_PASS_SHADOW)) != 0;
    surface.canUseLightmap = surfaceCache->owner->lightmapInstance.IsValid() || surfaceCache->owner->lightmapSh;
    MeshCompilePipelinesForSurface(surface, global, RSE::PIPELINE_SOURCE_SURFACE);
}

void RenderForwardClustered::UpdateDirtyGeometryInstances() {
    while (m_GeometryInstanceDirtyList.First()) {
        GeometryInstanceUpdate(m_GeometryInstanceDirtyList.First()->Self());
    }

    UpdateDirtyGeometryPipelines();
}

void RenderForwardClustered::UpdateDirtyGeometryPipelines() {
    if (m_GlobalPipelineDataRequired.key != m_GlobalPipelineDataCompiled.key) {
        // Go through the entire list of surfaces and compile pipelines for everything again.
        for (GeometryInstanceSurfaceDataCache &surfaceCache : m_GeometrySurfaceCompilationAllList) {
            MeshGenerateAllPipelinesForSurfaceCache(&surfaceCache, m_GlobalPipelineDataRequired);

            if (surfaceCache.compilationDirtyElement.InList()) {
                // Remove any elements from the dirty list as they don't need to be processed again.
                m_GeometrySurfaceCompilationDirtyList.Remove(&surfaceCache.compilationDirtyElement);
            }
        }

        m_GlobalPipelineDataCompiled.key = m_GlobalPipelineDataRequired.key;
    } else {
        // Compile pipelines only for the dirty list.
        if (!m_GeometrySurfaceCompilationDirtyList.First()) {
            return;
        }

        while (m_GeometrySurfaceCompilationDirtyList.First() != nullptr) {
            GeometryInstanceSurfaceDataCache *surfaceCache = m_GeometrySurfaceCompilationDirtyList.First()->Self();
            MeshGenerateAllPipelinesForSurfaceCache(surfaceCache, m_GlobalPipelineDataCompiled);
            surfaceCache->compilationDirtyElement.RemoveFromList();
        }
    }
}

void RenderForwardClustered::GeometryInstanceDependencyChanged(Dependency::DependencyChangedNotification notification,
                                                               DependencyTracker *tracker) {
    switch (notification) {
    case Dependency::DEPENDENCY_CHANGED_MATERIAL:
    case Dependency::DEPENDENCY_CHANGED_MESH:
    case Dependency::DEPENDENCY_CHANGED_PARTICLES:
    case Dependency::DEPENDENCY_CHANGED_PARTICLES_INSTANCES:
    case Dependency::DEPENDENCY_CHANGED_MULTIMESH:
    case Dependency::DEPENDENCY_CHANGED_SKELETON_DATA: {
        static_cast<RenderGeometryInstance *>(tracker->userdata)->MarkDirty();
        static_cast<GeometryInstanceForwardClustered *>(tracker->userdata)->data->dirtyDependencies = true;
    } break;
    case Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES: {
        GeometryInstanceForwardClustered *ginstance =
            static_cast<GeometryInstanceForwardClustered *>(tracker->userdata);
        if (ginstance->data->baseType == RSE::INSTANCE_MULTIMESH) {
            ginstance->instanceCount = ginstance->renderer->m_Meshes.MultimeshGetInstancesToDraw(ginstance->data->base);
        }
    } break;
    default: {
        // rest of notifications of no interest
    } break;
    }
}
void RenderForwardClustered::GeometryInstanceDependencyDeleted(const Core::Rid & /*dependency*/,
                                                               DependencyTracker *tracker) {
    static_cast<RenderGeometryInstance *>(tracker->userdata)->MarkDirty();
    static_cast<GeometryInstanceForwardClustered *>(tracker->userdata)->data->dirtyDependencies = true;
}

RenderGeometryInstance *RenderForwardClustered::GeometryInstanceCreate(Core::Rid base) {
    RSE::InstanceType type = m_Utilities.GetBaseType(base);
    RUNIC_ERR_FAIL_COND_V(!((1 << type) & RSE::INSTANCE_GEOMETRY_MASK), nullptr);

    GeometryInstanceForwardClustered *ginstance = m_GeometryInstanceAlloc.Allocate();
    ginstance->renderer = this;
    ginstance->data = std::make_unique<GeometryInstanceForwardClustered::Data>();

    ginstance->data->base = base;
    ginstance->data->baseType = type;
    ginstance->data->dependencyTracker.userdata = ginstance;
    ginstance->data->dependencyTracker.changedCallback = GeometryInstanceDependencyChanged;
    ginstance->data->dependencyTracker.deletedCallback = GeometryInstanceDependencyDeleted;

    ginstance->MarkDirty();

    return ginstance;
}

void RenderForwardClustered::GeometryInstanceForwardClustered::SetTransform(const Math::Mat4 &transformValue,
                                                                            const Math::AABB &aabb,
                                                                            const Math::AABB &transformedAabbValue) {
    std::uint64_t frame = renderer->GetFrameNumber();
    if (frame != prevTransformChangeFrame) {
        prevTransform = transform;
        prevTransformChangeFrame = frame;
        transformStatus = TransformStatus::MOVED;
    } else if (transformStatus == TransformStatus::TELEPORTED) [[unlikely]] {
        prevTransform = transform;
    }

    RenderGeometryInstanceBase::SetTransform(transformValue, aabb, transformedAabbValue);
}

void RenderForwardClustered::GeometryInstanceForwardClustered::ResetMotionVectors() {
    prevTransform = transform;
    transformStatus = TransformStatus::TELEPORTED;
}

void RenderForwardClustered::GeometryInstanceForwardClustered::SetUseLightmap(Core::Rid lightmapInstanceValue,
                                                                              const Math::Rect &lightmapUvScaleValue,
                                                                              int lightmapSliceIndexValue) {
    lightmapInstance = lightmapInstanceValue;
    lightmapUvScale = lightmapUvScaleValue;
    lightmapSliceIndex = std::uint32_t(lightmapSliceIndexValue);

    MarkDirty();
}

void RenderForwardClustered::GeometryInstanceForwardClustered::SetLightmapCapture(const Color *sh9) {
    if (sh9) {
        if (lightmapSh == nullptr) {
            lightmapSh = renderer->m_GeometryInstanceLightmapSh.Allocate();
        }

        std::memcpy(lightmapSh->sh, sh9, sizeof(Color) * kShCoefficients);
    } else {
        if (lightmapSh != nullptr) {
            renderer->m_GeometryInstanceLightmapSh.Free(lightmapSh);
            lightmapSh = nullptr;
        }
    }
    MarkDirty();
}

void RenderForwardClustered::GeometryInstanceFree(RenderGeometryInstance *geometryInstance) {
    GeometryInstanceForwardClustered *ginstance = static_cast<GeometryInstanceForwardClustered *>(geometryInstance);
    RUNIC_ERR_FAIL_NULL(ginstance);
    if (ginstance->lightmapSh != nullptr) {
        m_GeometryInstanceLightmapSh.Free(ginstance->lightmapSh);
    }
    GeometryInstanceSurfaceDataCache *surf = ginstance->surfaceCaches;
    while (surf) {
        GeometryInstanceSurfaceDataCache *next = surf->next;
        m_GeometryInstanceSurfaceAlloc.Free(surf);
        surf = next;
    }
    ginstance->data.reset();
    m_GeometryInstanceAlloc.Free(ginstance);
}

std::uint32_t RenderForwardClustered::GeometryInstanceGetPairMask() { return (1U << RSE::INSTANCE_VOXEL_GI); }

void RenderForwardClustered::MeshGeneratePipelines(Core::Rid mesh, bool backgroundCompilation) {
    MaterialStorage *materialStorage = &m_Materials;
    MeshStorage *meshStorage = &m_Meshes;
    Core::Rid shadowMesh = meshStorage->MeshGetShadowMesh(mesh);
    std::uint32_t surfaceCount = 0;
    const Core::Rid *materials = meshStorage->MeshGetSurfaceCountAndMaterials(mesh, surfaceCount);
    std::vector<ShaderPipelinePair> pipelinePairs;
    for (std::uint32_t i = 0; i < surfaceCount; i++) {
        if (materials[i].IsNull()) {
            continue;
        }

        void *meshSurface = meshStorage->MeshGetSurface(mesh, i);
        void *meshSurfaceShadow = meshSurface;
        SceneShaderForwardClustered::MaterialData *material = static_cast<SceneShaderForwardClustered::MaterialData *>(
            materialStorage->MaterialGetData(materials[i], MaterialStorage::SHADER_TYPE_3D));
        if (material == nullptr || !material->shaderData->IsValid()) {
            continue;
        }

        SceneShaderForwardClustered::ShaderData *shader = material->shaderData;
        SceneShaderForwardClustered::ShaderData *shaderShadow = shader;
        if (material->shaderData->UsesSharedShadowMaterial()) {
            SceneShaderForwardClustered::MaterialData *materialShadow =
                static_cast<SceneShaderForwardClustered::MaterialData *>(
                    materialStorage->MaterialGetData(m_SceneShader.defaultMaterial, MaterialStorage::SHADER_TYPE_3D));
            if (materialShadow != nullptr) {
                shaderShadow = materialShadow->shaderData;
                if (shadowMesh.IsValid()) {
                    meshSurfaceShadow = meshStorage->MeshGetSurface(shadowMesh, i);
                }
            }
        }

        if (!shader->IsValid()) {
            continue;
        }

        SurfacePipelineData surface;
        surface.meshSurface = meshSurface;
        surface.meshSurfaceShadow = meshSurfaceShadow;
        surface.shader = shader;
        surface.shaderShadow = shaderShadow;
        surface.instanced = meshStorage->MeshNeedsInstance(mesh, true);
        surface.usesOpaque = !material->shaderData->UsesAlphaPass();
        surface.usesTransparent = material->shaderData->UsesAlphaPass();
        surface.usesDepth =
            surface.usesOpaque || (surface.usesTransparent && material->shaderData->UsesDepthInAlphaPass());
        surface.canUseLightmap = meshStorage->MeshSurfaceGetFormat(meshSurface) & RSE::ARRAY_FORMAT_TEX_UV2;
        MeshCompilePipelinesForSurface(surface, m_GlobalPipelineDataRequired, RSE::PIPELINE_SOURCE_MESH,
                                       &pipelinePairs);
    }

    // Wait for all the pipelines that were compiled. This will force the loader to wait on all ubershader pipelines to
    // be ready.
    if (!backgroundCompilation && !pipelinePairs.empty()) {
        for (ShaderPipelinePair pair : pipelinePairs) {
            pair.first->pipelineHashMap.WaitForPipeline(pair.second.Hash());
        }
    }
}

std::uint32_t RenderForwardClustered::GetPipelineCompilations(RSE::PipelineSource source) {
    return m_SceneShader.GetPipelineCompilations(source);
}

void RenderForwardClustered::EnableFeatures(RenderingShaderLibrary::FeatureBits featureBits) {
    if (HasAll(featureBits, RenderingShaderLibrary::FeatureBits::Multiview)) {
        m_SceneShader.EnableMultiviewShaderGroup();
    }

    if (HasAll(featureBits, RenderingShaderLibrary::FeatureBits::Advanced)) {
        m_SceneShader.EnableAdvancedShaderGroup(HasAll(featureBits, RenderingShaderLibrary::FeatureBits::Multiview));
    }

    if (HasAll(featureBits, RenderingShaderLibrary::FeatureBits::Vrs)) {
        // gi.enable_vrs_shader_group: GI comes with checkpoint 4.
    }
}

std::string RenderForwardClustered::GetName() const { return std::string(kRendererName); }

void RenderForwardClustered::GeometryInstanceForwardClustered::PairVoxelGiInstances(
    const Core::Rid *voxelGiInstancesValue, std::uint32_t voxelGiInstanceCount) {
    if (voxelGiInstanceCount > 0) {
        voxelGiInstances[0] = voxelGiInstancesValue[0];
    } else {
        voxelGiInstances[0] = Core::Rid();
    }

    if (voxelGiInstanceCount > 1) {
        voxelGiInstances[1] = voxelGiInstancesValue[1];
    } else {
        voxelGiInstances[1] = Core::Rid();
    }
}

void RenderForwardClustered::GeometryInstanceForwardClustered::SetSoftshadowProjectorPairing(bool softshadow,
                                                                                             bool projector) {
    usingProjectors = projector;
    usingSoftshadows = softshadow;
    MarkDirty();
}

std::uint32_t RenderForwardClustered::IndicesToPrimitives(RSE::PrimitiveType primitive, std::uint32_t indices) {
    static const std::uint32_t divisor[RSE::PRIMITIVE_MAX] = {1, 2, 1, 3, 1};
    static const std::uint32_t subtractor[RSE::PRIMITIVE_MAX] = {0, 0, 1, 0, 2};
    return (indices - subtractor[primitive]) / divisor[primitive];
}

void RenderForwardClustered::UpdateShaderQualitySettings() {
    SceneShader::ShaderSpecialization specialization = {};
    specialization.bits0.decalUseMipmaps = DecalsGetFilter() == RSE::DECAL_FILTER_NEAREST_MIPMAPS ||
                                           DecalsGetFilter() == RSE::DECAL_FILTER_LINEAR_MIPMAPS ||
                                           DecalsGetFilter() == RSE::DECAL_FILTER_NEAREST_MIPMAPS_ANISOTROPIC ||
                                           DecalsGetFilter() == RSE::DECAL_FILTER_LINEAR_MIPMAPS_ANISOTROPIC;

    specialization.bits0.projectorUseMipmaps =
        LightProjectorsGetFilter() == RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS ||
        LightProjectorsGetFilter() == RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS ||
        LightProjectorsGetFilter() == RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS_ANISOTROPIC ||
        LightProjectorsGetFilter() == RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS_ANISOTROPIC;

    specialization.bits0.softShadowSamples = std::uint32_t(SoftShadowSamplesGet());
    specialization.bits0.penumbraShadowSamples = std::uint32_t(PenumbraShadowSamplesGet());
    specialization.bits0.directionalSoftShadowSamples = std::uint32_t(DirectionalSoftShadowSamplesGet());
    specialization.bits0.directionalPenumbraShadowSamples = std::uint32_t(DirectionalPenumbraShadowSamplesGet());
    specialization.bits0.useLightmapBicubicFilter = LightmapFilterBicubicGet();
    specialization.bits1.fogUseLegacyBlending = FogUseLegacyBlendingGet();
    m_SceneShader.SetDefaultSpecialization(specialization);

    BaseUniformsChanged(); // also need this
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

// _mesh_compile_pipelines_for_surface's octmap_use_storage asks the copy effects (checkpoint 5) whether they rasterize
// the octmaps: RendererSceneRenderRD's constructor sets their RASTER_EFFECT_OCTMAP only when the render buffers cannot
// be storage.
bool RenderForwardClustered::OctmapUseStorage() { return RenderBuffersCanBeStorage(); }

/* Phase A's frame through Godot's lists (D129) */

// RendererSceneRenderRD::render_scene, then _render_scene and its _pre_opaque_render, for what Phase A draws: a camera
// over Phase A's render buffers, the directional lights, their shadows and the environment's colors. What Godot does
// for the storages and effects that come later (the light storage's positional lights, probes, decals and lightmaps,
// checkpoint 3; the environment storage, the sky, fog and GI, checkpoint 4; RenderBufferDataForwardClustered, MSAA,
// motion vectors and the compositor effects, part 4) is left out where it would run, with the checkpoint that brings
// it.
/* Render Scene */

// _render_scene. What it reads of the light storage and the cluster builder (checkpoint 3), the sky, GI and the fog
// (checkpoint 4), the effects (resolve, copy, screen-space, VRS, TAA, FSR2; checkpoint 5) is named where it runs
// (D97); MetalFX (METAL_MFXTEMPORAL_ENABLED) is not taken (the parity table's Metal row).
void RenderForwardClustered::RenderSceneInternal(RenderDataRd *renderData, const Color &defaultBgColor) {
    m_SceneState.usedUniformBufferCount = 0;

    Impl &d = *m_Impl;

    RUNIC_ERR_FAIL_NULL(renderData);

    std::shared_ptr<RenderSceneBuffersRd> rb = renderData->renderBuffers;
    RUNIC_ERR_FAIL_COND(!rb);
    std::shared_ptr<RenderBufferDataForwardClustered> rbData;
    if (rb->HasCustomData(kRbScopeForwardClustered)) {
        // Our forward clustered custom data buffer will only be available when we're rendering our normal view.
        // This will not be available when rendering reflection probes.
        rbData =
            std::static_pointer_cast<RenderBufferDataForwardClustered>(rb->GetCustomData(kRbScopeForwardClustered));
    }
    bool isReflectionProbe = renderData->reflectionProbe.IsValid();
    bool isMultiview = rb->GetViewCount() > kSingleView;

    // texture_multisamples (1, 2, 4 and 8 samples for each MSAA mode) is what the resolve effects take (checkpoint 5).

    // first of all, make a new render pass
    // fill up ubo

    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Prepare 3D Scene");

    // get info about our rendering effects
    bool ceNeedsMotionVectors = CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_MOTION_VECTORS);
    bool ceNeedsNormalRoughness = CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_ROUGHNESS);
    bool ceNeedsSeparateSpecular =
        CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_NEEDS_SEPARATE_SPECULAR);

    // sdfgi first
    UpdateSdfgi(renderData);

    // assign render indices to voxel_gi_instances: gi.voxel_gi_instance_set_render_index (checkpoint 4), for GI's voxel
    // GI instances.

    // obtain cluster builder: a reflection probe instance's (light_storage->owns_reflection_probe_instance: the light
    // storage makes them, checkpoint 3; it owns none before) or the render buffers' (the cluster builder, checkpoint 3:
    // the stand-in's cluster buffer until then).
    const bool ownsReflectionProbeInstance = kNoReflectionProbeInstances;
    BufferId currentClusterBuffer;
    if (ownsReflectionProbeInstance) {
        // reflection_probe_instance_get_cluster_builder, and the probe's baked exposure from the camera attributes
        // (checkpoint 3).
    } else if (rbData) {
        currentClusterBuffer = rbData->clusterBuffer;

        renderData->voxelGiCount = 0;

        if (rb->HasCustomData(kRbScopeSdfgi)) {
            // The SDFGI data's update_cascades, pre_process_gi and update_light come with GI (checkpoint 4).
        }

        // gi.setup_voxel_gi_instances comes with GI (checkpoint 4).
    } else {
        RUNIC_ERR_PRINT("No render buffer nor reflection atlas, bug"); // Should never happen!
        return;                                                        // No point in continuing, we'll just crash.
    }

    RUNIC_ERR_FAIL_COND(!currentClusterBuffer); // ERR_FAIL_NULL(current_cluster_builder)

    renderData->clusterBuffer = currentClusterBuffer;
    renderData->clusterSize = kClusterSize;
    renderData->clusterMaxElements = rb->GetMaxClusterElements();

    // _update_vrs: VRS comes with checkpoint 5.

    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Setup 3D Scene");

    bool usingDebugMvs = GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_MOTION_VECTORS;
    bool usingTaa = rb->GetUseTaa();

    enum {
        SCALE_NONE,
        SCALE_FSR2,
        SCALE_MFX,
    } scaleType = SCALE_NONE;

    switch (rb->GetScaling3dMode()) {
    case RSE::VIEWPORT_SCALING_3D_MODE_FSR2:
        scaleType = SCALE_FSR2;
        break;
    case RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL:
        // METAL_MFXTEMPORAL_ENABLED is not defined: SCALE_MFX is Metal's.
        scaleType = SCALE_NONE;
        break;
    default:
        break;
    }

    bool usingUpscaling = scaleType != SCALE_NONE;

    // check if we need motion vectors
    bool motionVectorsRequired;
    if (usingDebugMvs) {
        motionVectorsRequired = true;
    } else if (ceNeedsMotionVectors) {
        motionVectorsRequired = true;
    } else if (!isReflectionProbe && usingTaa) {
        motionVectorsRequired = true;
    } else if (!isReflectionProbe && usingUpscaling) {
        motionVectorsRequired = true;
    } else {
        motionVectorsRequired = false;
    }

    // p_render_data->scene_data->subsurface_scatter_width = subsurface_scatter_size;
    renderData->sceneData->calculateMotionVectors = motionVectorsRequired;
    renderData->sceneData->directionalLightCount = kNoDirectionalLights;
    renderData->sceneData->opaquePrepassThreshold = kDepthPrepassThreshold;

    Math::IVec2 screenSize;
    FramebufferId colorFramebuffer;
    FramebufferId colorOnlyFramebuffer;
    FramebufferId depthFramebuffer;
    MaterialStorage::Samplers samplers;

    PassMode depthPassMode = PASS_MODE_DEPTH;
    std::uint32_t colorPassFlags = kNoColorPassFlags;
    std::vector<ClearColor> depthPassClear;
    bool usingSeparateSpecular = false;
    bool usingSsao =
        !isReflectionProbe && renderData->environment.IsValid() && EnvironmentGetSsaoEnabled(renderData->environment);
    bool usingSsr = false;
    bool usingSscs = false;
    bool usingSdfgi = false;
    bool usingVoxelgi = false;
    bool reverseCull = Math::Basis::FromMat3(Math::Mat3(renderData->sceneData->camTransform)).Determinant() < 0.0f;
    bool usingSsil =
        !isReflectionProbe && renderData->environment.IsValid() && EnvironmentGetSsilEnabled(renderData->environment);
    bool usingMotionPass = rbData && usingUpscaling;

    if (isReflectionProbe) {
        // The reflection probe instance's resolution, its framebuffers for this pass and whether its probe is interior
        // (which takes the environment away) come from the light storage (checkpoint 3).

        reverseCull = true; // for some reason our views are inverted
        samplers = m_Materials.SamplersRdGetDefault();

        // Indicate pipelines for reflection probes are required.
        m_GlobalPipelineDataRequired.bits.useReflectionProbes = true;
    } else {
        screenSize = rb->GetInternalSize();

        if (renderData->sceneData->calculateMotionVectors) {
            colorPassFlags |= COLOR_PASS_FLAG_MOTION_VECTORS;
            m_SceneShader.EnableAdvancedShaderGroup();

            // Indicate pipelines for motion vectors are required.
            m_GlobalPipelineDataRequired.bits.useMotionVectors = true;
        }

        if (renderData->voxelGiInstances->size() > 0) {
            usingVoxelgi = true;
        }

        if (renderData->environment.IsValid()) {
            if (EnvironmentGetSdfgiEnabled(renderData->environment) &&
                GetDebugDrawMode() != RSE::VIEWPORT_DEBUG_DRAW_UNSHADED) {
                usingSdfgi = true;
            }
            if (EnvironmentGetSsrEnabled(renderData->environment)) {
                if (!renderData->transparentBg) {
                    usingSsr = true;
                } else if (!d.warnedSsrTransparentBackground) {
                    d.warnedSsrTransparentBackground = true;
                    RUNIC_WARN_PRINT("Screen-space reflections are not supported in viewports with a transparent "
                                     "background. Disabling SSR in transparent viewport.");
                }
            }
        }

        if (kContactShadowEnabled) {
            usingSscs = true;
        }

        if (renderData->sceneData->viewCount > kSingleView) {
            colorPassFlags |= COLOR_PASS_FLAG_MULTIVIEW;
            // Try enabling here in case is_xr_enabled() returns false.
            m_SceneShader.shader->EnableGroup(SceneShaderForwardClustered::SHADER_GROUP_MULTIVIEW);

            // Indicate pipelines for multiview are required.
            m_GlobalPipelineDataRequired.bits.useMultiview = true;
        }

        colorFramebuffer = rbData->GetColorPassFb(colorPassFlags);
        colorOnlyFramebuffer = rbData->GetColorOnlyFb();
        samplers = rb->GetSamplers();
    }

    renderData->sceneData->emissiveExposureNormalization = kResetEmissiveExposureNormalization;

    m_Device.DrawCommandBeginLabel(kRenderSetupLabel);

    SetupLightmaps(renderData, *renderData->lightmaps, renderData->sceneData->camTransform);
    SetupVoxelgis(*renderData->voxelGiInstances);
    std::uint32_t depthPrepassUniformBufferIndex =
        SetupEnvironment(renderData, isReflectionProbe, screenSize, Math::Vec2(screenSize), defaultBgColor, false);

    // May have changed due to the above (light buffer enlarged, as an example).
    UpdateRenderBaseUniformSet();

    FillRenderList(RENDER_LIST_OPAQUE, renderData, PASS_MODE_COLOR, usingSdfgi, usingSdfgi || usingVoxelgi,
                   usingMotionPass);
    m_RenderList[RENDER_LIST_OPAQUE].SortByKey();
    m_RenderList[RENDER_LIST_MOTION].SortByKey();
    m_RenderList[RENDER_LIST_ALPHA].SortByReverseDepthAndPriority();

    int *renderInfo = renderData->renderInfo ? renderData->renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE]
                                             : static_cast<int *>(nullptr);
    FillInstanceData(RENDER_LIST_OPAQUE, renderInfo);
    FillInstanceData(RENDER_LIST_MOTION, renderInfo);
    FillInstanceData(RENDER_LIST_ALPHA, renderInfo);

    m_Device.DrawCommandEndLabel();

    if (!isReflectionProbe) {
        if (usingVoxelgi) {
            depthPassMode = PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI;
        } else if (renderData->environment.IsValid()) {
            if (usingSsr || usingSdfgi || EnvironmentGetSsaoEnabled(renderData->environment) || usingSsil ||
                usingSscs || ceNeedsNormalRoughness || GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_NORMAL_BUFFER ||
                m_SceneState.usedNormalTexture) {
                depthPassMode = PASS_MODE_DEPTH_NORMAL_ROUGHNESS;
            }
        } else if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_NORMAL_BUFFER || m_SceneState.usedNormalTexture) {
            depthPassMode = PASS_MODE_DEPTH_NORMAL_ROUGHNESS;
        }

        switch (depthPassMode) {
        case PASS_MODE_DEPTH: {
            depthFramebuffer = rbData->GetDepthFb();
        } break;
        case PASS_MODE_DEPTH_NORMAL_ROUGHNESS: {
            depthFramebuffer = rbData->GetDepthFb(RenderBufferDataForwardClustered::DEPTH_FB_ROUGHNESS);
            depthPassClear.push_back(kTransparentBlack);
        } break;
        case PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI: {
            depthFramebuffer = rbData->GetDepthFb(RenderBufferDataForwardClustered::DEPTH_FB_ROUGHNESS_VOXELGI);
            depthPassClear.push_back(kTransparentBlack);
            depthPassClear.push_back(kTransparentBlack);
        } break;
        default: {
        };
        }
    }

    // ss_effects->sss_get_quality: the screen-space effects' (checkpoint 5), which process subsurface scattering; it
    // stands at disabled until they come, so a material's subsurface scattering draws without the separate specular
    // they would merge back.
    bool usingSss = rbData && !isReflectionProbe && m_SceneState.usedSss &&
                    kSubSurfaceScatteringQuality != RSE::SUB_SURFACE_SCATTERING_QUALITY_DISABLED;

    if (usingSss && renderData->transparentBg) {
        if (!d.warnedSssTransparentBackground) {
            d.warnedSssTransparentBackground = true;
            RUNIC_WARN_PRINT("Sub-surface scattering is not supported in viewports with a transparent background. "
                             "Disabling SSS in transparent viewport.");
        }
        usingSss = false;
    }

    if ((usingSss || ceNeedsSeparateSpecular) && !usingSeparateSpecular) {
        usingSeparateSpecular = true;
        colorPassFlags |= COLOR_PASS_FLAG_SEPARATE_SPECULAR;
        colorFramebuffer = rbData->GetColorPassFb(colorPassFlags);
    }

    // Ensure this is allocated so we don't get a stutter the first time an object with SSS appears on screen.
    if (m_GlobalSurfaceData.sssUsed && !isReflectionProbe) {
        rbData->EnsureSpecular();
    }

    if (m_GlobalSurfaceData.normalTextureUsed && !isReflectionProbe) {
        rbData->EnsureNormalRoughnessTexture();
    }

    if (usingSss || usingSeparateSpecular || m_SceneState.usedLightmap || m_SceneState.lightmapsUsed > 0 ||
        usingVoxelgi || m_GlobalSurfaceData.sssUsed) {
        m_SceneShader.EnableAdvancedShaderGroup(renderData->sceneData->viewCount > kSingleView);
    }

    // Update the global pipeline requirements with all the features found to be in use in this scene.
    if (depthPassMode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS || m_GlobalSurfaceData.normalTextureUsed) {
        m_GlobalPipelineDataRequired.bits.useNormalAndRoughness = true;
    }

    if (m_SceneState.usedLightmap || m_SceneState.lightmapsUsed > 0) {
        m_GlobalPipelineDataRequired.bits.useLightmaps = true;
    }

    if (usingVoxelgi) {
        m_GlobalPipelineDataRequired.bits.useVoxelgi = true;
    }

    if (usingSeparateSpecular || m_GlobalSurfaceData.sssUsed) {
        m_GlobalPipelineDataRequired.bits.useSeparateSpecular = true;
    }

    // Update the compiled pipelines if any of the requirements have changed.
    UpdateDirtyGeometryPipelines();

    // The sky's radiance texture (sky_get_radiance_texture_rd) and its luminance and brightness multipliers are the
    // sky's (checkpoint 4): no radiance texture before.
    Core::Rid radianceTexture;
    bool drawSky = false;
    bool drawSkyFogOnly = false;

    Color clearColor;
    bool loadColor = false;

    if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW) {
        clearColor = Color(0, 0, 0, 1); // in overdraw mode, BG should always be black
    } else if (IsEnvironment(renderData->environment)) {
        RSE::EnvironmentBG bgMode = EnvironmentGetBackground(renderData->environment);
        float bgEnergyMultiplier = EnvironmentGetBgEnergyMultiplier(renderData->environment);
        bgEnergyMultiplier *= EnvironmentGetBgIntensity(renderData->environment);
        RSE::EnvironmentReflectionSource reflectionSource = EnvironmentGetReflectionSource(renderData->environment);

        if (renderData->cameraAttributes.IsValid()) {
            bgEnergyMultiplier *=
                m_CameraAttributes.CameraAttributesGetExposureNormalizationFactor(renderData->cameraAttributes);
        }

        switch (bgMode) {
        case RSE::ENV_BG_CLEAR_COLOR:
        case RSE::ENV_BG_COLOR: {
            clearColor =
                bgMode == RSE::ENV_BG_CLEAR_COLOR ? defaultBgColor : EnvironmentGetBgColor(renderData->environment);

            if (!renderData->transparentBg &&
                (rb->HasCustomData(kRbScopeFog) || EnvironmentGetFogEnabled(renderData->environment))) {
                drawSkyFogOnly = true;
                // The sky's fog material takes the clear color as "clear_color" (checkpoint 4).
            }

            clearColor = clearColor.SrgbToLinear();
            clearColor.r *= bgEnergyMultiplier;
            clearColor.g *= bgEnergyMultiplier;
            clearColor.b *= bgEnergyMultiplier;
        } break;
        case RSE::ENV_BG_SKY: {
            drawSky = !renderData->transparentBg;
        } break;
        case RSE::ENV_BG_CANVAS: {
            if (!isReflectionProbe) {
                // The render target's texture is copied into the color framebuffer (converted to linear when the target
                // is not HDR) with the copy effects (checkpoint 5).
            }
            loadColor = true;
        } break;
        case RSE::ENV_BG_KEEP: {
            loadColor = true;
        } break;
        case RSE::ENV_BG_CAMERA_FEED: {
        } break;
        default: {
        }
        }

        // setup sky if used for ambient, reflections, or background
        if (drawSky || drawSkyFogOnly ||
            (reflectionSource == RSE::ENV_REFLECTION_SOURCE_BG && bgMode == RSE::ENV_BG_SKY) ||
            reflectionSource == RSE::ENV_REFLECTION_SOURCE_SKY ||
            EnvironmentGetAmbientSource(renderData->environment) == RSE::ENV_AMBIENT_SOURCE_SKY) {
            RUNIC_RENDER_TIMESTAMP(m_Utilities, kSetupSkyLabel);
            m_Device.DrawCommandBeginLabel(kSetupSkyLabel);

            // Setup our sky render information for this frame/viewport: sky.setup_sky (checkpoint 4).

            Core::Rid skyRid = EnvironmentGetSky(renderData->environment);
            if (skyRid.IsValid()) {
                // The sky's radiance buffers and its radiance texture (checkpoint 4), which makes the skies.
            } else {
                // do not try to draw sky if invalid
                drawSky = false;
            }

            if (drawSky || drawSkyFogOnly) {
                // update sky half/quarter res buffers (if required): sky.update_res_buffers (checkpoint 4).
            }

            m_Device.DrawCommandEndLabel();
        }

        if (bgMode != RSE::ENV_BG_CLEAR_COLOR && bgMode != RSE::ENV_BG_COLOR) {
            clearColor = clearColor.SrgbToLinear();
        }
    } else {
        clearColor = defaultBgColor.SrgbToLinear();
    }

    // After this point clear_color has linear encoding.

    RSE::ViewportMSAA msaa = rb->GetMsaa3d();
    bool useMsaa = msaa != RSE::VIEWPORT_MSAA_DISABLED;

    bool cePreOpaqueResolvedColor =
        useMsaa && CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_COLOR,
                                            RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE);
    bool cePostOpaqueResolvedColor =
        useMsaa && CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_COLOR,
                                            RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_OPAQUE);
    bool cePreTransparentResolvedColor =
        useMsaa && CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_COLOR,
                                            RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);

    bool cePreOpaqueResolvedDepth =
        useMsaa && CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH,
                                            RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE);
    bool cePostOpaqueResolvedDepth =
        useMsaa && CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH,
                                            RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_OPAQUE);
    bool cePreTransparentResolvedDepth =
        useMsaa && CompositorEffectsHasFlag(renderData, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH,
                                            RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT);

    bool debugVoxelgis = GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_ALBEDO ||
                         GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_LIGHTING ||
                         GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_EMISSION;
    bool debugSdfgiProbes = GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_SDFGI_PROBES;
    bool forceDepthPrePass = m_SceneState.usedOpaqueStencil || usingSsao || usingSsr || usingSscs || usingSsil;
    bool depthPrePass = (forceDepthPrePass || m_SceneShader.depthPrepassEnabled) && depthFramebuffer.IsValid();

    SceneShaderForwardClustered::ShaderSpecialization baseSpecialization = m_SceneShader.defaultSpecialization;
    baseSpecialization.bits0.useDepthFog =
        renderData->environment.IsValid() &&
        EnvironmentGetFogMode(renderData->environment) == RSE::EnvironmentFogMode::ENV_FOG_MODE_DEPTH;

    if (depthPrePass) { // depth pre pass
        bool needsPreResolve = NeedsPostPrepassRender(renderData, usingSdfgi || usingVoxelgi);
        if (needsPreResolve) {
            RUNIC_RENDER_TIMESTAMP(m_Utilities, "GI + Render Depth Pre-Pass (Parallel)");
        } else {
            RUNIC_RENDER_TIMESTAMP(m_Utilities, kDepthPrePassLabel);
        }
        if (needsPreResolve) {
            // pre clear the depth framebuffer, as AMD (and maybe others?) use compute for it, and barrier other compute
            // shaders.
            m_Device.DrawListBegin(depthFramebuffer, DrawFlags::ClearAll, depthPassClear, kReversedZFar);
            m_Device.DrawListEnd();
            // start compute processes here, so they run at the same time as depth pre-pass
            PostPrepassRender(renderData, usingSdfgi || usingVoxelgi);
        }

        m_Device.DrawCommandBeginLabel(kDepthPrePassLabel);

        UniformSetId rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_OPAQUE, nullptr, isMultiview, Core::Rid(),
                                                              samplers, depthPrepassUniformBufferIndex);

        bool finishDepth = usingSsao || usingSsil || usingSdfgi || usingVoxelgi || cePreOpaqueResolvedDepth ||
                           cePostOpaqueResolvedDepth;
        RenderListParameters renderListParams(
            m_RenderList[RENDER_LIST_OPAQUE].elements.data(), m_RenderList[RENDER_LIST_OPAQUE].elementInfo.data(),
            int(m_RenderList[RENDER_LIST_OPAQUE].elements.size()), reverseCull, depthPassMode, kNoColorPassFlags,
            !rbData, renderData->directionalLightSoftShadows, rpUniformSet,
            GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, kNoMaterialUvOffset,
            renderData->sceneData->lodDistanceMultiplier, renderData->sceneData->screenMeshLodThreshold,
            renderData->sceneData->viewCount, kNoElementOffset, baseSpecialization, !isReflectionProbe);
        RenderListWithDrawList(&renderListParams, depthFramebuffer,
                               needsPreResolve ? DrawFlags::DefaultAll : DrawFlags::ClearAll, depthPassClear,
                               kReversedZFar, kDefaultClearStencil, renderData->renderRegion.ToRect());

        m_Device.DrawCommandEndLabel();

        if (useMsaa) {
            RUNIC_RENDER_TIMESTAMP(m_Utilities, kResolveDepthPrePassLabel);
            m_Device.DrawCommandBeginLabel(kResolveDepthPrePassLabel);
            if (depthPassMode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS ||
                depthPassMode == PASS_MODE_DEPTH_NORMAL_ROUGHNESS_VOXEL_GI) {
                // resolve_effects->resolve_gi for each view (the depth, the normal-roughness and the voxel GI buffers):
                // the resolve effects (checkpoint 5).
            } else if (finishDepth) {
                // resolve_effects->resolve_depth for each view (checkpoint 5).
            }
            m_Device.DrawCommandEndLabel();
        }
    }

    {
        if (cePreOpaqueResolvedColor && !d.warnedPreOpaqueResolvedColor) {
            // We haven't rendered color data yet so...
            d.warnedPreOpaqueResolvedColor = true;
            RUNIC_WARN_PRINT("Pre opaque rendering effects can't access resolved color buffers.");
        }

        if (cePreOpaqueResolvedDepth && !depthPrePass && !d.warnedPreOpaqueResolvedDepth) {
            // We haven't rendered depth data yet so...
            d.warnedPreOpaqueResolvedDepth = true;
            RUNIC_WARN_PRINT("Pre opaque rendering effects can't access resolved depth buffers.");
        }

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Process Pre Opaque Compositor Effects");
        ProcessCompositorEffects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_OPAQUE, renderData);
    }

    TextureId normalRoughnessViews[RendererSceneRender::MAX_RENDER_VIEWS];
    TextureId voxelGiViews[RendererSceneRender::MAX_RENDER_VIEWS];

    if (rbData) {
        if (rbData->HasNormalRoughness()) {
            for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
                normalRoughnessViews[v] = rbData->GetNormalRoughness(v);
            }
        }
        if (rbData->HasVoxelgi()) {
            for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
                voxelGiViews[v] = rbData->GetVoxelgi(v);
            }
        }
    }
    PreOpaqueRender(renderData, usingSsao, usingSsil, usingSsr, usingSscs, usingSdfgi || usingVoxelgi,
                    normalRoughnessViews, voxelGiViews);

    // current_cluster_builder->get_cluster_count_by_type(ELEMENT_TYPE_AREA_LIGHT) sets cluster_has_area_light: the
    // stand-in's cluster buffer holds no area light (checkpoint 3), so the default specialization's stands.

    RUNIC_RENDER_TIMESTAMP(m_Utilities, kOpaquePassLabel);

    m_Device.DrawCommandBeginLabel(kOpaquePassLabel);

    renderData->sceneData->directionalLightCount = renderData->directionalLightCount;
    renderData->sceneData->opaquePrepassThreshold = kOpaquePassThreshold;

    // Shadow pass can change the base uniform set samplers.
    UpdateRenderBaseUniformSet();

    std::uint32_t opaquePassUniformBufferIndex = SetupEnvironment(
        renderData, isReflectionProbe, screenSize, Math::Vec2(screenSize), defaultBgColor, true, usingMotionPass);

    UniformSetId rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_OPAQUE, renderData, isMultiview, radianceTexture,
                                                          samplers, opaquePassUniformBufferIndex, true);

    {
        bool renderMotionPass = !m_RenderList[RENDER_LIST_MOTION].elements.empty();

        {
            std::vector<ClearColor> c;
            if (!loadColor) {
                if (usingSeparateSpecular || rbData) {
                    // Effects that rely on separate specular, like subsurface scattering, must clear the alpha to zero.
                    clearColor.a = kTransparentClearAlpha;
                }
                c.push_back(ClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a));

                if (rbData) {
                    c.push_back(kTransparentBlack); // Separate specular.
                    c.push_back(kTransparentBlack); // Motion vector. Pushed to the clear color vector even if the
                                                    // framebuffer isn't bound.
                }
            }

            std::uint32_t opaqueColorPassFlags =
                usingMotionPass ? (colorPassFlags & ~std::uint32_t(COLOR_PASS_FLAG_MOTION_VECTORS)) : colorPassFlags;
            FramebufferId opaqueFramebuffer =
                usingMotionPass ? rbData->GetColorPassFb(opaqueColorPassFlags) : colorFramebuffer;
            RenderListParameters renderListParams(
                m_RenderList[RENDER_LIST_OPAQUE].elements.data(), m_RenderList[RENDER_LIST_OPAQUE].elementInfo.data(),
                int(m_RenderList[RENDER_LIST_OPAQUE].elements.size()), reverseCull, PASS_MODE_COLOR,
                opaqueColorPassFlags, !rbData, renderData->directionalLightSoftShadows, rpUniformSet,
                GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, kNoMaterialUvOffset,
                renderData->sceneData->lodDistanceMultiplier, renderData->sceneData->screenMeshLodThreshold,
                renderData->sceneData->viewCount, kNoElementOffset, baseSpecialization, !isReflectionProbe);
            RenderListWithDrawList(&renderListParams, opaqueFramebuffer,
                                   (loadColor ? DrawFlags::DefaultAll : DrawFlags::ClearColorAll) |
                                       (depthPrePass ? DrawFlags::DefaultAll : DrawFlags::ClearDepth),
                                   c, kReversedZFar, kDefaultClearStencil, renderData->renderRegion.ToRect());
        }

        m_Device.DrawCommandEndLabel();

        if (usingMotionPass) {
            // SCALE_MFX's motion_vectors_store is Metal's.
            std::vector<ClearColor> motionVectorClearColors;
            motionVectorClearColors.push_back(kNoMotionClearColor);
            m_Device.DrawListBegin(rbData->GetVelocityOnlyFb(), DrawFlags::ClearAll, motionVectorClearColors);
            m_Device.DrawListEnd();
        }

        if (renderMotionPass) {
            m_Device.DrawCommandBeginLabel(kMotionPassLabel);

            RUNIC_RENDER_TIMESTAMP(m_Utilities, kMotionPassLabel);

            rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_MOTION, renderData, isMultiview, radianceTexture,
                                                     samplers, opaquePassUniformBufferIndex, true);

            RenderListParameters renderListParams(
                m_RenderList[RENDER_LIST_MOTION].elements.data(), m_RenderList[RENDER_LIST_MOTION].elementInfo.data(),
                int(m_RenderList[RENDER_LIST_MOTION].elements.size()), reverseCull, PASS_MODE_COLOR, colorPassFlags,
                !rbData, renderData->directionalLightSoftShadows, rpUniformSet,
                GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, kNoMaterialUvOffset,
                renderData->sceneData->lodDistanceMultiplier, renderData->sceneData->screenMeshLodThreshold,
                renderData->sceneData->viewCount, kNoElementOffset, baseSpecialization, !isReflectionProbe);
            RenderListWithDrawList(&renderListParams, colorFramebuffer);

            m_Device.DrawCommandEndLabel();
        }
    }

    {
        if (cePostOpaqueResolvedColor) {
            for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
                ResolveMultisample(rb->GetColorMsaa(v), rb->GetInternalTexture(v));
            }
        }

        if (cePostOpaqueResolvedDepth) {
            // resolve_effects->resolve_depth for each view (checkpoint 5).
        }

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Process Post Opaque Compositor Effects");
        ProcessCompositorEffects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_OPAQUE, renderData);
    }

    if (debugVoxelgis) {
        // The camera matrix gi.debug_voxel_gi draws each voxel GI instance with (the depth-corrected projection times
        // the inverse camera transform) is GI's (checkpoint 4), as are the instances.
        DrawListId drawList = m_Device.DrawListBegin(colorOnlyFramebuffer);
        m_Device.DrawCommandBeginLabel(kDebugVoxelGisLabel);
        // gi.debug_voxel_gi for each of the frame's voxel GI instances (checkpoint 4).
        static_cast<void>(drawList);
        m_Device.DrawCommandEndLabel();
        m_Device.DrawListEnd();
    }

    if (debugSdfgiProbes) {
        // _debug_sdfgi_probes draws the SDFGI data's probes with each view's camera matrix: it comes with GI
        // (checkpoint 4).
    }

    if (drawSky || drawSkyFogOnly) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Render Sky");

        m_Device.DrawCommandBeginLabel(kDrawSkyLabel);
        DrawListId drawList = m_Device.DrawListBegin(colorOnlyFramebuffer, DrawFlags::DefaultAll, {}, kSkyClearDepth,
                                                     kDefaultClearStencil, renderData->renderRegion.ToRect());

        // sky.draw_sky (checkpoint 4).
        static_cast<void>(drawList);

        m_Device.DrawListEnd();
        m_Device.DrawCommandEndLabel();
    }

    if (useMsaa) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Resolve MSAA");

        if (m_SceneState.usedScreenTexture || usingSeparateSpecular || cePreTransparentResolvedColor) {
            for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
                ResolveMultisample(rb->GetColorMsaa(v), rb->GetInternalTexture(v));
            }
            if (usingSeparateSpecular) {
                for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
                    ResolveMultisample(rbData->GetSpecularMsaa(v), rbData->GetSpecular(v));
                }
            }
        }

        if (m_SceneState.usedDepthTexture || m_SceneState.usedNormalTexture || usingSeparateSpecular ||
            ceNeedsNormalRoughness || cePreTransparentResolvedDepth) {
            // resolve_effects->resolve_depth for each view (checkpoint 5).
        }
    }

    {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Process Post Sky Compositor Effects");
        // Don't need to check for depth or color resolve here, we've already triggered it.
        ProcessCompositorEffects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_SKY, renderData);
    }

    if (usingSeparateSpecular) {
        if (usingSss) {
            RUNIC_RENDER_TIMESTAMP(m_Utilities, "Sub-Surface Scattering");
            m_Device.DrawCommandBeginLabel(kProcessSssLabel);
            // _process_sss runs the screen-space effects (checkpoint 5).
            m_Device.DrawCommandEndLabel();
        }

        {
            // just mix specular back
            RUNIC_RENDER_TIMESTAMP(m_Utilities, "Merge Specular");
            // copy_effects->merge_specular (checkpoint 5).
        }
    }

    if (usingSeparateSpecular && IsEnvironment(renderData->environment) &&
        (EnvironmentGetBackground(renderData->environment) == RSE::ENV_BG_CANVAS)) {
        // Canvas background mode does not clear the color buffer, but copies over it. If screen-space specular effects
        // are enabled and the background is blank, this results in ghosting due to the separate specular buffer copy.
        // Need to explicitly clear the specular buffer once we're done with it to fix it.
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Clear Separate Specular (Canvas Background Mode)");
        std::vector<ClearColor> blankClearColor;
        blankClearColor.push_back(kOpaqueBlack);
        m_Device.DrawListBegin(rbData->GetSpecularOnlyFb(), DrawFlags::ClearAll, blankClearColor);
        m_Device.DrawListEnd();
    }

    if (rbData && usingUpscaling) {
        // Make sure the upscaled texture is initialized, but not necessarily filled, before running screen copies
        // so it properly detect if a dedicated copy texture should be used.
        rb->EnsureUpscaled();
    }

    if (m_SceneState.usedScreenTexture || m_GlobalSurfaceData.screenTextureUsed) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Copy Screen Texture");

        RenderBuffersEnsureScreenTexture(renderData);

        if (m_SceneState.usedScreenTexture) {
            // Copy screen texture to backbuffer so we can read from it: _render_buffers_copy_screen_texture (the copy
            // effects, checkpoint 5).
        }
    }

    if (m_SceneState.usedDepthTexture || m_GlobalSurfaceData.depthTextureUsed) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Copy Depth Texture");

        RenderBuffersEnsureDepthTexture(renderData);

        if (m_SceneState.usedDepthTexture) {
            // Copy depth texture to backbuffer so we can read from it: _render_buffers_copy_depth_texture (the copy and
            // resolve effects, checkpoint 5).
        }
    }

    {
        if (usingSeparateSpecular) {
            // Our specular will be combined back in (and effects, subsurface scattering and/or ssr applied),
            // so if we've requested this, we need another copy.
            // Fairly unlikely scenario though.

            if (cePreTransparentResolvedColor) {
                for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
                    ResolveMultisample(rb->GetColorMsaa(v), rb->GetInternalTexture(v));
                }
            }

            if (cePreTransparentResolvedDepth) {
                // resolve_effects->resolve_depth for each view (checkpoint 5).
            }
        }

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Process Pre Transparent Compositor Effects");
        ProcessCompositorEffects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_PRE_TRANSPARENT, renderData);
    }

    RUNIC_RENDER_TIMESTAMP(m_Utilities, kTransparentPassLabel);

    m_Device.DrawCommandBeginLabel(kTransparentPassLabel);

    std::uint32_t transparentPassUniformBufferIndex =
        SetupEnvironment(renderData, isReflectionProbe, screenSize, Math::Vec2(screenSize), defaultBgColor, false);

    rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_ALPHA, renderData, isMultiview, radianceTexture, samplers,
                                             transparentPassUniformBufferIndex, true);

    {
        std::uint32_t transparentColorPassFlags = (colorPassFlags | std::uint32_t(COLOR_PASS_FLAG_TRANSPARENT)) &
                                                  ~std::uint32_t(COLOR_PASS_FLAG_SEPARATE_SPECULAR);
        // Motion vectors should not be overwritten by transparent objects.
        transparentColorPassFlags &= ~std::uint32_t(COLOR_PASS_FLAG_MOTION_VECTORS);

        FramebufferId alphaFramebuffer =
            rbData ? rbData->GetColorPassFb(transparentColorPassFlags) : colorOnlyFramebuffer;
        RenderListParameters renderListParams(
            m_RenderList[RENDER_LIST_ALPHA].elements.data(), m_RenderList[RENDER_LIST_ALPHA].elementInfo.data(),
            int(m_RenderList[RENDER_LIST_ALPHA].elements.size()), reverseCull, PASS_MODE_COLOR,
            transparentColorPassFlags, !rbData, renderData->directionalLightSoftShadows, rpUniformSet,
            GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, kNoMaterialUvOffset,
            renderData->sceneData->lodDistanceMultiplier, renderData->sceneData->screenMeshLodThreshold,
            renderData->sceneData->viewCount, kNoElementOffset, baseSpecialization, !isReflectionProbe);
        RenderListWithDrawList(&renderListParams, alphaFramebuffer, DrawFlags::DefaultAll, {}, kReversedZFar,
                               kDefaultClearStencil, renderData->renderRegion.ToRect());
    }

    m_Device.DrawCommandEndLabel();

    if (rbData && useMsaa) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "> Resolve MSAA (Post-Transparent)");
        m_Device.DrawCommandBeginLabel(kResolveMsaaPostTransparentLabel);

        bool compositorNeedsResolvedDepth = CompositorEffectsHasFlag(
            renderData, RSE::COMPOSITOR_EFFECT_FLAG_ACCESS_RESOLVED_DEPTH,
            RSE::CompositorEffectCallbackType::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
        bool usingDof = m_CameraAttributes.CameraAttributesUsesDof(renderData->cameraAttributes);
        bool resolveTransparentDepth = (usingTaa || usingUpscaling || usingDof || compositorNeedsResolvedDepth);
        bool resolveVelocityBuffer =
            (usingTaa || usingUpscaling || ceNeedsMotionVectors) && rb->HasVelocityBuffer(true);

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Resolve Color");
        for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
            ResolveMultisample(rb->GetColorMsaa(v), rb->GetInternalTexture(v));
        }
        if (resolveTransparentDepth) {
            RUNIC_RENDER_TIMESTAMP(m_Utilities, "Resolve Depth");
            // resolve_effects->resolve_depth for each view (checkpoint 5).
        }
        if (resolveVelocityBuffer) {
            RUNIC_RENDER_TIMESTAMP(m_Utilities, "Resolve Velocity Buffer");
            for (std::uint32_t v = 0; v < rb->GetViewCount(); v++) {
                ResolveMultisample(rb->GetVelocityBuffer(true, v), rb->GetVelocityBuffer(false, v));
            }
        }

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "< Resolve MSAA (Post-Transparent)");
        m_Device.DrawCommandEndLabel();
    }

    m_Device.DrawCommandBeginLabel(kCopyFramebufferForSsLabel);
    if (usingSsil || usingSsr) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Copy Final Framebuffer (SSIL/SSR)");
        // _copy_framebuffer_to_ss_effects (the screen-space effects, checkpoint 5).
    }
    m_Device.DrawCommandEndLabel();

    {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Process Post Transparent Compositor Effects");
        ProcessCompositorEffects(RSE::COMPOSITOR_EFFECT_CALLBACK_TYPE_POST_TRANSPARENT, renderData);
    }

    if (rbData && (usingUpscaling || usingTaa)) {
        if (scaleType == SCALE_FSR2) {
            // rb_data->ensure_fsr2 and the luminance's exposure come with the effects (checkpoint 5).
            m_Device.DrawCommandBeginLabel(kFsr2Label);
            RUNIC_RENDER_TIMESTAMP(m_Utilities, kFsr2Label);
            // fsr2_effect->upscale for each view, with the reprojection of the previous frame's camera (checkpoint 5).
            m_Device.DrawCommandEndLabel();
        } else if (scaleType == SCALE_MFX) {
            // MetalFX temporal is Metal's.
        } else if (usingTaa) {
            m_Device.DrawCommandBeginLabel(kTaaLabel);
            RUNIC_RENDER_TIMESTAMP(m_Utilities, kTaaLabel);
            // taa->process (checkpoint 5).
            m_Device.DrawCommandEndLabel();
        }
    }

    if (rbData) {
        // _debug_draw_cluster draws the cluster builder's debug view (checkpoint 3).

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Tonemap");

        RenderBuffersPostProcessAndTonemap(renderData);
    }

    if (rbData) {
        // _render_buffers_debug_draw draws RendererSceneRenderRD's debug views and the SSAO, SSIL and GI buffers with
        // the copy effects (checkpoint 5).

        if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_SDFGI && rb->HasCustomData(kRbScopeSdfgi)) {
            // The SDFGI data's debug_draw (checkpoint 4).
        }
    }
}

// RD::texture_resolve_multisample, which reports its own errors.
void RenderForwardClustered::ResolveMultisample(TextureId fromTexture, TextureId toTexture) {
    if (!m_Device.TextureResolveMultisample(fromTexture, toTexture)) {
        RUNIC_ERR_PRINT("a multisampled texture was not resolved");
    }
}

// _pre_opaque_render. The render shadows name the light storage's light instances (checkpoint 3), which tell the
// directional, omni and spot ones apart, give the contact shadows and render each with _render_shadow_pass; until then
// the directional lights' stand-in (SetDirectionalLightsStandIn) gives each shadowed light's shadow camera, its
// rectangle of the directional shadow atlas and its casters, from the scene cull, and the frame's directional shadows
// are its shadowed lights, in order.
void RenderForwardClustered::PreOpaqueRender(RenderDataRd *renderData, bool /*useSsao*/, bool /*useSsil*/,
                                             bool /*useSsr*/, bool /*useSscs*/, bool useGi,
                                             const TextureId * /*normalRoughnessSlices*/,
                                             const TextureId * /*voxelGiBufferSlices*/) {
    // Render shadows while GI is rendering, due to how barriers are handled, this should happen at the same time
    Impl &d = *m_Impl;

    std::shared_ptr<RenderSceneBuffersRd> rb = renderData->renderBuffers;
    std::shared_ptr<RenderBufferDataForwardClustered> rbData;
    if (rb && rb->HasCustomData(kRbScopeForwardClustered)) {
        // Our forward clustered custom data buffer will only be available when we're rendering our normal view.
        // This will not be available when rendering reflection probes.
        rbData =
            std::static_pointer_cast<RenderBufferDataForwardClustered>(rb->GetCustomData(kRbScopeForwardClustered));
    }

    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Setup Shadows");

    if (rb && useGi && rb->HasCustomData(kRbScopeSdfgi)) {
        // The SDFGI data's store_probes comes with GI (checkpoint 4), which makes the data.
    }

    Math::IVec2 viewportSize = Math::IVec2(kUnitViewportExtent);
    if (rb) {
        viewportSize = rb->GetInternalSize();
    }

    renderData->cubeShadows.clear();
    renderData->shadows.clear();
    renderData->directionalShadows.clear();
    renderData->contactShadows.clear();

    float lodDistanceMultiplier = LodMultiplier(renderData->sceneData->camProjection);
    std::vector<const DirectionalShadow *> standInShadows;
    {
        if (m_DirectionalLightsStandIn != nullptr) {
            for (const RenderLight &light : *m_DirectionalLightsStandIn) {
                if (light.shadow) {
                    renderData->directionalShadows.push_back(int(standInShadows.size()));
                    standInShadows.push_back(&*light.shadow);
                }
            }
        }
        // The contact shadows need ss_effects (checkpoint 5); the cube shadows are the omni lights' (checkpoint 3).

        if (renderData->directionalShadows.size()) {
            // open the pass for directional shadows (light_storage->update_directional_shadow_atlas and
            // direction_shadow_get_fb: the stand-in's atlas, made by Initialize)
            m_Device.DrawListBegin(d.directionalShadowFramebuffer, DrawFlags::ClearDepth, {}, kReversedZFar);
            m_Device.DrawListEnd();
        }
    }

    // Render GI

    bool renderShadows = renderData->directionalShadows.size() || renderData->shadows.size();
    bool renderGi = rb && useGi;

    if (renderShadows && renderGi) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Render GI + Render Directional/SpotLight Shadows (Parallel)");
    } else if (renderShadows) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Render Directional/SpotLight Shadows");
    } else if (renderGi) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Render GI");
    }

    // prepare shadow rendering
    if (renderShadows) {
        RenderShadowBegin();

        // render directional shadows: _render_shadow_pass for a directional light appends its shadow camera with the
        // light's range as zfar and its rectangle of the atlas, flipped, inside the pass opened above.
        for (std::size_t i = 0; i < renderData->directionalShadows.size(); i++) {
            const DirectionalShadow &shadow = *standInShadows[std::size_t(renderData->directionalShadows[i])];
            RenderShadowAppend(d.directionalShadowFramebuffer, shadow.casters, shadow.projection, shadow.transform,
                               kDirectionalLightRange, kNoShadowBias, kNoShadowBias, kReverseCullFace, false, false,
                               kUsePancakeShadows, lodDistanceMultiplier, renderData->sceneData->screenMeshLodThreshold,
                               shadow.atlasRect, true, false, false, i == renderData->directionalShadows.size() - 1,
                               renderData->renderInfo, viewportSize, renderData->sceneData->camTransform);
        }
        // render positional shadows: the light storage's (checkpoint 3).

        RenderShadowProcess();
    }

    if (renderGi) {
        // gi.process_gi comes with GI (checkpoint 4).
    }

    if (renderShadows) {
        RenderShadowEnd();
    }

    // With ss_effects (checkpoint 5): SSIL's and SSR's last frame buffers, the depth downsampled for SSAO and SSIL,
    // then _process_ssao, _process_ssil, _process_sscs and _process_ssr.

    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Pre Opaque Render");

    // current_cluster_builder->begin: the cluster builder (checkpoint 3).

    // using_shadows (a reflection probe's renders_shadows) and update_reflection_probe_buffer are the light storage's
    // (checkpoint 3).

    std::uint32_t directionalLightCount = 0;
    // light_storage->update_light_buffers (checkpoint 3): the stand-in's directional lights.
    if (m_DirectionalLightsStandIn != nullptr) {
        UpdateLights(*m_DirectionalLightsStandIn, renderData->sceneData->camTransform, directionalLightCount);
    }
    // texture_storage->update_decal_buffer: the decals (checkpoint 6).

    renderData->directionalLightCount = directionalLightCount;

    // current_cluster_builder->bake_cluster: the cluster builder (checkpoint 3).

    if (rbData) {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Update Volumetric Fog");
        // _update_volumetric_fog comes with the fog (checkpoint 4).
    }
}

void RenderForwardClustered::RenderParticleColliderHeightfieldInternal(
    FramebufferId framebuffer, const Math::Mat4 &camTransform, const Math::Mat4 &camProjection,
    const std::vector<RenderGeometryInstance *> &instances) {
    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Setup GPUParticlesCollisionHeightField3D");

    m_Device.DrawCommandBeginLabel(kRenderColliderHeightfieldLabel);

    RenderSceneDataRd sceneData;
    sceneData.flipY = true;
    sceneData.camProjection = camProjection;
    sceneData.camTransform = camTransform;
    sceneData.viewProjection[0] = camProjection;
    sceneData.zNear = kSecondaryPassZNear;
    sceneData.zFar = ZFar(camProjection);
    sceneData.dualParaboloidSide = kNoDualParaboloidSide;
    sceneData.opaquePrepassThreshold = kOpaquePassThreshold;
    sceneData.time = float(m_Time);
    sceneData.timeStep = float(m_TimeStep);
    sceneData.mainCamTransform = camTransform;
    sceneData.shadowPass = true; // Not a shadow pass, but should be treated like one.

    RenderDataRd renderData;
    renderData.sceneData = &sceneData;
    renderData.clusterSize = kSecondaryPassClusterSize;
    renderData.clusterMaxElements = kSecondaryPassClusterMaxElements;
    renderData.instances = &instances;

    UpdateRenderBaseUniformSet();

    Math::IVec2 screenSize = Math::IVec2(m_Device.FramebufferGetSize(framebuffer));
    std::uint32_t uniformBufferIndex =
        SetupEnvironment(&renderData, true, screenSize, Math::Vec2(screenSize), Color(), false, false, false);

    PassMode passMode = PASS_MODE_SHADOW;

    FillRenderList(RENDER_LIST_SECONDARY, &renderData, passMode);
    m_RenderList[RENDER_LIST_SECONDARY].SortByKey();
    FillInstanceData(RENDER_LIST_SECONDARY);

    UniformSetId rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_SECONDARY, nullptr, false, Core::Rid(),
                                                          m_Materials.SamplersRdGetDefault(), uniformBufferIndex);

    RUNIC_RENDER_TIMESTAMP(m_Utilities, kRenderColliderHeightfieldLabel);

    {
        // regular forward for now
        RenderListParameters renderListParams(m_RenderList[RENDER_LIST_SECONDARY].elements.data(),
                                              m_RenderList[RENDER_LIST_SECONDARY].elementInfo.data(),
                                              int(m_RenderList[RENDER_LIST_SECONDARY].elements.size()), false, passMode,
                                              kNoColorPassFlags, true, false, rpUniformSet);
        RenderListWithDrawList(&renderListParams, framebuffer, DrawFlags::ClearAll);
    }
    m_Device.DrawCommandEndLabel();
}

void RenderForwardClustered::RenderMaterialInternal(const Math::Mat4 &camTransform, const Math::Mat4 &camProjection,
                                                    bool /*camOrthogonal*/,
                                                    const std::vector<RenderGeometryInstance *> &instances,
                                                    FramebufferId framebuffer, const Math::Rect2i &region,
                                                    float exposureNormalization) {
    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Setup Rendering 3D Material");

    m_Device.DrawCommandBeginLabel(kRender3dMaterialLabel);

    RenderSceneDataRd sceneData;
    sceneData.camProjection = camProjection;
    sceneData.camTransform = camTransform;
    sceneData.viewProjection[0] = camProjection;
    sceneData.dualParaboloidSide = kNoDualParaboloidSide;
    sceneData.materialUv2Mode = false;
    sceneData.opaquePrepassThreshold = kOpaquePassThreshold;
    sceneData.emissiveExposureNormalization = exposureNormalization;
    sceneData.time = float(m_Time);
    sceneData.timeStep = float(m_TimeStep);
    sceneData.mainCamTransform = camTransform;

    RenderDataRd renderData;
    renderData.sceneData = &sceneData;
    renderData.clusterSize = kSecondaryPassClusterSize;
    renderData.clusterMaxElements = kSecondaryPassClusterMaxElements;
    renderData.instances = &instances;

    m_SceneShader.EnableAdvancedShaderGroup();

    UpdateRenderBaseUniformSet();

    Math::IVec2 screenSize = Math::IVec2(m_Device.FramebufferGetSize(framebuffer));
    Math::IVec2 viewportSize = region.size;
    if (Math::Vec2(viewportSize) == Math::Vec2(0.0f)) {
        viewportSize = screenSize;
    }
    std::uint32_t uniformBufferIndex =
        SetupEnvironment(&renderData, true, screenSize, Math::Vec2(viewportSize), Color());

    PassMode passMode = PASS_MODE_DEPTH_MATERIAL;
    FillRenderList(RENDER_LIST_SECONDARY, &renderData, passMode);
    m_RenderList[RENDER_LIST_SECONDARY].SortByKey();
    FillInstanceData(RENDER_LIST_SECONDARY);

    UniformSetId rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_SECONDARY, nullptr, false, Core::Rid(),
                                                          m_Materials.SamplersRdGetDefault(), uniformBufferIndex);

    RUNIC_RENDER_TIMESTAMP(m_Utilities, kRender3dMaterialLabel);

    {
        RenderListParameters renderListParams(m_RenderList[RENDER_LIST_SECONDARY].elements.data(),
                                              m_RenderList[RENDER_LIST_SECONDARY].elementInfo.data(),
                                              int(m_RenderList[RENDER_LIST_SECONDARY].elements.size()), true, passMode,
                                              kNoColorPassFlags, true, false, rpUniformSet);
        // regular forward for now
        const std::vector<ClearColor> clear(kMaterialPassAttachments, kTransparentBlack);

        DrawListId drawList = m_Device.DrawListBegin(framebuffer, DrawFlags::ClearAll, clear, kReversedZFar,
                                                     kDefaultClearStencil, region.ToRect());
        RenderListForPassMode(drawList, m_Device.FramebufferGetFormat(framebuffer), &renderListParams, 0,
                              std::uint32_t(renderListParams.elementCount));
        m_Device.DrawListEnd();
    }

    m_Device.DrawCommandEndLabel();
}

void RenderForwardClustered::RenderUv2(const std::vector<RenderGeometryInstance *> &instances,
                                       FramebufferId framebuffer, const Math::Rect2i &region) {
    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Setup Rendering UV2");

    m_Device.DrawCommandBeginLabel(kRenderUv2Label);

    RenderSceneDataRd sceneData;
    sceneData.dualParaboloidSide = kNoDualParaboloidSide;
    sceneData.materialUv2Mode = true;
    sceneData.opaquePrepassThreshold = kOpaquePassThreshold;
    sceneData.emissiveExposureNormalization = kResetEmissiveExposureNormalization;

    RenderDataRd renderData;
    renderData.sceneData = &sceneData;
    renderData.clusterSize = kSecondaryPassClusterSize;
    renderData.clusterMaxElements = kSecondaryPassClusterMaxElements;
    renderData.instances = &instances;

    m_SceneShader.EnableAdvancedShaderGroup();

    UpdateRenderBaseUniformSet();

    Math::IVec2 screenSize = Math::IVec2(m_Device.FramebufferGetSize(framebuffer));
    Math::IVec2 viewportSize = region.size;
    if (Math::Vec2(viewportSize) == Math::Vec2(0.0f)) {
        viewportSize = screenSize;
    }
    std::uint32_t uniformBufferIndex =
        SetupEnvironment(&renderData, true, screenSize, Math::Vec2(viewportSize), Color());

    PassMode passMode = PASS_MODE_DEPTH_MATERIAL;
    FillRenderList(RENDER_LIST_SECONDARY, &renderData, passMode);
    m_RenderList[RENDER_LIST_SECONDARY].SortByKey();
    FillInstanceData(RENDER_LIST_SECONDARY);

    UniformSetId rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_SECONDARY, nullptr, false, Core::Rid(),
                                                          m_Materials.SamplersRdGetDefault(), uniformBufferIndex);

    RUNIC_RENDER_TIMESTAMP(m_Utilities, kRender3dMaterialLabel);

    {
        RenderListParameters renderListParams(m_RenderList[RENDER_LIST_SECONDARY].elements.data(),
                                              m_RenderList[RENDER_LIST_SECONDARY].elementInfo.data(),
                                              int(m_RenderList[RENDER_LIST_SECONDARY].elements.size()), true, passMode,
                                              kNoColorPassFlags, true, false, rpUniformSet, true);
        // regular forward for now
        const std::vector<ClearColor> clear(kMaterialPassAttachments, kTransparentBlack);
        DrawListId drawList = m_Device.DrawListBegin(framebuffer, DrawFlags::ClearAll, clear, kReversedZFar,
                                                     kDefaultClearStencil, region.ToRect());

        constexpr int kUvOffsetCount = 9;
        static const Math::Vec2 kUvOffsets[kUvOffsetCount] = {
            Math::Vec2(-1, 1), Math::Vec2(1, 1),  Math::Vec2(1, -1), Math::Vec2(-1, -1), Math::Vec2(-1, 0),
            Math::Vec2(1, 0),  Math::Vec2(0, -1), Math::Vec2(0, 1),  Math::Vec2(0, 0),

        };

        for (int i = 0; i < kUvOffsetCount; i++) {
            Math::Vec2 ofs = kUvOffsets[i];
            ofs.x /= float(region.size.x);
            ofs.y /= float(region.size.y);
            renderListParams.uvOffset = ofs;
            RenderListForPassMode(drawList, m_Device.FramebufferGetFormat(framebuffer), &renderListParams, 0,
                                  std::uint32_t(renderListParams.elementCount)); // first wireframe, for pseudo
                                                                                 // conservative
        }
        renderListParams.uvOffset = kNoMaterialUvOffset;
        renderListParams.forceWireframe = false;
        RenderListForPassMode(drawList, m_Device.FramebufferGetFormat(framebuffer), &renderListParams, 0,
                              std::uint32_t(renderListParams.elementCount)); // second regular triangles

        m_Device.DrawListEnd();
    }

    m_Device.DrawCommandEndLabel();
}

void RenderForwardClustered::RenderSdfgi(const std::shared_ptr<RenderSceneBuffersRd> & /*renderBuffers*/,
                                         const Math::IVec3 &from, const Math::IVec3 &size, const Math::AABB &bounds,
                                         const std::vector<RenderGeometryInstance *> &instances,
                                         TextureId albedoTexture, TextureId emissionTexture,
                                         TextureId emissionAnisoTexture, TextureId geomFacingTexture,
                                         float exposureNormalization) {
    RUNIC_RENDER_TIMESTAMP(m_Utilities, "Render SDFGI");

    m_Device.DrawCommandBeginLabel(kRenderSdfgiVoxelLabel);

    RenderSceneDataRd sceneData;

    RenderDataRd renderData;
    renderData.sceneData = &sceneData;
    renderData.clusterSize = kSecondaryPassClusterSize;
    renderData.clusterMaxElements = kSecondaryPassClusterMaxElements;
    renderData.instances = &instances;

    UpdateRenderBaseUniformSet();

    // Indicate pipelines for SDFGI are required.
    m_GlobalPipelineDataRequired.bits.useSdfgi = true;

    PassMode passMode = PASS_MODE_SDF;
    FillRenderList(RENDER_LIST_SECONDARY, &renderData, passMode);
    m_RenderList[RENDER_LIST_SECONDARY].SortByKey();
    FillInstanceData(RENDER_LIST_SECONDARY);

    Math::Vec3 halfSize = bounds.size * kHalf;
    Math::Vec3 center = bounds.position + halfSize;

    // print_line("re-render " + p_from + " - " + p_size + " bounds " + p_bounds);
    for (int i = 0; i < kSdfAxes; i++) {
        m_SceneState.ubo.sdfOffset[i] = from[i];
        m_SceneState.ubo.sdfSize[i] = size[i];
    }

    for (int i = 0; i < kSdfAxes; i++) {
        Math::Vec3 axis(0.0f);
        axis[i] = kUnitAxis;
        Math::Vec3 up(0.0f);
        Math::Vec3 right(0.0f);
        int rightAxis = (i + 1) % kSdfAxes;
        int upAxis = (i + 2) % kSdfAxes;
        up[upAxis] = kUnitAxis;
        right[rightAxis] = kUnitAxis;

        Math::IVec2 fbSize;
        fbSize.x = size[rightAxis];
        fbSize.y = size[upAxis];

        // Transform3D's origin and basis columns (the camera transform is kept between the axes, as Godot's).
        sceneData.camTransform[3] = Math::Vec4(center + axis * halfSize, 1.0f);
        sceneData.camTransform[0] = Math::Vec4(right, 0.0f);
        sceneData.camTransform[1] = Math::Vec4(up, 0.0f);
        sceneData.camTransform[2] = Math::Vec4(axis, 0.0f);

        // print_line("pass: " + itos(i) + " xform " + scene_data.cam_transform);

        float hSize = halfSize[rightAxis];
        float vSize = halfSize[upAxis];
        float dSize = halfSize[i] * 2.0f;
        sceneData.camProjection = Orthogonal(-hSize, hSize, -vSize, vSize, kSecondaryPassZNear, dSize);
        // print_line("pass: " + itos(i) + " cam hsize: " + rtos(h_size) + " vsize: " + rtos(v_size) + " dsize " +
        // rtos(d_size));

        // Transform3D to_bounds: the bounds' origin, its basis scaled by their size.
        Math::Mat4 toBounds(1.0f);
        toBounds[3] = Math::Vec4(bounds.position, 1.0f);
        toBounds[0][0] = bounds.size.x;
        toBounds[1][1] = bounds.size.y;
        toBounds[2][2] = bounds.size.z;

        StoreTransform(AffineInverse(toBounds) * sceneData.camTransform, m_SceneState.ubo.sdfToBounds);

        sceneData.emissiveExposureNormalization = exposureNormalization;
        std::uint32_t uniformBufferIndex = SetupEnvironment(&renderData, true, fbSize, Math::Vec2(fbSize), Color());

        UniformSetId rpUniformSet =
            SetupSdfgiRenderPassUniformSet(albedoTexture, emissionTexture, emissionAnisoTexture, geomFacingTexture,
                                           m_Materials.SamplersRdGetDefault(), uniformBufferIndex);

        auto e = m_SdfgiFramebufferSizeCache.find(fbSize);
        if (e == m_SdfgiFramebufferSizeCache.end()) {
            FramebufferId fb = m_Device.FramebufferCreateEmpty(fbSize);
            e = m_SdfgiFramebufferSizeCache.emplace(fbSize, fb).first;
        }

        RenderListParameters renderListParams(m_RenderList[RENDER_LIST_SECONDARY].elements.data(),
                                              m_RenderList[RENDER_LIST_SECONDARY].elementInfo.data(),
                                              int(m_RenderList[RENDER_LIST_SECONDARY].elements.size()), true, passMode,
                                              kNoColorPassFlags, true, false, rpUniformSet, false);
        RenderListWithDrawList(&renderListParams, e->second);
    }

    m_Device.DrawCommandEndLabel();
}

UniformSetId RenderForwardClustered::SetupSdfgiRenderPassUniformSet(TextureId albedoTexture, TextureId emissionTexture,
                                                                    TextureId emissionAnisoTexture,
                                                                    TextureId geomFacingTexture,
                                                                    const MaterialStorage::Samplers &samplers,
                                                                    std::uint32_t uniformBufferIndex) {
    TextureStorage *textureStorage = &m_Textures;
    thread_local std::vector<Uniform> uniforms;
    uniforms.clear();

    {
        Uniform u;
        u.binding = kPassSceneData;
        u.uniformType = UniformType::UniformBuffer;
        u.AppendId(m_SceneState.uniformBuffers[uniformBufferIndex]);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassImplementation;
        u.uniformType = UniformType::UniformBuffer;
        u.AppendId(m_SceneState.implementationUniformBuffers[uniformBufferIndex]);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassInstances;
        u.uniformType = UniformType::StorageBufferDynamic;
        if (m_SceneState.instanceBuffer[RENDER_LIST_SECONDARY].GetSize(kInstanceBuffer) == 0U) {
            // Any buffer will do since it's not used, so just create one.
            // We can't use scene_shader.default_vec4_xform_buffer because it's not dynamic.
            m_SceneState.instanceBuffer[RENDER_LIST_SECONDARY].SetStorageSize(
                kInstanceBuffer, std::uint32_t(INSTANCE_DATA_BUFFER_MIN_SIZE * sizeof(SceneState::InstanceData)));
            m_SceneState.instanceBuffer[RENDER_LIST_SECONDARY].PrepareForUpload();
        }
        Core::Rid instanceBuffer = m_SceneState.instanceBuffer[RENDER_LIST_SECONDARY].Get(kInstanceBuffer);
        u.AppendId(BufferId(instanceBuffer));
        uniforms.push_back(u);
    }
    {
        // No radiance texture.
        TextureId radianceTexture = textureStorage->TextureRdGetDefault(
            IsUsingRadianceOctmapArray() ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                         : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        Uniform u;
        u.binding = kPassRadiance;
        u.uniformType = UniformType::Texture;
        u.AppendId(radianceTexture);
        uniforms.push_back(u);
    }

    {
        // No reflection atlas.
        TextureId refTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK);
        Uniform u;
        u.binding = kPassReflectionAtlas;
        u.uniformType = UniformType::Texture;
        u.AppendId(refTexture);
        uniforms.push_back(u);
    }

    {
        // No shadow atlas.
        Uniform u;
        u.binding = kPassShadowAtlas;
        u.uniformType = UniformType::Texture;
        TextureId texture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
        u.AppendId(texture);
        uniforms.push_back(u);
    }

    {
        // No directional shadow atlas.
        Uniform u;
        u.binding = kPassDirectionalShadowAtlas;
        u.uniformType = UniformType::Texture;
        TextureId texture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_DEPTH);
        u.AppendId(texture);
        uniforms.push_back(u);
    }

    {
        // No Lightmaps
        Uniform u;
        u.binding = kPassLightmapTextures;
        u.uniformType = UniformType::Texture;

        TextureId defaultTex = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
        for (std::uint32_t i = 0; i < m_SceneState.maxLightmaps * kTexturesPerLightmap; i++) {
            u.AppendId(defaultTex);
        }

        uniforms.push_back(u);
    }

    {
        // No VoxelGIs
        Uniform u;
        u.binding = kPassVoxelGiTextures;
        u.uniformType = UniformType::Texture;

        TextureId defaultTex = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
        for (std::uint32_t i = 0; i < MAX_VOXEL_GI_INSTANCESS; i++) {
            u.AppendId(defaultTex);
        }

        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassClusterBuffer;
        u.uniformType = UniformType::StorageBuffer;
        BufferId cb = m_SceneShader.defaultVec4XformBuffer;
        u.AppendId(cb);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassDecalSampler;
        u.uniformType = UniformType::Sampler;
        SamplerId sampler;
        switch (DecalsGetFilter()) {
        case RSE::DECAL_FILTER_NEAREST: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_LINEAR: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_NEAREST_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_LINEAR_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::DECAL_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        }

        u.AppendId(sampler);
        uniforms.push_back(u);
    }

    {
        Uniform u;
        u.binding = kPassProjectorSampler;
        u.uniformType = UniformType::Sampler;
        SamplerId sampler;
        switch (LightProjectorsGetFilter()) {
        case RSE::LIGHT_PROJECTOR_FILTER_NEAREST: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_LINEAR: {
            sampler =
                samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_NEAREST_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        case RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS_ANISOTROPIC: {
            sampler = samplers.GetSampler(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC,
                                          RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
        } break;
        }

        u.AppendId(sampler);
        uniforms.push_back(u);
    }

    samplers.AppendUniforms(uniforms, kPassSamplers);

    // actual sdfgi stuff

    {
        Uniform u;
        u.uniformType = UniformType::StorageImage;
        u.binding = kPassSdfgiAlbedo;
        u.AppendId(albedoTexture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.uniformType = UniformType::StorageImage;
        u.binding = kPassSdfgiEmission;
        u.AppendId(emissionTexture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.uniformType = UniformType::StorageImage;
        u.binding = kPassSdfgiEmissionAniso;
        u.AppendId(emissionAnisoTexture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.uniformType = UniformType::StorageImage;
        u.binding = kPassSdfgiGeomFacing;
        u.AppendId(geomFacingTexture);
        uniforms.push_back(u);
    }
    {
        Uniform u;
        u.binding = kPassMaterialFeedback;
        u.uniformType = UniformType::StorageBuffer;
        BufferId instanceBuffer = m_SceneShader.defaultMaterialFeedbackBuffer;
        u.AppendId(instanceBuffer);
        uniforms.push_back(u);
    }

    if (m_SceneShader.defaultShaderSdfgiRd.IsNull()) {
        // The variant for SDF from the default material should only be retrieved when SDFGI is required.
        RUNIC_ERR_FAIL_NULL_V(m_SceneShader.defaultMaterialShaderPtr, UniformSetId());
        m_SceneShader.EnableAdvancedShaderGroup();
        m_SceneShader.defaultShaderSdfgiRd = m_SceneShader.defaultMaterialShaderPtr->GetShaderVariant(
            SceneShaderForwardClustered::PIPELINE_VERSION_DEPTH_PASS_WITH_SDF, kNoColorPassFlags, true);
        RUNIC_ERR_FAIL_COND_V(m_SceneShader.defaultShaderSdfgiRd.IsNull(), UniformSetId());
    }

    return UniformSetId(m_Device.GetRenderingDevice().GetUniformSetCache()->GetCacheVec(
        m_SceneShader.defaultShaderSdfgiRd, RENDER_PASS_UNIFORM_SET, uniforms));
}

} // namespace Runic::Renderer::Detail
