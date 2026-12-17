#pragma once

#include <cmath>
#include <cstdint>

#include "Math.hpp"
#include "WorldSpace.hpp"

// Render cells (RunicDocs › Render data, extraction and world UI › RenderData in Core: camera-relative per cell): the
// renderer keeps every instance's position as a cell of the world and a 32-bit offset inside it, so a position is
// 64-bit in effect at any distance. Each frame the renderer turns each visible cell into one offset from the camera,
// in 64 bits, and adds it to the cell's instances: nothing is ever rebased, and an instance that does not move keeps
// the same numbers whatever the camera does.
//
// Render cells are the renderer's own grid, the same size everywhere: a world's simulation cells (Runic::Spatial)
// may be sized otherwise, and the renderer never needs to know.

namespace Runic::RenderData {

// The edge of a render cell, in metres. Inside a cell a 32-bit offset is exact to a few micrometres. The grid starts
// at the world's origin, and an int32 cell index reaches 137 million km.
inline constexpr double kRenderCellSizeM = 64.0;

// A cell of the render grid: cell (0, 0, 0) runs from the world's origin to kRenderCellSizeM on every axis.
struct RenderCell {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;

    friend constexpr bool operator==(const RenderCell &, const RenderCell &) noexcept = default;
};

// The cell a place lies in: on a boundary, the cell above it.
inline RenderCell CellOf(Core::WorldPosition position) noexcept {
    return {static_cast<std::int32_t>(std::floor(position.x / kRenderCellSizeM)),
            static_cast<std::int32_t>(std::floor(position.y / kRenderCellSizeM)),
            static_cast<std::int32_t>(std::floor(position.z / kRenderCellSizeM))};
}

// The corner of a cell nearest the world's lowest coordinates: what positions inside it are relative to.
constexpr Core::WorldPosition CellCorner(RenderCell cell) noexcept {
    return {cell.x * kRenderCellSizeM, cell.y * kRenderCellSizeM, cell.z * kRenderCellSizeM};
}

// A place as the offset from the corner of its cell (CellOf): always shorter than a cell's diagonal.
inline Math::Vec3 OffsetInCell(Core::WorldPosition position, RenderCell cell) noexcept {
    return Core::ToLocal(position - CellCorner(cell));
}

} // namespace Runic::RenderData
