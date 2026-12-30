/**************************************************************************/
/*  renderer_scene_render_rd.cpp                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/renderer_scene_render_rd.cpp; rewritten in Runic types.

// Godot's RendererSceneRenderRD: the frame's entry, the render buffers, the compositor effects' callbacks, the post
// process and tonemap, the soft shadow filters and the settings init reads. Contract: RendererSceneRenderRd.hpp.

#include "Scene/RendererSceneRenderRd.hpp"

#include "Device/ErrorChecks.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneMath.hpp"
#include "Shaders/SceneShaderSources.hpp"
#include "Shaders/ShaderIncludeDb.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/RenderSceneDataRd.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/Utilities.hpp"

#include <cmath>
#include <optional>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "scene renderer";

// get_vogel_disk's golden angle, as Godot writes it.
constexpr float kGoldenAngle = 2.4f;
// A Vogel disk point's offset from its index (the middle of its ring).
constexpr float kVogelHalfStep = 0.5f;
// A kernel point is a vec4: x and y are set.
constexpr int kKernelStride = 4;

constexpr std::string_view kTonemapLabel = "Tonemap";

// The project settings init reads (rendering/...), at their defaults unless a comment says otherwise: Runic has no
// project settings yet; these are the project's values.
// rendering/limits/cluster_builder/max_clustered_elements
constexpr std::uint32_t kMaxClusteredElements = 512;
// rendering/camera/depth_of_field: the bokeh shape (hexagon), its quality (low) and no jitter.
constexpr RSE::DOFBokehShape kDofBokehShape = RSE::DOF_BOKEH_HEXAGON;
constexpr RSE::DOFBlurQuality kDofBokehQuality = RSE::DOF_BLUR_QUALITY_LOW;
constexpr bool kDofUseJitter = false;
// rendering/lights_and_shadows/use_physical_light_units
constexpr bool kUsePhysicalLightUnits = false;
// rendering/anti_aliasing/screen_space_roughness_limiter: enabled, its amount and limit.
constexpr bool kScreenSpaceRoughnessLimiterEnabled = true;
constexpr float kScreenSpaceRoughnessLimiterAmount = 0.25f;
constexpr float kScreenSpaceRoughnessLimiterLimit = 0.18f;
// rendering/environment/glow/upscale_mode: 1, bicubic (above 0 means bicubic).
constexpr int kGlowUpscaleMode = 1;
constexpr int kGlowUpscaleModeLinear = 0;
// rendering/lights_and_shadows/positional_shadow/soft_shadow_filter_quality (soft low), and the directional one: hard,
// the value of the project Phase A's first lit scene was compared with (Godot's default is soft low).
constexpr RSE::ShadowQuality kPositionalSoftShadowFilterQuality = RSE::SHADOW_QUALITY_SOFT_LOW;
constexpr RSE::ShadowQuality kDirectionalSoftShadowFilterQuality = RSE::SHADOW_QUALITY_HARD;
// rendering/environment/volumetric_fog: its volume's size and depth, and its filter.
constexpr int kVolumetricFogVolumeSize = 64;
constexpr int kVolumetricFogVolumeDepth = 64;
constexpr bool kVolumetricFogUseFilter = true;
// rendering/environment/fog/use_legacy_blending
constexpr bool kFogUseLegacyBlending = false;
// rendering/textures/decals/filter and rendering/textures/light_projectors/filter
constexpr RSE::DecalFilter kDecalsFilter = RSE::DECAL_FILTER_LINEAR_MIPMAPS;
constexpr RSE::LightProjectorFilter kLightProjectorsFilter = RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS;
// rendering/lightmapping/lightmap_gi/use_bicubic_filter
constexpr bool kLightmapsUseBicubicFilter = true;
// rendering/anti_aliasing/quality/use_debanding
constexpr bool kMaterialUseDebanding = false;
// rendering/scaling_3d/scale
constexpr float kScaling3dScale = 1.0f;
// rendering/reflections/sky_reflections/roughness_layers and texture_array_reflections, which the sky reads in its
// constructor: get_roughness_layers and is_using_radiance_octmap_array read the sky's copies (checkpoint 4).
constexpr int kSkyRoughnessLayers = 8;
constexpr bool kSkyUseOctmapArray = true;

// The shader include files init makes available to users' shaders: Godot's names, and the files they hold.
struct BuiltInInclude {
    std::string_view name;
    std::string_view file;
};
constexpr BuiltInInclude kBuiltInIncludes[] = {
    {"godot/decal_data_inc.glsl", "decal_data_inc.glsl"},
    {"godot/light_data_inc.glsl", "light_data_inc.glsl"},
    {"godot/scene_data_inc.glsl", "scene_data_inc.glsl"},
};

// _render_buffers_post_process_and_tonemap: the smallest target the effects run on.
constexpr int kMinEffectsTargetSize = 8;
// The tonemapper's output range for SDR: 1.0.
constexpr float kSdrMaxValue = 1.0f;
// A view count above one is multiview.
constexpr std::uint32_t kSingleView = 1;

// create_texture's defaults: the render buffers' size, their layers.
const Math::IVec2 kDefaultTextureSize{0, 0};
constexpr std::uint32_t kDefaultTextureLayers = 0;

// The LOD threshold of VIEWPORT_DEBUG_DRAW_DISABLE_LOD: every surface draws its full mesh.
constexpr float kLodDisabledThreshold = 0.0f;
// render_material's exposure normalization.
constexpr float kNoExposureNormalization = 1.0f;
// The tonemapper's intermediate texture (SMAA or a spatial upscaler): its context and name, one mipmap, unique and
// discardable.
constexpr const char *kTonemapperContext = "Tonemapper";
constexpr const char *kDestinationTexture = "destination";
constexpr std::uint32_t kOneMipmap = 1;
constexpr bool kUniqueTexture = true;
constexpr bool kDiscardableTexture = true;

// bake_render_uv2's region starts at the texture's corner.
constexpr int kRegionOrigin = 0;
// A baked image has no mipmaps.
constexpr bool kNoMipmaps = false;
// texture_get_data's layer.
constexpr std::uint32_t kFirstTextureLayer = 0;

} // namespace

void GetVogelDisk(float *kernel, int sampleCount) {
    const float goldenAngle = kGoldenAngle;

    for (int i = 0; i < sampleCount; i++) {
        float r = std::sqrt(float(i) + kVogelHalfStep) / std::sqrt(float(sampleCount));
        float theta = float(i) * goldenAngle;

        kernel[i * kKernelStride] = std::cos(theta) * r;
        kernel[i * kKernelStride + 1] = std::sin(theta) * r;
    }
}

RendererSceneRenderRd::RendererSceneRenderRd(RenderDevice &device, TextureStorage &textureStorage,
                                             MaterialStorage &materialStorage, MeshStorage &meshStorage,
                                             Utilities &utilities, RendererCameraAttributes &cameraAttributes,
                                             FramebufferCacheRd &framebufferCache, std::string renderingMethod)
    : RendererSceneRender(std::move(renderingMethod)), m_Device(device), m_TextureStorage(textureStorage),
      m_MaterialStorage(materialStorage), m_MeshStorage(meshStorage), m_Utilities(utilities),
      m_CameraAttributes(cameraAttributes), m_FramebufferCache(framebufferCache) {}

// The sky API (sky_allocate to sky_bake_panorama) comes with the sky (checkpoint 4, D131).

void RendererSceneRenderRd::EnvironmentGlowSetUseBicubicUpscale(bool enable) { m_GlowBicubicUpscale = enable; }

void RendererSceneRenderRd::EnvironmentSetVolumetricFogVolumeSize(int size, int depth) {
    m_VolumetricFogSize = std::uint32_t(size);
    m_VolumetricFogDepth = std::uint32_t(depth);
}

void RendererSceneRenderRd::EnvironmentSetVolumetricFogFilterActive(bool enable) {
    m_VolumetricFogFilterActive = enable;
}

// environment_set_sdfgi_ray_count, _frames_to_converge and _frames_to_update_light come with GI (checkpoint 4, D131).

Core::Image RendererSceneRenderRd::EnvironmentBakePanorama(Core::Rid env, bool bakeIrradiance,
                                                           const Math::IVec2 &size) {
    RUNIC_ERR_FAIL_COND_V(!env.IsValid(), Core::Image());

    RSE::EnvironmentBG environmentBackground = EnvironmentGetBackground(env);

    if (environmentBackground == RSE::ENV_BG_CAMERA_FEED || environmentBackground == RSE::ENV_BG_CANVAS ||
        environmentBackground == RSE::ENV_BG_KEEP) {
        return Core::Image(); // nothing to bake
    }

    RSE::EnvironmentAmbientSource ambientSource = EnvironmentGetAmbientSource(env);

    bool useAmbientLight = false;
    bool useOctmap = false;
    if (ambientSource == RSE::ENV_AMBIENT_SOURCE_BG &&
        (environmentBackground == RSE::ENV_BG_CLEAR_COLOR || environmentBackground == RSE::ENV_BG_COLOR)) {
        useAmbientLight = true;
    } else {
        useOctmap = (ambientSource == RSE::ENV_AMBIENT_SOURCE_BG && environmentBackground == RSE::ENV_BG_SKY) ||
                    ambientSource == RSE::ENV_AMBIENT_SOURCE_SKY;
        useAmbientLight = useOctmap || ambientSource == RSE::ENV_AMBIENT_SOURCE_COLOR;
    }
    useOctmap = useOctmap || (environmentBackground == RSE::ENV_BG_SKY && EnvironmentGetSky(env).IsValid());

    Color ambientColor;
    float ambientColorSkyMix = 0.0f;
    if (useAmbientLight) {
        ambientColorSkyMix = EnvironmentGetAmbientSkyContribution(env);
        const float ambientEnergy = EnvironmentGetAmbientLightEnergy(env);
        ambientColor = EnvironmentGetAmbientLight(env);
        ambientColor = ambientColor.SrgbToLinear();
        ambientColor.r *= ambientEnergy;
        ambientColor.g *= ambientEnergy;
        ambientColor.b *= ambientEnergy;
    }

    if (useOctmap) {
        // sky_bake_panorama bakes the sky's radiance (checkpoint 4, D131). No Rid is a sky until then, and for one
        // that is not, Godot's sky gives no image, so neither the panorama nor its ambient mix is made.
        (void)bakeIrradiance;
        return Core::Image();
    } else {
        const float bgEnergyMultiplier = EnvironmentGetBgEnergyMultiplier(env);
        Color panoramaColor;
        if (environmentBackground == RSE::ENV_BG_CLEAR_COLOR) {
            const Math::Vec4 clear = m_TextureStorage.GetDefaultClearColor();
            panoramaColor = Color(clear.x, clear.y, clear.z, clear.w);
        } else {
            panoramaColor = EnvironmentGetBgColor(env);
        }
        panoramaColor = panoramaColor.SrgbToLinear();
        panoramaColor.r *= bgEnergyMultiplier;
        panoramaColor.g *= bgEnergyMultiplier;
        panoramaColor.b *= bgEnergyMultiplier;

        if (useAmbientLight) {
            // Color::lerp
            panoramaColor = Color(ambientColor.r + ambientColorSkyMix * (panoramaColor.r - ambientColor.r),
                                  ambientColor.g + ambientColorSkyMix * (panoramaColor.g - ambientColor.g),
                                  ambientColor.b + ambientColorSkyMix * (panoramaColor.b - ambientColor.b),
                                  ambientColor.a + ambientColorSkyMix * (panoramaColor.a - ambientColor.a));
        }

        Core::Result<Core::Image> panorama =
            Core::Image::Create(std::uint32_t(size.x), std::uint32_t(size.y), kNoMipmaps, Core::ImageFormat::Rgbaf);
        RUNIC_ERR_FAIL_COND_V_MSG(!panorama, Core::Image(), "the panorama's image");
        panorama.Value().Fill(Math::Vec4(panoramaColor.r, panoramaColor.g, panoramaColor.b, panoramaColor.a));
        return std::move(panorama).Value();
    }
}

/* REFLECTION PROBE */

FramebufferId RendererSceneRenderRd::ReflectionProbeCreateFramebuffer(TextureId color, TextureId depth) {
    std::vector<TextureId> fb;
    fb.push_back(color);
    fb.push_back(depth);
    return m_Device.FramebufferCreate(fb);
}

/* FOG VOLUME INSTANCE */

// fog_volume_instance_create, _set_transform, _set_active, _get_volume and _get_position come with the fog
// (checkpoint 4, D131).

/* VOXEL GI */

// voxel_gi_instance_create, voxel_gi_instance_set_transform_to_data, voxel_gi_needs_update and voxel_gi_update come
// with GI (checkpoint 4, D131), and _debug_sdfgi_probes with it.

////////////////////////////////
std::shared_ptr<RenderSceneBuffers> RendererSceneRenderRd::RenderBuffersCreate() {
    std::shared_ptr<RenderSceneBuffersRd> rb =
        std::make_shared<RenderSceneBuffersRd>(m_Device.GetRenderingDevice(), m_TextureStorage, m_MaterialStorage);

    rb->SetCanBeStorage(RenderBuffersCanBeStorage());
    rb->SetMaxClusterElements(m_MaxClusterElements);
    rb->SetPreferredDataFormat(RenderBuffersGetPreferredColorFormat());
    // set_vrs, when the device has VRS: the VRS effect comes with checkpoint 5.

    SetupRenderBufferData(rb);

    return rb;
}

bool RendererSceneRenderRd::CompositorEffectsHasFlag(const RenderDataRd *renderData, RSE::CompositorEffectFlags flag,
                                                     RSE::CompositorEffectCallbackType callbackType) {
    RendererCompositorStorage &compStorage = GetCompositorStorage();

    if (!renderData->compositor.IsValid()) {
        return false;
    }

    if (renderData->reflectionProbe.IsValid()) {
        return false;
    }

    RUNIC_ERR_FAIL_COND_V(!compStorage.IsCompositor(renderData->compositor), false);
    std::vector<Core::Rid> reRids =
        compStorage.CompositorGetCompositorEffects(renderData->compositor, callbackType, true);

    for (const Core::Rid &rid : reRids) {
        if (compStorage.CompositorEffectGetFlag(rid, flag)) {
            return true;
        }
    }

    return false;
}

bool RendererSceneRenderRd::HasCompositorEffect(RSE::CompositorEffectCallbackType callbackType,
                                                const RenderDataRd *renderData) {
    RendererCompositorStorage &compStorage = GetCompositorStorage();

    if (!renderData->compositor.IsValid()) {
        return false;
    }

    if (renderData->reflectionProbe.IsValid()) {
        return false;
    }

    RUNIC_ERR_FAIL_COND_V(!compStorage.IsCompositor(renderData->compositor), false);

    std::vector<Core::Rid> effects =
        compStorage.CompositorGetCompositorEffects(renderData->compositor, callbackType, true);

    return effects.size() > 0;
}

void RendererSceneRenderRd::ProcessCompositorEffects(RSE::CompositorEffectCallbackType callbackType,
                                                     const RenderDataRd *renderData) {
    RendererCompositorStorage &compStorage = GetCompositorStorage();

    if (!renderData->compositor.IsValid()) {
        return;
    }

    if (renderData->reflectionProbe.IsValid()) {
        return;
    }

    RUNIC_ERR_FAIL_COND(!compStorage.IsCompositor(renderData->compositor));

    std::vector<Core::Rid> reRids =
        compStorage.CompositorGetCompositorEffects(renderData->compositor, callbackType, true);

    for (const Core::Rid &rid : reRids) {
        CompositorEffectCallback callback = compStorage.CompositorEffectGetCallback(rid);
        if (callback) {
            callback(callbackType, renderData);
        }
    }
}

void RendererSceneRenderRd::RenderBuffersEnsureScreenTexture(const RenderDataRd *renderData) {
    const std::shared_ptr<RenderSceneBuffersRd> &rb = renderData->renderBuffers;
    RUNIC_ERR_FAIL_COND(!rb);

    if (!rb->HasInternalTexture()) {
        // We're likely rendering reflection probes where we can't use our backbuffers.
        return;
    }

    bool canUseStorage = RenderBuffersCanBeStorage();
    Math::IVec2 size = rb->GetInternalSize();

    // When upscaling, the blur texture needs to be at the target size for post-processing to work. We prefer to use a
    // dedicated backbuffer copy texture instead if the blur texture is not an option so shader effects work correctly.
    Math::IVec2 targetSize = rb->GetTargetSize();
    bool internalSizeMatches = (size.x == targetSize.x) && (size.y == targetSize.y);
    bool reuseBlurTexture = !rb->HasUpscaledTexture() || internalSizeMatches;
    if (reuseBlurTexture) {
        rb->AllocateBlurTextures();
    } else {
        if (!rb->HasTexture(kRbScopeBuffers, kRbTexBackColor)) {
            std::uint32_t usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanCopyTo);
            usageBits |= canUseStorage ? TextureUsageBits(TextureUsage::Storage)
                                       : TextureUsageBits(TextureUsage::ColorAttachment);
            // This needs to have mipmaps if any shader needs textureLod to work on screen_texture
            std::uint32_t mipmapsRequired =
                Core::RequiredMipmaps(std::uint32_t(size.x), std::uint32_t(size.y), Core::ImageFormat::Rgbah);
            rb->CreateTexture(kRbScopeBuffers, kRbTexBackColor, rb->GetBaseDataFormat(), usageBits,
                              TextureSamples::Samples1, kDefaultTextureSize, kDefaultTextureLayers, mipmapsRequired);
        }
    }
}

// _render_buffers_copy_screen_texture copies the color into the screen texture's mipmaps with the copy effects: it
// comes with them (checkpoint 5); the frame names it where it is called.

void RendererSceneRenderRd::RenderBuffersEnsureDepthTexture(const RenderDataRd *renderData) {
    const std::shared_ptr<RenderSceneBuffersRd> &rb = renderData->renderBuffers;
    RUNIC_ERR_FAIL_COND(!rb);

    if (!rb->HasDepthTexture()) {
        // We're likely rendering reflection probes where we can't use our backbuffers.
        return;
    }

    // Note, this only creates our back depth texture if we haven't already created it.
    std::uint32_t usageBits = TextureUsageBits(TextureUsage::Sampling);
    usageBits |= TextureUsageBits(TextureUsage::CanCopyTo | TextureUsage::Storage);
    // Set this as color attachment because we're copying data into it, it's not actually used as a depth buffer
    usageBits |= TextureUsageBits(TextureUsage::ColorAttachment);

    rb->CreateTexture(kRbScopeBuffers, kRbTexBackDepth, DataFormat::R32Sfloat, usageBits, TextureSamples::Samples1);
}

// _render_buffers_copy_depth_texture copies the depth with the copy and resolve effects: it comes with them
// (checkpoint 5); the frame names it where it is called.

void RendererSceneRenderRd::RenderBuffersPostProcessAndTonemap(const RenderDataRd *renderData, bool useMsaa) {
    TextureStorage *textureStorage = &m_TextureStorage;

    RUNIC_ERR_FAIL_NULL(renderData);

    const std::shared_ptr<RenderSceneBuffersRd> &rb = renderData->renderBuffers;
    RUNIC_ERR_FAIL_COND(!rb);

    RUNIC_ERR_FAIL_COND_MSG(renderData->reflectionProbe.IsValid(),
                            "Post processes should not be applied on reflection probes.");

    // Glow, auto exposure and DoF (if enabled).

    Math::IVec2 targetSize = rb->GetTargetSize();
    // FIXME I think this should check internal size, we do all our post processing at this size...
    bool canUseEffects = targetSize.x >= kMinEffectsTargetSize && targetSize.y >= kMinEffectsTargetSize;
    canUseEffects &= DebugDrawCanUseEffects(m_DebugDraw);
    bool canUseStorage = RenderBuffersCanBeStorage();

    RSE::ViewportScaling3DMode scaleMode = rb->GetScaling3dMode();
    bool useUpscaledTexture = rb->HasUpscaledTexture() && (scaleMode == RSE::VIEWPORT_SCALING_3D_MODE_FSR2 ||
                                                           scaleMode == RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL);
    // The spatial upscalers (FSR, checkpoint 5; MetalFX's, METAL_ENABLED, not taken) come with their effects: until
    // then there is none.
    const bool hasSpatialUpscaler = false;

    bool useFxaa = rb->GetScreenSpaceAa() == RSE::VIEWPORT_SCREEN_SPACE_AA_FXAA;
    // smaa: the SMAA effect comes with checkpoint 5; until then there is none, as when Godot has no SMAA effect.
    bool useSmaa = false;
    // If doing bilinear or nearest scaling + FXAA / SMAA, the framebuffer must be scaled in a framebuffer copy after AA
    // is applied.
    bool usingScalingPass =
        hasSpatialUpscaler || ((useFxaa || useSmaa) && (scaleMode == RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR ||
                                                        scaleMode == RSE::VIEWPORT_SCALING_3D_MODE_NEAREST));

    Core::Rid renderTarget = rb->GetRenderTarget();
    TextureId colorTexture = useUpscaledTexture ? rb->GetUpscaledTexture() : rb->GetInternalTexture();
    Math::IVec2 colorSize = useUpscaledTexture ? targetSize : rb->GetInternalSize();

    bool destIsMsaa2d = rb->GetViewCount() == kSingleView &&
                        textureStorage->RenderTargetGetMsaa(renderTarget) != RSE::VIEWPORT_MSAA_DISABLED;

    bool usingDof = m_CameraAttributes.CameraAttributesUsesDof(renderData->cameraAttributes);

    if (usingDof && renderData->transparentBg) {
        if (!m_WarnedDofTransparentBackground) {
            m_WarnedDofTransparentBackground = true;
            RUNIC_WARN_PRINT("Depth of field is not supported in viewports with a transparent background. Disabling "
                             "DoF in transparent viewport.");
        }
        usingDof = false;
    }

    // The depth of field (bokeh_dof's compute and raster versions) comes with the bokeh DOF effect (checkpoint 5).
    (void)usingDof;
    (void)useMsaa;

    float autoExposureScale = 1.0f;

    // The auto exposure (luminance's reduction, and the redraw it requests) comes with the luminance effect
    // (checkpoint 5).

    // The glow (the blur textures' mipmaps, gaussian_glow and its mobile version) comes with the copy effects
    // (checkpoint 5).

    {
        RUNIC_RENDER_TIMESTAMP(m_Utilities, kTonemapLabel);
        m_Device.DrawCommandBeginLabel(kTonemapLabel);

        ToneMapper::TonemapSettings tonemap;

        bool usingHdr = textureStorage->RenderTargetIsUsingHdr(renderTarget);

        // luminance->get_current_luminance_buffer: the luminance effect comes with checkpoint 5; until then there is no
        // luminance buffer (an empty RID, as Godot's gives without an auto exposure buffer).
        tonemap.exposureTexture = TextureId();
        if (canUseEffects && m_CameraAttributes.CameraAttributesUsesAutoExposure(renderData->cameraAttributes) &&
            tonemap.exposureTexture.IsValid()) {
            tonemap.useAutoExposure = true;
            tonemap.autoExposureScale = autoExposureScale;
        } else {
            tonemap.exposureTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
        }

        // The glow's settings read the blur textures the glow fills (the copy effects, checkpoint 5): until then the
        // tonemapper is given no glow, as when the environment has none.
        tonemap.glowTexture = textureStorage->TextureRdGetDefault(
            rb->GetViewCount() > kSingleView ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                             : TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        tonemap.glowMap = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);

        tonemap.useFxaa = useFxaa;
        tonemap.textureSize = Math::IVec2(colorSize.x, colorSize.y);

        if (renderData->environment.IsValid()) {
            // When we are using RGB10A2 render buffer format, our scene
            // is limited to a maximum of 2.0. In this case we should limit
            // the max white of tonemappers, specifically AgX which defaults
            // to a high white value.
            bool limitAgxWhite = rb->GetBaseDataFormat() == DataFormat::A2B10G10R10UnormPack32;

            // When using HDR 2D, we use the parent window's output max value.
            // Otherwise, we're tonemapping to an SDR low bit depth buffer, so
            // we need to use SDR range with a max value of 1.0.
            float maxValue = usingHdr ? renderData->windowOutputMaxValue : kSdrMaxValue;

            tonemap.tonemapMode = EnvironmentGetToneMapper(renderData->environment);
            RendererEnvironmentStorage::TonemapParameters params =
                EnvironmentGetTonemapParameters(renderData->environment, limitAgxWhite, maxValue);
            tonemap.tonemapperParams[0] = params.tonemapperParams[0];
            tonemap.tonemapperParams[1] = params.tonemapperParams[1];
            tonemap.tonemapperParams[2] = params.tonemapperParams[2];
            tonemap.tonemapperParams[3] = params.tonemapperParams[3];
            tonemap.white = EnvironmentGetWhite(renderData->environment, limitAgxWhite, maxValue);
            tonemap.exposure = EnvironmentGetExposure(renderData->environment);
            tonemap.maxValue = maxValue;
        }

        tonemap.useColorCorrection = false;
        tonemap.use1dColorCorrection = false;
        tonemap.colorCorrectionTexture =
            textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
        tonemap.convertToSrgb = !usingHdr;

        if (canUseEffects && renderData->environment.IsValid()) {
            tonemap.useBcs = EnvironmentGetAdjustmentsEnabled(renderData->environment);
            tonemap.brightness = EnvironmentGetAdjustmentsBrightness(renderData->environment);
            tonemap.contrast = EnvironmentGetAdjustmentsContrast(renderData->environment);
            tonemap.saturation = EnvironmentGetAdjustmentsSaturation(renderData->environment);
            if (EnvironmentGetAdjustmentsEnabled(renderData->environment) &&
                EnvironmentGetColorCorrection(renderData->environment).IsValid()) {
                tonemap.useColorCorrection = true;
                tonemap.use1dColorCorrection = EnvironmentGetUse1dColorCorrection(renderData->environment);
                tonemap.colorCorrectionTexture = textureStorage->TextureGetRdTexture(
                    EnvironmentGetColorCorrection(renderData->environment), !tonemap.convertToSrgb);
            }
        }

        tonemap.luminanceMultiplier = rb->GetLuminanceMultiplier();
        tonemap.viewCount = rb->GetViewCount();

        FramebufferId destFb;
        if (usingScalingPass || useSmaa) {
            // If we use a spatial upscaler to upscale or SMAA to antialias we need to write our result into an
            // intermediate buffer. Note that this is cached so we only create the texture the first time.
            DataFormat destFbFormat = rb->GetBaseDataFormat();
            TextureId destTexture = rb->CreateTexture(
                kTonemapperContext, kDestinationTexture, destFbFormat,
                TextureUsageBits(TextureUsage::Sampling | TextureUsage::Storage | TextureUsage::ColorAttachment),
                TextureSamples::Samples1, colorSize, kDefaultTextureLayers, kOneMipmap, kUniqueTexture,
                kDiscardableTexture);
            destFb = m_FramebufferCache.GetCacheMultiview(rb->GetViewCount(), destTexture);
            tonemap.destTextureSize = colorSize;
        } else {
            // If we do a nearest or bilinear upscale, we just render into our render target and our shader will upscale
            // automatically. Target size in this case is lying as we never get our real target size communicated. Bit
            // nasty but...

            if (destIsMsaa2d) {
                destFb = m_FramebufferCache.GetCache(textureStorage->RenderTargetGetRdTextureMsaa(renderTarget));
                textureStorage->RenderTargetSetMsaaNeedsResolve(renderTarget, true); // Make sure this gets resolved.
            } else {
                destFb = textureStorage->RenderTargetGetRdFramebuffer(renderTarget);
            }

            tonemap.destTextureSize = textureStorage->RenderTargetGetSize(renderTarget);
            tonemap.bilinearFiltering = scaleMode != RSE::VIEWPORT_SCALING_3D_MODE_NEAREST;
        }

        tonemap.debandingMode = ToneMapper::TonemapSettings::DEBANDING_MODE_DISABLED;
        if (rb->GetUseDebanding() && !usingHdr) {
            if (useSmaa) {
                // SMAA will apply 8-bit debanding.
                if (!canUseStorage) {
                    // When can_use_storage is false, the intermediate destination buffer will be 10 bit, so
                    // additional tonemap debanding is needed.
                    // This stage of debanding is especially needed for glow effects.
                    tonemap.debandingMode = ToneMapper::TonemapSettings::DEBANDING_MODE_10_BIT;
                }
            } else {
                // The final destination buffer of this viewport will be 8-bit integer, so match that format.
                tonemap.debandingMode = ToneMapper::TonemapSettings::DEBANDING_MODE_8_BIT;
            }
        }

        if (canUseStorage) {
            m_ToneMapper->Tonemapper(colorTexture, destFb, tonemap);
        } else {
            // tonemapper_mobile is the mobile renderer's (the parity table's Mobile row).
        }

        m_Device.DrawCommandEndLabel();
    }

    // SMAA (its effect, checkpoint 5) and the scaling pass (the spatial upscalers and the copy effects'
    // copy_to_fb_rect, checkpoint 5) come with their effects.

    textureStorage->RenderTargetDisableClearRequest(renderTarget);
}

// _post_process_subpass is the mobile renderer's (the parity table's Mobile row).

void RendererSceneRenderRd::DisableClearRequest(const RenderDataRd *renderData) {
    RUNIC_ERR_FAIL_COND(!renderData->renderBuffers);

    TextureStorage *textureStorage = &m_TextureStorage;
    textureStorage->RenderTargetDisableClearRequest(renderData->renderBuffers->GetRenderTarget());
}

bool RendererSceneRenderRd::DebugDrawCanUseEffects(RSE::ViewportDebugDraw debugDraw) {
    bool canUseEffects = true;
    switch (debugDraw) {
    // No debug draw, use camera effects
    case RSE::VIEWPORT_DEBUG_DRAW_DISABLED:
        canUseEffects = true;
        break;
    // Modes that completely override rendering to draw debug information should disable camera effects.
    case RSE::VIEWPORT_DEBUG_DRAW_UNSHADED:
    case RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW:
    case RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME:
    case RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_ALBEDO:
    case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_OMNI_LIGHTS:
    case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_SPOT_LIGHTS:
    case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_AREA_LIGHTS:
    case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_DECALS:
    case RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_REFLECTION_PROBES:
    case RSE::VIEWPORT_DEBUG_DRAW_INTERNAL_BUFFER:
        canUseEffects = false;
        break;
    // Modes that draws information over part of the viewport needs camera effects because we see partially the normal
    // draw mode.
    case RSE::VIEWPORT_DEBUG_DRAW_SHADOW_ATLAS:
    case RSE::VIEWPORT_DEBUG_DRAW_DIRECTIONAL_SHADOW_ATLAS:
    case RSE::VIEWPORT_DEBUG_DRAW_DECAL_ATLAS:
    case RSE::VIEWPORT_DEBUG_DRAW_AREA_LIGHT_ATLAS:
    case RSE::VIEWPORT_DEBUG_DRAW_MOTION_VECTORS:
    // Modes that draws a buffer over viewport needs camera effects because if the buffer is not available it will be
    // equivalent to normal draw mode.
    case RSE::VIEWPORT_DEBUG_DRAW_NORMAL_BUFFER:
    case RSE::VIEWPORT_DEBUG_DRAW_SSAO:
    case RSE::VIEWPORT_DEBUG_DRAW_SSIL:
    case RSE::VIEWPORT_DEBUG_DRAW_SDFGI:
    case RSE::VIEWPORT_DEBUG_DRAW_GI_BUFFER:
    case RSE::VIEWPORT_DEBUG_DRAW_OCCLUDERS:
        canUseEffects = true;
        break;
    // Other debug draw modes keep camera effects.
    case RSE::VIEWPORT_DEBUG_DRAW_LIGHTING:
    case RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_LIGHTING:
    case RSE::VIEWPORT_DEBUG_DRAW_VOXEL_GI_EMISSION:
    case RSE::VIEWPORT_DEBUG_DRAW_SCENE_LUMINANCE:
    case RSE::VIEWPORT_DEBUG_DRAW_PSSM_SPLITS:
    case RSE::VIEWPORT_DEBUG_DRAW_SDFGI_PROBES:
    case RSE::VIEWPORT_DEBUG_DRAW_DISABLE_LOD:
        canUseEffects = true;
        break;
    default:
        break;
    }

    return canUseEffects;
}

// _render_buffers_debug_draw draws the shadow atlases, the decal and area light atlases, the luminance, the internal
// and normal buffers, the occluders and the motion vectors with the copy and debug effects: it comes with them
// (checkpoint 5); the frame names it where it is called.

// render_buffers_get_default_voxel_gi_buffer is GI's (checkpoint 4).

DataFormat RendererSceneRenderRd::RenderBuffersGetPreferredColorFormat() { return DataFormat::R16G16B16A16Sfloat; }

bool RendererSceneRenderRd::RenderBuffersCanBeStorage() { return true; }

// gi_set_use_half_resolution is GI's (checkpoint 4, D131).

void RendererSceneRenderRd::PositionalSoftShadowFilterSetQuality(RSE::ShadowQuality quality) {
    RUNIC_ERR_FAIL_INDEX_MSG(quality, RSE::SHADOW_QUALITY_MAX,
                             "Shadow quality too high, please see RenderingServer's ShadowQuality enum");

    if (m_ShadowsQuality != quality) {
        m_ShadowsQuality = quality;

        switch (m_ShadowsQuality) {
        case RSE::SHADOW_QUALITY_HARD: {
            m_PenumbraShadowSamples = 4;
            m_SoftShadowSamples = 0;
            m_ShadowsQualityRadius = 1.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_VERY_LOW: {
            m_PenumbraShadowSamples = 4;
            m_SoftShadowSamples = 1;
            m_ShadowsQualityRadius = 1.5f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_LOW: {
            m_PenumbraShadowSamples = 8;
            m_SoftShadowSamples = 4;
            m_ShadowsQualityRadius = 2.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_MEDIUM: {
            m_PenumbraShadowSamples = 12;
            m_SoftShadowSamples = 8;
            m_ShadowsQualityRadius = 2.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_HIGH: {
            m_PenumbraShadowSamples = 24;
            m_SoftShadowSamples = 16;
            m_ShadowsQualityRadius = 3.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_ULTRA: {
            m_PenumbraShadowSamples = 32;
            m_SoftShadowSamples = 32;
            m_ShadowsQualityRadius = 4.0f;
        } break;
        case RSE::SHADOW_QUALITY_MAX:
            break;
        }
        GetVogelDisk(m_PenumbraShadowKernel.get(), m_PenumbraShadowSamples);
        GetVogelDisk(m_SoftShadowKernel.get(), m_SoftShadowSamples);
    }

    UpdateShaderQualitySettings();
}

void RendererSceneRenderRd::DirectionalSoftShadowFilterSetQuality(RSE::ShadowQuality quality) {
    RUNIC_ERR_FAIL_INDEX_MSG(quality, RSE::SHADOW_QUALITY_MAX,
                             "Shadow quality too high, please see RenderingServer's ShadowQuality enum");

    if (m_DirectionalShadowQuality != quality) {
        m_DirectionalShadowQuality = quality;

        switch (m_DirectionalShadowQuality) {
        case RSE::SHADOW_QUALITY_HARD: {
            m_DirectionalPenumbraShadowSamples = 4;
            m_DirectionalSoftShadowSamples = 0;
            m_DirectionalShadowQualityRadius = 1.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_VERY_LOW: {
            m_DirectionalPenumbraShadowSamples = 4;
            m_DirectionalSoftShadowSamples = 1;
            m_DirectionalShadowQualityRadius = 1.5f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_LOW: {
            m_DirectionalPenumbraShadowSamples = 8;
            m_DirectionalSoftShadowSamples = 4;
            m_DirectionalShadowQualityRadius = 2.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_MEDIUM: {
            m_DirectionalPenumbraShadowSamples = 12;
            m_DirectionalSoftShadowSamples = 8;
            m_DirectionalShadowQualityRadius = 2.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_HIGH: {
            m_DirectionalPenumbraShadowSamples = 24;
            m_DirectionalSoftShadowSamples = 16;
            m_DirectionalShadowQualityRadius = 3.0f;
        } break;
        case RSE::SHADOW_QUALITY_SOFT_ULTRA: {
            m_DirectionalPenumbraShadowSamples = 32;
            m_DirectionalSoftShadowSamples = 32;
            m_DirectionalShadowQualityRadius = 4.0f;
        } break;
        case RSE::SHADOW_QUALITY_MAX:
            break;
        }
        GetVogelDisk(m_DirectionalPenumbraShadowKernel.get(), m_DirectionalPenumbraShadowSamples);
        GetVogelDisk(m_DirectionalSoftShadowKernel.get(), m_DirectionalSoftShadowSamples);
    }

    UpdateShaderQualitySettings();
}

void RendererSceneRenderRd::DecalsSetFilter(RSE::DecalFilter filter) {
    if (m_DecalsFilter == filter) {
        return;
    }
    m_DecalsFilter = filter;
    UpdateShaderQualitySettings();
}
void RendererSceneRenderRd::LightProjectorsSetFilter(RSE::LightProjectorFilter filter) {
    if (m_LightProjectorsFilter == filter) {
        return;
    }
    m_LightProjectorsFilter = filter;
    UpdateShaderQualitySettings();
}

void RendererSceneRenderRd::LightmapsSetBicubicFilter(bool enable) {
    if (m_LightmapFilterBicubic == enable) {
        return;
    }
    m_LightmapFilterBicubic = enable;
    UpdateShaderQualitySettings();
}

void RendererSceneRenderRd::MaterialSetUseDebanding(bool enable) {
    m_MaterialUseDebanding = enable;
    UpdateShaderQualitySettings();
}

// sky.roughness_layers and sky.sky_use_octmap_array: the sky reads them from the project settings in its constructor
// (checkpoint 4); until then the project settings themselves.
int RendererSceneRenderRd::GetRoughnessLayers() const { return kSkyRoughnessLayers; }

bool RendererSceneRenderRd::IsUsingRadianceOctmapArray() const { return kSkyUseOctmapArray; }

// _update_vrs comes with the VRS effect (checkpoint 5).

bool RendererSceneRenderRd::NeedsPostPrepassRender(RenderDataRd *renderData, bool /*useGi*/) {
    if (renderData->renderBuffers) {
        if (renderData->renderBuffers->HasCustomData(kRbScopeSdfgi)) {
            return true;
        }
    }
    return false;
}

// _post_prepass_render updates the SDFGI's probes (GI, checkpoint 4): no render buffers have SDFGI's data until then.
void RendererSceneRenderRd::PostPrepassRender(RenderDataRd *renderData, bool useGi) {
    if (renderData->renderBuffers && useGi) {
        if (!renderData->renderBuffers->HasCustomData(kRbScopeSdfgi)) {
            return;
        }

        // sdfgi->update_probes comes with GI (checkpoint 4).
    }
}

void RendererSceneRenderRd::RenderScene(
    const std::shared_ptr<RenderSceneBuffers> &renderBuffers, const CameraData *cameraData,
    const CameraData *prevCameraData, const std::vector<RenderGeometryInstance *> &instances,
    const std::vector<Core::Rid> &lights, const std::vector<Core::Rid> &reflectionProbes,
    const std::vector<Core::Rid> &voxelGiInstances, const std::vector<Core::Rid> &decals,
    const std::vector<Core::Rid> &lightmaps, const std::vector<Core::Rid> &fogVolumes, Core::Rid environment,
    Core::Rid cameraAttributes, Core::Rid compositor, Core::Rid shadowAtlas, Core::Rid occluderDebugTex,
    Core::Rid reflectionAtlas, Core::Rid reflectionProbe, int reflectionProbePass, float screenMeshLodThreshold,
    const RenderShadowData *renderShadows, int renderShadowCount, const RenderSDFGIData *renderSdfgiRegions,
    int renderSdfgiRegionCount, float windowOutputMaxValue, const RenderSDFGIUpdateData *sdfgiUpdateData,
    RenderingServerTypes::RenderInfo *renderInfo) {
    TextureStorage *textureStorage = &m_TextureStorage;

    // getting this here now so we can direct call a bunch of things more easily
    RUNIC_ERR_FAIL_COND(!renderBuffers);
    std::shared_ptr<RenderSceneBuffersRd> rb = std::dynamic_pointer_cast<RenderSceneBuffersRd>(renderBuffers);
    RUNIC_ERR_FAIL_COND(!rb);

    // View count of our render target must match our camera data.
    RUNIC_ERR_FAIL_COND_MSG(rb->GetViewCount() != cameraData->viewCount,
                            "The current camera doesn't match the view count of the viewport. Please make sure the "
                            "correct camera is used or is set to current.");

    // setup scene data
    RenderSceneDataRd sceneData;
    {
        // Our first camera is used by default
        sceneData.camTransform = cameraData->mainTransform;
        sceneData.camProjection = cameraData->mainProjection;
        sceneData.camOrthogonal = cameraData->isOrthogonal;
        sceneData.cameraVisibleLayers = cameraData->visibleLayers;
        sceneData.taaJitter = cameraData->taaJitter;
        sceneData.taaFrameCount = cameraData->taaFrameCount;
        sceneData.mainCamTransform = cameraData->mainTransform;
        sceneData.flipY = !reflectionProbe.IsValid();

        sceneData.viewCount = cameraData->viewCount;
        for (std::uint32_t v = 0; v < cameraData->viewCount; v++) {
            sceneData.viewEyeOffset[v] = Math::Vec3(cameraData->viewOffset[v][3]);
            sceneData.viewProjection[v] = cameraData->viewProjection[v];
        }

        sceneData.prevCamTransform = prevCameraData->mainTransform;
        sceneData.prevCamProjection = prevCameraData->mainProjection;
        sceneData.prevTaaJitter = prevCameraData->taaJitter;

        for (std::uint32_t v = 0; v < cameraData->viewCount; v++) {
            sceneData.prevViewProjection[v] = prevCameraData->viewProjection[v];
        }

        sceneData.zNear = ZNear(cameraData->mainProjection);
        sceneData.zFar = ZFar(cameraData->mainProjection);

        // this should be the same for all cameras..
        const float lodDistanceMultiplier = LodMultiplier(cameraData->mainProjection);

        // Also, take into account resolution scaling for the multiplier, since we have more leeway with quality
        // degradation visibility. Conversely, allow upwards scaling, too, for increased mesh detail at high res.
        const float scaling3dScale = kScaling3dScale;
        sceneData.lodDistanceMultiplier = lodDistanceMultiplier * (1.0f / scaling3dScale);

        if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_DISABLE_LOD) {
            sceneData.screenMeshLodThreshold = kLodDisabledThreshold;
        } else {
            sceneData.screenMeshLodThreshold = screenMeshLodThreshold;
        }

        // The positional shadow atlas's size comes with the light storage (checkpoint 3): no shadow atlas exists
        // until then.
        (void)shadowAtlas;
        {
            // light_storage->directional_shadow_get_size: Phase A's directional shadow atlas stands for the light
            // storage's until checkpoint 3.
            int directionalShadowSize = int(SceneCull::kDirectionalShadowSize);
            sceneData.directionalShadowPixelSize.x = 1.0f / float(directionalShadowSize);
            sceneData.directionalShadowPixelSize.y = 1.0f / float(directionalShadowSize);
        }

        // An environment's sky gives the radiance's pixel and border sizes: the sky comes with checkpoint 4, and no Rid
        // is a sky until then.

        // The reflection atlas's border comes with the light storage (checkpoint 3): no reflection atlas exists until
        // then.

        sceneData.time = float(m_Time);
        sceneData.timeStep = float(m_TimeStep);
    }

    // assign render data
    RenderDataRd renderData;
    {
        renderData.renderBuffers = rb;
        renderData.sceneData = &sceneData;

        renderData.instances = &instances;
        renderData.lights = &lights;
        renderData.reflectionProbes = &reflectionProbes;
        renderData.voxelGiInstances = &voxelGiInstances;
        renderData.decals = &decals;
        renderData.lightmaps = &lightmaps;
        renderData.fogVolumes = &fogVolumes;
        renderData.environment = environment;
        renderData.compositor = compositor;
        renderData.cameraAttributes = cameraAttributes;
        renderData.shadowAtlas = shadowAtlas;
        renderData.occluderDebugTex = occluderDebugTex;
        renderData.reflectionAtlas = reflectionAtlas;
        renderData.reflectionProbe = reflectionProbe;
        renderData.reflectionProbePass = reflectionProbePass;

        renderData.renderShadows = renderShadows;
        renderData.renderShadowCount = renderShadowCount;
        renderData.renderSdfgiRegions = renderSdfgiRegions;
        renderData.renderSdfgiRegionCount = renderSdfgiRegionCount;
        renderData.sdfgiUpdateData = sdfgiUpdateData;
        renderData.windowOutputMaxValue = windowOutputMaxValue;

        renderData.renderInfo = renderInfo;

        if (renderBuffers && !reflectionProbe.IsValid()) {
            renderData.transparentBg = textureStorage->RenderTargetGetTransparent(rb->GetRenderTarget());
            renderData.renderRegion = textureStorage->RenderTargetGetRenderRegion(rb->GetRenderTarget());
        }
    }

    const std::vector<Core::Rid> empty;

    if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_UNSHADED ||
        GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW) {
        renderData.lights = &empty;
        renderData.reflectionProbes = &empty;
        renderData.voxelGiInstances = &empty;
        renderData.lightmaps = &empty;
    }

    if (GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_UNSHADED ||
        GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW ||
        GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_LIGHTING ||
        GetDebugDrawMode() == RSE::VIEWPORT_DEBUG_DRAW_PSSM_SPLITS) {
        renderData.decals = &empty;
    }

    Color clearColor;
    if (renderBuffers && !reflectionProbe.IsValid()) {
        const Math::Vec4 c = textureStorage->RenderTargetGetClearRequestColor(rb->GetRenderTarget());
        clearColor = Color(c.x, c.y, c.z, c.w);
    } else {
        const Math::Vec4 c = textureStorage->GetDefaultClearColor();
        clearColor = Color(c.x, c.y, c.z, c.w);
    }

    // calls _pre_opaque_render between depth pre-pass and opaque pass
    RenderSceneInternal(&renderData, clearColor);
}

void RendererSceneRenderRd::RenderMaterial(const Math::Mat4 &camTransform, const Math::Mat4 &camProjection,
                                           bool camOrthogonal, const std::vector<RenderGeometryInstance *> &instances,
                                           Core::Rid framebuffer, const Math::Rect2i &region) {
    RenderMaterialInternal(camTransform, camProjection, camOrthogonal, instances, FramebufferId(framebuffer), region,
                           kNoExposureNormalization);
}

// render_particle_collider_heightfield comes with the particles storage (checkpoint 6, D131).

bool RendererSceneRenderRd::Free(Core::Rid rid) {
    if (IsEnvironment(rid)) {
        EnvironmentFree(rid);
    } else if (IsCompositor(rid)) {
        CompositorFree(rid);
    } else if (IsCompositorEffect(rid)) {
        CompositorEffectFree(rid);
    } else if (m_CameraAttributes.OwnsCameraAttributes(rid)) {
        m_CameraAttributes.CameraAttributesFree(rid);
    } else {
        // A voxel GI instance (GI), a sky (the sky) and a fog volume instance (the fog) come with checkpoint 4: no Rid
        // is one until then.
        return false;
    }

    return true;
}

void RendererSceneRenderRd::SetDebugDrawMode(RSE::ViewportDebugDraw debugDraw) { m_DebugDraw = debugDraw; }

// update updates the sky's dirty skies: it comes with the sky (checkpoint 4, D131).

void RendererSceneRenderRd::SetTime(double time, double step) {
    m_Time = time;
    m_TimeStep = step;
}

void RendererSceneRenderRd::ScreenSpaceRoughnessLimiterSetActive(bool enable, float amount, float limit) {
    m_ScreenSpaceRoughnessLimiter = enable;
    m_ScreenSpaceRoughnessLimiterAmount = amount;
    m_ScreenSpaceRoughnessLimiterLimit = limit;
}

bool RendererSceneRenderRd::ScreenSpaceRoughnessLimiterIsActive() const { return m_ScreenSpaceRoughnessLimiter; }

float RendererSceneRenderRd::ScreenSpaceRoughnessLimiterGetAmount() const {
    return m_ScreenSpaceRoughnessLimiterAmount;
}

float RendererSceneRenderRd::ScreenSpaceRoughnessLimiterGetLimit() const { return m_ScreenSpaceRoughnessLimiterLimit; }

std::vector<Core::Image> RendererSceneRenderRd::BakeRenderUv2(Core::Rid base,
                                                              const std::vector<Core::Rid> &materialOverrides,
                                                              const Math::IVec2 &imageSize) {
    RUNIC_ERR_FAIL_COND_V_MSG(imageSize.x <= 0, std::vector<Core::Image>(), "Image width must be greater than 0.");
    RUNIC_ERR_FAIL_COND_V_MSG(imageSize.y <= 0, std::vector<Core::Image>(), "Image height must be greater than 0.");
    TextureFormat tf;
    tf.format = DataFormat::R8G8B8A8Unorm;
    tf.width = std::uint32_t(imageSize.x); // Always 64x64
    tf.height = std::uint32_t(imageSize.y);
    tf.usageBits = TextureUsageBits(TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom);
    TextureId albedoAlphaTex = m_Device.TextureCreate(tf, TextureView());
    TextureId normalTex = m_Device.TextureCreate(tf, TextureView());
    TextureId ormTex = m_Device.TextureCreate(tf, TextureView());

    tf.format = DataFormat::R16G16B16A16Sfloat;
    TextureId emissionTex = m_Device.TextureCreate(tf, TextureView());

    tf.format = DataFormat::R32Sfloat;
    TextureId depthWriteTex = m_Device.TextureCreate(tf, TextureView());

    tf.usageBits = TextureUsageBits(TextureUsage::DepthStencilAttachment | TextureUsage::CanCopyFrom);
    tf.format = m_Device.TextureIsFormatSupportedForUsage(DataFormat::D32Sfloat, TextureUsage::DepthStencilAttachment)
                    ? DataFormat::D32Sfloat
                    : DataFormat::X8D24UnormPack32;
    TextureId depthTex = m_Device.TextureCreate(tf, TextureView());

    std::vector<TextureId> fbTex;
    fbTex.push_back(albedoAlphaTex);
    fbTex.push_back(normalTex);
    fbTex.push_back(ormTex);
    fbTex.push_back(emissionTex);
    fbTex.push_back(depthWriteTex);
    fbTex.push_back(depthTex);

    FramebufferId fb = m_Device.FramebufferCreate(fbTex);

    // RID sampled_light;

    RenderGeometryInstance *giInst = GeometryInstanceCreate(base);
    RUNIC_ERR_FAIL_NULL_V(giInst, std::vector<Core::Image>());

    std::uint32_t sc = std::uint32_t(m_MeshStorage.MeshGetSurfaceCount(base));
    std::vector<Core::Rid> materials;
    materials.resize(sc);

    for (std::uint32_t i = 0; i < sc; i++) {
        if (i < std::uint32_t(materialOverrides.size())) {
            materials[i] = materialOverrides[i];
        }
    }

    giInst->SetSurfaceMaterials(materials);

    if (m_CullArgument.size() == 0) {
        m_CullArgument.push_back(nullptr);
    }
    m_CullArgument[0] = giInst;
    RenderUv2(m_CullArgument, fb, Math::Rect2i(kRegionOrigin, kRegionOrigin, imageSize.x, imageSize.y));

    GeometryInstanceFree(giInst);

    std::vector<Core::Image> ret;

    const auto readBack = [&](TextureId texture, Core::ImageFormat format) {
        std::vector<std::uint8_t> data = m_Device.TextureGetData(texture, kFirstTextureLayer);
        Core::Result<Core::Image> img = Core::Image::FromData(std::uint32_t(imageSize.x), std::uint32_t(imageSize.y),
                                                              kNoMipmaps, format, std::move(data));
        m_Device.FreeRid(texture);
        // Image::create_from_data gives an empty image for data of the wrong size, after its error.
        if (!img) {
            RUNIC_ERR_PRINT(img.GetError().message);
            ret.push_back(Core::Image());
        } else {
            ret.push_back(std::move(img).Value());
        }
    };

    readBack(albedoAlphaTex, Core::ImageFormat::Rgba8);
    readBack(normalTex, Core::ImageFormat::Rgba8);
    readBack(ormTex, Core::ImageFormat::Rgba8);
    readBack(emissionTex, Core::ImageFormat::Rgbah);

    m_Device.FreeRid(depthWriteTex);
    m_Device.FreeRid(depthTex);

    return ret;
}

// bake_render_area_light_atlas copies the area lights' textures into an atlas with the copy effects: it comes with them
// (checkpoint 5, D131).

// sdfgi_set_debug_probe_select sets GI's debug probe: it comes with GI (checkpoint 4, D131).

bool RendererSceneRenderRd::IsVrsSupported() const { return m_Device.HasFeature(Feature::AttachmentVrs); }

bool RendererSceneRenderRd::IsDynamicGiSupported() const {
    // usable by default (unless low end = true)
    return true;
}

bool RendererSceneRenderRd::IsVolumetricSupported() const {
    // usable by default (unless low end = true)
    return true;
}

std::uint32_t RendererSceneRenderRd::GetMaxElements() const { return kMaxClusteredElements; }

void RendererSceneRenderRd::Init() {
    m_MaxClusterElements = GetMaxElements();
    // light_storage->set_max_cluster_elements: the light storage comes with checkpoint 3.

    /* Forward ID */
    m_ForwardIdStorage = CreateForwardIdStorage();

    /* Register the include files we make available by default to our users */
    {
        for (const BuiltInInclude &include : kBuiltInIncludes) {
            const std::optional<ShaderSource> source = LoadSceneShaderSource(include.file, {});
            RUNIC_ERR_CONTINUE(!source);
            ShaderIncludeDb::RegisterBuiltInIncludeFile(std::string(include.name), source->code);
        }
    }

    /* SKY SHADER */

    // sky.init comes with the sky (checkpoint 4).

    /* GI */

    // gi.init, when dynamic GI is supported, comes with GI (checkpoint 4).

    { // decals
      // texture_storage->set_max_decals: the decals come with the texture storage's decal part (checkpoint 6).
    }

    { // lights
    }

    // The fog's init_fog_shader, when volumetrics are supported, comes with the fog (checkpoint 4).

    m_CameraAttributes.CameraAttributesSetDofBlurBokehShape(kDofBokehShape);
    m_CameraAttributes.CameraAttributesSetDofBlurQuality(kDofBokehQuality, kDofUseJitter);
    m_UsePhysicalLightUnits = kUsePhysicalLightUnits;

    m_ScreenSpaceRoughnessLimiter = kScreenSpaceRoughnessLimiterEnabled;
    m_ScreenSpaceRoughnessLimiterAmount = kScreenSpaceRoughnessLimiterAmount;
    m_ScreenSpaceRoughnessLimiterLimit = kScreenSpaceRoughnessLimiterLimit;
    m_GlowBicubicUpscale = kGlowUpscaleMode > kGlowUpscaleModeLinear;

    m_DirectionalPenumbraShadowKernel = std::make_unique<float[]>(kShadowKernelFloats);
    m_DirectionalSoftShadowKernel = std::make_unique<float[]>(kShadowKernelFloats);
    m_PenumbraShadowKernel = std::make_unique<float[]>(kShadowKernelFloats);
    m_SoftShadowKernel = std::make_unique<float[]>(kShadowKernelFloats);
    PositionalSoftShadowFilterSetQuality(kPositionalSoftShadowFilterQuality);
    DirectionalSoftShadowFilterSetQuality(kDirectionalSoftShadowFilterQuality);

    EnvironmentSetVolumetricFogVolumeSize(kVolumetricFogVolumeSize, kVolumetricFogVolumeDepth);
    EnvironmentSetVolumetricFogFilterActive(kVolumetricFogUseFilter);
    m_FogUseLegacyBlending = kFogUseLegacyBlending;

    DecalsSetFilter(kDecalsFilter);
    LightProjectorsSetFilter(kLightProjectorsFilter);
    LightmapsSetBicubicFilter(kLightmapsUseBicubicFilter);
    MaterialSetUseDebanding(kMaterialUseDebanding);

    // cull_argument's page pool: a std::vector needs none.

    bool canUseStorage = RenderBuffersCanBeStorage();
    // The raster effects the copy effects take when the buffers cannot be storage (the mobile renderer's case) come
    // with the copy effects (checkpoint 5).

    // bokeh_dof, copy_effects, debug_effects, luminance, smaa, vrs (with is_vrs_supported), fsr (when the buffers
    // can be storage) and resolve_effects come with checkpoint 5; mfx_spatial (METAL_ENABLED) is not taken.
    if (canUseStorage) {
        m_ToneMapper = std::make_unique<ToneMapper>(m_Device.GetRenderingDevice(), m_MaterialStorage);
    } else {
        // ToneMapper's mobile version is the mobile renderer's (the parity table's Mobile row).
    }
}

RendererSceneRenderRd::~RendererSceneRenderRd() {
    m_ForwardIdStorage.reset();

    // The effects of checkpoint 5 go with them.
    m_ToneMapper.reset();

    // The sky's scene uniform set (checkpoint 4), GI's free (checkpoint 4) and the fog shader's free (checkpoint 4)
    // come with them.

    // The kernels go with their unique_ptrs.

    // RSG::light_storage->directional_shadow_atlas_set_size(0): the light storage comes with checkpoint 3.
    m_CullArgument.clear(); // avoid exit error
}

} // namespace Runic::Renderer::Detail
