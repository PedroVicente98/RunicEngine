// Where the trace window draws a CPU frame's zones (DEV-4): plain geometry, so the tests check it without ImGui.
// Private to Runic::DevOverlay.
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "CpuTimeline.hpp"

namespace Runic::DevOverlay::Detail {

// A zone as a bar: from x0 to x1 across the row's width, on the line of its depth.
struct TraceBar {
    float x0 = 0.0f;
    float x1 = 0.0f;
    std::uint32_t depth = 0;
    std::string_view name;
    double milliseconds = 0.0;
};

// One thread of the frame.
struct TraceRow {
    std::string_view thread;
    std::uint32_t lines = 0; // the deepest zone's depth + 1; 0 for a thread without zones
    std::uint32_t dropped = 0;
    std::vector<TraceBar> bars;
};

// The narrowest a bar is drawn, so a zone shorter than a pixel still shows.
inline constexpr float kMinimumBarWidth = 1.0f;

// One row per thread of the frame, in its order; the frame's length spans the width. The rows refer to the frame.
std::vector<TraceRow> LayOutTrace(const Core::CpuFrame &frame, float width);

} // namespace Runic::DevOverlay::Detail
