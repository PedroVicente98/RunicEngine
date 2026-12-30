/**************************************************************************/
/*  renderer_scene_occlusion_cull.h                                       */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_occlusion_cull.h; rewritten in Runic types.
#pragma once

// Godot's RendererSceneOcclusionCull (REN-6 checkpoint 2, step 2): the occlusion culling's interface, whose calls do
// nothing in this base (Godot's occlusion culling without its raycast module), and its depth buffer, HZBuffer: the
// depth the occluders leave, at a low resolution, with a mip chain of maxima that a box is tested against
// (is_occluded, whose timers keep a box shown for 9 frames after the jittered rays last saw it), and its debug texture.
// RaycastOcclusionCull implements the interface on Embree (Scene/RaycastOcclusionCull.hpp).
//
// In Runic types: Godot's singleton is gone (who calls the occlusion culling holds it: the viewports, the scene
// cull); what a buffer reaches through Godot's RenderingServer and Engine singletons is its Context; Godot's static
// occlusion_jitter_enabled stays a static, which the scene cull's constructor sets from the project setting (step
// 3). Godot's bugs stay (RunicDocs › Godot parity table): a box whose corners all project left of or below the
// screen starts its rectangle's maximum at FLT_MIN, the smallest positive float, not the lowest (P100); a removed
// buffer leaves its debug texture behind, and a cleared one keeps the freed texture's id, so it never makes another
// (P101). Contract: ARCHITECTURE.md.

#include "Image.hpp"
#include "Math.hpp"
#include "Rid.hpp"

#include "RenderingServerEnums.hpp"
#include "Scene/SceneMath.hpp"

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace Runic::Core {
class WorkerPool;
}

namespace Runic::Renderer::Detail {

class RendererTextureStorage;
class RendererUtilities;

class RendererSceneOcclusionCull {
  public:
    // What Godot's occlusion culling reaches through its singletons (the renderer context, D89). A pointer left null
    // is what the culling then goes without: no debug texture, no frame drawn, every task on the calling thread.
    struct Context {
        RendererTextureStorage *textureStorage = nullptr; // RenderingServer's texture_2d_create and texture_2d_update
        RendererUtilities *utilities = nullptr;           // RenderingServer's free_rid
        const std::uint64_t *framesDrawn = nullptr;       // Engine::get_frames_drawn: the caller's frame count (D61)
        Core::WorkerPool *workerPool = nullptr;           // WorkerThreadPool
    };

    class HZBuffer {
      protected:
        std::vector<float> m_Data;
        std::vector<Math::IVec2> m_Sizes;
        std::vector<float *> m_Mips;

        Core::Rid m_DebugTexture;
        std::optional<Core::Image> m_DebugImage;
        std::vector<std::uint8_t> m_DebugData;
        float m_DebugTexRange = 0.0f;

        std::uint64_t m_OcclusionFrame = 0;
        Math::IVec2 m_OcclusionBufferSize{0};

        Context m_Context;

        // Godot's _is_occluded. A box's bounds are Godot's bounds[6]: the minimum's x, y and z, then the maximum's.
        bool IsOccludedInternal(const float bounds[6], const Math::Vec3 &camPosition, const Math::Mat4 &camInvTransform,
                                const Math::Mat4 &camProjection, float near, bool isOrthogonal) const {
            // The corners of a box, the sides of the rectangle the box covers (the screen's 0 to 1), the most depth
            // samples a test reads, and the pixel each side of the rectangle that is read as well.
            constexpr int kBoxCornerCount = 8;
            constexpr int kCornerBitX = 4;
            constexpr int kCornerBitY = 2;
            constexpr int kCornerBitZ = 1;
            constexpr float kScreenMin = 0.0f;
            constexpr float kScreenMax = 1.0f;
            constexpr int kMaxSamples = 512;
            constexpr int kSampleMargin = 1;
            constexpr int kFirstMip = 0;
            constexpr int kFirstPixel = 0;

            if (IsEmpty()) {
                return false;
            }

            Math::Vec3 closestPoint = Clamped(camPosition, Math::Vec3(bounds[0], bounds[1], bounds[2]),
                                              Math::Vec3(bounds[3], bounds[4], bounds[5]));

            if (closestPoint == camPosition) {
                return false;
            }

            const Math::Vec3 closestPointView = Xform(camInvTransform, closestPoint);
            if (closestPointView.z > -near) {
                return false;
            }

            // Force distance calculation to use double precision to avoid floating-point overflow for distant objects.
            closestPoint = closestPoint - camPosition;
            float minDepth = static_cast<float>(
                std::sqrt(static_cast<double>(closestPoint.x) * static_cast<double>(closestPoint.x) +
                          static_cast<double>(closestPoint.y) * static_cast<double>(closestPoint.y) +
                          static_cast<double>(closestPoint.z) * static_cast<double>(closestPoint.z)));

            Math::Vec2 rectMin = Math::Vec2(FLT_MAX, FLT_MAX);
            Math::Vec2 rectMax = Math::Vec2(FLT_MIN, FLT_MIN);

            for (int j = 0; j < kBoxCornerCount; j++) {
                // Bitmask to cycle through the corners of the AABB.
                const Math::Vec3 corner =
                    Math::Vec3((j & kCornerBitX) ? bounds[0] : bounds[3], (j & kCornerBitY) ? bounds[1] : bounds[4],
                               (j & kCornerBitZ) ? bounds[2] : bounds[5]);
                const Math::Vec3 view = Xform(camInvTransform, corner);

                // When using an orthogonal camera, the closest point of an AABB to the camera is guaranteed to be a
                // corner.
                if (isOrthogonal) {
                    minDepth = Min(minDepth, -view.z);
                }

                const Math::Vec3 projected = ProjectionXform(camProjection, view);

                if (-view.z < 0.0) {
                    rectMin = Math::Vec2(kScreenMin, kScreenMin);
                    rectMax = Math::Vec2(kScreenMax, kScreenMax);
                    break;
                }

                const Math::Vec2 normalized = Math::Vec2(projected.x * kHalf + kHalf, projected.y * kHalf + kHalf);
                rectMin = MinOf(rectMin, normalized);
                rectMax = MaxOf(rectMax, normalized);
            }

            rectMax = MinOf(rectMax, kScreenMax);
            rectMin = MaxOf(rectMin, kScreenMin);

            const int mipCount = static_cast<int>(m_Mips.size());

            const Math::Vec2 screenDiagonal = (rectMax - rectMin) * Math::Vec2(m_Sizes[0]);
            const float size = Max(screenDiagonal.x, screenDiagonal.y);
            const float l = std::ceil(std::log2(size));
            int lod = static_cast<int>(Clamp(l, kFirstMip, mipCount - 1));

            int sampleCount = 0;
            bool visible = true;

            for (; lod >= 0; lod--) {
                const int w = m_Sizes[lod].x;
                const int h = m_Sizes[lod].y;

                const int minx =
                    static_cast<int>(Clamp(rectMin.x * static_cast<float>(w) - kSampleMargin, kFirstPixel, w - 1));
                const int maxx =
                    static_cast<int>(Clamp(rectMax.x * static_cast<float>(w) + kSampleMargin, kFirstPixel, w - 1));

                const int miny =
                    static_cast<int>(Clamp(rectMin.y * static_cast<float>(h) - kSampleMargin, kFirstPixel, h - 1));
                const int maxy =
                    static_cast<int>(Clamp(rectMax.y * static_cast<float>(h) + kSampleMargin, kFirstPixel, h - 1));

                sampleCount += (maxx - minx + 1) * (maxy - miny + 1);

                if (sampleCount > kMaxSamples) {
                    return false;
                }

                visible = false;
                for (int y = miny; y <= maxy; y++) {
                    for (int x = minx; x <= maxx; x++) {
                        const float depth = m_Mips[lod][y * w + x];
                        if (depth > minDepth) {
                            visible = true;
                            break;
                        }
                    }
                    if (visible) {
                        break;
                    }
                }

                if (!visible) {
                    return true;
                }
            }

            return !visible;
        }

      public:
        // Set by the scene cull's constructor from rendering/occlusion_culling/jitter_projection.
        static bool s_OcclusionJitterEnabled;

        HZBuffer() = default;
        explicit HZBuffer(const Context &context) : m_Context(context) {}

        bool IsEmpty() const { return m_Sizes.empty(); }

        virtual void Clear();
        virtual void Resize(const Math::IVec2 &size);

        void UpdateMips();

        // Thin wrapper around _is_occluded(),
        // allowing occlusion timers to delay the disappearance
        // of objects to prevent flickering when using jittering.
        bool IsOccluded(const float bounds[6], const Math::Vec3 &camPosition, const Math::Mat4 &camInvTransform,
                        const Math::Mat4 &camProjection, float near, bool isOrthogonal,
                        std::uint64_t &rOcclusionTimeout) const {
            // The frames a box stays shown after the rays last saw it (Godot's DEBUG_RASTER_OCCLUSION_JITTER, which
            // Godot leaves commented out, makes it one), and the timeout of a box no timer holds.
            constexpr bool kDebugRasterOcclusionJitter = false;
            constexpr std::uint64_t kDebugOcclusionTimeoutFrames = 1;
            constexpr std::uint64_t kOcclusionTimeoutFrames = 9;
            constexpr std::uint64_t kNoTimeout = 0;

            const bool occluded =
                IsOccludedInternal(bounds, camPosition, camInvTransform, camProjection, near, isOrthogonal);

            // Special case, temporal jitter disabled,
            // so we don't use occlusion timers.
            if (!s_OcclusionJitterEnabled) {
                return occluded;
            }

            if (!occluded) {
                if constexpr (kDebugRasterOcclusionJitter) {
                    rOcclusionTimeout = m_OcclusionFrame + kDebugOcclusionTimeoutFrames;
                } else {
                    rOcclusionTimeout = m_OcclusionFrame + kOcclusionTimeoutFrames;
                }
            } else if (rOcclusionTimeout != kNoTimeout) {
                // Regular timeout, allow occlusion culling
                // to proceed as normal after the delay.
                if (m_OcclusionFrame >= rOcclusionTimeout) {
                    rOcclusionTimeout = kNoTimeout;
                }
            }

            return occluded && rOcclusionTimeout == kNoTimeout;
        }

        Core::Rid GetDebugTexture();
        const Math::IVec2 &GetOcclusionBufferSize() const { return m_OcclusionBufferSize; }

        virtual ~HZBuffer() {}

      private:
        friend struct OcclusionCullTestAccess; // the tests read the mips
    };

    void PrintWarning();

    virtual bool IsOccluder(Core::Rid /*rid*/) { return false; }
    virtual Core::Rid OccluderAllocate() { return Core::Rid(); }
    virtual void OccluderInitialize(Core::Rid /*occluder*/) {}
    virtual void FreeOccluder(Core::Rid /*occluder*/) { PrintWarning(); }
    virtual void OccluderSetMesh(Core::Rid /*occluder*/, const std::vector<Math::Vec3> & /*vertices*/,
                                 const std::vector<std::int32_t> & /*indices*/) {
        PrintWarning();
    }

    virtual void AddScenario(Core::Rid /*scenario*/) {}
    virtual void RemoveScenario(Core::Rid /*scenario*/) {}
    virtual void ScenarioSetInstance(Core::Rid /*scenario*/, Core::Rid /*instance*/, Core::Rid /*occluder*/,
                                     const Math::Mat4 & /*xform*/, bool /*enabled*/) {
        PrintWarning();
    }
    virtual void ScenarioRemoveInstance(Core::Rid /*scenario*/, Core::Rid /*instance*/) { PrintWarning(); }

    virtual void AddBuffer(Core::Rid /*buffer*/) { PrintWarning(); }
    virtual void RemoveBuffer(Core::Rid /*buffer*/) { PrintWarning(); }
    virtual HZBuffer *BufferGetPtr(Core::Rid /*buffer*/) { return nullptr; }
    virtual void BufferSetScenario(Core::Rid /*buffer*/, Core::Rid /*scenario*/) { PrintWarning(); }
    virtual void BufferSetSize(Core::Rid /*buffer*/, const Math::IVec2 & /*size*/) { PrintWarning(); }
    virtual void BufferUpdate(Core::Rid /*buffer*/, const Math::Mat4 & /*camTransform*/,
                              const Math::Mat4 & /*camProjection*/, bool /*camOrthogonal*/) {}

    virtual Core::Rid BufferGetDebugTexture(Core::Rid /*buffer*/) {
        PrintWarning();
        return Core::Rid();
    }

    virtual void SetBuildQuality(RSE::ViewportOcclusionCullingBuildQuality /*quality*/) {}

    RendererSceneOcclusionCull() = default;
    virtual ~RendererSceneOcclusionCull() = default;
    RendererSceneOcclusionCull(const RendererSceneOcclusionCull &) = delete;
    RendererSceneOcclusionCull &operator=(const RendererSceneOcclusionCull &) = delete;

  private:
    bool m_WarningShown = false; // Godot's WARN_PRINT_ONCE static
};

} // namespace Runic::Renderer::Detail
