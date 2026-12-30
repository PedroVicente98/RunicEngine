/**************************************************************************/
/*  raycast_occlusion_cull.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/raycast/raycast_occlusion_cull.cpp; rewritten in Runic types.
// Contract: ARCHITECTURE.md.

#include "Scene/RaycastOcclusionCull.hpp"

#include "Device/ErrorChecks.hpp"
#include "Scene/SceneMath.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <string_view>
#include <thread>

#ifdef __SSE2__
#include <pmmintrin.h>
#endif

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "raycast occlusion culling";

const Math::IVec2 kNoSize{0};
const Math::Vec2 kNoJitter{0.0f};
// Embree requires ray packets to be 64-aligned.
constexpr std::uintptr_t kRayPacketAlignment = 64;
// Every ray of a tile is valid: each mask's bytes all set (Embree's -1).
constexpr int kAllRaysValid = ~0;
// The rays reach 5% past the far plane; they start at the pixel's center, at time 0 (no motion), with no flags, seen
// by every geometry, and have hit nothing yet.
constexpr float kRayFarMargin = 1.05f;
constexpr float kPixelCenter = 0.5f;
constexpr float kRayTime = 0.0f;
constexpr unsigned int kRayFlags = 0;
constexpr unsigned int kRayMaskAll = ~0U;
// An occluder instance's vertices: three floats each, and one vertex more, of padding.
constexpr int kFloatsPerVertex = 3;
constexpr int kPaddingFloats = 3;
constexpr int kIndicesPerTriangle = 3;
// More vertices than this are transformed by a group task; more dirty instances per thread than this are updated by
// one, an instance a task.
constexpr int kVerticesForThreadedTransform = 1024;
constexpr std::uint32_t kInstancesPerThreadForInstanceTasks = 128;
// The geometry's first (only) vertex and index buffers, read from their start.
constexpr unsigned int kFirstBufferSlot = 0;
constexpr std::size_t kNoByteOffset = 0;
// The pool's worker slots that are no thread of its own (the driving thread's), and a pool with no thread of its own.
constexpr std::uint32_t kDrivingThreadSlots = 1;
constexpr std::uint32_t kNoPoolThreads = 0;
// Godot's Embree device: all processors but two, at least one; Embree's threads setting.
constexpr int kMinEmbreeThreads = 1;
constexpr int kEmbreeSpareProcessors = 2;
constexpr std::string_view kEmbreeDeviceConfig = "threads={}";
// The jitter's phases, one a frame, and its size in pixels.
constexpr std::int32_t kJitterPhases = 9;
constexpr float kJitterMagnitude = 0.66f;
// What a projection's x and y offsets add to (the rectangle's unit scale), and the full extents of half extents.
constexpr float kViewportScale = 1.0f;
constexpr float kFullExtents = 2.0f;

// Godot's WorkerThreadPool::get_thread_count: the pool's workers, or the calling thread alone.
std::uint32_t ThreadCount(const Core::WorkerPool *pool) {
    return pool != nullptr ? pool->WorkerCount() : Core::kSingleWorker;
}

// Godot's add_template_group_task, then wait_for_group_task_completion: body(index) once for each of the elements,
// across the pool's workers, each taking the next element as Godot's tasks do (an element a chunk, unless there are
// more elements than a ParallelFor's chunks); without a pool, in order on the calling thread.
template <class Body> void RunGroupTask(Core::WorkerPool *pool, std::uint32_t elements, Body &&body) {
    constexpr std::uint32_t kElementsPerChunk = 1;
    if (pool == nullptr) {
        for (std::uint32_t i = 0; i < elements; i++) {
            body(i);
        }
        return;
    }
    const std::uint32_t chunkSize = std::max(kElementsPerChunk, (elements - 1) / Core::kMaxParallelChunks + 1);
    pool->ParallelFor(elements, chunkSize, [&](const Core::ChunkRange &range, Core::WorkerIndex) {
        for (std::uint32_t i = range.begin; i < range.end; i++) {
            body(i);
        }
    });
}

// Godot's OS::get_processor_count; the standard library may not know it (0), then one.
int GetProcessorCount() {
    constexpr unsigned int kUnknownProcessorCount = 0;
    constexpr int kOneProcessor = 1;
    const unsigned int count = std::thread::hardware_concurrency();
    return count != kUnknownProcessorCount ? static_cast<int>(count) : kOneProcessor;
}

Math::Rect GetViewportRect(const Math::Mat4 &camProjection) {
    // NOTE: This assumes a rectangular projection plane, i.e. that:
    // - the matrix is a projection across z-axis (i.e. is invertible and columns[0][1], [0][3], [1][0] and [1][3] == 0)
    // - the projection plane is rectangular (i.e. columns[0][2] and [1][2] == 0 if columns[2][3] != 0)
    const Math::Vec2 halfExtents = ViewportHalfExtents(camProjection);
    const Math::Vec2 bottomLeft =
        Math::Vec2(-halfExtents.x, -halfExtents.y) *
        Math::Vec2(
            camProjection[3][0] * camProjection[3][3] + camProjection[2][0] * camProjection[2][3] + kViewportScale,
            camProjection[3][1] * camProjection[3][3] + camProjection[2][1] * camProjection[2][3] + kViewportScale);
    return Math::Rect{bottomLeft, kFullExtents * halfExtents};
}

// Transform3D's basis column 2, its z axis.
Math::Vec3 BasisColumnZ(const Math::Mat4 &transform) { return Math::Vec3(transform[2]); }

} // namespace

void RaycastOcclusionCull::RaycastHZBuffer::Clear() {
    HZBuffer::Clear();

    if (m_CameraRaysUnalignedBuffer) {
        std::free(m_CameraRaysUnalignedBuffer);
        m_CameraRaysUnalignedBuffer = nullptr;
        m_CameraRays = nullptr;
    }
    m_CameraRayMasks.clear();
    m_CameraRaysTileCount = 0;
    m_TileGridSize = kNoSize;
}

void RaycastOcclusionCull::RaycastHZBuffer::Resize(const Math::IVec2 &size) {
    if (size == kNoSize) {
        Clear();
        return;
    }

    if (!m_Sizes.empty() && size == m_Sizes[0]) {
        return; // Size didn't change
    }

    HZBuffer::Resize(size);

    m_TileGridSize =
        Math::IVec2(static_cast<int>(std::ceil(static_cast<float>(size.x) / static_cast<float>(kTileSize))),
                    static_cast<int>(std::ceil(static_cast<float>(size.y) / static_cast<float>(kTileSize))));
    m_CameraRaysTileCount = static_cast<unsigned int>(m_TileGridSize.x * m_TileGridSize.y);

    if (m_CameraRaysUnalignedBuffer) {
        std::free(m_CameraRaysUnalignedBuffer);
    }

    m_CameraRaysUnalignedBuffer =
        static_cast<std::uint8_t *>(std::malloc(m_CameraRaysTileCount * sizeof(CameraRayTile) + kRayPacketAlignment));
    m_CameraRays = reinterpret_cast<CameraRayTile *>(
        m_CameraRaysUnalignedBuffer + kRayPacketAlignment -
        (reinterpret_cast<std::uintptr_t>(m_CameraRaysUnalignedBuffer) % kRayPacketAlignment));

    m_CameraRayMasks.resize(m_CameraRaysTileCount * kTileRays);
    std::memset(m_CameraRayMasks.data(), kAllRaysValid, m_CameraRaysTileCount * kTileRays * sizeof(std::uint32_t));
}

void RaycastOcclusionCull::RaycastHZBuffer::UpdateCameraRays(const Math::Mat4 &camTransform,
                                                             const Math::Vec3 &nearBottomLeft,
                                                             const Math::Vec2 &nearExtents, float zFar,
                                                             bool camOrthogonal) {
    CameraRayThreadData td;
    td.threadCount = static_cast<int>(ThreadCount(m_Context.workerPool));

    td.zNear = -nearBottomLeft.z;
    td.zFar = zFar * kRayFarMargin;
    td.cameraPos = Math::Vec3(camTransform[3]);
    td.cameraDir = Negated(BasisColumnZ(camTransform));
    td.cameraOrthogonal = camOrthogonal;

    // Calculate the world coordinates of the viewport.
    td.pixelCorner = Xform(camTransform, nearBottomLeft);
    const Math::Vec3 topCornerWorld = Xform(camTransform, nearBottomLeft + Math::Vec3(0, nearExtents.y, 0));
    const Math::Vec3 rightCornerWorld = Xform(camTransform, nearBottomLeft + Math::Vec3(nearExtents.x, 0, 0));

    td.pixelUInterp = rightCornerWorld - td.pixelCorner;
    td.pixelVInterp = topCornerWorld - td.pixelCorner;

    m_DebugTexRange = td.zFar;

    RunGroupTask(m_Context.workerPool, static_cast<std::uint32_t>(td.threadCount),
                 [&](std::uint32_t thread) { CameraRaysThreaded(thread, &td); });
}

void RaycastOcclusionCull::RaycastHZBuffer::CameraRaysThreaded(std::uint32_t thread, const CameraRayThreadData *data) {
    const std::uint32_t totalTiles = m_CameraRaysTileCount;
    const std::uint32_t totalThreads = static_cast<std::uint32_t>(data->threadCount);
    const std::uint32_t from = thread * totalTiles / totalThreads;
    const std::uint32_t to = (thread + 1 == totalThreads) ? totalTiles : ((thread + 1) * totalTiles / totalThreads);
    GenerateCameraRays(data, static_cast<int>(from), static_cast<int>(to));
}

void RaycastOcclusionCull::RaycastHZBuffer::GenerateCameraRays(const CameraRayThreadData *data, int from, int to) {
    const Math::IVec2 &bufferSize = m_Sizes[0];

    for (int i = from; i < to; i++) {
        CameraRayTile &tile = m_CameraRays[i];
        const int tileX = (i % m_TileGridSize.x) * kTileSize;
        const int tileY = (i / m_TileGridSize.x) * kTileSize;

        for (int j = 0; j < kTileRays; j++) {
            const int x = tileX + j % kTileSize;
            const int y = tileY + j / kTileSize;

            const float u = (static_cast<float>(x) + kPixelCenter) / static_cast<float>(bufferSize.x);
            const float v = (static_cast<float>(y) + kPixelCenter) / static_cast<float>(bufferSize.y);
            const Math::Vec3 pixelPos = data->pixelCorner + u * data->pixelUInterp + v * data->pixelVInterp;

            tile.ray.tnear[j] = data->zNear;

            Math::Vec3 dir;
            if (data->cameraOrthogonal) {
                dir = data->cameraDir;
                tile.ray.org_x[j] = pixelPos.x - dir.x * data->zNear;
                tile.ray.org_y[j] = pixelPos.y - dir.y * data->zNear;
                tile.ray.org_z[j] = pixelPos.z - dir.z * data->zNear;
            } else {
                dir = Normalized(pixelPos - data->cameraPos);
                tile.ray.org_x[j] = data->cameraPos.x;
                tile.ray.org_y[j] = data->cameraPos.y;
                tile.ray.org_z[j] = data->cameraPos.z;
                tile.ray.tnear[j] /= Math::Dot(dir, data->cameraDir);
            }

            tile.ray.dir_x[j] = dir.x;
            tile.ray.dir_y[j] = dir.y;
            tile.ray.dir_z[j] = dir.z;

            tile.ray.tfar[j] = data->zFar;
            tile.ray.time[j] = kRayTime;

            tile.ray.flags[j] = kRayFlags;
            tile.ray.mask[j] = kRayMaskAll;
            tile.hit.geomID[j] = RTC_INVALID_GEOMETRY_ID;
        }
    }
}

void RaycastOcclusionCull::RaycastHZBuffer::SortRays(const Math::Vec3 & /*cameraDir*/, bool /*orthogonal*/) {
    RUNIC_ERR_FAIL_COND(IsEmpty());

    const Math::IVec2 bufferSize = m_Sizes[0];
    for (int i = 0; i < m_TileGridSize.y; i++) {
        for (int j = 0; j < m_TileGridSize.x; j++) {
            for (int tileI = 0; tileI < kTileSize; tileI++) {
                for (int tileJ = 0; tileJ < kTileSize; tileJ++) {
                    const int x = j * kTileSize + tileJ;
                    const int y = i * kTileSize + tileI;
                    if (x >= bufferSize.x || y >= bufferSize.y) {
                        continue;
                    }
                    const int k = tileI * kTileSize + tileJ;
                    const int tileIndex = i * m_TileGridSize.x + j;

                    m_Mips[0][y * bufferSize.x + x] = m_CameraRays[tileIndex].ray.tfar[k];
                }
            }
        }
    }
}

RaycastOcclusionCull::RaycastHZBuffer::~RaycastHZBuffer() {
    if (m_CameraRaysUnalignedBuffer) {
        std::free(m_CameraRaysUnalignedBuffer);
    }
}

////////////////////////////////////////////////////////

bool RaycastOcclusionCull::IsOccluder(Core::Rid rid) { return m_OccluderOwner.Owns(rid); }

Core::Rid RaycastOcclusionCull::OccluderAllocate() { return m_OccluderOwner.AllocateRid(); }

void RaycastOcclusionCull::OccluderInitialize(Core::Rid occluder) {
    Occluder *made = new Occluder;
    m_OccluderOwner.InitializeRid(occluder, made);
}

void RaycastOcclusionCull::OccluderSetMesh(Core::Rid occluderRid, const std::vector<Math::Vec3> &vertices,
                                           const std::vector<std::int32_t> &indices) {
    Occluder *occluder = m_OccluderOwner.GetOrNull(occluderRid);
    RUNIC_ERR_FAIL_NULL(occluder);

    occluder->vertices = vertices;
    occluder->indices = indices;

    for (const InstanceId &e : occluder->users) {
        const Core::Rid scenarioRid = e.scenario;
        const Core::Rid instanceRid = e.instance;
        RUNIC_ERR_CONTINUE(!m_Scenarios.contains(scenarioRid));
        Scenario &scenario = m_Scenarios.at(scenarioRid);
        RUNIC_ERR_CONTINUE(!scenario.instances.contains(instanceRid));

        if (!scenario.dirtyInstances.contains(instanceRid)) {
            scenario.dirtyInstances.insert(instanceRid);
            scenario.dirtyInstancesArray.push_back(instanceRid);
        }
    }
}

void RaycastOcclusionCull::FreeOccluder(Core::Rid occluderRid) {
    Occluder *occluder = m_OccluderOwner.GetOrNull(occluderRid);
    RUNIC_ERR_FAIL_NULL(occluder);
    delete occluder;
    m_OccluderOwner.Free(occluderRid);
}

////////////////////////////////////////////////////////

void RaycastOcclusionCull::AddScenario(Core::Rid scenario) {
    RUNIC_ERR_FAIL_COND(m_Scenarios.contains(scenario));
    m_Scenarios.try_emplace(scenario, this);
}

void RaycastOcclusionCull::RemoveScenario(Core::Rid scenarioRid) {
    const auto found = m_Scenarios.find(scenarioRid);
    Scenario *scenario = found != m_Scenarios.end() ? &found->second : nullptr;
    RUNIC_ERR_FAIL_NULL(scenario);
    scenario->Free();
    m_Scenarios.erase(scenarioRid);
}

void RaycastOcclusionCull::ScenarioSetInstance(Core::Rid scenarioRid, Core::Rid instanceRid, Core::Rid occluderRid,
                                               const Math::Mat4 &xform, bool enabled) {
    RUNIC_ERR_FAIL_COND(!m_Scenarios.contains(scenarioRid));
    Scenario &scenario = m_Scenarios.at(scenarioRid);

    if (!scenario.instances.contains(instanceRid)) {
        scenario.instances[instanceRid] = OccluderInstance();
    }

    OccluderInstance &instance = scenario.instances[instanceRid];

    bool changed = false;

    if (instance.removed) {
        instance.removed = false;
        const auto removed = std::find(scenario.removedInstances.begin(), scenario.removedInstances.end(), instanceRid);
        if (removed != scenario.removedInstances.end()) {
            scenario.removedInstances.erase(removed);
        }
        changed = true; // It was removed and re-added, we might have missed some changes
    }

    if (instance.occluder != occluderRid) {
        Occluder *oldOccluder = m_OccluderOwner.GetOrNull(instance.occluder);
        if (oldOccluder) {
            oldOccluder->users.erase(InstanceId(scenarioRid, instanceRid));
        }

        instance.occluder = occluderRid;

        if (occluderRid.IsValid()) {
            Occluder *occluder = m_OccluderOwner.GetOrNull(occluderRid);
            RUNIC_ERR_FAIL_NULL(occluder);
            occluder->users.insert(InstanceId(scenarioRid, instanceRid));
        }
        changed = true;
    }

    if (instance.xform != xform) {
        scenario.instances[instanceRid].xform = xform;
        changed = true;
    }

    if (instance.enabled != enabled) {
        instance.enabled = enabled;
        scenario.dirty = true; // The scenario needs a scene re-build, but the instance doesn't need update
    }

    if (changed && !scenario.dirtyInstances.contains(instanceRid)) {
        scenario.dirtyInstances.insert(instanceRid);
        scenario.dirtyInstancesArray.push_back(instanceRid);
        scenario.dirty = true;
    }
}

void RaycastOcclusionCull::ScenarioRemoveInstance(Core::Rid scenarioRid, Core::Rid instanceRid) {
    RUNIC_ERR_FAIL_COND(!m_Scenarios.contains(scenarioRid));
    Scenario &scenario = m_Scenarios.at(scenarioRid);

    if (scenario.instances.contains(instanceRid)) {
        OccluderInstance &instance = scenario.instances[instanceRid];

        if (!instance.removed) {
            Occluder *occluder = m_OccluderOwner.GetOrNull(instance.occluder);
            if (occluder) {
                occluder->users.erase(InstanceId(scenarioRid, instanceRid));
            }

            scenario.removedInstances.push_back(instanceRid);
            instance.removed = true;
        }
    }
}

void RaycastOcclusionCull::Scenario::UpdateDirtyInstanceThread(int idx, Core::Rid *instanceRids) {
    UpdateDirtyInstance(idx, instanceRids);
}

void RaycastOcclusionCull::Scenario::UpdateDirtyInstance(int idx, Core::Rid *instanceRids) {
    const auto found = instances.find(instanceRids[idx]);
    OccluderInstance *occInst = found != instances.end() ? &found->second : nullptr;

    if (!occInst) {
        return;
    }

    Occluder *occ = owner->m_OccluderOwner.GetOrNull(occInst->occluder);

    if (!occ) {
        return;
    }

    const int verticesSize = static_cast<int>(occ->vertices.size());

    // Embree requires the last element to be readable by a 16-byte SSE load instruction, so we add padding to be safe.
    occInst->xformedVertices.resize(static_cast<std::size_t>(kFloatsPerVertex * verticesSize + kPaddingFloats));

    const Math::Vec3 *readPtr = occ->vertices.data();
    float *writePtr = occInst->xformedVertices.data();

    if (verticesSize > kVerticesForThreadedTransform) {
        TransformThreadData td;
        td.xform = occInst->xform;
        td.read = readPtr;
        td.write = writePtr;
        td.vertexCount = static_cast<std::uint32_t>(verticesSize);
        td.threadCount = ThreadCount(owner->m_Context.workerPool);
        RunGroupTask(owner->m_Context.workerPool, td.threadCount,
                     [&](std::uint32_t thread) { TransformVerticesThread(thread, &td); });

    } else {
        TransformVerticesRange(readPtr, writePtr, occInst->xform, 0, verticesSize);
    }

    occInst->indices.resize(occ->indices.size());
    std::memcpy(occInst->indices.data(), occ->indices.data(), occ->indices.size() * sizeof(std::int32_t));
}

void RaycastOcclusionCull::Scenario::TransformVerticesThread(std::uint32_t thread, TransformThreadData *data) {
    const std::uint32_t vertexTotal = data->vertexCount;
    const std::uint32_t totalThreads = data->threadCount;
    const std::uint32_t from = thread * vertexTotal / totalThreads;
    const std::uint32_t to = (thread + 1 == totalThreads) ? vertexTotal : ((thread + 1) * vertexTotal / totalThreads);
    TransformVerticesRange(data->read, data->write, data->xform, static_cast<int>(from), static_cast<int>(to));
}

void RaycastOcclusionCull::Scenario::TransformVerticesRange(const Math::Vec3 *read, float *write,
                                                            const Math::Mat4 &xform, int from, int to) {
    float *floatsW = write + kFloatsPerVertex * from;
    for (int i = from; i < to; i++) {
        const Math::Vec3 p = Xform(xform, read[i]);
        floatsW[0] = p.x;
        floatsW[1] = p.y;
        floatsW[2] = p.z;
        floatsW += kFloatsPerVertex;
    }
}

void RaycastOcclusionCull::Scenario::WaitForCommit() {
    // Godot's commit_thread->wait_to_finish(), once the thread has been started.
    if (owner->m_Context.workerPool != nullptr) {
        owner->m_Context.workerPool->Wait(commitJobs);
    }
    commitStarted = false;
}

void RaycastOcclusionCull::Scenario::Free() {
    if (commitStarted) {
        WaitForCommit();
    }

    for (int i = 0; i < kSceneCount; i++) {
        if (ebrScene[i]) {
            rtcReleaseScene(ebrScene[i]);
            ebrScene[i] = nullptr;
        }
    }
}

void RaycastOcclusionCull::Scenario::CommitScene(void *ud, Core::WorkerIndex /*worker*/) {
    Scenario *scenario = static_cast<Scenario *>(ud);
    const int commitIdx = 1 - (scenario->currentSceneIdx);
    rtcJoinCommitScene(scenario->ebrScene[commitIdx]);
}

void RaycastOcclusionCull::Scenario::StartCommit() {
    // Godot's commit_thread->start(&Scenario::_commit_scene, this), a thread whose rtcCommitScene builds the scene with
    // Embree's own threads: jobs join the build instead (rtcJoinCommitScene), as many as Embree's device has threads
    // and the pool has threads besides the one that drives it; with no such thread (no pool, or a pool of one worker)
    // the build runs here, at once (D159).
    commitStarted = true;
    Core::WorkerPool *pool = owner->m_Context.workerPool;
    const std::uint32_t poolThreads = pool != nullptr ? pool->WorkerCount() - kDrivingThreadSlots : kNoPoolThreads;
    if (poolThreads == kNoPoolThreads) {
        CommitScene(this, Core::kDrivingWorker);
        return;
    }
    const std::uint32_t jobs = std::min(poolThreads, owner->m_EmbreeThreads);
    for (std::uint32_t i = 0; i < jobs; i++) {
        pool->Submit(Core::Job{&Scenario::CommitScene, this}, commitJobs);
    }
}

void RaycastOcclusionCull::Scenario::Update() {
    RUNIC_ERR_FAIL_NULL(owner);

    if (commitStarted) {
        if (commitJobs.IsDone()) {
            WaitForCommit();
            currentSceneIdx = 1 - currentSceneIdx;
        } else {
            return;
        }
    }

    if (!dirty && removedInstances.empty() && dirtyInstancesArray.empty()) {
        return;
    }

    for (const Core::Rid &removed : removedInstances) {
        instances.erase(removed);
    }

    if (dirtyInstancesArray.size() / ThreadCount(owner->m_Context.workerPool) > kInstancesPerThreadForInstanceTasks) {
        // Lots of instances, use per-instance threading
        RunGroupTask(
            owner->m_Context.workerPool, static_cast<std::uint32_t>(dirtyInstancesArray.size()),
            [&](std::uint32_t idx) { UpdateDirtyInstanceThread(static_cast<int>(idx), dirtyInstancesArray.data()); });

    } else {
        // Few instances, use threading on the vertex transforms
        for (unsigned int i = 0; i < dirtyInstancesArray.size(); i++) {
            UpdateDirtyInstance(static_cast<int>(i), dirtyInstancesArray.data());
        }
    }

    dirtyInstances.clear();
    dirtyInstancesArray.clear();
    removedInstances.clear();

    if (owner->m_EbrDevice == nullptr) {
        owner->InitEmbree();
    }

    const int nextSceneIdx = 1 - currentSceneIdx;
    RTCScene &nextScene = ebrScene[nextSceneIdx];

    if (nextScene) {
        rtcReleaseScene(nextScene);
    }

    nextScene = rtcNewScene(owner->m_EbrDevice);
    rtcSetSceneBuildQuality(nextScene, RTCBuildQuality(owner->m_BuildQuality));

    for (const auto &[rid, occInstValue] : instances) {
        const OccluderInstance *occInst = &occInstValue;
        const Occluder *occ = owner->m_OccluderOwner.GetOrNull(occInst->occluder);

        if (!occ || !occInst->enabled) {
            continue;
        }

        RTCGeometry geom = rtcNewGeometry(owner->m_EbrDevice, RTC_GEOMETRY_TYPE_TRIANGLE);
        rtcSetSharedGeometryBuffer(geom, RTC_BUFFER_TYPE_VERTEX, kFirstBufferSlot, RTC_FORMAT_FLOAT3,
                                   occInst->xformedVertices.data(), kNoByteOffset, sizeof(float) * kFloatsPerVertex,
                                   occInst->xformedVertices.size() / kFloatsPerVertex);
        rtcSetSharedGeometryBuffer(geom, RTC_BUFFER_TYPE_INDEX, kFirstBufferSlot, RTC_FORMAT_UINT3,
                                   occInst->indices.data(), kNoByteOffset, sizeof(std::uint32_t) * kIndicesPerTriangle,
                                   occInst->indices.size() / kIndicesPerTriangle);
        rtcCommitGeometry(geom);
        rtcAttachGeometry(nextScene, geom);
        rtcReleaseGeometry(geom);
    }

    dirty = false;
    StartCommit();
}

void RaycastOcclusionCull::Scenario::RaycastInternal(std::uint32_t idx, const RaycastThreadData *raycastData) const {
    RTCRayQueryContext context;
    rtcInitRayQueryContext(&context);
    RTCIntersectArguments args;
    rtcInitIntersectArguments(&args);
    args.flags = RTC_RAY_QUERY_FLAG_COHERENT;
    args.context = &context;
    rtcIntersect16(reinterpret_cast<const int *>(&raycastData->masks[idx * kTileRays]), ebrScene[currentSceneIdx],
                   &raycastData->rays[idx], &args);
}

void RaycastOcclusionCull::Scenario::Raycast(CameraRayTile *rRays, const std::uint32_t *validMasks,
                                             std::uint32_t tileCount) const {
    RUNIC_ERR_FAIL_NULL(owner);
    if (owner->m_EbrDevice == nullptr) {
        return; // Embree is initialized on demand when there is some scenario with occluders in it.
    }

    if (ebrScene[currentSceneIdx] == nullptr) {
        return;
    }

    RaycastThreadData td;
    td.rays = rRays;
    td.masks = validMasks;

    RunGroupTask(owner->m_Context.workerPool, tileCount, [&](std::uint32_t idx) { RaycastInternal(idx, &td); });
}

////////////////////////////////////////////////////////

void RaycastOcclusionCull::AddBuffer(Core::Rid buffer) {
    RUNIC_ERR_FAIL_COND(m_Buffers.contains(buffer));
    m_Buffers.try_emplace(buffer, m_Context);
}

void RaycastOcclusionCull::RemoveBuffer(Core::Rid buffer) {
    RUNIC_ERR_FAIL_COND(!m_Buffers.contains(buffer));
    m_Buffers.erase(buffer);
}

void RaycastOcclusionCull::BufferSetScenario(Core::Rid buffer, Core::Rid scenario) {
    RUNIC_ERR_FAIL_COND(!m_Buffers.contains(buffer));
    RUNIC_ERR_FAIL_COND(scenario.IsValid() && !m_Scenarios.contains(scenario));
    m_Buffers.at(buffer).m_ScenarioRid = scenario;
}

void RaycastOcclusionCull::BufferSetSize(Core::Rid buffer, const Math::IVec2 &size) {
    RUNIC_ERR_FAIL_COND(!m_Buffers.contains(buffer));
    m_Buffers.at(buffer).Resize(size);
}

Math::Vec2 RaycastOcclusionCull::GetJitter(const Math::Rect &viewportRect, const Math::IVec2 &bufferSize) {
    constexpr std::uint64_t kNoFramesDrawn = 0;
    if (!m_JitterEnabled) {
        return kNoJitter;
    }

    // Prevent divide by zero when using NULL viewport.
    if ((bufferSize.x <= 0) || (bufferSize.y <= 0)) {
        return kNoJitter;
    }

    std::int32_t frame =
        static_cast<std::int32_t>(m_Context.framesDrawn != nullptr ? *m_Context.framesDrawn : kNoFramesDrawn);
    frame %= kJitterPhases;

    Math::Vec2 jitter = kNoJitter;

    switch (frame) {
    default:
        break;
    case 1: {
        jitter = Math::Vec2(-1, -1);
    } break;
    case 2: {
        jitter = Math::Vec2(1, -1);
    } break;
    case 3: {
        jitter = Math::Vec2(-1, 1);
    } break;
    case 4: {
        jitter = Math::Vec2(1, 1);
    } break;
    case 5: {
        jitter = Math::Vec2(-0.5f, -0.5f);
    } break;
    case 6: {
        jitter = Math::Vec2(0.5f, -0.5f);
    } break;
    case 7: {
        jitter = Math::Vec2(-0.5f, 0.5f);
    } break;
    case 8: {
        jitter = Math::Vec2(0.5f, 0.5f);
    } break;
    }
    const Math::Vec2 halfExtents = viewportRect.size * kHalf;
    jitter *=
        Math::Vec2(halfExtents.x / static_cast<float>(bufferSize.x), halfExtents.y / static_cast<float>(bufferSize.y));

    // The multiplier here determines the jitter magnitude in pixels.
    // It seems like a value of 0.66 matches well the above jittering pattern as it generates subpixel samples at 0, 1/3
    // and 2/3
    // Higher magnitude gives fewer false hidden, but more false shown.
    // False hidden is obvious to viewer, false shown is not.
    // False shown can lower percentage that are occluded, and therefore performance.
    jitter *= kJitterMagnitude;

    return jitter;
}

void RaycastOcclusionCull::BufferUpdate(Core::Rid bufferRid, const Math::Mat4 &camTransform,
                                        const Math::Mat4 &camProjection, bool camOrthogonal) {
    if (!m_Buffers.contains(bufferRid)) {
        return;
    }

    RaycastHZBuffer &buffer = m_Buffers.at(bufferRid);

    if (buffer.IsEmpty() || !m_Scenarios.contains(buffer.m_ScenarioRid)) {
        return;
    }

    Scenario &scenario = m_Scenarios.at(buffer.m_ScenarioRid);
    scenario.Update();

    const Math::Rect vpRect = GetViewportRect(camProjection);
    Math::Vec2 bottomLeft = vpRect.position;
    bottomLeft += GetJitter(vpRect, buffer.GetOcclusionBufferSize());
    const Math::Vec3 nearBottomLeft = Math::Vec3(bottomLeft.x, bottomLeft.y, -ZNear(camProjection));

    buffer.UpdateCameraRays(camTransform, nearBottomLeft, vpRect.size, ZFar(camProjection), camOrthogonal);

    scenario.Raycast(buffer.m_CameraRays, buffer.m_CameraRayMasks.data(), buffer.m_CameraRaysTileCount);
    buffer.SortRays(Negated(BasisColumnZ(camTransform)), camOrthogonal);
    buffer.UpdateMips();
}

RaycastOcclusionCull::HZBuffer *RaycastOcclusionCull::BufferGetPtr(Core::Rid buffer) {
    if (!m_Buffers.contains(buffer)) {
        return nullptr;
    }
    return &m_Buffers.at(buffer);
}

Core::Rid RaycastOcclusionCull::BufferGetDebugTexture(Core::Rid buffer) {
    RUNIC_ERR_FAIL_COND_V(!m_Buffers.contains(buffer), Core::Rid());
    return m_Buffers.at(buffer).GetDebugTexture();
}

////////////////////////////////////////////////////////

void RaycastOcclusionCull::SetBuildQuality(RSE::ViewportOcclusionCullingBuildQuality quality) {
    if (m_BuildQuality == quality) {
        return;
    }

    m_BuildQuality = quality;

    for (auto &[rid, scenario] : m_Scenarios) {
        scenario.dirty = true;
    }
}

void RaycastOcclusionCull::InitEmbree() {
#ifdef __SSE2__
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif

    m_EmbreeThreads = static_cast<std::uint32_t>(Max(kMinEmbreeThreads, GetProcessorCount() - kEmbreeSpareProcessors));
    const std::string settings = std::format(kEmbreeDeviceConfig, m_EmbreeThreads);
    m_EbrDevice = rtcNewDevice(settings.c_str());
}

RaycastOcclusionCull::RaycastOcclusionCull(const Context &context) : RaycastOcclusionCull(context, Settings{}) {}

RaycastOcclusionCull::RaycastOcclusionCull(const Context &context, const Settings &settings)
    : m_Context(context), m_BuildQuality(settings.bvhBuildQuality), m_JitterEnabled(settings.jitterProjection) {}

RaycastOcclusionCull::~RaycastOcclusionCull() {
    for (auto &[rid, scenario] : m_Scenarios) {
        scenario.Free();
    }

    if (m_EbrDevice != nullptr) {
        rtcReleaseDevice(m_EbrDevice);
    }
}

} // namespace Runic::Renderer::Detail
