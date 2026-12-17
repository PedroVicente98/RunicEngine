// Camera-relative cells (CellOffsets.hpp).

#include "Scene/CellOffsets.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace Runic::Renderer::Detail {

namespace {

// Spreads one coordinate's bits before they are mixed (the multiplier of splitmix64).
constexpr std::uint64_t kMixMultiplier = 0x9E3779B97F4A7C15ull;
constexpr int kYShift = 21;
constexpr int kZShift = 42;

} // namespace

std::size_t CellOffsets::CellHash::operator()(const ::Runic::RenderData::RenderCell &cell) const noexcept {
    const auto x = static_cast<std::uint64_t>(static_cast<std::uint32_t>(cell.x));
    const auto y = static_cast<std::uint64_t>(static_cast<std::uint32_t>(cell.y));
    const auto z = static_cast<std::uint64_t>(static_cast<std::uint32_t>(cell.z));
    return std::hash<std::uint64_t>{}((x ^ (y << kYShift) ^ (z << kZShift)) * kMixMultiplier);
}

void CellOffsets::Begin(Core::WorldPosition origin, double reachM) {
    m_Cells.clear(); // the buckets stay
    m_Origin = origin;
    m_ReachM = std::min(reachM, Core::kMaxLocalOffsetM);
    m_Count = 0;
}

const Math::Vec3 *CellOffsets::Offset(::Runic::RenderData::RenderCell cell) {
    auto [found, added] = m_Cells.try_emplace(cell);
    Entry &entry = found->second;
    if (added) {
        const Core::WorldDelta delta = ::Runic::RenderData::CellCorner(cell) - m_Origin;
        entry.inReach = std::abs(delta.x) < m_ReachM && std::abs(delta.y) < m_ReachM && std::abs(delta.z) < m_ReachM;
        if (entry.inReach) {
            entry.offset = Core::ToLocal(delta);
            ++m_Count;
        }
    }
    return entry.inReach ? &entry.offset : nullptr;
}

std::uint32_t CellOffsets::Count() const noexcept { return m_Count; }

} // namespace Runic::Renderer::Detail
