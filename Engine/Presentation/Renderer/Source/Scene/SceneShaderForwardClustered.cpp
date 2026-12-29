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

#include "Device/ErrorChecks.hpp"
#include "Log.hpp"
#include "Shaders/SceneShaderSources.hpp"
#include "Storage/TextureStorage.hpp"

#include <format>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "scene shader";

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kDefaultTransformsName = "default transforms";

using SL = ShaderLanguage;

struct NamedText {
    const char *name;
    const char *text;
};

// SceneShaderForwardClustered::init's identifier actions: Godot's tables, kept as data (one row per
// built-in, usage or render mode the compiler maps), the named-values rule's data-table case.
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
    {"TIME", "global_time"},
    {"EXPOSURE", "(1.0 / scene_data_block.data.emissive_exposure_normalization)"},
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
    {"STREAMING_LOD", "streaming_lod"}, // 4.8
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
    // 4.8: what the texture streaming early-depth rules read.
    {"DISCARD", "#define DISCARD_USED\n"},
    {"DEPTH", "#define DEPTH_USED\n"},
    {"STREAMING_LOD", "#define STREAMING_LOD_USED\n"},
};

constexpr NamedText kRenderModeDefines[] = {
    {"skip_vertex_transform", "#define SKIP_TRANSFORM_USED\n"},
    {"world_vertex_coords", "#define VERTEX_WORLD_COORDS_USED\n"},
    {"ensure_correct_normals", "#define ENSURE_CORRECT_NORMALS\n"},
    {"cull_front", "#define DO_SIDE_CHECK\n"},
    {"cull_disabled", "#define DO_SIDE_CHECK\n"},
    {"particle_trails", "#define USE_PARTICLE_TRAILS\n"},
    {"depth_prepass_alpha", "#define USE_OPAQUE_PREPASS\n"},
    {"diffuse_burley", "#define DIFFUSE_BURLEY\n"},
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
    {"vertex_lighting", "#define USE_VERTEX_LIGHTING\n"},
    {"debug_shadow_splits", "#define DEBUG_DRAW_PSSM_SPLITS\n"},
    {"fog_disabled", "#define FOG_DISABLED\n"},
    {"specular_occlusion_disabled", "#define SPECULAR_OCCLUSION_DISABLED\n"},
    // 4.8.
    {"depth_draw_never", "#define DEPTH_DRAW_NEVER_USED\n"},
    {"depth_draw_always", "#define DEPTH_DRAW_ALWAYS_USED\n"},
    {"depth_test_disabled", "#define DEPTH_TEST_DISABLED_USED\n"},
};

// 4.8: the stencil modes that write.
constexpr NamedText kStencilModeDefines[] = {
    {"write", "#define STENCIL_WRITE_USED\n"},
    {"write_depth_fail", "#define STENCIL_WRITE_USED\n"},
};

constexpr std::string_view kTemplatePath = "forward_clustered/scene_forward_clustered.glsl";
constexpr int kBaseTextureBindingIndex = 1;
constexpr std::uint32_t kBaseVaryingIndex = 15;
constexpr const char *kBaseUniformString = "material.";
constexpr const char *kGlobalBufferArrayVariable = "global_shader_uniforms.data";
constexpr const char *kInstanceUniformIndexVariable = "instances.data[instance_index_interp].instance_uniforms_ofs";

// RenderForwardClustered's constructor: the defines every variant gets, with the project defaults
// (8 roughness layers, octahedral radiance arrays, specular occlusion on, Burley diffuse).
constexpr int kRoughnessLayers = 8;
constexpr int kSdfgiOctahedronSize = 6; // SDFGI::LIGHTPROBE_OCT_SIZE
constexpr int kMaxDirectionalLights = 8;
constexpr int kMaxLightmaps = 8;
// 4.8's project settings, at their defaults: rendering/lights_and_shadows/multi_bounce_occlusion/enabled,
// rendering/textures/streaming/enabled (the texture streaming module is not ported: REN-6 checkpoint 6) and
// rendering/driver/depth_prepass/enable.
constexpr bool kMultiBounceOcclusion = false;
constexpr bool kTextureStreaming = false;
constexpr bool kDepthPrepassEnabled = true;

// The variants Stage A compiles (Godot's SHADER_VERSION_DEPTH_PASS and the color pass without flags).
constexpr const char *kVariantDefines[SceneShaderForwardClustered::PIPELINE_VERSION_MAX] = {
    "\n#define MODE_RENDER_DEPTH\n", ""};
constexpr const char *kVariantNames[SceneShaderForwardClustered::PIPELINE_VERSION_MAX] = {"depth pass", "color pass"};
constexpr std::size_t kColorAttachment = 0; // the color pass's first attachment: color and diffuse

// The specialization constants' ids (scene_forward_clustered.glsl).
constexpr std::uint32_t kPacked0ConstantId = 0;
constexpr std::uint32_t kPacked1ConstantId = 1;
constexpr std::uint32_t kEmulatePointSizeConstantId = 2;
constexpr std::uint32_t kNoPointSizeEmulation = 0;

constexpr std::uint32_t kDefaultTransformsBytes = 256; // default_vec4_xform_buffer

// set_code's render modes and stencil modes: Godot's AlphaAntialiasing, StencilFlags and StencilCompare values.
enum : int { kAlphaAntialiasingOff, kAlphaToCoverage, kAlphaToCoverageAndOne };
enum : int { kStencilRead = 1, kStencilWrite = 2, kStencilWriteDepthFail = 4 };
enum : int {
    kStencilLess,
    kStencilEqual,
    kStencilLessOrEqual,
    kStencilGreater,
    kStencilNotEqual,
    kStencilGreaterOrEqual,
    kStencilAlways
};
// A render mode that sets an int flag (depth_test_disabled, depth_test_inverted).
constexpr int kSet = 1;
// No stencil_mode reference: the stencil is off.
constexpr int kNoStencilReference = -1;
// The materials' versions are not embedded shaders (Godot's version_create(false)).
constexpr bool kNotEmbedded = false;
// update_parameters reads the uniform set's layout from the version's first variant.
constexpr int kFirstVariant = 0;
constexpr bool kUseLinearColor = true;
constexpr bool kIs3dMaterial = true;
constexpr std::uint32_t kTransformsBinding = 0;

// Godot's default 3D material (Forward+).
// Godot's overdraw material: a relatively low opacity so that more layers of overlapping objects can
// be told apart.
constexpr std::string_view kOverdrawShaderPath = "engine:overdraw_material.gdshader";
constexpr std::string_view kOverdrawShaderCode = R"(
// 3D editor Overdraw debug draw mode shader (Forward+).

shader_type spatial;

render_mode blend_add, unshaded, fog_disabled;

void fragment() {
	ALBEDO = vec3(0.4, 0.8, 0.8);
	ALPHA = 0.1;
}
)";
constexpr std::string_view kDefaultShaderPath = "engine:default_material.gdshader";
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

std::string GeneralDefines() {
    std::string defines;
    defines += std::format("\n#define MAX_ROUGHNESS_LOD {}.0\n", kRoughnessLayers - 1);
    defines += "\n#define USE_RADIANCE_OCTMAP_ARRAY \n";
    defines += std::format("\n#define SDFGI_OCT_SIZE {}\n", kSdfgiOctahedronSize);
    defines += std::format("\n#define MAX_DIRECTIONAL_LIGHT_DATA_STRUCTS {}\n", kMaxDirectionalLights);
    if (kMultiBounceOcclusion) {
        defines += "\n#define MULTI_BOUNCE_OCCLUSION_ENABLED\n";
    }
    if (kTextureStreaming) {
        defines += "\n#define TEXTURE_STREAMING\n";
        if (kDepthPrepassEnabled) {
            defines += "\n#define TEXTURE_STREAMING_DEPTH_PREPASS\n";
        }
    }
    defines += std::format("\n#define MAX_LIGHTMAP_TEXTURES {}\n", kMaxLightmaps);
    defines += std::format("\n#define MAX_LIGHTMAPS {}\n", kMaxLightmaps);
    defines += std::format("\n#define MATERIAL_UNIFORM_SET {}\n", SceneShaderForwardClustered::kMaterialUniformSet);
    return defines;
}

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
    diagnostic = ShaderDiagnostic{};

    if (code.empty()) {
        return; // just invalid, but no error
    }

    ShaderCompiler::GeneratedCode genCode;

    blendMode = BLEND_MODE_MIX;
    depthTestDisabled = 0;
    depthTestInverted = 0;
    alphaAntialiasingMode = kAlphaAntialiasingOff;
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
    int stencilComparei = kStencilAlways;
    int stencilReferencei = kNoStencilReference;

    ShaderCompiler::IdentifierActions actions;
    actions.entryPointStages["vertex"] = ShaderCompiler::STAGE_VERTEX;
    actions.entryPointStages["fragment"] = ShaderCompiler::STAGE_FRAGMENT;
    actions.entryPointStages["light"] = ShaderCompiler::STAGE_FRAGMENT;

    // The render modes, usages and writes Stage A reads (Godot's whole list comes with step 6).
    actions.renderModeValues = {
        {"blend_add", {&blendMode, BLEND_MODE_ADD}},
        {"blend_mix", {&blendMode, BLEND_MODE_MIX}},
        {"blend_sub", {&blendMode, BLEND_MODE_SUB}},
        {"blend_mul", {&blendMode, BLEND_MODE_MUL}},
        {"blend_premul_alpha", {&blendMode, BLEND_MODE_PREMULTIPLIED_ALPHA}},
        {"alpha_to_coverage", {&alphaAntialiasingMode, kAlphaToCoverage}},
        {"alpha_to_coverage_and_one", {&alphaAntialiasingMode, kAlphaToCoverageAndOne}},
        {"depth_draw_never", {&depthDrawi, DEPTH_DRAW_DISABLED}},
        {"depth_draw_opaque", {&depthDrawi, DEPTH_DRAW_OPAQUE}},
        {"depth_draw_always", {&depthDrawi, DEPTH_DRAW_ALWAYS}},
        {"depth_test_disabled", {&depthTestDisabled, kSet}},
        {"depth_test_inverted", {&depthTestInverted, kSet}},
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
        {"read", {&stencilReadi, kStencilRead}},
        {"write", {&stencilWritei, kStencilWrite}},
        {"write_depth_fail", {&stencilWriteDepthFaili, kStencilWriteDepthFail}},
        {"compare_less", {&stencilComparei, kStencilLess}},
        {"compare_equal", {&stencilComparei, kStencilEqual}},
        {"compare_less_or_equal", {&stencilComparei, kStencilLessOrEqual}},
        {"compare_greater", {&stencilComparei, kStencilGreater}},
        {"compare_not_equal", {&stencilComparei, kStencilNotEqual}},
        {"compare_greater_or_equal", {&stencilComparei, kStencilGreaterOrEqual}},
        {"compare_always", {&stencilComparei, kStencilAlways}},
    };
    actions.stencilReference = &stencilReferencei;

    actions.uniforms = &uniforms;

    ShaderStatus err = ShaderStatus::Ok;
    {
        std::lock_guard lock(sceneShader.m_SingletonMutex);
        err = sceneShader.m_Compiler.Compile(SHADER_SPATIAL, code, &actions, path, genCode);
        diagnostic = sceneShader.m_Compiler.GetDiagnostic();
    }

    if (err != ShaderStatus::Ok) {
        if (version.IsValid()) {
            sceneShader.m_Shader->VersionFree(version);
            version = Core::Rid();
        }
        RUNIC_ERR_FAIL_MSG("Shader compilation failed.");
    }

    if (version.IsNull()) {
        version = sceneShader.m_Shader->VersionCreate(kNotEmbedded);
    }

    depthDraw = DepthDraw(depthDrawi);
    if (depthTestDisabled) {
        depthTest = DEPTH_TEST_DISABLED;
    } else if (depthTestInverted) {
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
    stencilFlags = stencilReadi | stencilWritei | stencilWriteDepthFaili;
    stencilCompare = stencilComparei;
    stencilReference = stencilReferencei;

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
    sceneShader.m_Shader->VersionSetCode(version, genCode.code, genCode.uniforms,
                                         genCode.stageGlobals[ShaderCompiler::STAGE_VERTEX],
                                         genCode.stageGlobals[ShaderCompiler::STAGE_FRAGMENT], genCode.defines);

    uboSize = genCode.uniformTotalSize;
    uboOffsets = genCode.uniformOffsets;
    textureUniforms = genCode.textureUniforms;

    ClearPipelines();

    // If any form of Alpha Antialiasing is enabled, set the blend mode to alpha to coverage.
    if (alphaAntialiasingMode != kAlphaAntialiasingOff) {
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
        return sceneShader.m_Shader->VersionGetNativeSourceCode(version);
    } else {
        return ShaderNativeSourceCode();
    }
}

std::pair<ShaderRd *, Core::Rid> SceneShaderForwardClustered::ShaderData::GetNativeShaderAndVersion() const {
    if (version.IsValid()) {
        return {sceneShader.m_Shader.get(), version};
    } else {
        return {};
    }
}

bool SceneShaderForwardClustered::ShaderData::IsValid() const {
    if (version.IsValid()) {
        return sceneShader.m_Shader->VersionIsValid(version);
    } else {
        return false;
    }
}

SceneShaderForwardClustered::ShaderData::ShaderData(SceneShaderForwardClustered &inSceneShader)
    : sceneShader(inSceneShader), device(inSceneShader.m_Device) {}

SceneShaderForwardClustered::ShaderData::~ShaderData() {
    ClearPipelines();
    if (version.IsValid()) {
        sceneShader.m_Shader->VersionFree(version); // its shaders, and their pipelines with them
    }
}

// Godot's pipeline_hash_map.clear_pipelines: the pipelines made for the code before.
void SceneShaderForwardClustered::ShaderData::ClearPipelines() {
    for (auto &[key, pipeline] : m_Pipelines) {
        if (device.RenderPipelineIsValid(pipeline)) {
            device.FreeRid(pipeline);
        }
    }
    m_Pipelines.clear();
}

ShaderId SceneShaderForwardClustered::ShaderData::Shader(PipelineVersion pipelineVersion) const {
    return sceneShader.m_Shader->VersionGetShader(version, pipelineVersion);
}

// uses_alpha_pass, negated: what Stage A draws.
bool SceneShaderForwardClustered::ShaderData::IsOpaque() const {
    const bool hasReadScreenAlpha = usesScreenTexture || usesDepthTexture || usesNormalTexture;
    const bool hasBaseAlpha = (usesAlpha && (!usesAlphaClip || usesAlphaAntialiasing)) || hasReadScreenAlpha;
    const bool noDepthDraw = depthDraw == DEPTH_DRAW_DISABLED;
    const bool noDepthTest = depthTest != DEPTH_TEST_ENABLED;
    return !(hasBaseAlpha || usesBlendAlpha || noDepthDraw || noDepthTest);
}

CullMode SceneShaderForwardClustered::ShaderData::CullModeFor(CullVariant variant) const {
    constexpr CullMode kCullTable[][3] = {
        {CullMode::None, CullMode::Front, CullMode::Back},
        {CullMode::None, CullMode::Back, CullMode::Front},
        {CullMode::None, CullMode::None, CullMode::None},
    };
    return kCullTable[variant][cullMode];
}

// _create_pipeline for the opaque color pass and the depth pass.
RenderPipelineId SceneShaderForwardClustered::ShaderData::Pipeline(const PipelineKey &key) {
    if (const auto found = m_Pipelines.find(key); found != m_Pipelines.end()) {
        return found->second;
    }
    const ShaderId shader = Shader(key.version);
    PipelineRasterizationState rasterization;
    rasterization.cullMode = key.cull;
    rasterization.wireframe = wireframe || key.wireframe;
    PipelineDepthStencilState depthStencil;
    if (depthTest != DEPTH_TEST_DISABLED) {
        depthStencil.enableDepthTest = true;
        depthStencil.enableDepthWrite = depthDraw != DEPTH_DRAW_DISABLED;
        depthStencil.depthCompareOperator =
            depthTest == DEPTH_TEST_ENABLED_INVERTED ? CompareOp::Less : CompareOp::GreaterOrEqual;
    }
    PipelineColorBlendState blend;
    if (key.version == PIPELINE_VERSION_COLOR_PASS && key.transparent) {
        // The alpha pass: the material's blend on the color attachment; alpha does not draw depth.
        blend.attachments.assign(key.colorAttachmentCount, PipelineColorBlendState::Attachment{});
        if (!blend.attachments.empty()) {
            blend.attachments[kColorAttachment] = BlendModeToBlendAttachment(BlendMode(blendMode));
        }
        if (depthDraw == DEPTH_DRAW_OPAQUE) {
            depthStencil.enableDepthWrite = false;
        }
    } else if (key.version == PIPELINE_VERSION_COLOR_PASS) {
        // The depth prepass already wrote the depth: the color pass tests it for equality.
        depthStencil.depthCompareOperator = CompareOp::Equal;
        depthStencil.enableDepthWrite = false;
        blend.attachments.assign(key.colorAttachmentCount, PipelineColorBlendState::Attachment{});
    }
    const VertexFormatId vertexFormat =
        VertexFormat(key.version, key.constantNormal, key.constantUv, key.constantColor);
    const auto intConstant = [](std::uint32_t constantId, std::uint32_t value) {
        PipelineSpecializationConstant constant;
        constant.type = SpecializationConstantType::Int;
        constant.constantId = constantId;
        constant.intValue = value;
        return constant;
    };
    // Godot: sc_emulate_point_size is a bool constant (the device checks the type against the shader's).
    PipelineSpecializationConstant emulatePointSize;
    emulatePointSize.type = SpecializationConstantType::Bool;
    emulatePointSize.constantId = kEmulatePointSizeConstantId;
    emulatePointSize.intValue = kNoPointSizeEmulation;
    const std::vector<PipelineSpecializationConstant> specializationConstants = {
        intConstant(kPacked0ConstantId, key.packed0), intConstant(kPacked1ConstantId, key.packed1), emulatePointSize};
    const RenderPipelineId pipeline = device.RenderPipelineCreate(
        shader, key.framebufferFormat, vertexFormat, key.primitive, rasterization, PipelineMultisampleState(),
        depthStencil, blend, PipelineDynamicState::None, kFirstPass, specializationConstants);
    if (pipeline) {
        device.SetResourceName(pipeline, std::format("scene {} pipeline", kVariantNames[key.version]));
        m_Pipelines.emplace(key, pipeline);
    }
    return pipeline;
}

// The vertex format the surface gives, trimmed to the inputs this variant reads; the streams kept are bound in order
// (VertexStreams).
VertexFormatId SceneShaderForwardClustered::ShaderData::VertexFormat(PipelineVersion version, bool constantNormal,
                                                                     bool constantUv, bool constantColor) const {
    MeshStorage::Surface surface;
    surface.constantNormal = constantNormal;
    surface.constantUv = constantUv;
    surface.constantColor = constantColor;
    const std::uint64_t mask = device.ShaderGetVertexInputAttributeMask(Shader(version));
    std::vector<VertexAttribute> attributes;
    for (const VertexAttribute &attribute : MeshStorage::SurfaceAttributes(surface)) {
        if ((mask >> attribute.location) & 1u) {
            VertexAttribute kept = attribute;
            kept.binding = std::uint32_t(attributes.size());
            attributes.push_back(kept);
        }
    }
    return device.VertexFormatCreate(attributes);
}

std::vector<BufferId>
SceneShaderForwardClustered::ShaderData::VertexStreams(PipelineVersion version,
                                                       const MeshStorage::Surface &surface) const {
    const std::uint64_t mask = device.ShaderGetVertexInputAttributeMask(Shader(version));
    std::vector<BufferId> streams;
    const std::pair<std::uint32_t, BufferId> all[] = {{MeshStorage::kVertexLocation, surface.positions},
                                                      {MeshStorage::kNormalTangentLocation, surface.normalTangents},
                                                      {MeshStorage::kUvLocation, surface.uvs},
                                                      {MeshStorage::kColorLocation, surface.colors}};
    for (const auto &[location, buffer] : all) {
        if ((mask >> location) & 1u) {
            streams.push_back(buffer);
        }
    }
    return streams;
}

// ---- MaterialData ----------------------------------------------------------------------------------

void SceneShaderForwardClustered::MaterialData::SetRenderPriority(int inPriority) {
    priority = std::uint8_t(inPriority - RSE::MATERIAL_RENDER_PRIORITY_MIN); // 8 bits
}

void SceneShaderForwardClustered::MaterialData::SetNextPass(Core::Rid pass) { nextPass = pass; }

bool SceneShaderForwardClustered::MaterialData::UpdateParameters(const MaterialStorage::Parameters &parameters,
                                                                 bool uniformDirty, bool texturesDirty) {
    if (shaderData->version.IsValid()) {
        const ShaderId shaderRid =
            shaderData->sceneShader.m_Shader->VersionGetShader(shaderData->version, kFirstVariant);

        std::lock_guard lock(shaderData->sceneShader.m_SingletonMutex);
        return UpdateParametersUniformSet(parameters, uniformDirty, texturesDirty, shaderData->uniforms,
                                          shaderData->uboOffsets.data(), shaderData->textureUniforms,
                                          shaderData->defaultTextureParams, shaderData->uboSize, uniformSet, shaderRid,
                                          kMaterialUniformSet, kUseLinearColor, kIs3dMaterial);
    } else {
        return false;
    }
}

SceneShaderForwardClustered::MaterialData::~MaterialData() { FreeParametersUniformSet(uniformSet); }

// ---- SceneShaderForwardClustered ------------------------------------------------------------------

MaterialStorage::ShaderData *SceneShaderForwardClustered::CreateShaderFunc() {
    std::lock_guard lock(m_SingletonMutex);
    ShaderData *shaderData = new ShaderData(*this);
    return shaderData;
}

MaterialStorage::MaterialData *SceneShaderForwardClustered::CreateMaterialFunc(ShaderData *shader) {
    MaterialData *materialData = new MaterialData;
    materialData->shaderData = shader;
    // update will happen later anyway so do nothing.
    return materialData;
}

SceneShaderForwardClustered::SceneShaderForwardClustered(RenderDevice &device) : m_Device(device) {}

SceneShaderForwardClustered::~SceneShaderForwardClustered() {
    if (m_Device.UniformSetIsValid(m_DefaultTransformsSet)) {
        m_Device.FreeRid(m_DefaultTransformsSet);
    }
    FreeRidIfValid(m_Device, m_DefaultTransformsBuffer);

    // Godot frees its three shaders, then its three materials; Initialize may have stopped before making them all.
    MaterialStorage *materialStorage = m_MaterialStorage;
    if (materialStorage == nullptr) {
        return;
    }
    for (const Core::Rid shader : {m_OverdrawMaterialShader, m_DefaultShader}) {
        if (shader.IsValid()) {
            materialStorage->ShaderFree(shader);
        }
    }
    for (const Core::Rid material : {m_OverdrawMaterial, m_DefaultMaterial}) {
        if (material.IsValid()) {
            materialStorage->MaterialFree(material);
        }
    }
}

SceneShaderForwardClustered::ShaderData *SceneShaderForwardClustered::DefaultShader() const {
    MaterialData *md = DefaultMaterial();
    return md != nullptr ? md->shaderData : nullptr;
}

SceneShaderForwardClustered::MaterialData *SceneShaderForwardClustered::DefaultMaterial() const {
    return static_cast<MaterialData *>(
        m_MaterialStorage->MaterialGetData(m_DefaultMaterial, MaterialStorage::SHADER_TYPE_3D));
}

SceneShaderForwardClustered::MaterialData *SceneShaderForwardClustered::OverdrawMaterial() const {
    return static_cast<MaterialData *>(
        m_MaterialStorage->MaterialGetData(m_OverdrawMaterial, MaterialStorage::SHADER_TYPE_3D));
}

Core::Result<void> SceneShaderForwardClustered::Initialize(MaterialStorage &materialStorage) {
    m_MaterialStorage = &materialStorage;

    const std::optional<ShaderSource> source = LoadSceneShaderSource(kTemplatePath, {});
    if (!source) {
        return Core::Fail("the scene shader's template is not embedded");
    }
    // glsl_builders.py's part, then the ShaderRD class it generates (SceneForwardClusteredShaderRD), initialized with
    // the variants and the defines every variant gets, as RenderForwardClustered does.
    RdShaderCode code;
    ShaderDiagnostic diagnostic;
    if (BuildRdShaderCode(*source, LoadSceneShaderSource, code, diagnostic) != ShaderStatus::Ok) {
        return Core::Fail("the scene shader's template: " + DiagnosticText(diagnostic));
    }
    m_Shader = std::make_unique<GeneratedShaderRd>(m_Device, code);
    m_Shader->Initialize(std::vector<std::string>(std::begin(kVariantDefines), std::end(kVariantDefines)),
                         GeneralDefines());

    materialStorage.ShaderSetDataRequestFunction(MaterialStorage::SHADER_TYPE_3D,
                                                 [this]() { return CreateShaderFunc(); });
    materialStorage.MaterialSetDataRequestFunction(
        MaterialStorage::SHADER_TYPE_3D,
        [this](MaterialStorage::ShaderData *shader) { return CreateMaterialFunc(static_cast<ShaderData *>(shader)); });

    for (const NamedText &row : kRenames) {
        m_Actions.renames[row.name] = row.text;
    }
    for (const NamedText &row : kUsageDefines) {
        m_Actions.usageDefines[row.name] = row.text;
    }
    for (const NamedText &row : kRenderModeDefines) {
        m_Actions.renderModeDefines[row.name] = row.text;
    }
    for (const NamedText &row : kStencilModeDefines) {
        m_Actions.stencilModeDefines[row.name] = row.text;
    }
    m_Actions.baseTextureBindingIndex = kBaseTextureBindingIndex;
    m_Actions.textureLayoutSet = int(kMaterialUniformSet);
    m_Actions.baseUniformString = kBaseUniformString;
    m_Actions.baseVaryingIndex = kBaseVaryingIndex;
    m_Actions.defaultFilter = SL::FILTER_LINEAR_MIPMAP;
    m_Actions.defaultRepeat = SL::REPEAT_ENABLE;
    m_Actions.globalBufferArrayVariable = kGlobalBufferArrayVariable;
    m_Actions.instanceUniformIndexVariable = kInstanceUniformIndexVariable;
    m_Actions.checkMultiviewSamplers = true;
    m_Compiler.Initialize(m_Actions);
    m_Compiler.SetMaterialStorage(&materialStorage);

    {
        // default material and shader
        m_DefaultShader = materialStorage.ShaderAllocate();
        materialStorage.ShaderInitialize(m_DefaultShader);
        // Runic: the path its diagnostics name (Godot gives the default shader none).
        materialStorage.ShaderSetPathHint(m_DefaultShader, std::string(kDefaultShaderPath));
        materialStorage.ShaderSetCode(m_DefaultShader, std::string(kDefaultShaderCode));
        m_DefaultMaterial = materialStorage.MaterialAllocate();
        materialStorage.MaterialInitialize(m_DefaultMaterial);
        materialStorage.MaterialSetShader(m_DefaultMaterial, m_DefaultShader);
        MaterialData *md = DefaultMaterial();
        if (md == nullptr || !md->shaderData->IsValid()) {
            return Core::Fail("the default material: " +
                              (md != nullptr ? DiagnosticText(md->shaderData->diagnostic) : std::string()));
        }
    }

    {
        m_OverdrawMaterialShader = materialStorage.ShaderAllocate();
        materialStorage.ShaderInitialize(m_OverdrawMaterialShader);
        materialStorage.ShaderSetPathHint(m_OverdrawMaterialShader, std::string(kOverdrawShaderPath));
        // Use relatively low opacity so that more "layers" of overlapping objects can be distinguished.
        materialStorage.ShaderSetCode(m_OverdrawMaterialShader, std::string(kOverdrawShaderCode));
        m_OverdrawMaterial = materialStorage.MaterialAllocate();
        materialStorage.MaterialInitialize(m_OverdrawMaterial);
        materialStorage.MaterialSetShader(m_OverdrawMaterial, m_OverdrawMaterialShader);
        MaterialData *md = OverdrawMaterial();
        if (md == nullptr || !md->shaderData->IsValid()) {
            return Core::Fail("the overdraw material: " +
                              (md != nullptr ? DiagnosticText(md->shaderData->diagnostic) : std::string()));
        }
    }

    // Godot's debug shadow splits material comes with step 6, with the render mode its scene shader reads.

    m_DefaultTransformsBuffer = m_Device.StorageBufferCreate(kDefaultTransformsBytes);
    if (!m_DefaultTransformsBuffer) {
        return Core::Fail("the default transforms buffer");
    }
    m_Device.SetResourceName(m_DefaultTransformsBuffer, kDefaultTransformsName);
    Uniform transforms;
    transforms.binding = kTransformsBinding;
    transforms.uniformType = UniformType::StorageBuffer;
    transforms.AppendId(m_DefaultTransformsBuffer);
    m_DefaultTransformsSet = m_Device.UniformSetCreate(
        SpanOfOne(transforms), DefaultShader()->Shader(PIPELINE_VERSION_COLOR_PASS), kTransformsUniformSet);
    if (!m_DefaultTransformsSet) {
        return Core::Fail("the default transforms set");
    }
    return {};
}

} // namespace Runic::Renderer::Detail
