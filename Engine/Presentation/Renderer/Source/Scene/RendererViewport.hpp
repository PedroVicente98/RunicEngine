#pragma once

/**************************************************************************/
/*  renderer_viewport.h                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_viewport.h; rewritten in Runic types.

// Godot's RendererViewport: the rendering server's viewports. A viewport owns a render target and the 3D buffers its
// scaling, antialiasing and debanding configure (_configure_3d_render_buffers, with its fallbacks), keeps its camera's
// data from the previous frame, counts the viewports that need motion vectors, and draw_viewports draws the active
// ones, children before their parents, when their update mode says so: the clear, the 3D scene through the scene cull,
// the final clear and the MSAA resolve, then the blits to the screens they are attached to. Godot reaches the
// compositor, the texture storage, the utilities, the scene cull and the device through RSG and their singletons; here
// the viewport is given them (D58), and the occlusion culling (Godot's RendererSceneOcclusionCull singleton, the
// raycast one since checkpoint 2, step 2) as well. What calls a later module comes with it, named in place (D97): the
// scene cull's own calls (cameras, scenarios, render_camera and render_empty_scene) come with checkpoint 2, whose
// RendererSceneCull the server stands for until then through RenderingMethodCalls (D136); the light storage's shadow
// atlas (checkpoint 3) is named where Godot calls it, and until it comes a viewport has no shadow atlas, as Godot's
// dummy light storage gives; the canvas, its 2D lights, shadows and SDF, and the canvas setters with
// their Transform2D fields (canvas_map, global_transform) with REN-7. The calls the scene cull only forwards to the
// scene renderer (is_environment, environment_get_background, environment_get_canvas_max_layer, render_buffers_create,
// set_debug_draw_mode) go to it directly. XR is excluded (built as Godot's XR_DISABLED, the parity table's XR row):
// viewport_set_use_xr and the XR interface's frame are not built. The Compatibility renderer is excluded:
// gl_window_make_current and the OpenGL blit are named in place; the checks of the rendering method stay. Godot's
// WARN_PRINT_ONCE statics are the viewport's own flags. Godot's Size2i is a Math::IVec2, its Rect2 a Math::Rect, its
// Ref<RenderSceneBuffers> a std::shared_ptr, its HashMap an std::unordered_map, its Vector an std::vector. Contract:
// ARCHITECTURE.md.

#include "Math.hpp"
#include "Rect.hpp"
#include "Rect2i.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "Scene/RendererCompositor.hpp"
#include "Scene/RendererSceneOcclusionCull.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Storage/RenderSceneBuffers.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

// rendering/environment/defaults/default_clear_color, at its default: what Godot's Main gives the texture storage, and
// what the editor's draw_viewports gives it every frame.
inline const Math::Vec4 kDefaultClearColorSetting{0.3f, 0.3f, 0.3f, 1.0f};

class RenderingDevice;
class RendererTextureStorage;
class RendererUtilities;

class RendererViewport {
  public:
    // CanvasBase, which the canvas cull's canvases derive from, comes with REN-7.

    struct Viewport {
        Core::Rid self;
        Core::Rid parent;

        // use xr interface to override camera positioning and projection matrices and control output
        bool useXr = false;

        Math::IVec2 internalSize{0};
        Math::IVec2 size{0};
        std::uint32_t viewCount = 1;
        Core::Rid camera;
        Core::Rid scenario;

        RSE::ViewportScaling3DMode scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR;
        float scaling3dScale = 1.0f;
        float fsrSharpness = 0.2f;
        float textureMipmapBias = 0.0f;
        RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel = RSE::VIEWPORT_ANISOTROPY_4X;
        bool fsrEnabled = false;
        std::uint32_t jitterPhaseCount = 0;
        RSE::ViewportUpdateMode updateMode = RSE::VIEWPORT_UPDATE_WHEN_VISIBLE;
        Core::Rid renderTarget;
        Core::Rid renderTargetTexture;
        std::shared_ptr<RenderSceneBuffers> renderBuffers;

        RSE::ViewportMSAA msaa2d = RSE::VIEWPORT_MSAA_DISABLED;
        RSE::ViewportMSAA msaa3d = RSE::VIEWPORT_MSAA_DISABLED;
        RSE::ViewportScreenSpaceAA screenSpaceAa = RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED;
        bool useTaa = false;
        bool useDebanding = false;
        bool forceMotionVectors = false;

        RendererSceneRender::CameraData prevCameraData;
        std::uint64_t prevCameraDataFrame = 0;

        bool useOcclusionCulling = false;
        bool occlusionBufferDirty = true;

        WindowId viewportToScreen = kInvalidWindowId;
        Math::Rect viewportToScreenRect;
        bool viewportRenderDirectToScreen = false;

        bool disable2d = false;
        RSE::ViewportEnvironmentMode disableEnvironment = RSE::VIEWPORT_ENVIRONMENT_INHERIT;
        bool disable3d = false;
        bool measureRenderTime = false;

        bool snap2dTransformsToPixel = false;
        bool snap2dVerticesToPixel = false;

        std::uint64_t timeCpuBegin = 0;
        std::uint64_t timeCpuEnd = 0;

        std::uint64_t timeGpuBegin = 0;
        std::uint64_t timeGpuEnd = 0;

        Core::Rid shadowAtlas;
        int shadowAtlasSize = 0; // Godot's constructor sets 0 (the field's initializer says 2048)
        bool shadowAtlas16Bits = true;

        bool sdfActive = false;

        float meshLodThreshold = 1.0f;

        std::uint64_t lastPass = 0;

        RSE::ViewportDebugDraw debugDraw = RSE::VIEWPORT_DEBUG_DRAW_DISABLED;

        RSE::ViewportClearMode clearMode = RSE::VIEWPORT_CLEAR_ALWAYS;

        RSE::CanvasItemTextureFilter textureFilter = RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR;
        RSE::CanvasItemTextureRepeat textureRepeat = RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED;

        bool transparentBg = false;
        bool useHdr2d = false;
        float windowOutputMaxValue = 1.0f;

        std::uint32_t canvasCullMask = 0xffffffff;

        // CanvasKey, CanvasData, global_transform and canvas_map come with the canvas (REN-7).

        RenderingServerTypes::RenderInfo renderInfo;
    };

    // Godot's RSG::scene, a RenderingMethod (the scene cull, RendererSceneCull, checkpoint 2): its own calls the
    // viewport makes, given by the rendering server (D136). One not given is the scene cull's "nothing there": not a
    // camera or a scenario, nothing drawn.
    struct RenderingMethodCalls {
        std::function<bool(Core::Rid camera)> isCamera;
        std::function<bool(Core::Rid scenario)> isScenario;
        std::function<Core::Rid(Core::Rid scenario)> scenarioGetEnvironment;
        std::function<void(Core::Rid scenario, Core::Rid viewport)> scenarioRemoveViewportVisibilityMask;
        std::function<void(const std::shared_ptr<RenderSceneBuffers> &renderBuffers, Core::Rid scenario,
                           Core::Rid shadowAtlas, float windowOutputMaxValue)>
            renderEmptyScene;
        std::function<void(const std::shared_ptr<RenderSceneBuffers> &renderBuffers, Core::Rid camera,
                           Core::Rid scenario, Core::Rid viewport, Math::Vec2 viewportSize,
                           std::uint32_t jitterPhaseCount, float meshLodThreshold, Core::Rid shadowAtlas,
                           float windowOutputMaxValue, RenderingServerTypes::RenderInfo *renderInfo)>
            renderCamera;
    };

    // Godot keeps these public.
    std::unordered_map<std::string, Core::Rid> m_TimestampVpMap;
    std::uint64_t m_DrawViewportsPass = 0;

    mutable Core::RidOwner<Viewport, true> m_ViewportOwner;

    std::vector<Viewport *> m_ActiveViewports;
    std::vector<Viewport *> m_SortedActiveViewports;
    bool m_SortedActiveViewportsDirty = false;

    int m_TotalObjectsDrawn = 0;
    int m_TotalVerticesDrawn = 0;
    int m_TotalDrawCallsUsed = 0;

    int m_NumViewportsWithMotionVectors = 0;

  private:
    friend struct RendererViewportTestAccess; // the tests reach the containing window and the rays per thread

    RendererCompositor &m_Compositor;         // RSG::rasterizer
    RendererTextureStorage &m_TextureStorage; // RSG::texture_storage
    RendererUtilities &m_Utilities;           // RSG::utilities
    RendererSceneRender &m_SceneRender;       // what RSG::scene forwards to
    RenderingDevice &m_Device;                // RD::get_singleton()
    RendererSceneOcclusionCull &m_OcclusionCull; // RendererSceneOcclusionCull::get_singleton()
    RenderingMethodCalls m_Scene;             // RSG::scene's own calls
    std::string m_RenderingMethod;            // OS::get_current_rendering_method()
    bool m_EditorHint = false;                // Engine::is_editor_hint()

    std::vector<Viewport *> SortActiveViewports();
    void ViewportSetSizeInternal(Viewport *viewport, int width, int height, std::uint32_t viewCount);
    bool ViewportRequiresMotionVectors(Viewport *viewport);
    void ViewportSetForceMotionVectorsInternal(Viewport *viewport, bool forceMotionVectors);
    void Configure3dRenderBuffers(Viewport *viewport);
    void Draw3d(Viewport *viewport);
    void DrawViewport(Viewport *viewport);

    WindowId GetContainingWindow(Viewport *viewport);

    int m_OcclusionRaysPerThread = 512;

    // Godot declares _resize_occlusion_culling_buffer without defining it.

    // Godot's WARN_PRINT_ONCE and WARN_PRINT_ONCE_ED statics, one per warning.
    enum WarningOnce {
        WARNING_COMPATIBILITY_UPSCALING,
        WARNING_MOBILE_UPSCALING,
        WARNING_METALFX_TEMPORAL_TO_SPATIAL,
        WARNING_METALFX_TEMPORAL_TO_FSR2,
        WARNING_METALFX_SPATIAL_TO_FSR,
        WARNING_METALFX_TEMPORAL_SCALE_LIMITS,
        WARNING_METALFX_TEMPORAL_MSAA,
        WARNING_UPSCALER_DOWNSAMPLING,
        WARNING_FSR_UNAVAILABLE,
        WARNING_TEMPORAL_UPSCALER_TAA,
        WARNING_UNKNOWN_SCALING_MODE,
        WARNING_MSAA_2D_WITHOUT_2D,
        WARNING_FSR1_FORWARD_PLUS_ONLY,
        WARNING_FSR2_FORWARD_PLUS_ONLY,
        WARNING_METALFX_TEMPORAL_FORWARD_PLUS_ONLY,
        WARNING_METALFX_SPATIAL_NOT_COMPATIBILITY,
        WARNING_SCREEN_SPACE_AA_NOT_COMPATIBILITY,
        WARNING_TAA_FORWARD_PLUS_ONLY,
        WARNING_MAX
    };
    std::array<bool, WARNING_MAX> m_WarningShown{};
    void WarnPrintOnce(WarningOnce warning, std::string_view message);

  public:
    Core::Rid ViewportAllocate();
    void ViewportInitialize(Core::Rid rid);

    // viewport_set_use_xr is built without XR_DISABLED: XR is excluded.

    void ViewportSetSize(Core::Rid viewport, int width, int height, int viewCount = 1);

    void ViewportAttachToScreen(Core::Rid viewport, const Math::Rect &rect = Math::Rect(),
                                WindowId screen = kMainWindowId);
    void ViewportSetRenderDirectToScreen(Core::Rid viewport, bool enable);

    void ViewportSetActive(Core::Rid viewport, bool active);
    void ViewportSetParentViewport(Core::Rid viewport, Core::Rid parentViewport);

    void ViewportSetScaling3dMode(Core::Rid viewport, RSE::ViewportScaling3DMode mode);
    void ViewportSetScaling3dScale(Core::Rid viewport, float scaling3dScale);
    void ViewportSetFsrSharpness(Core::Rid viewport, float sharpness);
    void ViewportSetTextureMipmapBias(Core::Rid viewport, float mipmapBias);
    void ViewportSetAnisotropicFilteringLevel(Core::Rid viewport,
                                              RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel);

    void ViewportSetUpdateMode(Core::Rid viewport, RSE::ViewportUpdateMode mode);
    RSE::ViewportUpdateMode ViewportGetUpdateMode(Core::Rid viewport) const;
    // viewport_set_vflip: Godot declares it without defining it.

    void ViewportSetClearMode(Core::Rid viewport, RSE::ViewportClearMode clearMode);

    Core::Rid ViewportGetRenderTarget(Core::Rid viewport) const;
    Core::Rid ViewportGetTexture(Core::Rid viewport) const;
    Core::Rid ViewportGetOccluderDebugTexture(Core::Rid viewport) const;

    void ViewportSetPrevCameraData(Core::Rid viewport, const RendererSceneRender::CameraData *cameraData);
    const RendererSceneRender::CameraData *ViewportGetPrevCameraData(Core::Rid viewport);

    void ViewportSetDisable2d(Core::Rid viewport, bool disable);
    void ViewportSetEnvironmentMode(Core::Rid viewport, RSE::ViewportEnvironmentMode mode);
    void ViewportSetDisable3d(Core::Rid viewport, bool disable);

    bool ViewportIsEnvironmentDisabled(Viewport *viewport);

    void ViewportAttachCamera(Core::Rid viewport, Core::Rid camera);
    void ViewportSetScenario(Core::Rid viewport, Core::Rid scenario);
    // viewport_attach_canvas, viewport_remove_canvas, viewport_set_canvas_transform,
    // viewport_set_global_canvas_transform and viewport_set_canvas_stacking: the canvas, REN-7.
    void ViewportSetTransparentBackground(Core::Rid viewport, bool enabled);
    void ViewportSetUseHdr2d(Core::Rid viewport, bool useHdr2d);
    bool ViewportIsUsingHdr2d(Core::Rid viewport) const;

    void ViewportSetCanvasCullMask(Core::Rid viewport, std::uint32_t canvasCullMask);

    void ViewportSetPositionalShadowAtlasSize(Core::Rid viewport, int size, bool use16Bits = true);
    // viewport_set_positional_shadow_atlas_quadrant_subdivision: the light storage's shadow atlas, checkpoint 3.

    void ViewportSetMsaa2d(Core::Rid viewport, RSE::ViewportMSAA msaa);
    void ViewportSetMsaa3d(Core::Rid viewport, RSE::ViewportMSAA msaa);
    void ViewportSetScreenSpaceAa(Core::Rid viewport, RSE::ViewportScreenSpaceAA mode);
    void ViewportSetUseTaa(Core::Rid viewport, bool useTaa);
    void ViewportSetUseDebanding(Core::Rid viewport, bool useDebanding);
    void ViewportSetForceMotionVectors(Core::Rid viewport, bool forceMotionVectors);
    void ViewportSetUseOcclusionCulling(Core::Rid viewport, bool useOcclusionCulling);
    void ViewportSetOcclusionRaysPerThread(int raysPerThread);
    void ViewportSetOcclusionCullingBuildQuality(RSE::ViewportOcclusionCullingBuildQuality quality);
    void ViewportSetMeshLodThreshold(Core::Rid viewport, float pixels);

    int ViewportGetRenderInfo(Core::Rid viewport, RSE::ViewportRenderInfoType type, RSE::ViewportRenderInfo info);
    void ViewportSetDebugDraw(Core::Rid viewport, RSE::ViewportDebugDraw draw);

    void ViewportSetMeasureRenderTime(Core::Rid viewport, bool enable);
    float ViewportGetMeasuredRenderTimeCpu(Core::Rid viewport) const;
    float ViewportGetMeasuredRenderTimeGpu(Core::Rid viewport) const;

    void ViewportSetSnap2dTransformsToPixel(Core::Rid viewport, bool enabled);
    void ViewportSetSnap2dVerticesToPixel(Core::Rid viewport, bool enabled);

    void ViewportSetDefaultCanvasItemTextureFilter(Core::Rid viewport, RSE::CanvasItemTextureFilter filter);
    void ViewportSetDefaultCanvasItemTextureRepeat(Core::Rid viewport, RSE::CanvasItemTextureRepeat repeat);

    void ViewportSetSdfOversizeAndScale(Core::Rid viewport, RSE::ViewportSDFOversize overSize,
                                        RSE::ViewportSDFScale scale);

    Core::Rid ViewportFindFromScreenAttachment(WindowId id = kMainWindowId) const;

    void ViewportSetVrsMode(Core::Rid viewport, RSE::ViewportVRSMode mode);
    void ViewportSetVrsUpdateMode(Core::Rid viewport, RSE::ViewportVRSUpdateMode mode);
    void ViewportSetVrsTexture(Core::Rid viewport, Core::Rid texture);

    void HandleTimestamp(const std::string &timestamp, std::uint64_t cpuTime, std::uint64_t gpuTime);

    void DrawViewports(bool swapBuffers);

    bool Free(Core::Rid rid);

    int GetTotalObjectsDrawn() const;
    int GetTotalPrimitivesDrawn() const;
    int GetTotalDrawCallsUsed() const;
    int GetNumViewportsWithMotionVectors() const;

    // call_set_vsync_mode: the display server's (the Window module's), which the rendering server's thread calls.

    // The scene cull's calls, until RendererSceneCull comes (checkpoint 2).
    void SetRenderingMethodCalls(RenderingMethodCalls calls) { m_Scene = std::move(calls); }

    RendererViewport(RendererCompositor &compositor, RendererTextureStorage &textureStorage,
                     RendererUtilities &utilities, RendererSceneRender &sceneRender, RenderingDevice &device,
                     RendererSceneOcclusionCull &occlusionCull);
    virtual ~RendererViewport() {}
    RendererViewport(const RendererViewport &) = delete;
    RendererViewport &operator=(const RendererViewport &) = delete;
};

} // namespace Runic::Renderer::Detail
