#include "RenderData/ShapeInstances.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "AllocationCounter.hpp"
#include "RenderData/RenderFrameExchange.hpp"

namespace Math = Runic::Math;

using namespace Runic;
using namespace Runic::RenderData;
using Core::RenderInstanceId;
using Math::Vec3;
using Core::WorldPosition;

namespace {

constexpr Math::Quat kNoTurn{1.0f, 0.0f, 0.0f, 0.0f};
const Math::Vec3 kUnit{1.0f};

// A shape as a test describes it, in the world.
struct Placed {
    std::uint64_t id = 0;
    WorldPosition position;
    PackedColor color = kDebugInactive;
    Math::Vec3 size{1.0f};
    ShapeKind shape = ShapeKind::Box;
};

void Write(ShapeInstanceWriter &writer, ShapeInstanceList &list, const std::vector<Placed> &shapes) {
    writer.Begin(list);
    for (const Placed &placed : shapes) {
        writer.Add(RenderInstanceId(placed.id), placed.shape, placed.position, kNoTurn, placed.size,
                   placed.color);
    }
    writer.End();
}

std::vector<std::uint32_t> ChangedOf(const ShapeInstanceList &list) {
    return {list.Changed().begin(), list.Changed().end()};
}

} // namespace

TEST(ShapeInstances, AListStartsEmptyAtRevisionZero) {
    const ShapeInstanceList list;
    EXPECT_TRUE(list.Instances().empty());
    EXPECT_EQ(list.Revision(), 0u);
    EXPECT_FALSE(list.LayoutChanged());
    EXPECT_EQ(list.Capacity(), kDefaultShapeInstanceCapacity);
}

TEST(ShapeInstances, TheFirstListIsANewLayoutWithPositionsInTheirCells) {
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    Write(writer, list, {{1, {1'000'003.0, 10.0, -2'000'000.0}}, {2, {-0.5, 64.0, 130.25}}});

    EXPECT_EQ(list.Revision(), 1u);
    EXPECT_EQ(list.BaseRevision(), 0u);
    EXPECT_TRUE(list.LayoutChanged());
    ASSERT_EQ(list.Instances().size(), 2u);
    EXPECT_EQ(list.Instances()[0].id, RenderInstanceId(1));
    // 1,000,003 = 15,625 cells of 64 m and 3 m; -2,000,000 = -31,250 cells exactly.
    EXPECT_EQ(list.Instances()[0].cell, (RenderCell{15'625, 0, -31'250}));
    EXPECT_EQ(list.Instances()[0].position, Math::Vec3(3.0f, 10.0f, 0.0f));
    // Below zero a cell starts lower: -0.5 is 63.5 m into cell -1; 64 starts cell 1.
    EXPECT_EQ(list.Instances()[1].cell, (RenderCell{-1, 1, 2}));
    EXPECT_EQ(list.Instances()[1].position, Math::Vec3(63.5f, 0.0f, 2.25f));
    EXPECT_EQ(writer.Revision(), 1u);
}

TEST(ShapeInstances, AShapeFarFromTheWorldsOriginKeepsItsCentimetres) {
    // 8,000 km out a float of the whole position has a 0.5 m step; a cell's offset keeps the centimetres.
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    const WorldPosition far{8'000'000.37, -2'500.01, 6'400'000.99};
    Write(writer, list, {{1, far}});
    const ShapeInstance &shape = list.Instances()[0];
    const WorldPosition back = CellCorner(shape.cell) + shape.position;
    EXPECT_NEAR(back.x, far.x, 1e-5);
    EXPECT_NEAR(back.y, far.y, 1e-5);
    EXPECT_NEAR(back.z, far.z, 1e-5);
}

TEST(ShapeInstances, ShapesThatDoNotMoveKeepTheirRevisionAndTheirNumbers) {
    ShapeInstanceWriter writer;
    ShapeInstanceList first;
    ShapeInstanceList second;
    const std::vector<Placed> still{{1, {5.0, 0.0, 0.0}}, {2, {0.0, 0.0, 7.0}}};
    Write(writer, first, still);
    Write(writer, second, still); // whatever the camera did in between

    EXPECT_EQ(second.Revision(), first.Revision()); // nothing for the presenter to do
    EXPECT_EQ(second.BaseRevision(), first.Revision());
    EXPECT_FALSE(second.LayoutChanged());
    EXPECT_TRUE(second.Changed().empty());
    EXPECT_EQ(second.Instances()[0].cell, first.Instances()[0].cell);
    EXPECT_EQ(second.Instances()[0].position, first.Instances()[0].position);
}

TEST(ShapeInstances, AShapeThatMovesOrChangesIsListedByItsIndex) {
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    std::vector<Placed> shapes{
        {1, {0.0, 0.0, 0.0}}, {2, {3.0, 0.0, 0.0}}, {3, {6.0, 0.0, 0.0}}, {4, {9.0, 0.0, 0.0}}};
    Write(writer, list, shapes);
    const std::uint64_t base = list.Revision();

    shapes[1].position.z = 0.25;     // moved
    shapes[3].color = kDebugHarmful; // recolored
    Write(writer, list, shapes);
    EXPECT_EQ(list.Revision(), base + 1);
    EXPECT_EQ(list.BaseRevision(), base);
    EXPECT_FALSE(list.LayoutChanged());
    EXPECT_EQ(ChangedOf(list), (std::vector<std::uint32_t>{1, 3}));

    shapes[0].size = Math::Vec3(2.0f);          // resized
    shapes[2].shape = ShapeKind::Capsule; // another kind
    Write(writer, list, shapes);
    EXPECT_EQ(ChangedOf(list), (std::vector<std::uint32_t>{0, 2}));
}

TEST(ShapeInstances, ARotationChangeIsAChange) {
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    writer.Begin(list);
    writer.Add(RenderInstanceId(1), ShapeKind::Box, {}, kNoTurn, kUnit, kDebugInactive);
    writer.End();
    const Math::Quat turned{0.0f, 0.0f, 1.0f, 0.0f}; // half a turn about y
    writer.Begin(list);
    writer.Add(RenderInstanceId(1), ShapeKind::Box, {}, turned, kUnit, kDebugInactive);
    writer.End();
    EXPECT_EQ(ChangedOf(list), (std::vector<std::uint32_t>{0}));
    EXPECT_EQ(list.Instances()[0].rotation, turned);
}

TEST(ShapeInstances, AddingRemovingOrReorderingShapesChangesTheLayout) {
    ShapeInstanceWriter writer;
    ShapeInstanceList list;
    Write(writer, list, {{1, {}}, {2, {}}});
    const std::uint64_t start = list.Revision();

    Write(writer, list, {{1, {}}, {2, {}}, {3, {}}}); // one more at the end
    EXPECT_TRUE(list.LayoutChanged());
    EXPECT_TRUE(list.Changed().empty());         // indices mean nothing across a new layout
    Write(writer, list, {{1, {}}, {2, {}}});     // one fewer
    EXPECT_TRUE(list.LayoutChanged());
    Write(writer, list, {{2, {}}, {1, {}}}); // the same shapes, in another order
    EXPECT_TRUE(list.LayoutChanged());
    EXPECT_EQ(list.Revision(), start + 3);
    Write(writer, list, {{2, {}}, {1, {}}});
    EXPECT_FALSE(list.LayoutChanged());
    EXPECT_EQ(list.Revision(), start + 3);
}

TEST(ShapeInstances, ShapesPastTheCapacityAreDroppedAndCounted) {
    constexpr std::uint32_t kCapacity = 2;
    ShapeInstanceWriter writer(kCapacity);
    ShapeInstanceList list(kCapacity);
    writer.Begin(list);
    EXPECT_TRUE(writer.Add(RenderInstanceId(1), ShapeKind::Box, {}, kNoTurn, kUnit, kDebugText));
    EXPECT_TRUE(writer.Add(RenderInstanceId(2), ShapeKind::Box, {}, kNoTurn, kUnit, kDebugText));
    EXPECT_FALSE(writer.Add(RenderInstanceId(3), ShapeKind::Box, {}, kNoTurn, kUnit, kDebugText));
    EXPECT_FALSE(writer.Add(RenderInstanceId(4), ShapeKind::Box, {}, kNoTurn, kUnit, kDebugText));
    writer.End();
    EXPECT_EQ(list.Instances().size(), kCapacity);
    EXPECT_EQ(list.Dropped(), 2u);
}

TEST(ShapeInstances, AReaderThatSkipsAFrameSeesABaseItDidNotApply) {
    // Through the exchange: the writer publishes three frames while the reader looks once.
    RenderFrameExchange frames(RenderFrameCapacity{{}, 16, {}});
    ShapeInstanceWriter writer(16);
    std::vector<Placed> shapes{{1, {}}, {2, {}}};

    Write(writer, frames.WriteFrame().shapes, shapes);
    frames.Publish();
    const RenderFrame *frame = frames.ReadNewest();
    ASSERT_NE(frame, nullptr);
    const std::uint64_t applied = frame->shapes.Revision();

    shapes[0].position.x = 1.0;
    Write(writer, frames.WriteFrame().shapes, shapes);
    frames.Publish();
    shapes[1].position.x = 1.0;
    Write(writer, frames.WriteFrame().shapes, shapes);
    frames.Publish();

    frame = frames.ReadNewest(); // the newest: the reader skipped one
    EXPECT_EQ(frame->shapes.Revision(), applied + 2);
    EXPECT_NE(frame->shapes.BaseRevision(), applied); // so its Changed() is not enough
    EXPECT_EQ(ChangedOf(frame->shapes), (std::vector<std::uint32_t>{1}));
}

TEST(ShapeInstances, WritingAllocatesNothingOnceMade) {
    constexpr std::uint32_t kShapes = 1000;
    ShapeInstanceWriter writer(kShapes);
    ShapeInstanceList list(kShapes);
    std::uint64_t allocations = 0;
    {
        Core::Testing::AllocationScope scope;
        for (int frame = 0; frame < 3; ++frame) {
            writer.Begin(list);
            for (std::uint32_t shape = 1; shape <= kShapes; ++shape) {
                writer.Add(RenderInstanceId(shape), ShapeKind::Sphere,
                           {static_cast<double>(shape), 0.0, static_cast<double>(frame)}, kNoTurn,
                           kUnit, kDebugQuery);
            }
            writer.End();
        }
        allocations = scope.Count();
    }
    EXPECT_EQ(allocations, 0u);
    EXPECT_EQ(list.Changed().size(), kShapes); // every shape moved in the last frame
}

TEST(ShapeInstances, AFrameHoldsShapesBesideItsDebugGeometry) {
    const RenderFrame frame(RenderFrameCapacity{{}, 8, {}});
    EXPECT_EQ(frame.shapes.Capacity(), 8u);
    const RenderFrame defaults;
    EXPECT_EQ(defaults.shapes.Capacity(), kDefaultShapeInstanceCapacity);
}

#if RUNIC_ASSERTS_ENABLED

TEST(ShapeInstancesDeathTest, AShapeNeedsAValidId) {
    ShapeInstanceWriter writer(1);
    ShapeInstanceList list(1);
    writer.Begin(list);
    EXPECT_DEATH(writer.Add(RenderInstanceId(), ShapeKind::Box, {}, kNoTurn, kUnit, kDebugInactive),
                 "needs a valid RenderInstanceId");
}

TEST(ShapeInstancesDeathTest, ShapesAreAddedBetweenBeginAndEnd) {
    ShapeInstanceWriter writer(1);
    EXPECT_DEATH(
        writer.Add(RenderInstanceId(1), ShapeKind::Box, {}, kNoTurn, kUnit, kDebugInactive),
        "outside Begin and End");
}

#endif // RUNIC_ASSERTS_ENABLED
