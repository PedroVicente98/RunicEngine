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

#include "RendererSceneShaderSources.hpp"
#include "Storage/TextureStorage.hpp"

#include <filesystem>
#include <format>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kMaterialUniformsName = "material uniforms";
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

// MaterialStorage::ShaderData::blend_mode_to_blend_attachment.
PipelineColorBlendState::Attachment BlendAttachment(SceneShaderForwardClustered::BlendMode mode) {
    using Scene = SceneShaderForwardClustered;
    PipelineColorBlendState::Attachment blend;
    switch (mode) {
    case Scene::BLEND_MODE_MIX:
        blend = {true,         BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha,
                 BlendOp::Add, BlendFactor::One,      BlendFactor::OneMinusSrcAlpha,
                 BlendOp::Add};
        break;
    case Scene::BLEND_MODE_ADD:
        blend = {true,         BlendFactor::SrcAlpha, BlendFactor::One,
                 BlendOp::Add, BlendFactor::SrcAlpha, BlendFactor::One,
                 BlendOp::Add};
        break;
    case Scene::BLEND_MODE_SUB:
        blend = {true,
                 BlendFactor::SrcAlpha,
                 BlendFactor::One,
                 BlendOp::ReverseSubtract,
                 BlendFactor::SrcAlpha,
                 BlendFactor::One,
                 BlendOp::ReverseSubtract};
        break;
    case Scene::BLEND_MODE_MUL:
        blend = {true,         BlendFactor::DstColor, BlendFactor::Zero,
                 BlendOp::Add, BlendFactor::DstAlpha, BlendFactor::Zero,
                 BlendOp::Add};
        break;
    case Scene::BLEND_MODE_ALPHA_TO_COVERAGE:
        blend = {true,         BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha,
                 BlendOp::Add, BlendFactor::One,      BlendFactor::Zero,
                 BlendOp::Add};
        break;
    case Scene::BLEND_MODE_PREMULTIPLIED_ALPHA:
        blend = {true,         BlendFactor::One, BlendFactor::OneMinusSrcAlpha,
                 BlendOp::Add, BlendFactor::One, BlendFactor::OneMinusSrcAlpha,
                 BlendOp::Add};
        break;
    }
    return blend;
}

// The specialization constants' ids (scene_forward_clustered.glsl).
constexpr std::uint32_t kPacked0ConstantId = 0;
constexpr std::uint32_t kPacked1ConstantId = 1;
constexpr std::uint32_t kEmulatePointSizeConstantId = 2;
constexpr std::uint32_t kNoPointSizeEmulation = 0;

constexpr std::uint32_t kDefaultTransformsBytes = 256; // default_vec4_xform_buffer
constexpr std::uint32_t kTransformsBinding = 0;
constexpr std::uint32_t kMaterialUniformBufferBinding = 0;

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

// The scene shader's files, embedded at build time; an include resolves beside its includer.
std::optional<ShaderSource> LoadSceneSource(std::string_view path, std::string_view includer) {
    const std::filesystem::path base = std::filesystem::path(includer).parent_path();
    const std::string wanted = (base / path).lexically_normal().generic_string();
    for (const auto &entry : kSceneShaderSources) {
        if (entry.path == wanted) {
            return ShaderSource{std::string(entry.path), std::string(entry.text)};
        }
    }
    return std::nullopt;
}

std::string DiagnosticText(const ShaderDiagnostic &diagnostic) {
    return std::format("{}:{}: {}", diagnostic.file, diagnostic.line, diagnostic.message);
}

} // namespace

// ---- ShaderData ------------------------------------------------------------------------------------

SceneShaderForwardClustered::ShaderData::~ShaderData() {
    for (auto &[key, pipeline] : m_Pipelines) {
        if (device.RenderPipelineIsValid(pipeline)) {
            device.FreeRid(pipeline);
        }
    }
    if (version.IsValid()) {
        shaderRd.VersionFree(version); // its shaders, and their pipelines with them
    }
}

ShaderId SceneShaderForwardClustered::ShaderData::Shader(PipelineVersion pipelineVersion) const {
    return shaderRd.VersionGetShader(version, pipelineVersion);
}

// uses_alpha_pass, negated: what Stage A draws.
bool SceneShaderForwardClustered::ShaderData::IsOpaque() const {
    const bool hasReadScreenAlpha = usesScreenTexture || usesDepthTexture || usesNormalTexture;
    const bool hasBaseAlpha = (usesAlpha && (!usesAlphaClip || usesAlphaAntialiasing)) || hasReadScreenAlpha;
    const bool hasBlendAlpha = blendMode != BLEND_MODE_MIX && blendMode != BLEND_MODE_ALPHA_TO_COVERAGE;
    const bool noDepthDraw = depthDraw == DEPTH_DRAW_DISABLED;
    const bool noDepthTest = depthTest != DEPTH_TEST_ENABLED;
    return !(hasBaseAlpha || hasBlendAlpha || noDepthDraw || noDepthTest);
}

bool SceneShaderForwardClustered::ShaderData::CastsShadows() const {
    const bool hasReadScreenAlpha = usesScreenTexture || usesDepthTexture || usesNormalTexture;
    const bool hasBaseAlpha = (usesAlpha && (!usesAlphaClip || usesAlphaAntialiasing)) || hasReadScreenAlpha;
    const bool hasBlendAlpha = blendMode != BLEND_MODE_MIX && blendMode != BLEND_MODE_ALPHA_TO_COVERAGE;
    const bool hasAlpha = hasBaseAlpha || hasBlendAlpha;
    return !hasAlpha ||
           (usesDepthPrepassAlpha && !(depthDraw == DEPTH_DRAW_DISABLED || depthTest != DEPTH_TEST_ENABLED));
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
            blend.attachments[kColorAttachment] = BlendAttachment(BlendMode(blendMode));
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

SceneShaderForwardClustered::MaterialData::~MaterialData() {
    if (device.UniformSetIsValid(uniformSet)) {
        device.FreeRid(uniformSet);
    }
    FreeRidIfValid(device, uniformBuffer);
}

bool SceneShaderForwardClustered::MaterialData::Update(const TextureStorage &textures) {
    if (!dirty) {
        return true;
    }
    if (device.UniformSetIsValid(uniformSet)) {
        device.FreeRid(uniformSet);
    }
    uniformSet = {};
    if (shader->uboSize == 0 && shader->textureUniforms.empty()) {
        dirty = false;
        return true; // nothing in set 3
    }
    std::vector<Uniform> uniforms;
    if (shader->uboSize > 0) {
        std::vector<std::byte> data(shader->uboSize);
        MaterialStorage::FillUniformBuffer(shader->uniforms, shader->uboOffsets, parameters, data);
        if (!uniformBuffer) {
            uniformBuffer = device.UniformBufferCreate(shader->uboSize, BytesOf(data));
            if (!uniformBuffer) {
                return false;
            }
            device.SetResourceName(uniformBuffer, kMaterialUniformsName);
        } else if (!device.BufferUpdate(uniformBuffer, kBufferStart, shader->uboSize, data.data())) {
            return false;
        }
        Uniform buffer;
        buffer.binding = kMaterialUniformBufferBinding;
        buffer.uniformType = UniformType::UniformBuffer;
        buffer.AppendId(uniformBuffer);
        uniforms.push_back(buffer);
    }
    const std::vector<std::vector<TextureId>> lists =
        MaterialStorage::UniformTextures(shader->textureUniforms, parameters, textures);
    for (std::size_t k = 0; k < lists.size(); k++) {
        Uniform texture;
        texture.binding = std::uint32_t(kBaseTextureBindingIndex + k);
        texture.uniformType = UniformType::Texture;
        for (const TextureId id : lists[k]) {
            texture.AppendId(id);
        }
        uniforms.push_back(texture);
    }
    uniformSet = device.UniformSetCreate(uniforms, shader->Shader(PIPELINE_VERSION_COLOR_PASS), kMaterialUniformSet);
    dirty = !uniformSet;
    return static_cast<bool>(uniformSet);
}

// ---- SceneShaderForwardClustered ------------------------------------------------------------------

SceneShaderForwardClustered::SceneShaderForwardClustered(RenderDevice &device) : m_Device(device) {}

SceneShaderForwardClustered::~SceneShaderForwardClustered() {
    if (m_Device.UniformSetIsValid(m_DefaultTransformsSet)) {
        m_Device.FreeRid(m_DefaultTransformsSet);
    }
    FreeRidIfValid(m_Device, m_DefaultTransformsBuffer);
    m_OverdrawMaterial.reset();
    m_OverdrawShader.reset();
    m_DefaultMaterial.reset();
    m_DefaultShader.reset();
}

Core::Result<void> SceneShaderForwardClustered::Initialize(const TextureStorage &textures) {
    const std::optional<ShaderSource> source = LoadSceneSource(kTemplatePath, {});
    if (!source) {
        return Core::Fail("the scene shader's template is not embedded");
    }
    // glsl_builders.py's part, then the ShaderRD class it generates (SceneForwardClusteredShaderRD), initialized with
    // the variants and the defines every variant gets, as RenderForwardClustered does.
    RdShaderCode code;
    ShaderDiagnostic diagnostic;
    if (BuildRdShaderCode(*source, LoadSceneSource, code, diagnostic) != ShaderStatus::Ok) {
        return Core::Fail("the scene shader's template: " + DiagnosticText(diagnostic));
    }
    m_Shader = std::make_unique<GeneratedShaderRd>(m_Device, code);
    m_Shader->Initialize(std::vector<std::string>(std::begin(kVariantDefines), std::end(kVariantDefines)),
                         GeneralDefines());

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

    Core::Result<std::shared_ptr<ShaderData>> defaultShader =
        CreateShaderData({std::string(kDefaultShaderPath), std::string(kDefaultShaderCode)});
    if (!defaultShader) {
        return Core::Fail("the default material: " + defaultShader.GetError().message);
    }
    m_DefaultShader = std::move(defaultShader).Value();
    m_DefaultMaterial = std::make_unique<MaterialData>(m_Device);
    m_DefaultMaterial->shader = m_DefaultShader;
    if (!m_DefaultMaterial->Update(textures)) {
        return Core::Fail("the default material's uniform set");
    }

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
        SpanOfOne(transforms), m_DefaultShader->Shader(PIPELINE_VERSION_COLOR_PASS), kTransformsUniformSet);
    if (!m_DefaultTransformsSet) {
        return Core::Fail("the default transforms set");
    }

    Core::Result<std::shared_ptr<ShaderData>> overdrawShader =
        CreateShaderData({std::string(kOverdrawShaderPath), std::string(kOverdrawShaderCode)});
    if (!overdrawShader) {
        return Core::Fail("the overdraw material: " + overdrawShader.GetError().message);
    }
    m_OverdrawShader = std::move(overdrawShader).Value();
    m_OverdrawMaterial = std::make_unique<MaterialData>(m_Device);
    m_OverdrawMaterial->shader = m_OverdrawShader;
    if (!m_OverdrawMaterial->Update(textures)) {
        return Core::Fail("the overdraw material's uniform set");
    }
    return {};
}

Core::Result<std::shared_ptr<SceneShaderForwardClustered::ShaderData>>
SceneShaderForwardClustered::CreateShaderData(const MaterialShaderSource &source) {
    auto data = std::make_shared<ShaderData>(m_Device, *m_Shader);
    ShaderData &d = *data;
    int alphaAntialiasingOff = 0;
    d.alphaAntialiasingMode = alphaAntialiasingOff;

    // set_code's actions: where each render mode and usage lands.
    enum : int { kAlphaToCoverage = 1, kAlphaToCoverageAndOne = 2 };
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
    constexpr int kSet = 1;
    int stencilRead = 0, stencilWrite = 0, stencilWriteDepthFail = 0;
    d.stencilCompare = kStencilAlways;
    ShaderCompiler::IdentifierActions actions;
    actions.renderModeValues = {
        {"blend_add", {&d.blendMode, BLEND_MODE_ADD}},
        {"blend_mix", {&d.blendMode, BLEND_MODE_MIX}},
        {"blend_sub", {&d.blendMode, BLEND_MODE_SUB}},
        {"blend_mul", {&d.blendMode, BLEND_MODE_MUL}},
        {"blend_premul_alpha", {&d.blendMode, BLEND_MODE_PREMULTIPLIED_ALPHA}},
        {"alpha_to_coverage", {&d.alphaAntialiasingMode, kAlphaToCoverage}},
        {"alpha_to_coverage_and_one", {&d.alphaAntialiasingMode, kAlphaToCoverageAndOne}},
        {"depth_draw_never", {&d.depthDraw, DEPTH_DRAW_DISABLED}},
        {"depth_draw_opaque", {&d.depthDraw, DEPTH_DRAW_OPAQUE}},
        {"depth_draw_always", {&d.depthDraw, DEPTH_DRAW_ALWAYS}},
        {"depth_test_disabled", {&d.depthTestDisabled, kSet}},
        {"depth_test_inverted", {&d.depthTestInverted, kSet}},
        {"cull_disabled", {&d.cullMode, CULL_MODE_DISABLED}},
        {"cull_front", {&d.cullMode, CULL_MODE_FRONT}},
        {"cull_back", {&d.cullMode, CULL_MODE_BACK}},
    };
    actions.renderModeFlags = {
        {"unshaded", &d.unshaded},
        {"wireframe", &d.wireframe},
        {"particle_trails", &d.usesParticleTrails},
        {"world_vertex_coords", &d.usesWorldCoordinates},
        {"depth_prepass_alpha", &d.usesDepthPrepassAlpha},
    };
    actions.usageFlagPointers = {
        {"ALPHA", &d.usesAlpha},
        {"ALPHA_SCISSOR_THRESHOLD", &d.usesAlphaClip},
        {"ALPHA_HASH_SCALE", &d.usesAlphaClip},
        {"ALPHA_ANTIALIASING_EDGE", &d.usesAlphaAntialiasing},
        {"ALPHA_TEXTURE_COORDINATE", &d.usesAlphaAntialiasing},
        {"SSS_STRENGTH", &d.usesSss},
        {"SSS_TRANSMITTANCE_DEPTH", &d.usesTransmittance},
        {"DISCARD", &d.usesDiscard},
        {"TIME", &d.usesTime},
        {"ROUGHNESS", &d.usesRoughness},
        {"NORMAL", &d.usesNormal},
        {"NORMAL_MAP", &d.usesNormalMap},
        {"BENT_NORMAL_MAP", &d.usesBentNormalMap},
        {"POINT_SIZE", &d.usesPointSize},
        {"POINT_COORD", &d.usesPointSize},
        {"TANGENT", &d.usesTangent},
        {"BINORMAL", &d.usesTangent},
        {"ANISOTROPY", &d.usesTangent},
        {"ANISOTROPY_FLOW", &d.usesTangent},
    };
    actions.writeFlagPointers = {
        {"MODELVIEW_MATRIX", &d.writesModelviewOrProjection},
        {"PROJECTION_MATRIX", &d.writesModelviewOrProjection},
        {"VERTEX", &d.usesVertex},
        {"POSITION", &d.usesPosition},
        {"TANGENT", &d.writesTangent},
        {"BINORMAL", &d.writesTangent},
        {"Z_CLIP_SCALE", &d.usesZClipScale},
    };
    actions.stencilModeValues = {
        {"read", {&stencilRead, kStencilRead}},
        {"write", {&stencilWrite, kStencilWrite}},
        {"write_depth_fail", {&stencilWriteDepthFail, kStencilWriteDepthFail}},
        {"compare_less", {&d.stencilCompare, kStencilLess}},
        {"compare_equal", {&d.stencilCompare, kStencilEqual}},
        {"compare_less_or_equal", {&d.stencilCompare, kStencilLessOrEqual}},
        {"compare_greater", {&d.stencilCompare, kStencilGreater}},
        {"compare_not_equal", {&d.stencilCompare, kStencilNotEqual}},
        {"compare_greater_or_equal", {&d.stencilCompare, kStencilGreaterOrEqual}},
        {"compare_always", {&d.stencilCompare, kStencilAlways}},
    };
    actions.stencilReference = &d.stencilReference;

    MaterialShaderSpec spec;
    spec.mode = SHADER_SPATIAL;
    spec.source = {source.path, source.code};
    spec.actions = m_Actions;
    MaterialShaderTranslation translation;
    if (TranslateMaterialShader(spec, actions, translation) != ShaderStatus::Ok) {
        return Core::Fail(DiagnosticText(translation.diagnostic));
    }

    d.depthTest = d.depthTestDisabled   ? DEPTH_TEST_DISABLED
                  : d.depthTestInverted ? DEPTH_TEST_ENABLED_INVERTED
                                        : DEPTH_TEST_ENABLED;
    d.usesScreenTexture = translation.code.usesScreenTexture;
    d.usesDepthTexture = translation.code.usesDepthTexture;
    d.usesNormalTexture = translation.code.usesNormalRoughnessTexture;
    d.usesNormal = d.usesNormal || d.usesNormalMap || d.usesBentNormalMap;
    d.usesTangent = d.usesTangent || d.usesNormalMap || d.usesBentNormalMap;
    d.stencilFlags = stencilRead | stencilWrite | stencilWriteDepthFail;
    if (d.alphaAntialiasingMode != alphaAntialiasingOff) {
        d.blendMode = BLEND_MODE_ALPHA_TO_COVERAGE;
    }
    d.uniforms = std::move(translation.uniforms);
    d.textureUniforms = translation.code.textureUniforms;
    d.uboOffsets = translation.code.uniformOffsets;
    d.uboSize = translation.code.uniformTotalSize;

    // ShaderRD's version_set_code; version_is_valid waits for every variant's compile.
    d.version = m_Shader->VersionCreate();
    m_Shader->VersionSetCode(d.version, translation.code.code, translation.code.uniforms,
                             translation.code.stageGlobals[ShaderCompiler::STAGE_VERTEX],
                             translation.code.stageGlobals[ShaderCompiler::STAGE_FRAGMENT], translation.code.defines);
    if (!m_Shader->VersionIsValid(d.version)) {
        return Core::Fail(
            std::format("{}: the scene shader's variants did not compile (the log has the errors)", source.path));
    }
    return data;
}

} // namespace Runic::Renderer::Detail
