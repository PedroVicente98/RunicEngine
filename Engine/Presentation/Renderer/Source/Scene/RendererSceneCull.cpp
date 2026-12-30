/**************************************************************************/
/*  renderer_scene_cull.cpp                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_cull.cpp; rewritten in Runic types.
// Contract: ARCHITECTURE.md.

#include "Scene/RendererSceneCull.hpp"

#include "WorkerPool.hpp"

#include "Device/ErrorChecks.hpp"
#include "Scene/RendererCompositor.hpp"
#include "Scene/RendererSceneOcclusionCull.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Scene/SceneMath.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Storage/RendererMaterialStorage.hpp"
#include "Storage/RendererMeshStorage.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "scene cull";

// Godot's 1 << base_type: an instance type's bit in a mask of types; a mask of none.
constexpr std::uint32_t kTypeBit = 1;
constexpr std::uint32_t kNoTypes = 0;
// The index an instance has in an array it is not in (Godot's -1).
constexpr std::int32_t kNoIndex = -1;
// The first viewport visibility bit, and the last one, which Godot falls back to when 64 viewports use them all.
constexpr std::uint64_t kFirstViewportVisibilityBit = 1;
constexpr int kLastViewportVisibilityBitShift = 63;
// What instance_set_custom_aabb takes for no custom box: Godot's AABB().
const Math::AABB kNoCustomAabb{};
// What free and a freed lightmap give instance_geometry_set_lightmap: no lightmap, Godot's Rect2() and slice 0.
const Math::Rect kNoLightmapUvScale{};
constexpr int kNoLightmapSlice = 0;
// The parent fade alpha of an instance with no visibility parent, and the fade range Godot gives one that fades
// nothing.
constexpr float kNoParentFade = 1.0f;
constexpr bool kFadeDisabled = false;
constexpr float kNoFadeRange = 0.0f;
// A visibility range's begin or end of 0 is none; an extra margin of 0 grows nothing.
constexpr float kNoVisibilityRange = 0.0f;
constexpr float kNoExtraMargin = 0.0f;
// The visibility depth of an instance nothing depends on.
constexpr std::uint32_t kNoDependencyDepth = 0;
// A new instance's occlusion timeout: none.
constexpr std::uint64_t kNoOcclusionTimeout = 0;
// A kept pair's check, which tells it from the pairs just found.
constexpr std::uint64_t kKeptPairCheck = 0;
// The motion box below which a moving instance's box is quantized (twice its longest axis), and Godot's quantization:
// a power of two of the motion's longest axis, halved.
constexpr float kMotionQuantizeLimit = 2.0f;
constexpr double kQuantizeBase = 2.0;
constexpr double kQuantizeFraction = 0.5;
// An SH's coefficients (Godot's lightmap_sh.size() == 9).
constexpr std::size_t kShCoefficients = 9;
// A transform's origin is its fourth column; a Transform3D is its basis's rows and its origin.
constexpr int kOriginColumn = kBasisSize;
constexpr int kTransformRows = kBasisSize + 1;
// None of the geometry instance's reflection probes, decals or voxel GI probes.
constexpr std::uint32_t kNoPairedInstances = 0;
// Godot's &p_convex[0]: the first plane of a convex shape.
constexpr std::size_t kFirstPlane = 0;
// Godot's render_pass = 1 in the constructor: the first frame's pass.
constexpr std::uint64_t kFirstRenderPass = 1;

// Godot's WorkerThreadPool::get_thread_count: the pool's workers, or the calling thread alone without one.
std::uint32_t ThreadCount(const Core::WorkerPool *pool) {
    return pool != nullptr ? pool->WorkerCount() : Core::kSingleWorker;
}

// Godot's (1 << base_type) & RSE::INSTANCE_GEOMETRY_MASK.
bool IsGeometry(RSE::InstanceType type) { return ((kTypeBit << type) & RSE::INSTANCE_GEOMETRY_MASK) != 0; }

// The tree an instance is filed in: geometry in one, everything else in the other.
RendererSceneCull::Scenario::IndexerType IndexerOf(RSE::InstanceType type) {
    return IsGeometry(type) ? RendererSceneCull::Scenario::INDEXER_GEOMETRY
                            : RendererSceneCull::Scenario::INDEXER_VOLUMES;
}

// Godot's Vector3::is_finite.
bool IsFinite(const Math::Vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Transform3D::xform(const AABB &).
Math::AABB TransformedAabb(const Math::Mat4 &transform, const Math::AABB &aabb) {
    return XformAabb(BasisOf(transform), Math::Vec3(transform[kOriginColumn]), aabb);
}

// Runic (D160): adds a cell to one of a scenario's lists of cells, keeping its place in the list; takes a cell out, the
// list's last cell taking its place (placeOf gives a cell's place in the list).
void AddToCellList(std::vector<RendererSceneCull::Cell *> &list, RendererSceneCull::Cell &cell, std::uint32_t &place) {
    place = static_cast<std::uint32_t>(list.size());
    list.push_back(&cell);
}

template <typename PlaceOf>
void RemoveFromCellList(std::vector<RendererSceneCull::Cell *> &list, std::uint32_t place, PlaceOf placeOf) {
    RendererSceneCull::Cell *lastCell = list.back();
    list[place] = lastCell;
    placeOf(*lastCell) = place;
    list.pop_back();
}

} // namespace

/* CELLS (Runic, D160) */

Math::Vec3 RendererSceneCull::CellToCell(::Runic::RenderData::RenderCell from, ::Runic::RenderData::RenderCell to) {
    return Math::Vec3(
        static_cast<float>(static_cast<double>(std::int64_t{from.x} - to.x) * ::Runic::RenderData::kRenderCellSizeM),
        static_cast<float>(static_cast<double>(std::int64_t{from.y} - to.y) * ::Runic::RenderData::kRenderCellSizeM),
        static_cast<float>(static_cast<double>(std::int64_t{from.z} - to.z) * ::Runic::RenderData::kRenderCellSizeM));
}

bool RendererSceneCull::IsFarReaching(const Math::AABB &box) {
    constexpr double kNearStart = -kNearCellReach * ::Runic::RenderData::kRenderCellSizeM;
    constexpr double kNearEnd = (kOwnCellExtent + kNearCellReach) * ::Runic::RenderData::kRenderCellSizeM;
    for (int axis = 0; axis < kCellAxes; axis++) {
        if (static_cast<double>(box.position[axis]) < kNearStart ||
            static_cast<double>(box.position[axis] + box.size[axis]) > kNearEnd) {
            return true;
        }
    }
    return false;
}

RendererSceneCull::Cell *RendererSceneCull::GetOrMakeCell(Scenario &scenario, ::Runic::RenderData::RenderCell coords) {
    std::unique_ptr<Cell> &slot = scenario.cells[coords];
    if (!slot) {
        slot = std::make_unique<Cell>();
        slot->coords = coords;
    }
    return slot.get();
}

void RendererSceneCull::CountLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer, bool far) {
    if (cell.leafCount[indexer]++ == 0) {
        AddToCellList(scenario.cellsWithLeaves[indexer], cell, cell.listIndex[indexer]);
    }
    if (far) {
        CountFarLeaf(scenario, cell, indexer);
    }
}

void RendererSceneCull::UncountLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer, bool far) {
    if (far) {
        UncountFarLeaf(scenario, cell, indexer);
    }
    if (--cell.leafCount[indexer] == 0) {
        RemoveFromCellList(scenario.cellsWithLeaves[indexer], cell.listIndex[indexer],
                           [indexer](Cell &moved) -> std::uint32_t & { return moved.listIndex[indexer]; });
    }
}

void RendererSceneCull::CountFarLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer) {
    if (cell.farLeafCount[indexer]++ == 0) {
        AddToCellList(scenario.farReachingCells[indexer], cell, cell.farListIndex[indexer]);
    }
}

void RendererSceneCull::UncountFarLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer) {
    if (--cell.farLeafCount[indexer] == 0) {
        RemoveFromCellList(scenario.farReachingCells[indexer], cell.farListIndex[indexer],
                           [indexer](Cell &moved) -> std::uint32_t & { return moved.farListIndex[indexer]; });
    }
}

void RendererSceneCull::FreeCellIfEmpty(Scenario &scenario, Cell &cell) {
    for (int i = 0; i < Scenario::INDEXER_MAX; i++) {
        if (cell.leafCount[i] != 0) {
            return;
        }
    }
    const ::Runic::RenderData::RenderCell coords = cell.coords; // the cell goes with its map entry
    scenario.cells.erase(coords);
}

void RendererSceneCull::OptimizeNextCell(Scenario &scenario, Scenario::IndexerType indexer, int passes) {
    std::vector<Cell *> &cells = scenario.cellsWithLeaves[indexer];
    if (cells.empty()) {
        return;
    }
    std::size_t &cursor = scenario.optimizeCursor[indexer];
    if (cursor >= cells.size()) {
        cursor = 0;
    }
    cells[cursor]->indexers[indexer].OptimizeIncremental(passes);
    cursor++;
}

Math::Mat4 RendererSceneCull::OcclusionTransform(const Instance &instance) {
    const Core::WorldPosition corner = ::Runic::RenderData::CellCorner(instance.cell);
    Math::Mat4 transform = instance.transform;
    Math::Vec4 &origin = transform[kOriginColumn];
    origin.x = static_cast<float>(corner.x + static_cast<double>(origin.x));
    origin.y = static_cast<float>(corner.y + static_cast<double>(origin.y));
    origin.z = static_cast<float>(corner.z + static_cast<double>(origin.z));
    return transform;
}

RendererSceneOcclusionCull &RendererSceneCull::OcclusionCulling() const {
    return m_Context.occlusionCull != nullptr ? *m_Context.occlusionCull : *m_DummyOcclusionCulling;
}

void RendererSceneCull::InstanceLightData::DecrementShadowDirty() {
    shadowDirtyCount--;
    // Godot's DEV_ASSERT, in every build (D27): it stops the program.
    if (shadowDirtyCount < 0) [[unlikely]] {
        RUNIC_CRASH_NOW_MSG("FATAL: DEV_ASSERT failed \"shadowDirtyCount >= 0\" is false.");
    }
}

void RendererSceneCull::Instance::DependencyChanged(Dependency::DependencyChangedNotification notification,
                                                    DependencyTracker *tracker) {
    Instance *instance = static_cast<Instance *>(tracker->userdata);
    switch (notification) {
    case Dependency::DEPENDENCY_CHANGED_SKELETON_DATA:
    case Dependency::DEPENDENCY_CHANGED_SKELETON_BONES:
    case Dependency::DEPENDENCY_CHANGED_AABB: {
        instance->sceneCull->InstanceQueueUpdate(instance, true, false);

    } break;
    case Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES:
    case Dependency::DEPENDENCY_CHANGED_MATERIAL: {
        instance->sceneCull->InstanceQueueUpdate(instance, false, true);
    } break;
    case Dependency::DEPENDENCY_CHANGED_MESH:
    case Dependency::DEPENDENCY_CHANGED_PARTICLES:
    case Dependency::DEPENDENCY_CHANGED_MULTIMESH:
    case Dependency::DEPENDENCY_CHANGED_DECAL:
    case Dependency::DEPENDENCY_CHANGED_LIGHT: {
        instance->sceneCull->InstanceQueueUpdate(instance, true, true);
    } break;
    case Dependency::DEPENDENCY_CHANGED_REFLECTION_PROBE:
    case Dependency::DEPENDENCY_CHANGED_LIGHT_SOFT_SHADOW_AND_PROJECTOR:
    case Dependency::DEPENDENCY_CHANGED_CULL_MASK: {
        // requires repairing
        if (instance->indexerId.IsValid()) {
            instance->sceneCull->UnpairInstance(instance);
            instance->sceneCull->InstanceQueueUpdate(instance, true, true);
        }

    } break;
    default: {
        // Ignored notifications.
    } break;
    }
}

void RendererSceneCull::Instance::DependencyDeleted(const Core::Rid &dependency, DependencyTracker *tracker) {
    Instance *instance = static_cast<Instance *>(tracker->userdata);

    if (dependency == instance->base) {
        instance->sceneCull->InstanceSetBase(instance->self, Core::Rid());
    } else if (dependency == instance->skeleton) {
        instance->sceneCull->InstanceAttachSkeleton(instance->self, Core::Rid());
    } else {
        // It's possible the same material is used in multiple slots,
        // so we check whether we need to clear them all.
        if (dependency == instance->materialOverride) {
            instance->sceneCull->InstanceGeometrySetMaterialOverride(instance->self, Core::Rid());
        }
        if (dependency == instance->materialOverlay) {
            instance->sceneCull->InstanceGeometrySetMaterialOverlay(instance->self, Core::Rid());
        }
        for (std::size_t i = 0; i < instance->materials.size(); i++) {
            if (dependency == instance->materials[i]) {
                instance->sceneCull->InstanceSetSurfaceOverrideMaterial(instance->self, static_cast<int>(i),
                                                                        Core::Rid());
            }
        }
        if (instance->baseType == RSE::INSTANCE_PARTICLES) {
            // The particles' process material, which Godot clears when it is the dependency deleted
            // (RSG::particles_storage->particles_get_process_material and particles_set_process_material): the
            // particles' (checkpoint 6).
        }

        // Even if no change is made we still need to call `_instance_queue_update`.
        // This dependency could also be a result of the freed material being used
        // by the mesh this mesh instance uses.
        instance->sceneCull->InstanceQueueUpdate(instance, false, true);
    }
}

/* EVENT QUEUING */

void RendererSceneCull::Tick() {
    if (m_InterpolationData.interpolationEnabled) {
        UpdateInterpolationTick(true);
    }
}

void RendererSceneCull::PreDraw(bool willDraw) {
    if (m_InterpolationData.interpolationEnabled) {
        UpdateInterpolationFrame(willDraw);
    }
}

/* CAMERA API */

Core::Rid RendererSceneCull::CameraAllocate() { return m_CameraOwner.AllocateRid(); }
void RendererSceneCull::CameraInitialize(Core::Rid rid) { m_CameraOwner.InitializeRid(rid); }

void RendererSceneCull::CameraSetPerspective(Core::Rid cameraRid, float fovyDegrees, float zNear, float zFar) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->type = Camera::PERSPECTIVE;
    camera->fov = fovyDegrees;
    camera->znear = zNear;
    camera->zfar = zFar;
    camera->offsets.clear();
    camera->projections.clear();
}

void RendererSceneCull::CameraSetOrthogonal(Core::Rid cameraRid, float size, float zNear, float zFar) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->type = Camera::ORTHOGONAL;
    camera->size = size;
    camera->znear = zNear;
    camera->zfar = zFar;
    camera->offsets.clear();
    camera->projections.clear();
}

void RendererSceneCull::CameraSetFrustum(Core::Rid cameraRid, float size, Math::Vec2 offset, float zNear, float zFar) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->type = Camera::FRUSTUM;
    camera->size = size;
    camera->offset = offset;
    camera->znear = zNear;
    camera->zfar = zFar;
    camera->offsets.clear();
    camera->projections.clear();
}

void RendererSceneCull::CameraSetXrProjections(Core::Rid cameraRid, const std::vector<Math::Mat4> &projections,
                                               const std::vector<Math::Mat4> &offsets) {
    RUNIC_ERR_FAIL_COND(projections.empty());
    bool hasOffsets = !offsets.empty();
    RUNIC_ERR_FAIL_COND(hasOffsets && offsets.size() != projections.size());

    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->type = Camera::XR;
    camera->offsets.resize(projections.size());
    camera->projections.resize(projections.size());
    for (std::size_t i = 0; i < projections.size(); i++) {
        if (hasOffsets) {
            camera->offsets[i] = offsets[i];
        } else {
            camera->offsets[i] = Math::Mat4(1.0f);
        }
        camera->projections[i] = projections[i];
    }
}

void RendererSceneCull::CameraSetTransform(Core::Rid cameraRid, ::Runic::RenderData::RenderCell cell,
                                           const Math::Mat4 &transform) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);

    camera->cell = cell;
    camera->transform = Orthonormalized(transform);
}

void RendererSceneCull::CameraSetCullMask(Core::Rid cameraRid, std::uint32_t layers) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);

    camera->visibleLayers = layers;
}

void RendererSceneCull::CameraSetEnvironment(Core::Rid cameraRid, Core::Rid env) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->env = env;
}

void RendererSceneCull::CameraSetCameraAttributes(Core::Rid cameraRid, Core::Rid attributes) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->attributes = attributes;
}

void RendererSceneCull::CameraSetCompositor(Core::Rid cameraRid, Core::Rid compositor) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->compositor = compositor;
}

void RendererSceneCull::CameraSetUseVerticalAspect(Core::Rid cameraRid, bool enable) {
    Camera *camera = m_CameraOwner.GetOrNull(cameraRid);
    RUNIC_ERR_FAIL_NULL(camera);
    camera->vaspect = enable;
}

bool RendererSceneCull::IsCamera(Core::Rid camera) const { return m_CameraOwner.Owns(camera); }

/* OCCLUDER API */

Core::Rid RendererSceneCull::OccluderAllocate() { return OcclusionCulling().OccluderAllocate(); }

void RendererSceneCull::OccluderInitialize(Core::Rid rid) { OcclusionCulling().OccluderInitialize(rid); }

void RendererSceneCull::OccluderSetMesh(Core::Rid occluder, const std::vector<Math::Vec3> &vertices,
                                        const std::vector<std::int32_t> &indices) {
    OcclusionCulling().OccluderSetMesh(occluder, vertices, indices);
}

/* SCENARIO API */

void RendererSceneCull::InstancePairWith(Instance *pA, Instance *pB) const {
    Instance *A = pA;
    Instance *B = pB;

    // instance indices are designed so greater always contains lesser
    if (A->baseType > B->baseType) {
        std::swap(A, B); // lesser always first
    }

    if (B->baseType == RSE::INSTANCE_LIGHT && IsGeometry(A->baseType)) {
        InstanceLightData *light = static_cast<InstanceLightData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        if (!(light->cullMask & A->layerMask)) {
            // Early return if the object's layer mask doesn't match the light's cull mask.
            return;
        }

        geom->lights.insert(B);
        light->geometries.insert(A);

        if (geom->canCastShadows) {
            light->MakeShadowDirty();
        }

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_LIGHTING_DIRTY;
        }

        if (light->usesProjector) {
            geom->projectorCount++;
            if (geom->projectorCount == 1) {
                InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
                idata.flags |= InstanceData::FLAG_GEOM_PROJECTOR_SOFTSHADOW_DIRTY;
            }
        }

        if (light->usesSoftshadow) {
            geom->softshadowCount++;
            if (geom->softshadowCount == 1) {
                InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
                idata.flags |= InstanceData::FLAG_GEOM_PROJECTOR_SOFTSHADOW_DIRTY;
            }
        }

    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_REFLECTION_PROBE)) &&
               B->baseType == RSE::INSTANCE_REFLECTION_PROBE && IsGeometry(A->baseType)) {
        // Godot first returns when the geometry's layers miss the probe's reflection mask
        // (RSG::light_storage->reflection_probe_get_reflection_mask): the reflection probes' (checkpoint 3), which the
        // utilities report from then.

        InstanceReflectionProbeData *reflectionProbe = static_cast<InstanceReflectionProbeData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        geom->reflectionProbes.insert(B);
        reflectionProbe->geometries.insert(A);

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_REFLECTION_DIRTY;
        }

    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_DECAL)) && B->baseType == RSE::INSTANCE_DECAL &&
               IsGeometry(A->baseType)) {
        InstanceDecalData *decal = static_cast<InstanceDecalData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        if (!(decal->cullMask & A->layerMask)) {
            // Early return if the object's layer mask doesn't match the decal's cull mask.
            return;
        }

        geom->decals.insert(B);
        decal->geometries.insert(A);

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_DECAL_DIRTY;
        }

    } else if (B->baseType == RSE::INSTANCE_LIGHTMAP && IsGeometry(A->baseType)) {
        InstanceLightmapData *lightmapData = static_cast<InstanceLightmapData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        if (A->dynamicGi) {
            geom->lightmapCaptures.insert(B);
            lightmapData->geometries.insert(A);

            if (A->scenario && A->arrayIndex >= 0) {
                InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
                idata.flags |= InstanceData::FLAG_LIGHTMAP_CAPTURE;
            }
            InstanceQueueUpdate(A, false, false); // need to update capture
        }

    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_VOXEL_GI)) &&
               B->baseType == RSE::INSTANCE_VOXEL_GI && IsGeometry(A->baseType)) {
        InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        geom->voxelGiInstances.insert(B);

        if (A->dynamicGi) {
            voxelGi->dynamicGeometries.insert(A);
        } else {
            voxelGi->geometries.insert(A);
        }

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_VOXEL_GI_DIRTY;
        }

    } else if (B->baseType == RSE::INSTANCE_VOXEL_GI && A->baseType == RSE::INSTANCE_LIGHT) {
        InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(B->baseData.get());
        voxelGi->lights.insert(A);
    } else if (B->baseType == RSE::INSTANCE_PARTICLES_COLLISION && A->baseType == RSE::INSTANCE_PARTICLES) {
        InstanceParticlesCollisionData *collision = static_cast<InstanceParticlesCollisionData *>(B->baseData.get());

        if ((collision->cullMask & A->layerMask)) {
            // RSG::particles_storage->particles_add_collision: the particles' (checkpoint 6).
        }
    }
}

void RendererSceneCull::InstanceUnpairWith(Instance *pA, Instance *pB) const {
    Instance *A = pA;
    Instance *B = pB;

    // instance indices are designed so greater always contains lesser
    if (A->baseType > B->baseType) {
        std::swap(A, B); // lesser always first
    }

    if (B->baseType == RSE::INSTANCE_LIGHT && IsGeometry(A->baseType)) {
        InstanceLightData *light = static_cast<InstanceLightData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        if (!(light->cullMask & A->layerMask)) {
            // Early return if the object's layer mask doesn't match the light's cull mask.
            return;
        }

        geom->lights.erase(B);
        light->geometries.erase(A);

        if (geom->canCastShadows) {
            light->MakeShadowDirty();
        }

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_LIGHTING_DIRTY;
        }

        if (light->usesProjector) {
            // Godot's DEBUG_ENABLED check, in every build (D27).
            if (geom->projectorCount == 0) {
                RUNIC_ERR_PRINT("geom->projector_count==0 - BUG!");
            }
            geom->projectorCount--;
            if (geom->projectorCount == 0) {
                InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
                idata.flags |= InstanceData::FLAG_GEOM_PROJECTOR_SOFTSHADOW_DIRTY;
            }
        }

        if (light->usesSoftshadow) {
            // Godot's DEBUG_ENABLED check, in every build (D27).
            if (geom->softshadowCount == 0) {
                RUNIC_ERR_PRINT("geom->softshadow_count==0 - BUG!");
            }
            geom->softshadowCount--;
            if (geom->softshadowCount == 0) {
                InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
                idata.flags |= InstanceData::FLAG_GEOM_PROJECTOR_SOFTSHADOW_DIRTY;
            }
        }

    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_REFLECTION_PROBE)) &&
               B->baseType == RSE::INSTANCE_REFLECTION_PROBE && IsGeometry(A->baseType)) {
        InstanceReflectionProbeData *reflectionProbe = static_cast<InstanceReflectionProbeData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        geom->reflectionProbes.erase(B);
        reflectionProbe->geometries.erase(A);

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_REFLECTION_DIRTY;
        }

    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_DECAL)) && B->baseType == RSE::INSTANCE_DECAL &&
               IsGeometry(A->baseType)) {
        InstanceDecalData *decal = static_cast<InstanceDecalData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        if (!(decal->cullMask & A->layerMask)) {
            // Early return if the object's layer mask doesn't match the decal's cull mask.
            return;
        }

        geom->decals.erase(B);
        decal->geometries.erase(A);

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_DECAL_DIRTY;
        }

    } else if (B->baseType == RSE::INSTANCE_LIGHTMAP && IsGeometry(A->baseType)) {
        InstanceLightmapData *lightmapData = static_cast<InstanceLightmapData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());
        if (A->dynamicGi) {
            geom->lightmapCaptures.erase(B);

            if (geom->lightmapCaptures.empty() && A->scenario && A->arrayIndex >= 0) {
                InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
                idata.flags &= ~InstanceData::FLAG_LIGHTMAP_CAPTURE;
            }

            lightmapData->geometries.erase(A);
            InstanceQueueUpdate(A, false, false); // need to update capture
        }

    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_VOXEL_GI)) &&
               B->baseType == RSE::INSTANCE_VOXEL_GI && IsGeometry(A->baseType)) {
        InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(B->baseData.get());
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(A->baseData.get());

        geom->voxelGiInstances.erase(B);
        if (A->dynamicGi) {
            voxelGi->dynamicGeometries.erase(A);
        } else {
            voxelGi->geometries.erase(A);
        }

        if (A->scenario && A->arrayIndex >= 0) {
            InstanceData &idata = A->scenario->instanceData[A->arrayIndex];
            idata.flags |= InstanceData::FLAG_GEOM_VOXEL_GI_DIRTY;
        }

    } else if (B->baseType == RSE::INSTANCE_VOXEL_GI && A->baseType == RSE::INSTANCE_LIGHT) {
        InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(B->baseData.get());
        voxelGi->lights.erase(A);
    } else if (B->baseType == RSE::INSTANCE_PARTICLES_COLLISION && A->baseType == RSE::INSTANCE_PARTICLES) {
        InstanceParticlesCollisionData *collision = static_cast<InstanceParticlesCollisionData *>(B->baseData.get());

        if ((collision->cullMask & A->layerMask)) {
            // RSG::particles_storage->particles_remove_collision: the particles' (checkpoint 6).
        }
    }
}

Core::Rid RendererSceneCull::ScenarioAllocate() { return m_ScenarioOwner.AllocateRid(); }
void RendererSceneCull::ScenarioInitialize(Core::Rid rid) {
    m_ScenarioOwner.InitializeRid(rid);

    Scenario *scenario = m_ScenarioOwner.GetOrNull(rid);
    scenario->self = rid;

    // The reflection probes' shadow atlas (RSG::light_storage->shadow_atlas_create, of size 1024 to "make enough
    // shadows for close distance, don't bother with rest", its quadrants subdivided 4, 4, 4 and 8) and the reflection
    // atlas (reflection_atlas_create): the light storage's (checkpoint 3).

    // Godot gives the instance bounds, data and visibility arrays their page pools: here they are std::vectors.

    OcclusionCulling().AddScenario(rid);
}

void RendererSceneCull::ScenarioSetEnvironment(Core::Rid scenarioRid, Core::Rid environment) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL(scenario);
    scenario->environment = environment;
}

void RendererSceneCull::ScenarioSetCameraAttributes(Core::Rid scenarioRid, Core::Rid cameraAttributes) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL(scenario);
    scenario->cameraAttributes = cameraAttributes;
}

void RendererSceneCull::ScenarioSetCompositor(Core::Rid scenarioRid, Core::Rid compositor) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL(scenario);
    scenario->compositor = compositor;
}

void RendererSceneCull::ScenarioSetFallbackEnvironment(Core::Rid scenarioRid, Core::Rid environment) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL(scenario);
    scenario->fallbackEnvironment = environment;
}

void RendererSceneCull::ScenarioSetReflectionAtlasSize(Core::Rid scenarioRid, int /*reflectionSize*/,
                                                       int /*reflectionCount*/) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL(scenario);
    // RSG::light_storage->reflection_atlas_set_size of the scenario's reflection atlas: the light storage's
    // (checkpoint 3).
}

bool RendererSceneCull::IsScenario(Core::Rid scenario) const { return m_ScenarioOwner.Owns(scenario); }

Core::Rid RendererSceneCull::ScenarioGetEnvironment(Core::Rid scenarioRid) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL_V(scenario, Core::Rid());
    return scenario->environment;
}

void RendererSceneCull::ScenarioRemoveViewportVisibilityMask(Core::Rid scenarioRid, Core::Rid viewport) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL(scenario);
    if (!scenario->viewportVisibilityMasks.contains(viewport)) {
        return;
    }

    std::uint64_t mask = scenario->viewportVisibilityMasks[viewport];
    scenario->usedViewportVisibilityBits &= ~mask;
    scenario->viewportVisibilityMasks.erase(viewport);
}

void RendererSceneCull::ScenarioAddViewportVisibilityMask(Core::Rid scenarioRid, Core::Rid viewport) {
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL(scenario);
    RUNIC_ERR_FAIL_COND(scenario->viewportVisibilityMasks.contains(viewport));

    std::uint64_t newMask = kFirstViewportVisibilityBit;
    while (newMask & scenario->usedViewportVisibilityBits) {
        newMask <<= 1;
    }

    if (newMask == 0) {
        RUNIC_ERR_PRINT("Only 64 viewports per scenario allowed when using visibility ranges.");
        newMask = kFirstViewportVisibilityBit << kLastViewportVisibilityBitShift;
    }

    scenario->viewportVisibilityMasks[viewport] = newMask;
    scenario->usedViewportVisibilityBits |= newMask;
}

/* INSTANCING API */

void RendererSceneCull::InstanceQueueUpdate(Instance *instance, bool updateAabb, bool updateDependencies) const {
    if (updateAabb) {
        instance->updateAabb = true;
    }
    if (updateDependencies) {
        instance->updateDependencies = true;
    }

    if (instance->updateItem.InList()) {
        return;
    }

    m_InstanceUpdateList.Add(&instance->updateItem);
}

Core::Rid RendererSceneCull::InstanceAllocate() { return m_InstanceOwner.AllocateRid(); }
void RendererSceneCull::InstanceInitialize(Core::Rid rid) {
    m_InstanceOwner.InitializeRid(rid);
    Instance *instance = m_InstanceOwner.GetOrNull(rid);
    instance->self = rid;
    instance->sceneCull = this;
}

void RendererSceneCull::InstanceUpdateMeshInstance(Instance *instance) const {
    bool needsInstance = m_Context.meshStorage->MeshNeedsInstance(instance->base, instance->skeleton.IsValid());
    if (needsInstance != instance->meshInstance.IsValid()) {
        if (needsInstance) {
            // RSG::mesh_storage->mesh_instance_create: the mesh instances' (checkpoint 6, D90). Until then the
            // instance has none, and its mesh is drawn as it is.
        } else {
            // RSG::mesh_storage->mesh_instance_free: the mesh instances' (checkpoint 6, D90).
            instance->meshInstance = Core::Rid();
        }

        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        geom->geometryInstance->SetMeshInstance(instance->meshInstance);

        if (instance->scenario && instance->arrayIndex >= 0) {
            InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];
            if (instance->meshInstance.IsValid()) {
                idata.flags |= InstanceData::FLAG_USES_MESH_INSTANCE;
            } else {
                idata.flags &= ~InstanceData::FLAG_USES_MESH_INSTANCE;
            }
        }
    }

    if (instance->meshInstance.IsValid()) {
        // RSG::mesh_storage->mesh_instance_set_skeleton: the mesh instances' (checkpoint 6, D90).
    }
}

void RendererSceneCull::InstanceSetBase(Core::Rid instanceRid, Core::Rid base) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    Scenario *scenario = instance->scenario;

    if (instance->baseType != RSE::INSTANCE_NONE) {
        // free anything related to that base

        if (scenario && instance->indexerId.IsValid()) {
            UnpairInstance(instance);
        }

        if (instance->meshInstance.IsValid()) {
            // RSG::mesh_storage->mesh_instance_free: the mesh instances' (checkpoint 6, D90).
            instance->meshInstance = Core::Rid();
            // no need to set instance data flag here, as it was freed above
        }

        switch (instance->baseType) {
        case RSE::INSTANCE_MESH:
        case RSE::INSTANCE_MULTIMESH:
        case RSE::INSTANCE_PARTICLES: {
            InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
            m_SceneRender->GeometryInstanceFree(geom->geometryInstance);
        } break;
        case RSE::INSTANCE_LIGHT: {
            InstanceLightData *light = static_cast<InstanceLightData *>(instance->baseData.get());

            // The light's instance leaves the scenario's dynamic lights when the instance is visible and the light
            // dynamic and not directional (RSG::light_storage->light_get_type): the lights' (checkpoint 3).

            // Godot's DEBUG_ENABLED check, in every build (D27).
            if (light->geometries.size()) {
                RUNIC_ERR_PRINT("BUG, indexing did not unpair geometries from light.");
            }
            if (scenario && light->directionalElement) {
                scenario->directionalLights.erase(*light->directionalElement);
                light->directionalElement.reset();
            }
            // RSG::light_storage->light_instance_free: the lights' (checkpoint 3).
        } break;
        case RSE::INSTANCE_PARTICLES_COLLISION: {
            InstanceParticlesCollisionData *collision =
                static_cast<InstanceParticlesCollisionData *>(instance->baseData.get());
            m_Context.utilities->Free(collision->instance);
        } break;
        case RSE::INSTANCE_FOG_VOLUME: {
            InstanceFogVolumeData *volume = static_cast<InstanceFogVolumeData *>(instance->baseData.get());
            m_SceneRender->Free(volume->instance);
        } break;
        case RSE::INSTANCE_VISIBLITY_NOTIFIER: {
            // none
        } break;
        case RSE::INSTANCE_REFLECTION_PROBE: {
            InstanceReflectionProbeData *reflectionProbe =
                static_cast<InstanceReflectionProbeData *>(instance->baseData.get());
            // RSG::light_storage->reflection_probe_instance_free: the reflection probes' (checkpoint 3).
            if (reflectionProbe->updateList.InList()) {
                m_ReflectionProbeRenderList.Remove(&reflectionProbe->updateList);
            }
        } break;
        case RSE::INSTANCE_DECAL: {
            // RSG::texture_storage->decal_instance_free: the decals' (checkpoint 6).

        } break;
        case RSE::INSTANCE_LIGHTMAP: {
            InstanceLightmapData *lightmapData = static_cast<InstanceLightmapData *>(instance->baseData.get());
            // erase dependencies, since no longer a lightmap
            while (!lightmapData->users.empty()) {
                InstanceGeometrySetLightmap((*lightmapData->users.begin())->self, Core::Rid(), kNoLightmapUvScale,
                                            kNoLightmapSlice);
            }
            // RSG::light_storage->lightmap_instance_free: the lightmaps' (checkpoint 3).
        } break;
        case RSE::INSTANCE_VOXEL_GI: {
            InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(instance->baseData.get());
            // Godot's DEBUG_ENABLED checks, in every build (D27).
            if (voxelGi->geometries.size()) {
                RUNIC_ERR_PRINT("BUG, indexing did not unpair geometries from VoxelGI.");
            }
            if (voxelGi->lights.size()) {
                RUNIC_ERR_PRINT("BUG, indexing did not unpair lights from VoxelGI.");
            }
            if (voxelGi->updateElement.InList()) {
                m_VoxelGiUpdateList.Remove(&voxelGi->updateElement);
            }

            m_SceneRender->Free(voxelGi->probeInstance);

        } break;
        case RSE::INSTANCE_OCCLUDER: {
            if (scenario && instance->visible) {
                OcclusionCulling().ScenarioRemoveInstance(instance->scenario->self, instanceRid);
            }
        } break;
        default: {
        }
        }

        instance->baseData.reset();

        instance->materials.clear();
    }

    instance->baseType = RSE::INSTANCE_NONE;
    instance->base = Core::Rid();

    if (base.IsValid()) {
        instance->baseType = m_Context.utilities->GetBaseType(base);

        // fix up a specific malfunctioning case before the switch, so it can be handled
        if (instance->baseType == RSE::INSTANCE_NONE && OcclusionCulling().IsOccluder(base)) {
            instance->baseType = RSE::INSTANCE_OCCLUDER;
        }

        switch (instance->baseType) {
        case RSE::INSTANCE_NONE: {
            // Godot's ERR_PRINT_ONCE.
            if (!m_UnimplementedBaseTypeShown) {
                m_UnimplementedBaseTypeShown = true;
                RUNIC_ERR_PRINT("unimplemented base type encountered in renderer scene cull");
            }
            return;
        }
        case RSE::INSTANCE_LIGHT: {
            instance->baseData = std::make_unique<InstanceLightData>();

            // The light's element in the scenario's directional lights, when RSG::light_storage->light_get_type says
            // the light is directional, and its instance (light_instance_create): the lights' (checkpoint 3).
        } break;
        case RSE::INSTANCE_MESH:
        case RSE::INSTANCE_MULTIMESH:
        case RSE::INSTANCE_PARTICLES: {
            instance->baseData = std::make_unique<InstanceGeometryData>();
            InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
            geom->geometryInstance = m_SceneRender->GeometryInstanceCreate(base);

            RUNIC_ERR_FAIL_NULL(geom->geometryInstance);

            geom->geometryInstance->SetSkeleton(instance->skeleton);
            geom->geometryInstance->SetMaterialOverride(instance->materialOverride);
            geom->geometryInstance->SetMaterialOverlay(instance->materialOverlay);
            geom->geometryInstance->SetSurfaceMaterials(instance->materials);
            geom->geometryInstance->SetTransform(instance->transform, instance->aabb, instance->transformedAabb);
            geom->geometryInstance->SetLayerMask(instance->layerMask);
            geom->geometryInstance->SetPivotData(instance->sortingOffset, instance->useAabbCenter);
            geom->geometryInstance->SetLodBias(instance->lodBias);
            geom->geometryInstance->SetTransparency(instance->transparency);
            geom->geometryInstance->SetUseBakedLight(instance->bakedLight);
            geom->geometryInstance->SetUseDynamicGi(instance->dynamicGi);
            geom->geometryInstance->SetUseLightmap(Core::Rid(), instance->lightmapUvScale,
                                                   instance->lightmapSliceIndex);
            geom->geometryInstance->SetInstanceShaderUniformsOffset(instance->instanceUniforms.Location());
            geom->geometryInstance->SetCastDoubleSidedShadows(instance->castShadows ==
                                                              RSE::SHADOW_CASTING_SETTING_DOUBLE_SIDED);
            if (instance->lightmapSh.size() == kShCoefficients) {
                geom->geometryInstance->SetLightmapCapture(instance->lightmapSh.data());
            }

            for (Instance *E : instance->visibilityDependencies) {
                Instance *depInstance = E;
                RUNIC_ERR_CONTINUE(depInstance->arrayIndex == kNoIndex);
                RUNIC_ERR_CONTINUE(depInstance->scenario->instanceData[depInstance->arrayIndex].parentArrayIndex !=
                                   kNoIndex);
                depInstance->scenario->instanceData[depInstance->arrayIndex].parentArrayIndex = instance->arrayIndex;
            }
        } break;
        case RSE::INSTANCE_PARTICLES_COLLISION: {
            instance->baseData = std::make_unique<InstanceParticlesCollisionData>();
            // The collision's instance (RSG::particles_storage->particles_collision_instance_create), active while the
            // instance is visible (particles_collision_instance_set_active): the particles' (checkpoint 6).
        } break;
        case RSE::INSTANCE_FOG_VOLUME: {
            instance->baseData = std::make_unique<InstanceFogVolumeData>();
            // The volume's instance (scene_render->fog_volume_instance_create), active while the instance is visible
            // (fog_volume_instance_set_active): the fog's (checkpoint 4, D131).
        } break;
        case RSE::INSTANCE_VISIBLITY_NOTIFIER: {
            instance->baseData = std::make_unique<InstanceVisibilityNotifierData>();
            InstanceVisibilityNotifierData *vnd =
                static_cast<InstanceVisibilityNotifierData *>(instance->baseData.get());
            vnd->base = base;
        } break;
        case RSE::INSTANCE_REFLECTION_PROBE: {
            instance->baseData = std::make_unique<InstanceReflectionProbeData>();
            InstanceReflectionProbeData *reflectionProbe =
                static_cast<InstanceReflectionProbeData *>(instance->baseData.get());
            reflectionProbe->owner = instance;

            // The probe's instance (RSG::light_storage->reflection_probe_instance_create): the reflection probes'
            // (checkpoint 3).
        } break;
        case RSE::INSTANCE_DECAL: {
            instance->baseData = std::make_unique<InstanceDecalData>();
            InstanceDecalData *decal = static_cast<InstanceDecalData *>(instance->baseData.get());
            decal->owner = instance;

            // The decal's instance (RSG::texture_storage->decal_instance_create), given the instance's sorting offset
            // (decal_instance_set_sorting_offset): the decals' (checkpoint 6).
        } break;
        case RSE::INSTANCE_LIGHTMAP: {
            instance->baseData = std::make_unique<InstanceLightmapData>();
            // The lightmap's instance (RSG::light_storage->lightmap_instance_create): the lightmaps' (checkpoint 3).
        } break;
        case RSE::INSTANCE_VOXEL_GI: {
            instance->baseData = std::make_unique<InstanceVoxelGIData>();
            InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(instance->baseData.get());
            voxelGi->owner = instance;

            if (scenario && !voxelGi->updateElement.InList()) {
                m_VoxelGiUpdateList.Add(&voxelGi->updateElement);
            }

            // The probe's instance (scene_render->voxel_gi_instance_create): the GI's (checkpoint 4, D131).

        } break;
        case RSE::INSTANCE_OCCLUDER: {
            if (scenario) {
                OcclusionCulling().ScenarioSetInstance(scenario->self, instanceRid, base, OcclusionTransform(*instance),
                                                       instance->visible);
            }
        } break;
        default: {
        }
        }

        instance->base = base;

        if (instance->baseType == RSE::INSTANCE_MESH) {
            InstanceUpdateMeshInstance(instance);
        }

        // forcefully update the dependency now, so if for some reason it gets removed, we can immediately clear it
        m_Context.utilities->BaseUpdateDependency(base, &instance->dependencyTracker);
    }

    InstanceQueueUpdate(instance, true, true);
}

void RendererSceneCull::InstanceSetScenario(Core::Rid instanceRid, Core::Rid scenarioRid) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (instance->scenario) {
        instance->scenario->instances.Remove(&instance->scenarioItem);

        if (instance->indexerId.IsValid()) {
            UnpairInstance(instance);
        }

        switch (instance->baseType) {
        case RSE::INSTANCE_LIGHT: {
            InstanceLightData *light = static_cast<InstanceLightData *>(instance->baseData.get());
            // The light's instance leaves the scenario's dynamic lights when the instance is visible and the light
            // dynamic and not directional (RSG::light_storage->light_get_type): the lights' (checkpoint 3).

            // Godot's DEBUG_ENABLED check, in every build (D27).
            if (light->geometries.size()) {
                RUNIC_ERR_PRINT("BUG, indexing did not unpair geometries from light.");
            }
            if (light->directionalElement) {
                instance->scenario->directionalLights.erase(*light->directionalElement);
                light->directionalElement.reset();
            }
        } break;
        case RSE::INSTANCE_REFLECTION_PROBE: {
            // RSG::light_storage->reflection_probe_release_atlas_index: the reflection probes' (checkpoint 3).

        } break;
        case RSE::INSTANCE_PARTICLES_COLLISION: {
            m_HeightfieldParticleCollidersUpdateList.erase(instance);
        } break;
        case RSE::INSTANCE_VOXEL_GI: {
            InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(instance->baseData.get());

            // Godot's DEBUG_ENABLED checks, in every build (D27).
            if (voxelGi->geometries.size()) {
                RUNIC_ERR_PRINT("BUG, indexing did not unpair geometries from VoxelGI.");
            }
            if (voxelGi->lights.size()) {
                RUNIC_ERR_PRINT("BUG, indexing did not unpair lights from VoxelGI.");
            }

            if (voxelGi->updateElement.InList()) {
                m_VoxelGiUpdateList.Remove(&voxelGi->updateElement);
            }
        } break;
        case RSE::INSTANCE_OCCLUDER: {
            if (instance->visible) {
                OcclusionCulling().ScenarioRemoveInstance(instance->scenario->self, instanceRid);
            }
        } break;
        default: {
        }
        }

        instance->scenario = nullptr;
    }

    if (scenarioRid.IsValid()) {
        Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
        RUNIC_ERR_FAIL_NULL(scenario);

        instance->scenario = scenario;

        scenario->instances.Add(&instance->scenarioItem);

        switch (instance->baseType) {
        case RSE::INSTANCE_LIGHT: {
            // The light's element in the scenario's directional lights, when RSG::light_storage->light_get_type says
            // the light is directional: the lights' (checkpoint 3).
        } break;
        case RSE::INSTANCE_VOXEL_GI: {
            InstanceVoxelGIData *voxelGi = static_cast<InstanceVoxelGIData *>(instance->baseData.get());
            if (!voxelGi->updateElement.InList()) {
                m_VoxelGiUpdateList.Add(&voxelGi->updateElement);
            }
        } break;
        case RSE::INSTANCE_OCCLUDER: {
            OcclusionCulling().ScenarioSetInstance(scenario->self, instanceRid, instance->base,
                                                   OcclusionTransform(*instance), instance->visible);
        } break;
        default: {
        }
        }

        InstanceQueueUpdate(instance, true, true);
    }
}

void RendererSceneCull::InstanceSetLayerMask(Core::Rid instanceRid, std::uint32_t mask) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (instance->layerMask == mask) {
        return;
    }

    // Particles and geometries need to be unpaired.
    // Needs to happen before layer mask changes so we can avoid attempting to unpair something that was never paired.
    if (instance->baseType == RSE::INSTANCE_PARTICLES || IsGeometry(instance->baseType)) {
        UnpairInstance(instance);
        InstanceQueueUpdate(instance, false, false);
    }

    instance->layerMask = mask;
    if (instance->scenario && instance->arrayIndex >= 0) {
        instance->scenario->instanceData[instance->arrayIndex].layerMask = mask;
    }

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetLayerMask(mask);

        if (geom->canCastShadows) {
            for (Instance *I : geom->lights) {
                InstanceLightData *light = static_cast<InstanceLightData *>(I->baseData.get());
                light->MakeShadowDirty();
            }
        }
    }
}

void RendererSceneCull::InstanceSetPivotData(Core::Rid instanceRid, float sortingOffset, bool useAabbCenter) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->sortingOffset = sortingOffset;
    instance->useAabbCenter = useAabbCenter;

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetPivotData(sortingOffset, useAabbCenter);
    } else if (instance->baseType == RSE::INSTANCE_DECAL && instance->baseData) {
        // RSG::texture_storage->decal_instance_set_sorting_offset: the decals' (checkpoint 6).
    }
}

void RendererSceneCull::InstanceGeometrySetTransparency(Core::Rid instanceRid, float transparency) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->transparency = transparency;

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetTransparency(transparency);
    }
}

void RendererSceneCull::InstanceSetTransform(Core::Rid instanceRid, ::Runic::RenderData::RenderCell cell,
                                             const Math::Mat4 &transform) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (instance->cell == cell && instance->transform == transform) {
        return; // Must be checked to avoid worst evil.
    }

    // Godot's DEBUG_ENABLED check, in every build (D27): the basis's rows and the origin are finite.
    const Math::Basis basis = BasisOf(transform);
    const Math::Vec3 origin(transform[kOriginColumn]);
    for (int i = 0; i < kTransformRows; i++) {
        const Math::Vec3 &v = i < kBasisSize ? basis.rows[static_cast<std::size_t>(i)] : origin;
        RUNIC_ERR_FAIL_COND(!IsFinite(v));
    }

    instance->cell = cell;
    instance->transform = transform;
    InstanceQueueUpdate(instance, true);
}

void RendererSceneCull::InstanceAttachObjectInstanceId(Core::Rid instanceRid, ObjectId id) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->objectId = id;
}

void RendererSceneCull::InstanceSetBlendShapeWeight(Core::Rid instanceRid, int /*shape*/, float /*weight*/) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (instance->updateItem.InList()) {
        UpdateDirtyInstance(instance);
    }

    if (instance->meshInstance.IsValid()) {
        // RSG::mesh_storage->mesh_instance_set_blend_shape_weight: the mesh instances' (checkpoint 6, D90).
    }

    InstanceQueueUpdate(instance, false, false);
}

void RendererSceneCull::InstanceSetSurfaceOverrideMaterial(Core::Rid instanceRid, int surface, Core::Rid material) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (instance->baseType == RSE::INSTANCE_MESH) {
        // may not have been updated yet, may also have not been set yet. When updated will be correcte, worst case
        instance->materials.resize(static_cast<std::size_t>(
            std::max(surface + 1, m_Context.meshStorage->MeshGetSurfaceCount(instance->base))));
    }

    RUNIC_ERR_FAIL_INDEX(surface, static_cast<int>(instance->materials.size()));

    instance->materials[static_cast<std::size_t>(surface)] = material;

    InstanceQueueUpdate(instance, false, true);
}

void RendererSceneCull::InstanceSetVisible(Core::Rid instanceRid, bool visible) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (instance->visible == visible) {
        return;
    }

    instance->visible = visible;

    if (visible) {
        if (instance->scenario != nullptr) {
            InstanceQueueUpdate(instance, true, false);
        }
    } else if (instance->indexerId.IsValid()) {
        UnpairInstance(instance);
    }

    if (instance->baseType == RSE::INSTANCE_LIGHT) {
        // A dynamic light that is not directional joins or leaves the scenario's dynamic lights
        // (RSG::light_storage->light_get_type): the lights' (checkpoint 3).
    }

    if (instance->baseType == RSE::INSTANCE_PARTICLES_COLLISION) {
        // RSG::particles_storage->particles_collision_instance_set_active: the particles' (checkpoint 6).
    }

    if (instance->baseType == RSE::INSTANCE_FOG_VOLUME) {
        // scene_render->fog_volume_instance_set_active: the fog's (checkpoint 4, D131).
    }

    if (instance->baseType == RSE::INSTANCE_OCCLUDER) {
        if (instance->scenario) {
            OcclusionCulling().ScenarioSetInstance(instance->scenario->self, instanceRid, instance->base,
                                                   OcclusionTransform(*instance), visible);
        }
    }
}

void RendererSceneCull::InstanceTeleport(Core::Rid instanceRid) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);
    instance->teleported = true;
}

void RendererSceneCull::InstanceSetCustomAabb(Core::Rid instanceRid, Math::AABB aabb) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (aabb != kNoCustomAabb) {
        // Set custom AABB
        instance->customAabb = aabb;

    } else {
        // Clear custom AABB
        instance->customAabb.reset();
    }

    if (instance->scenario) {
        InstanceQueueUpdate(instance, true, false);
    }
}

void RendererSceneCull::InstanceAttachSkeleton(Core::Rid instanceRid, Core::Rid skeleton) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    if (instance->skeleton == skeleton) {
        return;
    }

    instance->skeleton = skeleton;

    if (skeleton.IsValid()) {
        // update the dependency now, so if cleared, we remove it
        // (RSG::mesh_storage->skeleton_update_dependency: the skeletons', checkpoint 6, D90)
    }

    InstanceQueueUpdate(instance, true, true);

    if (IsGeometry(instance->baseType) && instance->baseData) {
        // Godot's, kept (P108): a multimesh's instance asks the mesh storage about the multimesh as a mesh, which
        // prints the storage's error and needs no mesh instance.
        InstanceUpdateMeshInstance(instance);

        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetSkeleton(skeleton);
    }
}

void RendererSceneCull::InstanceSetExtraVisibilityMargin(Core::Rid instanceRid, float margin) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->extraMargin = margin;
    InstanceQueueUpdate(instance, true, false);
}

void RendererSceneCull::InstanceSetIgnoreCulling(Core::Rid instanceRid, bool enabled) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);
    instance->ignoreAllCulling = enabled;

    if (instance->scenario && instance->arrayIndex >= 0) {
        InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];
        if (instance->ignoreAllCulling) {
            idata.flags |= InstanceData::FLAG_IGNORE_ALL_CULLING;
        } else {
            idata.flags &= ~InstanceData::FLAG_IGNORE_ALL_CULLING;
        }
    }
}

std::vector<RendererSceneCull::ObjectId> RendererSceneCull::InstancesCullAabb(::Runic::RenderData::RenderCell cell,
                                                                              const Math::AABB &aabb,
                                                                              Core::Rid scenarioRid) const {
    std::vector<ObjectId> instances;
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL_V(scenario, instances);

    UpdateDirtyInstances(); // check dirty instances before culling

    struct CullAabb {
        std::vector<ObjectId> instances;
        bool operator()(void *data) {
            Instance *instance = static_cast<Instance *>(data);
            if (instance->objectId != kNullObjectId) {
                instances.push_back(instance->objectId);
            }
            return false;
        }
    };

    CullAabb cullAabb;
    // Runic (D160): each tree is the trees of the cells the box may meet, the box moved into each cell's space.
    for (const Scenario::IndexerType indexer : {Scenario::INDEXER_GEOMETRY, Scenario::INDEXER_VOLUMES}) {
        ForEachCellNear(*scenario, indexer, cell, aabb, [&](Cell &visited, const Math::Vec3 &shift) {
            visited.indexers[indexer].AabbQuery(Math::AABB{aabb.position + shift, aabb.size}, cullAabb);
        });
    }
    return cullAabb.instances;
}

std::vector<RendererSceneCull::ObjectId> RendererSceneCull::InstancesCullRay(::Runic::RenderData::RenderCell cell,
                                                                             const Math::Vec3 &from,
                                                                             const Math::Vec3 &to,
                                                                             Core::Rid scenarioRid) const {
    std::vector<ObjectId> instances;
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL_V(scenario, instances);
    UpdateDirtyInstances(); // check dirty instances before culling

    struct CullRay {
        std::vector<ObjectId> instances;
        bool operator()(void *data) {
            Instance *instance = static_cast<Instance *>(data);
            if (instance->objectId != kNullObjectId) {
                instances.push_back(instance->objectId);
            }
            return false;
        }
    };

    CullRay cullRay;
    // Runic (D160): each tree is the trees of the cells the segment's box may meet, the segment moved into each cell's
    // space.
    const Math::AABB segmentBox = Math::AABB::FromMinMax(Math::Min(from, to), Math::Max(from, to));
    for (const Scenario::IndexerType indexer : {Scenario::INDEXER_GEOMETRY, Scenario::INDEXER_VOLUMES}) {
        ForEachCellNear(*scenario, indexer, cell, segmentBox, [&](Cell &visited, const Math::Vec3 &shift) {
            visited.indexers[indexer].RayQuery(from + shift, to + shift, cullRay);
        });
    }
    return cullRay.instances;
}

std::vector<RendererSceneCull::ObjectId> RendererSceneCull::InstancesCullConvex(::Runic::RenderData::RenderCell cell,
                                                                                const std::vector<Math::Plane> &convex,
                                                                                Core::Rid scenarioRid) const {
    std::vector<ObjectId> instances;
    Scenario *scenario = m_ScenarioOwner.GetOrNull(scenarioRid);
    RUNIC_ERR_FAIL_NULL_V(scenario, instances);
    UpdateDirtyInstances(); // check dirty instances before culling

    // Godot's &p_convex[0] stops the program when there is no plane (its Vector's CRASH_BAD_INDEX).
    RUNIC_CRASH_BAD_UNSIGNED_INDEX(kFirstPlane, convex.size());
    std::vector<Math::Vec3> points = ComputeConvexMeshPoints(convex.data(), static_cast<int>(convex.size()));

    struct CullConvex {
        std::vector<ObjectId> instances;
        bool operator()(void *data) {
            Instance *instance = static_cast<Instance *>(data);
            if (instance->objectId != kNullObjectId) {
                instances.push_back(instance->objectId);
            }
            return false;
        }
    };

    CullConvex cullConvex;
    // Runic (D160): a convex shape may be open, so each tree is the trees of every cell with leaves, each testing its
    // root first, the planes and points moved into each cell's space.
    std::vector<Math::Plane> cellPlanes(convex.size());
    std::vector<Math::Vec3> cellPoints(points.size());
    for (const Scenario::IndexerType indexer : {Scenario::INDEXER_GEOMETRY, Scenario::INDEXER_VOLUMES}) {
        ForEachCellWithLeaves(*scenario, indexer, cell, [&](Cell &visited, const Math::Vec3 &shift) {
            for (std::size_t i = 0; i < convex.size(); i++) {
                cellPlanes[i] = Math::Plane{convex[i].normal, convex[i].d + Math::Dot(convex[i].normal, shift)};
            }
            for (std::size_t i = 0; i < points.size(); i++) {
                cellPoints[i] = points[i] + shift;
            }
            visited.indexers[indexer].ConvexQuery(cellPlanes.data(), static_cast<int>(cellPlanes.size()),
                                                  cellPoints.data(), static_cast<int>(cellPoints.size()), cullConvex);
        });
    }
    return cullConvex.instances;
}

void RendererSceneCull::InstanceGeometrySetFlag(Core::Rid instanceRid, RSE::InstanceFlags flags, bool enabled) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    // ERR_FAIL_COND(((1 << instance->base_type) & RSE::INSTANCE_GEOMETRY_MASK));

    switch (flags) {
    case RSE::INSTANCE_FLAG_USE_BAKED_LIGHT: {
        instance->bakedLight = enabled;

        if (instance->scenario && instance->arrayIndex >= 0) {
            InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];
            if (instance->bakedLight) {
                idata.flags |= InstanceData::FLAG_USES_BAKED_LIGHT;
            } else {
                idata.flags &= ~InstanceData::FLAG_USES_BAKED_LIGHT;
            }
        }

        if (IsGeometry(instance->baseType) && instance->baseData) {
            InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
            RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
            geom->geometryInstance->SetUseBakedLight(enabled);
        }

    } break;
    case RSE::INSTANCE_FLAG_USE_DYNAMIC_GI: {
        if (enabled == instance->dynamicGi) {
            // bye, redundant
            return;
        }

        if (instance->indexerId.IsValid()) {
            UnpairInstance(instance);
            InstanceQueueUpdate(instance, true, true);
        }

        // once out of octree, can be changed
        instance->dynamicGi = enabled;

        if (IsGeometry(instance->baseType) && instance->baseData) {
            InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
            RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
            geom->geometryInstance->SetUseDynamicGi(enabled);
        }

    } break;
    case RSE::INSTANCE_FLAG_DRAW_NEXT_FRAME_IF_VISIBLE: {
        instance->redrawIfVisible = enabled;

        if (instance->scenario && instance->arrayIndex >= 0) {
            InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];
            if (instance->redrawIfVisible) {
                idata.flags |= InstanceData::FLAG_REDRAW_IF_VISIBLE;
            } else {
                idata.flags &= ~InstanceData::FLAG_REDRAW_IF_VISIBLE;
            }
        }

    } break;
    case RSE::INSTANCE_FLAG_IGNORE_OCCLUSION_CULLING: {
        instance->ignoreOcclusionCulling = enabled;

        if (instance->scenario && instance->arrayIndex >= 0) {
            InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];
            if (instance->ignoreOcclusionCulling) {
                idata.flags |= InstanceData::FLAG_IGNORE_OCCLUSION_CULLING;
            } else {
                idata.flags &= ~InstanceData::FLAG_IGNORE_OCCLUSION_CULLING;
            }
        }
    } break;
    default: {
    }
    }
}

void RendererSceneCull::InstanceGeometrySetCastShadowsSetting(Core::Rid instanceRid,
                                                              RSE::ShadowCastingSetting shadowCastingSetting) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->castShadows = shadowCastingSetting;

    if (instance->scenario && instance->arrayIndex >= 0) {
        InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];

        if (instance->castShadows != RSE::SHADOW_CASTING_SETTING_OFF) {
            idata.flags |= InstanceData::FLAG_CAST_SHADOWS;
        } else {
            idata.flags &= ~InstanceData::FLAG_CAST_SHADOWS;
        }

        if (instance->castShadows == RSE::SHADOW_CASTING_SETTING_SHADOWS_ONLY) {
            idata.flags |= InstanceData::FLAG_CAST_SHADOWS_ONLY;
        } else {
            idata.flags &= ~InstanceData::FLAG_CAST_SHADOWS_ONLY;
        }
    }

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);

        geom->geometryInstance->SetCastDoubleSidedShadows(instance->castShadows ==
                                                          RSE::SHADOW_CASTING_SETTING_DOUBLE_SIDED);
    }

    InstanceQueueUpdate(instance, false, true);
}

void RendererSceneCull::InstanceGeometrySetMaterialOverride(Core::Rid instanceRid, Core::Rid material) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->materialOverride = material;
    InstanceQueueUpdate(instance, false, true);

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetMaterialOverride(material);
    }
}

void RendererSceneCull::InstanceGeometrySetMaterialOverlay(Core::Rid instanceRid, Core::Rid material) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->materialOverlay = material;
    InstanceQueueUpdate(instance, false, true);

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetMaterialOverlay(material);
    }
}

void RendererSceneCull::InstanceGeometrySetVisibilityRange(Core::Rid instanceRid, float min, float max, float minMargin,
                                                           float maxMargin, RSE::VisibilityRangeFadeMode fadeMode) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->visibilityRangeBegin = min;
    instance->visibilityRangeEnd = max;
    instance->visibilityRangeBeginMargin = minMargin;
    instance->visibilityRangeEndMargin = maxMargin;
    instance->visibilityRangeFadeMode = fadeMode;

    UpdateInstanceVisibilityDependencies(instance);

    if (instance->scenario && instance->visibilityIndex != kNoIndex) {
        InstanceVisibilityData &vd = instance->scenario->instanceVisibility[instance->visibilityIndex];
        vd.rangeBegin = instance->visibilityRangeBegin;
        vd.rangeEnd = instance->visibilityRangeEnd;
        vd.rangeBeginMargin = instance->visibilityRangeBeginMargin;
        vd.rangeEndMargin = instance->visibilityRangeEndMargin;
        vd.fadeMode = fadeMode;
    }
}

void RendererSceneCull::InstanceSetVisibilityParent(Core::Rid instanceRid, Core::Rid parentInstance) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    Instance *oldParent = instance->visibilityParent;
    if (oldParent) {
        oldParent->visibilityDependencies.erase(instance);
        instance->visibilityParent = nullptr;
        UpdateInstanceVisibilityDepth(oldParent);
    }

    Instance *parent = m_InstanceOwner.GetOrNull(parentInstance);
    RUNIC_ERR_FAIL_COND(parentInstance.IsValid() && !parent);

    if (parent) {
        parent->visibilityDependencies.insert(instance);
        instance->visibilityParent = parent;

        bool cycleDetected = UpdateInstanceVisibilityDepth(parent);
        if (cycleDetected) {
            RUNIC_ERR_PRINT("Cycle detected in the visibility dependencies tree. The latest change to "
                            "visibility_parent will have no effect.");
            // Godot's, kept (P107): the link is undone, but the depths the walk raised stay.
            parent->visibilityDependencies.erase(instance);
            instance->visibilityParent = nullptr;
        }
    }

    UpdateInstanceVisibilityDependencies(instance);
}

bool RendererSceneCull::UpdateInstanceVisibilityDepth(Instance *startInstance) {
    bool cycleDetected = false;
    std::unordered_set<Instance *> traversedNodes;

    {
        Instance *instance = startInstance;
        while (instance) {
            if (!instance->visibilityDependencies.empty()) {
                std::uint32_t depth = kNoDependencyDepth;
                for (const Instance *E : instance->visibilityDependencies) {
                    depth = std::max(depth, E->visibilityDependenciesDepth);
                }
                instance->visibilityDependenciesDepth = depth + 1;
            } else {
                instance->visibilityDependenciesDepth = kNoDependencyDepth;
            }

            if (instance->scenario && instance->visibilityIndex != kNoIndex) {
                instance->scenario->instanceVisibility.Move(static_cast<std::uint64_t>(instance->visibilityIndex),
                                                            instance->visibilityDependenciesDepth);
            }

            traversedNodes.insert(instance);

            instance = instance->visibilityParent;
            if (traversedNodes.contains(instance)) {
                cycleDetected = true;
                break;
            }
        }
    }

    return cycleDetected;
}

void RendererSceneCull::UpdateInstanceVisibilityDependencies(Instance *instance) const {
    bool isGeometryInstance = IsGeometry(instance->baseType) && instance->baseData;
    bool hasVisibilityRange =
        instance->visibilityRangeBegin > kNoVisibilityRange || instance->visibilityRangeEnd > kNoVisibilityRange;
    bool needsVisibilityCull = hasVisibilityRange && isGeometryInstance && instance->arrayIndex != kNoIndex;

    if (!needsVisibilityCull && instance->visibilityIndex != kNoIndex) {
        instance->scenario->instanceVisibility.RemoveAt(static_cast<std::uint64_t>(instance->visibilityIndex));
        instance->visibilityIndex = kNoIndex;
    } else if (needsVisibilityCull && instance->visibilityIndex == kNoIndex) {
        InstanceVisibilityData vd;
        vd.instance = instance;
        vd.rangeBegin = instance->visibilityRangeBegin;
        vd.rangeEnd = instance->visibilityRangeEnd;
        vd.rangeBeginMargin = instance->visibilityRangeBeginMargin;
        vd.rangeEndMargin = instance->visibilityRangeEndMargin;
        vd.position = instance->transformedAabb.Center();
        // Runic (D160): the center, in the space of the cell whose tree holds the instance (its box's, but after a
        // degenerate transform, which moves the box and not the leaf).
        vd.cell = instance->indexerCell;
        if (instance->aabbCell != instance->indexerCell->coords) {
            vd.position += CellToCell(instance->aabbCell, instance->indexerCell->coords);
        }
        vd.arrayIndex = instance->arrayIndex;
        vd.fadeMode = instance->visibilityRangeFadeMode;

        instance->scenario->instanceVisibility.Insert(vd, instance->visibilityDependenciesDepth);
    }

    if (instance->scenario && instance->arrayIndex != kNoIndex) {
        InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];
        idata.visibilityIndex = instance->visibilityIndex;

        if (isGeometryInstance) {
            if (hasVisibilityRange && instance->visibilityRangeFadeMode == RSE::VISIBILITY_RANGE_FADE_SELF) {
                bool beginEnabled = instance->visibilityRangeBegin > kNoVisibilityRange;
                float beginMin = instance->visibilityRangeBegin - instance->visibilityRangeBeginMargin;
                float beginMax = instance->visibilityRangeBegin + instance->visibilityRangeBeginMargin;
                bool endEnabled = instance->visibilityRangeEnd > kNoVisibilityRange;
                float endMin = instance->visibilityRangeEnd - instance->visibilityRangeEndMargin;
                float endMax = instance->visibilityRangeEnd + instance->visibilityRangeEndMargin;
                idata.instanceGeometry->SetFadeRange(beginEnabled, beginMin, beginMax, endEnabled, endMin, endMax);
            } else {
                idata.instanceGeometry->SetFadeRange(kFadeDisabled, kNoFadeRange, kNoFadeRange, kFadeDisabled,
                                                     kNoFadeRange, kNoFadeRange);
            }
        }

        if ((hasVisibilityRange || instance->visibilityParent) &&
            (instance->visibilityIndex == kNoIndex || instance->visibilityDependenciesDepth == kNoDependencyDepth)) {
            idata.flags |= InstanceData::FLAG_VISIBILITY_DEPENDENCY_NEEDS_CHECK;
        } else {
            idata.flags &= ~InstanceData::FLAG_VISIBILITY_DEPENDENCY_NEEDS_CHECK;
        }

        if (instance->visibilityParent) {
            idata.parentArrayIndex = instance->visibilityParent->arrayIndex;
        } else {
            idata.parentArrayIndex = kNoIndex;
            if (isGeometryInstance) {
                idata.instanceGeometry->SetParentFadeAlpha(kNoParentFade);
            }
        }
    }
}

void RendererSceneCull::InstanceGeometrySetLightmap(Core::Rid instanceRid, Core::Rid lightmap,
                                                    const Math::Rect &lightmapUvScale, int sliceIndex) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    // Runic: Godot reads the given instance's data as a lightmap's whatever its base; an instance that is not a
    // lightmap is refused, before anything changes (a memory-safety fix, P106). Godot looks it up below.
    Instance *lightmapInstance = m_InstanceOwner.GetOrNull(lightmap);
    RUNIC_ERR_FAIL_COND(lightmapInstance && lightmapInstance->baseType != RSE::INSTANCE_LIGHTMAP);

    if (instance->lightmap) {
        InstanceLightmapData *lightmapData = static_cast<InstanceLightmapData *>(instance->lightmap->baseData.get());
        lightmapData->users.erase(instance);
        instance->lightmap = nullptr;
    }

    instance->lightmap = lightmapInstance;
    instance->lightmapUvScale = lightmapUvScale;
    instance->lightmapSliceIndex = sliceIndex;

    Core::Rid lightmapInstanceRid;

    if (lightmapInstance) {
        InstanceLightmapData *lightmapData = static_cast<InstanceLightmapData *>(lightmapInstance->baseData.get());
        lightmapData->users.insert(instance);
        lightmapInstanceRid = lightmapData->instance;
    }

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetUseLightmap(lightmapInstanceRid, lightmapUvScale, sliceIndex);
    }
}

void RendererSceneCull::InstanceGeometrySetLodBias(Core::Rid instanceRid, float lodBias) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->lodBias = lodBias;

    if (IsGeometry(instance->baseType) && instance->baseData) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
        geom->geometryInstance->SetLodBias(lodBias);
    }
}

void RendererSceneCull::InstanceGeometrySetShaderParameter(Core::Rid instanceRid, const std::string &parameter,
                                                           const ShaderValue &value) {
    Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    instance->instanceUniforms.Set(*m_Context.materialStorage, instance->self, parameter, value);
}

ShaderValue RendererSceneCull::InstanceGeometryGetShaderParameter(Core::Rid instanceRid,
                                                                  const std::string &parameter) const {
    const Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL_V(instance, ShaderValue());

    return instance->instanceUniforms.Get(parameter);
}

ShaderValue RendererSceneCull::InstanceGeometryGetShaderParameterDefaultValue(Core::Rid instanceRid,
                                                                              const std::string &parameter) const {
    const Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL_V(instance, ShaderValue());

    return instance->instanceUniforms.GetDefault(parameter);
}

// mesh_generate_pipelines and get_pipeline_compilations only forward to the scene renderer (D136).

void RendererSceneCull::InstanceGeometryGetShaderParameterList(Core::Rid instanceRid,
                                                               std::vector<PropertyInfo> *parameters) const {
    RUNIC_ERR_FAIL_NULL(parameters);
    const Instance *instance = m_InstanceOwner.GetOrNull(instanceRid);
    RUNIC_ERR_FAIL_NULL(instance);

    UpdateDirtyInstances();

    instance->instanceUniforms.GetPropertyList(*parameters);
}

// Godot's header defines PairInstances inline.

bool RendererSceneCull::PairInstances::operator()(void *data) {
    Instance *other = static_cast<Instance *>(data);

    if (instance != other) {
        // Runic (D160): the other instance's box, moved into the space of this one's.
        Math::AABB otherAabb = other->transformedAabb;
        if (other->aabbCell != instance->aabbCell) {
            otherAabb.position += CellToCell(other->aabbCell, instance->aabbCell);
        }
        if (instance->transformedAabb.Intersects(otherAabb) && (pairMask & (kTypeBit << other->baseType))) {
            // test is more coarse in indexer
            other->pairCheck = pairPass;
            InstancePair *pair = pairAllocator->Allocate();
            pair->a = instance;
            pair->b = other;
            pairsFound.Add(&pair->listA);
        }
    }
    return false;
}

void RendererSceneCull::PairInstances::Pair() {
    // Runic (D160): Godot's tree is the trees of the cells the instance's box may meet, the box moved into each cell's
    // space.
    const Math::AABB &box = instance->transformedAabb;
    const auto queryCells = [this, &box](Scenario::IndexerType indexer) {
        ForEachCellNear(*instance->scenario, indexer, instance->aabbCell, box,
                        [this, &box, indexer](Cell &cell, const Math::Vec3 &shift) {
                            cell.indexers[indexer].AabbQuery(Math::AABB{box.position + shift, box.size}, *this);
                        });
    };
    if (bvh != Scenario::INDEXER_MAX) {
        queryCells(bvh);
    }
    if (bvh2 != Scenario::INDEXER_MAX) {
        queryCells(bvh2);
    }
    while (instance->pairs.First()) {
        InstancePair *pair = instance->pairs.First()->Self();
        Instance *otherInstance = instance == pair->a ? pair->b : pair->a;
        if (otherInstance->pairCheck != pairPass) {
            // unpaired
            sceneCull->InstanceUnpairWith(instance, otherInstance);
        } else {
            // kept
            otherInstance->pairCheck = kKeptPairCheck; // if kept, then put pair check to zero, so we can distinguish
                                                       // with the newly added ones
        }

        pairAllocator->Free(pair);
    }
    while (pairsFound.First()) {
        InstancePair *pair = pairsFound.First()->Self();
        pairsFound.Remove(pairsFound.First());

        if (pair->b->pairCheck == pairPass) {
            // paired
            sceneCull->InstancePairWith(instance, pair->b);
        }
        pair->a->pairs.Add(&pair->listA);
        pair->b->pairs.Add(&pair->listB);
    }
}

void RendererSceneCull::UpdateInstance(Instance *instance) const {
    instance->version++;

    // When not using interpolation the transform is used straight.
    const Math::Mat4 *instanceXform = &instance->transform;

    // Can possibly use the most up to date current transform here when using physics interpolation ...
    // uncomment the next line for this..
    // if (_interpolation_data.interpolation_enabled && p_instance->interpolated) {
    //    instance_xform = &p_instance->transform_curr;
    //}
    // However it does seem that using the interpolated transform (transform) works for keeping AABBs
    // up to date to avoid culling errors.

    if (instance->baseType == RSE::INSTANCE_LIGHT) {
        InstanceLightData *light = static_cast<InstanceLightData *>(instance->baseData.get());

        // The light instance's transform and box (RSG::light_storage->light_instance_set_transform and
        // light_instance_set_aabb): the lights' (checkpoint 3).
        light->MakeShadowDirty();

        // The light's bake mode, which moves a light that is not directional in or out of the scenario's dynamic
        // lights, its most SDFGI cascade and its cull mask (light_get_bake_mode, light_get_type,
        // light_get_max_sdfgi_cascade and light_get_cull_mask): the lights' (checkpoint 3).
    } else if (instance->baseType == RSE::INSTANCE_REFLECTION_PROBE) {
        // RSG::light_storage->reflection_probe_instance_set_transform: the reflection probes' (checkpoint 3).

        if (instance->scenario && instance->arrayIndex >= 0) {
            InstanceData &idata = instance->scenario->instanceData[instance->arrayIndex];
            idata.flags |= InstanceData::FLAG_REFLECTION_PROBE_DIRTY;
        }
    } else if (instance->baseType == RSE::INSTANCE_DECAL) {
        // The decal instance's transform and the decal's cull mask (RSG::texture_storage->decal_instance_set_transform
        // and decal_get_cull_mask): the decals' (checkpoint 6).
    } else if (instance->baseType == RSE::INSTANCE_LIGHTMAP) {
        // RSG::light_storage->lightmap_instance_set_transform: the lightmaps' (checkpoint 3).
    } else if (instance->baseType == RSE::INSTANCE_VOXEL_GI) {
        // scene_render->voxel_gi_instance_set_transform_to_data: the GI's (checkpoint 4, D131).
    } else if (instance->baseType == RSE::INSTANCE_PARTICLES) {
        // RSG::particles_storage->particles_set_emission_transform: the particles' (checkpoint 6).
    } else if (instance->baseType == RSE::INSTANCE_PARTICLES_COLLISION) {
        // The heightfield colliders' update list, which a heightfield collision joins
        // (RSG::particles_storage->particles_collision_is_heightfield), the collision instance's transform and the
        // collision's cull mask (particles_collision_instance_set_transform and particles_collision_get_cull_mask): the
        // particles' (checkpoint 6).
    } else if (instance->baseType == RSE::INSTANCE_FOG_VOLUME) {
        // scene_render->fog_volume_instance_set_transform: the fog's (checkpoint 4, D131).
    } else if (instance->baseType == RSE::INSTANCE_OCCLUDER) {
        if (instance->scenario) {
            OcclusionCulling().ScenarioSetInstance(instance->scenario->self, instance->self, instance->base,
                                                   OcclusionTransform(*instance), instance->visible);
        }
    } else if (instance->baseType == RSE::INSTANCE_NONE) {
        return;
    }

    if (!HasSurface(instance->aabb)) {
        return;
    }

    if (instance->baseType == RSE::INSTANCE_LIGHTMAP) {
        // if this moved, update the captured objects
        InstanceLightmapData *lightmapData = static_cast<InstanceLightmapData *>(instance->baseData.get());
        // erase dependencies, since no longer a lightmap

        for (Instance *E : lightmapData->geometries) {
            Instance *geom = E;
            InstanceQueueUpdate(geom, true, false);
        }
    }

    // Runic (D160): the previous box moves into the space of the instance's cell, where the new one is worked out.
    if (instance->aabbCell != instance->cell) {
        instance->prevTransformedAabb.position += CellToCell(instance->aabbCell, instance->cell);
        instance->aabbCell = instance->cell;
    }

    Math::AABB newAabb;
    newAabb = TransformedAabb(*instanceXform, instance->aabb);
    instance->transformedAabb = newAabb;

    if (IsGeometry(instance->baseType)) {
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        // make sure lights are updated if it casts shadow

        if (geom->canCastShadows) {
            for (const Instance *E : geom->lights) {
                InstanceLightData *light = static_cast<InstanceLightData *>(E->baseData.get());
                light->MakeShadowDirty();
            }
        }

        if (!instance->lightmap && geom->lightmapCaptures.size()) {
            // affected by lightmap captures, must update capture info!
            // (_update_instance_lightmap_captures: the lightmaps', checkpoint 3, which pair no capture until then)
        } else {
            if (!instance->lightmapSh.empty()) {
                instance->lightmapSh.clear();       // don't need SH
                instance->lightmapTargetSh.clear(); // don't need SH
                RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
                geom->geometryInstance->SetLightmapCapture(nullptr);
            }
        }

        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);

        geom->geometryInstance->SetTransform(*instanceXform, instance->aabb, instance->transformedAabb);
        if (instance->teleported) {
            geom->geometryInstance->ResetMotionVectors();
        }
    }

    // note: we had to remove is equal approx check here, it meant that det == 0.000004 won't work, which is the case
    // for some of our scenes.
    if (instance->scenario == nullptr || !instance->visible || BasisOf(*instanceXform).Determinant() == 0) {
        instance->prevTransformedAabb = instance->transformedAabb;
        return;
    }

    // quantize to improve moving object performance
    Math::AABB bvhAabb = instance->transformedAabb;

    if (instance->indexerId.IsValid() && bvhAabb != instance->prevTransformedAabb) {
        // assume motion, see if bounds need to be quantized
        Math::AABB motionAabb = bvhAabb.Merged(instance->prevTransformedAabb);
        float motionLongestAxis = LongestAxisSize(motionAabb);
        float longestAxis = LongestAxisSize(instance->transformedAabb);

        if (motionLongestAxis < longestAxis * kMotionQuantizeLimit) {
            // moved but not a lot, use motion aabb quantizing
            float quantizeSize = static_cast<float>(
                std::pow(kQuantizeBase, std::ceil(std::log(motionLongestAxis) / std::log(kQuantizeBase))) *
                kQuantizeFraction); // one fifth
            Quantize(bvhAabb, quantizeSize);
        }
    }

    // Runic (D160): Godot's scenario trees are the trees of the instance's cell.
    const Scenario::IndexerType indexer = IndexerOf(instance->baseType);
    Cell *cell = GetOrMakeCell(*instance->scenario, instance->cell);
    const bool far = IsFarReaching(bvhAabb);

    if (!instance->indexerId.IsValid()) {
        instance->indexerId = cell->indexers[indexer].Insert(bvhAabb, instance);
        instance->indexerCell = cell;
        instance->indexerFar = far;
        CountLeaf(*instance->scenario, *cell, indexer, far);

        instance->arrayIndex = static_cast<std::int32_t>(instance->scenario->instanceData.size());
        InstanceData idata;
        idata.instance = instance;
        idata.layerMask = instance->layerMask;
        idata.flags = instance->baseType; // changing it means de-indexing, so this never needs to be changed later
        idata.baseRid = instance->base;
        idata.parentArrayIndex = instance->visibilityParent ? instance->visibilityParent->arrayIndex : kNoIndex;
        idata.visibilityIndex = instance->visibilityIndex;
        idata.occlusionTimeout = kNoOcclusionTimeout;
        idata.cell = cell;

        for (Instance *E : instance->visibilityDependencies) {
            Instance *depInstance = E;
            if (depInstance->arrayIndex != kNoIndex) {
                depInstance->scenario->instanceData[depInstance->arrayIndex].parentArrayIndex = instance->arrayIndex;
            }
        }

        switch (instance->baseType) {
        case RSE::INSTANCE_MESH:
        case RSE::INSTANCE_MULTIMESH:
        case RSE::INSTANCE_PARTICLES: {
            InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
            idata.instanceGeometry = geom->geometryInstance;
        } break;
        case RSE::INSTANCE_LIGHT: {
            InstanceLightData *lightData = static_cast<InstanceLightData *>(instance->baseData.get());
            idata.instanceDataRid = lightData->instance.GetId();
            // Whether the light uses a projector and soft shadows (RSG::light_storage->light_has_projector, and
            // light_get_type for an area light or light_get_param of LIGHT_PARAM_SIZE above CMP_EPSILON): the lights'
            // (checkpoint 3).
        } break;
        case RSE::INSTANCE_REFLECTION_PROBE: {
            idata.instanceDataRid =
                static_cast<InstanceReflectionProbeData *>(instance->baseData.get())->instance.GetId();
        } break;
        case RSE::INSTANCE_DECAL: {
            idata.instanceDataRid = static_cast<InstanceDecalData *>(instance->baseData.get())->instance.GetId();
        } break;
        case RSE::INSTANCE_LIGHTMAP: {
            idata.instanceDataRid = static_cast<InstanceLightmapData *>(instance->baseData.get())->instance.GetId();
        } break;
        case RSE::INSTANCE_VOXEL_GI: {
            idata.instanceDataRid = static_cast<InstanceVoxelGIData *>(instance->baseData.get())->probeInstance.GetId();
        } break;
        case RSE::INSTANCE_FOG_VOLUME: {
            idata.instanceDataRid = static_cast<InstanceFogVolumeData *>(instance->baseData.get())->instance.GetId();
        } break;
        case RSE::INSTANCE_VISIBLITY_NOTIFIER: {
            idata.visibilityNotifier = static_cast<InstanceVisibilityNotifierData *>(instance->baseData.get());
        } break;
        default: {
        }
        }

        if (instance->baseType == RSE::INSTANCE_REFLECTION_PROBE) {
            // always dirty when added
            idata.flags |= InstanceData::FLAG_REFLECTION_PROBE_DIRTY;
        }
        if (instance->castShadows != RSE::SHADOW_CASTING_SETTING_OFF) {
            idata.flags |= InstanceData::FLAG_CAST_SHADOWS;
        }
        if (instance->castShadows == RSE::SHADOW_CASTING_SETTING_SHADOWS_ONLY) {
            idata.flags |= InstanceData::FLAG_CAST_SHADOWS_ONLY;
        }
        if (instance->redrawIfVisible) {
            idata.flags |= InstanceData::FLAG_REDRAW_IF_VISIBLE;
        }
        // dirty flags should not be set here, since no pairing has happened
        if (instance->bakedLight) {
            idata.flags |= InstanceData::FLAG_USES_BAKED_LIGHT;
        }
        if (instance->meshInstance.IsValid()) {
            idata.flags |= InstanceData::FLAG_USES_MESH_INSTANCE;
        }
        if (instance->ignoreOcclusionCulling) {
            idata.flags |= InstanceData::FLAG_IGNORE_OCCLUSION_CULLING;
        }
        if (instance->ignoreAllCulling) {
            idata.flags |= InstanceData::FLAG_IGNORE_ALL_CULLING;
        }

        instance->scenario->instanceData.push_back(idata);
        instance->scenario->instanceAabbs.push_back(InstanceBounds(instance->transformedAabb));
        UpdateInstanceVisibilityDependencies(instance);
    } else {
        // Runic (D160): a leaf whose instance changed cells moves to its new cell's tree. A leaf keeps its volume when
        // the new one is approximately equal (DynamicBVH's update), and with it its reach.
        if (cell == instance->indexerCell) {
            if (cell->indexers[indexer].Update(instance->indexerId, bvhAabb)) {
                if (far && !instance->indexerFar) {
                    CountFarLeaf(*instance->scenario, *cell, indexer);
                } else if (!far && instance->indexerFar) {
                    UncountFarLeaf(*instance->scenario, *cell, indexer);
                }
                instance->indexerFar = far;
            }
        } else {
            Cell *previous = instance->indexerCell;
            previous->indexers[indexer].Remove(instance->indexerId);
            UncountLeaf(*instance->scenario, *previous, indexer, instance->indexerFar);
            FreeCellIfEmpty(*instance->scenario, *previous);
            instance->indexerId = cell->indexers[indexer].Insert(bvhAabb, instance);
            instance->indexerCell = cell;
            instance->indexerFar = far;
            CountLeaf(*instance->scenario, *cell, indexer, far);
        }
        instance->scenario->instanceAabbs[instance->arrayIndex] = InstanceBounds(instance->transformedAabb);
        instance->scenario->instanceData[instance->arrayIndex].cell = cell;
    }

    if (instance->visibilityIndex != kNoIndex) {
        InstanceVisibilityData &vd = instance->scenario->instanceVisibility[instance->visibilityIndex];
        vd.position = instance->transformedAabb.Center();
        vd.cell = cell; // Runic (D160)
    }

    // move instance and repair
    m_PairPass++;

    PairInstances pair;

    pair.sceneCull = this;
    pair.instance = instance;
    pair.pairAllocator = &m_PairAllocator;
    pair.pairPass = m_PairPass;
    pair.pairMask = kNoTypes;

    if (IsGeometry(instance->baseType)) {
        pair.pairMask |= kTypeBit << RSE::INSTANCE_LIGHT;
        pair.pairMask |= kTypeBit << RSE::INSTANCE_VOXEL_GI;
        pair.pairMask |= kTypeBit << RSE::INSTANCE_LIGHTMAP;
        if (instance->baseType == RSE::INSTANCE_PARTICLES) {
            pair.pairMask |= kTypeBit << RSE::INSTANCE_PARTICLES_COLLISION;
        }

        pair.pairMask |= m_GeometryInstancePairMask;

        pair.bvh2 = Scenario::INDEXER_VOLUMES;
    } else if (instance->baseType == RSE::INSTANCE_LIGHT) {
        pair.pairMask |= RSE::INSTANCE_GEOMETRY_MASK;
        pair.bvh = Scenario::INDEXER_GEOMETRY;

        // A light baked statically or dynamically (RSG::light_storage->light_get_bake_mode) pairs with the voxel GI
        // probes too, in the volumes' trees: the lights' (checkpoint 3).
    } else if (instance->baseType == RSE::INSTANCE_LIGHTMAP) {
        pair.pairMask = RSE::INSTANCE_GEOMETRY_MASK;
        pair.bvh = Scenario::INDEXER_GEOMETRY;
    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_REFLECTION_PROBE)) &&
               (instance->baseType == RSE::INSTANCE_REFLECTION_PROBE)) {
        pair.pairMask = RSE::INSTANCE_GEOMETRY_MASK;
        pair.bvh = Scenario::INDEXER_GEOMETRY;
    } else if ((m_GeometryInstancePairMask & (kTypeBit << RSE::INSTANCE_DECAL)) &&
               (instance->baseType == RSE::INSTANCE_DECAL)) {
        pair.pairMask = RSE::INSTANCE_GEOMETRY_MASK;
        pair.bvh = Scenario::INDEXER_GEOMETRY;
    } else if (instance->baseType == RSE::INSTANCE_PARTICLES_COLLISION) {
        pair.pairMask = (kTypeBit << RSE::INSTANCE_PARTICLES);
        pair.bvh = Scenario::INDEXER_GEOMETRY;
    } else if (instance->baseType == RSE::INSTANCE_VOXEL_GI) {
        // lights and geometries
        pair.pairMask = RSE::INSTANCE_GEOMETRY_MASK | (kTypeBit << RSE::INSTANCE_LIGHT);
        pair.bvh = Scenario::INDEXER_GEOMETRY;
        pair.bvh2 = Scenario::INDEXER_VOLUMES;
    }

    pair.Pair();

    instance->prevTransformedAabb = instance->transformedAabb;
}

void RendererSceneCull::UnpairInstance(Instance *instance) {
    if (!instance->indexerId.IsValid()) {
        return; // nothing to do
    }

    while (instance->pairs.First()) {
        InstancePair *pair = instance->pairs.First()->Self();
        Instance *otherInstance = instance == pair->a ? pair->b : pair->a;
        InstanceUnpairWith(instance, otherInstance);
        m_PairAllocator.Free(pair);
    }

    // Runic (D160): Godot's scenario tree is the tree of the instance's cell, freed once its last leaf has gone.
    const Scenario::IndexerType indexer = IndexerOf(instance->baseType);
    instance->indexerCell->indexers[indexer].Remove(instance->indexerId);
    UncountLeaf(*instance->scenario, *instance->indexerCell, indexer, instance->indexerFar);
    FreeCellIfEmpty(*instance->scenario, *instance->indexerCell);
    instance->indexerCell = nullptr;
    instance->indexerFar = false;

    instance->indexerId = DynamicBvh::Id();

    // replace this by last
    std::int32_t swapWithIndex = static_cast<std::int32_t>(instance->scenario->instanceData.size()) - 1;
    if (swapWithIndex != instance->arrayIndex) {
        Instance *swappedInstance = instance->scenario->instanceData[swapWithIndex].instance;
        swappedInstance->arrayIndex = instance->arrayIndex; // swap
        instance->scenario->instanceData[instance->arrayIndex] = instance->scenario->instanceData[swapWithIndex];
        instance->scenario->instanceAabbs[instance->arrayIndex] = instance->scenario->instanceAabbs[swapWithIndex];

        if (swappedInstance->visibilityIndex != kNoIndex) {
            swappedInstance->scenario->instanceVisibility[swappedInstance->visibilityIndex].arrayIndex =
                swappedInstance->arrayIndex;
        }

        for (Instance *E : swappedInstance->visibilityDependencies) {
            Instance *depInstance = E;
            if (depInstance != instance && depInstance->arrayIndex != kNoIndex) {
                depInstance->scenario->instanceData[depInstance->arrayIndex].parentArrayIndex =
                    swappedInstance->arrayIndex;
            }
        }
    }

    // pop last
    instance->scenario->instanceData.pop_back();
    instance->scenario->instanceAabbs.pop_back();

    // uninitialize
    instance->arrayIndex = kNoIndex;
    if (IsGeometry(instance->baseType)) {
        // Clear these now because the InstanceData containing the dirty flags is gone
        InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
        RUNIC_ERR_FAIL_NULL(geom->geometryInstance);

        geom->geometryInstance->ClearLightInstances();
        geom->geometryInstance->PairReflectionProbeInstances(nullptr, kNoPairedInstances);
        geom->geometryInstance->PairDecalInstances(nullptr, kNoPairedInstances);
        geom->geometryInstance->PairVoxelGiInstances(nullptr, kNoPairedInstances);
    }

    for (Instance *E : instance->visibilityDependencies) {
        Instance *depInstance = E;
        if (depInstance->arrayIndex != kNoIndex) {
            depInstance->scenario->instanceData[depInstance->arrayIndex].parentArrayIndex = kNoIndex;
            if (IsGeometry(depInstance->baseType)) {
                depInstance->scenario->instanceData[depInstance->arrayIndex].instanceGeometry->SetParentFadeAlpha(
                    kNoParentFade);
            }
        }
    }

    UpdateInstanceVisibilityDependencies(instance);
}

void RendererSceneCull::UpdateInstanceAabb(Instance *instance) const {
    Math::AABB newAabb;

    RUNIC_ERR_FAIL_COND(instance->baseType != RSE::INSTANCE_NONE && !instance->base.IsValid());

    switch (instance->baseType) {
    case RSE::INSTANCE_NONE: {
        // do nothing
    } break;
    case RSE::INSTANCE_MESH: {
        if (instance->customAabb) {
            newAabb = *instance->customAabb;
        } else {
            newAabb = m_Context.meshStorage->MeshGetAabb(instance->base, instance->skeleton);
        }

    } break;

    case RSE::INSTANCE_MULTIMESH: {
        if (instance->customAabb) {
            newAabb = *instance->customAabb;
        } else {
            newAabb = m_Context.meshStorage->MultimeshGetAabb(instance->base);
        }

    } break;
    case RSE::INSTANCE_PARTICLES: {
        if (instance->customAabb) {
            newAabb = *instance->customAabb;
        } else {
            // RSG::particles_storage->particles_get_aabb: the particles' (checkpoint 6).
        }

    } break;
    case RSE::INSTANCE_PARTICLES_COLLISION: {
        // RSG::particles_storage->particles_collision_get_aabb: the particles' (checkpoint 6).

    } break;
    case RSE::INSTANCE_FOG_VOLUME: {
        // RSG::fog->fog_volume_get_aabb: the fog's (checkpoint 4).
    } break;
    case RSE::INSTANCE_VISIBLITY_NOTIFIER: {
        newAabb = m_Context.utilities->VisibilityNotifierGetAabb(instance->base);
    } break;
    case RSE::INSTANCE_LIGHT: {
        // RSG::light_storage->light_get_aabb: the lights' (checkpoint 3).

    } break;
    case RSE::INSTANCE_REFLECTION_PROBE: {
        // RSG::light_storage->reflection_probe_get_aabb: the reflection probes' (checkpoint 3).

    } break;
    case RSE::INSTANCE_DECAL: {
        // RSG::texture_storage->decal_get_aabb: the decals' (checkpoint 6).

    } break;
    case RSE::INSTANCE_VOXEL_GI: {
        // RSG::gi->voxel_gi_get_bounds: the GI's (checkpoint 4).

    } break;
    case RSE::INSTANCE_LIGHTMAP: {
        // RSG::light_storage->lightmap_get_aabb: the lightmaps' (checkpoint 3).

    } break;
    default: {
    }
    }

    if (instance->extraMargin != kNoExtraMargin) {
        GrowBy(newAabb, instance->extraMargin);
    }

    instance->aabb = newAabb;
}

// _update_instance_lightmap_captures, which blends the SH a dynamic geometry takes from the lightmaps it is in
// (RSG::light_storage->lightmap_is_interior, lightmap_get_aabb and lightmap_tap_sh_light, with Basis::rotate_sh): the
// lightmaps' (checkpoint 3), where the lightmap's and the instance's transforms are each relative to its own cell.

// _light_instance_setup_directional_shadow, _light_instance_update_shadow, _render_get_environment,
// _render_get_compositor, render_camera, the visibility and scene culls, _render_scene, render_empty_scene,
// _render_reflection_probe_step and render_probes: the frame (step 5).

void RendererSceneCull::UpdateDirtyInstance(Instance *instance) const {
    if (instance->updateAabb) {
        UpdateInstanceAabb(instance);
    }

    if (instance->updateDependencies) {
        instance->dependencyTracker.UpdateBegin();

        if (instance->base.IsValid()) {
            m_Context.utilities->BaseUpdateDependency(instance->base, &instance->dependencyTracker);
        }

        if (instance->materialOverride.IsValid()) {
            m_Context.materialStorage->MaterialUpdateDependency(instance->materialOverride,
                                                                &instance->dependencyTracker);
        }

        if (instance->materialOverlay.IsValid()) {
            m_Context.materialStorage->MaterialUpdateDependency(instance->materialOverlay,
                                                                &instance->dependencyTracker);
        }

        if (instance->baseType == RSE::INSTANCE_MESH) {
            // remove materials no longer used and un-own them

            int newMatCount = m_Context.meshStorage->MeshGetSurfaceCount(instance->base);
            instance->materials.resize(static_cast<std::size_t>(newMatCount));

            InstanceUpdateMeshInstance(instance);
        }

        if (instance->baseType == RSE::INSTANCE_PARTICLES) {
            // update the process material dependency (RSG::particles_storage->particles_get_process_material): the
            // particles' (checkpoint 6).
        }

        if (IsGeometry(instance->baseType)) {
            InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());

            bool canCastShadows = true;
            bool isAnimated = false;

            instance->instanceUniforms.MaterialsStart();

            if (instance->castShadows == RSE::SHADOW_CASTING_SETTING_OFF) {
                canCastShadows = false;
            }

            if (instance->materialOverride.IsValid()) {
                if (!m_Context.materialStorage->MaterialCastsShadows(instance->materialOverride)) {
                    canCastShadows = false;
                }
                isAnimated = m_Context.materialStorage->MaterialIsAnimated(instance->materialOverride);
                instance->instanceUniforms.MaterialsAppend(*m_Context.materialStorage, instance->materialOverride);
            } else {
                if (instance->baseType == RSE::INSTANCE_MESH) {
                    Core::Rid mesh = instance->base;

                    if (mesh.IsValid()) {
                        bool castShadows = false;

                        for (std::size_t i = 0; i < instance->materials.size(); i++) {
                            Core::Rid mat =
                                instance->materials[i].IsValid()
                                    ? instance->materials[i]
                                    : m_Context.meshStorage->MeshSurfaceGetMaterial(mesh, static_cast<int>(i));

                            if (!mat.IsValid()) {
                                castShadows = true;
                            } else {
                                if (m_Context.materialStorage->MaterialCastsShadows(mat)) {
                                    castShadows = true;
                                }

                                if (m_Context.materialStorage->MaterialIsAnimated(mat)) {
                                    isAnimated = true;
                                }

                                instance->instanceUniforms.MaterialsAppend(*m_Context.materialStorage, mat);

                                m_Context.materialStorage->MaterialUpdateDependency(mat, &instance->dependencyTracker);
                            }
                        }

                        if (!castShadows) {
                            canCastShadows = false;
                        }
                    }

                } else if (instance->baseType == RSE::INSTANCE_MULTIMESH) {
                    Core::Rid mesh = m_Context.meshStorage->MultimeshGetMesh(instance->base);
                    if (mesh.IsValid()) {
                        bool castShadows = false;

                        int sc = m_Context.meshStorage->MeshGetSurfaceCount(mesh);
                        for (int i = 0; i < sc; i++) {
                            Core::Rid mat = m_Context.meshStorage->MeshSurfaceGetMaterial(mesh, i);

                            if (!mat.IsValid()) {
                                castShadows = true;

                            } else {
                                if (m_Context.materialStorage->MaterialCastsShadows(mat)) {
                                    castShadows = true;
                                }
                                if (m_Context.materialStorage->MaterialIsAnimated(mat)) {
                                    isAnimated = true;
                                }

                                instance->instanceUniforms.MaterialsAppend(*m_Context.materialStorage, mat);

                                m_Context.materialStorage->MaterialUpdateDependency(mat, &instance->dependencyTracker);
                            }
                        }

                        if (!castShadows) {
                            canCastShadows = false;
                        }

                        m_Context.utilities->BaseUpdateDependency(mesh, &instance->dependencyTracker);
                    }
                } else if (instance->baseType == RSE::INSTANCE_PARTICLES) {
                    // The draw passes' meshes and their materials (RSG::particles_storage->particles_get_draw_passes
                    // and particles_get_draw_pass_mesh), which decide whether the particles cast shadows and are
                    // animated: the particles' (checkpoint 6).
                }
            }

            if (instance->materialOverlay.IsValid()) {
                canCastShadows =
                    canCastShadows && m_Context.materialStorage->MaterialCastsShadows(instance->materialOverlay);
                isAnimated = isAnimated || m_Context.materialStorage->MaterialIsAnimated(instance->materialOverlay);
                instance->instanceUniforms.MaterialsAppend(*m_Context.materialStorage, instance->materialOverlay);
            }

            if (canCastShadows != geom->canCastShadows) {
                // ability to cast shadows change, let lights now
                for (const Instance *E : geom->lights) {
                    InstanceLightData *light = static_cast<InstanceLightData *>(E->baseData.get());
                    light->MakeShadowDirty();
                }

                geom->canCastShadows = canCastShadows;
            }

            geom->materialIsAnimated = isAnimated;

            if (instance->instanceUniforms.MaterialsFinish(*m_Context.materialStorage, instance->self)) {
                geom->geometryInstance->SetInstanceShaderUniformsOffset(instance->instanceUniforms.Location());
            }
        }

        if (instance->skeleton.IsValid()) {
            // RSG::mesh_storage->skeleton_update_dependency: the skeletons' (checkpoint 6, D90).
        }

        instance->dependencyTracker.UpdateEnd();

        if (IsGeometry(instance->baseType)) {
            InstanceGeometryData *geom = static_cast<InstanceGeometryData *>(instance->baseData.get());
            RUNIC_ERR_FAIL_NULL(geom->geometryInstance);
            geom->geometryInstance->SetSurfaceMaterials(instance->materials);
        }
    }

    m_InstanceUpdateList.Remove(&instance->updateItem);

    UpdateInstance(instance);

    instance->teleported = false;
    instance->updateAabb = false;
    instance->updateDependencies = false;
}

void RendererSceneCull::UpdateDirtyInstances() const {
    while (m_InstanceUpdateList.First()) {
        UpdateDirtyInstance(m_InstanceUpdateList.First()->Self());
    }

    // Update dirty resources after dirty instances as instance updates may affect resources.
    m_Context.utilities->UpdateDirtyResources();
}

void RendererSceneCull::Update() {
    // optimize bvhs

    std::uint32_t ridCount = m_ScenarioOwner.GetRidCount();
    std::vector<Core::Rid> rids(ridCount); // Godot's alloca
    m_ScenarioOwner.FillOwnedBuffer(rids.data());
    for (std::uint32_t i = 0; i < ridCount; i++) {
        Scenario *s = m_ScenarioOwner.GetOrNull(rids[i]);
        // Runic (D162): a scenario's two trees are its cells' pairs, which take Godot's passes in turn.
        OptimizeNextCell(*s, Scenario::INDEXER_GEOMETRY, m_IndexerUpdateIterations);
        OptimizeNextCell(*s, Scenario::INDEXER_VOLUMES, m_IndexerUpdateIterations);
    }
    m_SceneRender->Update();
    UpdateDirtyInstances();
    // render_particle_colliders: the particles' (checkpoint 6).
}

bool RendererSceneCull::Free(Core::Rid rid) {
    if (rid.IsNull()) {
        return true;
    }

    if (m_SceneRender->Free(rid)) {
        return true;
    }

    if (m_CameraOwner.Owns(rid)) {
        m_CameraOwner.Free(rid);

    } else if (m_ScenarioOwner.Owns(rid)) {
        Scenario *scenario = m_ScenarioOwner.GetOrNull(rid);

        while (scenario->instances.First()) {
            InstanceSetScenario(scenario->instances.First()->Self()->self, Core::Rid());
        }
        scenario->instanceAabbs.clear();
        scenario->instanceData.clear();
        scenario->instanceVisibility.Reset();

        // The reflection probes' shadow atlas and the reflection atlas (RSG::light_storage->shadow_atlas_free and
        // reflection_atlas_free): the light storage's (checkpoint 3).
        m_ScenarioOwner.Free(rid);
        OcclusionCulling().RemoveScenario(rid);

    } else if (OcclusionCulling().IsOccluder(rid)) {
        OcclusionCulling().FreeOccluder(rid);
    } else if (m_InstanceOwner.Owns(rid)) {
        // delete the instance

        UpdateDirtyInstances();

        Instance *instance = m_InstanceOwner.GetOrNull(rid);

        InstanceGeometrySetLightmap(rid, Core::Rid(), kNoLightmapUvScale, kNoLightmapSlice);
        InstanceSetScenario(rid, Core::Rid());
        InstanceSetBase(rid, Core::Rid());
        InstanceGeometrySetMaterialOverride(rid, Core::Rid());
        InstanceGeometrySetMaterialOverlay(rid, Core::Rid());
        InstanceAttachSkeleton(rid, Core::Rid());

        instance->instanceUniforms.Free(*m_Context.materialStorage, instance->self);
        UpdateDirtyInstances(); // in case something changed this

        m_InstanceOwner.Free(rid);
    } else {
        return false;
    }

    return true;
}

// bake_render_uv2 and bake_render_area_light_atlas only forward to the scene renderer (D136).

void RendererSceneCull::UpdateVisibilityNotifiers() {
    SelfList<InstanceVisibilityNotifierData> *E = m_VisibleNotifierList.First();
    while (E) {
        SelfList<InstanceVisibilityNotifierData> *N = E->Next();

        InstanceVisibilityNotifierData *visibilityNotifier = E->Self();
        if (visibilityNotifier->justVisible) {
            visibilityNotifier->justVisible = false;

            m_Context.utilities->VisibilityNotifierCall(visibilityNotifier->base, true, m_Settings.threaded);
        } else {
            if (visibilityNotifier->visibleInFrame != m_Context.compositor->GetFrameNumber()) {
                m_VisibleNotifierList.Remove(E);

                m_Context.utilities->VisibilityNotifierCall(visibilityNotifier->base, false, m_Settings.threaded);
            }
        }

        E = N;
    }
}

/*******************************/
/* Passthrough to Scene Render */
/*******************************/

// The environment, sky, camera attribute, compositor and render buffer calls only forward to the scene renderer (D136).

void RendererSceneCull::SetSceneRender(RendererSceneRender *sceneRender) {
    m_SceneRender = sceneRender;
    m_GeometryInstancePairMask = m_SceneRender->GeometryInstanceGetPairMask();
}

/* INTERPOLATION API */

void RendererSceneCull::UpdateInterpolationTick(bool process) {
    // MultiMesh: Update interpolation in storage.
    m_Context.meshStorage->UpdateInterpolationTick(process);
}

void RendererSceneCull::UpdateInterpolationFrame(bool process) {
    // MultiMesh: Update interpolation in storage.
    m_Context.meshStorage->UpdateInterpolationFrame(process);
}

void RendererSceneCull::SetPhysicsInterpolationEnabled(bool enabled) {
    m_InterpolationData.interpolationEnabled = enabled;
}

RendererSceneCull::RendererSceneCull(const Context &context) : RendererSceneCull(context, Settings()) {}

RendererSceneCull::RendererSceneCull(const Context &context, const Settings &settings)
    : m_Context(context), m_Settings(settings) {
    m_RenderPass = kFirstRenderPass;
    // Godot's singleton = this: none here (D89).

    // The cull results' page pools, the shadow and SDFGI render data's, and the cull results of each thread: the
    // frame's (step 5).

    m_IndexerUpdateIterations = m_Settings.indexerUpdateIterations;
    m_ThreadCullThreshold = m_Settings.threadedCullMinimumInstances;
    m_ThreadCullThreshold =
        std::max(m_ThreadCullThreshold,
                 ThreadCount(m_Context.workerPool)); // make sure there is at least one thread per CPU
    RendererSceneOcclusionCull::HZBuffer::s_OcclusionJitterEnabled = m_Settings.occlusionJitterProjection;

    m_DummyOcclusionCulling = std::make_unique<RendererSceneOcclusionCull>();

    // The light culler, its caster and light culling on with tighter_shadow_caster_culling: the light culler's (step
    // 4).
}

RendererSceneCull::~RendererSceneCull() {
    // The cull results' and render data's resets: the frame's (step 5). The dummy occlusion culling frees itself, and
    // the light culler is step 4's.
}

} // namespace Runic::Renderer::Detail
