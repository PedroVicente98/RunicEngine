// The trace window's geometry (TraceLayout.hpp).

#include "TraceLayout.hpp"

#include <algorithm>
#include <chrono>

namespace Runic::DevOverlay::Detail {

namespace {

using Milliseconds = std::chrono::duration<double, std::milli>;

float Position(Core::Duration time, Core::Duration length, float width) {
    if (length.count() <= 0) {
        return 0.0f;
    }
    const double share = double(time.count()) / double(length.count());
    return float(std::clamp(share, 0.0, 1.0)) * width;
}

} // namespace

std::vector<TraceRow> LayOutTrace(const Core::CpuFrame &frame, float width) {
    std::vector<TraceRow> rows;
    rows.reserve(frame.threads.size());
    for (const Core::CpuThreadZones &thread : frame.threads) {
        TraceRow row;
        row.thread = thread.thread;
        row.dropped = thread.dropped;
        row.bars.reserve(thread.zones.size());
        for (const Core::CpuZone &zone : thread.zones) {
            TraceBar bar;
            bar.x0 = Position(zone.begin, frame.length, width);
            bar.x1 = std::max(Position(zone.end, frame.length, width), bar.x0 + kMinimumBarWidth);
            bar.depth = zone.depth;
            bar.name = zone.name;
            bar.milliseconds = Milliseconds(zone.end - zone.begin).count();
            row.lines = std::max(row.lines, zone.depth + 1);
            row.bars.push_back(bar);
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

} // namespace Runic::DevOverlay::Detail
