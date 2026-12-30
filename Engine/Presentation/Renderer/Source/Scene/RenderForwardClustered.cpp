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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp, servers/rendering/renderer_rd/storage_rd/render_scene_data_rd.cpp, servers/rendering/renderer_rd/storage_rd/light_storage.cpp, servers/rendering/renderer_rd/effects/tone_mapper.cpp, servers/rendering/renderer_rd/renderer_scene_render_rd.cpp, servers/rendering/renderer_viewport.cpp; rewritten in Runic types.
#include "Scene/RenderForwardClustered.hpp"

#include "Device/ErrorChecks.hpp"
#include "Device/MultiUmaBuffer.hpp"
#include "Device/RenderingDevice.hpp"
#include "HalfFloat.hpp"
#include "RendererDfgShaders.hpp"
#include "RendererTonemapShaders.hpp"
#include "Scene/SceneMath.hpp"
#include "Storage/LightStorage.hpp"
#include "Storage/RenderDataRd.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/RenderSceneDataRd.hpp"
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
constexpr const char *kTonemapName = "tonemap";
constexpr const char *kClusterName = "cluster";
// SceneState::instance_buffer's names, one per render list (Godot's).
constexpr const char *kRenderListOpaqueName = "RENDER_LIST_OPAQUE";
constexpr const char *kRenderListMotionName = "RENDER_LIST_MOTION";
constexpr const char *kRenderListAlphaName = "RENDER_LIST_ALPHA";
constexpr const char *kRenderListSecondaryName = "RENDER_LIST_SECONDARY";

constexpr std::string_view kErrorArea = "forward renderer";

using SceneShader = SceneShaderForwardClustered;

// ---- the GPU structures (std140 and std430 layouts of scene_forward_clustered_inc.glsl) --------------

constexpr int kKernelSize = 128; // 32 vec4s
constexpr int kMaxViews = 2;     // MAX_VIEWS

// RenderSceneDataRD::UBO, which RenderSceneDataRd keeps private: the copy the update_ubo stand-in fills until part 4
// ports update_ubo there (D117).
struct SceneUbo {
    float projectionMatrix[kMatrixSize * kMatrixSize];
    float invProjectionMatrix[kMatrixSize * kMatrixSize];
    float invViewMatrix[kTransform3x4Floats];
    float viewMatrix[kTransform3x4Floats];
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
    float radianceInverseXform[kTransform3x4Floats];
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
static_assert(sizeof(SceneUboData) == RenderSceneDataRd::GetUniformBufferSizeBytes(),
              "the stand-in's block must fill RenderSceneDataRd's uniform buffer");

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

// ---- Godot's values ---------------------------------------------------------------------------------

constexpr std::uint32_t kSceneDataFlagUseAmbientLight = 1u << 0;
constexpr std::uint32_t kSceneDataFlagUseReflectionColor = 1u << 2; // new in 4.8; the flags after it moved up one
constexpr std::uint32_t kSceneDataFlagUseRoughnessLimiter = 1u << 4;
constexpr std::uint32_t kSceneDataFlagUseUv2Material = 1u << 6;
constexpr std::uint32_t kSceneDataFlagUsePancakeShadows = 1u << 7;
constexpr std::uint32_t kSceneDataFlagInShadowPass = 1u << 8;
constexpr std::uint32_t kNoSceneDataFlags = 0;
// update_ubo: an eye offset's w, the alpha multiplier of an opaque pass a motion pass follows, the ambient energy of
// the clear color (no environment), an emissive exposure normalization not set (render_material sets one), and the
// previous frame's projection, always flipped.
constexpr float kOffsetW = 0.0f;
constexpr float kMotionPassAlphaMultiplier = 0.0f;
constexpr float kClearColorAmbientEnergy = 1.0f;
constexpr float kUnsetExposureNormalization = 0.0f;
constexpr bool kMotionVectorsFlipY = true;
// _setup_environment: the luminance multiplier without render buffers, and no screen-space effects.
constexpr float kNoBuffersLuminanceMultiplier = 1.0f;
constexpr std::uint32_t kNoScreenSpaceEffects = 0;
constexpr std::uint32_t kNoMaterialFeedback = UINT32_MAX; // _fill_instance_data without texture streaming
constexpr std::uint32_t kNoContactShadow = 0xffffffffu;   // DirectionalLightData::sscs_index
// Light::allow_contact_shadows' default (the per-light setting comes with the light's port, REN-6).
constexpr bool kAllowContactShadows = true;
// The last cascade an orthogonal directional shadow sets (LightInstance's split limit: one split).
constexpr int kOrthogonalShadowLastSplit = 0;
constexpr float kMinBiasSoftShadowScale = 1.0f; // 4.8: the bias scales by MAX(soft_shadow_scale, 1)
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
// The filters themselves (decals_get_filter and light_projectors_get_filter), which pick the render pass set's
// samplers.
constexpr RSE::DecalFilter kDecalsFilter = RSE::DECAL_FILTER_LINEAR_MIPMAPS;
constexpr RSE::LightProjectorFilter kLightProjectorsFilter = RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS;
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
// _render_shadow_append: the opaque prepass threshold of a shadow pass, and the dual paraboloid's sides.
constexpr float kShadowPassThreshold = 0.1f;
constexpr float kDualParaboloidFront = 1.0f;
constexpr float kDualParaboloidBack = -1.0f;
constexpr float kNoAlphaMultiplier = 1.0f;
// RendererViewport's mesh_lod_threshold default, in pixels (_draw_3d divides it by the viewport's width).
constexpr float kViewportMeshLodThreshold = 1.0f;

constexpr float kOpaqueAlpha = 1.0f;     // the scene's color target is opaque
constexpr float kUnshadedAmbient = 1.0f; // the unshaded view mode's ambient light, color and energy
const Math::Vec3 kOverdrawBackground{0.0f};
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
// _render_scene: the depth prepass lights nothing; the emissive exposure normalization is reset before the passes
// (update_ubo then uses the camera attributes' or 1); a clear alpha of zero for effects that need it.
constexpr std::uint32_t kNoDirectionalLights = 0;
constexpr float kResetEmissiveExposureNormalization = -1.0f;
constexpr float kTransparentClearAlpha = 0.0f;
// rendering/scaling_3d/scale: the 3D resolution scale divides the LOD multiplier.
constexpr float kScaling3dScale = 1.0f;

// The project settings the pipeline requirements read: rendering/anti_aliasing/quality/msaa_3d and the 16-bit
// directional and positional shadow atlases.
constexpr int kProjectMsaa3d = RSE::VIEWPORT_MSAA_DISABLED;
constexpr bool kDirectionalShadow16Bits = true;
constexpr bool kPositionalShadowAtlas16Bits = true;
// The light storage's get_shadow_cubemaps_used and get_shadow_dual_paraboloid_used until it comes (checkpoint 3): no
// omni light has drawn a shadow.
constexpr bool kShadowCubemapsUsed = false;
constexpr bool kShadowDualParaboloidUsed = false;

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

// ---- the framebuffer formats of the pipelines compiled ahead ----------------------------------------------------

namespace {

// Godot's static functions reach the device through its singleton; here it is an argument. Their attachment and pass
// vectors are thread_local, as Godot's, to keep their storage between calls.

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

FramebufferFormatId GetReflectionProbeColorFramebufferFormatForPipeline(RenderDevice &device, bool storage) {
    AttachmentFormat attachment;
    thread_local std::vector<AttachmentFormat> attachments;
    attachments.clear();

    attachment.format = LightStorage::GetReflectionProbeColorFormat(kRenderBuffersPreferredColorFormat);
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

// RenderBufferDataForwardClustered for one render target: the internal HDR color, the depth, their
// framebuffers, and the tonemapper's source set.
// A render target's buffers: Godot's RenderSceneBuffersRD (the viewport's render_buffers) with the framebuffers and the
// tonemapper's set Phase A makes on its color and depth (Godot's RenderBufferDataForwardClustered and the tonemapper's
// uniform set cache, part 4), and the cluster buffer that stands for ClusterBuilderRD's (empty: Stage A has no
// positional lights, decals or probes; the cluster builder comes with checkpoint 3).
struct RenderForwardClustered::RenderBuffers {
    Extent size;
    std::shared_ptr<RenderSceneBuffersRd> sceneBuffers;
    TextureId color; // the scene buffers' internal texture
    TextureId depth; // the scene buffers' depth texture
    FramebufferId depthFramebuffer;
    FramebufferId colorFramebuffer;
    UniformSetId tonemapSource;
    BufferId cluster;
    // The set and the framebuffers go before the textures they were made on; the cluster buffer is sized for them.
    void FreeOnTextures(RenderDevice &device) {
        FreeRidIfValid(device, tonemapSource);
        FreeRidIfValid(device, colorFramebuffer);
        FreeRidIfValid(device, depthFramebuffer);
        FreeRidIfValid(device, cluster);
        tonemapSource = UniformSetId();
        colorFramebuffer = FramebufferId();
        depthFramebuffer = FramebufferId();
        cluster = BufferId();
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

    std::unordered_map<Core::Rid, RenderBuffers, Core::RidHash> buffers; // by the texture storage's render target
    std::array<float, kKernelSize> directionalPenumbraKernel{};
    std::array<float, kKernelSize> directionalSoftKernel{};
    std::array<float, kKernelSize> penumbraKernel{};
    std::array<float, kKernelSize> softKernel{};
};

RenderForwardClustered::SceneState::SceneState(RenderingDevice &device)
    : instanceBuffer{InstanceBuffer(device, kRenderListOpaqueName), InstanceBuffer(device, kRenderListMotionName),
                     InstanceBuffer(device, kRenderListAlphaName), InstanceBuffer(device, kRenderListSecondaryName)} {}

RenderForwardClustered::RenderForwardClustered(RenderDevice &device, TextureStorage &textures,
                                               MaterialStorage &materials, MeshStorage &meshes, Utilities &utilities,
                                               SceneShaderForwardClustered &sceneShader)
    : m_SceneState(device.GetRenderingDevice()), m_Device(device), m_Textures(textures), m_Materials(materials),
      m_Meshes(meshes), m_Utilities(utilities), m_SceneShader(sceneShader), m_Impl(std::make_unique<Impl>()) {}

RenderForwardClustered::~RenderForwardClustered() {
    Impl &d = *m_Impl;
    for (auto &[key, buffers] : d.buffers) {
        buffers.Free(m_Device);
    }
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

    // Godot's destructor: the scene state's buffers (the rest of it comes with the constructor, part 4).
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
}

/* Framebuffer */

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
    // RendererSceneRenderRD::update (its dirty skies) comes with it, part 4.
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
    m_Device.DrawListBindUniformSet(drawList, m_Impl->baseSet, SCENE_UNIFORM_SET);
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
            if (m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_LIGHTING) [[unlikely]] {
                materialUniformSet = m_SceneShader.defaultMaterialUniformSet;
                shader = m_SceneShader.defaultMaterialShaderPtr;
            } else if (m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW) [[unlikely]] {
                materialUniformSet = m_SceneShader.overdrawMaterialUniformSet;
                shader = m_SceneShader.overdrawMaterialShaderPtr;
            } else if (m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_PSSM_SPLITS) [[unlikely]] {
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

Core::Result<void> RenderForwardClustered::Initialize() {
    Impl &d = *m_Impl;
    const MaterialStorage::Samplers &samplers = m_Materials.SamplersRdGetDefault();

    VogelDisk(d.directionalPenumbraKernel.data(), kDirectionalPenumbraSamples);
    VogelDisk(d.directionalSoftKernel.data(), kDirectionalSoftSamples);
    VogelDisk(d.penumbraKernel.data(), kPenumbraSamples);
    VogelDisk(d.softKernel.data(), kSoftSamples);

    UpdateShaderQualitySettings();

    // The constructor's lightmaps: their limit (the lightmap and capture buffers come with the constructor, part 4).
    m_SceneState.maxLightmaps = MAX_LIGHTMAPS;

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
        // ClusterBuilderRD's cluster buffer for the target's size: empty until the cluster builder (checkpoint 3).
        const std::uint32_t clusterWidth = DivideRoundUp(size.width, kClusterSize);
        const std::uint32_t clusterHeight = DivideRoundUp(size.height, kClusterSize);
        const std::uint64_t clusterBytes = std::uint64_t(clusterWidth) * clusterHeight *
                                           (kMaxClusteredElements / kElementsPerWord + kElementsPerWord) *
                                           kClusterElementTypes * sizeof(std::uint32_t);
        const std::vector<std::uint8_t> zeros(clusterBytes);
        buffers.cluster = m_Device.StorageBufferCreate(std::uint32_t(clusterBytes), zeros);
        if (buffers.cluster) {
            m_Device.SetResourceName(buffers.cluster, kClusterName);
        }
        buffers.depthFramebuffer = m_Device.FramebufferCreate({buffers.depth});
        buffers.colorFramebuffer = m_Device.FramebufferCreate({buffers.color, buffers.depth});
        const Uniform source =
            SamplerTextureUniform(kFirstBinding,
                                  m_Materials.SamplersRdGetDefault().GetSampler(
                                      RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED),
                                  buffers.color);
        buffers.tonemapSource = m_Device.UniformSetCreate(SpanOfOne(source), d.tonemapShader, kTonemapSourceSet);
    }
    if (!buffers.cluster || !buffers.depthFramebuffer || !buffers.colorFramebuffer || !buffers.tonemapSource) {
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

// _setup_environment. The scene data's update_ubo is Phase A's stand-in (D117), filled here from the scene data: its
// environment block reads Phase A's EnvironmentSpec (none for a shadow pass) until the environment storage
// (checkpoint 4), and the camera attributes come with it; the reflection probe instance comes with the light storage
// (checkpoint 3). Godot's update_ubo comes whole to RenderSceneDataRd with part 4. Godot reads p_no_fog nowhere.
std::uint32_t RenderForwardClustered::SetupEnvironment(const RenderDataRd *renderData,
                                                       const EnvironmentSpec *environment, bool /*noFog*/,
                                                       const Math::IVec2 &screenSize, const Math::Vec2 &viewportSize,
                                                       const Color &defaultBgColor, bool opaqueRenderBuffers,
                                                       bool applyAlphaMultiplier, bool pancakeShadows) {
    const std::shared_ptr<RenderSceneBuffersRd> &rd = renderData->renderBuffers;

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

    // update_ubo reads it only with the camera attributes (checkpoint 4).
    [[maybe_unused]] float luminanceMultiplier = rd ? rd->GetLuminanceMultiplier() : kNoBuffersLuminanceMultiplier;

    // RenderSceneDataRD::update_ubo (the stand-in).
    {
        const Impl &d = *m_Impl;
        const RenderSceneDataRd &sceneData = *renderData->sceneData;

        SceneUboData uboData;
        std::memset(&uboData, 0, sizeof(SceneUboData));

        // just for easy access..
        SceneUbo &ubo = uboData.ubo;
        SceneUbo &prevUbo = uboData.prevUbo;

        // Projection::set_depth_correction, then add_jitter_offset.
        Math::Mat4 correction = DepthCorrection(sceneData.flipY);
        correction[3][0] += sceneData.taaJitter.x;
        correction[3][1] += sceneData.taaJitter.y;
        Math::Mat4 projection = correction * sceneData.camProjection;

        // store camera into ubo
        StoreCamera(projection, ubo.projectionMatrix);
        StoreCamera(Math::Inverse(projection), ubo.invProjectionMatrix);
        StoreTransformTransposed3x4(sceneData.camTransform, ubo.invViewMatrix);
        StoreTransformTransposed3x4(AffineInverse(sceneData.camTransform), ubo.viewMatrix);

        for (std::uint32_t v = 0; v < sceneData.viewCount; v++) {
            projection = correction * sceneData.viewProjection[v];
            StoreCamera(projection, ubo.projectionMatrixView[v]);
            StoreCamera(Math::Inverse(projection), ubo.invProjectionMatrixView[v]);

            ubo.eyeOffset[v][0] = sceneData.viewEyeOffset[v].x;
            ubo.eyeOffset[v][1] = sceneData.viewEyeOffset[v].y;
            ubo.eyeOffset[v][2] = sceneData.viewEyeOffset[v].z;
            ubo.eyeOffset[v][3] = kOffsetW;
        }

        StoreTransform(sceneData.mainCamTransform, ubo.mainCamInvViewMatrix);

        ubo.taaJitter[0] = sceneData.taaJitter.x;
        ubo.taaJitter[1] = sceneData.taaJitter.y;
        ubo.taaFrameCount = sceneData.taaFrameCount;

        ubo.zFar = sceneData.zFar;
        ubo.zNear = sceneData.zNear;

        ubo.flags = kNoSceneDataFlags;

        ubo.flags |= pancakeShadows ? kSceneDataFlagUsePancakeShadows : kNoSceneDataFlags;

        // MaterialStorage::store_soft_shadow_kernel with the scene renderer's kernels.
        std::memcpy(ubo.directionalPenumbraShadowKernel, d.directionalPenumbraKernel.data(),
                    sizeof(ubo.directionalPenumbraShadowKernel));
        std::memcpy(ubo.directionalSoftShadowKernel, d.directionalSoftKernel.data(),
                    sizeof(ubo.directionalSoftShadowKernel));
        std::memcpy(ubo.penumbraShadowKernel, d.penumbraKernel.data(), sizeof(ubo.penumbraShadowKernel));
        std::memcpy(ubo.softShadowKernel, d.softKernel.data(), sizeof(ubo.softShadowKernel));
        ubo.cameraVisibleLayers = sceneData.cameraVisibleLayers;
        ubo.passAlphaMultiplier =
            opaqueRenderBuffers && applyAlphaMultiplier ? kMotionPassAlphaMultiplier : kNoAlphaMultiplier;

        ubo.viewportSize[0] = viewportSize.x;
        ubo.viewportSize[1] = viewportSize.y;

        Math::Vec2 screenPixelSize = Math::Vec2(1.0f) / Math::Vec2(screenSize);
        ubo.screenPixelSize[0] = screenPixelSize.x;
        ubo.screenPixelSize[1] = screenPixelSize.y;

        ubo.shadowAtlasPixelSize[0] = sceneData.shadowAtlasPixelSize.x;
        ubo.shadowAtlasPixelSize[1] = sceneData.shadowAtlasPixelSize.y;

        ubo.directionalShadowPixelSize[0] = sceneData.directionalShadowPixelSize.x;
        ubo.directionalShadowPixelSize[1] = sceneData.directionalShadowPixelSize.y;

        ubo.radiancePixelSize = sceneData.radiancePixelSize;
        ubo.radianceBorderSize = sceneData.radianceBorderSize;

        ubo.reflectionAtlasBorderSize[0] = sceneData.reflectionAtlasBorderSize.x;
        ubo.reflectionAtlasBorderSize[1] = sceneData.reflectionAtlasBorderSize.y;

        ubo.time = sceneData.time;

        ubo.directionalLightCount = sceneData.directionalLightCount;
        ubo.dualParaboloidSide = sceneData.dualParaboloidSide;
        ubo.opaquePrepassThreshold = sceneData.opaquePrepassThreshold;
        ubo.flags |= sceneData.materialUv2Mode ? kSceneDataFlagUseUv2Material : kNoSceneDataFlags;
        ubo.flags |= sceneData.shadowPass ? kSceneDataFlagInShadowPass : kNoSceneDataFlags;

        if (m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_UNSHADED) {
            ubo.flags |= kSceneDataFlagUseAmbientLight;
            ubo.ambientLightColorEnergy[0] = kUnshadedAmbient;
            ubo.ambientLightColorEnergy[1] = kUnshadedAmbient;
            ubo.ambientLightColorEnergy[2] = kUnshadedAmbient;
            ubo.ambientLightColorEnergy[3] = kUnshadedAmbient;
        } else if (environment != nullptr) {
            // Phase A's environment: BG_COLOR, AMBIENT_SOURCE_COLOR and REFLECTION_SOURCE_BG, no sky and no fog (its
            // depth end follows z_far, as Godot's does for an environment without one).
            float bgEnergyMultiplier = kBackgroundEnergyMultiplier;

            ubo.ambientLightColorEnergy[3] = bgEnergyMultiplier;

            ubo.ambientColorSkyMix = kAmbientSkyContribution;

            // ambient
            {
                float energy = environment->ambientEnergy;
                Math::Vec3 color = SrgbToLinear(environment->ambientColor);
                ubo.ambientLightColorEnergy[0] = color.x * energy;
                ubo.ambientLightColorEnergy[1] = color.y * energy;
                ubo.ambientLightColorEnergy[2] = color.z * energy;
                ubo.flags |= kSceneDataFlagUseAmbientLight;
            }

            // specular
            {
                ubo.flags |= kSceneDataFlagUseReflectionColor;

                Math::Vec3 color = SrgbToLinear(environment->backgroundColor) * bgEnergyMultiplier;

                ubo.reflectionColor[0] = color.x;
                ubo.reflectionColor[1] = color.y;
                ubo.reflectionColor[2] = color.z;
            }

            ubo.fogDepthEnd = ubo.zFar;
        } else {
            // No reflection probe is interior: they come with checkpoint 3.
            ubo.flags |= kSceneDataFlagUseAmbientLight;
            Color clearColor = defaultBgColor;
            clearColor = clearColor.SrgbToLinear();
            ubo.ambientLightColorEnergy[0] = clearColor.r;
            ubo.ambientLightColorEnergy[1] = clearColor.g;
            ubo.ambientLightColorEnergy[2] = clearColor.b;
            ubo.ambientLightColorEnergy[3] = kClearColorAmbientEnergy;
        }

        if (sceneData.emissiveExposureNormalization > kUnsetExposureNormalization) {
            // This branch is triggered when using render_material().
            // Emissive is set outside the function.
            ubo.emissiveExposureNormalization = sceneData.emissiveExposureNormalization;
            // IBL isn't used don't set it.
        } else {
            ubo.emissiveExposureNormalization = kExposureNormalization;
            ubo.iblExposureNormalization = kExposureNormalization;
        }

        bool roughnessLimiterEnabled = opaqueRenderBuffers && kRoughnessLimiterEnabled;
        ubo.flags |= roughnessLimiterEnabled ? kSceneDataFlagUseRoughnessLimiter : kNoSceneDataFlags;
        ubo.roughnessLimiterAmount = kRoughnessLimiterAmount;
        ubo.roughnessLimiterLimit = kRoughnessLimiterLimit;

        if (sceneData.calculateMotionVectors) {
            // Q : Should we make a complete copy or should we define a separate UBO with just the components we need?
            std::memcpy(&prevUbo, &ubo, sizeof(SceneUbo));

            Math::Mat4 prevCorrection = DepthCorrection(kMotionVectorsFlipY);
            prevCorrection[3][0] += sceneData.prevTaaJitter.x;
            prevCorrection[3][1] += sceneData.prevTaaJitter.y;
            Math::Mat4 prevProjection = prevCorrection * sceneData.prevCamProjection;

            // store camera into ubo
            StoreCamera(prevProjection, prevUbo.projectionMatrix);
            StoreCamera(Math::Inverse(prevProjection), prevUbo.invProjectionMatrix);
            StoreTransformTransposed3x4(sceneData.prevCamTransform, prevUbo.invViewMatrix);
            StoreTransformTransposed3x4(AffineInverse(sceneData.prevCamTransform), prevUbo.viewMatrix);

            for (std::uint32_t v = 0; v < sceneData.viewCount; v++) {
                // Godot's: this frame's view projection, not prev_view_projection (P73).
                prevProjection = prevCorrection * sceneData.viewProjection[v];
                StoreCamera(prevProjection, prevUbo.projectionMatrixView[v]);
                StoreCamera(Math::Inverse(prevProjection), prevUbo.invProjectionMatrixView[v]);
            }
            prevUbo.taaJitter[0] = sceneData.prevTaaJitter.x;
            prevUbo.taaJitter[1] = sceneData.prevTaaJitter.y;
            prevUbo.time -= sceneData.timeStep;
        }

        if (!m_Device.BufferUpdate(m_SceneState.uniformBuffers[uniformBufferIndex], kBufferStart, sizeof(SceneUboData),
                                   &uboData)) {
            RUNIC_ERR_PRINT("the scene data's uniform buffer was not updated");
        }
    }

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

        // The volumetric fog's custom data (RB_SCOPE_FOG) comes with it (checkpoint 4).
    }

    // The environment's screen-space effects come with the environment storage (checkpoint 4): Phase A's
    // environment has none, as the unshaded mode and a frame without an environment.
    m_SceneState.ubo.ssEffectsFlags = kNoScreenSpaceEffects;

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
    if (renderData && renderData->renderBuffers) {
        rb = renderData->renderBuffers;
        // RenderBufferDataForwardClustered, the render buffers' custom data, comes with part 4.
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
            radiance = textureStorage->TextureRdGetDefault(kUseRadianceOctmapArray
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
        switch (kDecalsFilter) {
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
        switch (kLightProjectorsFilter) {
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
        // The back buffer is read only with the render buffers' custom data (part 4).
        Uniform u;
        u.binding = kPassColorBuffer;
        u.uniformType = UniformType::Texture;
        TextureId texture = textureStorage->TextureRdGetDefault(
            isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        // The normal-roughness buffer is the render buffers' custom data (part 4).
        Uniform u;
        u.binding = kPassNormalRoughness;
        u.uniformType = UniformType::Texture;
        TextureId texture =
            textureStorage->TextureRdGetDefault(isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_NORMAL
                                                            : TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    // SSAO (27), GI's ambient (28) and reflection (29), SSIL (34), SSR (35) and its mip levels (36): the effects'
    // textures come with checkpoint 4.
    for (const std::uint32_t binding : {kPassAo, kPassAmbient, kPassReflection}) {
        Uniform u;
        u.binding = binding;
        u.uniformType = UniformType::Texture;
        TextureId texture = textureStorage->TextureRdGetDefault(
            isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        // SDFGI's light probes (checkpoint 4).
        Uniform u;
        u.binding = kPassSdfgiLightprobe;
        u.uniformType = UniformType::Texture;
        u.AppendId(textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE));
        uniforms.push_back(u);
    }
    {
        // SDFGI's occlusion (checkpoint 4).
        Uniform u;
        u.binding = kPassSdfgiOcclusion;
        u.uniformType = UniformType::Texture;
        u.AppendId(textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE));
        uniforms.push_back(u);
    }
    {
        // RenderBuffersGI's voxel GI buffer (checkpoint 4): render_buffers_get_default_voxel_gi_buffer.
        Uniform u;
        u.binding = kPassVoxelGis;
        u.uniformType = UniformType::UniformBuffer;
        u.AppendId(m_Impl->voxelGiUbo);
        uniforms.push_back(u);
    }
    {
        // The volumetric fog's map (checkpoint 4).
        Uniform u;
        u.binding = kPassVolumetricFog;
        u.uniformType = UniformType::Texture;
        u.AppendId(textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE));
        uniforms.push_back(u);
    }
    for (const std::uint32_t binding : {kPassSsil, kPassSsr, kPassSsrMip}) {
        Uniform u;
        u.binding = binding;
        u.uniformType = UniformType::Texture;
        TextureId texture = textureStorage->TextureRdGetDefault(
            isMultiview ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        u.AppendId(texture);
        uniforms.push_back(u);
    }
    {
        // The screen-space contact shadows (checkpoint 4).
        Uniform u;
        u.binding = kPassSscs;
        u.uniformType = UniformType::Texture;
        u.AppendId(textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK));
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
                bool forceAlpha = m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW;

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
    // _update_render_base_uniform_set comes with part 4: Phase A's base set is made once by Initialize.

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
    sceneData.time = m_Time;
    sceneData.timeStep = m_TimeStep;
    sceneData.mainCamTransform = mainCamTransform;
    sceneData.shadowPass = true;

    RenderDataRd renderData;
    renderData.sceneData = &sceneData;
    renderData.clusterSize = kShadowClusterSize;
    renderData.clusterMaxElements = kShadowClusterMaxElements;
    renderData.instances = &instances;
    renderData.renderInfo = renderInfo;

    const Math::Vec2 framebufferSize = m_Device.FramebufferGetSize(framebuffer);
    Math::IVec2 screenSize = Math::IVec2(framebufferSize);
    Math::IVec2 shadowViewportSize = rect.size;
    if (Math::Vec2(shadowViewportSize) == Math::Vec2(0.0f)) {
        shadowViewportSize = screenSize;
    }
    std::uint32_t uniformBufferIndex = SetupEnvironment(
        &renderData, nullptr, true, screenSize, Math::Vec2(shadowViewportSize), Color(), false, false, usePancake);

    if (m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_DISABLE_LOD) {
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
            m_Device.GetRenderingDevice(), RSE::ViewportMSAA(msaa3dMode), kRenderBuffersCanBeStorage)));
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
    const DataFormat buffersColorFormat = kRenderBuffersPreferredColorFormat;
    const bool buffersCanBeStorage = kRenderBuffersCanBeStorage;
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
                    pipelineKey.framebufferFormatId =
                        GetReflectionProbeColorFramebufferFormatForPipeline(m_Device, octmapUseStorage);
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

// _render_buffers_can_be_storage is true for Forward+: RendererSceneRenderRD's constructor gives the copy effects no
// raster flag (it sets RASTER_EFFECT_OCTMAP only when the render buffers cannot be storage), so
// _mesh_compile_pipelines_for_surface's octmap_use_storage is true.
bool RenderForwardClustered::OctmapUseStorage() const { return kRenderBuffersCanBeStorage; }

/* Phase A's frame through Godot's lists (D129) */

// RendererSceneRenderRD::render_scene, then _render_scene and its _pre_opaque_render, for what Phase A draws: a camera
// over Phase A's render buffers, the directional lights, their shadows and the environment's colors. What Godot does
// for the storages and effects that come later (the light storage's positional lights, probes, decals and lightmaps,
// checkpoint 3; the environment storage, the sky, fog and GI, checkpoint 4; RenderBufferDataForwardClustered, MSAA,
// motion vectors and the compositor effects, part 4) is left out where it would run, with the checkpoint that brings
// it.
void RenderForwardClustered::Render(const CulledScene &data, Core::Rid renderTarget, RenderStats &stats) {
    Impl &d = *m_Impl;
    const Math::IVec2 targetSize = m_Textures.RenderTargetGetSize(renderTarget);
    const Extent screen{std::uint32_t(targetSize.x), std::uint32_t(targetSize.y)};
    RenderBuffers *buffers = BuffersFor(renderTarget, screen);
    if (buffers == nullptr) {
        return;
    }

    // setup scene data
    RenderSceneDataRd sceneData;
    {
        // Our first camera is used by default
        sceneData.camTransform = data.camTransform;
        sceneData.camProjection = data.camProjection;
        sceneData.camOrthogonal = IsOrthogonal(data.camProjection);
        sceneData.cameraVisibleLayers = kCameraVisibleLayers;
        sceneData.mainCamTransform = data.camTransform;
        sceneData.flipY = true; // !p_reflection_probe.is_valid()

        // A mono camera: its one view has no offset and the camera's projection.
        sceneData.viewCount = kSingleView;
        for (std::uint32_t v = 0; v < sceneData.viewCount; v++) {
            sceneData.viewEyeOffset[v] = Math::kZero3;
            sceneData.viewProjection[v] = data.camProjection;
        }

        // The viewport keeps the previous frame's camera data (part 5): this frame's until then.
        sceneData.prevCamTransform = data.camTransform;
        sceneData.prevCamProjection = data.camProjection;
        for (std::uint32_t v = 0; v < sceneData.viewCount; v++) {
            sceneData.prevViewProjection[v] = data.camProjection;
        }

        sceneData.zNear = ZNear(data.camProjection);
        sceneData.zFar = ZFar(data.camProjection);

        // this should be the same for all cameras..
        const float lodDistanceMultiplier = LodMultiplier(data.camProjection);

        // Also, take into account resolution scaling for the multiplier, since we have more leeway with quality
        // degradation visibility. Conversely, allow upwards scaling, too, for increased mesh detail at high res.
        sceneData.lodDistanceMultiplier = lodDistanceMultiplier * (1.0f / kScaling3dScale);

        if (m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_DISABLE_LOD) {
            sceneData.screenMeshLodThreshold = kLodDisabledThreshold;
        } else {
            // RendererViewport's mesh_lod_threshold over the viewport's width.
            sceneData.screenMeshLodThreshold = kViewportMeshLodThreshold / float(screen.width);
        }

        // The shadow atlas of the positional lights comes with the light storage (checkpoint 3).
        {
            const int directionalShadowSize = int(SceneCull::kDirectionalShadowSize);
            sceneData.directionalShadowPixelSize.x = 1.0f / float(directionalShadowSize);
            sceneData.directionalShadowPixelSize.y = 1.0f / float(directionalShadowSize);
        }

        // The sky's radiance sizes (checkpoint 4) and the reflection atlas's border (checkpoint 3) come with them.

        sceneData.time = m_Time;
        sceneData.timeStep = m_TimeStep;
    }

    // assign render data
    RenderingServerTypes::RenderInfo renderInfo;
    RenderDataRd renderData;
    {
        renderData.renderBuffers = buffers->sceneBuffers;
        renderData.sceneData = &sceneData;

        renderData.instances = &data.instances;
        // The lights reach the frame through Phase A's UpdateLights below; the probes, decals, lightmaps and fog
        // volumes come with their storages.

        renderData.renderInfo = &renderInfo;
    }

    // The render target's clear request color: Phase A's environment background stands for it (Godot's default clear
    // color is the environment's default background).
    const Color defaultBgColor(data.environment.backgroundColor.x, data.environment.backgroundColor.y,
                               data.environment.backgroundColor.z);

    // RenderForwardClustered::_render_scene.
    m_SceneState.usedUniformBufferCount = 0;

    const bool isReflectionProbe = renderData.reflectionProbe.IsValid();
    const bool isMultiview = renderData.renderBuffers->GetViewCount() > kSingleView;
    const Math::IVec2 screenSize = renderData.renderBuffers->GetInternalSize();

    // Phase A's render buffers have no RenderBufferDataForwardClustered (part 4): Godot's rb_data is null, so the
    // color and depth framebuffers are the ones Phase A made on the scene buffers' textures.
    const bool rbDataIsNull = true;
    const FramebufferId colorFramebuffer = buffers->colorFramebuffer;
    const FramebufferId depthFramebuffer = buffers->depthFramebuffer;
    const MaterialStorage::Samplers samplers = renderData.renderBuffers->GetSamplers();

    // The cluster builder (checkpoint 3): Phase A's cluster buffer, empty, with Godot's sizes.
    renderData.clusterBuffer = buffers->cluster;
    renderData.clusterSize = kClusterSize;
    renderData.clusterMaxElements = kMaxClusteredElements;

    // GI, motion vectors and the separate specular come with checkpoint 4 and part 4.
    const bool usingSdfgi = false;
    const bool usingVoxelgi = false;
    const bool usingMotionPass = false;
    const bool usingSeparateSpecular = false;
    const std::uint32_t colorPassFlags = kNoColorPassFlags;
    const Core::Rid radianceTexture;

    bool reverseCull =
        Math::Dot(Math::Cross(Math::Vec3(sceneData.camTransform[0]), Math::Vec3(sceneData.camTransform[1])),
                  Math::Vec3(sceneData.camTransform[2])) < 0.0f; // the basis's determinant

    renderData.sceneData->directionalLightCount = kNoDirectionalLights;
    renderData.sceneData->opaquePrepassThreshold = kDepthPrepassThreshold;

    renderData.sceneData->emissiveExposureNormalization = kResetEmissiveExposureNormalization;

    m_Device.DrawCommandBeginLabel(kRenderSetupLabel);

    // _setup_lightmaps and _setup_voxelgis come with the light storage and GI (checkpoints 3 and 4).
    std::uint32_t depthPrepassUniformBufferIndex = SetupEnvironment(
        &renderData, &data.environment, isReflectionProbe, screenSize, Math::Vec2(screenSize), defaultBgColor, false);

    // _update_render_base_uniform_set: Phase A's base set, made by Initialize, until part 4.

    FillRenderList(RENDER_LIST_OPAQUE, &renderData, PASS_MODE_COLOR, usingSdfgi, usingSdfgi || usingVoxelgi,
                   usingMotionPass);
    m_RenderList[RENDER_LIST_OPAQUE].SortByKey();
    m_RenderList[RENDER_LIST_MOTION].SortByKey();
    m_RenderList[RENDER_LIST_ALPHA].SortByReverseDepthAndPriority();

    int *visibleInfo = renderData.renderInfo ? renderData.renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE]
                                             : static_cast<int *>(nullptr);
    FillInstanceData(RENDER_LIST_OPAQUE, visibleInfo);
    FillInstanceData(RENDER_LIST_MOTION, visibleInfo);
    FillInstanceData(RENDER_LIST_ALPHA, visibleInfo);

    m_Device.DrawCommandEndLabel();

    // The depth passes with normal and roughness (and VoxelGI) write RenderBufferDataForwardClustered's textures
    // (part 4): Phase A's depth framebuffer has the depth only, so the depth pass mode stays PASS_MODE_DEPTH.
    const PassMode depthPassMode = PASS_MODE_DEPTH;

    // Subsurface scattering needs RenderBufferDataForwardClustered and the screen-space effects (part 4, checkpoint 4).
    const bool usingSss = false;

    if (usingSss || usingSeparateSpecular || m_SceneState.usedLightmap || m_SceneState.lightmapsUsed > 0 ||
        usingVoxelgi || m_GlobalSurfaceData.sssUsed) {
        m_SceneShader.EnableAdvancedShaderGroup(renderData.sceneData->viewCount > kSingleView);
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

    // The clear color: black in overdraw mode, else the environment's background color (Phase A's environment
    // draws ENV_BG_COLOR with a background energy of 1), in linear encoding.
    Color clearColor;
    if (m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW) {
        clearColor = Color(kOverdrawBackground.x, kOverdrawBackground.y, kOverdrawBackground.z, kOpaqueAlpha);
    } else {
        clearColor = defaultBgColor.SrgbToLinear();
        clearColor.r *= kBackgroundEnergyMultiplier;
        clearColor.g *= kBackgroundEnergyMultiplier;
        clearColor.b *= kBackgroundEnergyMultiplier;
    }
    // The sky, the canvas background and the kept background (load_color) come with checkpoint 4.
    const bool loadColor = false;

    SceneShaderForwardClustered::ShaderSpecialization baseSpecialization = m_SceneShader.defaultSpecialization;
    // environment_get_fog_mode: Phase A's environment has no fog (the environment storage comes with checkpoint 4).
    baseSpecialization.bits0.useDepthFog = false;

    // SSAO, SSR, the screen-space contact shadows and SSIL also force the depth prepass (checkpoint 4).
    const bool forceDepthPrePass = m_SceneState.usedOpaqueStencil;
    const bool depthPrePass = (forceDepthPrePass || m_SceneShader.depthPrepassEnabled) && depthFramebuffer.IsValid();
    if (depthPrePass) { // depth pre pass
        // _needs_post_prepass_render is false without GI (checkpoint 4).
        m_Device.DrawCommandBeginLabel(kDepthPrePassLabel);

        UniformSetId rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_OPAQUE, nullptr, isMultiview, Core::Rid(),
                                                              samplers, depthPrepassUniformBufferIndex);

        RenderListParameters renderListParams(
            m_RenderList[RENDER_LIST_OPAQUE].elements.data(), m_RenderList[RENDER_LIST_OPAQUE].elementInfo.data(),
            int(m_RenderList[RENDER_LIST_OPAQUE].elements.size()), reverseCull, depthPassMode, kNoColorPassFlags,
            rbDataIsNull, renderData.directionalLightSoftShadows, rpUniformSet,
            m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, kNoMaterialUvOffset,
            renderData.sceneData->lodDistanceMultiplier, renderData.sceneData->screenMeshLodThreshold,
            renderData.sceneData->viewCount, kNoElementOffset, baseSpecialization, !isReflectionProbe);
        RenderListWithDrawList(&renderListParams, depthFramebuffer, DrawFlags::ClearAll, {}, kReversedZFar,
                               kDefaultClearStencil, renderData.renderRegion.ToRect());

        m_Device.DrawCommandEndLabel();
    }

    // _pre_opaque_render: the directional shadows. The light storage's light instances (checkpoint 3) give Godot each
    // shadow's light, pass and instances; Phase A's cull gives each shadowed light's shadow camera, its rectangle of
    // the directional shadow atlas and its casters. The positional shadows and GI come with checkpoints 3 and 4.
    {
        Math::IVec2 viewportSize = Math::IVec2(kUnitViewportExtent);
        if (renderData.renderBuffers) {
            viewportSize = renderData.renderBuffers->GetInternalSize();
        }

        std::vector<const DirectionalShadow *> directionalShadows;
        for (const RenderLight &light : data.lights) {
            if (light.shadow) {
                directionalShadows.push_back(&*light.shadow);
            }
        }

        float lodDistanceMultiplier = LodMultiplier(renderData.sceneData->camProjection);
        if (!directionalShadows.empty()) {
            // open the pass for directional shadows (update_directional_shadow_atlas: Phase A's atlas, made by
            // Initialize)
            m_Device.DrawListBegin(d.directionalShadowFramebuffer, DrawFlags::ClearDepth, {}, kReversedZFar);
            m_Device.DrawListEnd();
        }

        bool renderShadows = !directionalShadows.empty();

        // prepare shadow rendering
        if (renderShadows) {
            RenderShadowBegin();

            // render directional shadows: _render_shadow_pass for a directional light appends its shadow camera
            // with the light's range as zfar, its rectangle of the atlas, flipped, inside the pass opened above.
            for (std::size_t i = 0; i < directionalShadows.size(); i++) {
                const DirectionalShadow &shadow = *directionalShadows[i];
                RenderShadowAppend(d.directionalShadowFramebuffer, shadow.casters, shadow.projection, shadow.transform,
                                   kDirectionalLightRange, kNoShadowBias, kNoShadowBias, kReverseCullFace, false, false,
                                   kUsePancakeShadows, lodDistanceMultiplier,
                                   renderData.sceneData->screenMeshLodThreshold, shadow.atlasRect, true, false, false,
                                   i == directionalShadows.size() - 1, renderData.renderInfo, viewportSize,
                                   renderData.sceneData->camTransform);
                stats.shadowCasters += std::uint32_t(shadow.casters.size());
            }

            RenderShadowProcess();
        }

        if (renderShadows) {
            RenderShadowEnd();
        }
    }

    // LightStorage::update_light_buffers (the end of _pre_opaque_render): Phase A's directional lights.
    if (!UpdateLights(data)) {
        return;
    }
    renderData.directionalLightCount = std::uint32_t(data.lights.size());

    m_Device.DrawCommandBeginLabel(kOpaquePassLabel);

    renderData.sceneData->directionalLightCount = renderData.directionalLightCount;
    renderData.sceneData->opaquePrepassThreshold = kOpaquePassThreshold;

    // Shadow pass can change the base uniform set samplers (_update_render_base_uniform_set: part 4).

    std::uint32_t opaquePassUniformBufferIndex =
        SetupEnvironment(&renderData, &data.environment, isReflectionProbe, screenSize, Math::Vec2(screenSize),
                         defaultBgColor, true, usingMotionPass);

    UniformSetId rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_OPAQUE, &renderData, isMultiview, radianceTexture,
                                                          samplers, opaquePassUniformBufferIndex, true);

    {
        // The motion list stays empty without motion vectors (part 4).
        {
            std::vector<ClearColor> c;
            if (!loadColor) {
                if (usingSeparateSpecular || !rbDataIsNull) {
                    // Effects that rely on separate specular, like subsurface scattering, must clear the alpha to zero.
                    clearColor.a = kTransparentClearAlpha;
                }
                c.push_back(ClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a));
            }

            std::uint32_t opaqueColorPassFlags =
                usingMotionPass ? (colorPassFlags & ~std::uint32_t(COLOR_PASS_FLAG_MOTION_VECTORS)) : colorPassFlags;
            FramebufferId opaqueFramebuffer = colorFramebuffer;
            RenderListParameters renderListParams(
                m_RenderList[RENDER_LIST_OPAQUE].elements.data(), m_RenderList[RENDER_LIST_OPAQUE].elementInfo.data(),
                int(m_RenderList[RENDER_LIST_OPAQUE].elements.size()), reverseCull, PASS_MODE_COLOR,
                opaqueColorPassFlags, rbDataIsNull, renderData.directionalLightSoftShadows, rpUniformSet,
                m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, kNoMaterialUvOffset,
                renderData.sceneData->lodDistanceMultiplier, renderData.sceneData->screenMeshLodThreshold,
                renderData.sceneData->viewCount, kNoElementOffset, baseSpecialization, !isReflectionProbe);
            RenderListWithDrawList(&renderListParams, opaqueFramebuffer,
                                   (loadColor ? DrawFlags::DefaultAll : DrawFlags::ClearColorAll) |
                                       (depthPrePass ? DrawFlags::DefaultAll : DrawFlags::ClearDepth),
                                   c, kReversedZFar, kDefaultClearStencil, renderData.renderRegion.ToRect());
        }

        m_Device.DrawCommandEndLabel();
    }

    // The sky, the opaque compositor effects, subsurface scattering and the screen-space reflections come with
    // checkpoint 4 and part 4.

    m_Device.DrawCommandBeginLabel(kTransparentPassLabel);

    std::uint32_t transparentPassUniformBufferIndex = SetupEnvironment(
        &renderData, &data.environment, isReflectionProbe, screenSize, Math::Vec2(screenSize), defaultBgColor, false);

    rpUniformSet = SetupRenderPassUniformSet(RENDER_LIST_ALPHA, &renderData, isMultiview, radianceTexture, samplers,
                                             transparentPassUniformBufferIndex, true);

    {
        std::uint32_t transparentColorPassFlags = (colorPassFlags | std::uint32_t(COLOR_PASS_FLAG_TRANSPARENT)) &
                                                  ~std::uint32_t(COLOR_PASS_FLAG_SEPARATE_SPECULAR);
        // Motion vectors should not be overwritten by transparent objects.
        transparentColorPassFlags &= ~std::uint32_t(COLOR_PASS_FLAG_MOTION_VECTORS);

        FramebufferId alphaFramebuffer = colorFramebuffer;
        RenderListParameters renderListParams(
            m_RenderList[RENDER_LIST_ALPHA].elements.data(), m_RenderList[RENDER_LIST_ALPHA].elementInfo.data(),
            int(m_RenderList[RENDER_LIST_ALPHA].elements.size()), reverseCull, PASS_MODE_COLOR,
            transparentColorPassFlags, rbDataIsNull, renderData.directionalLightSoftShadows, rpUniformSet,
            m_DebugDraw == RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME, kNoMaterialUvOffset,
            renderData.sceneData->lodDistanceMultiplier, renderData.sceneData->screenMeshLodThreshold,
            renderData.sceneData->viewCount, kNoElementOffset, baseSpecialization, !isReflectionProbe);
        RenderListWithDrawList(&renderListParams, alphaFramebuffer, DrawFlags::DefaultAll, {}, kReversedZFar,
                               kDefaultClearStencil, renderData.renderRegion.ToRect());
    }

    m_Device.DrawCommandEndLabel();

    // The render info Godot counted, as Phase A's stats.
    const int *visible = renderInfo.info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE];
    stats.visible.objects += std::uint32_t(visible[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME]);
    stats.visible.primitives += std::uint32_t(visible[RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME]);
    stats.visible.drawCalls += std::uint32_t(visible[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME]);
    const int *shadow = renderInfo.info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW];
    stats.shadow.objects += std::uint32_t(shadow[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME]);
    stats.shadow.primitives += std::uint32_t(shadow[RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME]);
    stats.shadow.drawCalls += std::uint32_t(shadow[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME]);

    // The tonemapper into the render target (Phase A's, until part 4 ports the tonemap effect).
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
    const DrawListId drawList = m_Device.DrawListBegin(targetFramebuffer);
    m_Device.DrawListBindRenderPipeline(drawList, tonemapPipeline);
    m_Device.DrawListBindUniformSet(drawList, buffers->tonemapSource, kTonemapSourceSet);
    for (std::uint32_t set = kTonemapExposureSet; set < kTonemapSetCount; set++) {
        m_Device.DrawListBindUniformSet(drawList, d.tonemapSets[set], set);
    }
    m_Device.DrawListSetPushConstant(drawList, &push, sizeof(push));
    m_Device.DrawListDraw(drawList, kNoIndices, kSingleInstance, kTonemapVertexCount);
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
