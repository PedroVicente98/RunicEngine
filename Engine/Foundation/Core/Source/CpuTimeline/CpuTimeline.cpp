// The CPU timeline (CpuTimeline.hpp): one buffer per joined thread, behind its own mutex that only its thread and
// EndFrame take, and a thread-local pointer to the calling thread's buffer that RUNIC_ZONE writes through.

#include "CpuTimeline.hpp"

#include <algorithm>
#include <mutex>
#include <utility>

#include "Assert.hpp"
#include "TracyBridge.hpp"

namespace Runic::Core {

namespace {

// A zone as its thread recorded it: absolute times, made relative to the frame by EndFrame.
struct RecordedZone {
    std::string_view name;
    TimePoint begin;
    TimePoint end;
    std::uint32_t depth = 0;
};

} // namespace

struct CpuTimeline::ThreadBuffer {
    std::string name;
    std::uint32_t capacity = 0;
    std::uint32_t depth = 0; // only the owning thread touches it
    std::mutex mutex;        // guards what follows
    std::vector<RecordedZone> zones;
    std::uint32_t dropped = 0;
    bool joined = true; // false once its ThreadScope ended: EndFrame keeps its last zones, then forgets it
};

namespace {

// The calling thread's buffer while it is inside a ThreadScope: the one piece of state per thread the macro needs,
// since a zone names no timeline.
thread_local CpuTimeline::ThreadBuffer *t_Buffer = nullptr;

} // namespace

struct CpuTimeline::State {
    CpuTimelineSpec spec;
    mutable std::mutex mutex; // guards what follows
    std::vector<std::unique_ptr<ThreadBuffer>> threads;
    CpuFrame latest;
    TimePoint frameStart = MonotonicNow();
};

CpuTimeline::CpuTimeline(const CpuTimelineSpec &spec) : m_State(std::make_unique<State>()) { m_State->spec = spec; }

CpuTimeline::~CpuTimeline() {
    RUNIC_ASSERT_MSG(std::ranges::none_of(m_State->threads, [](const auto &thread) { return thread->joined; }),
                     "a CPU timeline ended while a thread was still in it");
}

CpuTimeline::ThreadScope::ThreadScope(CpuTimeline &timeline, std::string_view name) {
    RUNIC_ASSERT_MSG(t_Buffer == nullptr, "a thread joined a CPU timeline twice");
    auto buffer = std::make_unique<ThreadBuffer>();
    buffer->name = name;
    buffer->capacity = timeline.m_State->spec.zonesPerThreadFrame;
    buffer->zones.reserve(buffer->capacity);
    m_Buffer = buffer.get();
    t_Buffer = m_Buffer;
    Detail::NameTracyThread(buffer->name.c_str());
    const std::lock_guard lock(timeline.m_State->mutex);
    timeline.m_State->threads.push_back(std::move(buffer));
}

CpuTimeline::ThreadScope::~ThreadScope() {
    const std::lock_guard bufferLock(m_Buffer->mutex);
    m_Buffer->joined = false;
    t_Buffer = nullptr;
}

void CpuTimeline::EndFrame() {
    const TimePoint now = MonotonicNow();
    const std::lock_guard lock(m_State->mutex);
    CpuFrame frame;
    frame.index = m_State->latest.index + 1;
    frame.length = now - m_State->frameStart;
    // A thread that left shows in this frame with its last zones, then is forgotten. Whether it left is read under
    // the same lock as its zones, so nothing it recorded before leaving is lost.
    std::vector<bool> left;
    left.reserve(m_State->threads.size());
    for (const auto &thread : m_State->threads) {
        CpuThreadZones zones;
        zones.thread = thread->name;
        const std::lock_guard bufferLock(thread->mutex);
        zones.zones.reserve(thread->zones.size());
        for (const RecordedZone &zone : thread->zones) {
            zones.zones.push_back(
                CpuZone{zone.name, zone.begin - m_State->frameStart, zone.end - m_State->frameStart, zone.depth});
        }
        zones.dropped = std::exchange(thread->dropped, 0);
        thread->zones.clear(); // keeps its capacity: recording never allocates
        left.push_back(!thread->joined);
        frame.threads.push_back(std::move(zones));
    }
    for (std::size_t i = left.size(); i-- > 0;) {
        if (left[i]) {
            m_State->threads.erase(m_State->threads.begin() + std::ptrdiff_t(i));
        }
    }
    m_State->latest = std::move(frame);
    m_State->frameStart = now;
}

CpuFrame CpuTimeline::LatestFrame() const {
    const std::lock_guard lock(m_State->mutex);
    return m_State->latest;
}

bool CpuTimeline::StartTracy() { return Detail::StartTracy(); }

bool CpuTimeline::TracyRunning() noexcept { return Detail::TracyRunning(); }

namespace Detail {

ZoneScope::ZoneScope(std::string_view name, std::string_view file, std::uint32_t line) noexcept
    : m_Name(name), m_Begin(MonotonicNow()) {
    if (t_Buffer != nullptr) {
        m_Recording = true;
        ++t_Buffer->depth;
    }
    m_Traced = BeginTracyZone(name, file, line, m_TracyZone);
}

ZoneScope::~ZoneScope() {
    if (m_Traced) {
        EndTracyZone(m_TracyZone);
    }
    if (!m_Recording || t_Buffer == nullptr) {
        return;
    }
    const TimePoint end = MonotonicNow();
    CpuTimeline::ThreadBuffer &buffer = *t_Buffer;
    const std::uint32_t depth = --buffer.depth;
    const std::lock_guard lock(buffer.mutex);
    if (buffer.zones.size() < buffer.capacity) {
        buffer.zones.push_back(RecordedZone{m_Name, m_Begin, end, depth});
    } else {
        ++buffer.dropped;
    }
}

} // namespace Detail

} // namespace Runic::Core
