// The CPU timeline (DEV-4; RunicDocs › Tools › CPU timeline per thread): zones that any thread records through the
// RUNIC_ZONE macro, gathered per thread and per frame for the development overlay's trace window, and sent to Tracy
// for detailed captures once a program starts it. Development builds only: with RUNIC_DEVELOPMENT_BUILD 0 (the
// shipping preset) the macro compiles to nothing and no Tracy code is linked.
//
//   Core::CpuTimeline timeline;                               // the program owns it
//   Core::CpuTimeline::ThreadScope main(timeline, "main");   // each thread that records joins it once
//   { RUNIC_ZONE("Client.Render"); ... }                      // a zone: from here to the end of the scope
//   timeline.EndFrame();                                      // what ended since the last call is the latest frame
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Time.hpp"

#ifndef RUNIC_DEVELOPMENT_BUILD
#define RUNIC_DEVELOPMENT_BUILD 0 // Core's target defines it from RUNIC_ENGINE_DEVELOPMENT
#endif

namespace Runic::Core {

// Zones one thread keeps between two EndFrame calls; more are counted as dropped, not kept.
inline constexpr std::uint32_t kDefaultZonesPerThreadFrame = 4096;

struct CpuTimelineSpec {
    std::uint32_t zonesPerThreadFrame = kDefaultZonesPerThreadFrame;
};

// One zone of a frame. The name is the string literal given to RUNIC_ZONE.
struct CpuZone {
    std::string_view name;
    Duration begin{}; // from the frame's start
    Duration end{};
    std::uint32_t depth = 0; // 0 for a zone no other zone of its thread holds
};

// One thread's zones of a frame, ordered by their end.
struct CpuThreadZones {
    std::string thread;
    std::vector<CpuZone> zones;
    std::uint32_t dropped = 0;
};

// A frame: from the previous EndFrame to this one.
struct CpuFrame {
    std::uint64_t index = 0; // 1 for the first EndFrame; 0 before it
    Duration length{};
    std::vector<CpuThreadZones> threads; // in the order the threads joined
};

class CpuTimeline {
  public:
    explicit CpuTimeline(const CpuTimelineSpec &spec = {});
    // Every ThreadScope must have ended.
    ~CpuTimeline();

    CpuTimeline(const CpuTimeline &) = delete;
    CpuTimeline &operator=(const CpuTimeline &) = delete;

    struct ThreadBuffer;

    // Joins the calling thread to the timeline under a name until the scope ends; a thread records zones only inside
    // one. A thread is in at most one timeline at a time.
    class ThreadScope {
      public:
        ThreadScope(CpuTimeline &timeline, std::string_view name);
        ~ThreadScope();

        ThreadScope(const ThreadScope &) = delete;
        ThreadScope &operator=(const ThreadScope &) = delete;

      private:
        ThreadBuffer *m_Buffer = nullptr;
    };

    // Closes the frame: every zone that ended since the last call, on every thread, becomes the latest frame.
    // Thread-safe; one thread (the main loop) calls it.
    void EndFrame();

    // A copy of the latest frame. Thread-safe.
    CpuFrame LatestFrame() const;

    // Starts Tracy for this process (a client that listens on localhost for the Tracy profiler, sending zones only
    // while one is connected). Returns false when the build has no Tracy (shipping). Once started, Tracy runs until the
    // process ends.
    static bool StartTracy();
    static bool TracyRunning() noexcept;

  private:
    struct State;
    std::unique_ptr<State> m_State;
};

namespace Detail {

// Room for Tracy's zone context, which this header does not name (TracyBridge.cpp checks that it fits).
struct TracyZoneStorage {
    static constexpr std::size_t kWords = 2;
    std::uint64_t words[kWords] = {};
};

// What RUNIC_ZONE places on the stack: records the zone into the calling thread's timeline (if it joined one) and
// into Tracy (if started) when the scope ends. The name must outlive the timeline (a string literal).
class ZoneScope {
  public:
    ZoneScope(std::string_view name, std::string_view file, std::uint32_t line) noexcept;
    ~ZoneScope();

    ZoneScope(const ZoneScope &) = delete;
    ZoneScope &operator=(const ZoneScope &) = delete;

  private:
    std::string_view m_Name;
    TimePoint m_Begin;
    TracyZoneStorage m_TracyZone; // Tracy's zone, when Tracy runs
    bool m_Recording = false;
    bool m_Traced = false;
};

} // namespace Detail

} // namespace Runic::Core

#define RUNIC_DETAIL_ZONE_JOIN2(a, b) a##b
#define RUNIC_DETAIL_ZONE_JOIN(a, b) RUNIC_DETAIL_ZONE_JOIN2(a, b)

#if RUNIC_DEVELOPMENT_BUILD
// A zone named by a string literal, from here to the end of the enclosing scope.
#define RUNIC_ZONE(name)                                                                                               \
    const ::Runic::Core::Detail::ZoneScope RUNIC_DETAIL_ZONE_JOIN(runicZone, __LINE__)(name, __FILE__, __LINE__)
#else
#define RUNIC_ZONE(name) static_cast<void>(0)
#endif
