// The trace window's geometry (TraceLayout.hpp).

#include "TraceLayout.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace Runic::DevOverlay::Detail {

namespace {

using Milliseconds = std::chrono::duration<double, std::milli>;

constexpr double kDecade = 10.0;
constexpr double kWorkGapShare = 0.1; // a wait longer than this share of the frame splits two stretches of work
constexpr double kRoundSteps[] = {1.0, 2.0, 5.0}; // within a power of ten

float Position(Core::Duration time, const TraceSpan &span, float width) {
    const Core::Duration length = span.end - span.begin;
    if (length.count() <= 0) {
        return 0.0f;
    }
    const double share = double((time - span.begin).count()) / double(length.count());
    return float(std::clamp(share, 0.0, 1.0)) * width;
}

} // namespace

TraceSpan WholeFrame(const Core::CpuFrame &frame) { return TraceSpan{Core::Duration{}, frame.length}; }

TraceSpan WorkSpan(const Core::CpuFrame &frame) {
    std::vector<TraceSpan> busy; // every zone inside the frame
    for (const Core::CpuThreadZones &thread : frame.threads) {
        for (const Core::CpuZone &zone : thread.zones) {
            const Core::Duration begin = std::clamp(zone.begin, Core::Duration{}, frame.length);
            const Core::Duration end = std::clamp(zone.end, Core::Duration{}, frame.length);
            if (end > begin) {
                busy.push_back(TraceSpan{begin, end});
            }
        }
    }
    if (busy.empty()) {
        return WholeFrame(frame);
    }
    std::sort(busy.begin(), busy.end(), [](const TraceSpan &a, const TraceSpan &b) { return a.begin < b.begin; });
    // Zones closer than kWorkGapShare of the frame are one stretch of work; the longest stretch wins.
    const auto gap = Core::Duration(Core::Duration::rep(double(frame.length.count()) * kWorkGapShare));
    TraceSpan best = busy.front();
    TraceSpan current = busy.front();
    for (const TraceSpan &zone : busy) {
        if (zone.begin > current.end + gap) {
            current = zone;
        } else {
            current.end = std::max(current.end, zone.end);
        }
        if (current.end - current.begin > best.end - best.begin) {
            best = current;
        }
    }
    return best;
}

std::vector<TraceRow> LayOutTrace(const Core::CpuFrame &frame, float width) {
    return LayOutTrace(frame, width, WholeFrame(frame));
}

std::vector<RulerTick> RulerTicks(const TraceSpan &span, float width, float minimumSpacing) {
    std::vector<RulerTick> ticks;
    const double length = Milliseconds(span.end - span.begin).count();
    if (length <= 0.0 || width <= 0.0f || minimumSpacing <= 0.0f) {
        return ticks;
    }
    const double smallest = length * double(minimumSpacing) / double(width); // the shortest step that fits
    double decade = std::pow(kDecade, std::floor(std::log10(smallest)));
    double step = 0.0;
    while (step == 0.0) {
        for (const double round : kRoundSteps) {
            if (round * decade >= smallest) {
                step = round * decade;
                break;
            }
        }
        decade *= kDecade;
    }
    for (double time = 0.0; time <= length; time += step) {
        ticks.push_back(RulerTick{float(time / length) * width, time});
    }
    return ticks;
}

std::vector<TraceEntry> ListZones(const Core::CpuFrame &frame) {
    std::vector<TraceEntry> entries;
    for (const Core::CpuThreadZones &thread : frame.threads) {
        const std::size_t first = entries.size();
        for (const Core::CpuZone &zone : thread.zones) {
            entries.push_back(TraceEntry{thread.thread, zone.name, zone.depth, Milliseconds(zone.begin).count(),
                                         Milliseconds(zone.end - zone.begin).count()});
        }
        // The thread's zones by start, outer before inner; the threads keep the frame's order.
        std::stable_sort(entries.begin() + std::ptrdiff_t(first), entries.end(),
                         [](const TraceEntry &a, const TraceEntry &b) {
                             return a.startMilliseconds < b.startMilliseconds ||
                                    (a.startMilliseconds == b.startMilliseconds && a.depth < b.depth);
                         });
    }
    return entries;
}

std::vector<TraceRow> LayOutTrace(const Core::CpuFrame &frame, float width, const TraceSpan &span) {
    std::vector<TraceRow> rows;
    rows.reserve(frame.threads.size());
    for (const Core::CpuThreadZones &thread : frame.threads) {
        TraceRow row;
        row.thread = thread.thread;
        row.dropped = thread.dropped;
        row.bars.reserve(thread.zones.size());
        for (const Core::CpuZone &zone : thread.zones) {
            if (zone.end < span.begin || zone.begin > span.end) {
                continue; // outside the span: the zone table still lists it
            }
            TraceBar bar;
            bar.x0 = Position(zone.begin, span, width);
            bar.x1 = std::max(Position(zone.end, span, width), bar.x0 + kMinimumBarWidth);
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
