/**************************************************************************/
/*  rendering_device_graph.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device_graph.cpp; rewritten in Runic types.

#include "Device/RenderGraph.hpp"

#include "Assert.hpp"
#include "Log.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <string>

namespace Runic::Renderer::Detail {

namespace {

// Every access that writes (a previous frame's write is what the next frame's first use waits on).
constexpr std::uint32_t kAnyWriteAccess = static_cast<std::uint32_t>(
    BarrierAccess::ShaderWrite | BarrierAccess::ColorAttachmentWrite | BarrierAccess::DepthStencilAttachmentWrite |
    BarrierAccess::CopyWrite | BarrierAccess::HostWrite | BarrierAccess::MemoryWrite | BarrierAccess::ResolveWrite);

// Commands and instructions sit in byte arrays at 8-byte boundaries, as in Godot (GRAPH_ALIGN).
constexpr std::uint32_t kGraphAlignment = 8;
constexpr std::uint32_t GraphAlign(std::uint32_t value) {
    return (value + kGraphAlignment - 1) & ~(kGraphAlignment - 1);
}

// The label a level gets when its commands have none.
constexpr std::string_view kEmptyLabelName = "Command Graph";
constexpr LabelColor kEmptyLabelColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr std::int32_t kNoLabel = kNoGraphIndex;
constexpr std::int32_t kNoLevel = kNoGraphIndex;
constexpr std::int32_t kFirstCommand = 0;
constexpr std::uint64_t kBufferStart = 0;
constexpr std::uint32_t kOneResource = 1;
constexpr std::uint32_t kNoResources = 0;
constexpr std::uint32_t kOneCommand = 1;
constexpr std::uint32_t kNoCommands = 0;
constexpr std::size_t kOneBarrier = 1;
constexpr std::size_t kOneSet = 1;    // a bind names one uniform set
constexpr std::size_t kOneRect = 1;   // one viewport or scissor
constexpr std::size_t kOneRegion = 1; // a copy command copies one region
constexpr std::uint32_t kOneVertexBuffer = 1;
constexpr std::uint32_t kNoDynamicOffsets = 0; // the device makes no dynamic buffers yet (step 3)
constexpr std::uint32_t kFirstPushConstant = 0;
constexpr std::uint32_t kBaseVertex = 0; // Godot's graph draws from vertex 0 and instance 0
constexpr std::int32_t kVertexOffset = 0;
constexpr std::uint32_t kFirstInstance = 0;
constexpr std::uint32_t kNoIncomingEdges = 0;

// The order of kinds inside a level, Godot's PriorityTable: copies first, then texture work, draws,
// compute.
constexpr std::uint32_t kCopyPriority = 1;
constexpr std::uint32_t kTextureCopyPriority = 2;
constexpr std::uint32_t kDrawPriority = 3;
constexpr std::uint32_t kComputePriority = 4;
constexpr std::uint32_t kBoostedPriority = 0;

enum class ComputeInstructionType : std::uint8_t { BindPipeline, BindUniformSet, SetPushConstant, Dispatch };
enum class DrawInstructionType : std::uint8_t {
    BindPipeline,
    BindUniformSet,
    BindVertexBuffer,
    SetPushConstant,
    SetViewport,
    SetScissor,
    Draw,
    BindVertexBuffers,
    BindIndexBuffer,
    DrawIndexed,
};

template <class Type> struct Instruction {
    Type type;
};

template <class Type> struct BindPipelineInstruction : Instruction<Type> {
    DriverPipelineId pipeline;
};
template <class Type> struct BindUniformSetInstruction : Instruction<Type> {
    DriverShaderId shader;
    DriverUniformSetId set;
    std::uint32_t setIndex = 0;
};
template <class Type> struct SetPushConstantInstruction : Instruction<Type> {
    DriverShaderId shader;
    std::uint32_t size = 0;
    std::byte *Data() { return reinterpret_cast<std::byte *>(this) + sizeof(*this); }
    const std::byte *Data() const { return reinterpret_cast<const std::byte *>(this) + sizeof(*this); }
    // The data as the driver takes it: whole 32-bit words (Godot's push constants are a multiple of 4 bytes).
    std::span<const std::uint32_t> Words() const {
        return {reinterpret_cast<const std::uint32_t *>(Data()), size / sizeof(std::uint32_t)};
    }
};
struct DispatchInstruction : Instruction<ComputeInstructionType> {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;
};
struct BindVertexBufferInstruction : Instruction<DrawInstructionType> {
    DriverBufferId buffer;
    std::uint64_t offset = 0;
};
struct RectInstruction : Instruction<DrawInstructionType> {
    PixelRect rect;
};
struct DrawInstruction : Instruction<DrawInstructionType> {
    std::uint32_t vertexCount = 0;
    std::uint32_t instanceCount = 0;
};
// Followed by count buffer IDs, then count offsets.
struct BindVertexBuffersInstruction : Instruction<DrawInstructionType> {
    std::uint32_t count = 0;
    const DriverBufferId *Buffers() const {
        return reinterpret_cast<const DriverBufferId *>(reinterpret_cast<const std::byte *>(this) + sizeof(*this));
    }
    const std::uint64_t *Offsets() const {
        return reinterpret_cast<const std::uint64_t *>(reinterpret_cast<const std::byte *>(Buffers()) +
                                                       sizeof(DriverBufferId) * count);
    }
};
struct BindIndexBufferInstruction : Instruction<DrawInstructionType> {
    DriverBufferId buffer;
    IndexFormat format = IndexFormat::Uint32;
    std::uint64_t offset = 0;
};
struct DrawIndexedInstruction : Instruction<DrawInstructionType> {
    std::uint32_t indexCount = 0;
    std::uint32_t instanceCount = 0;
    std::uint32_t firstIndex = 0;
};

const char *UsageName(RenderGraph::ResourceUsage usage) {
    using Usage = RenderGraph::ResourceUsage;
    switch (usage) {
    case Usage::None: return "None";
    case Usage::CopyFrom: return "Copy From";
    case Usage::CopyTo: return "Copy To";
    case Usage::UniformBufferRead: return "Uniform Buffer Read";
    case Usage::IndirectBufferRead: return "Indirect Buffer Read";
    case Usage::StorageBufferRead: return "Storage Buffer Read";
    case Usage::StorageBufferReadWrite: return "Storage Buffer Read Write";
    case Usage::VertexBufferRead: return "Vertex Buffer Read";
    case Usage::IndexBufferRead: return "Index Buffer Read";
    case Usage::TextureSample: return "Texture Sample";
    case Usage::StorageImageRead: return "Storage Image Read";
    case Usage::StorageImageReadWrite: return "Storage Image Read Write";
    case Usage::AttachmentColorReadWrite: return "Attachment Color Read Write";
    case Usage::AttachmentDepthStencilReadWrite: return "Attachment Depth Stencil Read Write";
    case Usage::General: return "General";
    }
    return "Unknown";
}

} // namespace

// ---- recorded commands -----------------------------------------------------------------------------

struct RenderGraph::RecordedCommand {
    enum class Type : std::uint8_t {
        None,
        BufferCopy,
        BufferGetData,
        BufferUpdate,
        ComputeList,
        DrawList,
        TextureGetData,
        TextureUpdate,
    };

    Type type = Type::None;
    std::int32_t adjacentCommandListIndex = kNoGraphIndex;
    MemoryAccessBarrier memoryBarrier;
    std::int32_t transitionBarrierIndex = kNoGraphIndex;
    std::int32_t transitionBarrierCount = 0;
    std::int32_t bufferBarrierIndex = kNoGraphIndex;
    std::int32_t bufferBarrierCount = 0;
    std::int32_t labelIndex = kNoGraphIndex;
    PipelineStages previousStages = PipelineStages::None;
    PipelineStages nextStages = PipelineStages::None;
    PipelineStages selfStages = PipelineStages::None;
};

struct RenderGraph::RecordedCommandSort {
    std::uint32_t level = 0;
    std::uint32_t priority = 0;
    std::int32_t index = kNoGraphIndex;

    bool operator<(const RecordedCommandSort &other) const {
        if (level != other.level) {
            return level < other.level;
        }
        if (priority != other.priority) {
            return priority < other.priority;
        }
        return index < other.index;
    }
};

namespace {

struct RecordedBufferCopyCommand {
    DriverBufferId source;
    DriverBufferId destination;
    BufferCopyRegion region;
};

struct RecordedBufferUpdateCommand {
    DriverBufferId destination;
    std::uint32_t copiesCount = 0;
};

struct RecordedListCommand {
    std::uint32_t instructionDataSize = 0;
};

struct RecordedDrawListCommand {
    std::uint32_t instructionDataSize = 0;
    DriverRenderPassId renderPass;
    DriverFramebufferId framebuffer;
    PixelRect region;
    std::uint32_t clearValuesCount = 0;
};

struct RecordedTextureUpdateCommand {
    DriverTextureId to;
    std::uint32_t copiesCount = 0;
};

struct RecordedTextureGetDataCommand {
    DriverTextureId from;
    DriverBufferId to;
    BufferTextureCopyRegion region;
};

} // namespace

// ---- usages ----------------------------------------------------------------------------------------

bool RenderGraph::IsWriteUsage(ResourceUsage usage) {
    switch (usage) {
    case ResourceUsage::CopyFrom:
    case ResourceUsage::UniformBufferRead:
    case ResourceUsage::IndirectBufferRead:
    case ResourceUsage::StorageBufferRead:
    case ResourceUsage::VertexBufferRead:
    case ResourceUsage::IndexBufferRead:
    case ResourceUsage::TextureSample:
    case ResourceUsage::StorageImageRead:
        return false;
    case ResourceUsage::CopyTo:
    case ResourceUsage::StorageBufferReadWrite:
    case ResourceUsage::StorageImageReadWrite:
    case ResourceUsage::AttachmentColorReadWrite:
    case ResourceUsage::AttachmentDepthStencilReadWrite:
    case ResourceUsage::General:
        return true;
    case ResourceUsage::None:
        break;
    }
    RUNIC_ASSERT_MSG(false, "Invalid resource tracker usage.");
    return false;
}

TextureLayout RenderGraph::UsageToImageLayout(ResourceUsage usage) {
    switch (usage) {
    case ResourceUsage::CopyFrom: return TextureLayout::CopySrcOptimal;
    case ResourceUsage::CopyTo: return TextureLayout::CopyDstOptimal;
    case ResourceUsage::TextureSample: return TextureLayout::ShaderReadOnlyOptimal;
    case ResourceUsage::StorageImageRead:
    case ResourceUsage::StorageImageReadWrite: return TextureLayout::StorageOptimal;
    case ResourceUsage::AttachmentColorReadWrite: return TextureLayout::ColorAttachmentOptimal;
    case ResourceUsage::AttachmentDepthStencilReadWrite: return TextureLayout::DepthStencilAttachmentOptimal;
    case ResourceUsage::General: return TextureLayout::General;
    case ResourceUsage::None: return TextureLayout::Undefined;
    default: break;
    }
    RUNIC_ASSERT_MSG(false, "Invalid resource tracker usage or not an image usage.");
    return TextureLayout::Undefined;
}

BarrierAccess RenderGraph::UsageToAccessBits(ResourceUsage usage) {
    switch (usage) {
    case ResourceUsage::None: return BarrierAccess::None;
    case ResourceUsage::CopyFrom: return BarrierAccess::CopyRead;
    case ResourceUsage::CopyTo: return BarrierAccess::CopyWrite;
    case ResourceUsage::UniformBufferRead: return BarrierAccess::UniformRead;
    case ResourceUsage::IndirectBufferRead: return BarrierAccess::IndirectCommandRead;
    case ResourceUsage::StorageBufferRead:
    case ResourceUsage::StorageImageRead:
    case ResourceUsage::TextureSample: return BarrierAccess::ShaderRead;
    case ResourceUsage::StorageBufferReadWrite:
    case ResourceUsage::StorageImageReadWrite: return BarrierAccess::ShaderRead | BarrierAccess::ShaderWrite;
    case ResourceUsage::VertexBufferRead: return BarrierAccess::VertexAttributeRead;
    case ResourceUsage::IndexBufferRead: return BarrierAccess::IndexRead;
    case ResourceUsage::AttachmentColorReadWrite:
        return BarrierAccess::ColorAttachmentRead | BarrierAccess::ColorAttachmentWrite;
    case ResourceUsage::AttachmentDepthStencilReadWrite:
        return BarrierAccess::DepthStencilAttachmentRead | BarrierAccess::DepthStencilAttachmentWrite;
    case ResourceUsage::General: return BarrierAccess::MemoryRead | BarrierAccess::MemoryWrite;
    }
    RUNIC_ASSERT_MSG(false, "Invalid usage.");
    return BarrierAccess::None;
}

// ---- recording -------------------------------------------------------------------------------------

RenderGraph::~RenderGraph() = default;

RenderGraph::RenderGraph(DeviceDriver &driver)
    : m_Driver(driver), m_DriverHonorsBarriers(driver.ApiTraitGet(ApiTrait::HonorsPipelineBarriers) != 0),
      m_DriverTexturesRequireLayoutTransitions(driver.ApiTraitGet(ApiTrait::TexturesRequireLayoutTransitions) != 0) {}

void RenderGraph::Begin() {
    m_CommandData.clear();
    m_CommandDataOffsets.clear();
    m_CommandTransitionBarriers.clear();
    m_CommandBufferBarriers.clear();
    m_CommandLabelChars.clear();
    m_CommandLabelColors.clear();
    m_CommandLabelOffsets.clear();
    m_CommandListNodes.clear();
    m_CommandCount = 0;
    m_CommandLabelCount = 0;
    m_CommandSynchronizationIndex = kNoGraphIndex;
    m_CommandSynchronizationPending = false;
    m_CommandLabelIndex = kNoGraphIndex;
    m_DrawInstructionList.index = 0;
    m_ComputeInstructionList.index = 0;
    m_TrackingFrame++;
}

std::int32_t RenderGraph::AddToCommandList(std::int32_t commandIndex, std::int32_t listIndex) {
    const auto nextIndex = static_cast<std::int32_t>(m_CommandListNodes.size());
    m_CommandListNodes.push_back({commandIndex, listIndex});
    return nextIndex;
}

RenderGraph::RecordedCommand *RenderGraph::CommandAt(std::uint32_t commandIndex) {
    return std::launder(reinterpret_cast<RecordedCommand *>(&m_CommandData[m_CommandDataOffsets[commandIndex]]));
}

void RenderGraph::AddAdjacentCommand(std::int32_t previousCommandIndex, std::int32_t commandIndex,
                                     RecordedCommand *command) {
    RecordedCommand &previous = *CommandAt(static_cast<std::uint32_t>(previousCommandIndex));
    previous.adjacentCommandListIndex = AddToCommandList(commandIndex, previous.adjacentCommandListIndex);
    previous.nextStages = previous.nextStages | command->selfStages;
    command->previousStages = command->previousStages | previous.selfStages;
}

RenderGraph::RecordedCommand *RenderGraph::AllocateCommand(std::uint32_t commandSize, std::int32_t &commandIndex) {
    const std::uint32_t offset = GraphAlign(static_cast<std::uint32_t>(m_CommandData.size()));
    m_CommandDataOffsets.push_back(offset);
    m_CommandData.resize(offset + commandSize);
    commandIndex = static_cast<std::int32_t>(m_CommandCount++);
    return new (&m_CommandData[offset]) RecordedCommand();
}

std::byte *RenderGraph::AllocateInstruction(std::vector<std::byte> &data, std::uint32_t size) {
    const std::uint32_t offset = static_cast<std::uint32_t>(data.size());
    data.resize(offset + GraphAlign(size));
    return &data[offset];
}

void RenderGraph::AddTextureBarrierToCommand(const ResourceTracker &tracker, BarrierAccess srcAccess,
                                             BarrierAccess dstAccess, ResourceUsage prevUsage,
                                             ResourceUsage nextUsage, RecordedCommand *command) {
    if (!m_DriverHonorsBarriers) {
        return;
    }
    if (command->transitionBarrierIndex < 0) {
        command->transitionBarrierIndex = static_cast<std::int32_t>(m_CommandTransitionBarriers.size());
    }
    TextureBarrier barrier;
    barrier.texture = tracker.textureDriverId;
    barrier.srcAccess = srcAccess;
    barrier.dstAccess = dstAccess;
    barrier.prevLayout = UsageToImageLayout(prevUsage);
    barrier.nextLayout = UsageToImageLayout(nextUsage);
    barrier.subresources = tracker.textureSubresources;
    m_CommandTransitionBarriers.push_back(barrier);
    command->transitionBarrierCount++;
}

void RenderGraph::AddBufferBarrierToCommand(DriverBufferId buffer, BarrierAccess srcAccess,
                                            BarrierAccess dstAccess, RecordedCommand *command) {
    if (!m_DriverHonorsBarriers) {
        return;
    }
    if (command->bufferBarrierIndex < 0) {
        command->bufferBarrierIndex = static_cast<std::int32_t>(m_CommandBufferBarriers.size());
    }
    m_CommandBufferBarriers.push_back({buffer, srcAccess, dstAccess, kBufferStart, kBufferWholeSize});
    command->bufferBarrierCount++;
}

void RenderGraph::AddCommandToGraph(ResourceTracker **trackers, const ResourceUsage *usages,
                                    std::uint32_t resourceCount, std::int32_t commandIndex,
                                    RecordedCommand *command) {
    // A command that has no dependencies runs at the earliest level; the stages it waits on and the
    // stages that wait on it grow as dependencies are found.
    command->nextStages = command->selfStages;
    if (m_CommandLabelIndex >= 0) {
        command->labelIndex = m_CommandLabelIndex;
    }

    if (m_CommandSynchronizationPending) {
        // Every command recorded so far must finish before this one.
        for (std::int32_t i = std::max(m_CommandSynchronizationIndex, kFirstCommand); i < commandIndex; i++) {
            AddAdjacentCommand(i, commandIndex, command);
        }
        m_CommandSynchronizationIndex = commandIndex;
        m_CommandSynchronizationPending = false;
    } else if (m_CommandSynchronizationIndex >= 0) {
        AddAdjacentCommand(m_CommandSynchronizationIndex, commandIndex, command);
    }

    for (std::uint32_t i = 0; i < resourceCount; i++) {
        ResourceTracker *tracker = trackers[i];
        RUNIC_ASSERT(tracker != nullptr);
        tracker->ResetIfOutdated(m_TrackingFrame);

        const ResourceUsage newUsage = usages[i];
        bool writeUsage = IsWriteUsage(newUsage);
        const BarrierAccess newAccess = UsageToAccessBits(newUsage);
        const bool differentUsage = tracker->usage != newUsage;
        const bool writeUsageAfterWrite = writeUsage && tracker->writeCommandIndex >= 0;

        if (differentUsage || writeUsageAfterWrite) {
            // A barrier is needed: a change of usage (an image changes layout), or one write after
            // another.
            if (tracker->textureDriverId) {
                if (tracker->usageAccess == BarrierAccess::None) {
                    tracker->usageAccess = BarrierAccess::MemoryWrite;
                }
                AddTextureBarrierToCommand(*tracker, tracker->usageAccess, newAccess, tracker->usage,
                                           newUsage, command);
            } else if (tracker->bufferDriverId) {
                // Runic: a buffer nothing has touched yet (no access) has nothing to wait for.
                if (tracker->usageAccess != BarrierAccess::None) {
                    AddBufferBarrierToCommand(tracker->bufferDriverId, tracker->usageAccess, newAccess, command);
                    command->memoryBarrier.srcAccess = command->memoryBarrier.srcAccess | tracker->usageAccess;
                    command->memoryBarrier.dstAccess = command->memoryBarrier.dstAccess | newAccess;
                }
            } else {
                RUNIC_ASSERT_MSG(false, "Resource tracker does not contain a valid buffer or texture ID.");
            }
        }

        // Runic (EDT-1): the barrier above waits on the access before this one: for a read after another read, that
        // read, or nothing when the usage is the same, since the first reader after the write carried the write's
        // barrier. But levels sort commands by their dependencies alone: a later reader that depends on less (here
        // only on the write) sorts into an earlier level than that first reader, ahead of its barrier. So every
        // reader of this frame's write carries the write's memory dependency itself; readers sorting into the same
        // level share one barrier, as before. Godot 4.8's graph has the same gap.
        if (!writeUsage && tracker->writeCommandIndex >= 0 && tracker->writeAccess != BarrierAccess::None) {
            command->memoryBarrier.srcAccess = command->memoryBarrier.srcAccess | tracker->writeAccess;
            command->memoryBarrier.dstAccess = command->memoryBarrier.dstAccess | newAccess;
        }

        // Always update the access of the tracker according to the latest usage.
        const BarrierAccess previousAccess = tracker->usageAccess;
        tracker->usageAccess = newAccess;

        // Always accumulate the stages of the tracker with the commands that use it.
        tracker->currentFrameStages = tracker->currentFrameStages | command->selfStages;
        if (tracker->previousFrameStages != PipelineStages::None) {
            // The first command to use this resource in a frame waits on the stages that used it in
            // the previous frame.
            command->previousStages = command->previousStages | tracker->previousFrameStages;
            tracker->previousFrameStages = PipelineStages::None;
            // Runic (REN-4): and on the previous frame's write, when its last access wrote. The frames are separate
            // submissions, and only a memory dependency orders a write in one before an access in the other (the
            // write-after-write check above only sees this frame's writes); Godot gives the buffers it rewrites
            // every frame a copy per frame instead, which Stage A's do not have yet.
            if ((static_cast<std::uint32_t>(previousAccess) & kAnyWriteAccess) != 0) {
                command->memoryBarrier.srcAccess = command->memoryBarrier.srcAccess | previousAccess;
                command->memoryBarrier.dstAccess = command->memoryBarrier.dstAccess | newAccess;
            }
        }

        if (differentUsage) {
            // Even a read is a write when an image changes layout; not if the driver has no image layouts (4.8).
            writeUsage =
                writeUsage || (m_DriverTexturesRequireLayoutTransitions && static_cast<bool>(tracker->textureDriverId));
            tracker->usage = newUsage;
        }

        if (tracker->writeCommandIndex >= 0) {
            if (tracker->writeCommandIndex == commandIndex) {
                RUNIC_LOG_ERROR("RUNIC: render graph: command can't have itself as a dependency");
            } else {
                AddAdjacentCommand(tracker->writeCommandIndex, commandIndex, command);
            }
        }

        if (writeUsage) {
            tracker->writeCommandIndex = commandIndex;
            tracker->writeAccess = newAccess;
            // Every command that read the resource before must finish before this write.
            std::int32_t readListIndex = tracker->readCommandListIndex;
            while (readListIndex >= 0) {
                const CommandListNode node = m_CommandListNodes[static_cast<std::size_t>(readListIndex)];
                if (node.commandIndex != commandIndex) {
                    AddAdjacentCommand(node.commandIndex, commandIndex, command);
                }
                readListIndex = node.nextListIndex;
            }
            tracker->readCommandListIndex = kNoGraphIndex;
        } else {
            tracker->readCommandListIndex = AddToCommandList(commandIndex, tracker->readCommandListIndex);
        }
    }
}

// ---- commands -------------------------------------------------------------------------------------

namespace {

// A command's payload follows its RecordedCommand header; trailing data follows the payload.
template <class Payload, class Header> Payload *PayloadOf(Header *, std::byte *commandBytes) {
    return reinterpret_cast<Payload *>(commandBytes + GraphAlign(sizeof(Header)));
}

} // namespace

void RenderGraph::AddBufferCopy(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst,
                                ResourceTracker *dstTracker, const BufferCopyRegion &region) {
    RUNIC_ASSERT(dstTracker != nullptr);
    std::int32_t index = 0;
    const std::uint32_t size = GraphAlign(sizeof(RecordedCommand)) + sizeof(RecordedBufferCopyCommand);
    RecordedCommand *command = AllocateCommand(size, index);
    command->type = RecordedCommand::Type::BufferCopy;
    command->selfStages = PipelineStages::Copy;
    new (PayloadOf<RecordedBufferCopyCommand>(command, reinterpret_cast<std::byte *>(command)))
        RecordedBufferCopyCommand{src, dst, region};
    ResourceTracker *trackers[] = {dstTracker, srcTracker};
    const ResourceUsage usages[] = {ResourceUsage::CopyTo, ResourceUsage::CopyFrom};
    AddCommandToGraph(trackers, usages, srcTracker != nullptr ? 2 : 1, index, command);
}

void RenderGraph::AddBufferGetData(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst,
                                   const BufferCopyRegion &region) {
    std::int32_t index = 0;
    const std::uint32_t size = GraphAlign(sizeof(RecordedCommand)) + sizeof(RecordedBufferCopyCommand);
    RecordedCommand *command = AllocateCommand(size, index);
    command->type = RecordedCommand::Type::BufferGetData;
    command->selfStages = PipelineStages::Copy;
    new (PayloadOf<RecordedBufferCopyCommand>(command, reinterpret_cast<std::byte *>(command)))
        RecordedBufferCopyCommand{src, dst, region};
    if (srcTracker != nullptr) {
        const ResourceUsage usage = ResourceUsage::CopyFrom;
        AddCommandToGraph(&srcTracker, &usage, kOneResource, index, command);
    } else {
        AddCommandToGraph(nullptr, nullptr, kNoResources, index, command);
    }
}

void RenderGraph::AddBufferUpdate(DriverBufferId dst, ResourceTracker *dstTracker,
                                  std::span<const RecordedBufferCopy> copies) {
    RUNIC_ASSERT(dstTracker != nullptr);
    std::int32_t index = 0;
    const std::uint32_t payloadSize = GraphAlign(sizeof(RecordedBufferUpdateCommand));
    const std::uint32_t size = GraphAlign(sizeof(RecordedCommand)) + payloadSize +
                               static_cast<std::uint32_t>(copies.size_bytes());
    RecordedCommand *command = AllocateCommand(size, index);
    command->type = RecordedCommand::Type::BufferUpdate;
    command->selfStages = PipelineStages::Copy;
    auto *payload = new (PayloadOf<RecordedBufferUpdateCommand>(command, reinterpret_cast<std::byte *>(command)))
        RecordedBufferUpdateCommand{dst, static_cast<std::uint32_t>(copies.size())};
    std::memcpy(reinterpret_cast<std::byte *>(payload) + payloadSize, copies.data(), copies.size_bytes());
    const ResourceUsage usage = ResourceUsage::CopyTo;
    AddCommandToGraph(&dstTracker, &usage, kOneResource, index, command);
}

void RenderGraph::AddTextureGetData(DriverTextureId src, ResourceTracker *srcTracker, DriverBufferId dst,
                                    const BufferTextureCopyRegion &region) {
    RUNIC_ASSERT(srcTracker != nullptr);
    std::int32_t index = 0;
    const std::uint32_t size = GraphAlign(sizeof(RecordedCommand)) + sizeof(RecordedTextureGetDataCommand);
    RecordedCommand *command = AllocateCommand(size, index);
    command->type = RecordedCommand::Type::TextureGetData;
    command->selfStages = PipelineStages::Copy;
    new (PayloadOf<RecordedTextureGetDataCommand>(command, reinterpret_cast<std::byte *>(command)))
        RecordedTextureGetDataCommand{src, dst, region};
    const ResourceUsage usage = ResourceUsage::CopyFrom;
    AddCommandToGraph(&srcTracker, &usage, kOneResource, index, command);
}

void RenderGraph::AddTextureUpdate(DriverTextureId dst, ResourceTracker *dstTracker,
                                   std::span<const RecordedBufferToTextureCopy> copies) {
    RUNIC_ASSERT(dstTracker != nullptr);
    std::int32_t index = 0;
    const std::uint32_t payloadSize = GraphAlign(sizeof(RecordedTextureUpdateCommand));
    const std::uint32_t size =
        GraphAlign(sizeof(RecordedCommand)) + payloadSize + static_cast<std::uint32_t>(copies.size_bytes());
    RecordedCommand *command = AllocateCommand(size, index);
    command->type = RecordedCommand::Type::TextureUpdate;
    command->selfStages = PipelineStages::Copy;
    auto *payload = new (PayloadOf<RecordedTextureUpdateCommand>(command, reinterpret_cast<std::byte *>(command)))
        RecordedTextureUpdateCommand{dst, static_cast<std::uint32_t>(copies.size())};
    std::memcpy(reinterpret_cast<std::byte *>(payload) + payloadSize, copies.data(), copies.size_bytes());
    const ResourceUsage usage = ResourceUsage::CopyTo;
    AddCommandToGraph(&dstTracker, &usage, kOneResource, index, command);
}

// ---- compute lists ----

void RenderGraph::AddComputeListBegin() {
    m_ComputeInstructionList.Clear();
    m_ComputeInstructionList.index++;
}

void RenderGraph::AddComputeListBindPipeline(DriverPipelineId pipeline) {
    using I = BindPipelineInstruction<ComputeInstructionType>;
    new (AllocateInstruction(m_ComputeInstructionList.data, sizeof(I))) I{{ComputeInstructionType::BindPipeline}, pipeline};
    m_ComputeInstructionList.stages = m_ComputeInstructionList.stages | PipelineStages::ComputeShader;
}

void RenderGraph::AddComputeListBindUniformSet(DriverShaderId shader, DriverUniformSetId set,
                                               std::uint32_t setIndex) {
    using I = BindUniformSetInstruction<ComputeInstructionType>;
    new (AllocateInstruction(m_ComputeInstructionList.data, sizeof(I)))
        I{{ComputeInstructionType::BindUniformSet}, shader, set, setIndex};
}

void RenderGraph::AddComputeListSetPushConstant(DriverShaderId shader, std::span<const std::byte> data) {
    using I = SetPushConstantInstruction<ComputeInstructionType>;
    auto *instruction = new (AllocateInstruction(m_ComputeInstructionList.data,
                                                 static_cast<std::uint32_t>(sizeof(I) + data.size())))
        I{{ComputeInstructionType::SetPushConstant}, shader, static_cast<std::uint32_t>(data.size())};
    std::memcpy(instruction->Data(), data.data(), data.size());
}

void RenderGraph::AddComputeListDispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    new (AllocateInstruction(m_ComputeInstructionList.data, sizeof(DispatchInstruction)))
        DispatchInstruction{{ComputeInstructionType::Dispatch}, x, y, z};
}

void RenderGraph::AddComputeListUsage(ResourceTracker *tracker, ResourceUsage usage) {
    RUNIC_ASSERT(tracker != nullptr);
    tracker->ResetIfOutdated(m_TrackingFrame);
    if (tracker->computeListIndex != m_ComputeInstructionList.index) {
        m_ComputeInstructionList.trackers.push_back(tracker);
        m_ComputeInstructionList.usages.push_back(usage);
        tracker->computeListIndex = m_ComputeInstructionList.index;
        tracker->computeListUsage = usage;
    } else if (tracker->computeListUsage != usage) {
        RUNIC_LOG_ERROR("RUNIC: render graph: a resource can't have more than one type of usage in the same compute list ({} and {})",
                        UsageName(tracker->computeListUsage), UsageName(usage));
    }
}

void RenderGraph::AddComputeListEnd() {
    std::int32_t index = 0;
    const auto dataSize = static_cast<std::uint32_t>(m_ComputeInstructionList.data.size());
    const std::uint32_t payloadSize = GraphAlign(sizeof(RecordedListCommand));
    RecordedCommand *command = AllocateCommand(GraphAlign(sizeof(RecordedCommand)) + payloadSize + dataSize, index);
    command->type = RecordedCommand::Type::ComputeList;
    command->selfStages = m_ComputeInstructionList.stages;
    auto *payload = new (PayloadOf<RecordedListCommand>(command, reinterpret_cast<std::byte *>(command)))
        RecordedListCommand{dataSize};
    std::memcpy(reinterpret_cast<std::byte *>(payload) + payloadSize, m_ComputeInstructionList.data.data(), dataSize);
    AddCommandToGraph(m_ComputeInstructionList.trackers.data(), m_ComputeInstructionList.usages.data(),
                      static_cast<std::uint32_t>(m_ComputeInstructionList.trackers.size()), index, command);
}

// ---- draw lists ----

void RenderGraph::AddDrawListBegin(DriverRenderPassId pass, DriverFramebufferId framebuffer, const PixelRect &region,
                                   std::span<const RenderPassClearValue> clearValues, PipelineStages stages) {
    m_DrawInstructionList.Clear();
    m_DrawInstructionList.index++;
    m_DrawInstructionList.renderPass = pass;
    m_DrawInstructionList.framebuffer = framebuffer;
    m_DrawInstructionList.region = region;
    m_DrawInstructionList.stages = stages;
    m_DrawInstructionList.clearValues.assign(clearValues.begin(), clearValues.end());
}

void RenderGraph::AddDrawListBindPipeline(DriverPipelineId pipeline, PipelineStages pipelineStages) {
    using I = BindPipelineInstruction<DrawInstructionType>;
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(I))) I{{DrawInstructionType::BindPipeline}, pipeline};
    m_DrawInstructionList.stages = m_DrawInstructionList.stages | pipelineStages;
}

void RenderGraph::AddDrawListBindUniformSet(DriverShaderId shader, DriverUniformSetId set, std::uint32_t setIndex) {
    using I = BindUniformSetInstruction<DrawInstructionType>;
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(I)))
        I{{DrawInstructionType::BindUniformSet}, shader, set, setIndex};
}

void RenderGraph::AddDrawListBindVertexBuffer(DriverBufferId buffer, std::uint64_t offset) {
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(BindVertexBufferInstruction)))
        BindVertexBufferInstruction{{DrawInstructionType::BindVertexBuffer}, buffer, offset};
}

void RenderGraph::AddDrawListSetPushConstant(DriverShaderId shader, std::span<const std::byte> data) {
    using I = SetPushConstantInstruction<DrawInstructionType>;
    auto *instruction = new (AllocateInstruction(m_DrawInstructionList.data,
                                                 static_cast<std::uint32_t>(sizeof(I) + data.size())))
        I{{DrawInstructionType::SetPushConstant}, shader, static_cast<std::uint32_t>(data.size())};
    std::memcpy(instruction->Data(), data.data(), data.size());
}

void RenderGraph::AddDrawListSetViewport(const PixelRect &rect) {
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(RectInstruction)))
        RectInstruction{{DrawInstructionType::SetViewport}, rect};
}

void RenderGraph::AddDrawListSetScissor(const PixelRect &rect) {
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(RectInstruction)))
        RectInstruction{{DrawInstructionType::SetScissor}, rect};
}

void RenderGraph::AddDrawListDraw(std::uint32_t vertexCount, std::uint32_t instanceCount) {
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(DrawInstruction)))
        DrawInstruction{{DrawInstructionType::Draw}, vertexCount, instanceCount};
}

void RenderGraph::AddDrawListBindVertexBuffers(std::span<const DriverBufferId> buffers,
                                               std::span<const std::uint64_t> offsets) {
    RUNIC_ASSERT(buffers.size() == offsets.size());
    const auto size =
        static_cast<std::uint32_t>(sizeof(BindVertexBuffersInstruction) + buffers.size_bytes() + offsets.size_bytes());
    std::byte *bytes = AllocateInstruction(m_DrawInstructionList.data, size);
    auto *instruction = new (bytes) BindVertexBuffersInstruction{{DrawInstructionType::BindVertexBuffers},
                                                                 static_cast<std::uint32_t>(buffers.size())};
    std::byte *trailing = bytes + sizeof(*instruction);
    std::memcpy(trailing, buffers.data(), buffers.size_bytes());
    std::memcpy(trailing + buffers.size_bytes(), offsets.data(), offsets.size_bytes());
}

void RenderGraph::AddDrawListBindIndexBuffer(DriverBufferId buffer, IndexFormat format, std::uint64_t offset) {
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(BindIndexBufferInstruction)))
        BindIndexBufferInstruction{{DrawInstructionType::BindIndexBuffer}, buffer, format, offset};
}

void RenderGraph::AddDrawListDrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount,
                                         std::uint32_t firstIndex) {
    new (AllocateInstruction(m_DrawInstructionList.data, sizeof(DrawIndexedInstruction)))
        DrawIndexedInstruction{{DrawInstructionType::DrawIndexed}, indexCount, instanceCount, firstIndex};
}

void RenderGraph::AddDrawListUsage(ResourceTracker *tracker, ResourceUsage usage) {
    RUNIC_ASSERT(tracker != nullptr);
    tracker->ResetIfOutdated(m_TrackingFrame);
    if (tracker->drawListIndex != m_DrawInstructionList.index) {
        m_DrawInstructionList.trackers.push_back(tracker);
        m_DrawInstructionList.usages.push_back(usage);
        tracker->drawListIndex = m_DrawInstructionList.index;
        tracker->drawListUsage = usage;
    } else if (tracker->drawListUsage != usage) {
        RUNIC_LOG_ERROR("RUNIC: render graph: a resource can't have more than one type of usage in the same draw list ({} and {})",
                        UsageName(tracker->drawListUsage), UsageName(usage));
    }
}

void RenderGraph::AddDrawListEnd() {
    std::int32_t index = 0;
    const auto clearSize =
        static_cast<std::uint32_t>(m_DrawInstructionList.clearValues.size() * sizeof(RenderPassClearValue));
    const auto dataSize = static_cast<std::uint32_t>(m_DrawInstructionList.data.size());
    const std::uint32_t payloadSize = GraphAlign(sizeof(RecordedDrawListCommand));
    const std::uint32_t size = GraphAlign(sizeof(RecordedCommand)) + payloadSize + GraphAlign(clearSize) + dataSize;
    RecordedCommand *command = AllocateCommand(size, index);
    command->type = RecordedCommand::Type::DrawList;
    command->selfStages = m_DrawInstructionList.stages;
    auto *payload = new (PayloadOf<RecordedDrawListCommand>(command, reinterpret_cast<std::byte *>(command)))
        RecordedDrawListCommand{dataSize, m_DrawInstructionList.renderPass, m_DrawInstructionList.framebuffer,
                                m_DrawInstructionList.region,
                                static_cast<std::uint32_t>(m_DrawInstructionList.clearValues.size())};
    std::byte *trailing = reinterpret_cast<std::byte *>(payload) + payloadSize;
    std::memcpy(trailing, m_DrawInstructionList.clearValues.data(), clearSize);
    std::memcpy(trailing + GraphAlign(clearSize), m_DrawInstructionList.data.data(), dataSize);
    AddCommandToGraph(m_DrawInstructionList.trackers.data(), m_DrawInstructionList.usages.data(),
                      static_cast<std::uint32_t>(m_DrawInstructionList.trackers.size()), index, command);
}

void RenderGraph::AddSynchronization() {
    // Synchronization is only acknowledged if commands have been recorded on the graph already.
    if (m_CommandCount > 0) {
        m_CommandSynchronizationPending = true;
    }
}

void RenderGraph::BeginLabel(std::string_view name, const LabelColor &color) {
    const auto offset = static_cast<std::uint32_t>(m_CommandLabelChars.size());
    m_CommandLabelChars.insert(m_CommandLabelChars.end(), name.begin(), name.end());
    m_CommandLabelChars.push_back('\0');
    m_CommandLabelColors.push_back(color);
    m_CommandLabelOffsets.push_back(offset);
    m_CommandLabelIndex = static_cast<std::int32_t>(m_CommandLabelCount);
    m_CommandLabelCount++;
}

void RenderGraph::EndLabel() { m_CommandLabelIndex = kNoGraphIndex; }

// ---- running the graph ----------------------------------------------------------------------------

void RenderGraph::RunComputeListCommand(DriverCommandBufferId commandBuffer, const std::byte *data,
                                        std::uint32_t size) {
    std::uint32_t cursor = 0;
    while (cursor < size) {
        const auto *instruction = reinterpret_cast<const Instruction<ComputeInstructionType> *>(data + cursor);
        switch (instruction->type) {
        case ComputeInstructionType::BindPipeline: {
            const auto *bind = reinterpret_cast<const BindPipelineInstruction<ComputeInstructionType> *>(instruction);
            m_Driver.CommandBindComputePipeline(commandBuffer, bind->pipeline);
            cursor += sizeof(*bind);
        } break;
        case ComputeInstructionType::BindUniformSet: {
            const auto *bind = reinterpret_cast<const BindUniformSetInstruction<ComputeInstructionType> *>(instruction);
            m_Driver.CommandBindComputeUniformSets(commandBuffer, {&bind->set, kOneSet}, bind->shader, bind->setIndex,
                                                   kOneSet, kNoDynamicOffsets);
            cursor += sizeof(*bind);
        } break;
        case ComputeInstructionType::SetPushConstant: {
            const auto *push = reinterpret_cast<const SetPushConstantInstruction<ComputeInstructionType> *>(instruction);
            m_Driver.CommandBindPushConstants(commandBuffer, push->shader, kFirstPushConstant, push->Words());
            cursor += sizeof(*push) + push->size;
        } break;
        case ComputeInstructionType::Dispatch: {
            const auto *dispatch = reinterpret_cast<const DispatchInstruction *>(instruction);
            m_Driver.CommandComputeDispatch(commandBuffer, dispatch->x, dispatch->y, dispatch->z);
            cursor += sizeof(*dispatch);
        } break;
        }
        cursor = GraphAlign(cursor);
    }
}

void RenderGraph::RunDrawListCommand(DriverCommandBufferId commandBuffer, const std::byte *data, std::uint32_t size) {
    std::uint32_t cursor = 0;
    while (cursor < size) {
        const auto *instruction = reinterpret_cast<const Instruction<DrawInstructionType> *>(data + cursor);
        switch (instruction->type) {
        case DrawInstructionType::BindPipeline: {
            const auto *bind = reinterpret_cast<const BindPipelineInstruction<DrawInstructionType> *>(instruction);
            m_Driver.CommandBindRenderPipeline(commandBuffer, bind->pipeline);
            cursor += sizeof(*bind);
        } break;
        case DrawInstructionType::BindUniformSet: {
            const auto *bind = reinterpret_cast<const BindUniformSetInstruction<DrawInstructionType> *>(instruction);
            m_Driver.CommandBindRenderUniformSets(commandBuffer, {&bind->set, kOneSet}, bind->shader, bind->setIndex,
                                                  kOneSet, kNoDynamicOffsets);
            cursor += sizeof(*bind);
        } break;
        case DrawInstructionType::BindVertexBuffer: {
            const auto *bind = reinterpret_cast<const BindVertexBufferInstruction *>(instruction);
            m_Driver.CommandRenderBindVertexBuffers(commandBuffer, kOneVertexBuffer, &bind->buffer, &bind->offset,
                                                    kNoDynamicOffsets);
            cursor += sizeof(*bind);
        } break;
        case DrawInstructionType::SetPushConstant: {
            const auto *push = reinterpret_cast<const SetPushConstantInstruction<DrawInstructionType> *>(instruction);
            m_Driver.CommandBindPushConstants(commandBuffer, push->shader, kFirstPushConstant, push->Words());
            cursor += sizeof(*push) + push->size;
        } break;
        case DrawInstructionType::SetViewport: {
            const auto *rect = reinterpret_cast<const RectInstruction *>(instruction);
            m_Driver.CommandRenderSetViewport(commandBuffer, {&rect->rect, kOneRect});
            cursor += sizeof(*rect);
        } break;
        case DrawInstructionType::SetScissor: {
            const auto *rect = reinterpret_cast<const RectInstruction *>(instruction);
            m_Driver.CommandRenderSetScissor(commandBuffer, {&rect->rect, kOneRect});
            cursor += sizeof(*rect);
        } break;
        case DrawInstructionType::Draw: {
            const auto *draw = reinterpret_cast<const DrawInstruction *>(instruction);
            m_Driver.CommandRenderDraw(commandBuffer, draw->vertexCount, draw->instanceCount, kBaseVertex,
                                       kFirstInstance);
            cursor += sizeof(*draw);
        } break;
        case DrawInstructionType::BindVertexBuffers: {
            const auto *bind = reinterpret_cast<const BindVertexBuffersInstruction *>(instruction);
            m_Driver.CommandRenderBindVertexBuffers(commandBuffer, bind->count, bind->Buffers(), bind->Offsets(),
                                                    kNoDynamicOffsets);
            cursor += static_cast<std::uint32_t>(sizeof(*bind) +
                                                 (sizeof(DriverBufferId) + sizeof(std::uint64_t)) * bind->count);
        } break;
        case DrawInstructionType::BindIndexBuffer: {
            const auto *bind = reinterpret_cast<const BindIndexBufferInstruction *>(instruction);
            m_Driver.CommandRenderBindIndexBuffer(commandBuffer, bind->buffer, bind->format, bind->offset);
            cursor += sizeof(*bind);
        } break;
        case DrawInstructionType::DrawIndexed: {
            const auto *draw = reinterpret_cast<const DrawIndexedInstruction *>(instruction);
            m_Driver.CommandRenderDrawIndexed(commandBuffer, draw->indexCount, draw->instanceCount, draw->firstIndex,
                                              kVertexOffset, kFirstInstance);
            cursor += sizeof(*draw);
        } break;
        }
        cursor = GraphAlign(cursor);
    }
}

void RenderGraph::RunRenderCommands(std::int32_t level, const RecordedCommandSort *sorted, std::uint32_t count,
                                    DriverCommandBufferId commandBuffer, std::int32_t &currentLabelIndex,
                                    std::int32_t &currentLabelLevel) {
    for (std::uint32_t i = 0; i < count; i++) {
        auto *bytes = reinterpret_cast<std::byte *>(CommandAt(static_cast<std::uint32_t>(sorted[i].index)));
        const RecordedCommand *command = std::launder(reinterpret_cast<RecordedCommand *>(bytes));
        RunLabelCommandChange(commandBuffer, command->labelIndex, level, false, true, &sorted[i], count - i,
                              currentLabelIndex, currentLabelLevel);
        std::byte *payload = bytes + GraphAlign(sizeof(RecordedCommand));
        switch (command->type) {
        case RecordedCommand::Type::BufferCopy:
        case RecordedCommand::Type::BufferGetData: {
            const auto *copy = reinterpret_cast<const RecordedBufferCopyCommand *>(payload);
            m_Driver.CommandCopyBuffer(commandBuffer, copy->source, copy->destination, {&copy->region, kOneRegion});
        } break;
        case RecordedCommand::Type::BufferUpdate: {
            const auto *update = reinterpret_cast<const RecordedBufferUpdateCommand *>(payload);
            const auto *copies = reinterpret_cast<const RecordedBufferCopy *>(
                payload + GraphAlign(sizeof(RecordedBufferUpdateCommand)));
            for (std::uint32_t j = 0; j < update->copiesCount; j++) {
                m_Driver.CommandCopyBuffer(commandBuffer, copies[j].source, update->destination,
                                           {&copies[j].region, kOneRegion});
            }
        } break;
        case RecordedCommand::Type::ComputeList: {
            const auto *list = reinterpret_cast<const RecordedListCommand *>(payload);
            RunComputeListCommand(commandBuffer, payload + GraphAlign(sizeof(RecordedListCommand)),
                                  list->instructionDataSize);
        } break;
        case RecordedCommand::Type::DrawList: {
            const auto *list = reinterpret_cast<const RecordedDrawListCommand *>(payload);
            const std::byte *trailing = payload + GraphAlign(sizeof(RecordedDrawListCommand));
            const auto *clearValues = reinterpret_cast<const RenderPassClearValue *>(trailing);
            const auto clearSize = static_cast<std::uint32_t>(list->clearValuesCount * sizeof(RenderPassClearValue));
            if (list->framebuffer && list->renderPass) {
                m_Driver.CommandBeginRenderPass(commandBuffer, list->renderPass, list->framebuffer,
                                                CommandBufferType::Primary, list->region,
                                                {clearValues, list->clearValuesCount});
                RunDrawListCommand(commandBuffer, trailing + GraphAlign(clearSize), list->instructionDataSize);
                m_Driver.CommandEndRenderPass(commandBuffer);
            }
        } break;
        case RecordedCommand::Type::TextureUpdate: {
            const auto *update = reinterpret_cast<const RecordedTextureUpdateCommand *>(payload);
            const auto *copies = reinterpret_cast<const RecordedBufferToTextureCopy *>(
                payload + GraphAlign(sizeof(RecordedTextureUpdateCommand)));
            for (std::uint32_t j = 0; j < update->copiesCount; j++) {
                m_Driver.CommandCopyBufferToTexture(commandBuffer, copies[j].source, update->to,
                                                    TextureLayout::CopyDstOptimal, {&copies[j].region, kOneRegion});
            }
        } break;
        case RecordedCommand::Type::TextureGetData: {
            const auto *copy = reinterpret_cast<const RecordedTextureGetDataCommand *>(payload);
            m_Driver.CommandCopyTextureToBuffer(commandBuffer, copy->from, TextureLayout::CopySrcOptimal, copy->to,
                                                {&copy->region, kOneRegion});
        } break;
        case RecordedCommand::Type::None:
            RUNIC_ASSERT_MSG(false, "Unknown recorded command type.");
            return;
        }
    }
}

void RenderGraph::RunLabelCommandChange(DriverCommandBufferId commandBuffer, std::int32_t newLabelIndex,
                                        std::int32_t newLevel, bool ignorePreviousValue, bool useLabelForEmpty,
                                        const RecordedCommandSort *sorted, std::uint32_t sortedCount,
                                        std::int32_t &currentLabelIndex, std::int32_t &currentLabelLevel) {
    if (m_CommandLabelCount == 0) {
        // Ignore any label operations if no labels were pushed.
        return;
    }
    if (!ignorePreviousValue && newLabelIndex == currentLabelIndex && newLevel == currentLabelLevel) {
        return;
    }
    if (!ignorePreviousValue && (useLabelForEmpty || currentLabelIndex >= 0 || currentLabelLevel >= 0)) {
        m_Driver.CommandEndLabel(commandBuffer);
    }

    std::string labelName;
    LabelColor labelColor;
    if (newLabelIndex >= 0) {
        labelName = &m_CommandLabelChars[m_CommandLabelOffsets[static_cast<std::size_t>(newLabelIndex)]];
        labelColor = m_CommandLabelColors[static_cast<std::size_t>(newLabelIndex)];
    } else if (useLabelForEmpty) {
        labelName = kEmptyLabelName;
        labelColor = kEmptyLabelColor;
    } else {
        return;
    }

    // Add the level to the name.
    labelName += " (L" + std::to_string(newLevel) + ")";

    if (sorted != nullptr && sortedCount > 0) {
        // Analyze the commands in the level that have the same label to detect what type of work
        // is done in it.
        bool copyCommands = false;
        bool computeCommands = false;
        bool drawCommands = false;
        for (std::uint32_t i = 0; i < sortedCount; i++) {
            const RecordedCommand *command = CommandAt(static_cast<std::uint32_t>(sorted[i].index));
            if (command->labelIndex != newLabelIndex) {
                break;
            }
            switch (command->type) {
            case RecordedCommand::Type::BufferCopy:
            case RecordedCommand::Type::BufferGetData:
            case RecordedCommand::Type::BufferUpdate:
            case RecordedCommand::Type::TextureGetData:
            case RecordedCommand::Type::TextureUpdate:
                copyCommands = true;
                break;
            case RecordedCommand::Type::ComputeList: computeCommands = true; break;
            case RecordedCommand::Type::DrawList: drawCommands = true; break;
            case RecordedCommand::Type::None: break;
            }
        }
        if (copyCommands || computeCommands || drawCommands) {
            std::string kinds;
            const auto add = [&kinds](bool present, std::string_view name) {
                if (present) {
                    kinds += kinds.empty() ? "" : "+";
                    kinds += name;
                }
            };
            add(copyCommands, "Copy");
            add(computeCommands, "Compute");
            add(drawCommands, "Draw");
            labelName += " (" + kinds + ")";
        }
    }

    m_Driver.CommandBeginLabel(commandBuffer, labelName.c_str(), labelColor);
    currentLabelIndex = newLabelIndex;
    currentLabelLevel = newLevel;
}

void RenderGraph::BoostPriorityForRenderCommands(RecordedCommandSort *sorted, std::uint32_t count,
                                                 std::uint32_t &boostedPriority) {
    if (count == 0) {
        return;
    }
    // The kind the previous level ended with runs first in this level, so like commands stay together
    // across the level boundary.
    if (boostedPriority > 0) {
        bool performSort = false;
        for (std::uint32_t j = 0; j < count; j++) {
            if (sorted[j].priority == boostedPriority) {
                sorted[j].priority = kBoostedPriority;
                performSort = true;
            }
        }
        if (performSort) {
            std::sort(sorted, sorted + count);
        }
    }
    if (sorted[count - 1].priority != kBoostedPriority) {
        boostedPriority = sorted[count - 1].priority;
    }
}

void RenderGraph::GroupBarriersForRenderCommands(DriverCommandBufferId commandBuffer, const RecordedCommandSort *sorted,
                                                 std::uint32_t count, bool fullMemoryBarrier) {
    if (!m_DriverHonorsBarriers) {
        return;
    }
    BarrierGroup &group = m_BarrierGroup;
    group.srcStages = PipelineStages::TopOfPipe;
    group.dstStages = PipelineStages::BottomOfPipe;
    group.memoryBarrier = {};
    group.transitionBarriers.clear();
    group.bufferBarriers.clear();

    for (std::uint32_t i = 0; i < count; i++) {
        const RecordedCommand *command = CommandAt(static_cast<std::uint32_t>(sorted[i].index));
        group.srcStages = group.srcStages | command->previousStages;
        group.dstStages = group.dstStages | command->nextStages;
        group.memoryBarrier.srcAccess = group.memoryBarrier.srcAccess | command->memoryBarrier.srcAccess;
        group.memoryBarrier.dstAccess = group.memoryBarrier.dstAccess | command->memoryBarrier.dstAccess;
        for (std::int32_t j = 0; j < command->transitionBarrierCount; j++) {
            group.transitionBarriers.push_back(
                m_CommandTransitionBarriers[static_cast<std::size_t>(command->transitionBarrierIndex + j)]);
        }
        for (std::int32_t j = 0; j < command->bufferBarrierCount; j++) {
            group.bufferBarriers.push_back(m_CommandBufferBarriers[static_cast<std::size_t>(command->bufferBarrierIndex + j)]);
        }
    }

    if (fullMemoryBarrier) {
        group.srcStages = PipelineStages::AllCommands;
        group.dstStages = PipelineStages::AllCommands;
        group.memoryBarrier.srcAccess = BarrierAccess::MemoryRead | BarrierAccess::MemoryWrite;
        group.memoryBarrier.dstAccess = BarrierAccess::MemoryRead | BarrierAccess::MemoryWrite;
    }

    const bool memoryEmpty = group.memoryBarrier.srcAccess == BarrierAccess::None &&
                             group.memoryBarrier.dstAccess == BarrierAccess::None;
    if (memoryEmpty && group.transitionBarriers.empty() && group.bufferBarriers.empty()) {
        // Nothing to synchronize.
        return;
    }
    const std::span<const MemoryAccessBarrier> memory =
        memoryEmpty ? std::span<const MemoryAccessBarrier>()
                    : std::span<const MemoryAccessBarrier>(&group.memoryBarrier, kOneBarrier);
    m_Driver.CommandPipelineBarrier(commandBuffer, group.srcStages, group.dstStages, memory, group.bufferBarriers,
                                    group.transitionBarriers, {});
    m_LastEndStats.barrierCalls++;
}

void RenderGraph::End(bool reorder, bool fullBarriers, DriverCommandBufferId commandBuffer) {
    m_LastEndStats = {};
    if (m_CommandCount == 0) {
        // No commands have been logged, do nothing.
        return;
    }
    m_LastEndStats.commands = m_CommandCount;
    m_CommandsSorted.assign(m_CommandCount, RecordedCommandSort{});

    if (reorder) {
        // Topological sort (Kahn's algorithm, with a stack), then each command's level is one more
        // than the deepest command it depends on.
        m_CommandDegrees.assign(m_CommandCount, kNoIncomingEdges);
        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            std::int32_t listIndex = CommandAt(i)->adjacentCommandListIndex;
            while (listIndex >= 0) {
                const CommandListNode &node = m_CommandListNodes[static_cast<std::size_t>(listIndex)];
                RUNIC_ASSERT_MSG(node.commandIndex != static_cast<std::int32_t>(i), "Command can't have itself as a dependency.");
                ++m_CommandDegrees[static_cast<std::size_t>(node.commandIndex)];
                listIndex = node.nextListIndex;
            }
        }
        m_CommandStack.clear();
        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            if (m_CommandDegrees[i] == 0) {
                m_CommandStack.push_back(static_cast<std::int32_t>(i));
            }
        }
        m_SortedCommandIndices.clear();
        while (!m_CommandStack.empty()) {
            const std::int32_t commandIndex = m_CommandStack.back();
            m_CommandStack.pop_back();
            m_SortedCommandIndices.push_back(commandIndex);
            std::int32_t listIndex = CommandAt(static_cast<std::uint32_t>(commandIndex))->adjacentCommandListIndex;
            while (listIndex >= 0) {
                const CommandListNode &node = m_CommandListNodes[static_cast<std::size_t>(listIndex)];
                std::uint32_t &degree = m_CommandDegrees[static_cast<std::size_t>(node.commandIndex)];
                RUNIC_ASSERT(degree > 0);
                degree--;
                if (degree == 0) {
                    m_CommandStack.push_back(node.commandIndex);
                }
                listIndex = node.nextListIndex;
            }
        }

        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            const auto sortedIndex = static_cast<std::size_t>(m_SortedCommandIndices[i]);
            const RecordedCommand *command = CommandAt(static_cast<std::uint32_t>(sortedIndex));
            const std::uint32_t nextLevel = m_CommandsSorted[sortedIndex].level + 1;
            std::int32_t listIndex = command->adjacentCommandListIndex;
            while (listIndex >= 0) {
                const CommandListNode &node = m_CommandListNodes[static_cast<std::size_t>(listIndex)];
                std::uint32_t &adjacentLevel = m_CommandsSorted[static_cast<std::size_t>(node.commandIndex)].level;
                adjacentLevel = std::max(adjacentLevel, nextLevel);
                listIndex = node.nextListIndex;
            }
            m_CommandsSorted[sortedIndex].index = static_cast<std::int32_t>(sortedIndex);
            switch (command->type) {
            case RecordedCommand::Type::BufferCopy:
            case RecordedCommand::Type::BufferGetData:
            case RecordedCommand::Type::BufferUpdate: m_CommandsSorted[sortedIndex].priority = kCopyPriority; break;
            case RecordedCommand::Type::TextureGetData:
            case RecordedCommand::Type::TextureUpdate:
                m_CommandsSorted[sortedIndex].priority = kTextureCopyPriority;
                break;
            case RecordedCommand::Type::DrawList: m_CommandsSorted[sortedIndex].priority = kDrawPriority; break;
            case RecordedCommand::Type::ComputeList: m_CommandsSorted[sortedIndex].priority = kComputePriority; break;
            case RecordedCommand::Type::None: break;
            }
        }
    } else {
        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            m_CommandsSorted[i].index = static_cast<std::int32_t>(i);
        }
    }

    std::int32_t currentLabelIndex = kNoLabel;
    std::int32_t currentLabelLevel = kNoLevel;
    RunLabelCommandChange(commandBuffer, kNoLabel, kNoLevel, true, true, nullptr, kNoCommands, currentLabelIndex,
                          currentLabelLevel);

    if (reorder) {
        std::sort(m_CommandsSorted.begin(), m_CommandsSorted.end());
        std::uint32_t boostedPriority = 0;
        std::uint32_t currentLevel = m_CommandsSorted.front().level;
        std::uint32_t levelStart = 0;
        const auto runLevel = [&](std::uint32_t end) {
            RecordedCommandSort *levelCommands = &m_CommandsSorted[levelStart];
            const std::uint32_t levelCount = end - levelStart;
            BoostPriorityForRenderCommands(levelCommands, levelCount, boostedPriority);
            GroupBarriersForRenderCommands(commandBuffer, levelCommands, levelCount, fullBarriers);
            RunRenderCommands(static_cast<std::int32_t>(currentLevel), levelCommands, levelCount, commandBuffer,
                              currentLabelIndex, currentLabelLevel);
            m_LastEndStats.levels++;
        };
        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            if (currentLevel != m_CommandsSorted[i].level) {
                runLevel(i);
                currentLevel = m_CommandsSorted[i].level;
                levelStart = i;
            }
        }
        runLevel(m_CommandCount);
    } else {
        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            GroupBarriersForRenderCommands(commandBuffer, &m_CommandsSorted[i], kOneCommand, fullBarriers);
            RunRenderCommands(static_cast<std::int32_t>(i), &m_CommandsSorted[i], kOneCommand, commandBuffer, currentLabelIndex,
                              currentLabelLevel);
            m_LastEndStats.levels++;
        }
    }

    // Close the label that may still be open.
    RunLabelCommandChange(commandBuffer, kNoLabel, kNoLevel, false, false, nullptr, kNoCommands, currentLabelIndex,
                          currentLabelLevel);
}

} // namespace Runic::Renderer::Detail
