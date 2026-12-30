#pragma once

/**************************************************************************/
/*  renderer_compositor_rd.h                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/renderer_compositor_rd.h; rewritten in Runic types.

// Godot's RendererCompositorRD, the compositor over the RenderingDevice: it makes and owns the caches, the storages,
// the scene renderer (Forward+) and the screen blit; it begins the frame (the frame number, its delta and the total
// time, rolled over by rendering/limits/time/time_rollover_secs, given to the scene renderer) and ends it (the device's
// swap_buffers); it blits render targets to a screen and draws the boot image. Its constructor reads the shader cache's
// settings and gives ShaderRD its folders. Godot's RD code reaches the storages, the caches and the utilities through
// their singletons; here the compositor hands them out typed (D58), and gives what reads the frame number and the total
// time its own (the forward renderer, the mesh storage and the texture storage, D127). Godot's forward renderer holds
// its scene shader; Runic's is given its scene shader (step 6, part 3), so the compositor owns both. The light storage
// (checkpoint 3), the fog (checkpoint 4), the particles storage (checkpoint 6) and the canvas renderer (REN-7) come
// with their modules, named in place (D97). The Mobile renderer is excluded (the parity table's Mobile row): a
// rendering method or a device that would choose it makes no scene renderer, as Godot built without MOBILE_RD_ENABLED.
// The blit shader's four modes are baked (Source/Shaders/BuiltIn): one shader each, as Godot's ShaderRD version gives.
// Godot's blit opens and ends the screen's draw list; the program's overlays (the ImGui layers) draw into the list
// after the scene's blit, so BlitRenderTargetsToScreenList draws into a list the caller keeps open (Runic's own).
// Godot's static frame and singleton are the compositor's own (D58). Contract: ARCHITECTURE.md.

#include "Device/RenderingDevice.hpp"
#include "RenderDevice.hpp"
#include "Result.hpp"
#include "Scene/RendererCompositor.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace Runic::Renderer::Detail {

class FramebufferCacheRd;
class MaterialStorage;
class MeshStorage;
class RenderForwardClustered;
class RendererCameraAttributes;
class SceneShaderForwardClustered;
class TextureStorage;
class UniformSetCacheRd;
class Utilities;

class RendererCompositorRd final : public RendererCompositor {
  protected:
    RenderDevice &m_Device;                       // Godot's RD::get_singleton() (RenderDevice's RenderingDevice)
    RendererCameraAttributes &m_CameraAttributes; // Godot's RSG::camera_attributes, the rendering server's

    std::unique_ptr<UniformSetCacheRd> m_UniformSetCache;
    std::unique_ptr<FramebufferCacheRd> m_FramebufferCache;
    // canvas: RendererCanvasRenderRD comes with the canvas (REN-7).
    std::unique_ptr<SceneShaderForwardClustered> m_SceneShader; // Godot's forward renderer's scene_shader
    std::unique_ptr<RenderForwardClustered> m_Scene;
    // fog: RendererRD::Fog comes with checkpoint 4; light_storage: RendererRD::LightStorage with checkpoint 3.
    std::unique_ptr<MaterialStorage> m_MaterialStorage;
    std::unique_ptr<MeshStorage> m_MeshStorage;
    // particles_storage: RendererRD::ParticlesStorage comes with checkpoint 6.
    std::unique_ptr<TextureStorage> m_TextureStorage;
    std::unique_ptr<Utilities> m_Utilities;

    enum BlitMode { BLIT_MODE_NORMAL, BLIT_MODE_USE_LAYER, BLIT_MODE_LENS, BLIT_MODE_NORMAL_ALPHA, BLIT_MODE_MAX };

  public:
    struct BlitPushConstant {
        float srcRect[4];               // 16 - 16
        float dstRect[4];               // 16 - 32
        float rotationSin;              // 4 - 36
        float rotationCos;              // 4 - 40
        float eyeCenter[2];             // 8 - 48
        float k1;                       // 4 - 52
        float k2;                       // 4 - 56
        float upscale;                  // 4 - 60
        float aspectRatio;              // 4 - 64
        std::uint32_t layer;            // 4 - 68
        std::uint32_t sourceIsSrgb;     // 4 - 72
        std::uint32_t useDebanding;     // 4 - 76
        std::uint32_t targetColorSpace; // 4 - 80
        float referenceMultiplier;      // 4 - 84
        float outputMaxValue;           // 4 - 88
        std::uint32_t pad[2];           // 8 - 96 (padding to reach 16-byte boundary)
    };

  protected:
    friend struct RendererCompositorRdTestAccess; // the tests reach the reference multiplier

    struct BlitPipelines {
        RenderPipelineId pipelines[BLIT_MODE_MAX];
    };

    struct Blit {
        // Godot leaves it unset until the first blit sets every field but the padding: zeroed here.
        BlitPushConstant pushConstant{};
        // Godot's BlitShaderRD and its version: a shader per mode.
        std::array<ShaderId, BLIT_MODE_MAX> shader{};
        std::unordered_map<FramebufferFormatId, BlitPipelines> pipelinesByFormat;
        BufferId indexBuffer;
        IndexArrayId array;
        SamplerId sampler;
    } m_Blit;

    std::unordered_map<TextureId, UniformSetId> m_RenderTargetDescriptors;

    double m_Time = 0.0;
    double m_Delta = 0.0;

    // Godot's static frame, which starts at 1.
    static constexpr std::uint64_t kFirstFrame = 1;
    std::uint64_t m_Frame = kFirstFrame;
    bool m_Finalized = false;

    BlitPipelines GetBlitPipelinesForFormat(FramebufferFormatId format);
    float ComputeReferenceMultiplier(ColorSpace colorSpace, float referenceLuminance, float linearLuminanceScale);
    // The blits of blit_render_targets_to_screen into an open list of the screen (Runic's: shared with
    // BlitRenderTargetsToScreenList).
    void BlitRenderTargets(DrawListId drawList, const BlitPipelines &blitPipelines, WindowId screen,
                           const RenderingServerTypes::BlitToScreen *renderTargets, int amount);

    RendererCompositorRd(RenderDevice &device, RendererCameraAttributes &cameraAttributes);
    // The constructor's scene renderer: the rendering method's, made and initialized (scene->init()).
    Core::Result<void> CreateScene();

  public:
    // Godot's constructor: the caches, the shader cache's settings, the storages, the texture blit shader and the scene
    // renderer; a scene renderer that could not be made or initialized is the error (Godot prints it and goes on).
    static Core::Result<std::unique_ptr<RendererCompositorRd>> Create(RenderDevice &device,
                                                                      RendererCameraAttributes &cameraAttributes);

    RendererUtilities *GetUtilities() override;
    RendererMaterialStorage *GetMaterialStorage() override;
    RendererMeshStorage *GetMeshStorage() override;
    RendererTextureStorage *GetTextureStorage() override;
    RendererSceneRender *GetScene() override;

    // Godot's RD singletons, typed (D58).
    UniformSetCacheRd &GetUniformSetCacheRd() { return *m_UniformSetCache; }
    FramebufferCacheRd &GetFramebufferCacheRd() { return *m_FramebufferCache; }
    TextureStorage &GetTextureStorageRd() { return *m_TextureStorage; }
    MaterialStorage &GetMaterialStorageRd() { return *m_MaterialStorage; }
    MeshStorage &GetMeshStorageRd() { return *m_MeshStorage; }
    Utilities &GetUtilitiesRd() { return *m_Utilities; }
    RenderForwardClustered &GetSceneRd() { return *m_Scene; }

    void SetBootImageWithStretch(const Core::Image &image, const Color &color, RSE::SplashStretchMode stretchMode,
                                 bool useFilter) override;

    Core::Result<void> Initialize() override;
    void BeginFrame(double frameStep) override;
    void BlitRenderTargetsToScreen(WindowId screen, const RenderingServerTypes::BlitToScreen *renderTargets,
                                   int amount) override;
    // Runic's: blit_render_targets_to_screen's blits into a draw list of the screen the caller opened
    // (DrawListBeginForScreen) and ends, so it may draw more (an overlay) after them.
    void BlitRenderTargetsToScreenList(DrawListId drawList, WindowId screen,
                                       const RenderingServerTypes::BlitToScreen *renderTargets, int amount);

    bool IsOpengl() override { return false; }
    void GlEndFrame(bool) override {}
    void EndFrame(bool present) override;
    void Finalize() override;

    std::uint64_t GetFrameNumber() const override { return m_Frame; }
    double GetFrameDeltaTime() const override { return m_Delta; }
    double GetTotalTime() const override { return m_Time; }
    bool CanCreateResourcesAsync() const override { return true; }

    bool IsXrEnabled() const override { return RendererCompositor::IsXrEnabled(); }

    ~RendererCompositorRd() override;
};

} // namespace Runic::Renderer::Detail
