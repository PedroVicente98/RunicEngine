/**************************************************************************/
/*  renderer_compositor_rd.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/renderer_compositor_rd.cpp; rewritten in Runic types.
// See RendererCompositorRd.hpp.

#include "Scene/RendererCompositorRd.hpp"

#include "Device/ContextDriver.hpp"
#include "Device/ErrorChecks.hpp"
#include "RendererBuiltInShaders.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"
#include "Storage/Utilities.hpp"

#include <cmath>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "compositor";

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kBlitIndicesName = "blit indices";
constexpr const char *kBlitSamplerName = "blit sampler";
constexpr const char *kBlitPipelineName = "blit pipeline";

constexpr std::size_t kBlitPushConstantBytes = 96;
static_assert(sizeof(RendererCompositorRd::BlitPushConstant) == kBlitPushConstantBytes,
              "BlitPushConstant's std140 size");

// Godot's blit_modes: the baked variants' defines, by BlitMode (BLIT_MODE_NORMAL_ALPHA compiles NORMAL's code).
constexpr std::string_view kBlitModes[] = {
    "",
    "USE_LAYER",
    "USE_LAYER,APPLY_LENS_DISTORTION",
    "",
};
constexpr std::uint32_t kSourceSet = 0;
constexpr std::uint32_t kSourceBinding = 0;
constexpr std::array<std::uint16_t, 6> kQuadIndices = {0, 1, 2, 0, 2, 3}; // the two triangles of the screen quad
constexpr std::uint32_t kQuadIndexOffset = 0;

// rendering/limits/time/time_rollover_secs, at its default.
constexpr double kTimeRolloverSecs = 3600.0;

// rendering/shader_compiler/shader_cache: enabled, compress, use_zstd_compression and strip_debug at their defaults
// (strip_debug.release is a release build's: every build is a debug build here, D27).
constexpr bool kShaderCacheEnabled = true;
constexpr bool kShaderCacheCompress = true;
constexpr bool kShaderCacheUseZstdCompression = true;
constexpr bool kShaderCacheStripDebug = false;
constexpr const char *kShaderCacheFolder = "shader_cache";

// What the clustered renderer needs of a device: its textures per shader stage.
constexpr std::uint64_t kClusteredTexturesPerStage = 48;

// _compute_reference_multiplier for a color space that is not linear.
constexpr float kNoReferenceMultiplier = 1.0f;
// A screen turned by a multiple of half a turn keeps its native orientation.
constexpr int kHalfTurnWholeDegrees = 180;

// The boot image's sampler has no mipmaps; its values are sRGB and are not debanded.
constexpr float kBootImageMaxLod = 0.0f;
constexpr bool kBootImageSourceIsSrgb = true;
constexpr bool kBootImageUseDebanding = false;

} // namespace

RendererCompositorRd::RendererCompositorRd(RenderDevice &device, RendererCameraAttributes &cameraAttributes)
    : m_Device(device), m_CameraAttributes(cameraAttributes) {
    RenderingDevice &rd = device.GetRenderingDevice();
    m_UniformSetCache = std::make_unique<UniformSetCacheRd>(rd);
    m_FramebufferCache = std::make_unique<FramebufferCacheRd>(rd);

    const bool shaderCacheEnabled = kShaderCacheEnabled;
    const bool compress = kShaderCacheCompress;
    const bool useZstd = kShaderCacheUseZstdCompression;
    const bool stripDebug = kShaderCacheStripDebug;

    ShaderRd::SetShaderCacheSaveCompressed(compress);
    ShaderRd::SetShaderCacheSaveCompressedZstd(useZstd);
    ShaderRd::SetShaderCacheSaveDebug(!stripDebug);

    // Shader cache is forcefully enabled when running the editor.
    if (shaderCacheEnabled || rd.GetSpec().editorHint) {
        // Attempt to create a folder for the shader cache that the user can write to. Shaders will only be attempted
        // to be saved if this path exists.
        // Godot's Engine::get_shader_cache_path(), user:// when it is empty: the device's shaderCachePath. Runic has no
        // user://, so without one no shader caching happens (and Godot's error, which a missing folder prints, is not).
        const std::filesystem::path &shaderCacheUserDir = rd.GetSpec().shaderCachePath;
        if (!shaderCacheUserDir.empty()) {
            std::error_code error;
            if (!std::filesystem::is_directory(shaderCacheUserDir, error)) {
                RUNIC_ERR_PRINT("Can't create shader cache folder, no shader caching will happen: " +
                                shaderCacheUserDir.string());
            } else {
                const std::filesystem::path shaderCacheDir = shaderCacheUserDir / kShaderCacheFolder;
                std::filesystem::create_directory(shaderCacheDir, error); // change_dir, or make_dir when it fails
                if (error) {
                    RUNIC_ERR_PRINT("Can't create shader cache folder, no shader caching will happen: " +
                                    shaderCacheUserDir.string());
                } else {
                    ShaderRd::SetShaderCacheUserDir(shaderCacheDir.string());
                }
            }
        }

        // Check if a directory exists for the shader cache to pull shaders from as read-only. This is used on exported
        // projects with baked shaders: Godot's res://.godot/shader_cache. Runic bakes its built-in shaders when the
        // module builds (Source/Shaders/BuiltIn) and has no res:// folder: none is set.
    }

    // Godot's singleton check and assignment: no singleton (D58).

    // Godot makes the utilities first, which reach the storages through their singletons; Runic's are given the
    // storages, so they come after them.
    m_TextureStorage = std::make_unique<TextureStorage>(rd, *m_FramebufferCache);
    m_MaterialStorage = std::make_unique<MaterialStorage>(rd, *m_TextureStorage);
    m_MeshStorage = std::make_unique<MeshStorage>(rd);
    // light_storage (checkpoint 3), particles_storage (checkpoint 6), fog (checkpoint 4) and canvas (REN-7) come with
    // their modules.
    m_Utilities = std::make_unique<Utilities>(rd, *m_TextureStorage, *m_MaterialStorage, *m_MeshStorage);

    m_TextureStorage->TexBlitShaderInitialize(device, *m_MaterialStorage);
}

Core::Result<void> RendererCompositorRd::CreateScene() {
    RenderingDevice &rd = m_Device.GetRenderingDevice();
    const std::string &renderingMethod = rd.GetSpec().renderingMethod;
    const std::uint64_t texturesPerStage = m_Device.LimitGet(Limit::MaxTexturesPerShaderStage);
    if (renderingMethod == kRenderingMethodMobile || texturesPerStage < kClusteredTexturesPerStage) {
        if (renderingMethod == kRenderingMethodForwardPlus) {
            RUNIC_WARN_PRINT("Platform supports less than 48 textures per stage which is less than required by the "
                             "Clustered renderer. Attempting to fallback to the Mobile renderer.");
        }
        // RenderForwardMobile (MOBILE_RD_ENABLED): the Mobile renderer is excluded (the parity table's Mobile row).
    } else {
        if (renderingMethod != kRenderingMethodForwardPlus) {
            // Fall back to our high end renderer.
            RUNIC_ERR_PRINT(std::format("Cannot instantiate RenderingDevice-based renderer with renderer type '{}'. "
                                        "Attempting to fallback to the to Forward+ renderer.",
                                        renderingMethod));
        }
        // Godot's RenderForwardClustered constructor: its scene shader's init with the renderer's defines, then the
        // rest of the renderer's (Initialize).
        m_SceneShader = std::make_unique<SceneShaderForwardClustered>(m_Device);
        m_Scene = std::make_unique<RenderForwardClustered>(m_Device, *m_TextureStorage, *m_MaterialStorage,
                                                           *m_MeshStorage, *m_Utilities, m_CameraAttributes,
                                                           *m_FramebufferCache, *m_SceneShader);
        if (Core::Result<void> shader =
                m_SceneShader->Init(*m_MaterialStorage, RenderForwardClustered::SceneShaderDefines());
            !shader) {
            return Core::Fail("the scene shader: " + shader.GetError().message);
        }
        if (Core::Result<void> forward = m_Scene->Initialize(); !forward) {
            return Core::Fail("the forward renderer: " + forward.GetError().message);
        }
    }

    if (!m_Scene) {
        return Core::Fail("No RendererSceneRenderRDs available.");
    }

    m_Scene->Init();
    return {};
}

Core::Result<std::unique_ptr<RendererCompositorRd>>
RendererCompositorRd::Create(RenderDevice &device, RendererCameraAttributes &cameraAttributes) {
    std::unique_ptr<RendererCompositorRd> compositor(new RendererCompositorRd(device, cameraAttributes));
    // The material storage makes its default samplers as it is built (Godot's MaterialStorage constructor).
    if (!compositor->m_MaterialStorage->SamplersRdGetDefault().IsValid()) {
        return Core::Fail("the default samplers");
    }
    if (Core::Result<void> scene = compositor->CreateScene(); !scene) {
        return Core::Fail(scene.GetError().message);
    }
    // What reads Godot's RSG::rasterizer->get_frame_number() and get_total_time() reads the compositor's (D127).
    RendererCompositorRd *self = compositor.get();
    compositor->m_Scene->SetFrameNumberSource([self] { return self->GetFrameNumber(); });
    compositor->m_MeshStorage->SetFrameNumberSource([self] { return self->GetFrameNumber(); });
    compositor->m_TextureStorage->SetTotalTimeSource([self] { return self->GetTotalTime(); });
    return compositor;
}

RendererUtilities *RendererCompositorRd::GetUtilities() { return m_Utilities.get(); }
RendererMaterialStorage *RendererCompositorRd::GetMaterialStorage() { return m_MaterialStorage.get(); }
RendererMeshStorage *RendererCompositorRd::GetMeshStorage() { return m_MeshStorage.get(); }
RendererTextureStorage *RendererCompositorRd::GetTextureStorage() { return m_TextureStorage.get(); }
RendererSceneRender *RendererCompositorRd::GetScene() { return m_Scene.get(); }

void RendererCompositorRd::BlitRenderTargetsToScreen(WindowId screen,
                                                     const RenderingServerTypes::BlitToScreen *renderTargets,
                                                     int amount) {
    if (!m_Device.ScreenPrepareForDrawing(screen)) {
        // Window is minimized and does not have valid swapchain, skip drawing without printing errors.
        return;
    }

    const BlitPipelines blitPipelines = GetBlitPipelinesForFormat(m_Device.ScreenGetFramebufferFormat(screen));

    const DrawListId drawList = m_Device.DrawListBeginForScreen(screen);
    RUNIC_ERR_FAIL_COND(drawList == kInvalidId);

    BlitRenderTargets(drawList, blitPipelines, screen, renderTargets, amount);

    m_Device.DrawListEnd();
}

void RendererCompositorRd::BlitRenderTargetsToScreenList(DrawListId drawList, WindowId screen,
                                                         const RenderingServerTypes::BlitToScreen *renderTargets,
                                                         int amount) {
    const BlitPipelines blitPipelines = GetBlitPipelinesForFormat(m_Device.ScreenGetFramebufferFormat(screen));
    BlitRenderTargets(drawList, blitPipelines, screen, renderTargets, amount);
}

void RendererCompositorRd::BlitRenderTargets(DrawListId drawList, const BlitPipelines &blitPipelines, WindowId screen,
                                             const RenderingServerTypes::BlitToScreen *renderTargets, int amount) {
    ContextDriver *contextDriver = m_Device.GetRenderingDevice().GetContextDriver();
    const ColorSpace colorSpace = m_Device.ScreenGetColorSpace(screen);
    const float referenceLuminance = contextDriver->WindowGetHdrOutputReferenceLuminance(screen);
    const float linearLuminanceScale = contextDriver->WindowGetHdrOutputLinearLuminanceScale(screen);
    const float outputMaxValue = contextDriver->WindowGetOutputMaxLinearValue(screen);
    const float referenceMultiplier = ComputeReferenceMultiplier(colorSpace, referenceLuminance, linearLuminanceScale);

    for (int i = 0; i < amount; i++) {
        const RenderingServerTypes::BlitToScreen &target = renderTargets[i];
        const TextureId rdTexture = m_TextureStorage->RenderTargetGetRdTexture(target.renderTarget);
        RUNIC_ERR_CONTINUE(!rdTexture);

        const BlitMode mode = target.lensDistortion.apply
                                  ? BLIT_MODE_LENS
                                  : (target.multiView.useLayer ? BLIT_MODE_USE_LAYER : BLIT_MODE_NORMAL);

        auto it = m_RenderTargetDescriptors.find(rdTexture);
        if (it == m_RenderTargetDescriptors.end() || !m_Device.UniformSetIsValid(it->second)) {
            Uniform u;
            u.uniformType = UniformType::SamplerWithTexture;
            u.binding = kSourceBinding;
            u.AppendId(m_Blit.sampler);
            u.AppendId(rdTexture);
            const UniformSetId uniformSet = m_Device.UniformSetCreate(SpanOfOne(u), m_Blit.shader[mode], kSourceSet);

            it = m_RenderTargetDescriptors.insert_or_assign(rdTexture, uniformSet).first;
        }

        Math::Vec2 screenSize(static_cast<float>(m_Device.ScreenGetWidth(screen)),
                              static_cast<float>(m_Device.ScreenGetHeight(screen)));

        m_Device.DrawListBindRenderPipeline(drawList, blitPipelines.pipelines[mode]);
        m_Device.DrawListBindIndexArray(drawList, m_Blit.array);
        m_Device.DrawListBindUniformSet(drawList, it->second, kSourceSet);

        // We need to invert the phone rotation.
        const int screenRotationDegrees = -m_Device.ScreenGetPreRotationDegrees(screen);
        const float screenRotation = static_cast<float>(screenRotationDegrees) * Math::kRadiansPerDegree;

        BlitPushConstant &push = m_Blit.pushConstant;
        push.rotationCos = std::cos(screenRotation);
        push.rotationSin = std::sin(screenRotation);
        // Swap width and height when the orientation is not the native one.
        if (screenRotationDegrees % kHalfTurnWholeDegrees != 0) {
            std::swap(screenSize.x, screenSize.y);
        }
        push.srcRect[0] = target.srcRect.position.x;
        push.srcRect[1] = target.srcRect.position.y;
        push.srcRect[2] = target.srcRect.size.x;
        push.srcRect[3] = target.srcRect.size.y;
        push.dstRect[0] = static_cast<float>(target.dstRect.position.x) / screenSize.x;
        push.dstRect[1] = static_cast<float>(target.dstRect.position.y) / screenSize.y;
        push.dstRect[2] = static_cast<float>(target.dstRect.size.x) / screenSize.x;
        push.dstRect[3] = static_cast<float>(target.dstRect.size.y) / screenSize.y;
        push.layer = target.multiView.layer;
        push.eyeCenter[0] = target.lensDistortion.eyeCenter.x;
        push.eyeCenter[1] = target.lensDistortion.eyeCenter.y;
        push.k1 = target.lensDistortion.k1;
        push.k2 = target.lensDistortion.k2;
        push.upscale = target.lensDistortion.upscale;
        push.aspectRatio = target.lensDistortion.aspectRatio;
        push.sourceIsSrgb = !m_TextureStorage->RenderTargetIsUsingHdr(target.renderTarget);
        push.useDebanding = m_TextureStorage->RenderTargetIsUsingDebanding(target.renderTarget);
        push.targetColorSpace = static_cast<std::uint32_t>(colorSpace);
        push.referenceMultiplier = referenceMultiplier;
        push.outputMaxValue = outputMaxValue;

        m_Device.DrawListSetPushConstant(drawList, &push, sizeof(BlitPushConstant));
        m_Device.DrawListDraw(drawList, kUseIndices);
    }
}

void RendererCompositorRd::BeginFrame(double frameStep) {
    m_Frame++;
    m_Delta = frameStep;
    m_Time += frameStep;

    const double timeRollOver = kTimeRolloverSecs;
    m_Time = std::fmod(m_Time, timeRollOver);

    // canvas->set_time: the canvas renderer comes with REN-7.
    m_Scene->SetTime(m_Time, frameStep);
}

void RendererCompositorRd::EndFrame(bool present) { m_Device.SwapBuffers(present); }

Core::Result<void> RendererCompositorRd::Initialize() {
    {
        // Initialize blit: its modes are baked, a shader each (Godot's blit.shader.initialize and version_create).
        for (int i = 0; i < BLIT_MODE_MAX; i++) {
            const std::optional<BakedShaderSource> source = kBlit.Source(kBlitModes[i]);
            m_Blit.shader[i] = source ? m_Device.ShaderCreateFromSpirv(source->stages, source->name) : ShaderId();
        }

        // create index array for copy shader
        const auto *indexBytes = reinterpret_cast<const std::uint8_t *>(kQuadIndices.data());
        m_Blit.indexBuffer =
            m_Device.IndexBufferCreate(static_cast<std::uint32_t>(kQuadIndices.size()), IndexFormat::Uint16,
                                       std::span(indexBytes, sizeof(kQuadIndices)));
        if (m_Blit.indexBuffer) {
            m_Device.SetResourceName(m_Blit.indexBuffer, kBlitIndicesName);
            m_Blit.array = m_Device.IndexArrayCreate(m_Blit.indexBuffer, kQuadIndexOffset,
                                                     static_cast<std::uint32_t>(kQuadIndices.size()));
        }

        m_Blit.sampler = m_Device.SamplerCreate(SamplerState());
        if (m_Blit.sampler) {
            m_Device.SetResourceName(m_Blit.sampler, kBlitSamplerName);
        }
    }
    // Runic: what the device refused is reported (Godot goes on).
    for (const ShaderId &shader : m_Blit.shader) {
        if (!shader) {
            return Core::Fail("the blit shader");
        }
    }
    if (!m_Blit.array || !m_Blit.sampler) {
        return Core::Fail("the blit's index array or sampler");
    }
    return {};
}

void RendererCompositorRd::Finalize() {
    if (m_Finalized) {
        return;
    }
    m_Finalized = true;
    if (m_TextureStorage) {
        m_TextureStorage->TexBlitShaderFree();
    }
    m_Scene.reset();
    m_SceneShader.reset(); // Godot's forward renderer's member, which goes with it
    // canvas, fog, particles_storage and light_storage come with their modules.
    m_MeshStorage.reset();
    m_MaterialStorage.reset();
    m_TextureStorage.reset();
    m_Utilities.reset();

    // only need to erase these, the rest are erased by cascade
    for (ShaderId &shader : m_Blit.shader) {
        FreeRidIfValid(m_Device, shader);
    }
    FreeRidIfValid(m_Device, m_Blit.indexBuffer);
    FreeRidIfValid(m_Device, m_Blit.sampler);
}

RendererCompositorRd::BlitPipelines RendererCompositorRd::GetBlitPipelinesForFormat(FramebufferFormatId format) {
    const auto it = m_Blit.pipelinesByFormat.find(format);
    if (it != m_Blit.pipelinesByFormat.end()) {
        return it->second;
    }

    BlitPipelines pipelines;
    for (int i = 0; i < BLIT_MODE_MAX; i++) {
        pipelines.pipelines[i] = m_Device.RenderPipelineCreate(
            m_Blit.shader[i], format, kInvalidId, PrimitiveTopology::Triangles, PipelineRasterizationState(),
            PipelineMultisampleState(), PipelineDepthStencilState(),
            i == BLIT_MODE_NORMAL_ALPHA ? PipelineColorBlendState::CreateBlend()
                                        : PipelineColorBlendState::CreateDisabled());
        if (pipelines.pipelines[i]) {
            m_Device.SetResourceName(pipelines.pipelines[i], kBlitPipelineName);
        }
    }

    m_Blit.pipelinesByFormat.emplace(format, pipelines);
    return pipelines;
}

float RendererCompositorRd::ComputeReferenceMultiplier(ColorSpace colorSpace, const float referenceLuminance,
                                                       const float linearLuminanceScale) {
    switch (colorSpace) {
    case ColorSpace::Rec709Linear:
        return referenceLuminance / linearLuminanceScale;
    default:
        return kNoReferenceMultiplier;
    }
}

void RendererCompositorRd::SetBootImageWithStretch(const Core::Image &image, const Color &color,
                                                   RSE::SplashStretchMode stretchMode, bool useFilter) {
    if (image.IsEmpty()) {
        return;
    }

    if (!m_Device.ScreenPrepareForDrawing(kMainWindowId)) {
        // Window is minimized and does not have valid swapchain, skip drawing without printing errors.
        return;
    }

    const BlitPipelines blitPipelines = GetBlitPipelinesForFormat(m_Device.ScreenGetFramebufferFormat(kMainWindowId));

    const Core::Rid texture = m_TextureStorage->TextureAllocate();
    m_TextureStorage->Texture2dInitialize(texture, image);
    const TextureId rdTexture = m_TextureStorage->TextureGetRdTexture(texture, false);

    SamplerState samplerState;
    samplerState.minFilter = useFilter ? SamplerFilter::Linear : SamplerFilter::Nearest;
    samplerState.magFilter = useFilter ? SamplerFilter::Linear : SamplerFilter::Nearest;
    samplerState.maxLod = kBootImageMaxLod;
    SamplerId sampler = m_Device.SamplerCreate(samplerState);

    UniformSetId uset;
    {
        Uniform u;
        u.uniformType = UniformType::SamplerWithTexture;
        u.binding = kSourceBinding;
        u.AppendId(sampler);
        u.AppendId(rdTexture);
        uset = m_Device.UniformSetCreate(SpanOfOne(u), m_Blit.shader[BLIT_MODE_NORMAL], kSourceSet);
    }

    // Godot's DisplayServer::window_get_size, the main window's: its screen's size.
    const Math::Vec2 windowSize(static_cast<float>(m_Device.ScreenGetWidth(kMainWindowId)),
                                static_cast<float>(m_Device.ScreenGetHeight(kMainWindowId)));
    const Math::Vec2 imageSize(static_cast<float>(image.Width()), static_cast<float>(image.Height()));
    Math::Rect screenrect = RenderingServerTypes::GetSplashStretchedScreenRect(imageSize, windowSize, stretchMode);
    screenrect.position /= windowSize;
    screenrect.size /= windowSize;

    ContextDriver *contextDriver = m_Device.GetRenderingDevice().GetContextDriver();
    const ColorSpace colorSpace = m_Device.ScreenGetColorSpace(kMainWindowId);
    const float referenceLuminance = contextDriver->WindowGetHdrOutputReferenceLuminance(kMainWindowId);
    const float linearLuminanceScale = contextDriver->WindowGetHdrOutputLinearLuminanceScale(kMainWindowId);
    const float outputMaxValue = contextDriver->WindowGetOutputMaxLinearValue(kMainWindowId);
    const float referenceMultiplier = ComputeReferenceMultiplier(colorSpace, referenceLuminance, linearLuminanceScale);

    Color clearColor = color;
    if (colorSpace != ColorSpace::Rec709NonlinearSrgb) {
        // draw_list_begin_for_screen requires linear-encoded Color when using an HDR buffer.
        clearColor = color.SrgbToLinear();
        clearColor.r *= referenceMultiplier;
        clearColor.g *= referenceMultiplier;
        clearColor.b *= referenceMultiplier;
    }

    const DrawListId drawList = m_Device.DrawListBeginForScreen(
        kMainWindowId, ClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a));

    m_Device.DrawListBindRenderPipeline(drawList, blitPipelines.pipelines[BLIT_MODE_NORMAL_ALPHA]);
    m_Device.DrawListBindIndexArray(drawList, m_Blit.array);
    m_Device.DrawListBindUniformSet(drawList, uset, kSourceSet);

    const int screenRotationDegrees = -m_Device.ScreenGetPreRotationDegrees(kMainWindowId);
    const float screenRotation = static_cast<float>(screenRotationDegrees) * Math::kRadiansPerDegree;

    // A BlitToScreen's defaults: the whole image, the first layer, no lens distortion.
    const RenderingServerTypes::BlitToScreen whole;
    BlitPushConstant &push = m_Blit.pushConstant;
    push.rotationCos = std::cos(screenRotation);
    push.rotationSin = std::sin(screenRotation);
    push.srcRect[0] = whole.srcRect.position.x;
    push.srcRect[1] = whole.srcRect.position.y;
    push.srcRect[2] = whole.srcRect.size.x;
    push.srcRect[3] = whole.srcRect.size.y;
    push.dstRect[0] = screenrect.position.x;
    push.dstRect[1] = screenrect.position.y;
    push.dstRect[2] = screenrect.size.x;
    push.dstRect[3] = screenrect.size.y;
    push.layer = whole.multiView.layer;
    push.eyeCenter[0] = whole.lensDistortion.eyeCenter.x;
    push.eyeCenter[1] = whole.lensDistortion.eyeCenter.y;
    push.k1 = whole.lensDistortion.k1;
    push.k2 = whole.lensDistortion.k2;
    push.upscale = whole.lensDistortion.upscale;
    push.aspectRatio = whole.lensDistortion.aspectRatio;
    push.sourceIsSrgb = kBootImageSourceIsSrgb;
    push.useDebanding = kBootImageUseDebanding;
    push.targetColorSpace = static_cast<std::uint32_t>(colorSpace);
    push.referenceMultiplier = referenceMultiplier;
    push.outputMaxValue = outputMaxValue;

    m_Device.DrawListSetPushConstant(drawList, &push, sizeof(BlitPushConstant));
    m_Device.DrawListDraw(drawList, kUseIndices);

    m_Device.DrawListEnd();
    m_Device.SwapBuffers(kPresentScreens);

    m_TextureStorage->TextureFree(texture);
    m_Device.FreeRid(sampler);
}

RendererCompositorRd::~RendererCompositorRd() {
    // Godot's rendering server calls finalize before it deletes the compositor.
    Finalize();
    // Godot's singleton = nullptr: none (D58).
    m_UniformSetCache.reset();
    m_FramebufferCache.reset();

    ShaderRd::SetShaderCacheUserDir(std::string());
    ShaderRd::SetShaderCacheResDir(std::string());
}

} // namespace Runic::Renderer::Detail
