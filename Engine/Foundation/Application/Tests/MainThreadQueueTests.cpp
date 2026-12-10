// APP-1 (Phase A, slice 1): the MainThreadQueue, PostToMainThread, OnBeginFrame and the text
// events the window layer posts.

#include "AllocationCounter.hpp"
#include "ApplicationHost.hpp"
#include "MainThreadQueue.hpp"
#include "TestLayers.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace Runic::Application;
using Runic::Application::Testing::Journal;
using Runic::Application::Testing::RecordingLayer;
using Lines = std::vector<std::string>;

namespace {

struct Rig {
    Journal journal;
    Application *app = nullptr;
    std::unique_ptr<ApplicationHost> host;

    explicit Rig(std::size_t capacity = kDefaultMainThreadQueueCapacity) {
        ApplicationSpec spec{"test"};
        spec.mainThreadQueueCapacity = capacity;
        auto application = std::make_unique<Application>(std::move(spec));
        app = application.get();
        host = std::make_unique<ApplicationHost>(std::move(application), CommandLine({"test"}));
    }
    RecordingLayer &Push(const std::string &name) {
        auto layer = std::make_unique<RecordingLayer>(name, journal);
        RecordingLayer &ref = *layer;
        app->PushLayer(std::move(layer));
        return ref;
    }
};

} // namespace

TEST(MainThreadQueue, RunsTasksInPostOrderAndOnlyThoseQueuedWhenTheDrainStarts) {
    MainThreadQueue queue(8);
    std::vector<int> ran;
    ASSERT_TRUE(queue.Post([&] { ran.push_back(1); }));
    ASSERT_TRUE(queue.Post([&] {
        ran.push_back(2);
        ASSERT_TRUE(queue.Post([&] { ran.push_back(3); }));
    }));
    EXPECT_EQ(queue.Drain(), 2u);
    EXPECT_EQ(ran, (std::vector<int>{1, 2}));
    EXPECT_EQ(queue.Drain(), 1u);
    EXPECT_EQ(ran, (std::vector<int>{1, 2, 3}));
    EXPECT_EQ(queue.Drain(), 0u);
}

TEST(MainThreadQueue, AFullQueueRefusesWithAnErrorAndCounts) {
    MainThreadQueue queue(2);
    EXPECT_TRUE(queue.Post([] {}));
    EXPECT_TRUE(queue.Post([] {}));
    const Runic::Core::Result<void> refused = queue.Post([] {});
    EXPECT_FALSE(refused);
    EXPECT_FALSE(queue.Post([] {}));
    EXPECT_EQ(queue.Refused(), 2u);
    EXPECT_EQ(queue.Drain(), 2u);
    EXPECT_TRUE(queue.Post([] {}));
}

TEST(MainThreadQueue, PostingAndDrainingNeverAllocates) {
    MainThreadQueue queue(16);
    int calls = 0;
    std::size_t allocations = 0;
    {
        Runic::Application::Testing::AllocationScope scope;
        for (int i = 0; i < 10; ++i) {
            (void)queue.Post([&calls] { ++calls; });
        }
        queue.Drain();
        allocations = scope.Count();
    }
    EXPECT_EQ(allocations, 0u);
    EXPECT_EQ(calls, 10);
}

TEST(ApplicationHost, ATaskPostedFromAWorkerRunsOnTheMainThreadAtTheNextEndOfFrame) {
    Rig rig;
    rig.Push("A");
    ASSERT_TRUE(rig.host->Start());
    const std::thread::id mainThread = std::this_thread::get_id();
    std::atomic<bool> ranOnMain{false};
    std::atomic<int> runs{0};
    std::thread worker([&] {
        ASSERT_TRUE(rig.host->PostToMainThread([&] {
            ranOnMain = std::this_thread::get_id() == mainThread;
            ++runs;
        }));
    });
    worker.join();
    EXPECT_EQ(runs.load(), 0) << "nothing runs before the EndOfFrame";
    rig.host->RunFrame(FrameTime{});
    EXPECT_EQ(runs.load(), 1);
    EXPECT_TRUE(ranOnMain.load());
}

TEST(ApplicationHost, ManyThreadsPostAndEveryTaskRunsOnceOnTheMainThread) {
    constexpr int kThreads = 4;
    constexpr int kTasksPerThread = 200;
    Rig rig(kThreads * kTasksPerThread);
    ASSERT_TRUE(rig.host->Start());
    int runs = 0; // touched only on the main thread: ThreadSanitizer proves it
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < kTasksPerThread; ++i) {
                ASSERT_TRUE(rig.host->PostToMainThread([&runs] { ++runs; }));
            }
        });
    }
    while (runs < kThreads * kTasksPerThread) {
        rig.host->RunFrame(FrameTime{});
        std::this_thread::yield();
    }
    for (std::thread &t : threads) {
        t.join();
    }
    rig.host->RunFrame(FrameTime{});
    EXPECT_EQ(runs, kThreads * kTasksPerThread);
}

TEST(ApplicationHost, TheEndOfFrameAppliesLayerChangesThenDrainsTheQueue) {
    Rig rig;
    RecordingLayer &a = rig.Push("A");
    bool once = false;
    a.onUpdate = [&](LayerContext &context, const FrameTime &) {
        if (once) {
            return;
        }
        once = true;
        ASSERT_TRUE(context.PostToMainThread([&] { rig.journal.Add("task"); }));
        context.PushLayer(std::make_unique<RecordingLayer>("B", rig.journal));
    };
    ASSERT_TRUE(rig.host->Start());
    rig.journal.Clear();
    rig.host->RunFrame(FrameTime{});
    EXPECT_EQ(rig.journal.lines, (Lines{"A update", "A render", "B attach", "task"}));
}

TEST(ApplicationHost, OnBeginFrameRunsBottomUpAndItsEventsAreDispatchedTheSameFrame) {
    Rig rig;
    RecordingLayer &bottom = rig.Push("A");
    RecordingLayer &top = rig.Push("B");
    bottom.onBeginFrame = [](LayerContext &context) { context.PostEvent(AppEvent{WindowFocusEvent{true}}); };
    top.onBeginFrame = [](LayerContext &) {};
    ASSERT_TRUE(rig.host->Start());
    rig.journal.Clear();
    rig.host->RunFrame(FrameTime{});
    EXPECT_EQ(rig.journal.lines, (Lines{"A begin", "B begin", "B event WindowFocus", "A event WindowFocus",
                                        "A update", "B update", "A render", "B render"}));
}

TEST(AppEvent, TextIsCopiedWholeOrSplitBetweenCharacters) {
    EventText text;
    EXPECT_EQ(CopyTextPrefix("ni hao", text), 6u);
    EXPECT_EQ(text.View(), "ni hao");

    // 30 three-byte characters (90 bytes): the first event takes 21 of them (63 bytes), never half
    // of one.
    std::string chinese;
    for (int i = 0; i < 30; ++i) {
        chinese += "\xE4\xBD\xA0"; // 你
    }
    std::string_view rest = chinese;
    std::string joined;
    std::vector<std::size_t> sizes;
    while (!rest.empty()) {
        const std::size_t used = CopyTextPrefix(rest, text);
        ASSERT_GT(used, 0u);
        sizes.push_back(used);
        joined += text.View();
        rest.remove_prefix(used);
    }
    EXPECT_EQ(sizes, (std::vector<std::size_t>{63, 27}));
    EXPECT_EQ(joined, chinese);
}

TEST(AppEvent, TextEventsAreDispatchedWithoutAllocating) {
    TextEditingEvent editing;
    CopyTextPrefix("ni", editing.text);
    editing.cursor = 2;
    AppEvent event{editing};
    std::size_t allocations = 0;
    {
        Runic::Application::Testing::AllocationScope scope;
        AppEvent copy = event;
        allocations = scope.Count();
        EXPECT_EQ(copy.As<TextEditingEvent>()->text.View(), "ni");
    }
    EXPECT_EQ(allocations, 0u);
    EXPECT_STREQ(AppEventName(AppEvent{TextInputEvent{}}), "TextInput");
}
