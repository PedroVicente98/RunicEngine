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

// The stretch of the frame the window spans, from the frame's start.
struct TraceSpan {
    Core::Duration begin{};
    Core::Duration end{};
};

// The whole frame: 0 to its length.
TraceSpan WholeFrame(const Core::CpuFrame &frame);

// The longest stretch of work inside the frame: zones closer than a tenth of the frame form one stretch. A frame
// that waits for the display is mostly empty: this is the part with work. The whole frame when it has no zone.
TraceSpan WorkSpan(const Core::CpuFrame &frame);

// One row per thread of the frame, in its order; the span covers the width, a zone across its edge is clamped to it
// and a zone outside it has no bar. The rows refer to the frame.
std::vector<TraceRow> LayOutTrace(const Core::CpuFrame &frame, float width, const TraceSpan &span);
std::vector<TraceRow> LayOutTrace(const Core::CpuFrame &frame, float width); // over the whole frame

// A mark of the time ruler: where it is across the width and its time from the span's start.
struct RulerTick {
    float x = 0.0f;
    double milliseconds = 0.0;
};

// Marks at a round step (1, 2 or 5 times a power of ten milliseconds) at least minimumSpacing apart, from the
// span's start.
std::vector<RulerTick> RulerTicks(const TraceSpan &span, float width, float minimumSpacing);

// A zone of the zone table: its thread, in the order the zones began (then outer before inner).
struct TraceEntry {
    std::string_view thread;
    std::string_view name;
    std::uint32_t depth = 0;
    double startMilliseconds = 0.0; // from the frame's start
    double milliseconds = 0.0;
};

std::vector<TraceEntry> ListZones(const Core::CpuFrame &frame);

} // namespace Runic::DevOverlay::Detail
