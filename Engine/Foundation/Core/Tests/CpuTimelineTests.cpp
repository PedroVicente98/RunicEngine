// DEV-4's acceptance tests for the CPU timeline: a frame's zones per thread, and what a shipping build leaves of the
// macro (CpuTimelineShippingTests.cpp).

#include "CpuTimeline.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <thread>

#include "AllocationCounter.hpp"
#include "WorkerPool.hpp"

using namespace Runic::Core;

namespace {

const CpuThreadZones *FindThread(const CpuFrame &frame, std::string_view name) {
    const auto found = std::ranges::find(frame.threads, name, &CpuThreadZones::thread);
    return found != frame.threads.end() ? &*found : nullptr;
}

} // namespace

#if RUNIC_DEVELOPMENT_BUILD

// DEV-4's Done when: a frame's zones per thread show in the trace window (which draws this frame).
TEST(CpuTimeline, AFramesZonesShowPerThread) {
    CpuTimeline timeline;
    const CpuTimeline::ThreadScope main(timeline, "main");
    {
        RUNIC_ZONE("Test.Frame");
        {
            RUNIC_ZONE("Test.Update");
        }
        std::thread worker([&timeline] {
            const CpuTimeline::ThreadScope scope(timeline, "worker 1");
            RUNIC_ZONE("Test.Job");
        });
        worker.join();
    }
    timeline.EndFrame();

    const CpuFrame frame = timeline.LatestFrame();
    EXPECT_EQ(frame.index, 1u);
    ASSERT_EQ(frame.threads.size(), 2u);
    EXPECT_EQ(frame.threads[0].thread, "main"); // in the order the threads joined
    const CpuThreadZones &main_ = frame.threads[0];
    ASSERT_EQ(main_.zones.size(), 2u); // ordered by their end: the inner zone first
    EXPECT_EQ(main_.zones[0].name, "Test.Update");
    EXPECT_EQ(main_.zones[0].depth, 1u);
    EXPECT_EQ(main_.zones[1].name, "Test.Frame");
    EXPECT_EQ(main_.zones[1].depth, 0u);
    EXPECT_LE(main_.zones[1].begin, main_.zones[0].begin);
    EXPECT_GE(main_.zones[1].end, main_.zones[0].end);
    EXPECT_GE(main_.zones[0].begin.count(), 0);
    EXPECT_LE(main_.zones[1].end, frame.length);

    const CpuThreadZones *worker = FindThread(frame, "worker 1");
    ASSERT_NE(worker, nullptr);
    ASSERT_EQ(worker->zones.size(), 1u);
    EXPECT_EQ(worker->zones[0].name, "Test.Job");
    EXPECT_EQ(worker->zones[0].depth, 0u);
}

TEST(CpuTimeline, AFrameHoldsWhatEndedSinceTheLastEndFrame) {
    CpuTimeline timeline;
    const CpuTimeline::ThreadScope main(timeline, "main");
    EXPECT_EQ(timeline.LatestFrame().index, 0u); // no frame yet
    {
        RUNIC_ZONE("Test.First");
    }
    timeline.EndFrame();
    {
        RUNIC_ZONE("Test.Second");
    }
    timeline.EndFrame();

    const CpuFrame frame = timeline.LatestFrame();
    EXPECT_EQ(frame.index, 2u);
    ASSERT_EQ(frame.threads.size(), 1u);
    ASSERT_EQ(frame.threads[0].zones.size(), 1u);
    EXPECT_EQ(frame.threads[0].zones[0].name, "Test.Second");

    timeline.EndFrame(); // a frame without zones
    EXPECT_TRUE(timeline.LatestFrame().threads[0].zones.empty());
}

TEST(CpuTimeline, AThreadOutsideAScopeRecordsNothing) {
    CpuTimeline timeline;
    {
        RUNIC_ZONE("Test.Unrecorded"); // this thread joined no timeline: the zone costs a clock read and nothing more
    }
    std::thread other([] { RUNIC_ZONE("Test.AlsoUnrecorded"); });
    other.join();
    timeline.EndFrame();
    EXPECT_TRUE(timeline.LatestFrame().threads.empty());
}

TEST(CpuTimeline, AThreadThatLeftShowsOnceThenIsForgotten) {
    CpuTimeline timeline;
    std::thread worker([&timeline] {
        const CpuTimeline::ThreadScope scope(timeline, "worker 1");
        RUNIC_ZONE("Test.Job");
    });
    worker.join();
    timeline.EndFrame();
    ASSERT_EQ(timeline.LatestFrame().threads.size(), 1u);
    EXPECT_EQ(timeline.LatestFrame().threads[0].zones.size(), 1u);
    timeline.EndFrame();
    EXPECT_TRUE(timeline.LatestFrame().threads.empty());
}

TEST(CpuTimeline, ZonesPastTheCapacityAreCountedNotKeptAndRecordingNeverAllocates) {
    CpuTimelineSpec spec;
    spec.zonesPerThreadFrame = 4;
    CpuTimeline timeline(spec);
    const CpuTimeline::ThreadScope main(timeline, "main");
    std::size_t allocations = 0;
    {
        const Testing::AllocationScope counter;
        for (int i = 0; i < 6; ++i) {
            RUNIC_ZONE("Test.Repeated");
        }
        allocations = counter.Count();
    }
    EXPECT_EQ(allocations, 0u);
    timeline.EndFrame();
    const CpuFrame frame = timeline.LatestFrame();
    ASSERT_EQ(frame.threads.size(), 1u);
    EXPECT_EQ(frame.threads[0].zones.size(), 4u);
    EXPECT_EQ(frame.threads[0].dropped, 2u);
    timeline.EndFrame();
    EXPECT_EQ(timeline.LatestFrame().threads[0].dropped, 0u); // counted per frame
}

TEST(CpuTimeline, ThreadsRecordAtTheSameTime) {
    constexpr int kThreads = 4;
    constexpr int kZones = 500;
    CpuTimeline timeline;
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&timeline, t] {
            const CpuTimeline::ThreadScope scope(timeline, "worker " + std::to_string(t));
            for (int i = 0; i < kZones; ++i) {
                RUNIC_ZONE("Test.Job");
            }
        });
    }
    // A frame may end while they record: every zone lands in exactly one frame.
    std::size_t zones = 0;
    timeline.EndFrame();
    for (const CpuThreadZones &thread : timeline.LatestFrame().threads) {
        zones += thread.zones.size();
    }
    for (std::thread &worker : workers) {
        worker.join();
    }
    timeline.EndFrame();
    for (const CpuThreadZones &thread : timeline.LatestFrame().threads) {
        zones += thread.zones.size();
    }
    EXPECT_EQ(zones, static_cast<std::size_t>(kThreads * kZones));
}

// Every thread: a worker pool given a timeline joins its threads to it, and each job is a zone.
TEST(CpuTimeline, APoolsWorkersShowWithTheirJobs) {
    constexpr int kJobs = 64;
    CpuTimeline timeline;
    const CpuTimeline::ThreadScope main(timeline, "main");
    {
        WorkerPoolSpec spec;
        spec.workers = 3;
        spec.timeline = &timeline;
        WorkerPool pool(spec);
        JobGroup group;
        for (int i = 0; i < kJobs; ++i) {
            pool.Submit(Job{[](void *, WorkerIndex) { std::this_thread::yield(); }, nullptr}, group);
        }
        pool.Wait(group);
    } // the workers leave as the pool ends
    timeline.EndFrame();

    const CpuFrame frame = timeline.LatestFrame();
    ASSERT_EQ(frame.threads.size(), 3u); // main, worker 1, worker 2
    EXPECT_NE(FindThread(frame, "worker 1"), nullptr);
    EXPECT_NE(FindThread(frame, "worker 2"), nullptr);
    std::size_t jobs = 0;
    for (const CpuThreadZones &thread : frame.threads) {
        for (const CpuZone &zone : thread.zones) {
            EXPECT_EQ(zone.name, "WorkerPool.Job");
            ++jobs;
        }
    }
    EXPECT_EQ(jobs, static_cast<std::size_t>(kJobs)); // run by the workers, or by main while it waited
}

#endif // RUNIC_DEVELOPMENT_BUILD

// Tracy starts only when a program asks: no test starts it, so no test opens a socket.
TEST(CpuTimeline, TracyDoesNotRunUntilStarted) {
    EXPECT_FALSE(CpuTimeline::TracyRunning());
#if !RUNIC_DEVELOPMENT_BUILD
    EXPECT_FALSE(CpuTimeline::StartTracy()); // a shipping build has no Tracy
    EXPECT_FALSE(CpuTimeline::TracyRunning());
#endif
}

#if RUNIC_ASSERTS_ENABLED

TEST(CpuTimelineDeathTest, AThreadJoinsOneTimelineAtATime) {
    EXPECT_DEATH(
        {
            CpuTimeline timeline;
            const CpuTimeline::ThreadScope first(timeline, "main");
            const CpuTimeline::ThreadScope second(timeline, "main again");
        },
        "joined a CPU timeline twice");
}

#endif // RUNIC_ASSERTS_ENABLED
