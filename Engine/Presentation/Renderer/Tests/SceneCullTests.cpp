// The scene cull's state (Godot's renderer_scene_cull, REN-6 checkpoint 2 step 3). On the CPU, the cells (D160): the
// distance between two cells, the far-reaching boxes, the cells a query visits (every cell whose leaves can meet it,
// once, by lookup or by walking the cells) and the cells' lists, and the optimization's turns (D162). On the GPU with
// the validation layer: instances filed in their cell's tree and moved with it; Godot's cull queries (box, ray, convex)
// across cells; pairing across cells, with a light as checkpoint 3 will make it; visibility ranges and parents, and a
// refused cycle; a degenerate transform; the occluders' one float space (D161); the geometry flags; freeing a scenario,
// an instance and a mesh; the viewport masks; the cameras; and an instance refused as a lightmap (P106).

#include "GpuTestSupport.hpp"
#include "OcclusionCullTestAccess.hpp"
#include "RenderDevice.hpp"
#include "Rid.hpp"
#include "Scene/RaycastOcclusionCull.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/RendererCompositorRd.hpp"
#include "Scene/RendererSceneCull.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/Utilities.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

// The scene cull's private steps its tests reach.
struct SceneCullTestAccess {
    using Cull = RendererSceneCull;

    static Cull::Cell *GetOrMakeCell(Cull::Scenario &scenario, ::Runic::RenderData::RenderCell coords) {
        return Cull::GetOrMakeCell(scenario, coords);
    }
    static void CountLeaf(Cull::Scenario &scenario, Cull::Cell &cell, Cull::Scenario::IndexerType indexer, bool far) {
        Cull::CountLeaf(scenario, cell, indexer, far);
    }
    static void UncountLeaf(Cull::Scenario &scenario, Cull::Cell &cell, Cull::Scenario::IndexerType indexer, bool far) {
        Cull::UncountLeaf(scenario, cell, indexer, far);
    }
    static void FreeCellIfEmpty(Cull::Scenario &scenario, Cull::Cell &cell) { Cull::FreeCellIfEmpty(scenario, cell); }
    static void OptimizeNextCell(Cull::Scenario &scenario, Cull::Scenario::IndexerType indexer, int passes) {
        Cull::OptimizeNextCell(scenario, indexer, passes);
    }
    static bool UnimplementedBaseTypeShown(const Cull &cull) { return cull.m_UnimplementedBaseTypeShown; }

    // A light as checkpoint 3's light storage will make one (instance_set_base's light branch), on a base the utilities
    // do not report yet. Until the light storage gives light_get_aabb, its box is its extra visibility margin's.
    static void MakeLight(Cull &cull, Core::Rid instance, Core::Rid base) {
        Cull::Instance *light = cull.m_InstanceOwner.GetOrNull(instance);
        light->baseType = RSE::INSTANCE_LIGHT;
        light->base = base;
        light->baseData = std::make_unique<Cull::InstanceLightData>();
        cull.InstanceQueueUpdate(light, true, true);
    }
};

} // namespace Runic::Renderer::Detail

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

using Access = SceneCullTestAccess;
using Cull = RendererSceneCull;
using RenderCell = ::Runic::RenderData::RenderCell;
using ObjectId = Cull::ObjectId;

constexpr Cull::Scenario::IndexerType kGeometry = Cull::Scenario::INDEXER_GEOMETRY;
constexpr Cull::Scenario::IndexerType kVolumes = Cull::Scenario::INDEXER_VOLUMES;
constexpr double kCell = ::Runic::RenderData::kRenderCellSizeM;

// A unit box around an instance's origin, given as its custom box (the test meshes have no surface, so no box).
const Math::AABB kUnitBox{Math::Vec3(-0.5f), Math::Vec3(1.0f)};

Math::Mat4 At(float x, float y, float z) {
    Math::Mat4 transform(1.0f);
    transform[3] = Math::Vec4(x, y, z, 1.0f);
    return transform;
}

int Axis(const RenderCell &cell, int axis) { return axis == 0 ? cell.x : (axis == 1 ? cell.y : cell.z); }

std::tuple<int, int, int> Key(const RenderCell &cell) { return {cell.x, cell.y, cell.z}; }

std::vector<ObjectId> Sorted(std::vector<ObjectId> ids) {
    std::sort(ids.begin(), ids.end());
    return ids;
}

// The six planes of a box, facing out, as a camera's frustum planes do.
std::vector<Math::Plane> BoxPlanes(const Math::AABB &box) {
    const Math::Vec3 min = box.position;
    const Math::Vec3 max = box.position + box.size;
    return {Math::Plane{Math::Vec3(1.0f, 0.0f, 0.0f), max.x}, Math::Plane{Math::Vec3(-1.0f, 0.0f, 0.0f), -min.x},
            Math::Plane{Math::Vec3(0.0f, 1.0f, 0.0f), max.y}, Math::Plane{Math::Vec3(0.0f, -1.0f, 0.0f), -min.y},
            Math::Plane{Math::Vec3(0.0f, 0.0f, 1.0f), max.z}, Math::Plane{Math::Vec3(0.0f, 0.0f, -1.0f), -min.z}};
}

// The scene cull as the rendering server makes it, on the compositor's storages and scene renderer, with the raycast
// occlusion culling, and a scenario.
struct CullServer {
    explicit CullServer(RenderDevice &device)
        : cameraAttributes(device.GetRenderingDevice().GetSpec().renderingMethod) {
        auto created = RendererCompositorRd::Create(device, cameraAttributes);
        if (!created) {
            error = created.GetError().message;
            return;
        }
        compositor = std::move(created).Value();
        if (Core::Result<void> initialized = compositor->Initialize(); !initialized) {
            error = initialized.GetError().message;
            compositor.reset();
            return;
        }
        occlusionCull = std::make_unique<RaycastOcclusionCull>(RendererSceneOcclusionCull::Context{
            &compositor->GetTextureStorageRd(), &compositor->GetUtilitiesRd(),
            &device.GetRenderingDevice().GetEngineFramesDrawn(), device.GetRenderingDevice().GetWorkerPool()});
        Cull::Context context;
        context.utilities = &compositor->GetUtilitiesRd();
        context.meshStorage = &compositor->GetMeshStorageRd();
        context.materialStorage = &compositor->GetMaterialStorageRd();
        context.compositor = compositor.get();
        context.occlusionCull = occlusionCull.get();
        context.workerPool = device.GetRenderingDevice().GetWorkerPool();
        cull = std::make_unique<Cull>(context);
        cull->SetSceneRender(&compositor->GetSceneRd());
        scenario = MakeScenario();
    }

    ~CullServer() {
        if (cull && cull->IsScenario(scenario)) {
            EXPECT_TRUE(cull->Free(scenario));
        }
        cull.reset();
        occlusionCull.reset();
        if (compositor) {
            compositor->Finalize();
        }
    }

    CullServer(const CullServer &) = delete;
    CullServer &operator=(const CullServer &) = delete;

    Core::Rid MakeScenario() {
        const Core::Rid made = cull->ScenarioAllocate();
        cull->ScenarioInitialize(made);
        return made;
    }

    Core::Rid MakeMesh() {
        MeshStorage &meshes = compositor->GetMeshStorageRd();
        const Core::Rid mesh = meshes.MeshAllocate();
        meshes.MeshInitialize(mesh);
        return mesh;
    }

    Core::Rid MakeInstance(Core::Rid base, RenderCell cell, const Math::Mat4 &transform,
                           const Math::AABB &customAabb = kUnitBox) {
        return MakeInstanceIn(scenario, base, cell, transform, customAabb);
    }

    Core::Rid MakeInstanceIn(Core::Rid inScenario, Core::Rid base, RenderCell cell, const Math::Mat4 &transform,
                             const Math::AABB &customAabb = kUnitBox) {
        const Core::Rid instance = cull->InstanceAllocate();
        cull->InstanceInitialize(instance);
        cull->InstanceSetBase(instance, base);
        cull->InstanceSetScenario(instance, inScenario);
        cull->InstanceSetTransform(instance, cell, transform);
        cull->InstanceSetCustomAabb(instance, customAabb);
        return instance;
    }

    Cull::Scenario &GetScenario() { return *cull->m_ScenarioOwner.GetOrNull(scenario); }
    Cull::Instance &GetInstance(Core::Rid instance) { return *cull->m_InstanceOwner.GetOrNull(instance); }

    void Free(std::initializer_list<Core::Rid> rids) {
        for (const Core::Rid &rid : rids) {
            EXPECT_TRUE(cull->Free(rid));
        }
    }

    void FreeStorage(std::initializer_list<Core::Rid> rids) {
        for (const Core::Rid &rid : rids) {
            EXPECT_TRUE(compositor->GetUtilitiesRd().Free(rid));
        }
    }

    RendererCameraAttributes cameraAttributes;
    std::unique_ptr<RendererCompositorRd> compositor;
    std::unique_ptr<RaycastOcclusionCull> occlusionCull;
    std::unique_ptr<Cull> cull;
    Core::Rid scenario;
    std::string error;
};

} // namespace

// A point of one cell's space moves into another's by the cells' distance, worked out in double: exact for any two
// cells a float can tell apart, and without overflow at the ends of the cells' range.
TEST(SceneCullCells, APointMovesBetweenCellsByTheirDistance) {
    EXPECT_EQ(Cull::CellToCell(RenderCell{1, 2, 3}, RenderCell{0, 0, 0}), Math::Vec3(64.0f, 128.0f, 192.0f));
    EXPECT_EQ(Cull::CellToCell(RenderCell{0, 0, 0}, RenderCell{1, -1, 0}), Math::Vec3(-64.0f, 64.0f, 0.0f));
    EXPECT_EQ(Cull::CellToCell(RenderCell{5, 5, 5}, RenderCell{5, 5, 5}), Math::Vec3(0.0f));
    const RenderCell low{INT32_MIN, 0, 0};
    const RenderCell high{INT32_MAX, 0, 0};
    EXPECT_EQ(Cull::CellToCell(high, low).x, static_cast<float>(4294967295.0 * kCell));
    EXPECT_EQ(Cull::CellToCell(low, high).x, static_cast<float>(-4294967295.0 * kCell));
}

// A box is near while it stays within one cell (kNearCellReach) of its own on every axis, edges included.
TEST(SceneCullCells, ABoxReachingPastTheNextCellIsFarReaching) {
    EXPECT_DOUBLE_EQ(Cull::kNearCellReach, 1.0);
    EXPECT_FALSE(Cull::IsFarReaching(Math::AABB{Math::Vec3(10.0f), Math::Vec3(1.0f)}));
    EXPECT_FALSE(Cull::IsFarReaching(Math::AABB{Math::Vec3(-64.0f), Math::Vec3(192.0f)})); // [-64, 128] on each axis
    EXPECT_TRUE(Cull::IsFarReaching(Math::AABB{Math::Vec3(-64.5f, 0.0f, 0.0f), Math::Vec3(1.0f)}));
    EXPECT_TRUE(Cull::IsFarReaching(Math::AABB{Math::Vec3(0.0f), Math::Vec3(0.0f, 0.0f, 128.5f)}));
    EXPECT_TRUE(Cull::IsFarReaching(Math::AABB{Math::Vec3(0.0f, 127.0f, 0.0f), Math::Vec3(0.0f, 2.0f, 0.0f)}));
}

// The cells a query visits are exactly the cells whose tree has a leaf within the query's reach (the cells around the
// box, one cell further than the box on each side) and the cells with a far-reaching leaf; each once, whether they are
// looked up or the cells with leaves are walked (when the reach holds more cells than have leaves). Every cell with a
// leaf meeting the box is among them, and each is given its shift into the cell's space.
TEST(SceneCullCells, AQueryVisitsEveryCellWhoseLeavesCanMeetItOnce) {
    std::mt19937 random(20261230);
    std::uniform_int_distribution<int> cellOf(-4, 4);
    std::uniform_real_distribution<float> positionOf(-40.0f, 100.0f);
    std::uniform_real_distribution<float> sizeOf(0.5f, 40.0f);
    std::uniform_real_distribution<float> farSizeOf(100.0f, 600.0f);

    Cull::Scenario scenario;
    struct Leaf {
        RenderCell cell;
        Math::AABB box;
    };
    std::vector<Leaf> leaves;
    for (int i = 0; i < 300; i++) {
        const RenderCell cell{cellOf(random), cellOf(random), cellOf(random)};
        Math::AABB box{Math::Vec3(positionOf(random), positionOf(random), positionOf(random)),
                       Math::Vec3(sizeOf(random), sizeOf(random), sizeOf(random))};
        if (i % 25 == 0) {
            box.size.x = farSizeOf(random);
        }
        Cull::Cell *made = Access::GetOrMakeCell(scenario, cell);
        made->indexers[kGeometry].Insert(box, nullptr);
        Access::CountLeaf(scenario, *made, kGeometry, Cull::IsFarReaching(box));
        leaves.push_back({cell, box});
    }
    ASSERT_FALSE(scenario.farReachingCells[kGeometry].empty());

    std::uniform_real_distribution<float> queryPositionOf(-150.0f, 150.0f);
    std::uniform_real_distribution<float> querySizeOf(0.0f, 120.0f);
    std::uniform_real_distribution<float> wideQuerySizeOf(200.0f, 700.0f);
    int lookedUp = 0;
    int walked = 0;
    for (int q = 0; q < 400; q++) {
        const RenderCell queryCell{cellOf(random), cellOf(random), cellOf(random)};
        Math::AABB query{Math::Vec3(queryPositionOf(random), queryPositionOf(random), queryPositionOf(random)),
                         Math::Vec3(querySizeOf(random), querySizeOf(random), querySizeOf(random))};
        if (q % 4 == 0) {
            query.size = Math::Vec3(wideQuerySizeOf(random), wideQuerySizeOf(random), wideQuerySizeOf(random));
        }

        std::map<std::tuple<int, int, int>, int> visits;
        Cull::ForEachCellNear(scenario, kGeometry, queryCell, query, [&](Cull::Cell &cell, const Math::Vec3 &shift) {
            visits[Key(cell.coords)]++;
            EXPECT_EQ(shift, Cull::CellToCell(queryCell, cell.coords));
        });

        // The cells within reach, worked out independently, and the far-reaching ones.
        std::set<std::tuple<int, int, int>> expected;
        double reachCells = 1.0;
        for (int axis = 0; axis < 3; axis++) {
            const double first = std::ceil(query.position[axis] / kCell - 2.0);
            const double last = std::floor((query.position[axis] + query.size[axis]) / kCell + 1.0);
            reachCells *= last - first + 1.0;
        }
        (reachCells > static_cast<double>(scenario.cellsWithLeaves[kGeometry].size()) ? walked : lookedUp)++;
        for (const Cull::Cell *cell : scenario.cellsWithLeaves[kGeometry]) {
            bool inReach = true;
            for (int axis = 0; axis < 3; axis++) {
                const double relative = Axis(cell->coords, axis) - Axis(queryCell, axis);
                inReach = inReach && relative >= std::ceil(query.position[axis] / kCell - 2.0) &&
                          relative <= std::floor((query.position[axis] + query.size[axis]) / kCell + 1.0);
            }
            if (inReach || cell->farLeafCount[kGeometry] > 0) {
                expected.insert(Key(cell->coords));
            }
        }
        std::set<std::tuple<int, int, int>> visited;
        for (const auto &[coords, count] : visits) {
            EXPECT_EQ(count, 1);
            visited.insert(coords);
        }
        EXPECT_EQ(visited, expected) << "query " << q;

        // Every leaf meeting the box (edges included), its box moved into the query cell's space in double.
        for (const Leaf &leaf : leaves) {
            bool meets = true;
            for (int axis = 0; axis < 3; axis++) {
                const double offset = (Axis(leaf.cell, axis) - Axis(queryCell, axis)) * kCell;
                const double low = leaf.box.position[axis] + offset;
                const double high = static_cast<double>(leaf.box.position[axis] + leaf.box.size[axis]) + offset;
                meets = meets && low <= static_cast<double>(query.position[axis] + query.size[axis]) &&
                        high >= query.position[axis];
            }
            if (meets) {
                EXPECT_TRUE(visited.contains(Key(leaf.cell))) << "query " << q;
            }
        }
    }
    EXPECT_GT(lookedUp, 0);
    EXPECT_GT(walked, 0);

    // A box with no number in it meets nothing.
    int nanVisits = 0;
    Cull::ForEachCellNear(scenario, kGeometry, RenderCell{}, Math::AABB{Math::Vec3(NAN), Math::Vec3(1.0f)},
                          [&](Cull::Cell &, const Math::Vec3 &) { nanVisits++; });
    EXPECT_EQ(nanVisits, 0);
    // Every cell with leaves is visited by a walk, the others' trees never.
    int walkVisits = 0;
    Cull::ForEachCellWithLeaves(scenario, kGeometry, RenderCell{},
                                [&](Cull::Cell &, const Math::Vec3 &) { walkVisits++; });
    EXPECT_EQ(walkVisits, static_cast<int>(scenario.cellsWithLeaves[kGeometry].size()));
    int volumeVisits = 0;
    Cull::ForEachCellNear(scenario, kVolumes, RenderCell{}, Math::AABB{Math::Vec3(0.0f), Math::Vec3(10.0f)},
                          [&](Cull::Cell &, const Math::Vec3 &) { volumeVisits++; });
    EXPECT_EQ(volumeVisits, 0);
}

// A cell joins a tree's lists with its first leaf (and the far list with its first far-reaching one) and leaves them
// with its last, the last cell of a list taking its place; it is made once, and freed only when both trees are empty.
TEST(SceneCullCells, ACellLeavesItsListsWithItsLastLeafAndIsFreedEmpty) {
    Cull::Scenario scenario;
    Cull::Cell *a = Access::GetOrMakeCell(scenario, RenderCell{0, 0, 0});
    Cull::Cell *b = Access::GetOrMakeCell(scenario, RenderCell{1, 0, 0});
    EXPECT_EQ(Access::GetOrMakeCell(scenario, RenderCell{0, 0, 0}), a);
    EXPECT_EQ(a->indexers[kGeometry].GetIndex(), static_cast<std::uint32_t>(kGeometry));
    EXPECT_EQ(a->indexers[kVolumes].GetIndex(), static_cast<std::uint32_t>(kVolumes));

    Access::CountLeaf(scenario, *a, kGeometry, false);
    Access::CountLeaf(scenario, *a, kGeometry, false);
    Access::CountLeaf(scenario, *b, kGeometry, true);
    Access::CountLeaf(scenario, *a, kVolumes, true);
    EXPECT_EQ(scenario.cellsWithLeaves[kGeometry], (std::vector<Cull::Cell *>{a, b}));
    EXPECT_EQ(scenario.farReachingCells[kGeometry], (std::vector<Cull::Cell *>{b}));
    EXPECT_EQ(scenario.cellsWithLeaves[kVolumes], (std::vector<Cull::Cell *>{a}));
    EXPECT_EQ(scenario.farReachingCells[kVolumes], (std::vector<Cull::Cell *>{a}));
    EXPECT_EQ(a->leafCount[kGeometry], 2u);

    Access::UncountLeaf(scenario, *a, kGeometry, false);
    EXPECT_EQ(scenario.cellsWithLeaves[kGeometry].size(), 2u); // a leaf is left
    Access::UncountLeaf(scenario, *a, kGeometry, false);
    EXPECT_EQ(scenario.cellsWithLeaves[kGeometry], (std::vector<Cull::Cell *>{b}));
    EXPECT_EQ(b->listIndex[kGeometry], 0u);
    Access::FreeCellIfEmpty(scenario, *a); // its volumes' tree still has a leaf
    EXPECT_EQ(scenario.cells.size(), 2u);

    Access::UncountLeaf(scenario, *a, kVolumes, true);
    EXPECT_TRUE(scenario.cellsWithLeaves[kVolumes].empty());
    EXPECT_TRUE(scenario.farReachingCells[kVolumes].empty());
    Access::FreeCellIfEmpty(scenario, *a);
    EXPECT_EQ(scenario.cells.size(), 1u);
    EXPECT_FALSE(scenario.cells.contains(RenderCell{0, 0, 0}));
    Access::UncountLeaf(scenario, *b, kGeometry, true);
    EXPECT_TRUE(scenario.farReachingCells[kGeometry].empty());
    Access::FreeCellIfEmpty(scenario, *b);
    EXPECT_TRUE(scenario.cells.empty());
}

// Godot's passes go to one cell's tree a frame, the cells taking turns and starting over (D162); a tree without cells
// takes none.
TEST(SceneCullCells, TheOptimizationGoesToOneCellATimeInTurns) {
    Cull::Scenario scenario;
    for (int x = 0; x < 3; x++) {
        Cull::Cell *cell = Access::GetOrMakeCell(scenario, RenderCell{x, 0, 0});
        for (int i = 0; i < 8; i++) {
            cell->indexers[kGeometry].Insert(Math::AABB{Math::Vec3(static_cast<float>(i)), Math::Vec3(1.0f)}, nullptr);
        }
        Access::CountLeaf(scenario, *cell, kGeometry, false);
    }
    const int passes = 10;
    Access::OptimizeNextCell(scenario, kGeometry, passes);
    EXPECT_EQ(scenario.optimizeCursor[kGeometry], 1u);
    Access::OptimizeNextCell(scenario, kGeometry, passes);
    Access::OptimizeNextCell(scenario, kGeometry, passes);
    EXPECT_EQ(scenario.optimizeCursor[kGeometry], 3u);
    Access::OptimizeNextCell(scenario, kGeometry, passes); // starts over
    EXPECT_EQ(scenario.optimizeCursor[kGeometry], 1u);
    Access::OptimizeNextCell(scenario, kVolumes, passes);
    EXPECT_EQ(scenario.optimizeCursor[kVolumes], 0u);
    for (int x = 0; x < 3; x++) {
        EXPECT_EQ(scenario.cells.at(RenderCell{x, 0, 0})->indexers[kGeometry].GetLeafCount(), 8);
    }
}

// An instance's leaf is in its cell's tree, its bounds in the scenario's arrays in the cell's space with the cell
// named; moved into another cell, the leaf moves to that cell's tree and the emptied cell is freed; a box reaching more
// than a cell past its own puts the cell on the far list, and off it again once back; freed, nothing is left.
TEST(RendererSceneCull, AnInstanceIsFiledInItsCellsTreeAndMovesWithIt) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid instance = server.MakeInstance(mesh, RenderCell{1, 2, 3}, At(10.0f, 20.0f, 30.0f));
        cull.UpdateDirtyInstances();

        Cull::Instance &data = server.GetInstance(instance);
        EXPECT_EQ(data.baseType, RSE::INSTANCE_MESH);
        ASSERT_NE(data.indexerCell, nullptr);
        EXPECT_EQ(data.indexerCell->coords, (RenderCell{1, 2, 3}));
        EXPECT_EQ(data.aabbCell, (RenderCell{1, 2, 3}));
        EXPECT_FALSE(data.indexerFar);
        EXPECT_EQ(scenario.cells.size(), 1u);
        EXPECT_EQ(scenario.cellsWithLeaves[kGeometry].size(), 1u);
        EXPECT_TRUE(scenario.cellsWithLeaves[kVolumes].empty());
        EXPECT_EQ(data.indexerCell->indexers[kGeometry].GetLeafCount(), 1);
        ASSERT_EQ(scenario.instanceData.size(), 1u);
        EXPECT_EQ(scenario.instanceData[0].instance, &data);
        EXPECT_EQ(scenario.instanceData[0].cell, data.indexerCell);
        EXPECT_EQ(scenario.instanceData[0].flags & Cull::InstanceData::FLAG_BASE_TYPE_MASK,
                  static_cast<std::uint32_t>(RSE::INSTANCE_MESH));
        EXPECT_FLOAT_EQ(scenario.instanceAabbs[0].bounds[0], 9.5f);
        EXPECT_FLOAT_EQ(scenario.instanceAabbs[0].bounds[5], 30.5f);

        cull.InstanceSetTransform(instance, RenderCell{1, 2, 4}, At(10.0f, 20.0f, 30.0f));
        cull.UpdateDirtyInstances();
        EXPECT_EQ(data.indexerCell->coords, (RenderCell{1, 2, 4}));
        EXPECT_EQ(data.aabbCell, (RenderCell{1, 2, 4}));
        EXPECT_EQ(scenario.cells.size(), 1u);
        EXPECT_TRUE(scenario.cells.contains(RenderCell{1, 2, 4}));
        EXPECT_EQ(scenario.instanceData[0].cell, data.indexerCell);
        EXPECT_EQ(data.prevTransformedAabb, data.transformedAabb);

        cull.InstanceSetCustomAabb(instance, Math::AABB{Math::Vec3(-500.0f), Math::Vec3(1000.0f)});
        cull.UpdateDirtyInstances();
        EXPECT_TRUE(data.indexerFar);
        EXPECT_EQ(scenario.farReachingCells[kGeometry], (std::vector<Cull::Cell *>{data.indexerCell}));
        cull.InstanceSetCustomAabb(instance, kUnitBox);
        cull.UpdateDirtyInstances();
        EXPECT_FALSE(data.indexerFar);
        EXPECT_TRUE(scenario.farReachingCells[kGeometry].empty());

        // Hidden, it leaves the tree and the arrays; shown again, it comes back.
        cull.InstanceSetVisible(instance, false);
        EXPECT_FALSE(data.indexerId.IsValid());
        EXPECT_TRUE(scenario.cells.empty());
        EXPECT_TRUE(scenario.instanceData.empty());
        cull.InstanceSetVisible(instance, true);
        cull.UpdateDirtyInstances();
        EXPECT_EQ(scenario.instanceData.size(), 1u);

        server.Free({instance});
        EXPECT_TRUE(scenario.cells.empty());
        EXPECT_TRUE(scenario.instanceData.empty());
        EXPECT_TRUE(scenario.instanceAabbs.empty());
        EXPECT_FALSE(cull.Free(instance));
        server.FreeStorage({mesh});
    }
    ExpectValidationClean(*test.device);
}

// Godot's cull queries, given in one cell's space, find what they meet in the cells around and in the far-reaching
// ones: the same place asked from two cells gives the same answer; a ray and a convex shape too, the planes moved into
// each cell's space; a notifier in the volumes' tree and a multimesh in the geometry's (with a skeleton, P108).
TEST(RendererSceneCull, TheCullQueriesFindInstancesAcrossCells) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Utilities &utilities = server.compositor->GetUtilitiesRd();
        MeshStorage &meshes = server.compositor->GetMeshStorageRd();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid multimesh = meshes.MultimeshAllocate();
        meshes.MultimeshInitialize(multimesh);
        const Core::Rid notifier = utilities.VisibilityNotifierAllocate();
        utilities.VisibilityNotifierInitialize(notifier);
        utilities.VisibilityNotifierSetAabb(notifier, Math::AABB{Math::Vec3(-1.0f), Math::Vec3(2.0f)});

        // World x 59.5..60.5, 65.5..66.5 (the next cell), 6401.5..6402.5 (a hundred cells on), and a box 50 cells on
        // reaching 5 km either way at y 10..12; a notifier at world x 29..31 and a multimesh at x 40.
        const Core::Rid nearBox = server.MakeInstance(mesh, RenderCell{0, 0, 0}, At(60.0f, 2.0f, 2.0f));
        const Core::Rid nextBox = server.MakeInstance(mesh, RenderCell{1, 0, 0}, At(2.0f, 2.0f, 2.0f));
        const Core::Rid awayBox = server.MakeInstance(mesh, RenderCell{100, 0, 0}, At(2.0f, 2.0f, 2.0f));
        const Core::Rid wideBox =
            server.MakeInstance(mesh, RenderCell{50, 0, 0}, At(0.0f, 0.0f, 0.0f),
                                Math::AABB{Math::Vec3(-5000.0f, 10.0f, -1.0f), Math::Vec3(10000.0f, 2.0f, 2.0f)});
        const Core::Rid notifierInstance = server.MakeInstance(notifier, RenderCell{0, 0, 0}, At(30.0f, 2.0f, 2.0f));
        const Core::Rid multimeshInstance = server.MakeInstance(multimesh, RenderCell{0, 0, 0}, At(40.0f, 2.0f, 2.0f));
        cull.InstanceAttachObjectInstanceId(nearBox, 1);
        cull.InstanceAttachObjectInstanceId(nextBox, 2);
        cull.InstanceAttachObjectInstanceId(awayBox, 3);
        cull.InstanceAttachObjectInstanceId(wideBox, 4);
        cull.InstanceAttachObjectInstanceId(notifierInstance, 5);
        cull.InstanceAttachObjectInstanceId(multimeshInstance, 6);
        // Godot's, kept (P108): a skeleton on a multimesh's instance has the mesh storage asked about the multimesh as
        // a mesh (its error is printed), and makes no mesh instance.
        cull.InstanceAttachSkeleton(multimeshInstance, Core::Rid::FromUint64(0x5EE1E7011ull));
        EXPECT_FALSE(server.GetInstance(multimeshInstance).meshInstance.IsValid());

        const Core::Rid scenario = server.scenario;
        const Math::AABB aroundNext{Math::Vec3(65.0f, 1.0f, 1.0f), Math::Vec3(2.0f)};
        EXPECT_EQ(Sorted(cull.InstancesCullAabb(RenderCell{0, 0, 0}, aroundNext, scenario)),
                  (std::vector<ObjectId>{2}));
        EXPECT_TRUE(server.GetInstance(wideBox).indexerFar);
        EXPECT_EQ(server.GetInstance(notifierInstance).indexerCell->leafCount[kVolumes], 1u);
        EXPECT_EQ(server.GetScenario().instanceData[server.GetInstance(notifierInstance).arrayIndex].visibilityNotifier,
                  server.GetInstance(notifierInstance).baseData.get());

        const Math::AABB aroundNextFromItsCell{Math::Vec3(1.0f), Math::Vec3(2.0f)};
        EXPECT_EQ(Sorted(cull.InstancesCullAabb(RenderCell{1, 0, 0}, aroundNextFromItsCell, scenario)),
                  (std::vector<ObjectId>{2}));
        const Math::AABB acrossTheBorder{Math::Vec3(59.0f, 1.0f, 1.0f), Math::Vec3(8.0f, 2.0f, 2.0f)};
        EXPECT_EQ(Sorted(cull.InstancesCullAabb(RenderCell{0, 0, 0}, acrossTheBorder, scenario)),
                  (std::vector<ObjectId>{1, 2}));
        EXPECT_EQ(Sorted(cull.InstancesCullAabb(RenderCell{100, 0, 0}, aroundNextFromItsCell, scenario)),
                  (std::vector<ObjectId>{3}));
        const Math::AABB underTheWideBox{Math::Vec3(0.0f, 10.5f, -0.5f), Math::Vec3(1.0f)};
        EXPECT_EQ(Sorted(cull.InstancesCullAabb(RenderCell{100, 0, 0}, underTheWideBox, scenario)),
                  (std::vector<ObjectId>{4}));
        EXPECT_EQ(Sorted(cull.InstancesCullAabb(
                      RenderCell{0, 0, 0}, Math::AABB{Math::Vec3(25.0f, 1.0f, 1.0f), Math::Vec3(20.0f, 2.0f, 2.0f)},
                      scenario)),
                  (std::vector<ObjectId>{5, 6}));
        EXPECT_TRUE(cull.InstancesCullAabb(RenderCell{0, 40, 0}, aroundNext, scenario).empty());
        EXPECT_TRUE(cull.InstancesCullAabb(RenderCell{0, 0, 0}, aroundNext, Core::Rid()).empty()); // no scenario

        EXPECT_EQ(Sorted(cull.InstancesCullRay(RenderCell{0, 0, 0}, Math::Vec3(50.0f, 2.0f, 2.0f),
                                               Math::Vec3(70.0f, 2.0f, 2.0f), scenario)),
                  (std::vector<ObjectId>{1, 2}));
        EXPECT_EQ(Sorted(cull.InstancesCullRay(RenderCell{2, 0, 0}, Math::Vec3(-63.0f, 2.0f, 2.0f),
                                               Math::Vec3(-50.0f, 2.0f, 2.0f), scenario)),
                  (std::vector<ObjectId>{2}));
        EXPECT_EQ(Sorted(cull.InstancesCullRay(RenderCell{0, 0, 0}, Math::Vec3(50.0f, 11.0f, 0.0f),
                                               Math::Vec3(70.0f, 11.0f, 0.0f), scenario)),
                  (std::vector<ObjectId>{4}));

        EXPECT_EQ(Sorted(cull.InstancesCullConvex(RenderCell{0, 0, 0}, BoxPlanes(acrossTheBorder), scenario)),
                  (std::vector<ObjectId>{1, 2}));
        const Math::AABB acrossFromTheNextCell{Math::Vec3(-5.0f, 1.0f, 1.0f), Math::Vec3(8.0f, 2.0f, 2.0f)};
        EXPECT_EQ(Sorted(cull.InstancesCullConvex(RenderCell{1, 0, 0}, BoxPlanes(acrossFromTheNextCell), scenario)),
                  (std::vector<ObjectId>{1, 2}));

        server.Free({nearBox, nextBox, awayBox, wideBox, notifierInstance, multimeshInstance});
        EXPECT_TRUE(server.GetScenario().cells.empty());
        server.FreeStorage({mesh, multimesh, notifier});
    }
    ExpectValidationClean(*test.device);
}

// A light pairs with the geometry its box meets in the cells around (Godot's pairing: the light's and the geometry's
// sets, the geometry's lighting flagged dirty); moved away, it is unpaired; the geometry moved next to it pairs again,
// found from the geometry's side. The light is made as checkpoint 3's light storage will make it.
TEST(RendererSceneCull, PairingFindsLightsAcrossCells) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid geometry = server.MakeInstance(mesh, RenderCell{0, 0, 0}, At(62.0f, 2.0f, 2.0f));

        // A light at the next cell's corner, its box 3 m each way (world x 61..67).
        const Core::Rid light = cull.InstanceAllocate();
        cull.InstanceInitialize(light);
        cull.InstanceSetScenario(light, server.scenario);
        cull.InstanceSetTransform(light, RenderCell{1, 0, 0}, At(0.0f, 2.0f, 2.0f));
        cull.InstanceSetExtraVisibilityMargin(light, 3.0f);
        Access::MakeLight(cull, light, Core::Rid::FromUint64(0xFEED0000FEEDull));
        cull.UpdateDirtyInstances();

        Cull::Instance &geometryData = server.GetInstance(geometry);
        Cull::Instance &lightData = server.GetInstance(light);
        auto *geom = static_cast<Cull::InstanceGeometryData *>(geometryData.baseData.get());
        auto *lit = static_cast<Cull::InstanceLightData *>(lightData.baseData.get());
        EXPECT_EQ(lightData.indexerCell->coords, (RenderCell{1, 0, 0}));
        EXPECT_EQ(lightData.indexerCell->leafCount[kVolumes], 1u);
        EXPECT_TRUE(geom->lights.contains(&lightData));
        EXPECT_TRUE(lit->geometries.contains(&geometryData));
        EXPECT_NE(scenario.instanceData[geometryData.arrayIndex].flags & Cull::InstanceData::FLAG_GEOM_LIGHTING_DIRTY,
                  0u);

        cull.InstanceSetTransform(light, RenderCell{3, 0, 0}, At(0.0f, 2.0f, 2.0f));
        cull.UpdateDirtyInstances();
        EXPECT_FALSE(geom->lights.contains(&lightData));
        EXPECT_TRUE(lit->geometries.empty());

        cull.InstanceSetTransform(geometry, RenderCell{2, 0, 0}, At(63.0f, 2.0f, 2.0f));
        cull.UpdateDirtyInstances();
        EXPECT_TRUE(geom->lights.contains(&lightData));
        EXPECT_TRUE(lit->geometries.contains(&geometryData));

        // A cull mask that misses the geometry's layers keeps them apart.
        cull.InstanceSetLayerMask(geometry, 2);
        lit->cullMask = 1;
        cull.UpdateDirtyInstances();
        EXPECT_FALSE(geom->lights.contains(&lightData));

        server.Free({light, geometry});
        EXPECT_TRUE(scenario.cells.empty());
        server.FreeStorage({mesh});
    }
    ExpectValidationClean(*test.device);
}

// A geometry with a visibility range has an entry in the scenario's visibility array, its position in the space of the
// cell named with it; moved, the cell follows. A visibility parent deepens its parent; a parent that would close a
// cycle is refused, and the depths its walk raised stay (P107).
TEST(RendererSceneCull, VisibilityRangesAndParentsKeepTheirCells) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid parent = server.MakeInstance(mesh, RenderCell{4, 0, 0}, At(10.0f, 0.0f, 0.0f));
        const Core::Rid child = server.MakeInstance(mesh, RenderCell{4, 0, 0}, At(12.0f, 0.0f, 0.0f));
        cull.InstanceGeometrySetVisibilityRange(parent, 0.0f, 50.0f, 0.0f, 5.0f, RSE::VISIBILITY_RANGE_FADE_SELF);
        cull.UpdateDirtyInstances();

        Cull::Instance &parentData = server.GetInstance(parent);
        Cull::Instance &childData = server.GetInstance(child);
        ASSERT_NE(parentData.visibilityIndex, -1);
        EXPECT_EQ(childData.visibilityIndex, -1); // no range
        const Cull::InstanceVisibilityData &entry = scenario.instanceVisibility[parentData.visibilityIndex];
        EXPECT_EQ(entry.instance, &parentData);
        EXPECT_EQ(entry.cell, parentData.indexerCell);
        EXPECT_EQ(entry.position, Math::Vec3(10.0f, 0.0f, 0.0f));
        EXPECT_EQ(entry.rangeEnd, 50.0f);
        EXPECT_EQ(entry.arrayIndex, parentData.arrayIndex);
        EXPECT_EQ(scenario.instanceData[parentData.arrayIndex].visibilityIndex, parentData.visibilityIndex);

        cull.InstanceSetTransform(parent, RenderCell{5, 0, 0}, At(11.0f, 0.0f, 0.0f));
        cull.UpdateDirtyInstances();
        EXPECT_EQ(scenario.instanceVisibility[parentData.visibilityIndex].cell->coords, (RenderCell{5, 0, 0}));
        EXPECT_EQ(scenario.instanceVisibility[parentData.visibilityIndex].position, Math::Vec3(11.0f, 0.0f, 0.0f));

        cull.InstanceSetVisibilityParent(child, parent);
        EXPECT_EQ(childData.visibilityParent, &parentData);
        EXPECT_EQ(parentData.visibilityDependenciesDepth, 1u);
        EXPECT_EQ(childData.visibilityDependenciesDepth, 0u);
        EXPECT_EQ(scenario.instanceData[childData.arrayIndex].parentArrayIndex, parentData.arrayIndex);

        cull.InstanceSetVisibilityParent(parent, child); // would close a cycle
        EXPECT_EQ(parentData.visibilityParent, nullptr);
        EXPECT_FALSE(childData.visibilityDependencies.contains(&parentData));
        // Godot undoes the link without walking the depths again: those its walk raised stay (P107).
        EXPECT_EQ(childData.visibilityDependenciesDepth, 2u);
        EXPECT_EQ(parentData.visibilityDependenciesDepth, 3u);

        cull.InstanceSetVisibilityParent(child, Core::Rid());
        EXPECT_EQ(childData.visibilityParent, nullptr);
        EXPECT_EQ(parentData.visibilityDependenciesDepth, 0u);
        EXPECT_EQ(childData.visibilityDependenciesDepth, 2u); // the walk starts at the old parent
        EXPECT_EQ(scenario.instanceData[childData.arrayIndex].parentArrayIndex, -1);

        server.Free({child, parent});
        EXPECT_EQ(scenario.instanceVisibility.GetBinCount(), 0); // empty
        server.FreeStorage({mesh});
    }
    ExpectValidationClean(*test.device);
}

// Godot keeps an instance whose transform flattens it (a basis with no volume) where its leaf and arrays were, and
// works its box out anyway, here in its new cell; an entry made for it then is placed in its leaf's cell's space.
TEST(RendererSceneCull, ADegenerateTransformLeavesTheLeafWhereItWas) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid instance = server.MakeInstance(mesh, RenderCell{0, 0, 0}, At(5.0f, 5.0f, 5.0f));
        cull.UpdateDirtyInstances();

        Math::Mat4 flat = At(5.0f, 5.0f, 5.0f);
        flat[1] = Math::Vec4(0.0f);
        cull.InstanceSetTransform(instance, RenderCell{1, 0, 0}, flat);
        cull.UpdateDirtyInstances();
        Cull::Instance &data = server.GetInstance(instance);
        EXPECT_EQ(data.indexerCell->coords, (RenderCell{0, 0, 0}));
        EXPECT_EQ(data.aabbCell, (RenderCell{1, 0, 0}));
        EXPECT_FLOAT_EQ(scenario.instanceAabbs[data.arrayIndex].bounds[1], 4.5f); // the old bounds (now y 5..5)

        cull.InstanceGeometrySetVisibilityRange(instance, 0.0f, 100.0f, 0.0f, 0.0f,
                                                RSE::VISIBILITY_RANGE_FADE_DISABLED);
        ASSERT_NE(data.visibilityIndex, -1);
        const Cull::InstanceVisibilityData &entry = scenario.instanceVisibility[data.visibilityIndex];
        EXPECT_EQ(entry.cell, data.indexerCell);
        EXPECT_EQ(entry.position, Math::Vec3(69.0f, 5.0f, 5.0f));

        // A whole transform again: the leaf follows.
        cull.InstanceSetTransform(instance, RenderCell{1, 0, 0}, At(5.0f, 5.0f, 5.0f));
        cull.UpdateDirtyInstances();
        EXPECT_EQ(data.indexerCell->coords, (RenderCell{1, 0, 0}));
        EXPECT_EQ(scenario.instanceVisibility[data.visibilityIndex].cell, data.indexerCell);

        server.Free({instance});
        server.FreeStorage({mesh});
    }
    ExpectValidationClean(*test.device);
}

// An occluder instance reaches the occlusion culling with its cell's corner added to its transform, in double (D161);
// with no box, it is never filed in a tree.
TEST(RendererSceneCull, AnOccluderReachesTheOcclusionCullingInOneFloatSpace) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        const Core::Rid occluder = cull.OccluderAllocate();
        cull.OccluderInitialize(occluder);
        cull.OccluderSetMesh(occluder, {Math::Vec3(0.0f), Math::Vec3(1.0f, 0.0f, 0.0f), Math::Vec3(0.0f, 1.0f, 0.0f)},
                             {0, 1, 2});
        const Core::Rid instance = cull.InstanceAllocate();
        cull.InstanceInitialize(instance);
        cull.InstanceSetBase(instance, occluder);
        cull.InstanceSetScenario(instance, server.scenario);
        cull.InstanceSetTransform(instance, RenderCell{2, 0, -1}, At(1.0f, 2.0f, 3.0f));
        cull.UpdateDirtyInstances();

        EXPECT_EQ(server.GetInstance(instance).baseType, RSE::INSTANCE_OCCLUDER);
        EXPECT_FALSE(server.GetInstance(instance).indexerId.IsValid());
        EXPECT_EQ(OcclusionCullTestAccess::InstanceCount(*server.occlusionCull, server.scenario), 1u);
        const Math::Mat4 &placed =
            OcclusionCullTestAccess::InstanceTransform(*server.occlusionCull, server.scenario, instance);
        EXPECT_EQ(Math::Vec3(placed[3]), Math::Vec3(129.0f, 2.0f, -61.0f));

        server.Free({instance, occluder});
    }
    ExpectValidationClean(*test.device);
}

// The geometry flags and the cast shadows setting reach the instance's data in the scenario's arrays, and survive the
// unpairing a new layer mask makes.
TEST(RendererSceneCull, GeometryFlagsReachTheInstanceData) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid instance = server.MakeInstance(mesh, RenderCell{0, 0, 0}, At(1.0f, 1.0f, 1.0f));
        cull.UpdateDirtyInstances();
        Cull::Instance &data = server.GetInstance(instance);
        const auto flags = [&] { return scenario.instanceData[data.arrayIndex].flags; };
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_USES_BAKED_LIGHT, 0u); // Godot's defaults
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_CAST_SHADOWS, 0u);
        EXPECT_EQ(flags() & Cull::InstanceData::FLAG_CAST_SHADOWS_ONLY, 0u);

        cull.InstanceGeometrySetFlag(instance, RSE::INSTANCE_FLAG_USE_BAKED_LIGHT, false);
        cull.InstanceGeometrySetFlag(instance, RSE::INSTANCE_FLAG_DRAW_NEXT_FRAME_IF_VISIBLE, true);
        cull.InstanceGeometrySetFlag(instance, RSE::INSTANCE_FLAG_IGNORE_OCCLUSION_CULLING, true);
        cull.InstanceGeometrySetCastShadowsSetting(instance, RSE::SHADOW_CASTING_SETTING_SHADOWS_ONLY);
        cull.InstanceSetIgnoreCulling(instance, true);
        EXPECT_EQ(flags() & Cull::InstanceData::FLAG_USES_BAKED_LIGHT, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_REDRAW_IF_VISIBLE, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_IGNORE_OCCLUSION_CULLING, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_CAST_SHADOWS_ONLY, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_IGNORE_ALL_CULLING, 0u);

        cull.InstanceSetLayerMask(instance, 4);
        EXPECT_EQ(data.arrayIndex, -1); // unpaired, queued again
        cull.UpdateDirtyInstances();
        EXPECT_EQ(scenario.instanceData[data.arrayIndex].layerMask, 4u);
        EXPECT_EQ(flags() & Cull::InstanceData::FLAG_USES_BAKED_LIGHT, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_REDRAW_IF_VISIBLE, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_IGNORE_OCCLUSION_CULLING, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_CAST_SHADOWS_ONLY, 0u);
        EXPECT_NE(flags() & Cull::InstanceData::FLAG_IGNORE_ALL_CULLING, 0u);

        cull.InstanceGeometrySetCastShadowsSetting(instance, RSE::SHADOW_CASTING_SETTING_OFF);
        EXPECT_EQ(flags() & (Cull::InstanceData::FLAG_CAST_SHADOWS | Cull::InstanceData::FLAG_CAST_SHADOWS_ONLY), 0u);

        server.Free({instance});
        server.FreeStorage({mesh});
    }
    ExpectValidationClean(*test.device);
}

// A freed mesh takes itself from its instances (its dependency's deleted notification); a base the utilities do not
// know leaves the instance without one (Godot's error, once); an instance that is not a lightmap is refused as one
// (P106); a freed scenario takes its instances out, and leaves the occlusion culling.
TEST(RendererSceneCull, FreeingABaseOrAScenarioTakesItFromItsInstances) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid instance = server.MakeInstance(mesh, RenderCell{0, 0, 0}, At(1.0f, 1.0f, 1.0f));
        const Core::Rid other = server.MakeInstance(mesh, RenderCell{0, 0, 0}, At(3.0f, 1.0f, 1.0f));
        cull.UpdateDirtyInstances();

        cull.InstanceGeometrySetLightmap(instance, other, Math::Rect{}, 0);
        EXPECT_EQ(server.GetInstance(instance).lightmap, nullptr);

        server.FreeStorage({mesh});
        EXPECT_EQ(server.GetInstance(instance).baseType, RSE::INSTANCE_NONE);
        EXPECT_FALSE(server.GetInstance(instance).base.IsValid());
        EXPECT_EQ(server.GetInstance(other).baseType, RSE::INSTANCE_NONE);
        cull.UpdateDirtyInstances();
        EXPECT_TRUE(scenario.instanceData.empty());
        EXPECT_TRUE(scenario.cells.empty());

        EXPECT_FALSE(Access::UnimplementedBaseTypeShown(cull));
        cull.InstanceSetBase(instance, Core::Rid::FromUint64(0xBADBA5Eull));
        EXPECT_TRUE(Access::UnimplementedBaseTypeShown(cull));
        EXPECT_EQ(server.GetInstance(instance).baseType, RSE::INSTANCE_NONE);
        EXPECT_FALSE(server.GetInstance(instance).base.IsValid());

        const Core::Rid second = server.MakeScenario();
        EXPECT_TRUE(OcclusionCullTestAccess::HasScenario(*server.occlusionCull, second));
        const Core::Rid mesh2 = server.MakeMesh();
        const Core::Rid inSecond = server.MakeInstanceIn(second, mesh2, RenderCell{0, 0, 0}, At(0.0f, 0.0f, 1.0f));
        cull.UpdateDirtyInstances();
        EXPECT_EQ(cull.m_ScenarioOwner.GetOrNull(second)->cells.size(), 1u);
        server.Free({second});
        EXPECT_FALSE(cull.IsScenario(second));
        EXPECT_FALSE(OcclusionCullTestAccess::HasScenario(*server.occlusionCull, second));
        EXPECT_EQ(server.GetInstance(inSecond).scenario, nullptr);
        EXPECT_FALSE(server.GetInstance(inSecond).indexerId.IsValid());
        EXPECT_EQ(server.GetInstance(inSecond).arrayIndex, -1);

        server.Free({instance, other, inSecond});
        server.FreeStorage({mesh2});
    }
    ExpectValidationClean(*test.device);
}

// Each viewport using visibility ranges takes a bit of its scenario's mask; past 64, the last bit is shared (Godot's
// error); a viewport's bit is freed with it, and taken by the next; a viewport added twice is refused.
TEST(RendererSceneCull, ViewportMasksTakeOneBitEachUpTo64) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        std::vector<Core::Rid> viewports;
        for (std::uint64_t i = 0; i < 65; i++) {
            viewports.push_back(Core::Rid::FromUint64(1000 + i));
        }
        for (int i = 0; i < 64; i++) {
            cull.ScenarioAddViewportVisibilityMask(server.scenario, viewports[static_cast<std::size_t>(i)]);
        }
        EXPECT_EQ(scenario.usedViewportVisibilityBits, ~std::uint64_t{0});
        EXPECT_EQ(scenario.viewportVisibilityMasks.at(viewports[5]), std::uint64_t{1} << 5);
        cull.ScenarioAddViewportVisibilityMask(server.scenario, viewports[64]);
        EXPECT_EQ(scenario.viewportVisibilityMasks.at(viewports[64]), std::uint64_t{1} << 63);

        cull.ScenarioRemoveViewportVisibilityMask(server.scenario, viewports[5]);
        EXPECT_EQ(scenario.usedViewportVisibilityBits & (std::uint64_t{1} << 5), 0u);
        EXPECT_FALSE(scenario.viewportVisibilityMasks.contains(viewports[5]));
        cull.ScenarioAddViewportVisibilityMask(server.scenario, viewports[6]); // already there
        EXPECT_EQ(scenario.viewportVisibilityMasks.at(viewports[6]), std::uint64_t{1} << 6);
        const Core::Rid next = Core::Rid::FromUint64(2000);
        cull.ScenarioAddViewportVisibilityMask(server.scenario, next);
        EXPECT_EQ(scenario.viewportVisibilityMasks.at(next), std::uint64_t{1} << 5);
    }
    ExpectValidationClean(*test.device);
}

// A camera keeps the cell its transform is relative to, and an orthonormal transform; its projections follow Godot's
// setters (an XR camera's views, cleared by the others).
TEST(RendererSceneCull, ACameraKeepsItsCellAndAnOrthonormalTransform) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        const Core::Rid camera = cull.CameraAllocate();
        cull.CameraInitialize(camera);
        Math::Mat4 scaled(2.0f);
        scaled[3] = Math::Vec4(1.0f, 2.0f, 3.0f, 1.0f);
        cull.CameraSetTransform(camera, RenderCell{7, -3, 2}, scaled);
        const Cull::Camera &data = *cull.m_CameraOwner.GetOrNull(camera);
        EXPECT_EQ(data.cell, (RenderCell{7, -3, 2}));
        for (int column = 0; column < 3; column++) {
            EXPECT_FLOAT_EQ(Math::Length(Math::Vec3(data.transform[column])), 1.0f);
        }
        EXPECT_EQ(Math::Vec3(data.transform[3]), Math::Vec3(1.0f, 2.0f, 3.0f));

        cull.CameraSetXrProjections(camera, {Math::Mat4(1.0f), Math::Mat4(1.0f)});
        EXPECT_EQ(data.type, Cull::Camera::XR);
        EXPECT_EQ(data.offsets.size(), 2u);
        EXPECT_EQ(data.offsets[1], Math::Mat4(1.0f));
        cull.CameraSetPerspective(camera, 70.0f, 0.1f, 100.0f);
        EXPECT_EQ(data.type, Cull::Camera::PERSPECTIVE);
        EXPECT_TRUE(data.offsets.empty());
        EXPECT_TRUE(data.projections.empty());

        EXPECT_TRUE(cull.IsCamera(camera));
        server.Free({camera});
        EXPECT_FALSE(cull.IsCamera(camera));
    }
    ExpectValidationClean(*test.device);
}

// Update gives Godot's passes to one cell's trees a frame, the cells taking turns (D162), and updates the dirty
// instances.
TEST(RendererSceneCull, UpdateOptimizesTheCellsInTurns) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        CullServer server(*test.device);
        ASSERT_TRUE(server.cull) << server.error;
        Cull &cull = *server.cull;
        Cull::Scenario &scenario = server.GetScenario();
        const Core::Rid mesh = server.MakeMesh();
        const Core::Rid a = server.MakeInstance(mesh, RenderCell{0, 0, 0}, At(1.0f, 1.0f, 1.0f));
        const Core::Rid b = server.MakeInstance(mesh, RenderCell{5, 0, 0}, At(1.0f, 1.0f, 1.0f));
        const Core::Rid c = server.MakeInstance(mesh, RenderCell{9, 0, 0}, At(1.0f, 1.0f, 1.0f));
        cull.Update();
        EXPECT_EQ(scenario.cellsWithLeaves[kGeometry].size(), 3u);
        EXPECT_EQ(scenario.optimizeCursor[kGeometry], 0u); // optimized before the instances were filed
        cull.Update();
        cull.Update();
        cull.Update();
        EXPECT_EQ(scenario.optimizeCursor[kGeometry], 3u);
        cull.Update();
        EXPECT_EQ(scenario.optimizeCursor[kGeometry], 1u);
        EXPECT_EQ(scenario.optimizeCursor[kVolumes], 0u);

        server.Free({a, b, c});
        server.FreeStorage({mesh});
    }
    ExpectValidationClean(*test.device);
}
