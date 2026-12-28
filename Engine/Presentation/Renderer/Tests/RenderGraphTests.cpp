// REN-1: the render graph (Godot's algorithm) on a recording driver: which commands depend on which,
// the levels they sort into, the barriers between levels and the labels around them. No GPU.

#include "Device/RenderGraph.hpp"
#include "RecordingDriver.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;
using Usage = RenderGraph::ResourceUsage;
using Tracker = RenderGraph::ResourceTracker;

namespace {

constexpr DriverCommandBufferId kCommandBuffer{1000};

Tracker BufferTracker(std::uint64_t id) {
    Tracker tracker;
    tracker.bufferDriverId = DriverBufferId{id};
    return tracker;
}

// One color layer of a texture as a copy region (Godot's BufferTextureCopyRegion, tightly packed).
BufferTextureCopyRegion LayerRegion(std::int32_t width, std::int32_t height) {
    BufferTextureCopyRegion region;
    region.textureRegionSize = {width, height, 1};
    return region;
}

Tracker TextureTracker(std::uint64_t id) {
    Tracker tracker;
    tracker.textureDriverId = DriverTextureId{id};
    return tracker;
}

// A compute list that dispatches once (x = marker, to find it in the recording) and uses the
// trackers as given.
void AddCompute(RenderGraph &graph, std::uint32_t marker,
                std::vector<std::pair<Tracker *, Usage>> uses) {
    graph.AddComputeListBegin();
    graph.AddComputeListBindPipeline(DriverPipelineId{7});
    for (auto &[tracker, usage] : uses) {
        graph.AddComputeListUsage(tracker, usage);
    }
    graph.AddComputeListDispatch(marker, 1, 1);
    graph.AddComputeListEnd();
}

void AddUpload(RenderGraph &graph, Tracker &tracker) {
    const RenderGraph::RecordedBufferCopy copy{DriverBufferId{900}, {0, 0, 16}};
    graph.AddBufferUpdate(tracker.bufferDriverId, &tracker, {&copy, 1});
}

std::vector<std::uint64_t> DispatchOrder(const RecordingDriver &driver) {
    std::vector<std::uint64_t> order;
    for (const RecordedCall &call : driver.calls) {
        if (call.kind == "dispatch") {
            order.push_back(call.object);
        }
    }
    return order;
}

class RenderGraphTest : public ::testing::Test {
  protected:
    RecordingDriver driver;
    RenderGraph graph{driver};
    void SetUp() override { graph.Begin(); }
};

} // namespace

TEST_F(RenderGraphTest, AReadAfterAnUploadWaitsBehindABarrier) {
    Tracker buffer = BufferTracker(1);
    AddUpload(graph, buffer);
    AddCompute(graph, 1, {{&buffer, Usage::StorageBufferRead}});
    graph.End(true, false, kCommandBuffer);

    EXPECT_EQ(graph.LastEndStats().commands, 2u);
    EXPECT_EQ(graph.LastEndStats().levels, 2u);
    const std::vector<std::string> expected{"copy", "barrier", "bind-compute-pipeline", "dispatch"};
    EXPECT_EQ(driver.Kinds(), expected);

    const RecordedBarrier barrier = driver.Barriers().at(0);
    EXPECT_TRUE(HasAll(barrier.srcStages, PipelineStages::Copy));
    EXPECT_TRUE(HasAll(barrier.dstStages, PipelineStages::ComputeShader));
    ASSERT_EQ(barrier.memory.size(), 1u);
    EXPECT_TRUE(HasAll(barrier.memory[0].srcAccess, BarrierAccess::CopyWrite));
    EXPECT_TRUE(HasAll(barrier.memory[0].dstAccess, BarrierAccess::ShaderRead));
}

TEST_F(RenderGraphTest, IndependentCommandsShareALevelWithoutABarrier) {
    Tracker a = BufferTracker(1);
    Tracker b = BufferTracker(2);
    AddCompute(graph, 1, {{&a, Usage::StorageBufferReadWrite}});
    AddCompute(graph, 2, {{&b, Usage::StorageBufferReadWrite}});
    graph.End(true, false, kCommandBuffer);

    EXPECT_EQ(graph.LastEndStats().levels, 1u);
    EXPECT_TRUE(driver.Barriers().empty());
    EXPECT_EQ(DispatchOrder(driver), (std::vector<std::uint64_t>{1, 2}));
}

TEST_F(RenderGraphTest, ReadsOfTheSameBufferDoNotDependOnEachOther) {
    Tracker buffer = BufferTracker(1);
    buffer.usage = Usage::StorageBufferRead; // already in the read state from a past frame
    AddCompute(graph, 1, {{&buffer, Usage::StorageBufferRead}});
    AddCompute(graph, 2, {{&buffer, Usage::StorageBufferRead}});
    graph.End(true, false, kCommandBuffer);
    EXPECT_EQ(graph.LastEndStats().levels, 1u);
}

TEST_F(RenderGraphTest, EveryReaderOfAWriteWaitsForItEvenWhenReorderedFirst) {
    // Found by EDT-1 (the editor draws two screens from one uploaded index buffer): the first reader after an upload
    // carries the barrier, but a later reader with the same usage that depends on less sorts into an earlier level,
    // ahead of that barrier. Every reader of a write must carry the write's memory dependency itself.
    Tracker uploaded = BufferTracker(1);
    Tracker chain = BufferTracker(2);
    AddUpload(graph, uploaded);
    AddCompute(graph, 1, {{&chain, Usage::StorageBufferReadWrite}});
    AddCompute(graph, 2, {{&chain, Usage::StorageBufferReadWrite}});
    AddCompute(graph, 3, {{&chain, Usage::StorageBufferReadWrite}, {&uploaded, Usage::StorageBufferRead}});
    AddCompute(graph, 4, {{&uploaded, Usage::StorageBufferRead}}); // the same usage: no change, no barrier of its own
    graph.End(true, false, kCommandBuffer);

    const std::vector<std::uint64_t> order = DispatchOrder(driver);
    const auto position = [&](std::uint64_t marker) { return std::find(order.begin(), order.end(), marker); };
    ASSERT_LT(position(4), position(3)); // the second reader runs first
    // The barriers recorded before dispatch 4 make the upload's write visible to it.
    BarrierAccess madeVisible = BarrierAccess::None;
    for (const RecordedCall &call : driver.calls) {
        if (call.kind == "dispatch" && call.object == 4) {
            break;
        }
        if (call.kind == "barrier") {
            for (const auto &memory : call.barrier.memory) {
                if (HasAll(memory.dstAccess, BarrierAccess::ShaderRead)) {
                    madeVisible = madeVisible | memory.srcAccess;
                }
            }
        }
    }
    EXPECT_TRUE(HasAll(madeVisible, BarrierAccess::CopyWrite));
}

TEST_F(RenderGraphTest, AWriteAfterAWriteGetsItsOwnLevel) {
    Tracker buffer = BufferTracker(1);
    AddCompute(graph, 1, {{&buffer, Usage::StorageBufferReadWrite}});
    AddCompute(graph, 2, {{&buffer, Usage::StorageBufferReadWrite}});
    graph.End(true, false, kCommandBuffer);

    EXPECT_EQ(graph.LastEndStats().levels, 2u);
    EXPECT_EQ(DispatchOrder(driver), (std::vector<std::uint64_t>{1, 2}));
    ASSERT_EQ(driver.Barriers().size(), 1u);
    const RecordedBarrier barrier = driver.Barriers()[0];
    EXPECT_TRUE(HasAll(barrier.memory.at(0).srcAccess, BarrierAccess::ShaderWrite));
}

TEST_F(RenderGraphTest, AWriteWaitsForEveryEarlierRead) {
    Tracker source = BufferTracker(1);
    Tracker other = BufferTracker(2);
    source.usage = Usage::StorageBufferRead;
    AddCompute(graph, 1, {{&source, Usage::StorageBufferRead}, {&other, Usage::StorageBufferReadWrite}});
    AddUpload(graph, source); // overwrites what dispatch 1 reads
    graph.End(true, false, kCommandBuffer);

    EXPECT_EQ(graph.LastEndStats().levels, 2u);
    const std::vector<std::string> expected{"bind-compute-pipeline", "dispatch", "barrier", "copy"};
    EXPECT_EQ(driver.Kinds(), expected);
}

TEST_F(RenderGraphTest, ALevelRunsCopiesBeforeComputeAndDraws) {
    Tracker a = BufferTracker(1);
    Tracker b = BufferTracker(2);
    AddCompute(graph, 1, {{&a, Usage::StorageBufferReadWrite}});
    AddUpload(graph, b);
    graph.End(true, false, kCommandBuffer);

    EXPECT_EQ(graph.LastEndStats().levels, 1u);
    EXPECT_EQ(driver.Kinds().front(), "copy");
}

TEST_F(RenderGraphTest, WithoutReorderingCommandsKeepTheirOrder) {
    Tracker a = BufferTracker(1);
    Tracker b = BufferTracker(2);
    AddCompute(graph, 1, {{&a, Usage::StorageBufferReadWrite}});
    AddUpload(graph, b);
    graph.End(false, false, kCommandBuffer);
    EXPECT_EQ(driver.Kinds().front(), "bind-compute-pipeline");
}

TEST_F(RenderGraphTest, ASynchronizationOrdersEverythingAfterIt) {
    Tracker a = BufferTracker(1);
    Tracker b = BufferTracker(2);
    AddCompute(graph, 1, {{&a, Usage::StorageBufferReadWrite}});
    graph.AddSynchronization();
    AddCompute(graph, 2, {{&b, Usage::StorageBufferReadWrite}});
    graph.End(true, false, kCommandBuffer);
    EXPECT_EQ(graph.LastEndStats().levels, 2u);
}

TEST_F(RenderGraphTest, TexturesMoveThroughTheLayoutsTheirUsesNeed) {
    Tracker color = TextureTracker(5);
    const RenderPassClearValue clear{};
    graph.AddDrawListBegin(DriverRenderPassId{3}, DriverFramebufferId{4}, {0, 0, {64, 64}},
                           {&clear, 1}, PipelineStages::ColorAttachmentOutput);
    graph.AddDrawListUsage(&color, Usage::AttachmentColorReadWrite);
    graph.AddDrawListDraw(3, 1);
    graph.AddDrawListEnd();
    graph.AddTextureGetData(color.textureDriverId, &color, DriverBufferId{77}, LayerRegion(64, 64));
    graph.End(true, false, kCommandBuffer);

    const std::vector<RecordedBarrier> barriers = driver.Barriers();
    ASSERT_EQ(barriers.size(), 2u);
    ASSERT_EQ(barriers[0].textures.size(), 1u);
    EXPECT_EQ(barriers[0].textures[0].prevLayout, TextureLayout::Undefined);
    EXPECT_EQ(barriers[0].textures[0].nextLayout, TextureLayout::ColorAttachmentOptimal);
    ASSERT_EQ(barriers[1].textures.size(), 1u);
    EXPECT_EQ(barriers[1].textures[0].prevLayout, TextureLayout::ColorAttachmentOptimal);
    EXPECT_EQ(barriers[1].textures[0].nextLayout, TextureLayout::CopySrcOptimal);
    EXPECT_TRUE(HasAll(barriers[1].srcStages, PipelineStages::ColorAttachmentOutput));
    EXPECT_TRUE(HasAll(barriers[1].dstStages, PipelineStages::Copy));

    const std::vector<std::string> kinds = driver.Kinds();
    const std::vector<std::string> expected{"barrier", "begin-pass", "draw", "end-pass", "barrier",
                                            "copy-texture"};
    EXPECT_EQ(kinds, expected);
}

TEST_F(RenderGraphTest, ATextureKeepsItsLayoutIntoTheNextFrame) {
    Tracker color = TextureTracker(5);
    graph.AddTextureGetData(color.textureDriverId, &color, DriverBufferId{77}, LayerRegion(8, 8));
    graph.End(true, false, kCommandBuffer);
    driver.calls.clear();

    graph.Begin();
    graph.AddTextureGetData(color.textureDriverId, &color, DriverBufferId{77}, LayerRegion(8, 8));
    graph.End(true, false, kCommandBuffer);
    // Same usage as last frame: no transition, and reads need no barrier.
    EXPECT_TRUE(driver.Barriers().empty());
}

TEST_F(RenderGraphTest, LabelsNameTheirLevelAndTheKindOfWork) {
    Tracker a = BufferTracker(1);
    graph.BeginLabel("engine:test_pass", LabelColor{1.0f, 0.0f, 0.0f, 1.0f});
    AddCompute(graph, 1, {{&a, Usage::StorageBufferReadWrite}});
    graph.EndLabel();
    graph.End(true, false, kCommandBuffer);

    std::vector<std::string> labels;
    for (const RecordedCall &call : driver.calls) {
        if (call.kind == "begin-label") {
            labels.push_back(call.label);
        }
    }
    ASSERT_FALSE(labels.empty());
    EXPECT_NE(std::find(labels.begin(), labels.end(), "engine:test_pass (L0) (Compute)"), labels.end());
    std::size_t begins = 0;
    std::size_t ends = 0;
    for (const RecordedCall &call : driver.calls) {
        begins += call.kind == "begin-label";
        ends += call.kind == "end-label";
    }
    EXPECT_EQ(begins, ends);
}

TEST_F(RenderGraphTest, ADriverThatIgnoresBarriersGetsNone) {
    driver.honorsBarriers = false;
    RenderGraph noBarriers{driver};
    noBarriers.Begin();
    Tracker buffer = BufferTracker(1);
    AddUpload(noBarriers, buffer);
    AddCompute(noBarriers, 1, {{&buffer, Usage::StorageBufferRead}});
    noBarriers.End(true, false, kCommandBuffer);
    EXPECT_TRUE(driver.Barriers().empty());
}

TEST_F(RenderGraphTest, AnEmptyFrameRecordsNothing) {
    graph.End(true, false, kCommandBuffer);
    EXPECT_TRUE(driver.calls.empty());
    EXPECT_EQ(graph.LastEndStats().commands, 0u);
}

TEST_F(RenderGraphTest, AChangeOfTextureUsageIsAWriteOnlyWhereTexturesHaveLayouts) {
    // Godot 4.8: a texture read one way and then another changes layout, which orders the second read after the
    // first; a driver without image layouts lets both reads share a level.
    Tracker texture = TextureTracker(5);
    AddCompute(graph, 1, {{&texture, Usage::TextureSample}});
    AddCompute(graph, 2, {{&texture, Usage::StorageImageRead}});
    graph.End(true, false, kCommandBuffer);
    EXPECT_EQ(graph.LastEndStats().levels, 2u);

    driver.texturesRequireLayoutTransitions = false;
    RenderGraph noLayouts{driver};
    noLayouts.Begin();
    Tracker other = TextureTracker(6);
    AddCompute(noLayouts, 1, {{&other, Usage::TextureSample}});
    AddCompute(noLayouts, 2, {{&other, Usage::StorageImageRead}});
    noLayouts.End(true, false, kCommandBuffer);
    EXPECT_EQ(noLayouts.LastEndStats().levels, 1u);
}
