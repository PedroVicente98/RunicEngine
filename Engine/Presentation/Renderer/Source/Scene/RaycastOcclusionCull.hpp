/**************************************************************************/
/*  raycast_occlusion_cull.h                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/raycast/raycast_occlusion_cull.h; rewritten in Runic types.
#pragma once

// Godot's RaycastOcclusionCull (its raycast module; REN-6 checkpoint 2, step 2): the occlusion culling on Embree.
// Occluders are meshes; a scenario places them (each instance's vertices transformed, its triangles shared with
// Embree) and builds Embree's scene of them in the background, double-buffered, so the rays use the last built scene
// meanwhile; a buffer, one per viewport that culls occlusion, casts a ray from the camera through each pixel of its
// low-resolution depth buffer, in 4x4 tiles of 16 rays (rtcIntersect16), with the projection jittered over 9 frames,
// and keeps the nearest hits as the depth the boxes are tested against (RendererSceneOcclusionCull::HZBuffer).
//
// In Runic types: Godot's singletons are gone (the scenarios reach their occlusion culling through their owner); its
// project settings are the Settings below, at Godot's defaults; WorkerThreadPool's group tasks are Core's pool's
// ParallelFor, an element a chunk as Godot's tasks take them; Godot's commit thread is jobs of the pool that join
// Embree's build (rtcJoinCommitScene), so Embree creates no thread of its own, and the scenario reads the jobs' group
// where Godot reads its commit_done flag (D159). Godot's HashMap and HashSet iterate in insertion order and the
// standard containers do not: only the order in which a scene's geometries are attached differs (their ids, which
// nothing reads). Godot turns flush-to-zero on in the thread that first builds a scene, as here (P103).
// Contract: ARCHITECTURE.md.

#include "HashFunctions.hpp"
#include "Math.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "WorkerPool.hpp"

#include "RenderingServerEnums.hpp"
#include "Scene/RendererSceneOcclusionCull.hpp"

#include <embree4/rtcore.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class RaycastOcclusionCull : public RendererSceneOcclusionCull {
    using CameraRayTile = RTCRayHit16;

  public:
    // Godot's project settings the occlusion culling reads, at Godot's defaults.
    struct Settings {
        // rendering/occlusion_culling/bvh_build_quality.
        RSE::ViewportOcclusionCullingBuildQuality bvhBuildQuality = RSE::VIEWPORT_OCCLUSION_BUILD_QUALITY_HIGH;
        // rendering/occlusion_culling/jitter_projection.
        bool jitterProjection = true;
    };

    class RaycastHZBuffer : public HZBuffer {
      private:
        Math::IVec2 m_TileGridSize{0};

        struct CameraRayThreadData {
            int threadCount;
            float zNear;
            float zFar;
            Math::Vec3 cameraDir;
            Math::Vec3 cameraPos;
            Math::Vec3 pixelCorner;
            Math::Vec3 pixelUInterp;
            Math::Vec3 pixelVInterp;
            bool cameraOrthogonal;
            Math::IVec2 bufferSize{0}; // Godot never sets it: the rays read the buffer's own size
        };

        void CameraRaysThreaded(std::uint32_t thread, const CameraRayThreadData *data);
        void GenerateCameraRays(const CameraRayThreadData *data, int from, int to);

      public:
        unsigned int m_CameraRaysTileCount = 0;
        std::uint8_t *m_CameraRaysUnalignedBuffer = nullptr;
        CameraRayTile *m_CameraRays = nullptr;
        std::vector<std::uint32_t> m_CameraRayMasks;
        Core::Rid m_ScenarioRid;

        void Clear() override;
        void Resize(const Math::IVec2 &size) override;
        void SortRays(const Math::Vec3 &cameraDir, bool orthogonal);
        void UpdateCameraRays(const Math::Mat4 &camTransform, const Math::Vec3 &nearBottomLeft,
                              const Math::Vec2 &nearExtents, float zFar, bool camOrthogonal);

        explicit RaycastHZBuffer(const Context &context) : HZBuffer(context) {}
        ~RaycastHZBuffer() override;
        RaycastHZBuffer(const RaycastHZBuffer &) = delete;
        RaycastHZBuffer &operator=(const RaycastHZBuffer &) = delete;
    };

  private:
    struct InstanceId {
        Core::Rid scenario;
        Core::Rid instance;

        static std::uint32_t Hash(const InstanceId &ins) {
            const std::uint32_t h = Core::HashMurmur3One64(ins.scenario.GetId());
            return Core::HashFmix32(Core::HashMurmur3One64(ins.instance.GetId(), h));
        }
        bool operator==(const InstanceId &rhs) const { return instance == rhs.instance && rhs.scenario == scenario; }

        InstanceId() {}
        InstanceId(Core::Rid s, Core::Rid i) : scenario(s), instance(i) {}
    };
    struct InstanceIdHasher {
        std::size_t operator()(const InstanceId &id) const { return InstanceId::Hash(id); }
    };

    struct Occluder {
        std::vector<Math::Vec3> vertices;
        std::vector<std::int32_t> indices;
        std::unordered_set<InstanceId, InstanceIdHasher> users;
    };

    struct OccluderInstance {
        Core::Rid occluder;
        std::vector<std::uint32_t> indices;
        std::vector<float> xformedVertices;
        Math::Mat4 xform{1.0f};
        bool enabled = true;
        bool removed = false;
    };

    struct Scenario {
        struct RaycastThreadData {
            CameraRayTile *rays = nullptr;
            const std::uint32_t *masks;
        };

        struct TransformThreadData {
            std::uint32_t threadCount;
            std::uint32_t vertexCount;
            Math::Mat4 xform;
            const Math::Vec3 *read;
            float *write = nullptr;
        };

        // Godot's raycast_singleton, through which a scenario reaches Embree's device, the occluders, the build
        // quality and the worker pool.
        RaycastOcclusionCull *owner = nullptr;

        // Godot's commit_thread: the commit's jobs (D159). commitStarted is the thread's is_started, and the group
        // being done is Godot's commit_done.
        Core::JobGroup commitJobs;
        bool commitStarted = false;
        bool dirty = false;

        // Double-buffered: the scene the rays use and the one being built.
        static constexpr int kSceneCount = 2;
        RTCScene ebrScene[kSceneCount] = {nullptr, nullptr};
        int currentSceneIdx = 0;

        std::unordered_map<Core::Rid, OccluderInstance> instances;
        std::unordered_set<Core::Rid> dirtyInstances; // To avoid duplicates
        std::vector<Core::Rid> dirtyInstancesArray;   // To iterate and split into threads
        std::vector<Core::Rid> removedInstances;

        void UpdateDirtyInstanceThread(int idx, Core::Rid *instanceRids);
        void UpdateDirtyInstance(int idx, Core::Rid *instanceRids);
        void TransformVerticesThread(std::uint32_t thread, TransformThreadData *data);
        void TransformVerticesRange(const Math::Vec3 *read, float *write, const Math::Mat4 &xform, int from, int to);
        static void CommitScene(void *ud, Core::WorkerIndex worker);
        void StartCommit();
        void WaitForCommit();
        void Free();
        void Update();

        void RaycastInternal(std::uint32_t idx, const RaycastThreadData *raycastData) const;
        void Raycast(CameraRayTile *rRays, const std::uint32_t *validMasks, std::uint32_t tileCount) const;

        explicit Scenario(RaycastOcclusionCull *owner) : owner(owner) {}
        Scenario(const Scenario &) = delete;
        Scenario &operator=(const Scenario &) = delete;
    };

    static constexpr int kTileSize = 4;
    static constexpr int kTileRays = kTileSize * kTileSize;

    Context m_Context;
    RTCDevice m_EbrDevice = nullptr;
    Core::RidPtrOwner<Occluder> m_OccluderOwner;
    std::unordered_map<Core::Rid, Scenario> m_Scenarios;
    std::unordered_map<Core::Rid, RaycastHZBuffer> m_Buffers;
    RSE::ViewportOcclusionCullingBuildQuality m_BuildQuality;
    bool m_JitterEnabled = false;
    // The threads Godot gives Embree's device: its threads setting, and the most jobs a commit joins with (D159).
    std::uint32_t m_EmbreeThreads = 0;

    void InitEmbree();
    Math::Vec2 GetJitter(const Math::Rect &viewportRect, const Math::IVec2 &bufferSize);

  public:
    bool IsOccluder(Core::Rid rid) override;
    Core::Rid OccluderAllocate() override;
    void OccluderInitialize(Core::Rid occluder) override;
    void OccluderSetMesh(Core::Rid occluder, const std::vector<Math::Vec3> &vertices,
                         const std::vector<std::int32_t> &indices) override;
    void FreeOccluder(Core::Rid occluder) override;

    void AddScenario(Core::Rid scenario) override;
    void RemoveScenario(Core::Rid scenario) override;
    void ScenarioSetInstance(Core::Rid scenario, Core::Rid instance, Core::Rid occluder, const Math::Mat4 &xform,
                             bool enabled) override;
    void ScenarioRemoveInstance(Core::Rid scenario, Core::Rid instance) override;

    void AddBuffer(Core::Rid buffer) override;
    void RemoveBuffer(Core::Rid buffer) override;
    HZBuffer *BufferGetPtr(Core::Rid buffer) override;
    void BufferSetScenario(Core::Rid buffer, Core::Rid scenario) override;
    void BufferSetSize(Core::Rid buffer, const Math::IVec2 &size) override;
    void BufferUpdate(Core::Rid buffer, const Math::Mat4 &camTransform, const Math::Mat4 &camProjection,
                      bool camOrthogonal) override;

    Core::Rid BufferGetDebugTexture(Core::Rid buffer) override;

    void SetBuildQuality(RSE::ViewportOcclusionCullingBuildQuality quality) override;

    explicit RaycastOcclusionCull(const Context &context);
    RaycastOcclusionCull(const Context &context, const Settings &settings);
    ~RaycastOcclusionCull() override;

  private:
    friend struct OcclusionCullTestAccess; // the tests read the scenarios' commits and Embree's threads
};

} // namespace Runic::Renderer::Detail
