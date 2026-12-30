/**************************************************************************/
/*  renderer_scene_cull.h                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_cull.h; rewritten in Runic types.
#pragma once

// Godot's RendererSceneCull (REN-6 checkpoint 2), the scene's side: cameras, scenarios and instances. An instance has a
// base (a mesh, a multimesh, a light, a probe, an occluder...), a transform and a scenario; whenever one of them
// changes it is queued, and the next update works out its box, files it in its scenario's trees (Godot's DynamicBVH:
// geometry in one, everything else in the other) and in the scenario's flat arrays the frame scans (its bounds and
// data, and its visibility range, sorted by the depth of its visibility parents), and pairs it with what its box meets
// (a geometry with the lights, GI probes and lightmaps around it). Step 3 ports this state; the frame that culls a
// camera's view against it (render_camera, _render_scene, _scene_cull, the shadows) is step 5, and the light culler is
// step 4.
//
// Runic's change (RunicDocs › Godot-derived code › Culling per cell, D160): a place is a render cell (64 m) and a
// position relative to the cell's corner, so Godot's transform calls take the cell with the transform (instances and
// cameras). A scenario keeps a pair of trees per cell, made when an instance first enters the cell and freed when the
// last one leaves, each in its cell's space; a tree's root bounds hold everything filed in the cell, even what reaches
// past it. An instance's boxes keep the cell they were worked out in. Godot's flat arrays stay one per scenario, each
// entry naming the cell its bounds are relative to, so that the frame moves each cell into the camera's space once.
// Pairing and Godot's cull queries take a shape in one cell's space and visit the cells whose trees can hold what meets
// it: the cells around it, as far as an object reaches past its own cell before it counts as far-reaching, and the
// cells holding a far-reaching object; a shape is moved into a visited cell's space by the cells' distance, worked out
// in double, and the cell's tree tests its root bounds first. Godot's incremental optimization of a scenario's two
// trees goes to one cell's pair a frame, the cells taking turns (D162). The occluders reach the occlusion culling in
// one float space, the cells' corners added in double (D161).
//
// In Runic types: Godot's singletons are gone (D89): an instance knows its scene cull (its dependency callbacks), and
// what Godot reaches through RSG is the Context; the project settings it reads are the Settings, at Godot's defaults.
// What calls a later checkpoint's module comes with it, named in place (D97): the light storage's lights, light
// instances, reflection probes, lightmaps and atlases (checkpoint 3), the GI's voxel probes and the fog volumes
// (checkpoint 4), the particles and their collisions, the decals, the mesh instances and the skeletons (checkpoint 6);
// until then the utilities report none of those bases, so their branches never run. The calls Godot's scene cull only
// forwards to the scene renderer (its PASS macros: the environment, sky, compositor, camera attribute and render buffer
// calls; the pipelines; the bakes) are the scene renderer's, which the Engine calls directly (D136). XR is excluded
// (Godot's XR_DISABLED, the parity table's XR row): is_xr_camera is not built. Godot's HashSet and HashMap are
// std::unordered_set and std::unordered_map, which do not iterate in insertion order: only the order in which a
// geometry's lights, probes and decals are paired differs (step 5 reads it). Its List is a std::list, its LocalVector,
// PagedArray and Vector std::vectors (as everywhere in the module), its SelfList and PagedAllocator Runic's own ports,
// its Transform3D and Projection Math::Mat4s, its Rect2 a Math::Rect, its ObjectID an ObjectId (0 is none). Contract:
// ARCHITECTURE.md.

#include "Math.hpp"
#include "PagedAllocator.hpp"
#include "Rect.hpp"
#include "RenderData/RenderCell.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "SpinLock.hpp"

#include "Color.hpp"
#include "RenderingServerEnums.hpp"
#include "Scene/BinSortedArray.hpp"
#include "Scene/DynamicBvh.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "ShaderValue.hpp"
#include "Storage/InstanceUniforms.hpp"
#include "Storage/RendererUtilities.hpp"
#include "Storage/SelfList.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Core {
class WorkerPool;
}

namespace Runic::Renderer::Detail {

class RendererCompositor;
class RendererMaterialStorage;
class RendererMeshStorage;
class RendererSceneOcclusionCull;
class RendererSceneRender;
struct PropertyInfo;

class RendererSceneCull {
  public:
    // Godot's ObjectID: the id of the object an instance stands for (instance_attach_object_instance_id), 0 for none.
    using ObjectId = std::uint64_t;
    static constexpr ObjectId kNullObjectId = 0;

    // What Godot's scene cull reaches through RSG and its singletons (the renderer context, D89). The utilities, the
    // storages and the compositor are required; without an occlusion culling the scene cull uses Godot's dummy one,
    // and without a pool its threaded work runs on the calling thread. The light storage (checkpoint 3), the GI and the
    // fog (checkpoint 4), the particles storage and the texture storage's decals (checkpoint 6) come with their
    // checkpoints.
    struct Context {
        RendererUtilities *utilities = nullptr;              // RSG::utilities
        RendererMeshStorage *meshStorage = nullptr;          // RSG::mesh_storage
        RendererMaterialStorage *materialStorage = nullptr;  // RSG::material_storage
        const RendererCompositor *compositor = nullptr;      // RSG::rasterizer: the frame number
        RendererSceneOcclusionCull *occlusionCull = nullptr; // RendererSceneOcclusionCull::get_singleton()
        Core::WorkerPool *workerPool = nullptr;              // WorkerThreadPool::get_singleton()
    };

    // The project settings Godot's scene cull reads, at Godot's defaults.
    struct Settings {
        // rendering/limits/spatial_indexer/update_iterations_per_frame.
        int indexerUpdateIterations = 10;
        // rendering/limits/spatial_indexer/threaded_cull_minimum_instances.
        std::uint32_t threadedCullMinimumInstances = 1000;
        // rendering/occlusion_culling/jitter_projection.
        bool occlusionJitterProjection = true;
        // rendering/lights_and_shadows/tighter_shadow_caster_culling: the light culler's (step 4).
        bool tighterShadowCasterCulling = true;
        // RSG::threaded: the rendering server runs on its own thread (rendering/driver/threads/thread_model is
        // Separate; Godot's default is Safe). The visibility notifiers' callbacks are then deferred.
        bool threaded = false;
    };

    RendererSceneRender *m_SceneRender = nullptr; // Godot's scene_render

    enum {
        SDFGI_MAX_CASCADES = 8,
        SDFGI_MAX_REGIONS_PER_CASCADE = 3,
        MAX_INSTANCE_PAIRS = 32,
        MAX_UPDATE_SHADOWS = 512
    };

    std::uint64_t m_RenderPass;

    /* EVENT QUEUING */

    void Tick();
    void PreDraw(bool willDraw);

    /* CAMERA API */

    struct Camera {
        enum Type {
            PERSPECTIVE,
            ORTHOGONAL,
            FRUSTUM,
            XR,
        };
        Type type;
        float fov;
        float znear, zfar;
        float size;
        Math::Vec2 offset;
        std::uint32_t visibleLayers;
        bool vaspect;
        Core::Rid env;
        Core::Rid attributes;
        Core::Rid compositor;

        ::Runic::RenderData::RenderCell cell; // Runic: the cell the transform is relative to (D160)
        Math::Mat4 transform{1.0f};           // Our main camera transform
        std::vector<Math::Mat4> offsets;      // camera offsets for each view
        std::vector<Math::Mat4> projections;  // projection matrix for each view

        Camera() {
            visibleLayers = 0xFFFFFFFF;
            fov = 75;
            type = PERSPECTIVE;
            znear = 0.05f;
            zfar = 4000;
            size = 1.0f;
            offset = Math::Vec2(0.0f);
            vaspect = false;
        }
    };

    mutable Core::RidOwner<Camera, true> m_CameraOwner;

    Core::Rid CameraAllocate();
    void CameraInitialize(Core::Rid rid);

    void CameraSetPerspective(Core::Rid camera, float fovyDegrees, float zNear, float zFar);
    void CameraSetOrthogonal(Core::Rid camera, float size, float zNear, float zFar);
    void CameraSetFrustum(Core::Rid camera, float size, Math::Vec2 offset, float zNear, float zFar);
    void CameraSetXrProjections(Core::Rid camera, const std::vector<Math::Mat4> &projections,
                                const std::vector<Math::Mat4> &offsets = std::vector<Math::Mat4>());
    // Runic (D160): the camera's place is a transform relative to the corner of cell.
    void CameraSetTransform(Core::Rid camera, ::Runic::RenderData::RenderCell cell, const Math::Mat4 &transform);
    void CameraSetCullMask(Core::Rid camera, std::uint32_t layers);
    void CameraSetEnvironment(Core::Rid camera, Core::Rid env);
    void CameraSetCameraAttributes(Core::Rid camera, Core::Rid attributes);
    void CameraSetCompositor(Core::Rid camera, Core::Rid compositor);
    void CameraSetUseVerticalAspect(Core::Rid camera, bool enable);
    bool IsCamera(Core::Rid camera) const;
    // is_xr_camera: XR is excluded (XR_DISABLED).

    /* OCCLUDER API */

    Core::Rid OccluderAllocate();
    void OccluderInitialize(Core::Rid occluder);
    void OccluderSetMesh(Core::Rid occluder, const std::vector<Math::Vec3> &vertices,
                         const std::vector<std::int32_t> &indices);

    /* VISIBILITY NOTIFIER API */

    // Godot's dummy_occlusion_culling: the occlusion culling's base, which does nothing, for a build without the
    // raycast one; it is the one used when the Context gives none.
    std::unique_ptr<RendererSceneOcclusionCull> m_DummyOcclusionCulling;

    /* SCENARIO API */

    struct Instance;
    struct Cell;

    struct PlaneSign {
        PlaneSign() {}
        PlaneSign(const Math::Plane &plane) {
            if (plane.normal.x > 0) {
                signs[0] = 0;
            } else {
                signs[0] = 3;
            }
            if (plane.normal.y > 0) {
                signs[1] = 1;
            } else {
                signs[1] = 4;
            }
            if (plane.normal.z > 0) {
                signs[2] = 2;
            } else {
                signs[2] = 5;
            }
        }

        std::uint32_t signs[3];
    };

    struct Frustum {
        std::vector<Math::Plane> planes;
        std::vector<PlaneSign> planeSigns;
        const Math::Plane *planesPtr = nullptr; // Runic: Godot leaves the three unset until a frustum is given
        const PlaneSign *planeSignsPtr = nullptr;
        std::uint32_t planeCount = 0;

        Frustum() {}
        Frustum(const Frustum &frustum) {
            planes = frustum.planes;
            planeSigns = frustum.planeSigns;

            planesPtr = planes.data();
            planeSignsPtr = planeSigns.data();
            planeCount = frustum.planeCount;
        }
        void operator=(const Frustum &frustum) {
            planes = frustum.planes;
            planeSigns = frustum.planeSigns;

            planesPtr = planes.data();
            planeSignsPtr = planeSigns.data();
            planeCount = frustum.planeCount;
        }
        Frustum(const std::vector<Math::Plane> &planesIn) {
            planes = planesIn;
            planesPtr = planes.data();
            planeCount = static_cast<std::uint32_t>(planes.size());
            for (std::size_t i = 0; i < planes.size(); i++) {
                PlaneSign ps(planesIn[i]);
                planeSigns.push_back(ps);
            }

            planeSignsPtr = planeSigns.data();
        }
    };

    struct InstanceBounds {
        // Efficiently store instance bounds.
        // Because bounds checking is performed first,
        // keep it separated from data.

        float bounds[6];
        InstanceBounds() {}

        InstanceBounds(const Math::AABB &aabb) {
            bounds[0] = aabb.position.x;
            bounds[1] = aabb.position.y;
            bounds[2] = aabb.position.z;
            bounds[3] = aabb.position.x + aabb.size.x;
            bounds[4] = aabb.position.y + aabb.size.y;
            bounds[5] = aabb.position.z + aabb.size.z;
        }
        bool InFrustum(const Frustum &frustum) const {
            // This is not a full SAT check and the possibility of false positives exist,
            // but the tradeoff vs performance is still very good.

            for (std::uint32_t i = 0; i < frustum.planeCount; i++) {
                Math::Vec3 min(bounds[frustum.planeSignsPtr[i].signs[0]], bounds[frustum.planeSignsPtr[i].signs[1]],
                               bounds[frustum.planeSignsPtr[i].signs[2]]);

                if (frustum.planesPtr[i].SignedDistance(min) >= 0.0f) {
                    return false;
                }
            }

            return true;
        }
        bool InAabb(const Math::AABB &aabb) const {
            Math::Vec3 end = aabb.position + aabb.size;

            if (bounds[0] >= end.x) {
                return false;
            }
            if (bounds[3] <= aabb.position.x) {
                return false;
            }
            if (bounds[1] >= end.y) {
                return false;
            }
            if (bounds[4] <= aabb.position.y) {
                return false;
            }
            if (bounds[2] >= end.z) {
                return false;
            }
            if (bounds[5] <= aabb.position.z) {
                return false;
            }

            return true;
        }
    };

    struct InstanceVisibilityNotifierData;

    struct InstanceData {
        // Store instance pointer as well as common instance processing information,
        // to make processing more cache friendly.
        enum Flags : std::uint32_t {
            FLAG_BASE_TYPE_MASK = 0xFF,
            FLAG_CAST_SHADOWS = (1 << 8),
            FLAG_CAST_SHADOWS_ONLY = (1 << 9),
            FLAG_REDRAW_IF_VISIBLE = (1 << 10),
            FLAG_GEOM_LIGHTING_DIRTY = (1 << 11),
            FLAG_GEOM_REFLECTION_DIRTY = (1 << 12),
            FLAG_GEOM_DECAL_DIRTY = (1 << 13),
            FLAG_GEOM_VOXEL_GI_DIRTY = (1 << 14),
            FLAG_LIGHTMAP_CAPTURE = (1 << 15),
            FLAG_USES_BAKED_LIGHT = (1 << 16),
            FLAG_USES_MESH_INSTANCE = (1 << 17),
            FLAG_REFLECTION_PROBE_DIRTY = (1 << 18),
            FLAG_IGNORE_OCCLUSION_CULLING = (1 << 19),
            FLAG_VISIBILITY_DEPENDENCY_NEEDS_CHECK = (3 << 20), // 2 bits, overlaps with the other vis. dependency flags
            FLAG_VISIBILITY_DEPENDENCY_HIDDEN_CLOSE_RANGE = (1 << 20),
            FLAG_VISIBILITY_DEPENDENCY_HIDDEN = (1 << 21),
            FLAG_VISIBILITY_DEPENDENCY_FADE_CHILDREN = (1 << 22),
            FLAG_GEOM_PROJECTOR_SOFTSHADOW_DIRTY = (1 << 23),
            FLAG_IGNORE_ALL_CULLING = (1 << 24),
        };

        std::uint32_t flags = 0;
        std::uint32_t layerMask = 0; // for fast layer-mask discard
        Core::Rid baseRid;
        union {
            std::uint64_t instanceDataRid;
            RenderGeometryInstance *instanceGeometry;
            InstanceVisibilityNotifierData *visibilityNotifier = nullptr;
        };
        Instance *instance = nullptr;
        std::int32_t parentArrayIndex = -1;
        std::int32_t visibilityIndex = -1;

        // Each time occlusion culling determines an instance is visible,
        // set this to occlusion_frame plus some delay.
        // Once the timeout is reached, allow the instance to be occlusion culled.
        // This creates a delay for occlusion culling, which prevents flickering
        // when jittering the raster occlusion projection.
        std::uint64_t occlusionTimeout = 0;

        Cell *cell = nullptr; // Runic: the cell the instance's bounds in the scenario's array are relative to (D160)
    };

    struct InstanceVisibilityData {
        std::uint64_t viewportState = 0;
        std::int32_t arrayIndex = -1;
        RSE::VisibilityRangeFadeMode fadeMode = RSE::VISIBILITY_RANGE_FADE_DISABLED;
        Math::Vec3 position{0.0f};
        Instance *instance = nullptr;
        float rangeBegin = 0.0f;
        float rangeEnd = 0.0f;
        float rangeBeginMargin = 0.0f;
        float rangeEndMargin = 0.0f;
        float childrenFadeAlpha = 1.0f;

        Cell *cell = nullptr; // Runic: the cell position is relative to (D160)
    };

    class VisibilityArray : public BinSortedArray<InstanceVisibilityData> {
        void UpdateIdx(InstanceVisibilityData &rElement, std::uint64_t idx) override {
            rElement.instance->visibilityIndex = static_cast<std::int32_t>(idx);
            if (rElement.instance->scenario && rElement.instance->arrayIndex != -1) {
                rElement.instance->scenario->instanceData[rElement.instance->arrayIndex].visibilityIndex =
                    static_cast<std::int32_t>(idx);
            }
        }
    };

    // Godot's page pools of the instance bounds, data and visibility data are not needed: the arrays are std::vectors.

    // Runic (D160): a render cell's hash, for a scenario's cells (Teschner's spatial hash).
    struct RenderCellHash {
        static constexpr std::size_t kPrimeX = 73856093;
        static constexpr std::size_t kPrimeY = 19349663;
        static constexpr std::size_t kPrimeZ = 83492791;
        std::size_t operator()(const ::Runic::RenderData::RenderCell &cell) const noexcept {
            return (static_cast<std::size_t>(static_cast<std::uint32_t>(cell.x)) * kPrimeX) ^
                   (static_cast<std::size_t>(static_cast<std::uint32_t>(cell.y)) * kPrimeY) ^
                   (static_cast<std::size_t>(static_cast<std::uint32_t>(cell.z)) * kPrimeZ);
        }
    };

    struct Scenario {
        enum IndexerType {
            INDEXER_GEOMETRY, // for geometry
            INDEXER_VOLUMES,  // for everything else
            INDEXER_MAX
        };

        // Godot's DynamicBVH indexers[INDEXER_MAX]: here a pair per cell, in the cells that hold an instance (D160).
        std::unordered_map<::Runic::RenderData::RenderCell, std::unique_ptr<Cell>, RenderCellHash> cells;
        // Runic (D160): for each tree, the cells whose tree has a leaf and those whose tree has a far-reaching leaf,
        // and the cell whose trees the incremental optimization reaches next (D162).
        std::vector<Cell *> cellsWithLeaves[INDEXER_MAX];
        std::vector<Cell *> farReachingCells[INDEXER_MAX];
        std::size_t optimizeCursor[INDEXER_MAX] = {};

        Core::Rid self;

        std::list<Instance *> directionalLights;
        Core::Rid environment;
        Core::Rid fallbackEnvironment;
        Core::Rid cameraAttributes;
        Core::Rid compositor;
        Core::Rid reflectionProbeShadowAtlas;
        Core::Rid reflectionAtlas;
        std::uint64_t usedViewportVisibilityBits;
        std::unordered_map<Core::Rid, std::uint64_t> viewportVisibilityMasks;

        SelfList<Instance>::List instances;

        std::vector<Core::Rid> dynamicLights;

        std::vector<InstanceBounds> instanceAabbs;
        std::vector<InstanceData> instanceData;
        VisibilityArray instanceVisibility;

        Scenario() { usedViewportVisibilityBits = 0; }
    };

    // Runic (D160): a cell of a scenario, with Godot's pair of trees in the cell's space.
    struct Cell {
        ::Runic::RenderData::RenderCell coords;
        DynamicBvh indexers[Scenario::INDEXER_MAX];
        std::uint32_t leafCount[Scenario::INDEXER_MAX] = {};    // the leaves of each tree
        std::uint32_t farLeafCount[Scenario::INDEXER_MAX] = {}; // those that reach farther than kNearCellReach
        std::uint32_t listIndex[Scenario::INDEXER_MAX] = {};    // its place in the scenario's cellsWithLeaves
        std::uint32_t farListIndex[Scenario::INDEXER_MAX] = {}; // and in its farReachingCells

        Cell() {
            for (int i = 0; i < Scenario::INDEXER_MAX; i++) {
                indexers[i].SetIndex(static_cast<std::uint32_t>(i));
            }
        }
    };

    int m_IndexerUpdateIterations = 0;

    mutable Core::RidOwner<Scenario, true> m_ScenarioOwner;

    // Godot's static _instance_pair and _instance_unpair, which reach the scene cull through its singleton.
    void InstancePairWith(Instance *a, Instance *b) const;
    void InstanceUnpairWith(Instance *a, Instance *b) const;

    void InstanceUpdateMeshInstance(Instance *instance) const;

    Core::Rid ScenarioAllocate();
    void ScenarioInitialize(Core::Rid rid);

    void ScenarioSetEnvironment(Core::Rid scenario, Core::Rid environment);
    void ScenarioSetCameraAttributes(Core::Rid scenario, Core::Rid attributes);
    void ScenarioSetFallbackEnvironment(Core::Rid scenario, Core::Rid environment);
    void ScenarioSetCompositor(Core::Rid scenario, Core::Rid compositor);
    void ScenarioSetReflectionAtlasSize(Core::Rid scenario, int reflectionSize, int reflectionCount);
    bool IsScenario(Core::Rid scenario) const;
    Core::Rid ScenarioGetEnvironment(Core::Rid scenario);
    void ScenarioAddViewportVisibilityMask(Core::Rid scenario, Core::Rid viewport);
    void ScenarioRemoveViewportVisibilityMask(Core::Rid scenario, Core::Rid viewport);

    /* INSTANCING API */

    struct InstancePair {
        Instance *a = nullptr;
        Instance *b = nullptr;
        SelfList<InstancePair> listA;
        SelfList<InstancePair> listB;
        InstancePair() : listA(this), listB(this) {}
    };

    mutable Core::PagedAllocator<InstancePair> m_PairAllocator;

    struct InstanceBaseData {
        virtual ~InstanceBaseData() {}
    };

    struct Instance {
        RendererSceneCull *sceneCull = nullptr; // Runic: Godot's singleton (D89)

        RSE::InstanceType baseType;
        Core::Rid base;

        Core::Rid skeleton;
        Core::Rid materialOverride;
        Core::Rid materialOverlay;

        Core::Rid meshInstance; // only used for meshes and when skeleton/blendshapes exist

        ::Runic::RenderData::RenderCell cell; // Runic: the cell the transform is relative to (D160)
        Math::Mat4 transform{1.0f};
        bool teleported = false;

        float lodBias;

        bool ignoreOcclusionCulling;
        bool ignoreAllCulling;

        std::vector<Core::Rid> materials;

        RSE::ShadowCastingSetting castShadows;

        std::uint32_t layerMask;
        // Fit in 32 bits.
        bool mirror : 1;
        bool receiveShadows : 1;
        bool visible : 1;
        bool bakedLight : 1; // This flag is only to know if it actually did use baked light.
        bool dynamicGi : 1;  // Same as above for dynamic objects.
        bool redrawIfVisible : 1;

        Instance *lightmap = nullptr;
        Math::Rect lightmapUvScale;
        int lightmapSliceIndex;
        std::uint32_t lightmapCullIndex;
        std::vector<Color> lightmapSh; // spherical harmonic

        Math::AABB aabb;
        Math::AABB transformedAabb;
        Math::AABB prevTransformedAabb;
        ::Runic::RenderData::RenderCell
            aabbCell; // Runic: the cell transformedAabb and prevTransformedAabb are in (D160)

        InstanceUniforms instanceUniforms;

        //

        Core::Rid self;
        // scenario stuff
        DynamicBvh::Id indexerId;
        Cell *indexerCell = nullptr; // Runic: the cell whose tree holds indexerId (D160)
        bool indexerFar = false;     // Runic: its leaf reaches farther than kNearCellReach (D160)
        std::int32_t arrayIndex = -1;
        std::int32_t visibilityIndex = -1;
        float visibilityRangeBegin = 0.0f;
        float visibilityRangeEnd = 0.0f;
        float visibilityRangeBeginMargin = 0.0f;
        float visibilityRangeEndMargin = 0.0f;
        RSE::VisibilityRangeFadeMode visibilityRangeFadeMode = RSE::VISIBILITY_RANGE_FADE_DISABLED;
        Instance *visibilityParent = nullptr;
        std::unordered_set<Instance *> visibilityDependencies;
        std::uint32_t visibilityDependenciesDepth = 0;
        float transparency = 0.0f;
        Scenario *scenario = nullptr;
        SelfList<Instance> scenarioItem;

        // aabb stuff
        bool updateAabb;
        bool updateDependencies;

        SelfList<Instance> updateItem;

        std::optional<Math::AABB> customAabb; // <Zylann> would using aabb directly with a bool be better?
        float extraMargin;
        ObjectId objectId = kNullObjectId;

        // sorting
        float sortingOffset = 0.0;
        bool useAabbCenter = true;

        std::vector<Color> lightmapTargetSh; // target is used for incrementally changing the SH over time, this
                                             // avoids pops in some corner cases and when going interior <-> exterior

        std::uint64_t lastFramePass;

        std::uint64_t version; // changes to this, and changes to base increase version

        std::unique_ptr<InstanceBaseData> baseData;

        SelfList<InstancePair>::List pairs;
        std::uint64_t pairCheck;

        DependencyTracker dependencyTracker;

        static void DependencyChanged(Dependency::DependencyChangedNotification notification,
                                      DependencyTracker *tracker);
        static void DependencyDeleted(const Core::Rid &dependency, DependencyTracker *tracker);

        Instance() : scenarioItem(this), updateItem(this) {
            baseType = RSE::INSTANCE_NONE;
            castShadows = RSE::SHADOW_CASTING_SETTING_ON;
            mirror = false; // Runic: Godot leaves it unset, and nothing reads it
            receiveShadows = true;
            visible = true;
            layerMask = 1;
            bakedLight = true;
            dynamicGi = false;
            redrawIfVisible = false;

            lightmapSliceIndex = 0;
            lightmap = nullptr;
            lightmapCullIndex = 0;
            lodBias = 1.0;
            ignoreOcclusionCulling = false;
            ignoreAllCulling = false;

            scenario = nullptr;

            updateAabb = false;
            updateDependencies = false;

            extraMargin = 0;

            visible = true;

            visibilityRangeBegin = 0;
            visibilityRangeEnd = 0;
            visibilityRangeBeginMargin = 0;
            visibilityRangeEndMargin = 0;

            lastFramePass = 0;
            version = 1;

            pairCheck = 0;
            arrayIndex = -1;

            dependencyTracker.userdata = this;
            dependencyTracker.changedCallback = DependencyChanged;
            dependencyTracker.deletedCallback = DependencyDeleted;
        }

        // Godot's destructor deletes its base data and custom box: here the members free themselves.
        Instance(const Instance &) = delete;
        Instance &operator=(const Instance &) = delete;
    };

    mutable SelfList<Instance>::List m_InstanceUpdateList;
    void InstanceQueueUpdate(Instance *instance, bool updateAabb, bool updateDependencies = false) const;

    struct InstanceGeometryData : public InstanceBaseData {
        RenderGeometryInstance *geometryInstance = nullptr;
        std::unordered_set<Instance *> lights;
        bool canCastShadows;
        bool materialIsAnimated;
        std::uint32_t projectorCount = 0;
        std::uint32_t softshadowCount = 0;

        std::unordered_set<Instance *> decals;
        std::unordered_set<Instance *> reflectionProbes;
        std::unordered_set<Instance *> voxelGiInstances;
        std::unordered_set<Instance *> lightmapCaptures;

        InstanceGeometryData() {
            canCastShadows = true;
            materialIsAnimated = true;
        }
    };

    struct InstanceReflectionProbeData : public InstanceBaseData {
        Instance *owner = nullptr;

        std::unordered_set<Instance *> geometries;

        Core::Rid instance;
        SelfList<InstanceReflectionProbeData> updateList;

        int renderStep;

        InstanceReflectionProbeData() : updateList(this) { renderStep = -1; }
    };

    struct InstanceDecalData : public InstanceBaseData {
        Instance *owner = nullptr;
        Core::Rid instance;
        std::uint32_t cullMask = 0xFFFFFFFF;

        std::unordered_set<Instance *> geometries;

        InstanceDecalData() {}
    };

    SelfList<InstanceReflectionProbeData>::List m_ReflectionProbeRenderList;

    struct InstanceParticlesCollisionData : public InstanceBaseData {
        Core::Rid instance;
        std::uint32_t cullMask = 0xFFFFFFFF;
    };

    struct InstanceFogVolumeData : public InstanceBaseData {
        Core::Rid instance;
        bool isGlobal;
    };

    struct InstanceVisibilityNotifierData : public InstanceBaseData {
        bool justVisible = false;
        std::uint64_t visibleInFrame = 0;
        Core::Rid base;
        SelfList<InstanceVisibilityNotifierData> listElement;
        InstanceVisibilityNotifierData() : listElement(this) {}
    };

    Core::SpinLock m_VisibleNotifierListLock;
    SelfList<InstanceVisibilityNotifierData>::List m_VisibleNotifierList;

    struct InstanceLightData : public InstanceBaseData {
        Core::Rid instance;
        std::uint64_t lastVersion;
        // Godot's D: the light's element in its scenario's directional lights, while it is a directional light.
        std::optional<std::list<Instance *>::iterator> directionalElement;

        bool usesProjector = false;
        bool usesSoftshadow = false;

        std::unordered_set<Instance *> geometries;

        Instance *bakedLight = nullptr;

        RSE::LightBakeMode bakeMode;
        std::uint32_t maxSdfgiCascade = 2;
        std::uint32_t cullMask = 0xFFFFFFFF;

      private:
        // Instead of a single dirty flag, we maintain a count
        // so that we can detect lights that are being made dirty
        // each frame, and switch on tighter caster culling.
        std::int32_t shadowDirtyCount;

        std::uint32_t lightUpdateFrameId;
        bool lightIntersectsMultipleCameras;
        std::uint32_t lightIntersectsMultipleCamerasTimeoutFrameId;

        // Godot's frames before a light that stopped meeting several cameras goes back to tighter caster culling.
        static constexpr std::uint32_t kMultipleCamerasTimeoutFrames = 60;

      public:
        bool IsShadowDirty() const { return shadowDirtyCount != 0; }
        void MakeShadowDirty() { shadowDirtyCount = lightIntersectsMultipleCameras ? 1 : 2; }
        void DetectLightIntersectsMultipleCameras(std::uint32_t frameId) {
            // We need to detect the case where shadow updates are occurring
            // more than once per frame. In this case, we need to turn off
            // tighter caster culling, so situation reverts to one full shadow update
            // per frame (light_intersects_multiple_cameras is set).
            if (frameId == lightUpdateFrameId) {
                lightIntersectsMultipleCameras = true;
                lightIntersectsMultipleCamerasTimeoutFrameId = frameId + kMultipleCamerasTimeoutFrames;
            } else {
                // When shadow_volume_intersects_multiple_cameras is set, we
                // want to detect the situation this is no longer the case, via a timeout.
                // The system can go back to tighter caster culling in this situation.
                // Having a long-ish timeout prevents rapid cycling.
                if (lightIntersectsMultipleCameras && (frameId >= lightIntersectsMultipleCamerasTimeoutFrameId)) {
                    lightIntersectsMultipleCameras = false;
                    lightIntersectsMultipleCamerasTimeoutFrameId = UINT32_MAX;
                }
            }
            lightUpdateFrameId = frameId;
        }

        void DecrementShadowDirty(); // with Godot's DEV_ASSERT, in every build (D27)

        // Shadow updates can either full (everything in the shadow volume)
        // or closely culled to the camera frustum.
        bool IsShadowUpdateFull() const { return shadowDirtyCount == 0; }

        InstanceLightData() {
            bakeMode = RSE::LIGHT_BAKE_DISABLED;
            lastVersion = 0;
            bakedLight = nullptr;

            shadowDirtyCount = 1;
            lightUpdateFrameId = UINT32_MAX;
            lightIntersectsMultipleCamerasTimeoutFrameId = UINT32_MAX;
            lightIntersectsMultipleCameras = false;
        }
    };

    struct InstanceVoxelGIData : public InstanceBaseData {
        Instance *owner = nullptr;

        std::unordered_set<Instance *> geometries;
        std::unordered_set<Instance *> dynamicGeometries;

        std::unordered_set<Instance *> lights;

        struct LightCache {
            RSE::LightType type;
            Math::Mat4 transform;
            Color color;
            float energy;
            float intensity;
            float bakeEnergy;
            float radius;
            float attenuation;
            float spotAngle;
            float spotAttenuation;
            bool hasShadow;
            RSE::LightDirectionalSkyMode skyMode;
            Math::Vec2 areaSize;
            bool areaNormalizeEnergy;
            Core::Rid areaTexture;
        };

        std::vector<LightCache> lightCache;
        std::vector<Core::Rid> lightInstances;

        Core::Rid probeInstance;

        bool invalid;
        std::uint32_t baseVersion;

        SelfList<InstanceVoxelGIData> updateElement;

        InstanceVoxelGIData() : updateElement(this) {
            invalid = true;
            baseVersion = 0;
        }
    };

    SelfList<InstanceVoxelGIData>::List m_VoxelGiUpdateList;

    struct InstanceLightmapData : public InstanceBaseData {
        Core::Rid instance;
        std::unordered_set<Instance *> geometries;
        std::unordered_set<Instance *> users;

        InstanceLightmapData() {}
    };

    mutable std::uint64_t m_PairPass = 1;

    struct PairInstances {
        const RendererSceneCull *sceneCull = nullptr; // Runic: Godot's singleton, which the pairing reaches (D89)
        Instance *instance = nullptr;
        Core::PagedAllocator<InstancePair> *pairAllocator = nullptr;
        SelfList<InstancePair>::List pairsFound;
        // Godot's DynamicBVH *bvh and *bvh2: here which tree of each cell, INDEXER_MAX for none (D160).
        Scenario::IndexerType bvh = Scenario::INDEXER_MAX;
        Scenario::IndexerType bvh2 = Scenario::INDEXER_MAX; // some may need to cull in two
        std::uint32_t pairMask;
        std::uint64_t pairPass;

        bool operator()(void *data);

        void Pair();
    };

    mutable std::unordered_set<Instance *> m_HeightfieldParticleCollidersUpdateList;

    // The cull page pools and results, the shadow and SDFGI render data and max_shadows_used are the frame's (step 5).

    std::uint32_t m_ThreadCullThreshold = 200;

    // Godot's instance_owner{ 65536, 4194304 }: its chunks' size in bytes and its most instances.
    static constexpr std::uint32_t kInstanceChunkBytes = 65536;
    static constexpr std::uint32_t kMaxInstances = 4194304;
    mutable Core::RidOwner<Instance, true> m_InstanceOwner{kInstanceChunkBytes, kMaxInstances};

    std::uint32_t m_GeometryInstancePairMask = 0; // used in traditional forward, unnecessary on clustered

    // camera_jitter_array is the frame's (step 5), light_culler the light culler's (step 4).

    Core::Rid InstanceAllocate();
    void InstanceInitialize(Core::Rid rid);

    void InstanceSetBase(Core::Rid instance, Core::Rid base);
    void InstanceSetScenario(Core::Rid instance, Core::Rid scenario);
    void InstanceSetLayerMask(Core::Rid instance, std::uint32_t mask);
    void InstanceSetPivotData(Core::Rid instance, float sortingOffset, bool useAabbCenter);
    // Runic (D160): the instance's place is a transform relative to the corner of cell.
    void InstanceSetTransform(Core::Rid instance, ::Runic::RenderData::RenderCell cell, const Math::Mat4 &transform);
    void InstanceAttachObjectInstanceId(Core::Rid instance, ObjectId id);
    void InstanceSetBlendShapeWeight(Core::Rid instance, int shape, float weight);
    void InstanceSetSurfaceOverrideMaterial(Core::Rid instance, int surface, Core::Rid material);
    void InstanceSetVisible(Core::Rid instance, bool visible);
    void InstanceGeometrySetTransparency(Core::Rid instance, float transparency);

    void InstanceTeleport(Core::Rid instance);

    void InstanceSetCustomAabb(Core::Rid instance, Math::AABB aabb);

    void InstanceAttachSkeleton(Core::Rid instance, Core::Rid skeleton);

    void InstanceSetExtraVisibilityMargin(Core::Rid instance, float margin);

    void InstanceSetVisibilityParent(Core::Rid instance, Core::Rid parentInstance);

    void InstanceSetIgnoreCulling(Core::Rid instance, bool enabled);

    bool UpdateInstanceVisibilityDepth(Instance *instance);
    void UpdateInstanceVisibilityDependencies(Instance *instance) const;

    // don't use these in a game!
    // Runic (D160): each shape is given in the space of cell.
    std::vector<ObjectId> InstancesCullAabb(::Runic::RenderData::RenderCell cell, const Math::AABB &aabb,
                                            Core::Rid scenario = Core::Rid()) const;
    std::vector<ObjectId> InstancesCullRay(::Runic::RenderData::RenderCell cell, const Math::Vec3 &from,
                                           const Math::Vec3 &to, Core::Rid scenario = Core::Rid()) const;
    std::vector<ObjectId> InstancesCullConvex(::Runic::RenderData::RenderCell cell,
                                              const std::vector<Math::Plane> &convex,
                                              Core::Rid scenario = Core::Rid()) const;

    void InstanceGeometrySetFlag(Core::Rid instance, RSE::InstanceFlags flags, bool enabled);
    void InstanceGeometrySetCastShadowsSetting(Core::Rid instance, RSE::ShadowCastingSetting shadowCastingSetting);
    void InstanceGeometrySetMaterialOverride(Core::Rid instance, Core::Rid material);
    void InstanceGeometrySetMaterialOverlay(Core::Rid instance, Core::Rid material);

    void InstanceGeometrySetVisibilityRange(Core::Rid instance, float min, float max, float minMargin, float maxMargin,
                                            RSE::VisibilityRangeFadeMode fadeMode);

    void InstanceGeometrySetLightmap(Core::Rid instance, Core::Rid lightmap, const Math::Rect &lightmapUvScale,
                                     int sliceIndex);
    void InstanceGeometrySetLodBias(Core::Rid instance, float lodBias);

    void InstanceGeometrySetShaderParameter(Core::Rid instance, const std::string &parameter, const ShaderValue &value);
    void InstanceGeometryGetShaderParameterList(Core::Rid instance, std::vector<PropertyInfo> *parameters) const;
    ShaderValue InstanceGeometryGetShaderParameter(Core::Rid instance, const std::string &parameter) const;
    ShaderValue InstanceGeometryGetShaderParameterDefaultValue(Core::Rid instance, const std::string &parameter) const;

    // mesh_generate_pipelines and get_pipeline_compilations only forward to the scene renderer (D136).

    void UpdateInstance(Instance *instance) const;
    void UpdateInstanceAabb(Instance *instance) const;
    void UpdateDirtyInstance(Instance *instance) const;
    // _update_instance_lightmap_captures: the lightmaps' (checkpoint 3).
    void UnpairInstance(Instance *instance);

    // _light_instance_setup_directional_shadow, _light_instance_update_shadow, _render_get_environment,
    // _render_get_compositor, the Cull, VisibilityCullData and CullData structs, the visibility and scene culls,
    // _scene_particles_set_view_axis, _render_reflection_probe_step, _render_scene, render_empty_scene and
    // render_camera: the frame's (step 5).

    void UpdateDirtyInstances() const;

    // render_particle_colliders: the particles' (checkpoint 6). render_probes: the frame's (step 5).

    // bake_render_uv2, bake_render_area_light_atlas and the PASS macros only forward to the scene renderer (D136).

    void Update();

    bool Free(Core::Rid rid);

    void SetSceneRender(RendererSceneRender *sceneRender);

    void UpdateVisibilityNotifiers();

    /* INTERPOLATION */

    void UpdateInterpolationTick(bool process = true);
    void UpdateInterpolationFrame(bool process = true);
    void SetPhysicsInterpolationEnabled(bool enabled);

    struct InterpolationData {
        bool interpolationEnabled = false;
    } m_InterpolationData;

    /* CELLS (Runic, D160) */

    // How far, in cells, an object's box may reach past its own cell and still be found from the cells around: a leaf
    // reaching farther is far-reaching, and its cell is visited by every query of its scenario.
    static constexpr double kNearCellReach = 1.0;
    // A cell's own extent, in cells, and the axes of a box.
    static constexpr double kOwnCellExtent = 1.0;
    static constexpr int kCellAxes = 3;
    // How far from a query's cell a range of cells is kept, in cells: past any two cells' distance (2^32).
    static constexpr double kMaxRelativeCells = 4294967296.0;
    // Moves a point of cell from's space into cell to's space: the corner of from less the corner of to, worked out in
    // double.
    static Math::Vec3 CellToCell(::Runic::RenderData::RenderCell from, ::Runic::RenderData::RenderCell to);
    // Whether a box in its cell's space reaches farther than kNearCellReach.
    static bool IsFarReaching(const Math::AABB &box);
    // Calls visit(cell, shift) once for each cell of the scenario whose given tree may hold a leaf meeting box, a box
    // in cell's space: shift moves a point of cell's space into the visited cell's.
    template <typename Visit>
    static void ForEachCellNear(Scenario &scenario, Scenario::IndexerType indexer, ::Runic::RenderData::RenderCell cell,
                                const Math::AABB &box, Visit &&visit);
    // Calls visit(cell, shift) once for each cell of the scenario whose given tree has a leaf.
    template <typename Visit>
    static void ForEachCellWithLeaves(Scenario &scenario, Scenario::IndexerType indexer,
                                      ::Runic::RenderData::RenderCell cell, Visit &&visit);

    RendererSceneCull(const Context &context, const Settings &settings);
    explicit RendererSceneCull(const Context &context);
    ~RendererSceneCull();
    RendererSceneCull(const RendererSceneCull &) = delete;
    RendererSceneCull &operator=(const RendererSceneCull &) = delete;

  private:
    Context m_Context;
    Settings m_Settings;

    bool m_UnimplementedBaseTypeShown = false; // Godot's ERR_PRINT_ONCE static in instance_set_base

    // RendererSceneOcclusionCull::get_singleton(): the Context's occlusion culling, or Godot's dummy one.
    RendererSceneOcclusionCull &OcclusionCulling() const;

    // Runic (D160): a scenario's cells and the counts of their trees' leaves. A cell is made when its first leaf comes,
    // and freed by FreeCellIfEmpty once its last leaf has gone.
    static Cell *GetOrMakeCell(Scenario &scenario, ::Runic::RenderData::RenderCell coords);
    static void CountLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer, bool far);
    static void UncountLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer, bool far);
    static void CountFarLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer);
    static void UncountFarLeaf(Scenario &scenario, Cell &cell, Scenario::IndexerType indexer);
    static void FreeCellIfEmpty(Scenario &scenario, Cell &cell);
    // Runic (D162): Godot's incremental optimization of a scenario's tree, given to the next cell's.
    static void OptimizeNextCell(Scenario &scenario, Scenario::IndexerType indexer, int passes);

    // Runic (D161): the occluder's transform in the occlusion culling's one float space.
    static Math::Mat4 OcclusionTransform(const Instance &instance);

    friend struct SceneCullTestAccess;
};

// Runic (D160): the cells' visits, defined here for the pairing, the cull queries and the tests.

template <typename Visit>
void RendererSceneCull::ForEachCellNear(Scenario &scenario, Scenario::IndexerType indexer,
                                        ::Runic::RenderData::RenderCell cell, const Math::AABB &box, Visit &&visit) {
    const std::vector<Cell *> &withLeaves = scenario.cellsWithLeaves[indexer];
    if (withLeaves.empty()) {
        return;
    }

    // A near leaf of the cell c cells away lies within c - kNearCellReach and c + 1 + kNearCellReach cells, so the
    // cells whose near leaves may meet the box run from the ceiling of its start less 1 + kNearCellReach to the floor
    // of its end plus kNearCellReach, in cells; and within the cells that can be.
    const std::int64_t origin[kCellAxes] = {cell.x, cell.y, cell.z};
    std::int64_t first[kCellAxes];
    std::int64_t last[kCellAxes];
    double rangeCells = kOwnCellExtent;
    for (int axis = 0; axis < kCellAxes; axis++) {
        const double start = static_cast<double>(box.position[axis]) / ::Runic::RenderData::kRenderCellSizeM;
        const double end =
            static_cast<double>(box.position[axis] + box.size[axis]) / ::Runic::RenderData::kRenderCellSizeM;
        if (std::isnan(start) || std::isnan(end)) {
            return; // a box that meets nothing
        }
        const double firstCell =
            std::clamp(std::ceil(start - kOwnCellExtent - kNearCellReach), -kMaxRelativeCells, kMaxRelativeCells);
        const double lastCell = std::clamp(std::floor(end + kNearCellReach), -kMaxRelativeCells, kMaxRelativeCells);
        first[axis] = std::max(static_cast<std::int64_t>(firstCell),
                               std::int64_t{std::numeric_limits<std::int32_t>::min()} - origin[axis]);
        last[axis] = std::min(static_cast<std::int64_t>(lastCell),
                              std::int64_t{std::numeric_limits<std::int32_t>::max()} - origin[axis]);
        rangeCells *= static_cast<double>(std::max(last[axis] - first[axis] + 1, std::int64_t{0}));
    }
    const auto inRange = [&](const ::Runic::RenderData::RenderCell &coords) {
        const std::int64_t relative[kCellAxes] = {std::int64_t{coords.x} - cell.x, std::int64_t{coords.y} - cell.y,
                                                  std::int64_t{coords.z} - cell.z};
        for (int axis = 0; axis < kCellAxes; axis++) {
            if (relative[axis] < first[axis] || relative[axis] > last[axis]) {
                return false;
            }
        }
        return true;
    };

    if (rangeCells > static_cast<double>(withLeaves.size())) {
        // Fewer cells have leaves than the range holds: walk them instead.
        for (Cell *candidate : withLeaves) {
            if (candidate->farLeafCount[indexer] > 0 || inRange(candidate->coords)) {
                visit(*candidate, CellToCell(cell, candidate->coords));
            }
        }
        return;
    }

    for (std::int64_t x = first[0]; x <= last[0]; x++) {
        for (std::int64_t y = first[1]; y <= last[1]; y++) {
            for (std::int64_t z = first[2]; z <= last[2]; z++) {
                const ::Runic::RenderData::RenderCell coords{static_cast<std::int32_t>(origin[0] + x),
                                                             static_cast<std::int32_t>(origin[1] + y),
                                                             static_cast<std::int32_t>(origin[2] + z)};
                const auto found = scenario.cells.find(coords);
                if (found != scenario.cells.end() && found->second->leafCount[indexer] > 0) {
                    visit(*found->second, CellToCell(cell, coords));
                }
            }
        }
    }
    for (Cell *farReaching : scenario.farReachingCells[indexer]) {
        if (!inRange(farReaching->coords)) {
            visit(*farReaching, CellToCell(cell, farReaching->coords));
        }
    }
}

template <typename Visit>
void RendererSceneCull::ForEachCellWithLeaves(Scenario &scenario, Scenario::IndexerType indexer,
                                              ::Runic::RenderData::RenderCell cell, Visit &&visit) {
    for (Cell *candidate : scenario.cellsWithLeaves[indexer]) {
        visit(*candidate, CellToCell(cell, candidate->coords));
    }
}

} // namespace Runic::Renderer::Detail
