#include "RenderData/RenderCell.hpp"

#include <gtest/gtest.h>

using namespace Runic;
using namespace Runic::RenderData;
using Core::WorldPosition;

TEST(RenderCell, TheGridStartsAtTheWorldsOrigin) {
    EXPECT_EQ(CellOf({0.0, 0.0, 0.0}), (RenderCell{0, 0, 0}));
    EXPECT_EQ(CellOf({63.999, 0.0, 0.0}), (RenderCell{0, 0, 0}));
    EXPECT_EQ(CellOf({64.0, 128.0, -64.0}), (RenderCell{1, 2, -1})); // a boundary belongs to the cell above it
    EXPECT_EQ(CellOf({-0.001, 0.0, 0.0}), (RenderCell{-1, 0, 0}));
    EXPECT_EQ(CellCorner({1, -2, 3}), (WorldPosition{64.0, -128.0, 192.0}));
}

TEST(RenderCell, AnOffsetInItsCellIsShorterThanTheCell) {
    const WorldPosition place{-12'345'678.91, 4'321.5, 99'999'999.99};
    const RenderCell cell = CellOf(place);
    const Math::Vec3 offset = OffsetInCell(place, cell);
    for (int axis = 0; axis < 3; ++axis) {
        EXPECT_GE(offset[axis], 0.0f);
        EXPECT_LT(offset[axis], static_cast<float>(kRenderCellSizeM));
    }
    const WorldPosition back = CellCorner(cell) + offset;
    EXPECT_NEAR(back.x, place.x, 1e-5);
    EXPECT_NEAR(back.y, place.y, 1e-5);
    EXPECT_NEAR(back.z, place.z, 1e-5);
}
