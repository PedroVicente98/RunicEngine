#pragma once
/**************************************************************************/
/*  rendering_device_graph.h                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device_graph.h; rewritten in Runic types.

// The render graph: the device records every command here instead of into a command buffer. Each
// command names the resources it uses and how (a ResourceUsage); the graph links it to the commands
// before it that wrote what it reads or used what it writes, and computes the barrier (stages,
// access, image layouts) the transition needs. At the end of the frame it sorts the commands into
// levels (a command's level is one more than the deepest command it depends on), sorts each level
// by kind so like commands sit together, issues one grouped barrier per level and records the
// commands into the frame's command buffer, opening and closing debug labels around them.
//
// Stage A keeps Godot's algorithm for whole resources: texture slices and partial coverage,
// discardable attachments, secondary command buffers, acceleration structures, timestamps and
// driver callbacks come with the rungs that need them.

#include "Device/DeviceDriver.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Renderer::Detail {

// No command, list node, barrier or label: Godot's -1 in the graph's indices.
inline constexpr std::int32_t kNoGraphIndex = -1;
// A tracker no frame has used yet.
inline constexpr std::int64_t kNoGraphFrame = -1;

class RenderGraph {
  public:
    enum class ResourceUsage : std::uint8_t {
        None,
        CopyFrom,
        CopyTo,
        UniformBufferRead,
        IndirectBufferRead,
        StorageBufferRead,
        StorageBufferReadWrite,
        VertexBufferRead,
        IndexBufferRead,
        TextureSample,
        StorageImageRead,
        StorageImageReadWrite,
        AttachmentColorReadWrite,
        AttachmentDepthStencilReadWrite,
        General,
    };

    // The graph's view of one buffer or texture: how the last command used it and which commands
    // of this frame wrote or read it. The device keeps one per resource.
    struct ResourceTracker {
        std::int64_t commandFrame = kNoGraphFrame;
        PipelineStages previousFrameStages = PipelineStages::None;
        PipelineStages currentFrameStages = PipelineStages::None;
        std::int32_t readCommandListIndex = kNoGraphIndex;
        std::int32_t writeCommandIndex = kNoGraphIndex;
        std::int32_t drawListIndex = kNoGraphIndex;
        ResourceUsage drawListUsage = ResourceUsage::None;
        std::int32_t computeListIndex = kNoGraphIndex;
        ResourceUsage computeListUsage = ResourceUsage::None;
        ResourceUsage usage = ResourceUsage::None;
        BarrierAccess usageAccess = BarrierAccess::None;
        // Runic (EDT-1): the access of this frame's last write (writeCommandIndex's), which every reader carries.
        BarrierAccess writeAccess = BarrierAccess::None;
        DriverBufferId bufferDriverId;
        DriverTextureId textureDriverId;
        bool depth = false; // a texture's aspect

        void ResetIfOutdated(std::int64_t newCommandFrame) {
            if (newCommandFrame != commandFrame) {
                commandFrame = newCommandFrame;
                previousFrameStages = currentFrameStages;
                currentFrameStages = PipelineStages::None;
                readCommandListIndex = kNoGraphIndex;
                writeCommandIndex = kNoGraphIndex;
                drawListIndex = kNoGraphIndex;
                computeListIndex = kNoGraphIndex;
            }
        }
    };

    struct RecordedBufferCopy {
        DriverBufferId source;
        BufferCopyRegion region;
    };
    struct RecordedBufferToTextureCopy {
        DriverBufferId source;
        BufferTextureCopyRegion region;
    };

    // What one End produced, for the device's statistics and the graph's tests.
    struct EndStats {
        std::uint32_t commands = 0;
        std::uint32_t levels = 0;
        std::uint32_t barrierCalls = 0;
    };

    explicit RenderGraph(DeviceDriver &driver);
    ~RenderGraph(); // out of line: the sorted-command type is private to RenderGraph.cpp

    // Starts recording a frame: clears the previous frame's commands. Trackers keep their usage
    // (the layout a texture is in) across frames.
    void Begin();

    void AddBufferCopy(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst,
                       ResourceTracker *dstTracker, const BufferCopyRegion &region);
    void AddBufferGetData(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst,
                          const BufferCopyRegion &region);
    void AddBufferUpdate(DriverBufferId dst, ResourceTracker *dstTracker,
                         std::span<const RecordedBufferCopy> copies);
    void AddTextureUpdate(DriverTextureId dst, ResourceTracker *dstTracker,
                          std::span<const RecordedBufferToTextureCopy> copies);
    void AddTextureGetData(DriverTextureId src, ResourceTracker *srcTracker, DriverBufferId dst,
                           const BufferTextureCopyRegion &region);

    void AddComputeListBegin();
    void AddComputeListBindPipeline(DriverPipelineId pipeline);
    void AddComputeListBindUniformSet(DriverShaderId shader, DriverUniformSetId set,
                                      std::uint32_t setIndex);
    void AddComputeListSetPushConstant(DriverShaderId shader, std::span<const std::byte> data);
    void AddComputeListDispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z);
    void AddComputeListUsage(ResourceTracker *tracker, ResourceUsage usage);
    void AddComputeListEnd();

    // The attachments' trackers join through AddDrawListUsage (a swapchain image has none: its
    // render pass moves it from undefined to presentable).
    void AddDrawListBegin(DriverRenderPassId pass, DriverFramebufferId framebuffer,
                          const PixelRect &region, std::span<const ClearValue> clearValues,
                          PipelineStages stages);
    void AddDrawListBindPipeline(DriverPipelineId pipeline, PipelineStages pipelineStages);
    void AddDrawListBindUniformSet(DriverShaderId shader, DriverUniformSetId set,
                                   std::uint32_t setIndex);
    void AddDrawListBindVertexBuffer(DriverBufferId buffer, std::uint64_t offset);
    void AddDrawListSetPushConstant(DriverShaderId shader, std::span<const std::byte> data);
    void AddDrawListSetViewport(const PixelRect &rect);
    void AddDrawListSetScissor(const PixelRect &rect);
    void AddDrawListDraw(std::uint32_t vertexCount, std::uint32_t instanceCount);
    void AddDrawListBindVertexBuffers(std::span<const DriverBufferId> buffers, std::span<const std::uint64_t> offsets);
    void AddDrawListBindIndexBuffer(DriverBufferId buffer, IndexFormat format, std::uint64_t offset);
    void AddDrawListDrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount, std::uint32_t firstIndex);
    void AddDrawListSetDepthBias(float constantFactor, float slopeFactor);
    void AddDrawListUsage(ResourceTracker *tracker, ResourceUsage usage);
    void AddDrawListEnd();

    // Every later command depends on every earlier one (a full stop in the graph).
    void AddSynchronization();

    void BeginLabel(std::string_view name, const LabelColor &color);
    void EndLabel();

    // Records the frame's commands into commandBuffer. reorder sorts them into levels (off records
    // them in submission order, a barrier before each); fullBarriers makes every barrier a full
    // memory barrier (a debugging aid, as in Godot).
    void End(bool reorder, bool fullBarriers, DriverCommandBufferId commandBuffer);

    const EndStats &LastEndStats() const { return m_LastEndStats; }

  private:
    struct RecordedCommand;
    struct RecordedCommandSort;

    static bool IsWriteUsage(ResourceUsage usage);
    static TextureLayout UsageToImageLayout(ResourceUsage usage);
    static BarrierAccess UsageToAccessBits(ResourceUsage usage);

    std::int32_t AddToCommandList(std::int32_t commandIndex, std::int32_t listIndex);
    void AddAdjacentCommand(std::int32_t previousCommandIndex, std::int32_t commandIndex,
                            RecordedCommand *command);
    RecordedCommand *AllocateCommand(std::uint32_t commandSize, std::int32_t &commandIndex);
    RecordedCommand *CommandAt(std::uint32_t commandIndex);
    std::byte *AllocateInstruction(std::vector<std::byte> &data, std::uint32_t size);
    void AddCommandToGraph(ResourceTracker **trackers, const ResourceUsage *usages,
                           std::uint32_t resourceCount, std::int32_t commandIndex,
                           RecordedCommand *command);
    void AddTextureBarrierToCommand(const ResourceTracker &tracker, BarrierAccess srcAccess,
                                    BarrierAccess dstAccess, ResourceUsage prevUsage,
                                    ResourceUsage nextUsage, RecordedCommand *command);
    void AddBufferBarrierToCommand(DriverBufferId buffer, BarrierAccess srcAccess,
                                   BarrierAccess dstAccess, RecordedCommand *command);

    void RunComputeListCommand(DriverCommandBufferId commandBuffer, const std::byte *data,
                               std::uint32_t size);
    void RunDrawListCommand(DriverCommandBufferId commandBuffer, const std::byte *data,
                            std::uint32_t size);
    void RunRenderCommands(std::int32_t level, const RecordedCommandSort *sorted,
                           std::uint32_t count, DriverCommandBufferId commandBuffer,
                           std::int32_t &currentLabelIndex, std::int32_t &currentLabelLevel);
    void RunLabelCommandChange(DriverCommandBufferId commandBuffer, std::int32_t newLabelIndex,
                               std::int32_t newLevel, bool ignorePreviousValue,
                               bool useLabelForEmpty, const RecordedCommandSort *sorted,
                               std::uint32_t sortedCount, std::int32_t &currentLabelIndex,
                               std::int32_t &currentLabelLevel);
    void BoostPriorityForRenderCommands(RecordedCommandSort *sorted, std::uint32_t count,
                                        std::uint32_t &boostedPriority);
    void GroupBarriersForRenderCommands(DriverCommandBufferId commandBuffer,
                                        const RecordedCommandSort *sorted, std::uint32_t count,
                                        bool fullMemoryBarrier);

    struct CommandListNode {
        std::int32_t commandIndex = kNoGraphIndex;
        std::int32_t nextListIndex = kNoGraphIndex;
    };

    struct InstructionList {
        std::vector<std::byte> data;
        std::vector<ResourceTracker *> trackers;
        std::vector<ResourceUsage> usages;
        PipelineStages stages = PipelineStages::None;
        std::int32_t index = 0;
        void Clear() {
            data.clear();
            trackers.clear();
            usages.clear();
            stages = PipelineStages::None;
        }
    };

    struct DrawInstructionList : InstructionList {
        DriverRenderPassId renderPass;
        DriverFramebufferId framebuffer;
        PixelRect region;
        std::vector<ClearValue> clearValues;
    };

    DeviceDriver &m_Driver;
    bool m_DriverHonorsBarriers = true;
    bool m_DriverTexturesRequireLayoutTransitions = true;

    std::vector<std::byte> m_CommandData;
    std::vector<std::uint32_t> m_CommandDataOffsets;
    std::vector<TextureBarrier> m_CommandTransitionBarriers;
    std::vector<BufferBarrier> m_CommandBufferBarriers;
    std::vector<char> m_CommandLabelChars;
    std::vector<LabelColor> m_CommandLabelColors;
    std::vector<std::uint32_t> m_CommandLabelOffsets;
    std::vector<CommandListNode> m_CommandListNodes;
    std::uint32_t m_CommandCount = 0;
    std::uint32_t m_CommandLabelCount = 0;
    std::int32_t m_CommandLabelIndex = kNoGraphIndex;
    std::int32_t m_CommandSynchronizationIndex = kNoGraphIndex;
    bool m_CommandSynchronizationPending = false;
    std::int64_t m_TrackingFrame = 0;

    DrawInstructionList m_DrawInstructionList;
    InstructionList m_ComputeInstructionList;

    struct BarrierGroup {
        PipelineStages srcStages = PipelineStages::None;
        PipelineStages dstStages = PipelineStages::None;
        MemoryBarrier memoryBarrier;
        std::vector<TextureBarrier> transitionBarriers;
        std::vector<BufferBarrier> bufferBarriers;
    } m_BarrierGroup;

    std::vector<RecordedCommandSort> m_CommandsSorted;
    std::vector<std::int32_t> m_CommandStack;
    std::vector<std::int32_t> m_SortedCommandIndices;
    std::vector<std::uint32_t> m_CommandDegrees;
    EndStats m_LastEndStats;
};

} // namespace Runic::Renderer::Detail
