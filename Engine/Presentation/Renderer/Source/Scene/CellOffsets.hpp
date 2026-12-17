#pragma once

// Camera-relative cells (REN-5; RunicDocs › Render data, extraction and world UI: camera-relative per cell): each frame
// Render asks for the offset of every cell that holds an instance, and each cell's offset is worked out once, in 64
// bits, from the camera's origin. An instance's place in the scene's space is its cell's offset plus its transform
// inside the cell: both small, so the float sum is as exact as a float near the camera can be, at any distance from
// the world's origin.

#include <cstdint>
#include <unordered_map>

#include "Math.hpp"
#include "RenderData/RenderCell.hpp"
#include "WorldSpace.hpp"

namespace Runic::Renderer::Detail {

class CellOffsets {
  public:
    // Starts a frame seen from origin. A cell whose corner is reachM or more from the origin on an axis has no
    // offset: nothing in it can be seen. reachM is capped at Core::kMaxLocalOffsetM, a float's reach.
    void Begin(Core::WorldPosition origin, double reachM);
    // The offset from the origin to the cell's corner, or nullptr when the cell is out of reach. A cell is worked
    // out the first time it is asked for in a frame.
    const Math::Vec3 *Offset(::Runic::RenderData::RenderCell cell);
    // Cells given an offset since Begin.
    std::uint32_t Count() const noexcept;

  private:
    struct CellHash {
        std::size_t operator()(const ::Runic::RenderData::RenderCell &cell) const noexcept;
    };
    struct Entry {
        Math::Vec3 offset{0.0f};
        bool inReach = false;
    };

    std::unordered_map<::Runic::RenderData::RenderCell, Entry, CellHash> m_Cells; // keeps its buckets between frames
    Core::WorldPosition m_Origin;
    double m_ReachM = 0.0;
    std::uint32_t m_Count = 0;
};

} // namespace Runic::Renderer::Detail
