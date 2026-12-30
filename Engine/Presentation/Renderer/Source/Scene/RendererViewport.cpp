/**************************************************************************/
/*  renderer_viewport.cpp                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_viewport.cpp; rewritten in Runic types.
// See RendererViewport.hpp.

#include "Scene/RendererViewport.hpp"

#include "Device/ContextDriver.hpp"
#include "Device/ErrorChecks.hpp"
#include "Device/ProfileZones.hpp"
#include "Device/RenderingDevice.hpp"
#include "Storage/RendererTextureStorage.hpp"
#include "Storage/RendererUtilities.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <list>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "viewport";

// Godot's name of the Compatibility renderer's rendering method (the renderer is excluded, the parity table's
// Compatibility row); the checks of the rendering method keep it.
constexpr std::string_view kRenderingMethodGlCompatibility = "gl_compatibility";

// _configure_3d_render_buffers: a scale within Godot's EPSILON of one is no scaling.
constexpr float kScaleEpsilon = 0.0001f;
constexpr double kUnitScale = 1.0;
constexpr float kNoScaling = 1.0f;
// Clamp 3D rendering resolution to reasonable values supported on most hardware.
constexpr float kMinRenderSizePx = 1.0f;
constexpr float kMaxRenderSizePx = 16384.0f;
constexpr double kMinUpscaledRenderSizePx = 1.0;
// The device gives MetalFX's temporal scale limits in millionths.
constexpr double kMetalFxScaleUnits = 1000'000.0;
// ffxFsr2GetJitterPhaseCount: 8 phases at the target's size, by the square of the upscale ratio.
constexpr float kFsr2BaseJitterPhases = 8.0f;
constexpr float kFsr2JitterPhaseExponent = 2.0f;
// Default jitter count for TAA.
constexpr std::uint32_t kTaaJitterPhaseCount = 16;
constexpr std::uint32_t kNoJitterPhases = 0;

// _draw_viewport: a transparent background clears to transparent black; an SDR window's output maximum.
const Math::Vec4 kTransparentClearColor{0.0f, 0.0f, 0.0f, 0.0f};
constexpr float kSdrWindowOutputMaxValue = 1.0f;

// draw_viewports: a viewport is drawn when it is more than a pixel wide and high and has a view.
constexpr int kLargestUndrawnSizePx = 1;
constexpr std::uint32_t kNoViews = 0;

// The timestamps of a viewport whose render time is measured: "vp_begin_" and "vp_end_" with its id.
constexpr std::string_view kTimestampBegin = "vp_begin";
constexpr std::string_view kTimestampEnd = "vp_end";
constexpr std::string_view kTimestampSeparator = "_";

// viewport_set_scaling_3d_scale: Clamp to reasonable values that are actually useful. Values above 2.0 don't serve a
// practical purpose since the viewport isn't displayed with mipmaps.
constexpr double kMinScaling3dScale = 0.1;
constexpr double kMaxScaling3dScale = 2.0;

// The render position of a render target drawn to its own texture.
constexpr int kRenderTargetOrigin = 0;

// viewport_get_render_info: what an index out of range gives, and a viewport that does not exist.
constexpr int kInvalidRenderInfo = -1;
constexpr int kNoRenderInfo = 0;

// The measured render times: the CPU's in microseconds, the GPU's in nanoseconds, both given in milliseconds.
constexpr double kMicrosecondsPerMillisecond = 1000.0;
constexpr std::uint64_t kNanosecondsPerMicrosecond = 1000;
constexpr float kNoRenderTime = 0.0f;

// rendering/occlusion_culling/occlusion_rays_per_thread, at its default.
constexpr int kOcclusionRaysPerThreadSetting = 512;
// The occlusion buffer's pixels: at most one for every 2x2 pixels of the viewport, at least one for every 32x32
// (Godot's comment says 16x16; its arithmetic divides by 32 x 32).
constexpr int kOcclusionFinestRegion = 2;
constexpr int kOcclusionCoarsestRegion = 32;

// Godot's dummy light storage's shadow_atlas_create: no shadow atlas.
const Core::Rid kNoShadowAtlas{};

// The scene cull's own calls (RenderingMethodCalls): one the rendering server did not give finds nothing.
bool IsCamera(const RendererViewport::RenderingMethodCalls &scene, Core::Rid camera) {
    return scene.isCamera && scene.isCamera(camera);
}
bool IsScenario(const RendererViewport::RenderingMethodCalls &scene, Core::Rid scenario) {
    return scene.isScenario && scene.isScenario(scenario);
}
Core::Rid ScenarioGetEnvironment(const RendererViewport::RenderingMethodCalls &scene, Core::Rid scenario) {
    return scene.scenarioGetEnvironment ? scene.scenarioGetEnvironment(scenario) : Core::Rid();
}

std::string TimestampId(std::string_view kind, Core::Rid viewport) {
    return std::format("{}{}{}", kind, kTimestampSeparator, viewport.GetId());
}

} // namespace

void RendererViewport::WarnPrintOnce(WarningOnce warning, std::string_view message) {
    if (!m_WarningShown[warning]) {
        m_WarningShown[warning] = true;
        RUNIC_WARN_PRINT(message);
    }
}

std::vector<RendererViewport::Viewport *> RendererViewport::SortActiveViewports() {
    // We need to sort the viewports in a "topological order", children first and
    // parents last. We also need to keep sibling viewports in the original order
    // from top to bottom.

    std::vector<Viewport *> result;
    std::list<Viewport *> nodes;

    for (int i = static_cast<int>(m_ActiveViewports.size()) - 1; i >= 0; --i) {
        Viewport *viewport = m_ActiveViewports[i];
        if (viewport->parent.IsValid()) {
            continue;
        }

        nodes.push_back(viewport);
        result.insert(result.begin(), viewport);
    }

    while (!nodes.empty()) {
        const Viewport *node = nodes.front();
        nodes.pop_front();

        for (int i = static_cast<int>(m_ActiveViewports.size()) - 1; i >= 0; --i) {
            Viewport *child = m_ActiveViewports[i];
            if (child->parent != node->self) {
                continue;
            }

            if (std::find(nodes.begin(), nodes.end(), child) == nodes.end()) {
                nodes.push_back(child);
                result.insert(result.begin(), child);
            }
        }
    }

    return result;
}

void RendererViewport::Configure3dRenderBuffers(Viewport *viewport) {
    if (viewport->renderBuffers) {
        if (viewport->size.x == 0 || viewport->size.y == 0) {
            viewport->renderBuffers.reset();
        } else {
            const float EPSILON = kScaleEpsilon;
            float scaling3dScale = viewport->scaling3dScale;
            RSE::ViewportScaling3DMode scaling3dMode = viewport->scaling3dMode;
            const bool upscalerAvailable = viewport->fsrEnabled;
            RSE::ViewportScaling3DType scalingType = RSE::scaling_3d_mode_type(scaling3dMode);

            if ((!upscalerAvailable || (scalingType == RSE::VIEWPORT_SCALING_3D_TYPE_SPATIAL)) &&
                scaling3dScale >= (kUnitScale - EPSILON) && scaling3dScale <= (kUnitScale + EPSILON)) {
                // No 3D scaling for spatial modes? Ignore scaling mode, this just introduces overhead.
                // - Mobile can't perform optimal path
                // - FSR does an extra pass (or 2 extra passes if 2D-MSAA is enabled)
                // Scaling = 1.0 on FSR2 and MetalFX temporal has benefits
                scaling3dScale = kNoScaling;
                scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_OFF;
            }

            if (scaling3dMode != RSE::VIEWPORT_SCALING_3D_MODE_OFF &&
                scaling3dMode != RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR &&
                scaling3dMode != RSE::VIEWPORT_SCALING_3D_MODE_NEAREST &&
                m_RenderingMethod == kRenderingMethodGlCompatibility) {
                scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR;
                scalingType = RSE::scaling_3d_mode_type(scaling3dMode);
                WarnPrintOnce(WARNING_COMPATIBILITY_UPSCALING, "MetalFX and FSR upscaling are not supported in the "
                                                               "Compatibility renderer. Falling back to bilinear "
                                                               "scaling.");
            }

            if ((scaling3dMode == RSE::VIEWPORT_SCALING_3D_MODE_FSR ||
                 scaling3dMode == RSE::VIEWPORT_SCALING_3D_MODE_FSR2 ||
                 scaling3dMode == RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL) &&
                m_RenderingMethod == kRenderingMethodMobile) {
                scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR;
                scalingType = RSE::scaling_3d_mode_type(scaling3dMode);
                WarnPrintOnce(WARNING_MOBILE_UPSCALING, "MetalFX temporal and FSR upscaling are not supported in the "
                                                        "Mobile renderer. Falling back to bilinear scaling.");
            }

            RSE::ViewportMSAA msaa3d = viewport->msaa3d;

            // RD_ENABLED: the RenderingDevice's features and limits decide.
            if (scaling3dMode == RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL &&
                !m_Device.HasFeature(Feature::MetalFxTemporal)) {
                if (m_Device.HasFeature(Feature::MetalFxSpatial)) {
                    // Prefer MetalFX spatial if it is supported, which will be much more efficient than FSR2,
                    // as the hardware already will struggle with FSR2.
                    scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_METALFX_SPATIAL;
                    WarnPrintOnce(WARNING_METALFX_TEMPORAL_TO_SPATIAL,
                                  "MetalFX temporal upscaling is not supported by the current renderer or hardware. "
                                  "Falling back to MetalFX Spatial scaling.");
                } else {
                    scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_FSR2;
                    WarnPrintOnce(WARNING_METALFX_TEMPORAL_TO_FSR2, "MetalFX upscaling is not supported by the current "
                                                                    "renderer or hardware. Falling back to FSR 2 "
                                                                    "scaling.");
                }
                scalingType = RSE::scaling_3d_mode_type(scaling3dMode);
            }

            if (scaling3dMode == RSE::VIEWPORT_SCALING_3D_MODE_METALFX_SPATIAL &&
                !m_Device.HasFeature(Feature::MetalFxSpatial)) {
                scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_FSR;
                WarnPrintOnce(WARNING_METALFX_SPATIAL_TO_FSR, "MetalFX spatial upscaling is not supported by the "
                                                              "current renderer or hardware. Falling back to FSR "
                                                              "scaling.");
            }

            // If MetalFX Temporal upscaling is supported, verify limits.
            if (scaling3dMode == RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL) {
                const double minScale =
                    static_cast<double>(m_Device.LimitGet(Limit::MetalFxTemporalScalerMinScale)) / kMetalFxScaleUnits;
                const double maxScale =
                    static_cast<double>(m_Device.LimitGet(Limit::MetalFxTemporalScalerMaxScale)) / kMetalFxScaleUnits;
                if (static_cast<double>(scaling3dScale) < minScale || static_cast<double>(scaling3dScale) > maxScale) {
                    scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_FSR2;
                    WarnPrintOnce(WARNING_METALFX_TEMPORAL_SCALE_LIMITS,
                                  std::format("MetalFX temporal upscaling scale is outside limits; scale must be "
                                              "between {:f} and {:f}. Falling back to FSR 2 3D resolution scaling.",
                                              minScale, maxScale));
                } else if (msaa3d != RSE::VIEWPORT_MSAA_DISABLED) {
                    WarnPrintOnce(WARNING_METALFX_TEMPORAL_MSAA, "MetalFX temporal upscaling does not support 3D "
                                                                 "MSAA. Disabling 3D MSAA internally.");
                    msaa3d = RSE::VIEWPORT_MSAA_DISABLED;
                }
            }

            const bool scaling3dIsNotBilinear = scaling3dMode != RSE::VIEWPORT_SCALING_3D_MODE_OFF &&
                                                scaling3dMode != RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR;
            bool useTaa = viewport->useTaa;

            if (scaling3dIsNotBilinear && scaling3dScale >= (kUnitScale + EPSILON)) {
                // FSR, MetalFX, and nearest-neighbor scaling are not designed for downsampling.
                // Fall back to bilinear scaling.
                WarnPrintOnce(WARNING_UPSCALER_DOWNSAMPLING, "FSR, MetalFX, and nearest-neighbor 3D resolution scaling "
                                                             "are not designed for downsampling. Falling back to "
                                                             "bilinear 3D resolution scaling.");
                scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR;
                scalingType = RSE::scaling_3d_mode_type(scaling3dMode);
            }

            if (scaling3dIsNotBilinear && scaling3dMode != RSE::VIEWPORT_SCALING_3D_MODE_NEAREST &&
                !upscalerAvailable) {
                // FSR is not actually available.
                // Fall back to bilinear scaling.
                WarnPrintOnce(WARNING_FSR_UNAVAILABLE, "FSR 3D resolution scaling is not available. Falling back to "
                                                       "bilinear 3D resolution scaling.");
                scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR;
                scalingType = RSE::scaling_3d_mode_type(scaling3dMode);
            }

            if (useTaa && scalingType == RSE::VIEWPORT_SCALING_3D_TYPE_TEMPORAL) {
                // Temporal upscalers can't be used with TAA.
                // Turn it off and prefer using the temporal upscaler.
                WarnPrintOnce(WARNING_TEMPORAL_UPSCALER_TAA, "FSR 2 or MetalFX Temporal is not compatible with TAA. "
                                                             "Disabling TAA internally.");
                useTaa = false;
            }

            int targetWidth;
            int targetHeight;
            int renderWidth;
            int renderHeight;

            switch (scaling3dMode) {
            case RSE::VIEWPORT_SCALING_3D_MODE_BILINEAR:
            case RSE::VIEWPORT_SCALING_3D_MODE_NEAREST:
                // Clamp 3D rendering resolution to reasonable values supported on most hardware.
                // This prevents freezing the engine or outright crashing on lower-end GPUs.
                targetWidth = viewport->size.x;
                targetHeight = viewport->size.y;
                renderWidth = static_cast<int>(
                    Math::Clamp(static_cast<float>(targetWidth) * scaling3dScale, kMinRenderSizePx, kMaxRenderSizePx));
                renderHeight = static_cast<int>(
                    Math::Clamp(static_cast<float>(targetHeight) * scaling3dScale, kMinRenderSizePx, kMaxRenderSizePx));
                break;
            case RSE::VIEWPORT_SCALING_3D_MODE_METALFX_SPATIAL:
            case RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL:
            case RSE::VIEWPORT_SCALING_3D_MODE_FSR:
            case RSE::VIEWPORT_SCALING_3D_MODE_FSR2:
                targetWidth = viewport->size.x;
                targetHeight = viewport->size.y;
                // target_width / (target_width * scaling)
                renderWidth = static_cast<int>(std::max(
                    static_cast<double>(static_cast<float>(targetWidth) * scaling3dScale), kMinUpscaledRenderSizePx));
                renderHeight = static_cast<int>(std::max(
                    static_cast<double>(static_cast<float>(targetHeight) * scaling3dScale), kMinUpscaledRenderSizePx));
                break;
            case RSE::VIEWPORT_SCALING_3D_MODE_OFF:
                targetWidth = viewport->size.x;
                targetHeight = viewport->size.y;
                renderWidth = targetWidth;
                renderHeight = targetHeight;
                break;
            default:
                // This is an unknown mode.
                WarnPrintOnce(WARNING_UNKNOWN_SCALING_MODE,
                              std::format("Unknown scaling mode: {}. Disabling 3D resolution scaling.",
                                          static_cast<int>(scaling3dMode)));
                scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_OFF;
                scaling3dScale = kNoScaling;
                targetWidth = viewport->size.x;
                targetHeight = viewport->size.y;
                renderWidth = targetWidth;
                renderHeight = targetHeight;
                break;
            }

            std::uint32_t jitterPhaseCount = kNoJitterPhases;
            if (scalingType == RSE::VIEWPORT_SCALING_3D_TYPE_TEMPORAL) {
                // Implementation has been copied from ffxFsr2GetJitterPhaseCount.
                // Also used for MetalFX Temporal scaling.
                jitterPhaseCount = static_cast<std::uint32_t>(
                    kFsr2BaseJitterPhases * std::pow(static_cast<float>(targetWidth) / static_cast<float>(renderWidth),
                                                     kFsr2JitterPhaseExponent));
            } else if (useTaa) {
                // Default jitter count for TAA.
                jitterPhaseCount = kTaaJitterPhaseCount;
            }

            viewport->internalSize = Math::IVec2(renderWidth, renderHeight);
            viewport->jitterPhaseCount = jitterPhaseCount;

            // At resolution scales lower than 1.0, use negative texture mipmap bias
            // to compensate for the loss of sharpness.
            const float textureMipmapBias =
                static_cast<float>(std::log2(std::min(static_cast<double>(scaling3dScale), kUnitScale)) +
                                   static_cast<double>(viewport->textureMipmapBias));

            RenderSceneBuffersConfiguration rbConfig;
            rbConfig.SetRenderTarget(viewport->renderTarget);
            rbConfig.SetInternalSize(Math::IVec2(renderWidth, renderHeight));
            rbConfig.SetTargetSize(Math::IVec2(targetWidth, targetHeight));
            rbConfig.SetViewCount(viewport->viewCount);
            rbConfig.SetScaling3dMode(scaling3dMode);
            rbConfig.SetMsaa3d(msaa3d);
            rbConfig.SetScreenSpaceAa(viewport->screenSpaceAa);
            rbConfig.SetFsrSharpness(viewport->fsrSharpness);
            rbConfig.SetTextureMipmapBias(textureMipmapBias);
            rbConfig.SetAnisotropicFilteringLevel(viewport->anisotropicFilteringLevel);
            rbConfig.SetUseTaa(useTaa);
            rbConfig.SetUseDebanding(viewport->useDebanding);

            viewport->renderBuffers->Configure(&rbConfig);
        }
    }
}

void RendererViewport::Draw3d(Viewport *viewport) {
    RUNIC_RENDER_TIMESTAMP(m_Utilities, "> Render 3D Scene");

    if (viewport->useOcclusionCulling) {
        if (viewport->occlusionBufferDirty) {
            const float aspect = static_cast<float>(viewport->size.x) / static_cast<float>(viewport->size.y);
            const Core::WorkerPool *pool = m_Device.GetWorkerPool();
            int maxSize = m_OcclusionRaysPerThread *
                          static_cast<int>(pool != nullptr ? pool->WorkerCount() : Core::kSingleWorker);

            const int viewportSize = viewport->size.x * viewport->size.y;
            // At least one depth pixel for every 16x16 region. At most one depth pixel for every 2x2 region.
            maxSize = Clamp(maxSize, viewportSize / (kOcclusionCoarsestRegion * kOcclusionCoarsestRegion),
                            viewportSize / (kOcclusionFinestRegion * kOcclusionFinestRegion));

            const float height = std::sqrt(static_cast<float>(maxSize) / aspect);
            const Math::IVec2 newSize = Math::IVec2(static_cast<int>(height * aspect), static_cast<int>(height));
            m_OcclusionCull.BufferSetSize(viewport->self, newSize);
            viewport->occlusionBufferDirty = false;
        }
    }

    const float screenMeshLodThreshold = viewport->meshLodThreshold / static_cast<float>(viewport->size.x);
    if (m_Scene.renderCamera) {
        m_Scene.renderCamera(viewport->renderBuffers, viewport->camera, viewport->scenario, viewport->self,
                             Math::Vec2(viewport->internalSize), viewport->jitterPhaseCount, screenMeshLodThreshold,
                             viewport->shadowAtlas, viewport->windowOutputMaxValue, &viewport->renderInfo);
    }

    RUNIC_RENDER_TIMESTAMP(m_Utilities, "< Render 3D Scene");
}

void RendererViewport::DrawViewport(Viewport *viewport) {
    if (viewport->measureRenderTime) {
        const std::string rtId = TimestampId(kTimestampBegin, viewport->self);
        m_Utilities.CaptureTimestamp(rtId);
        m_TimestampVpMap[rtId] = viewport->self;
    }

    // The Compatibility renderer makes the viewport's window current here (gl_window_make_current): excluded.

    /* Camera should always be BEFORE any other 3D */

    const bool canDraw2d =
        !viewport->disable2d && viewport->viewCount == 1; // Stereo rendering does not support 2D, no depth data
    bool scenarioDrawCanvasBg = false; // draw canvas, or some layer of it, as BG for 3D instead of in front
    [[maybe_unused]] int scenarioCanvasMaxLayer = 0; // read by the canvases' drawing (REN-7)
    bool forceClearRenderTarget = false;

    for (int i = 0; i < RSE::VIEWPORT_RENDER_INFO_TYPE_MAX; i++) {
        for (int j = 0; j < RSE::VIEWPORT_RENDER_INFO_MAX; j++) {
            viewport->renderInfo.info[i][j] = 0;
        }
    }

    if (IsScenario(m_Scene, viewport->scenario)) {
        const Core::Rid environment = ScenarioGetEnvironment(m_Scene, viewport->scenario);
        if (m_SceneRender.IsEnvironment(environment)) {
            if (canDraw2d && !ViewportIsEnvironmentDisabled(viewport)) {
                scenarioDrawCanvasBg = m_SceneRender.EnvironmentGetBackground(environment) == RSE::ENV_BG_CANVAS;
                scenarioCanvasMaxLayer = m_SceneRender.EnvironmentGetCanvasMaxLayer(environment);
            } else if (m_SceneRender.EnvironmentGetBackground(environment) == RSE::ENV_BG_CANVAS) {
                // The scene renderer will still copy over the last frame, so we need to clear the render target.
                forceClearRenderTarget = true;
            }
        }

        viewport->windowOutputMaxValue = kSdrWindowOutputMaxValue;
        // RD_ENABLED: the device is always there.
        const WindowId parentWindow = GetContainingWindow(viewport);
        if (parentWindow != kInvalidWindowId) {
            ContextDriver *contextDriver = m_Device.GetContextDriver();
            if (contextDriver->WindowGetHdrOutputEnabled(parentWindow)) {
                viewport->windowOutputMaxValue = contextDriver->WindowGetOutputMaxLinearValue(parentWindow);
            }
        }
    }

    const bool canDraw3d = IsCamera(m_Scene, viewport->camera) && !viewport->disable3d;

    // XR_DISABLED: the warning for a viewport marked use_xr whose camera is not an XRCamera3D is not built.

    if ((scenarioDrawCanvasBg || canDraw3d) && !viewport->renderBuffers) {
        // wants to draw 3D but there is no render buffer, create
        viewport->renderBuffers = m_SceneRender.RenderBuffersCreate();
        Configure3dRenderBuffers(viewport);
    }

    const Math::Vec4 bgcolor =
        viewport->transparentBg ? kTransparentClearColor : m_TextureStorage.GetDefaultClearColor();

    if (viewport->clearMode != RSE::VIEWPORT_CLEAR_NEVER) {
        m_TextureStorage.RenderTargetRequestClear(viewport->renderTarget, bgcolor);
        if (viewport->clearMode == RSE::VIEWPORT_CLEAR_ONLY_NEXT_FRAME) {
            viewport->clearMode = RSE::VIEWPORT_CLEAR_NEVER;
        }
    }

    if (!scenarioDrawCanvasBg && canDraw3d) {
        if (forceClearRenderTarget) {
            m_TextureStorage.RenderTargetDoClearRequest(viewport->renderTarget);
        }
        Draw3d(viewport);
    }

    if (canDraw2d) {
        // The canvases come with REN-7 (viewport_attach_canvas): until then no canvas is attached, and what follows is
        // Godot's path without one. With canvases, their 2D lights are culled and their shadows rendered here, and
        // each canvas is rendered in its layer's order, the 3D scene drawn below the environment's canvas_max_layer.

        if (viewport->sdfActive) {
            // Process SDF: the canvases' occluders (render_sdf), REN-7. Only a canvas that used the SDF sets it.
        } else {
            m_TextureStorage.RenderTargetMarkSdfEnabled(viewport->renderTarget, false);
        }

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "Cull 2D Lights");

        if (scenarioDrawCanvasBg) {
            // There may be an outstanding clear request if a clear was requested, but no 2D elements were drawn.
            // Clear now otherwise we copy over garbage from the render target.
            m_TextureStorage.RenderTargetDoClearRequest(viewport->renderTarget);
            if (!canDraw3d) {
                if (m_Scene.renderEmptyScene) {
                    m_Scene.renderEmptyScene(viewport->renderBuffers, viewport->scenario, viewport->shadowAtlas,
                                             viewport->windowOutputMaxValue);
                }
            } else {
                Draw3d(viewport);
            }
        }
    }

    if (m_TextureStorage.RenderTargetIsClearRequested(viewport->renderTarget)) {
        // was never cleared in the end, force clear it
        m_TextureStorage.RenderTargetDoClearRequest(viewport->renderTarget);
    }

    if (m_TextureStorage.RenderTargetGetMsaaNeedsResolve(viewport->renderTarget)) {
        WarnPrintOnce(WARNING_MSAA_2D_WITHOUT_2D,
                      "2D MSAA is enabled while there is no 2D content. Disable 2D MSAA for "
                      "better performance.");
        m_TextureStorage.RenderTargetDoMsaaResolve(viewport->renderTarget);
    }

    if (viewport->measureRenderTime) {
        const std::string rtId = TimestampId(kTimestampEnd, viewport->self);
        m_Utilities.CaptureTimestamp(rtId);
        m_TimestampVpMap[rtId] = viewport->self;
    }
}

WindowId RendererViewport::GetContainingWindow(Viewport *viewport) {
    if (viewport->viewportToScreen != kInvalidWindowId) {
        return viewport->viewportToScreen;
    }

    if (viewport->parent.IsValid()) {
        Viewport *parent = m_ViewportOwner.GetOrNull(viewport->parent);
        if (parent) {
            return GetContainingWindow(parent);
        }
    }

    return kInvalidWindowId;
}

void RendererViewport::DrawViewports(bool swapBuffers) {
    RUNIC_RENDER_ZONE_GROUPED_FIRST(profileZone, "prepare viewports");
    m_TimestampVpMap.clear();

    // XR_DISABLED: the XR server's primary interface is not fetched.

    if (m_EditorHint) {
        m_TextureStorage.SetDefaultClearColor(kDefaultClearColorSetting);
    }

    if (m_SortedActiveViewportsDirty) {
        RUNIC_RENDER_ZONE_GROUPED(profileZone, "SortActiveViewports");
        m_SortedActiveViewports = SortActiveViewports();
        m_SortedActiveViewportsDirty = false;
    }

    // Godot's HashMap keeps its screens in the order they were added.
    std::vector<std::pair<WindowId, std::vector<RenderingServerTypes::BlitToScreen>>> blitToScreenList;
    // draw viewports
    RUNIC_RENDER_TIMESTAMP(m_Utilities, "> Render Viewports");

    RUNIC_RENDER_ZONE_GROUPED(profileZone, "render viewports");

    // determine what is visible
    m_DrawViewportsPass++;
    for (int i = static_cast<int>(m_SortedActiveViewports.size()) - 1; i >= 0;
         i--) { // to compute parent dependency, must go in reverse draw order

        Viewport *vp = m_SortedActiveViewports[i];

        if (vp->updateMode == RSE::VIEWPORT_UPDATE_DISABLED) {
            continue;
        }

        if (!vp->renderTarget.IsValid()) {
            continue;
        }
        // ERR_CONTINUE(!vp->render_target.is_valid());

        bool visible = vp->viewportToScreenRect != Math::Rect();

        // XR_DISABLED: an XR viewport is visible when the XR interface is.
        {
            if (vp->updateMode == RSE::VIEWPORT_UPDATE_ALWAYS || vp->updateMode == RSE::VIEWPORT_UPDATE_ONCE) {
                visible = true;
            }

            if (vp->updateMode == RSE::VIEWPORT_UPDATE_WHEN_VISIBLE &&
                m_TextureStorage.RenderTargetWasUsed(vp->renderTarget)) {
                visible = true;
            }

            if (vp->updateMode == RSE::VIEWPORT_UPDATE_WHEN_PARENT_VISIBLE) {
                Viewport *parent = m_ViewportOwner.GetOrNull(vp->parent);
                if (parent && parent->lastPass == m_DrawViewportsPass) {
                    visible = true;
                }
            }
        }

        visible = visible && vp->size.x > kLargestUndrawnSizePx && vp->size.y > kLargestUndrawnSizePx &&
                  vp->viewCount > kNoViews;

        if (visible) {
            vp->lastPass = m_DrawViewportsPass;
        }
    }

    int verticesDrawn = 0;
    int objectsDrawn = 0;
    int drawCallsUsed = 0;

    for (int i = 0; i < static_cast<int>(m_SortedActiveViewports.size()); i++) {
        // TODO Somehow print the index
        RUNIC_RENDER_ZONE("render viewport");

        Viewport *vp = m_SortedActiveViewports[i];

        if (vp->lastPass != m_DrawViewportsPass) {
            continue; // should not draw
        }

        RUNIC_RENDER_TIMESTAMP(m_Utilities, "> Render Viewport " + std::to_string(i));

        m_TextureStorage.RenderTargetSetAsUnused(vp->renderTarget);
        // XR_DISABLED: an XR viewport's frame (pre_draw_viewport, the render target's overrides and render region,
        // post_draw_viewport's blits) is not built.
        {
            m_SceneRender.SetDebugDrawMode(vp->debugDraw);

            // render standard mono camera
            DrawViewport(vp);

            if (vp->viewportToScreen != kInvalidWindowId &&
                (!vp->viewportRenderDirectToScreen || !m_Compositor.IsLowEnd())) {
                // copy to screen if set as such
                RenderingServerTypes::BlitToScreen blit;
                blit.renderTarget = vp->renderTarget;
                if (vp->viewportToScreenRect != Math::Rect()) {
                    blit.dstRect.position = Math::IVec2(vp->viewportToScreenRect.position);
                    blit.dstRect.size = Math::IVec2(vp->viewportToScreenRect.size);
                } else {
                    blit.dstRect.position = Math::IVec2(0);
                    blit.dstRect.size = vp->size;
                }

                if (m_Compositor.IsOpengl()) {
                    m_Compositor.BlitRenderTargetsToScreen(vp->viewportToScreen, &blit, 1);
                    m_Compositor.GlEndFrame(swapBuffers);
                } else {
                    auto blits = std::find_if(blitToScreenList.begin(), blitToScreenList.end(),
                                              [&](const auto &entry) { return entry.first == vp->viewportToScreen; });
                    if (blits == blitToScreenList.end()) {
                        blits = blitToScreenList.emplace(blitToScreenList.end(), vp->viewportToScreen,
                                                         std::vector<RenderingServerTypes::BlitToScreen>());
                    }
                    blits->second.push_back(blit);
                }
            }
        }

        if (vp->updateMode == RSE::VIEWPORT_UPDATE_ONCE) {
            vp->updateMode = RSE::VIEWPORT_UPDATE_DISABLED;
        }
        RUNIC_RENDER_TIMESTAMP(m_Utilities, "< Render Viewport " + std::to_string(i));

        const auto &info = vp->renderInfo.info;
        // 3D render info.
        objectsDrawn += info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME] +
                        info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME];
        verticesDrawn += info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME] +
                         info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME];
        drawCallsUsed += info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE][RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME] +
                         info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW][RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME];
        // 2D render info.
        objectsDrawn += info[RSE::VIEWPORT_RENDER_INFO_TYPE_CANVAS][RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME];
        verticesDrawn += info[RSE::VIEWPORT_RENDER_INFO_TYPE_CANVAS][RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME];
        drawCallsUsed += info[RSE::VIEWPORT_RENDER_INFO_TYPE_CANVAS][RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME];
    }
    m_SceneRender.SetDebugDrawMode(RSE::VIEWPORT_DEBUG_DRAW_DISABLED);

    m_TotalObjectsDrawn = objectsDrawn;
    m_TotalVerticesDrawn = verticesDrawn;
    m_TotalDrawCallsUsed = drawCallsUsed;

    RUNIC_RENDER_TIMESTAMP(m_Utilities, "< Render Viewports");

    RUNIC_RENDER_ZONE_GROUPED(profileZone, "compositor->BlitRenderTargetsToScreen");
    if (swapBuffers && !blitToScreenList.empty()) {
        for (const auto &[screen, blits] : blitToScreenList) {
            m_Compositor.BlitRenderTargetsToScreen(screen, blits.data(), static_cast<int>(blits.size()));
        }
    }
}

Core::Rid RendererViewport::ViewportAllocate() { return m_ViewportOwner.AllocateRid(); }

void RendererViewport::ViewportInitialize(Core::Rid rid) {
    m_ViewportOwner.InitializeRid(rid);
    Viewport *viewport = m_ViewportOwner.GetOrNull(rid);
    viewport->self = rid;
    viewport->renderTarget = m_TextureStorage.RenderTargetCreate();
    viewport->shadowAtlas = kNoShadowAtlas; // RSG::light_storage->shadow_atlas_create: checkpoint 3
    viewport->viewportRenderDirectToScreen = false;
    viewport->fsrEnabled = !m_Compositor.IsLowEnd() && !viewport->disable3d;
}

void RendererViewport::ViewportSetScaling3dMode(Core::Rid viewportRid, RSE::ViewportScaling3DMode mode) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    const std::string &renderingMethod = m_RenderingMethod;
    if (renderingMethod != kRenderingMethodForwardPlus) {
        if (mode == RSE::VIEWPORT_SCALING_3D_MODE_FSR) {
            WarnPrintOnce(WARNING_FSR1_FORWARD_PLUS_ONLY,
                          "FSR1 3D scaling is only available when using the Forward+ renderer.");
            return;
        }
        if (mode == RSE::VIEWPORT_SCALING_3D_MODE_FSR2) {
            WarnPrintOnce(WARNING_FSR2_FORWARD_PLUS_ONLY,
                          "FSR2 3D scaling is only available when using the Forward+ renderer.");
            return;
        }
        if (mode == RSE::VIEWPORT_SCALING_3D_MODE_METALFX_TEMPORAL) {
            WarnPrintOnce(WARNING_METALFX_TEMPORAL_FORWARD_PLUS_ONLY,
                          "MetalFX Temporal 3D scaling is only available when using the Forward+ renderer.");
            return;
        }
    }
    if (renderingMethod == kRenderingMethodGlCompatibility && mode == RSE::VIEWPORT_SCALING_3D_MODE_METALFX_SPATIAL) {
        WarnPrintOnce(WARNING_METALFX_SPATIAL_NOT_COMPATIBILITY,
                      "MetalFX Spatial 3D scaling is only available when using the Forward+ or Mobile renderer.");
        return;
    }

    if (viewport->scaling3dMode == mode) {
        return;
    }

    const bool motionVectorsBefore = ViewportRequiresMotionVectors(viewport);
    viewport->scaling3dMode = mode;

    const bool motionVectorsAfter = ViewportRequiresMotionVectors(viewport);
    if (motionVectorsBefore != motionVectorsAfter) {
        m_NumViewportsWithMotionVectors += motionVectorsAfter ? 1 : -1;
    }

    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetFsrSharpness(Core::Rid viewportRid, float sharpness) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->fsrSharpness = sharpness;
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetTextureMipmapBias(Core::Rid viewportRid, float mipmapBias) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->textureMipmapBias = mipmapBias;
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetAnisotropicFilteringLevel(
    Core::Rid viewportRid, RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->anisotropicFilteringLevel = anisotropicFilteringLevel;
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetScaling3dScale(Core::Rid viewportRid, float scaling3dScale) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    // Clamp to reasonable values that are actually useful.
    // Values above 2.0 don't serve a practical purpose since the viewport
    // isn't displayed with mipmaps.
    const double clamped = Math::Clamp(static_cast<double>(scaling3dScale), kMinScaling3dScale, kMaxScaling3dScale);
    if (static_cast<double>(viewport->scaling3dScale) == clamped) {
        return;
    }

    viewport->scaling3dScale = static_cast<float>(clamped);
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetSize(Core::Rid viewportRid, int width, int height, int viewCount) {
    RUNIC_ERR_FAIL_COND(width < 0 || height < 0 || viewCount < 0);
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    ViewportSetSizeInternal(viewport, width, height, static_cast<std::uint32_t>(viewCount));
}

void RendererViewport::ViewportSetSizeInternal(Viewport *viewport, int width, int height, std::uint32_t viewCount) {
    const Math::IVec2 newSize(width, height);
    if (viewport->size != newSize || viewport->viewCount != viewCount) {
        viewport->size = newSize;
        viewport->viewCount = viewCount;

        m_TextureStorage.RenderTargetSetSize(viewport->renderTarget, width, height, viewCount);
        Configure3dRenderBuffers(viewport);

        viewport->occlusionBufferDirty = true;
    }
}

bool RendererViewport::ViewportRequiresMotionVectors(Viewport *viewport) {
    return viewport->useTaa ||
           RSE::scaling_3d_mode_type(viewport->scaling3dMode) == RSE::VIEWPORT_SCALING_3D_TYPE_TEMPORAL ||
           viewport->debugDraw == RSE::VIEWPORT_DEBUG_DRAW_MOTION_VECTORS || viewport->forceMotionVectors;
}

void RendererViewport::ViewportSetActive(Core::Rid viewportRid, bool active) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (active) {
        RUNIC_ERR_FAIL_COND_MSG(std::find(m_ActiveViewports.begin(), m_ActiveViewports.end(), viewport) !=
                                    m_ActiveViewports.end(),
                                "Can't make active a Viewport that is already active.");
        viewport->occlusionBufferDirty = true;
        m_ActiveViewports.push_back(viewport);
    } else {
        const auto found = std::find(m_ActiveViewports.begin(), m_ActiveViewports.end(), viewport);
        if (found != m_ActiveViewports.end()) {
            m_ActiveViewports.erase(found);
        }
    }

    m_SortedActiveViewportsDirty = true;
}

void RendererViewport::ViewportSetParentViewport(Core::Rid viewportRid, Core::Rid parentViewport) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->parent = parentViewport;
}

void RendererViewport::ViewportSetClearMode(Core::Rid viewportRid, RSE::ViewportClearMode clearMode) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->clearMode = clearMode;
}

void RendererViewport::ViewportAttachToScreen(Core::Rid viewportRid, const Math::Rect &rect, WindowId screen) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (screen != kInvalidWindowId) {
        // If using OpenGL we can optimize this operation by rendering directly to system_fbo
        // instead of rendering to fbo and copying to system_fbo after
        if (m_Compositor.IsLowEnd() && viewport->viewportRenderDirectToScreen) {
            m_TextureStorage.RenderTargetSetSize(viewport->renderTarget, static_cast<int>(rect.size.x),
                                                 static_cast<int>(rect.size.y), viewport->viewCount);
            m_TextureStorage.RenderTargetSetPosition(viewport->renderTarget, static_cast<int>(rect.position.x),
                                                     static_cast<int>(rect.position.y));
        }

        viewport->viewportToScreenRect = rect;
        viewport->viewportToScreen = screen;
    } else {
        // if render_direct_to_screen was used, reset size and position
        if (m_Compositor.IsLowEnd() && viewport->viewportRenderDirectToScreen) {
            m_TextureStorage.RenderTargetSetPosition(viewport->renderTarget, kRenderTargetOrigin, kRenderTargetOrigin);
            m_TextureStorage.RenderTargetSetSize(viewport->renderTarget, viewport->size.x, viewport->size.y,
                                                 viewport->viewCount);
        }

        viewport->viewportToScreenRect = Math::Rect();
        viewport->viewportToScreen = kInvalidWindowId;
    }
}

void RendererViewport::ViewportSetRenderDirectToScreen(Core::Rid viewportRid, bool enable) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (enable == viewport->viewportRenderDirectToScreen) {
        return;
    }

    // if disabled, reset render_target size and position
    if (!enable) {
        m_TextureStorage.RenderTargetSetPosition(viewport->renderTarget, kRenderTargetOrigin, kRenderTargetOrigin);
        m_TextureStorage.RenderTargetSetSize(viewport->renderTarget, viewport->size.x, viewport->size.y,
                                             viewport->viewCount);
    }

    m_TextureStorage.RenderTargetSetDirectToScreen(viewport->renderTarget, enable);
    viewport->viewportRenderDirectToScreen = enable;

    // if attached to screen already, setup screen size and position, this needs to happen after setting flag to avoid
    // an unnecessary buffer allocation
    if (m_Compositor.IsLowEnd() && viewport->viewportToScreenRect != Math::Rect() && enable) {
        m_TextureStorage.RenderTargetSetSize(
            viewport->renderTarget, static_cast<int>(viewport->viewportToScreenRect.size.x),
            static_cast<int>(viewport->viewportToScreenRect.size.y), viewport->viewCount);
        m_TextureStorage.RenderTargetSetPosition(viewport->renderTarget,
                                                 static_cast<int>(viewport->viewportToScreenRect.position.x),
                                                 static_cast<int>(viewport->viewportToScreenRect.position.y));
    }
}

void RendererViewport::ViewportSetUpdateMode(Core::Rid viewportRid, RSE::ViewportUpdateMode mode) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->updateMode = mode;
}

RSE::ViewportUpdateMode RendererViewport::ViewportGetUpdateMode(Core::Rid viewportRid) const {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, RSE::VIEWPORT_UPDATE_DISABLED);

    return viewport->updateMode;
}

Core::Rid RendererViewport::ViewportGetRenderTarget(Core::Rid viewportRid) const {
    const Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, Core::Rid());

    return viewport->renderTarget;
}

Core::Rid RendererViewport::ViewportGetTexture(Core::Rid viewportRid) const {
    const Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, Core::Rid());

    return m_TextureStorage.RenderTargetGetTexture(viewport->renderTarget);
}

Core::Rid RendererViewport::ViewportGetOccluderDebugTexture(Core::Rid viewportRid) const {
    const Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, Core::Rid());

    if (viewport->useOcclusionCulling && viewport->debugDraw == RSE::VIEWPORT_DEBUG_DRAW_OCCLUDERS) {
        return m_OcclusionCull.BufferGetDebugTexture(viewportRid);
    }
    return Core::Rid();
}

void RendererViewport::ViewportSetPrevCameraData(Core::Rid viewportRid,
                                                 const RendererSceneRender::CameraData *cameraData) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);
    const std::uint64_t frame = m_Compositor.GetFrameNumber();
    if (viewport->prevCameraDataFrame != frame) {
        viewport->prevCameraData = *cameraData;
        viewport->prevCameraDataFrame = frame;
    }
}

const RendererSceneRender::CameraData *RendererViewport::ViewportGetPrevCameraData(Core::Rid viewportRid) {
    const Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, nullptr);
    return &viewport->prevCameraData;
}

void RendererViewport::ViewportSetDisable2d(Core::Rid viewportRid, bool disable) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->disable2d = disable;
}

void RendererViewport::ViewportSetEnvironmentMode(Core::Rid viewportRid, RSE::ViewportEnvironmentMode mode) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->disableEnvironment = mode;
}

bool RendererViewport::ViewportIsEnvironmentDisabled(Viewport *viewport) {
    RUNIC_ERR_FAIL_NULL_V(viewport, false);

    if (viewport->parent.IsValid() && viewport->disableEnvironment == RSE::VIEWPORT_ENVIRONMENT_INHERIT) {
        Viewport *parent = m_ViewportOwner.GetOrNull(viewport->parent);
        return ViewportIsEnvironmentDisabled(parent);
    }
    return viewport->disableEnvironment == RSE::VIEWPORT_ENVIRONMENT_DISABLED;
}

void RendererViewport::ViewportSetDisable3d(Core::Rid viewportRid, bool disable) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->disable3d = disable;
}

void RendererViewport::ViewportAttachCamera(Core::Rid viewportRid, Core::Rid camera) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->camera = camera;
}

void RendererViewport::ViewportSetScenario(Core::Rid viewportRid, Core::Rid scenario) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (viewport->scenario.IsValid() && m_Scene.scenarioRemoveViewportVisibilityMask) {
        m_Scene.scenarioRemoveViewportVisibilityMask(viewport->scenario, viewportRid);
    }

    viewport->scenario = scenario;
    if (viewport->useOcclusionCulling) {
        m_OcclusionCull.BufferSetScenario(viewportRid, scenario);
    }
}

void RendererViewport::ViewportSetTransparentBackground(Core::Rid viewportRid, bool enabled) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);
    if (viewport->transparentBg == enabled) {
        return;
    }

    m_TextureStorage.RenderTargetSetTransparent(viewport->renderTarget, enabled);
    viewport->transparentBg = enabled;
}

void RendererViewport::ViewportSetPositionalShadowAtlasSize(Core::Rid viewportRid, int size, bool use16Bits) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->shadowAtlasSize = size;
    viewport->shadowAtlas16Bits = use16Bits;

    // RSG::light_storage->shadow_atlas_set_size: the light storage's shadow atlas, checkpoint 3.
}

void RendererViewport::ViewportSetMsaa2d(Core::Rid viewportRid, RSE::ViewportMSAA msaa) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (viewport->msaa2d == msaa) {
        return;
    }
    viewport->msaa2d = msaa;
    m_TextureStorage.RenderTargetSetMsaa(viewport->renderTarget, msaa);
}

void RendererViewport::ViewportSetMsaa3d(Core::Rid viewportRid, RSE::ViewportMSAA msaa) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (viewport->msaa3d == msaa) {
        return;
    }
    viewport->msaa3d = msaa;
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetUseHdr2d(Core::Rid viewportRid, bool useHdr2d) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (viewport->useHdr2d == useHdr2d) {
        return;
    }
    viewport->useHdr2d = useHdr2d;
    m_TextureStorage.RenderTargetSetUseHdr(viewport->renderTarget, useHdr2d);
    Configure3dRenderBuffers(viewport);
}

bool RendererViewport::ViewportIsUsingHdr2d(Core::Rid viewportRid) const {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, false);

    return viewport->useHdr2d;
}

void RendererViewport::ViewportSetScreenSpaceAa(Core::Rid viewportRid, RSE::ViewportScreenSpaceAA mode) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (m_RenderingMethod == kRenderingMethodGlCompatibility && mode != RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED) {
        WarnPrintOnce(WARNING_SCREEN_SPACE_AA_NOT_COMPATIBILITY,
                      "Screen-space AA is only available when using the Forward+ or Mobile renderer.");
        return;
    }

    if (viewport->screenSpaceAa == mode) {
        return;
    }
    viewport->screenSpaceAa = mode;
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetUseTaa(Core::Rid viewportRid, bool useTaa) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (m_RenderingMethod != kRenderingMethodForwardPlus) {
        WarnPrintOnce(WARNING_TAA_FORWARD_PLUS_ONLY, "TAA is only available when using the Forward+ renderer.");
        return;
    }

    if (viewport->useTaa == useTaa) {
        return;
    }

    const bool motionVectorsBefore = ViewportRequiresMotionVectors(viewport);
    viewport->useTaa = useTaa;

    const bool motionVectorsAfter = ViewportRequiresMotionVectors(viewport);
    if (motionVectorsBefore != motionVectorsAfter) {
        m_NumViewportsWithMotionVectors += motionVectorsAfter ? 1 : -1;
    }

    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetUseDebanding(Core::Rid viewportRid, bool useDebanding) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (viewport->useDebanding == useDebanding) {
        return;
    }
    viewport->useDebanding = useDebanding;
    m_TextureStorage.RenderTargetSetUseDebanding(viewport->renderTarget, useDebanding);
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetForceMotionVectors(Core::Rid viewportRid, bool forceMotionVectors) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    ViewportSetForceMotionVectorsInternal(viewport, forceMotionVectors);
}

void RendererViewport::ViewportSetForceMotionVectorsInternal(Viewport *viewport, bool forceMotionVectors) {
    if (viewport->forceMotionVectors == forceMotionVectors) {
        return;
    }

    const bool motionVectorsBefore = ViewportRequiresMotionVectors(viewport);
    viewport->forceMotionVectors = forceMotionVectors;

    const bool motionVectorsAfter = ViewportRequiresMotionVectors(viewport);
    if (motionVectorsBefore != motionVectorsAfter) {
        m_NumViewportsWithMotionVectors += motionVectorsAfter ? 1 : -1;
    }

    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetUseOcclusionCulling(Core::Rid viewportRid, bool useOcclusionCulling) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    if (viewport->useOcclusionCulling == useOcclusionCulling) {
        return;
    }
    viewport->useOcclusionCulling = useOcclusionCulling;

    if (viewport->useOcclusionCulling) {
        m_OcclusionCull.AddBuffer(viewportRid);
        m_OcclusionCull.BufferSetScenario(viewportRid, viewport->scenario);
    } else {
        m_OcclusionCull.RemoveBuffer(viewportRid);
    }

    viewport->occlusionBufferDirty = true;
}

void RendererViewport::ViewportSetOcclusionRaysPerThread(int raysPerThread) {
    if (m_OcclusionRaysPerThread == raysPerThread) {
        return;
    }

    m_OcclusionRaysPerThread = raysPerThread;

    for (Viewport *viewport : m_ActiveViewports) {
        viewport->occlusionBufferDirty = true;
    }
}

void RendererViewport::ViewportSetOcclusionCullingBuildQuality(RSE::ViewportOcclusionCullingBuildQuality quality) {
    m_OcclusionCull.SetBuildQuality(quality);
}

void RendererViewport::ViewportSetMeshLodThreshold(Core::Rid viewportRid, float pixels) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->meshLodThreshold = pixels;
}

int RendererViewport::ViewportGetRenderInfo(Core::Rid viewportRid, RSE::ViewportRenderInfoType type,
                                            RSE::ViewportRenderInfo info) {
    RUNIC_ERR_FAIL_INDEX_V(type, RSE::VIEWPORT_RENDER_INFO_TYPE_MAX, kInvalidRenderInfo);
    RUNIC_ERR_FAIL_INDEX_V(info, RSE::VIEWPORT_RENDER_INFO_MAX, kInvalidRenderInfo);

    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    if (!viewport) {
        return kNoRenderInfo; // there should be a lock here..
    }

    return viewport->renderInfo.info[type][info];
}

void RendererViewport::ViewportSetDebugDraw(Core::Rid viewportRid, RSE::ViewportDebugDraw draw) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    const bool motionVectorsBefore = ViewportRequiresMotionVectors(viewport);
    viewport->debugDraw = draw;

    const bool motionVectorsAfter = ViewportRequiresMotionVectors(viewport);
    if (motionVectorsBefore != motionVectorsAfter) {
        m_NumViewportsWithMotionVectors += motionVectorsAfter ? 1 : -1;
    }
}

void RendererViewport::ViewportSetMeasureRenderTime(Core::Rid viewportRid, bool enable) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->measureRenderTime = enable;
}

float RendererViewport::ViewportGetMeasuredRenderTimeCpu(Core::Rid viewportRid) const {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, kNoRenderTime);

    return static_cast<float>(static_cast<double>(viewport->timeCpuEnd - viewport->timeCpuBegin) /
                              kMicrosecondsPerMillisecond);
}

float RendererViewport::ViewportGetMeasuredRenderTimeGpu(Core::Rid viewportRid) const {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL_V(viewport, kNoRenderTime);

    return static_cast<float>(
        static_cast<double>((viewport->timeGpuEnd - viewport->timeGpuBegin) / kNanosecondsPerMicrosecond) /
        kMicrosecondsPerMillisecond);
}

void RendererViewport::ViewportSetSnap2dTransformsToPixel(Core::Rid viewportRid, bool enabled) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);
    viewport->snap2dTransformsToPixel = enabled;
}

void RendererViewport::ViewportSetSnap2dVerticesToPixel(Core::Rid viewportRid, bool enabled) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);
    viewport->snap2dVerticesToPixel = enabled;
}

void RendererViewport::ViewportSetDefaultCanvasItemTextureFilter(Core::Rid viewportRid,
                                                                 RSE::CanvasItemTextureFilter filter) {
    RUNIC_ERR_FAIL_COND_MSG(filter == RSE::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT,
                            "Viewport does not accept DEFAULT as texture filter (it's the topmost choice already).)");
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->textureFilter = filter;
}
void RendererViewport::ViewportSetDefaultCanvasItemTextureRepeat(Core::Rid viewportRid,
                                                                 RSE::CanvasItemTextureRepeat repeat) {
    RUNIC_ERR_FAIL_COND_MSG(repeat == RSE::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT,
                            "Viewport does not accept DEFAULT as texture repeat (it's the topmost choice already).)");
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    viewport->textureRepeat = repeat;
}

void RendererViewport::ViewportSetSdfOversizeAndScale(Core::Rid viewportRid, RSE::ViewportSDFOversize overSize,
                                                      RSE::ViewportSDFScale scale) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    m_TextureStorage.RenderTargetSetSdfSizeAndScale(viewport->renderTarget, overSize, scale);
}

Core::Rid RendererViewport::ViewportFindFromScreenAttachment(WindowId id) const {
    std::vector<Core::Rid> rids(m_ViewportOwner.GetRidCount());
    m_ViewportOwner.FillOwnedBuffer(rids.data());
    for (const Core::Rid &rid : rids) {
        Viewport *viewport = m_ViewportOwner.GetOrNull(rid);
        if (viewport->viewportToScreen == id) {
            return rid;
        }
    }
    return Core::Rid();
}

void RendererViewport::ViewportSetVrsMode(Core::Rid viewportRid, RSE::ViewportVRSMode mode) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    m_TextureStorage.RenderTargetSetVrsMode(viewport->renderTarget, mode);
    Configure3dRenderBuffers(viewport);
}

void RendererViewport::ViewportSetVrsUpdateMode(Core::Rid viewportRid, RSE::ViewportVRSUpdateMode mode) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    m_TextureStorage.RenderTargetSetVrsUpdateMode(viewport->renderTarget, mode);
}

void RendererViewport::ViewportSetVrsTexture(Core::Rid viewportRid, Core::Rid texture) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);

    m_TextureStorage.RenderTargetSetVrsTexture(viewport->renderTarget, texture);
    Configure3dRenderBuffers(viewport);
}

bool RendererViewport::Free(Core::Rid rid) {
    if (m_ViewportOwner.Owns(rid)) {
        Viewport *viewport = m_ViewportOwner.GetOrNull(rid);

        m_TextureStorage.RenderTargetFree(viewport->renderTarget);
        // RSG::light_storage->shadow_atlas_free: the light storage's shadow atlas, checkpoint 3.
        if (viewport->renderBuffers) {
            viewport->renderBuffers.reset();
        }

        // The canvases attached to it are removed here (viewport_remove_canvas): the canvas comes with REN-7.

        ViewportSetScenario(rid, Core::Rid());
        const auto active = std::find(m_ActiveViewports.begin(), m_ActiveViewports.end(), viewport);
        if (active != m_ActiveViewports.end()) {
            m_ActiveViewports.erase(active);
        }
        m_SortedActiveViewportsDirty = true;

        if (viewport->useOcclusionCulling) {
            m_OcclusionCull.RemoveBuffer(rid);
        }

        if (ViewportRequiresMotionVectors(viewport)) {
            m_NumViewportsWithMotionVectors--;
        }

        m_ViewportOwner.Free(rid);

        return true;
    }

    return false;
}

void RendererViewport::HandleTimestamp(const std::string &timestamp, std::uint64_t cpuTime, std::uint64_t gpuTime) {
    const auto vp = m_TimestampVpMap.find(timestamp);
    if (vp == m_TimestampVpMap.end()) {
        return;
    }

    Viewport *viewport = m_ViewportOwner.GetOrNull(vp->second);
    if (!viewport) {
        return;
    }

    if (timestamp.starts_with(kTimestampBegin)) {
        viewport->timeCpuBegin = cpuTime;
        viewport->timeGpuBegin = gpuTime;
    }

    if (timestamp.starts_with(kTimestampEnd)) {
        viewport->timeCpuEnd = cpuTime;
        viewport->timeGpuEnd = gpuTime;
    }
}

void RendererViewport::ViewportSetCanvasCullMask(Core::Rid viewportRid, std::uint32_t canvasCullMask) {
    Viewport *viewport = m_ViewportOwner.GetOrNull(viewportRid);
    RUNIC_ERR_FAIL_NULL(viewport);
    viewport->canvasCullMask = canvasCullMask;
}

int RendererViewport::GetTotalObjectsDrawn() const { return m_TotalObjectsDrawn; }

int RendererViewport::GetTotalPrimitivesDrawn() const { return m_TotalVerticesDrawn; }

int RendererViewport::GetTotalDrawCallsUsed() const { return m_TotalDrawCallsUsed; }

int RendererViewport::GetNumViewportsWithMotionVectors() const { return m_NumViewportsWithMotionVectors; }

RendererViewport::RendererViewport(RendererCompositor &compositor, RendererTextureStorage &textureStorage,
                                   RendererUtilities &utilities, RendererSceneRender &sceneRender,
                                   RenderingDevice &device, RendererSceneOcclusionCull &occlusionCull)
    : m_Compositor(compositor), m_TextureStorage(textureStorage), m_Utilities(utilities), m_SceneRender(sceneRender),
      m_Device(device), m_OcclusionCull(occlusionCull), m_RenderingMethod(device.GetSpec().renderingMethod),
      m_EditorHint(device.GetSpec().editorHint) {
    m_OcclusionRaysPerThread = kOcclusionRaysPerThreadSetting;
}

} // namespace Runic::Renderer::Detail
