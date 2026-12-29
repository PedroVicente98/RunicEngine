/**************************************************************************/
/*  scene_shader_forward_clustered.cpp                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/scene_shader_forward_clustered.cpp; rewritten in Runic types.
#include "Scene/SceneShaderForwardClustered.hpp"

#include "Assert.hpp"
#include "Device/ErrorChecks.hpp"
#include "Log.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Shaders/SceneShaderSources.hpp"
#include "Shaders/ShaderStrings.hpp"

#include <format>
#include <iterator>
#include <numbers>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "scene shader";

using SL = ShaderLanguage;
using SceneShader = SceneShaderForwardClustered;

struct NamedText {
    const char *name;
    const char *text;
};

// init's identifier actions: Godot's tables, kept as data (one row per built-in, usage or render mode the compiler
// maps, in Godot's order), the named-values rule's data-table case.
constexpr NamedText kRenames[] = {
    {"MODEL_MATRIX", "read_model_matrix"},
    {"MODEL_NORMAL_MATRIX", "model_normal_matrix"},
    {"VIEW_MATRIX", "read_view_matrix"},
    {"INV_VIEW_MATRIX", "inv_view_matrix"},
    {"PROJECTION_MATRIX", "projection_matrix"},
    {"INV_PROJECTION_MATRIX", "inv_projection_matrix"},
    {"MODELVIEW_MATRIX", "modelview"},
    {"MODELVIEW_NORMAL_MATRIX", "modelview_normal"},
    {"MAIN_CAM_INV_VIEW_MATRIX", "scene_data.main_cam_inv_view_matrix"},

    {"VERTEX", "vertex"},
    {"NORMAL", "normal_highp"},
    {"TANGENT", "tangent"},
    {"BINORMAL", "binormal"},
    {"POSITION", "position"},
    {"UV", "uv_interp"},
    {"STREAMING_LOD", "streaming_lod"},
    {"UV2", "uv2_interp"},
    {"COLOR", "color_interp"},
    {"POINT_SIZE", "point_size"},
    {"INSTANCE_ID", "INSTANCE_INDEX"},
    {"VERTEX_ID", "VERTEX_INDEX"},
    {"Z_CLIP_SCALE", "z_clip_scale"},

    {"ALPHA_SCISSOR_THRESHOLD", "alpha_scissor_threshold"},
    {"ALPHA_HASH_SCALE", "alpha_hash_scale"},
    {"ALPHA_ANTIALIASING_EDGE", "alpha_antialiasing_edge"},
    {"ALPHA_TEXTURE_COORDINATE", "alpha_texture_coordinate"},

    // builtins

    {"TIME", "global_time"},
    {"EXPOSURE", "(1.0 / scene_data_block.data.emissive_exposure_normalization)"},
    // PI, TAU and E are kNumberRenames.
    {"OUTPUT_IS_SRGB", "SHADER_IS_SRGB"},
    {"CLIP_SPACE_FAR", "SHADER_SPACE_FAR"},
    {"IN_SHADOW_PASS", "bool(scene_data_block.data.flags & SCENE_DATA_FLAGS_IN_SHADOW_PASS)"},
    {"VIEWPORT_SIZE", "read_viewport_size"},

    {"FRAGCOORD", "gl_FragCoord"},
    {"FRONT_FACING", "gl_FrontFacing"},
    {"NORMAL_MAP", "normal_map"},
    {"NORMAL_MAP_DEPTH", "normal_map_depth"},
    {"BENT_NORMAL_MAP", "bent_normal_map"},
    {"ALBEDO", "albedo_highp"},
    {"ALPHA", "alpha_highp"},
    {"PREMUL_ALPHA_FACTOR", "premul_alpha"},
    {"METALLIC", "metallic_highp"},
    {"SPECULAR", "specular"},
    {"ROUGHNESS", "roughness_highp"},
    {"RIM", "rim"},
    {"RIM_TINT", "rim_tint"},
    {"CLEARCOAT", "clearcoat"},
    {"CLEARCOAT_ROUGHNESS", "clearcoat_roughness"},
    {"ANISOTROPY", "anisotropy"},
    {"ANISOTROPY_FLOW", "anisotropy_flow"},
    {"SSS_STRENGTH", "sss_strength"},
    {"SSS_TRANSMITTANCE_COLOR", "transmittance_color"},
    {"SSS_TRANSMITTANCE_DEPTH", "transmittance_depth"},
    {"SSS_TRANSMITTANCE_BOOST", "transmittance_boost"},
    {"BACKLIGHT", "backlight"},
    {"AO", "ao"},
    {"AO_LIGHT_AFFECT", "ao_light_affect"},
    {"EMISSION", "emission"},
    {"POINT_COORD", "point_coord"},
    {"INSTANCE_CUSTOM", "instance_custom"},
    {"SCREEN_UV", "screen_uv"},
    {"DEPTH", "gl_FragDepth"},
    {"FOG", "fog"},
    {"RADIANCE", "custom_radiance"},
    {"IRRADIANCE", "custom_irradiance"},
    {"BONE_INDICES", "bone_attrib"},
    {"BONE_WEIGHTS", "weight_attrib"},
    {"CUSTOM0", "custom0_attrib"},
    {"CUSTOM1", "custom1_attrib"},
    {"CUSTOM2", "custom2_attrib"},
    {"CUSTOM3", "custom3_attrib"},
    {"LIGHT_VERTEX", "light_vertex"},

    {"NODE_POSITION_WORLD", "read_model_matrix[3].xyz"},
    {"CAMERA_POSITION_WORLD", "inv_view_matrix[3].xyz"},
    {"CAMERA_DIRECTION_WORLD", "inv_view_matrix[2].xyz"},
    {"CAMERA_VISIBLE_LAYERS", "scene_data.camera_visible_layers"},
    {"NODE_POSITION_VIEW", "(read_view_matrix * read_model_matrix)[3].xyz"},

    {"IS_MULTIVIEW", "OUTPUT_IS_MULTIVIEW"},
    {"VIEW_INDEX", "ViewIndex"},
    {"VIEW_MONO_LEFT", "0"},
    {"VIEW_RIGHT", "1"},
    {"EYE_OFFSET", "eye_offset"},

    // for light
    {"VIEW", "view_highp"},
    {"SPECULAR_AMOUNT", "specular_amount_highp"},
    {"LIGHT_COLOR", "light_color_highp"},
    {"LIGHT_IS_DIRECTIONAL", "is_directional"},
    {"LIGHT_IS_AREA", "is_area"},
    {"LIGHT_AREA_DIFFUSE_MULTIPLIER", "area_diffuse"},
    {"LIGHT_AREA_SPECULAR_MULTIPLIER", "area_specular"},
    {"LIGHT", "light_highp"},
    {"ATTENUATION", "attenuation_highp"},
    {"DIFFUSE_LIGHT", "diffuse_light_highp"},
    {"SPECULAR_LIGHT", "specular_light_highp"},
};

struct NamedNumber {
    const char *name;
    double value;
};

// Godot's PI, TAU and E renames: the constants as String::num writes them (Math::PI, Math::TAU, Math::E).
constexpr NamedNumber kNumberRenames[] = {
    {"PI", std::numbers::pi},
    {"TAU", std::numbers::pi * 2},
    {"E", std::numbers::e},
};

constexpr NamedText kUsageDefines[] = {
    {"NORMAL", "#define NORMAL_USED\n"},
    {"TANGENT", "#define TANGENT_USED\n"},
    {"BINORMAL", "@TANGENT"},
    {"RIM", "#define LIGHT_RIM_USED\n"},
    {"RIM_TINT", "@RIM"},
    {"CLEARCOAT", "#define LIGHT_CLEARCOAT_USED\n"},
    {"CLEARCOAT_ROUGHNESS", "@CLEARCOAT"},
    {"ANISOTROPY", "#define LIGHT_ANISOTROPY_USED\n"},
    {"ANISOTROPY_FLOW", "@ANISOTROPY"},
    {"AO", "#define AO_USED\n"},
    {"AO_LIGHT_AFFECT", "#define AO_USED\n"},
    {"UV", "#define UV_USED\n"},
    {"UV2", "#define UV2_USED\n"},
    {"BONE_INDICES", "#define BONES_USED\n"},
    {"BONE_WEIGHTS", "#define WEIGHTS_USED\n"},
    {"CUSTOM0", "#define CUSTOM0_USED\n"},
    {"CUSTOM1", "#define CUSTOM1_USED\n"},
    {"CUSTOM2", "#define CUSTOM2_USED\n"},
    {"CUSTOM3", "#define CUSTOM3_USED\n"},
    {"NORMAL_MAP", "#define NORMAL_MAP_USED\n"},
    {"NORMAL_MAP_DEPTH", "@NORMAL_MAP"},
    {"BENT_NORMAL_MAP", "#define BENT_NORMAL_MAP_USED\n"},
    {"COLOR", "#define COLOR_USED\n"},
    {"INSTANCE_CUSTOM", "#define ENABLE_INSTANCE_CUSTOM\n"},
    {"POSITION", "#define OVERRIDE_POSITION\n"},
    {"LIGHT_VERTEX", "#define LIGHT_VERTEX_USED\n"},
    {"Z_CLIP_SCALE", "#define Z_CLIP_SCALE_USED\n"},
    {"LIGHT_AREA_DIFFUSE_MULTIPLIER", "#define AREA_LIGHT_CODE_USED\n"},
    {"LIGHT_AREA_SPECULAR_MULTIPLIER", "@LIGHT_AREA_DIFFUSE_MULTIPLIER"},
    {"LIGHT_IS_AREA", "@LIGHT_AREA_DIFFUSE_MULTIPLIER"},

    {"ALPHA_SCISSOR_THRESHOLD", "#define ALPHA_SCISSOR_USED\n"},
    {"ALPHA_HASH_SCALE", "#define ALPHA_HASH_USED\n"},
    {"ALPHA_ANTIALIASING_EDGE", "#define ALPHA_ANTIALIASING_EDGE_USED\n"},
    {"ALPHA_TEXTURE_COORDINATE", "@ALPHA_ANTIALIASING_EDGE"},
    {"PREMUL_ALPHA_FACTOR", "#define PREMUL_ALPHA_USED\n"},

    {"SSS_STRENGTH", "#define ENABLE_SSS\n"},
    {"SSS_TRANSMITTANCE_DEPTH", "#define ENABLE_TRANSMITTANCE\n"},
    {"BACKLIGHT", "#define LIGHT_BACKLIGHT_USED\n"},
    {"SCREEN_UV", "#define SCREEN_UV_USED\n"},

    {"FOG", "#define CUSTOM_FOG_USED\n"},
    {"RADIANCE", "#define CUSTOM_RADIANCE_USED\n"},
    {"IRRADIANCE", "#define CUSTOM_IRRADIANCE_USED\n"},

    {"MODEL_MATRIX", "#define MODEL_MATRIX_USED\n"},

    {"POINT_SIZE", "#define POINT_SIZE_USED\n"},
    {"POINT_COORD", "#define POINT_COORD_USED\n"},

    {"DISCARD", "#define DISCARD_USED\n"},
    {"DEPTH", "#define DEPTH_USED\n"},

    {"STREAMING_LOD", "#define STREAMING_LOD_USED\n"},
};

// The render mode defines up to the stencil modes' (Godot's order).
constexpr NamedText kRenderModeDefines[] = {
    {"skip_vertex_transform", "#define SKIP_TRANSFORM_USED\n"},
    {"world_vertex_coords", "#define VERTEX_WORLD_COORDS_USED\n"},
    {"ensure_correct_normals", "#define ENSURE_CORRECT_NORMALS\n"},
    {"cull_front", "#define DO_SIDE_CHECK\n"},
    {"cull_disabled", "#define DO_SIDE_CHECK\n"},
    {"particle_trails", "#define USE_PARTICLE_TRAILS\n"},
    {"depth_prepass_alpha", "#define USE_OPAQUE_PREPASS\n"},

    {"depth_draw_never", "#define DEPTH_DRAW_NEVER_USED\n"},
    {"depth_draw_always", "#define DEPTH_DRAW_ALWAYS_USED\n"},
    {"depth_test_disabled", "#define DEPTH_TEST_DISABLED_USED\n"},
};

constexpr NamedText kStencilModeDefines[] = {
    {"write", "#define STENCIL_WRITE_USED\n"},
    {"write_depth_fail", "#define STENCIL_WRITE_USED\n"},
};

// Added unless rendering/shading/overrides/force_lambert_over_burley is on.
constexpr NamedText kDiffuseBurleyDefine = {"diffuse_burley", "#define DIFFUSE_BURLEY\n"};

// The render mode defines from the diffuse modes to shadow_to_opacity and unshaded.
constexpr NamedText kShadingRenderModeDefines[] = {
    {"diffuse_lambert_wrap", "#define DIFFUSE_LAMBERT_WRAP\n"},
    {"diffuse_toon", "#define DIFFUSE_TOON\n"},

    {"sss_mode_skin", "#define SSS_MODE_SKIN\n"},

    {"specular_schlick_ggx", "#define SPECULAR_SCHLICK_GGX\n"},

    {"specular_toon", "#define SPECULAR_TOON\n"},
    {"specular_disabled", "#define SPECULAR_DISABLED\n"},
    {"shadows_disabled", "#define SHADOWS_DISABLED\n"},
    {"ambient_light_disabled", "#define AMBIENT_LIGHT_DISABLED\n"},
    {"shadow_to_opacity", "#define USE_SHADOW_TO_OPACITY\n"},
    {"unshaded", "#define MODE_UNSHADED\n"},
};

// Added unless rendering/shading/overrides/force_vertex_shading is on (then RenderForwardClustered's defines have it).
constexpr NamedText kVertexLightingDefine = {"vertex_lighting", "#define USE_VERTEX_LIGHTING\n"};

constexpr NamedText kDebugRenderModeDefines[] = {
    {"debug_shadow_splits", "#define DEBUG_DRAW_PSSM_SPLITS\n"},
    {"fog_disabled", "#define FOG_DISABLED\n"},

    {"specular_occlusion_disabled", "#define SPECULAR_OCCLUSION_DISABLED\n"},
};

constexpr std::string_view kTemplatePath = "forward_clustered/scene_forward_clustered.glsl";
constexpr int kBaseTextureBindingIndex = 1;
constexpr std::uint32_t kBaseVaryingIndex = 15;
constexpr const char *kBaseUniformString = "material.";
constexpr const char *kGlobalBufferArrayVariable = "global_shader_uniforms.data";
constexpr const char *kInstanceUniformIndexVariable = "instances.data[instance_index_interp].instance_uniforms_ofs";

// The variants: each depth variant twice (without, then with the ubershader), then the 32 color variants, one per
// combination of the color pass flags (Godot's group by the features each holds). A group is compiled from the start
// when one of its variants says so.
constexpr std::uint32_t kUbershaderIterations = 2;
constexpr const char *kNoDefine = "";
constexpr const char *kUbershaderDefine = "\n#define UBERSHADER\n";
constexpr bool kEnabledByDefault = true;
constexpr bool kNotEnabledByDefault = false;

struct DepthVariant {
    SceneShader::ShaderGroup group;
    const char *defines;
    bool defaultEnabled;
};

constexpr DepthVariant kDepthVariants[] = {
    {SceneShader::SHADER_GROUP_BASE, "\n#define MODE_RENDER_DEPTH\n", kEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS
    {SceneShader::SHADER_GROUP_BASE, "\n#define MODE_RENDER_DEPTH\n#define MODE_DUAL_PARABOLOID\n",
     kEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_DP
    {SceneShader::SHADER_GROUP_BASE, "\n#define MODE_RENDER_DEPTH\n#define MODE_RENDER_NORMAL_ROUGHNESS\n",
     kEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS
    {SceneShader::SHADER_GROUP_ADVANCED,
     "\n#define MODE_RENDER_DEPTH\n#define MODE_RENDER_NORMAL_ROUGHNESS\n#define MODE_RENDER_VOXEL_GI\n",
     kNotEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI
    {SceneShader::SHADER_GROUP_MULTIVIEW, "\n#define USE_MULTIVIEW\n#define MODE_RENDER_DEPTH\n",
     kNotEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_MULTIVIEW
    {SceneShader::SHADER_GROUP_MULTIVIEW,
     "\n#define USE_MULTIVIEW\n#define MODE_RENDER_DEPTH\n#define MODE_RENDER_NORMAL_ROUGHNESS\n",
     kNotEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW
    {SceneShader::SHADER_GROUP_ADVANCED_MULTIVIEW,
     "\n#define USE_MULTIVIEW\n#define MODE_RENDER_DEPTH\n#define MODE_RENDER_NORMAL_ROUGHNESS\n#define "
     "MODE_RENDER_VOXEL_GI\n",
     kNotEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW
    {SceneShader::SHADER_GROUP_ADVANCED, "\n#define MODE_RENDER_DEPTH\n#define MODE_RENDER_MATERIAL\n",
     kNotEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_WITH_MATERIAL
    {SceneShader::SHADER_GROUP_ADVANCED, "\n#define MODE_RENDER_DEPTH\n#define MODE_RENDER_SDF\n",
     kNotEnabledByDefault}, // SHADER_VERSION_DEPTH_PASS_WITH_SDF
};
static_assert(std::size(kDepthVariants) == SceneShader::ShaderVersion::SHADER_VERSION_COLOR_PASS,
              "a depth variant per ShaderVersion before the color pass");

constexpr const char *kColorPassFlagDefines[] = {
    kUbershaderDefine,                    // SHADER_COLOR_PASS_FLAG_UBERSHADER
    "\n#define MODE_SEPARATE_SPECULAR\n", // SHADER_COLOR_PASS_FLAG_SEPARATE_SPECULAR
    "\n#define USE_LIGHTMAP\n",           // SHADER_COLOR_PASS_FLAG_LIGHTMAP
    "\n#define USE_MULTIVIEW\n",          // SHADER_COLOR_PASS_FLAG_MULTIVIEW
    "\n#define MOTION_VECTORS\n",         // SHADER_COLOR_PASS_FLAG_MOTION_VECTORS
};

// Set 1's binding 2, the instances (scene_forward_clustered_inc.glsl's InstanceDataBuffer): a dynamic storage buffer.
constexpr std::uint32_t kInstanceDataBinding = 2;

// set_code: a render mode that turns on an int flag (depth_test_disabled, depth_test_inverted), and no stencil_mode
// reference (the stencil is off).
constexpr int kSet = 1;
constexpr int kNoStencilReference = -1;
// The materials' versions are not embedded shaders (Godot's version_create(false)).
constexpr bool kNotEmbedded = false;

// _get_shader_version: the depth variants without the ubershader start at 0, and a color variant with no flags.
constexpr std::uint32_t kNoUbershaderBase = 0;
constexpr int kNoShaderFlags = 0;
// get_vertex_input_mask: 0 is a mask not asked for yet (a variant reads at least one input).
constexpr std::uint64_t kInputMaskNotCached = 0;
// get_cull_mode_from_cull_variant's columns: RenderingServer's CullMode values.
constexpr std::size_t kServerCullModeCount = RSE::CULL_MODE_BACK + 1;

// _create_pipeline: the color pass's attachments (color and diffuse, separate specular, motion vectors), the depth
// passes' normal and roughness (and voxel GI) attachments, the material pass's five, the stencil masks and the
// specialization constants' ids (scene_forward_clustered.glsl).
constexpr std::uint32_t kColorPassAttachments = 3;
constexpr std::uint32_t kNormalRoughnessAttachments = 1;
constexpr std::uint32_t kNormalRoughnessVoxelGiAttachments = 2;
constexpr std::uint32_t kMaterialPassAttachments = 5;
constexpr std::uint32_t kStencilMask = 255;
constexpr std::uint32_t kNoStencilBits = 0;
constexpr std::uint32_t kPacked0ConstantId = 0;
constexpr std::uint32_t kPacked1ConstantId = 1;
constexpr std::uint32_t kEmulatePointSizeConstantId = 2;

// update_parameters reads the uniform set's layout from the version's first variant.
constexpr int kFirstVariant = 0;
constexpr bool kUseLinearColor = true;
constexpr bool kIs3dMaterial = true;

// init's default color pass shader: no color pass flags, no ubershader.
constexpr std::uint32_t kNoColorPassFlags = 0;
constexpr bool kNotUbershader = false;

constexpr std::uint32_t kDefaultBufferBytes = 256; // default_vec4_xform_buffer, default_material_feedback_buffer
constexpr std::uint32_t kTransformsBinding = 0;

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kDefaultTransformsName = "default transforms";
constexpr const char *kDefaultMaterialFeedbackName = "default material feedback";
constexpr const char *kShadowSamplerName = "shadow sampler";

// The paths the shaders' diagnostics name (Runic: Godot gives these shaders none).
constexpr std::string_view kDefaultShaderPath = "engine:default_material.gdshader";
constexpr std::string_view kOverdrawShaderPath = "engine:overdraw_material.gdshader";
constexpr std::string_view kDebugShadowSplitsShaderPath = "engine:debug_shadow_splits_material.gdshader";

constexpr std::string_view kDefaultShaderCode = R"(
// Default 3D material shader (Forward+).

shader_type spatial;

void vertex() {
	ROUGHNESS = 0.8;
}

void fragment() {
	ALBEDO = vec3(0.6);
	ROUGHNESS = 0.8;
	METALLIC = 0.2;
}
)";

constexpr std::string_view kOverdrawShaderCode = R"(
// 3D editor Overdraw debug draw mode shader (Forward+).

shader_type spatial;

render_mode blend_add, unshaded, fog_disabled;

void fragment() {
	ALBEDO = vec3(0.4, 0.8, 0.8);
	ALPHA = 0.1;
}
)";

constexpr std::string_view kDebugShadowSplitsShaderCode = R"(
// 3D debug shadow splits mode shader (Forward+).

shader_type spatial;

render_mode debug_shadow_splits, fog_disabled;

void fragment() {
	ALBEDO = vec3(1.0, 1.0, 1.0);
}
)";

std::string DiagnosticText(const ShaderDiagnostic &diagnostic) {
    return std::format("{}:{}: {}", diagnostic.file, diagnostic.line, diagnostic.message);
}

} // namespace

// ---- ShaderData ------------------------------------------------------------------------------------

void SceneShaderForwardClustered::ShaderData::SetCode(const std::string &inCode) {
    // compile

    code = inCode;
    uboSize = 0;
    uniforms.clear();
    ClearVertexInputMaskCache();
    diagnostic = ShaderDiagnostic{};

    if (code.empty()) {
        return; // just invalid, but no error
    }

    ShaderCompiler::GeneratedCode genCode;

    blendMode = BLEND_MODE_MIX;
    depthTestDisabledi = 0;
    depthTestInvertedi = 0;
    alphaAntialiasingMode = ALPHA_ANTIALIASING_OFF;
    int cullModei = RSE::CULL_MODE_BACK;

    usesPointSize = false;
    usesAlpha = false;
    usesAlphaClip = false;
    usesAlphaAntialiasing = false;
    usesBlendAlpha = false;
    usesDepthPrepassAlpha = false;
    usesDiscard = false;
    usesRoughness = false;
    usesNormal = false;
    usesTangent = false;
    writesTangent = false;
    usesNormalMap = false;
    usesBentNormalMap = false;
    wireframe = false;

    unshaded = false;
    usesVertex = false;
    usesPosition = false;
    usesSss = false;
    usesTransmittance = false;
    usesTime = false;
    writesModelviewOrProjection = false;
    usesWorldCoordinates = false;
    usesParticleTrails = false;
    usesZClipScale = false;

    int depthDrawi = DEPTH_DRAW_OPAQUE;

    int stencilReadi = 0;
    int stencilWritei = 0;
    int stencilWriteDepthFaili = 0;
    int stencilComparei = STENCIL_COMPARE_ALWAYS;
    int stencilReferencei = kNoStencilReference;

    ShaderCompiler::IdentifierActions actions;
    actions.entryPointStages["vertex"] = ShaderCompiler::STAGE_VERTEX;
    actions.entryPointStages["fragment"] = ShaderCompiler::STAGE_FRAGMENT;
    actions.entryPointStages["light"] = ShaderCompiler::STAGE_FRAGMENT;

    actions.renderModeValues = {
        {"blend_add", {&blendMode, BLEND_MODE_ADD}},
        {"blend_mix", {&blendMode, BLEND_MODE_MIX}},
        {"blend_sub", {&blendMode, BLEND_MODE_SUB}},
        {"blend_mul", {&blendMode, BLEND_MODE_MUL}},
        {"blend_premul_alpha", {&blendMode, BLEND_MODE_PREMULTIPLIED_ALPHA}},

        {"alpha_to_coverage", {&alphaAntialiasingMode, ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE}},
        {"alpha_to_coverage_and_one", {&alphaAntialiasingMode, ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE_AND_TO_ONE}},

        {"depth_draw_never", {&depthDrawi, DEPTH_DRAW_DISABLED}},
        {"depth_draw_opaque", {&depthDrawi, DEPTH_DRAW_OPAQUE}},
        {"depth_draw_always", {&depthDrawi, DEPTH_DRAW_ALWAYS}},

        {"depth_test_disabled", {&depthTestDisabledi, kSet}},
        {"depth_test_inverted", {&depthTestInvertedi, kSet}},

        {"cull_disabled", {&cullModei, RSE::CULL_MODE_DISABLED}},
        {"cull_front", {&cullModei, RSE::CULL_MODE_FRONT}},
        {"cull_back", {&cullModei, RSE::CULL_MODE_BACK}},
    };

    actions.renderModeFlags = {
        {"unshaded", &unshaded},
        {"wireframe", &wireframe},
        {"particle_trails", &usesParticleTrails},
        {"world_vertex_coords", &usesWorldCoordinates},
        {"depth_prepass_alpha", &usesDepthPrepassAlpha},
    };

    actions.usageFlagPointers = {
        {"ALPHA", &usesAlpha},
        {"ALPHA_SCISSOR_THRESHOLD", &usesAlphaClip},
        {"ALPHA_HASH_SCALE", &usesAlphaClip},
        {"ALPHA_ANTIALIASING_EDGE", &usesAlphaAntialiasing},
        {"ALPHA_TEXTURE_COORDINATE", &usesAlphaAntialiasing},

        {"SSS_STRENGTH", &usesSss},
        {"SSS_TRANSMITTANCE_DEPTH", &usesTransmittance},

        {"DISCARD", &usesDiscard},
        {"TIME", &usesTime},
        {"ROUGHNESS", &usesRoughness},
        {"NORMAL", &usesNormal},
        {"NORMAL_MAP", &usesNormalMap},
        {"BENT_NORMAL_MAP", &usesBentNormalMap},

        {"POINT_SIZE", &usesPointSize},
        {"POINT_COORD", &usesPointSize},

        {"TANGENT", &usesTangent},
        {"BINORMAL", &usesTangent},
        {"ANISOTROPY", &usesTangent},
        {"ANISOTROPY_FLOW", &usesTangent},
    };

    actions.writeFlagPointers = {
        {"MODELVIEW_MATRIX", &writesModelviewOrProjection},
        {"PROJECTION_MATRIX", &writesModelviewOrProjection},
        {"VERTEX", &usesVertex},
        {"POSITION", &usesPosition},
        {"TANGENT", &writesTangent},
        {"BINORMAL", &writesTangent},
        {"Z_CLIP_SCALE", &usesZClipScale},
    };

    actions.stencilModeValues = {
        {"read", {&stencilReadi, STENCIL_FLAG_READ}},
        {"write", {&stencilWritei, STENCIL_FLAG_WRITE}},
        {"write_depth_fail", {&stencilWriteDepthFaili, STENCIL_FLAG_WRITE_DEPTH_FAIL}},

        {"compare_less", {&stencilComparei, STENCIL_COMPARE_LESS}},
        {"compare_equal", {&stencilComparei, STENCIL_COMPARE_EQUAL}},
        {"compare_less_or_equal", {&stencilComparei, STENCIL_COMPARE_LESS_OR_EQUAL}},
        {"compare_greater", {&stencilComparei, STENCIL_COMPARE_GREATER}},
        {"compare_not_equal", {&stencilComparei, STENCIL_COMPARE_NOT_EQUAL}},
        {"compare_greater_or_equal", {&stencilComparei, STENCIL_COMPARE_GREATER_OR_EQUAL}},
        {"compare_always", {&stencilComparei, STENCIL_COMPARE_ALWAYS}},
    };

    actions.stencilReference = &stencilReferencei;

    actions.uniforms = &uniforms;

    ShaderStatus err = ShaderStatus::Ok;
    {
        std::lock_guard lock(sceneShader.m_SingletonMutex);
        err = sceneShader.compiler.Compile(SHADER_SPATIAL, code, &actions, path, genCode);
        diagnostic = sceneShader.compiler.GetDiagnostic();
    }

    if (err != ShaderStatus::Ok) {
        if (version.IsValid()) {
            sceneShader.shader->VersionFree(version);
            version = Core::Rid();
        }
        RUNIC_ERR_FAIL_MSG("Shader compilation failed.");
    }

    if (version.IsNull()) {
        version = sceneShader.shader->VersionCreate(kNotEmbedded);
    }

    depthDraw = DepthDraw(depthDrawi);
    if (depthTestDisabledi) {
        depthTest = DEPTH_TEST_DISABLED;
    } else if (depthTestInvertedi) {
        depthTest = DEPTH_TEST_ENABLED_INVERTED;
    } else {
        depthTest = DEPTH_TEST_ENABLED;
    }
    cullMode = RSE::CullMode(cullModei);
    usesScreenTextureMipmaps = genCode.usesScreenTextureMipmaps;
    usesScreenTexture = genCode.usesScreenTexture;
    usesDepthTexture = genCode.usesDepthTexture;
    usesNormalTexture = genCode.usesNormalRoughnessTexture;
    usesVertexTime = genCode.usesVertexTime;
    usesFragmentTime = genCode.usesFragmentTime;
    usesNormal |= usesNormalMap;
    usesNormal |= usesBentNormalMap;
    usesTangent |= usesNormalMap;
    usesTangent |= usesBentNormalMap;

    stencilEnabled = stencilReferencei != kNoStencilReference;
    stencilFlags = static_cast<std::uint32_t>(stencilReadi | stencilWritei | stencilWriteDepthFaili);
    stencilCompare = StencilCompare(stencilComparei);
    stencilReference = static_cast<std::uint32_t>(stencilReferencei);

#if 0
    RUNIC_LOG_INFO("RUNIC: scene shader: **compiling shader:");
    RUNIC_LOG_INFO("RUNIC: scene shader: **defines:\n");
    for (int i = 0; i < int(genCode.defines.size()); i++) {
        RUNIC_LOG_INFO("RUNIC: scene shader: {}", genCode.defines[i]);
    }

    for (const auto &[stage, stageCode] : genCode.code) {
        RUNIC_LOG_INFO("RUNIC: scene shader: \n**code {}:\n{}", stage, stageCode);
    }

    RUNIC_LOG_INFO("RUNIC: scene shader: \n**uniforms:\n{}", genCode.uniforms);
    RUNIC_LOG_INFO("RUNIC: scene shader: \n**vertex_globals:\n{}", genCode.stageGlobals[ShaderCompiler::STAGE_VERTEX]);
    RUNIC_LOG_INFO("RUNIC: scene shader: \n**fragment_globals:\n{}",
                   genCode.stageGlobals[ShaderCompiler::STAGE_FRAGMENT]);
#endif
    sceneShader.shader->VersionSetCode(version, genCode.code, genCode.uniforms,
                                       genCode.stageGlobals[ShaderCompiler::STAGE_VERTEX],
                                       genCode.stageGlobals[ShaderCompiler::STAGE_FRAGMENT], genCode.defines);

    uboSize = genCode.uniformTotalSize;
    uboOffsets = genCode.uniformOffsets;
    textureUniforms = genCode.textureUniforms;

    pipelineHashMap.ClearPipelines();

    // If any form of Alpha Antialiasing is enabled, set the blend mode to alpha to coverage.
    if (alphaAntialiasingMode != ALPHA_ANTIALIASING_OFF) {
        blendMode = BLEND_MODE_ALPHA_TO_COVERAGE;
    }

    usesBlendAlpha = BlendModeUsesBlendAlpha(BlendMode(blendMode));
}

bool SceneShaderForwardClustered::ShaderData::IsAnimated() const {
    return (usesFragmentTime && usesDiscard) || (usesVertexTime && usesVertex);
}

bool SceneShaderForwardClustered::ShaderData::CastsShadows() const {
    const bool hasReadScreenAlpha = usesScreenTexture || usesDepthTexture || usesNormalTexture;
    const bool hasBaseAlpha = (usesAlpha && (!usesAlphaClip || usesAlphaAntialiasing)) || hasReadScreenAlpha;
    const bool hasAlpha = hasBaseAlpha || usesBlendAlpha;

    return !hasAlpha ||
           (usesDepthPrepassAlpha && !(depthDraw == DEPTH_DRAW_DISABLED || depthTest != DEPTH_TEST_ENABLED));
}

ShaderNativeSourceCode SceneShaderForwardClustered::ShaderData::GetNativeSourceCode() const {
    if (version.IsValid()) {
        return sceneShader.shader->VersionGetNativeSourceCode(version);
    } else {
        return ShaderNativeSourceCode();
    }
}

std::pair<ShaderRd *, Core::Rid> SceneShaderForwardClustered::ShaderData::GetNativeShaderAndVersion() const {
    if (version.IsValid()) {
        return {sceneShader.shader.get(), version};
    } else {
        return {};
    }
}

std::uint16_t SceneShaderForwardClustered::ShaderData::GetShaderVersion(PipelineVersion pipelineVersion,
                                                                        std::uint32_t colorPassFlags,
                                                                        bool ubershader) const {
    const std::uint32_t ubershaderBase = ubershader ? ShaderVersion::SHADER_VERSION_COLOR_PASS : kNoUbershaderBase;
    switch (pipelineVersion) {
    case PIPELINE_VERSION_DEPTH_PASS:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS + ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_DP:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_DP + ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS + ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI +
                             ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_MULTIVIEW:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_MULTIVIEW + ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW +
                             ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW +
                             ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_WITH_MATERIAL:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_WITH_MATERIAL + ubershaderBase);
    case PIPELINE_VERSION_DEPTH_PASS_WITH_SDF:
        return std::uint16_t(ShaderVersion::SHADER_VERSION_DEPTH_PASS_WITH_SDF + ubershaderBase);
    case PIPELINE_VERSION_COLOR_PASS: {
        int shaderFlags = kNoShaderFlags;

        if (ubershader) {
            shaderFlags |= SHADER_COLOR_PASS_FLAG_UBERSHADER;
        }

        if (colorPassFlags & PIPELINE_COLOR_PASS_FLAG_SEPARATE_SPECULAR) {
            shaderFlags |= SHADER_COLOR_PASS_FLAG_SEPARATE_SPECULAR;
        }

        if (colorPassFlags & PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS) {
            shaderFlags |= SHADER_COLOR_PASS_FLAG_MOTION_VECTORS;
        }

        if (colorPassFlags & PIPELINE_COLOR_PASS_FLAG_LIGHTMAP) {
            shaderFlags |= SHADER_COLOR_PASS_FLAG_LIGHTMAP;
        }

        if (colorPassFlags & PIPELINE_COLOR_PASS_FLAG_MULTIVIEW) {
            shaderFlags |= SHADER_COLOR_PASS_FLAG_MULTIVIEW;
        }

        return std::uint16_t(ShaderVersion::SHADER_VERSION_COLOR_PASS * 2 + shaderFlags);
    } break;
    default: {
        RUNIC_ASSERT_MSG(false, "Unknown pipeline version.");
        return ShaderVersion::SHADER_VERSION_DEPTH_PASS;
    } break;
    }
}

void SceneShaderForwardClustered::ShaderData::CreatePipeline(PipelineKey pipelineKey) {
    if constexpr (kPrintPipelineCompilationKeys) {
        RUNIC_LOG_INFO("RUNIC: scene shader: HASH: {} VERSION: {} VERTEX: {} FRAMEBUFFER: {} CULL: {} PRIMITIVE: {} "
                       "VERSION: {} PASS FLAGS: {} SPEC PACKED #0: {} WIREFRAME: {}",
                       pipelineKey.Hash(), version.GetId(), pipelineKey.vertexFormatId, pipelineKey.framebufferFormatId,
                       static_cast<int>(pipelineKey.cullMode), static_cast<int>(pipelineKey.primitiveType),
                       static_cast<int>(pipelineKey.version), pipelineKey.colorPassFlags,
                       pipelineKey.shaderSpecialization.packed0, pipelineKey.wireframe);
    }

    // Color pass -> attachment 0: Color/Diffuse, attachment 1: Separate Specular, attachment 2: Motion Vectors
    const PipelineColorBlendState::Attachment blendAttachment = BlendModeToBlendAttachment(BlendMode(blendMode));
    PipelineColorBlendState blendStateColorBlend;
    blendStateColorBlend.attachments = {blendAttachment, PipelineColorBlendState::Attachment(),
                                        PipelineColorBlendState::Attachment()};
    const PipelineColorBlendState blendStateColorOpaque =
        PipelineColorBlendState::CreateDisabled(kColorPassAttachments);
    const PipelineColorBlendState blendStateDepthNormalRoughness =
        PipelineColorBlendState::CreateDisabled(kNormalRoughnessAttachments);
    const PipelineColorBlendState blendStateDepthNormalRoughnessGiprobe =
        PipelineColorBlendState::CreateDisabled(kNormalRoughnessVoxelGiAttachments);

    PipelineDepthStencilState depthStencilState;

    if (depthTest != DEPTH_TEST_DISABLED) {
        depthStencilState.enableDepthTest = true;
        depthStencilState.enableDepthWrite = depthDraw != DEPTH_DRAW_DISABLED ? true : false;
        depthStencilState.depthCompareOperator = CompareOp::GreaterOrEqual;

        if (depthTest == DEPTH_TEST_ENABLED_INVERTED) {
            depthStencilState.depthCompareOperator = CompareOp::Less;
        }
    }

    const bool useStencil = stencilEnabled && pipelineKey.version == PIPELINE_VERSION_COLOR_PASS;
    depthStencilState.enableStencil = useStencil;
    if (useStencil) {
        static constexpr CompareOp kStencilCompareRdTable[STENCIL_COMPARE_MAX] = {
            CompareOp::Less,     CompareOp::Equal,          CompareOp::LessOrEqual, CompareOp::Greater,
            CompareOp::NotEqual, CompareOp::GreaterOrEqual, CompareOp::Always,
        };

        const std::uint32_t stencilMask = kStencilMask;

        PipelineDepthStencilState::StencilOperationState op;
        op.fail = StencilOp::Keep;
        op.pass = StencilOp::Keep;
        op.depthFail = StencilOp::Keep;
        op.compare = kStencilCompareRdTable[stencilCompare];
        op.compareMask = kNoStencilBits;
        op.writeMask = kNoStencilBits;
        op.reference = stencilReference;

        if (stencilFlags & STENCIL_FLAG_READ) {
            op.compareMask = stencilMask;
        }

        if (stencilFlags & STENCIL_FLAG_WRITE) {
            op.pass = StencilOp::Replace;
            op.writeMask = stencilMask;
        }

        if (stencilFlags & STENCIL_FLAG_WRITE_DEPTH_FAIL) {
            op.depthFail = StencilOp::Replace;
            op.writeMask = stencilMask;
        }

        depthStencilState.frontOp = op;
        depthStencilState.backOp = op;
    }

    const bool depthPrePassEnabled = sceneShader.depthPrepassEnabled;

    const PrimitiveTopology primitiveRdTable[RSE::PRIMITIVE_MAX] = {
        PrimitiveTopology::Points,    PrimitiveTopology::Lines,         PrimitiveTopology::LineStrip,
        PrimitiveTopology::Triangles, PrimitiveTopology::TriangleStrip,
    };

    const bool emulatePointSizeFlag = usesPointSize && sceneShader.emulatePointSize;

    PrimitiveTopology primitiveRd;
    if (usesPointSize) {
        primitiveRd = emulatePointSizeFlag ? PrimitiveTopology::Triangles : PrimitiveTopology::Points;
    } else {
        primitiveRd = primitiveRdTable[pipelineKey.primitiveType];
    }

    PipelineRasterizationState rasterState;
    rasterState.cullMode = pipelineKey.cullMode;
    rasterState.wireframe = wireframe || pipelineKey.wireframe;

    PipelineMultisampleState multisampleState;
    multisampleState.sampleCount =
        sceneShader.m_Device.FramebufferFormatGetTextureSamples(pipelineKey.framebufferFormatId, kFirstPass);

    PipelineColorBlendState blendState;
    if (pipelineKey.version == PIPELINE_VERSION_COLOR_PASS) {
        if (pipelineKey.colorPassFlags & PIPELINE_COLOR_PASS_FLAG_TRANSPARENT) {
            if (alphaAntialiasingMode == ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE) {
                multisampleState.enableAlphaToCoverage = true;
            } else if (alphaAntialiasingMode == ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE_AND_TO_ONE) {
                multisampleState.enableAlphaToCoverage = true;
                multisampleState.enableAlphaToOne = true;
            }

            blendState = blendStateColorBlend;

            if (depthDraw == DEPTH_DRAW_OPAQUE) {
                depthStencilState.enableDepthWrite = false; // alpha does not draw depth
            }
        } else {
            blendState = blendStateColorOpaque;

            if (depthPrePassEnabled) {
                // We already have a depth from the depth pre-pass, there is no need to write it again.
                // In addition we can use COMPARE_OP_EQUAL instead of COMPARE_OP_LESS_OR_EQUAL.
                // This way we can use the early depth test to discard transparent fragments before the fragment
                // shader even starts.
                depthStencilState.depthCompareOperator = CompareOp::Equal;
                depthStencilState.enableDepthWrite = false;
            }
        }
    } else {
        switch (pipelineKey.version) {
        case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS:
        case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW:
            blendState = blendStateDepthNormalRoughness;
            break;
        case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI:
        case PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW:
            blendState = blendStateDepthNormalRoughnessGiprobe;
            break;
        case PIPELINE_VERSION_DEPTH_PASS_WITH_MATERIAL:
            // Writes to normal and roughness in opaque way.
            blendState = PipelineColorBlendState::CreateDisabled(kMaterialPassAttachments);
            break;
        case PIPELINE_VERSION_DEPTH_PASS:
        case PIPELINE_VERSION_DEPTH_PASS_DP:
        case PIPELINE_VERSION_DEPTH_PASS_MULTIVIEW:
        case PIPELINE_VERSION_DEPTH_PASS_WITH_SDF:
        default:
            break;
        }
    }

    // Convert the specialization from the key to pipeline specialization constants.
    std::vector<PipelineSpecializationConstant> specializationConstants;
    PipelineSpecializationConstant sc;
    sc.constantId = kPacked0ConstantId;
    sc.intValue = pipelineKey.shaderSpecialization.packed0;
    sc.type = SpecializationConstantType::Int;
    specializationConstants.push_back(sc);

    sc.constantId = kPacked1ConstantId;
    sc.intValue = pipelineKey.shaderSpecialization.packed1;
    sc.type = SpecializationConstantType::Int;
    specializationConstants.push_back(sc);

    sc = {}; // Sanitize value bits. "bool_value" only assigns 8 bits and keeps the remaining bits intact.
    sc.constantId = kEmulatePointSizeConstantId;
    sc.intValue = emulatePointSizeFlag; // Godot's bool_value
    sc.type = SpecializationConstantType::Bool;
    specializationConstants.push_back(sc);

    const ShaderId shaderRid =
        GetShaderVariant(pipelineKey.version, pipelineKey.colorPassFlags, pipelineKey.ubershader);
    RUNIC_ERR_FAIL_COND(shaderRid.IsNull());

    const RenderPipelineId pipeline = sceneShader.m_Device.RenderPipelineCreate(
        shaderRid, pipelineKey.framebufferFormatId, pipelineKey.vertexFormatId, primitiveRd, rasterState,
        multisampleState, depthStencilState, blendState, PipelineDynamicState::None, kFirstPass,
        specializationConstants);
    RUNIC_ERR_FAIL_COND(pipeline.IsNull());

    pipelineHashMap.AddCompiledPipeline(pipelineKey.Hash(), pipeline);
}

CullMode SceneShaderForwardClustered::ShaderData::GetCullModeFromCullVariant(CullVariant cullVariant) {
    const CullMode cullModeRdTable[CULL_VARIANT_MAX][kServerCullModeCount] = {
        {CullMode::None, CullMode::Front, CullMode::Back},
        {CullMode::None, CullMode::Back, CullMode::Front},
        {CullMode::None, CullMode::None, CullMode::None}};

    return cullModeRdTable[cullVariant][cullMode];
}

ShaderId SceneShaderForwardClustered::ShaderData::GetShaderVariantInternal(std::uint16_t shaderVersion) const {
    if (version.IsValid()) {
        return sceneShader.shader->VersionGetShader(version, shaderVersion);
    } else {
        return ShaderId();
    }
}

void SceneShaderForwardClustered::ShaderData::ClearVertexInputMaskCache() {
    for (std::uint32_t i = 0; i < VERTEX_INPUT_MASKS_SIZE; i++) {
        vertexInputMasks[i].store(kInputMaskNotCached);
    }
}

ShaderId SceneShaderForwardClustered::ShaderData::GetShaderVariant(PipelineVersion pipelineVersion,
                                                                   std::uint32_t colorPassFlags,
                                                                   bool ubershader) const {
    return GetShaderVariantInternal(GetShaderVersion(pipelineVersion, colorPassFlags, ubershader));
}

std::uint64_t SceneShaderForwardClustered::ShaderData::GetVertexInputMask(PipelineVersion pipelineVersion,
                                                                          std::uint32_t colorPassFlags,
                                                                          bool ubershader) {
    // Vertex input masks require knowledge of the shader. Since querying the shader can be expensive due to high
    // contention and the necessary mutex, we cache the result instead.
    const std::uint16_t shaderVersion = GetShaderVersion(pipelineVersion, colorPassFlags, ubershader);
    std::uint64_t inputMask = vertexInputMasks[shaderVersion].load(std::memory_order_relaxed);
    if (inputMask == kInputMaskNotCached) {
        const ShaderId shaderRid = GetShaderVariantInternal(shaderVersion);
        RUNIC_ERR_FAIL_COND_V(shaderRid.IsNull(), kInputMaskNotCached);

        inputMask = sceneShader.m_Device.ShaderGetVertexInputAttributeMask(shaderRid);
        vertexInputMasks[shaderVersion].store(inputMask, std::memory_order_relaxed);
    }

    return inputMask;
}

bool SceneShaderForwardClustered::ShaderData::IsValid() const {
    if (version.IsValid()) {
        return sceneShader.shader->VersionIsValid(version);
    } else {
        return false;
    }
}

SceneShaderForwardClustered::ShaderData::ShaderData(SceneShaderForwardClustered &inSceneShader)
    : sceneShader(inSceneShader), pipelineHashMap(inSceneShader.m_Device.GetRenderingDevice()),
      shaderListElement(this) {
    pipelineHashMap.SetCreationObjectAndFunction(this, &ShaderData::CreatePipeline);
    pipelineHashMap.SetCompilations(sceneShader.pipelineCompilations, &sceneShader.m_SingletonMutex);
}

SceneShaderForwardClustered::ShaderData::~ShaderData() {
    pipelineHashMap.ClearPipelines();

    if (version.IsValid()) {
        sceneShader.shader->VersionFree(version);
    }
}

MaterialStorage::ShaderData *SceneShaderForwardClustered::CreateShaderFunc() {
    std::lock_guard lock(m_SingletonMutex);
    ShaderData *shaderData = new ShaderData(*this);
    shaderList.Add(&shaderData->shaderListElement);
    return shaderData;
}

// ---- MaterialData ----------------------------------------------------------------------------------

void SceneShaderForwardClustered::MaterialData::SetRenderPriority(int inPriority) {
    priority = std::uint8_t(inPriority - RSE::MATERIAL_RENDER_PRIORITY_MIN); // 8 bits
}

void SceneShaderForwardClustered::MaterialData::SetNextPass(Core::Rid pass) { nextPass = pass; }

bool SceneShaderForwardClustered::MaterialData::UpdateParameters(const MaterialStorage::Parameters &parameters,
                                                                 bool uniformDirty, bool texturesDirty) {
    if (shaderData->version.IsValid()) {
        const ShaderId shaderRid = shaderData->sceneShader.shader->VersionGetShader(shaderData->version, kFirstVariant);

        std::lock_guard lock(shaderData->sceneShader.m_SingletonMutex);
        return UpdateParametersUniformSet(parameters, uniformDirty, texturesDirty, shaderData->uniforms,
                                          shaderData->uboOffsets.data(), shaderData->textureUniforms,
                                          shaderData->defaultTextureParams, shaderData->uboSize, uniformSet, shaderRid,
                                          RenderForwardClustered::MATERIAL_UNIFORM_SET, kUseLinearColor, kIs3dMaterial);
    } else {
        return false;
    }
}

SceneShaderForwardClustered::MaterialData::~MaterialData() { FreeParametersUniformSet(uniformSet); }

MaterialStorage::MaterialData *SceneShaderForwardClustered::CreateMaterialFunc(ShaderData *shader) {
    MaterialData *materialData = new MaterialData;
    materialData->shaderData = shader;
    // update will happen later anyway so do nothing.
    return materialData;
}

// ---- SceneShaderForwardClustered ------------------------------------------------------------------

SceneShaderForwardClustered::SceneShaderForwardClustered(RenderDevice &device) : m_Device(device) {}

SceneShaderForwardClustered::~SceneShaderForwardClustered() {
    MaterialStorage *materialStorage = m_MaterialStorage;

    // Freeing a buffer frees the uniform sets made on it (default_vec4_xform_uniform_set with its buffer).
    FreeRidIfValid(m_Device, defaultVec4XformBuffer);
    FreeRidIfValid(m_Device, shadowSampler);
    FreeRidIfValid(m_Device, defaultMaterialFeedbackBuffer);

    // Runic: Init may not have run, or have stopped before making them all.
    if (materialStorage == nullptr) {
        return;
    }
    for (const Core::Rid freed : {overdrawMaterialShader, defaultShader, debugShadowSplitsMaterialShader}) {
        if (freed.IsValid()) {
            materialStorage->ShaderFree(freed);
        }
    }

    for (const Core::Rid freed : {overdrawMaterial, defaultMaterial, debugShadowSplitsMaterial}) {
        if (freed.IsValid()) {
            materialStorage->MaterialFree(freed);
        }
    }
}

Core::Result<void> SceneShaderForwardClustered::Init(MaterialStorage &materialStorage, const std::string &defines,
                                                     const Settings &settings) {
    m_MaterialStorage = &materialStorage;

    emulatePointSize = !m_Device.HasFeature(Feature::PointSize);

    depthPrepassEnabled = settings.depthPrepassEnable;

    {
        // glsl_builders.py's part, then the ShaderRD class it generates (SceneForwardClusteredShaderRD).
        const std::optional<ShaderSource> source = LoadSceneShaderSource(kTemplatePath, {});
        if (!source) {
            return Core::Fail("the scene shader's template is not embedded");
        }
        RdShaderCode templateCode;
        ShaderDiagnostic templateDiagnostic;
        if (BuildRdShaderCode(*source, LoadSceneShaderSource, templateCode, templateDiagnostic) != ShaderStatus::Ok) {
            return Core::Fail("the scene shader's template: " + DiagnosticText(templateDiagnostic));
        }
        shader = std::make_unique<GeneratedShaderRd>(m_Device, templateCode);

        std::vector<ShaderRd::VariantDefine> shaderVersions;
        for (std::uint32_t ubershader = 0; ubershader < kUbershaderIterations; ubershader++) {
            const std::string baseDefine = ubershader ? kUbershaderDefine : kNoDefine;
            for (const DepthVariant &variant : kDepthVariants) {
                shaderVersions.emplace_back(variant.group, baseDefine + variant.defines, variant.defaultEnabled);
            }
        }

        for (int i = 0; i < SHADER_COLOR_PASS_FLAG_COUNT; i++) {
            std::string version;
            for (int j = 0; (1 << j) < SHADER_COLOR_PASS_FLAG_COUNT; j += 1) {
                if ((1 << j) & i) {
                    version += kColorPassFlagDefines[j];
                }
            }

            // Assign a group based on what features this pass contains.
            ShaderGroup group = SHADER_GROUP_BASE;
            const bool advancedGroup = (i & SHADER_COLOR_PASS_FLAG_SEPARATE_SPECULAR) ||
                                       (i & SHADER_COLOR_PASS_FLAG_LIGHTMAP) ||
                                       (i & SHADER_COLOR_PASS_FLAG_MOTION_VECTORS);
            const bool multiviewGroup = i & SHADER_COLOR_PASS_FLAG_MULTIVIEW;
            if (advancedGroup && multiviewGroup) {
                group = SHADER_GROUP_ADVANCED_MULTIVIEW;
            } else if (advancedGroup) {
                group = SHADER_GROUP_ADVANCED;
            } else if (multiviewGroup) {
                group = SHADER_GROUP_MULTIVIEW;
            }

            shaderVersions.emplace_back(group, version, kNotEnabledByDefault);
        }

        std::vector<std::uint64_t> dynamicBuffers;
        dynamicBuffers.push_back(
            ShaderRd::DynamicBuffer::Encode(RenderForwardClustered::RENDER_PASS_UNIFORM_SET, kInstanceDataBinding));
        shader->Initialize(shaderVersions, defines, std::vector<PipelineImmutableSampler>(), dynamicBuffers);

        if (kXrEnabled) {
            shader->EnableGroup(SHADER_GROUP_MULTIVIEW);
        }
    }

    materialStorage.ShaderSetDataRequestFunction(MaterialStorage::SHADER_TYPE_3D,
                                                 [this]() { return CreateShaderFunc(); });
    materialStorage.MaterialSetDataRequestFunction(MaterialStorage::SHADER_TYPE_3D,
                                                   [this](MaterialStorage::ShaderData *shaderData) {
                                                       return CreateMaterialFunc(static_cast<ShaderData *>(shaderData));
                                                   });

    {
        // shader compiler
        ShaderCompiler::DefaultIdentifierActions actions;

        for (const NamedText &row : kRenames) {
            actions.renames[row.name] = row.text;
        }
        for (const NamedNumber &row : kNumberRenames) {
            actions.renames[row.name] = Rtos(row.value);
        }

        for (const NamedText &row : kUsageDefines) {
            actions.usageDefines[row.name] = row.text;
        }

        for (const NamedText &row : kRenderModeDefines) {
            actions.renderModeDefines[row.name] = row.text;
        }
        for (const NamedText &row : kStencilModeDefines) {
            actions.stencilModeDefines[row.name] = row.text;
        }

        const bool forceLambert = settings.forceLambertOverBurley;

        if (!forceLambert) {
            actions.renderModeDefines[kDiffuseBurleyDefine.name] = kDiffuseBurleyDefine.text;
        }

        for (const NamedText &row : kShadingRenderModeDefines) {
            actions.renderModeDefines[row.name] = row.text;
        }

        const bool forceVertexShading = settings.forceVertexShading;
        if (!forceVertexShading) {
            // If forcing vertex shading, this will be defined already.
            actions.renderModeDefines[kVertexLightingDefine.name] = kVertexLightingDefine.text;
        }

        for (const NamedText &row : kDebugRenderModeDefines) {
            actions.renderModeDefines[row.name] = row.text;
        }

        actions.baseTextureBindingIndex = kBaseTextureBindingIndex;
        actions.textureLayoutSet = RenderForwardClustered::MATERIAL_UNIFORM_SET;
        actions.baseUniformString = kBaseUniformString;
        actions.baseVaryingIndex = kBaseVaryingIndex;

        actions.defaultFilter = SL::FILTER_LINEAR_MIPMAP;
        actions.defaultRepeat = SL::REPEAT_ENABLE;
        actions.globalBufferArrayVariable = kGlobalBufferArrayVariable;
        actions.instanceUniformIndexVariable = kInstanceUniformIndexVariable;

        actions.checkMultiviewSamplers = true;

        compiler.Initialize(actions);
        // Runic: the compiler reads the global shader uniforms from the storage (Godot's MaterialStorage singleton).
        compiler.SetMaterialStorage(&materialStorage);
    }

    {
        // default material and shader
        defaultShader = materialStorage.ShaderAllocate();
        materialStorage.ShaderInitialize(defaultShader);
        materialStorage.ShaderSetPathHint(defaultShader, std::string(kDefaultShaderPath));
        materialStorage.ShaderSetCode(defaultShader, std::string(kDefaultShaderCode));
        defaultMaterial = materialStorage.MaterialAllocate();
        materialStorage.MaterialInitialize(defaultMaterial);
        materialStorage.MaterialSetShader(defaultMaterial, defaultShader);

        MaterialData *md = static_cast<MaterialData *>(
            materialStorage.MaterialGetData(defaultMaterial, MaterialStorage::SHADER_TYPE_3D));
        if (md == nullptr || !md->shaderData->IsValid()) {
            return Core::Fail("the default material: " +
                              (md != nullptr ? DiagnosticText(md->shaderData->diagnostic) : std::string()));
        }
        defaultShaderRd =
            md->shaderData->GetShaderVariant(PIPELINE_VERSION_COLOR_PASS, kNoColorPassFlags, kNotUbershader);

        defaultMaterialShaderPtr = md->shaderData;
        defaultMaterialUniformSet = md->uniformSet;
    }

    {
        overdrawMaterialShader = materialStorage.ShaderAllocate();
        materialStorage.ShaderInitialize(overdrawMaterialShader);
        materialStorage.ShaderSetPathHint(overdrawMaterialShader, std::string(kOverdrawShaderPath));
        // Use relatively low opacity so that more "layers" of overlapping objects can be distinguished.
        materialStorage.ShaderSetCode(overdrawMaterialShader, std::string(kOverdrawShaderCode));
        overdrawMaterial = materialStorage.MaterialAllocate();
        materialStorage.MaterialInitialize(overdrawMaterial);
        materialStorage.MaterialSetShader(overdrawMaterial, overdrawMaterialShader);

        MaterialData *md = static_cast<MaterialData *>(
            materialStorage.MaterialGetData(overdrawMaterial, MaterialStorage::SHADER_TYPE_3D));
        if (md == nullptr || !md->shaderData->IsValid()) {
            return Core::Fail("the overdraw material: " +
                              (md != nullptr ? DiagnosticText(md->shaderData->diagnostic) : std::string()));
        }
        overdrawMaterialShaderPtr = md->shaderData;
        overdrawMaterialUniformSet = md->uniformSet;
    }

    {
        debugShadowSplitsMaterialShader = materialStorage.ShaderAllocate();
        materialStorage.ShaderInitialize(debugShadowSplitsMaterialShader);
        materialStorage.ShaderSetPathHint(debugShadowSplitsMaterialShader, std::string(kDebugShadowSplitsShaderPath));
        materialStorage.ShaderSetCode(debugShadowSplitsMaterialShader, std::string(kDebugShadowSplitsShaderCode));
        debugShadowSplitsMaterial = materialStorage.MaterialAllocate();
        materialStorage.MaterialInitialize(debugShadowSplitsMaterial);
        materialStorage.MaterialSetShader(debugShadowSplitsMaterial, debugShadowSplitsMaterialShader);

        MaterialData *md = static_cast<MaterialData *>(
            materialStorage.MaterialGetData(debugShadowSplitsMaterial, MaterialStorage::SHADER_TYPE_3D));
        if (md == nullptr || !md->shaderData->IsValid()) {
            return Core::Fail("the debug shadow splits material: " +
                              (md != nullptr ? DiagnosticText(md->shaderData->diagnostic) : std::string()));
        }
        debugShadowSplitsMaterialShaderPtr = md->shaderData;
        debugShadowSplitsMaterialUniformSet = md->uniformSet;
    }

    {
        defaultVec4XformBuffer = m_Device.StorageBufferCreate(kDefaultBufferBytes);
        defaultMaterialFeedbackBuffer = m_Device.StorageBufferCreate(kDefaultBufferBytes);
        if (!defaultVec4XformBuffer || !defaultMaterialFeedbackBuffer) {
            return Core::Fail("the default transforms or material feedback buffer");
        }
        m_Device.SetResourceName(defaultVec4XformBuffer, kDefaultTransformsName);
        m_Device.SetResourceName(defaultMaterialFeedbackBuffer, kDefaultMaterialFeedbackName);
        std::vector<Uniform> uniforms;
        Uniform u;
        u.uniformType = UniformType::StorageBuffer;
        u.AppendId(defaultVec4XformBuffer);
        u.binding = kTransformsBinding;
        uniforms.push_back(u);

        defaultVec4XformUniformSet =
            m_Device.UniformSetCreate(uniforms, defaultShaderRd, RenderForwardClustered::TRANSFORMS_UNIFORM_SET);
        if (!defaultVec4XformUniformSet) {
            return Core::Fail("the default transforms set");
        }
    }
    {
        SamplerState sampler;
        sampler.magFilter = SamplerFilter::Linear;
        sampler.minFilter = SamplerFilter::Linear;
        sampler.enableCompare = true;
        sampler.compareOp = CompareOp::Greater;
        shadowSampler = m_Device.SamplerCreate(sampler);
        if (!shadowSampler) {
            return Core::Fail("the shadow sampler");
        }
        m_Device.SetResourceName(shadowSampler, kShadowSamplerName);
    }
    return {};
}

void SceneShaderForwardClustered::SetDefaultSpecialization(const ShaderSpecialization &specialization) {
    defaultSpecialization = specialization;

    for (ShaderData &shaderData : shaderList) {
        shaderData.pipelineHashMap.ClearPipelines();
    }
}

void SceneShaderForwardClustered::EnableMultiviewShaderGroup() { shader->EnableGroup(SHADER_GROUP_MULTIVIEW); }

void SceneShaderForwardClustered::EnableAdvancedShaderGroup(bool needsMultiview) {
    if (needsMultiview || kXrEnabled) {
        shader->EnableGroup(SHADER_GROUP_ADVANCED_MULTIVIEW);
    }
    shader->EnableGroup(SHADER_GROUP_ADVANCED);
}

bool SceneShaderForwardClustered::IsMultiviewShaderGroupEnabled() const {
    return shader->IsGroupEnabled(SHADER_GROUP_MULTIVIEW);
}

bool SceneShaderForwardClustered::IsAdvancedShaderGroupEnabled(bool multiview) const {
    if (multiview) {
        return shader->IsGroupEnabled(SHADER_GROUP_ADVANCED_MULTIVIEW);
    } else {
        return shader->IsGroupEnabled(SHADER_GROUP_ADVANCED);
    }
}

std::uint32_t SceneShaderForwardClustered::GetPipelineCompilations(RSE::PipelineSource source) {
    std::lock_guard lock(m_SingletonMutex);
    return pipelineCompilations[source];
}

ShaderId SceneShaderForwardClustered::GetDefaultShaderRd(bool isMultiview) {
    ShaderId &shaderRd = isMultiview ? defaultMultiviewShaderRd : defaultShaderRd;

    if (shaderRd.IsNull()) {
        MaterialStorage *materialStorage = m_MaterialStorage;
        RUNIC_ERR_FAIL_NULL_V(materialStorage, ShaderId());
        RUNIC_ERR_FAIL_COND_V(!defaultMaterial.IsValid(), ShaderId());

        std::uint32_t flags = kNoColorPassFlags;
        if (isMultiview) {
            flags |= SHADER_COLOR_PASS_FLAG_MULTIVIEW;
        }

        MaterialData *md = static_cast<MaterialData *>(
            materialStorage->MaterialGetData(defaultMaterial, MaterialStorage::SHADER_TYPE_3D));
        shaderRd = md->shaderData->GetShaderVariant(PIPELINE_VERSION_COLOR_PASS, flags, kNotUbershader);
    }

    return shaderRd;
}

} // namespace Runic::Renderer::Detail
