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
#include <string>

namespace Runic::Renderer::Detail {

namespace {

// Godot's switches (D27): their code is compiled in every build, with Godot's values.
constexpr bool kPrintRenderGraph = false;
constexpr bool kForceFullAccessBits = false;
constexpr bool kPrintResourceTrackerTotal = false;
constexpr bool kPrintCommandRecording = false;
// Prints the total number of bytes used for draw lists in a frame.
constexpr bool kPrintDrawListStats = false;

// One uniform set bound alone, as a batch of one.
constexpr std::uint32_t kSingleSet = 1;

// Ensures all commands are 8-byte aligned (Godot's GRAPH_ALIGN).
constexpr std::uint32_t GraphAlign(std::uint32_t x) { return ((x) + 7u) & 0xFFFFFFF8u; }

// Godot's BitField::is_empty and has_flag on the barrier and stage bits.
template <class E> constexpr bool IsEmpty(E bits) { return bits == E::None; }
template <class E> constexpr bool HasFlag(E bits, E flag) { return (bits & flag) != E::None; }

} // namespace

RenderGraph::RenderGraph() {
    m_DriverHonorsBarriers = false;
    m_DriverBufferClearsWithCopyEngine = false;
    m_DriverTextureClearsWithCopyEngine = false;
    m_DriverBuffersRequireTransitions = false;
    m_DriverTexturesRequireLayoutTransitions = false;
}

RenderGraph::~RenderGraph() {}

std::string RenderGraph::UsageToString(ResourceUsage usage) {
    switch (usage) {
    case ResourceUsage::None:
        return "None";
    case ResourceUsage::CopyFrom:
        return "Copy From";
    case ResourceUsage::CopyTo:
        return "Copy To";
    case ResourceUsage::ResolveFrom:
        return "Resolve From";
    case ResourceUsage::ResolveTo:
        return "Resolve To";
    case ResourceUsage::UniformBufferRead:
        return "Uniform Buffer Read";
    case ResourceUsage::IndirectBufferRead:
        return "Indirect Buffer Read";
    case ResourceUsage::TextureBufferRead:
        return "Texture Buffer Read";
    case ResourceUsage::TextureBufferReadWrite:
        return "Texture Buffer Read Write";
    case ResourceUsage::StorageBufferRead:
        return "Storage Buffer Read";
    case ResourceUsage::StorageBufferReadWrite:
        return "Storage Buffer Read Write";
    case ResourceUsage::VertexBufferRead:
        return "Vertex Buffer Read";
    case ResourceUsage::IndexBufferRead:
        return "Index Buffer Read";
    case ResourceUsage::TextureSample:
        return "Texture Sample";
    case ResourceUsage::StorageImageRead:
        return "Storage Image Read";
    case ResourceUsage::StorageImageReadWrite:
        return "Storage Image Read Write";
    case ResourceUsage::AttachmentColorReadWrite:
        return "Attachment Color Read Write";
    case ResourceUsage::AttachmentDepthStencilReadWrite:
        return "Attachment Depth Stencil Read Write";
    case ResourceUsage::AttachmentFragmentShadingRateRead:
        return "Attachment Fragment Shading Rate Read";
    case ResourceUsage::AttachmentFragmentDensityMapRead:
        return "Attachment Fragment Density Map Read";
    case ResourceUsage::General:
        return "General";
    case ResourceUsage::AccelerationStructureRead:
        return "Acceleration Structure Read";
    case ResourceUsage::AccelerationStructureReadWrite:
        return "Acceleration Structure Read Write";
    default:
        // Godot's switch has no case for the rasterization rate map read either (kept as Godot has it).
        RUNIC_LOG_ERROR("RUNIC: render graph: Invalid resource usage {}.", static_cast<int>(usage));
        return "Invalid";
    }
}

bool RenderGraph::IsWriteUsage(ResourceUsage usage) {
    switch (usage) {
    case ResourceUsage::CopyFrom:
    case ResourceUsage::ResolveFrom:
    case ResourceUsage::UniformBufferRead:
    case ResourceUsage::IndirectBufferRead:
    case ResourceUsage::TextureBufferRead:
    case ResourceUsage::StorageBufferRead:
    case ResourceUsage::VertexBufferRead:
    case ResourceUsage::IndexBufferRead:
    case ResourceUsage::TextureSample:
    case ResourceUsage::StorageImageRead:
    case ResourceUsage::AttachmentFragmentShadingRateRead:
    case ResourceUsage::AttachmentFragmentDensityMapRead:
    case ResourceUsage::AttachmentRasterizationRateMapRead:
    case ResourceUsage::AccelerationStructureRead:
        return false;
    case ResourceUsage::CopyTo:
    case ResourceUsage::ResolveTo:
    case ResourceUsage::TextureBufferReadWrite:
    case ResourceUsage::StorageBufferReadWrite:
    case ResourceUsage::StorageImageReadWrite:
    case ResourceUsage::AttachmentColorReadWrite:
    case ResourceUsage::AttachmentDepthStencilReadWrite:
    case ResourceUsage::General:
    case ResourceUsage::AccelerationStructureReadWrite:
        return true;
    default:
        RUNIC_ASSERT(false && "Invalid resource tracker usage.");
        return false;
    }
}

TextureLayout RenderGraph::UsageToImageLayout(ResourceUsage usage) {
    switch (usage) {
    case ResourceUsage::CopyFrom:
        return TextureLayout::CopySrcOptimal;
    case ResourceUsage::CopyTo:
        return TextureLayout::CopyDstOptimal;
    case ResourceUsage::ResolveFrom:
        return TextureLayout::ResolveSrcOptimal;
    case ResourceUsage::ResolveTo:
        return TextureLayout::ResolveDstOptimal;
    case ResourceUsage::TextureSample:
        return TextureLayout::ShaderReadOnlyOptimal;
    case ResourceUsage::StorageImageRead:
    case ResourceUsage::StorageImageReadWrite:
        return TextureLayout::StorageOptimal;
    case ResourceUsage::AttachmentColorReadWrite:
        return TextureLayout::ColorAttachmentOptimal;
    case ResourceUsage::AttachmentDepthStencilReadWrite:
        return TextureLayout::DepthStencilAttachmentOptimal;
    case ResourceUsage::AttachmentFragmentShadingRateRead:
        return TextureLayout::FragmentShadingRateAttachmentOptimal;
    case ResourceUsage::AttachmentFragmentDensityMapRead:
        return TextureLayout::FragmentDensityMapAttachmentOptimal;
    case ResourceUsage::AttachmentRasterizationRateMapRead:
        // Rasterization rate map is not a real texture and it's readonly from shaders,
        // so it doesn't need a texture layout
        return TextureLayout::Undefined;
    case ResourceUsage::General:
        return TextureLayout::General;
    case ResourceUsage::None:
        return TextureLayout::Undefined;
    default:
        RUNIC_ASSERT(false && "Invalid resource tracker usage or not an image usage.");
        return TextureLayout::Undefined;
    }
}

BarrierAccess RenderGraph::UsageToAccessBits(ResourceUsage usage) {
    if (kForceFullAccessBits) {
        return BarrierAccess::MemoryRead | BarrierAccess::MemoryWrite;
    }

    switch (usage) {
    case ResourceUsage::None:
        return BarrierAccess::None;
    case ResourceUsage::CopyFrom:
        return BarrierAccess::CopyRead;
    case ResourceUsage::CopyTo:
        return BarrierAccess::CopyWrite;
    case ResourceUsage::ResolveFrom:
        return BarrierAccess::ResolveRead;
    case ResourceUsage::ResolveTo:
        return BarrierAccess::ResolveWrite;
    case ResourceUsage::UniformBufferRead:
        return BarrierAccess::UniformRead;
    case ResourceUsage::IndirectBufferRead:
        return BarrierAccess::IndirectCommandRead;
    case ResourceUsage::AccelerationStructureRead:
        return BarrierAccess::AccelerationStructureRead;
    case ResourceUsage::StorageBufferRead:
    case ResourceUsage::StorageImageRead:
    case ResourceUsage::TextureBufferRead:
    case ResourceUsage::TextureSample:
        return BarrierAccess::ShaderRead;
    case ResourceUsage::TextureBufferReadWrite:
    case ResourceUsage::StorageBufferReadWrite:
    case ResourceUsage::StorageImageReadWrite:
        return BarrierAccess::ShaderRead | BarrierAccess::ShaderWrite;
    case ResourceUsage::VertexBufferRead:
        return BarrierAccess::VertexAttributeRead;
    case ResourceUsage::IndexBufferRead:
        return BarrierAccess::IndexRead;
    case ResourceUsage::AttachmentColorReadWrite:
        return BarrierAccess::ColorAttachmentRead | BarrierAccess::ColorAttachmentWrite;
    case ResourceUsage::AttachmentDepthStencilReadWrite:
        return BarrierAccess::DepthStencilAttachmentRead | BarrierAccess::DepthStencilAttachmentWrite;
    case ResourceUsage::AttachmentFragmentShadingRateRead:
        return BarrierAccess::FragmentShadingRateAttachmentRead;
    case ResourceUsage::AttachmentFragmentDensityMapRead:
        return BarrierAccess::FragmentDensityMapAttachmentRead;
    case ResourceUsage::AttachmentRasterizationRateMapRead:
        // Rasterization rate map is not a real texture and it's readonly from shaders,
        // so it doesn't need barrier access attributes
        return BarrierAccess::None;
    case ResourceUsage::General:
        return BarrierAccess::MemoryRead | BarrierAccess::MemoryWrite;
    case ResourceUsage::AccelerationStructureReadWrite:
        return BarrierAccess::AccelerationStructureRead | BarrierAccess::AccelerationStructureWrite;
    default:
        RUNIC_ASSERT(false && "Invalid usage.");
        return BarrierAccess::None;
    }
}

bool RenderGraph::CheckCommandIntersection(ResourceTracker *resourceTracker, std::int32_t previousCommandIndex,
                                           std::int32_t commandIndex) const {
    if (resourceTracker->usage != ResourceUsage::AttachmentColorReadWrite &&
        resourceTracker->usage != ResourceUsage::AttachmentDepthStencilReadWrite) {
        // We don't check possible intersections for usages that aren't consecutive color or depth writes.
        return true;
    }

    const std::uint32_t previousCommandDataOffset = m_CommandDataOffsets[previousCommandIndex];
    const std::uint32_t currentCommandDataOffset = m_CommandDataOffsets[commandIndex];
    const RecordedDrawListCommand &previousDrawListCommand =
        *reinterpret_cast<const RecordedDrawListCommand *>(&m_CommandData[previousCommandDataOffset]);
    const RecordedDrawListCommand &currentDrawListCommand =
        *reinterpret_cast<const RecordedDrawListCommand *>(&m_CommandData[currentCommandDataOffset]);
    if (previousDrawListCommand.type != RecordedCommand::Type::DrawList ||
        currentDrawListCommand.type != RecordedCommand::Type::DrawList) {
        // We don't check possible intersections if both commands aren't draw lists.
        return true;
    }

    // We check if the region used by both draw lists have an intersection.
    return previousDrawListCommand.region.Intersects(currentDrawListCommand.region);
}

bool RenderGraph::CheckCommandPartialCoverage(ResourceTracker *resourceTracker, std::int32_t commandIndex) const {
    if (resourceTracker->usage != ResourceUsage::AttachmentColorReadWrite &&
        resourceTracker->usage != ResourceUsage::AttachmentDepthStencilReadWrite) {
        // We don't check for partial coverage in usages that aren't attachment writes.
        return false;
    }

    const std::uint32_t commandDataOffset = m_CommandDataOffsets[commandIndex];
    const RecordedDrawListCommand &drawListCommand =
        *reinterpret_cast<const RecordedDrawListCommand *>(&m_CommandData[commandDataOffset]);
    if (drawListCommand.type != RecordedCommand::Type::DrawList) {
        // We don't check for partial coverage on commands that aren't draw lists.
        return false;
    }

    const Math::Rect2i textureRegion(Math::IVec2(0, 0), resourceTracker->textureSize);
    return !drawListCommand.region.Encloses(textureRegion);
}

std::int32_t RenderGraph::AddToCommandList(std::int32_t commandIndex, std::int32_t listIndex) {
    RUNIC_ASSERT(commandIndex < std::int32_t(m_CommandCount));
    RUNIC_ASSERT(listIndex < std::int32_t(m_CommandListNodes.size()));

    const std::int32_t nextIndex = std::int32_t(m_CommandListNodes.size());
    m_CommandListNodes.resize(nextIndex + 1);

    RecordedCommandListNode &newNode = m_CommandListNodes[nextIndex];
    newNode.commandIndex = commandIndex;
    newNode.nextListIndex = listIndex;
    return nextIndex;
}

void RenderGraph::AddAdjacentCommand(std::int32_t previousCommandIndex, std::int32_t commandIndex,
                                     RecordedCommand *command) {
    const std::uint32_t previousCommandDataOffset = m_CommandDataOffsets[previousCommandIndex];
    RecordedCommand &previousCommand = *reinterpret_cast<RecordedCommand *>(&m_CommandData[previousCommandDataOffset]);
    previousCommand.adjacentCommandListIndex = AddToCommandList(commandIndex, previousCommand.adjacentCommandListIndex);
    previousCommand.nextStages = previousCommand.nextStages | command->selfStages;
    command->previousStages = command->previousStages | previousCommand.selfStages;
}

std::int32_t RenderGraph::AddToSliceReadList(std::int32_t commandIndex, Math::Rect2i subresources,
                                             std::int32_t listIndex) {
    RUNIC_ASSERT(commandIndex < std::int32_t(m_CommandCount));
    RUNIC_ASSERT(listIndex < std::int32_t(m_ReadSliceListNodes.size()));

    const std::int32_t nextIndex = std::int32_t(m_ReadSliceListNodes.size());
    m_ReadSliceListNodes.resize(nextIndex + 1);

    RecordedSliceListNode &newNode = m_ReadSliceListNodes[nextIndex];
    newNode.commandIndex = commandIndex;
    newNode.nextListIndex = listIndex;
    newNode.subresources = subresources;
    return nextIndex;
}

std::int32_t RenderGraph::AddToWriteList(std::int32_t commandIndex, Math::Rect2i subresources, std::int32_t listIndex,
                                         bool partialCoverage) {
    RUNIC_ASSERT(commandIndex < std::int32_t(m_CommandCount));
    RUNIC_ASSERT(listIndex < std::int32_t(m_WriteSliceListNodes.size()));

    const std::int32_t nextIndex = std::int32_t(m_WriteSliceListNodes.size());
    m_WriteSliceListNodes.resize(nextIndex + 1);

    RecordedSliceListNode &newNode = m_WriteSliceListNodes[nextIndex];
    newNode.commandIndex = commandIndex;
    newNode.nextListIndex = listIndex;
    newNode.subresources = subresources;
    newNode.partialCoverage = partialCoverage;
    return nextIndex;
}

RenderGraph::RecordedCommand *RenderGraph::AllocateCommand(std::uint32_t commandSize, std::int32_t &commandIndex) {
    std::uint32_t commandDataOffset = std::uint32_t(m_CommandData.size());
    commandDataOffset = GraphAlign(commandDataOffset);
    m_CommandDataOffsets.push_back(commandDataOffset);
    m_CommandData.resize(commandDataOffset + commandSize);
    commandIndex = std::int32_t(m_CommandCount++);
    RecordedCommand *newCommand = reinterpret_cast<RecordedCommand *>(&m_CommandData[commandDataOffset]);
    *newCommand = RecordedCommand();
    return newCommand;
}

RenderGraph::DrawListInstruction *RenderGraph::AllocateDrawListInstruction(std::uint32_t instructionSize) {
    std::uint32_t drawListDataOffset = std::uint32_t(m_DrawInstructionList.data.size());
    drawListDataOffset = GraphAlign(drawListDataOffset);
    m_DrawInstructionList.data.resize(drawListDataOffset + instructionSize);
    return reinterpret_cast<DrawListInstruction *>(&m_DrawInstructionList.data[drawListDataOffset]);
}

RenderGraph::ComputeListInstruction *RenderGraph::AllocateComputeListInstruction(std::uint32_t instructionSize) {
    std::uint32_t computeListDataOffset = std::uint32_t(m_ComputeInstructionList.data.size());
    computeListDataOffset = GraphAlign(computeListDataOffset);
    m_ComputeInstructionList.data.resize(computeListDataOffset + instructionSize);
    return reinterpret_cast<ComputeListInstruction *>(&m_ComputeInstructionList.data[computeListDataOffset]);
}

void RenderGraph::CheckDiscardableAttachmentDependency(ResourceTracker *resourceTracker,
                                                       std::int32_t previousCommandIndex, std::int32_t commandIndex) {
    if (!resourceTracker->isDiscardable) {
        return;
    }

    // Check if the command is a a draw list that clears the attachment completely. If it is, we don't need to modify
    // the previous draw list.
    const std::uint32_t commandOffset = m_CommandDataOffsets[commandIndex];
    RecordedDrawListCommand *drawListCommand =
        reinterpret_cast<RecordedDrawListCommand *>(&m_CommandData[commandOffset]);
    if (drawListCommand->type == RecordedCommand::Type::DrawList) {
        ResourceTracker **trackers = drawListCommand->Trackers();
        for (std::uint32_t i = 0; i < drawListCommand->trackersCount; i++) {
            if (trackers[i] == resourceTracker && drawListCommand->LoadOps()[i] == AttachmentLoadOp::Clear) {
                return;
            }
        }
    }

    // Check if the previous command is a draw list.
    const std::uint32_t previousCommandOffset = m_CommandDataOffsets[previousCommandIndex];
    RecordedDrawListCommand *previousDrawListCommand =
        reinterpret_cast<RecordedDrawListCommand *>(&m_CommandData[previousCommandOffset]);
    if (previousDrawListCommand->type != RecordedCommand::Type::DrawList) {
        return;
    }

    // Search for the tracker inside the draw list command and modify the store operation accordingly.
    ResourceTracker **trackers = previousDrawListCommand->Trackers();
    for (std::uint32_t i = 0; i < previousDrawListCommand->trackersCount; i++) {
        if (trackers[i] == resourceTracker) {
            previousDrawListCommand->StoreOps()[i] = AttachmentStoreOp::Store;
            return;
        }
    }
}

// Godot leaves the ray tracing instructions unaligned (no GRAPH_ALIGN here); kept as Godot has it.
RenderGraph::RaytracingListInstruction *RenderGraph::AllocateRaytracingListInstruction(std::uint32_t instructionSize) {
    const std::uint32_t raytracingListDataOffset = std::uint32_t(m_RaytracingInstructionList.data.size());
    m_RaytracingInstructionList.data.resize(raytracingListDataOffset + instructionSize);
    return reinterpret_cast<RaytracingListInstruction *>(&m_RaytracingInstructionList.data[raytracingListDataOffset]);
}

void RenderGraph::AddCommandToGraph(ResourceTracker **resourceTrackers, ResourceUsage *resourceUsages,
                                    std::uint32_t resourceCount, std::int32_t commandIndex, RecordedCommand *command) {
    // Assign the next stages derived from the stages the command requires first.
    command->nextStages = command->selfStages;

    if (m_CommandLabelIndex >= 0) {
        // If a label is active, tag the command with the label.
        command->labelIndex = m_CommandLabelIndex;
    }

    if (command->type == RecordedCommand::Type::CaptureTimestamp) {
        // All previous commands starting from the previous timestamp should be adjacent to this command.
        const std::int32_t startCommandIndex = std::int32_t(std::uint32_t(std::max(m_CommandTimestampIndex, 0)));
        for (std::int32_t i = startCommandIndex; i < commandIndex; i++) {
            AddAdjacentCommand(i, commandIndex, command);
        }

        // Make this command the new active timestamp command.
        m_CommandTimestampIndex = commandIndex;
    } else if (m_CommandTimestampIndex >= 0) {
        // Timestamp command should be adjacent to this command.
        AddAdjacentCommand(m_CommandTimestampIndex, commandIndex, command);
    }

    if (m_CommandSynchronizationPending) {
        // All previous commands should be adjacent to this command.
        const std::int32_t startCommandIndex = std::int32_t(std::uint32_t(std::max(m_CommandSynchronizationIndex, 0)));
        for (std::int32_t i = startCommandIndex; i < commandIndex; i++) {
            AddAdjacentCommand(i, commandIndex, command);
        }

        m_CommandSynchronizationIndex = commandIndex;
        m_CommandSynchronizationPending = false;
    } else if (m_CommandSynchronizationIndex >= 0) {
        // Synchronization command should be adjacent to this command.
        AddAdjacentCommand(m_CommandSynchronizationIndex, commandIndex, command);
    }

    for (std::uint32_t i = 0; i < resourceCount; i++) {
        ResourceTracker *resourceTracker = resourceTrackers[i];
        RUNIC_ASSERT(resourceTracker != nullptr);

        resourceTracker->ResetIfOutdated(m_TrackingFrame);

        resourceTracker->commandIndex = commandIndex;
        resourceTracker->usageIndex = i;
    }

    for (std::uint32_t i = 0; i < resourceCount; i++) {
        ResourceTracker *resourceTracker = resourceTrackers[i];

        const TextureSubresourceRange &subresources = resourceTracker->textureSubresources;
        const Math::Rect2i resourceTrackerRect(int(subresources.baseMipmap), int(subresources.baseLayer),
                                               int(subresources.mipmapCount), int(subresources.layerCount));
        Math::Rect2i searchTrackerRect = resourceTrackerRect;

        const ResourceUsage newResourceUsage = resourceUsages[i];
        bool writeUsage = IsWriteUsage(newResourceUsage);
        const BarrierAccess newUsageAccess = UsageToAccessBits(newResourceUsage);
        const bool isResourceASlice = resourceTracker->parent != nullptr;
        if (isResourceASlice) {
            // This resource depends on a parent resource.
            resourceTracker->parent->ResetIfOutdated(m_TrackingFrame);

            // Quit early if the parent is already in this command.
            if (resourceTracker->parent->commandIndex == commandIndex) {
                RUNIC_ASSERT(resourceTracker->parent->usageIndex != kNoUsageIndex);

                if (resourceUsages[resourceTracker->parent->usageIndex] != newResourceUsage) {
                    RUNIC_LOG_ERROR("RUNIC: render graph: Using a full texture and its slices at the same time with "
                                    "different usages is not allowed.");
                    return;
                }

                continue;
            }

            if (resourceTracker->textureSliceCommandIndex != commandIndex) {
                // Indicate this slice has been used by this command.
                resourceTracker->textureSliceCommandIndex = commandIndex;
            }

            if (resourceTracker->parent->usage == ResourceUsage::None) {
                if (resourceTracker->parent->textureDriverId.id != 0) {
                    // If the resource is a texture, we transition it entirely to the layout determined by the first
                    // slice that uses it.
                    AddTextureBarrierToCommand(resourceTracker->parent->textureDriverId, BarrierAccess::None,
                                               newUsageAccess, ResourceUsage::None, newResourceUsage,
                                               resourceTracker->parent->textureSubresources,
                                               m_CommandNormalizationBarriers, command->normalizationBarrierIndex,
                                               command->normalizationBarrierCount);
                }

                // If the parent hasn't been used yet, we assign the usage of the slice to the entire resource.
                resourceTracker->parent->usage = newResourceUsage;

                // Also assign the usage to the slice and consider it a write operation. Consider the parent's current
                // usage access as its own.
                resourceTracker->usage = newResourceUsage;
                resourceTracker->usageAccess = resourceTracker->parent->usageAccess;
                writeUsage = true;

                // Indicate the area that should be tracked is the entire resource.
                const TextureSubresourceRange &parentSubresources = resourceTracker->parent->textureSubresources;
                searchTrackerRect =
                    Math::Rect2i(int(parentSubresources.baseMipmap), int(parentSubresources.baseLayer),
                                 int(parentSubresources.mipmapCount), int(parentSubresources.layerCount));
            } else if (resourceTracker->inParentDirtyList) {
                if (resourceTracker->parent->usage == newResourceUsage) {
                    // The slice will be transitioned to the resource of the parent and can be deleted from the dirty
                    // list.
                    ResourceTracker *previousTracker = nullptr;
                    ResourceTracker *currentTracker = resourceTracker->parent->dirtySharedList;
                    bool initializedDirtyRect = false;
                    while (currentTracker != nullptr) {
                        currentTracker->ResetIfOutdated(m_TrackingFrame);

                        if (currentTracker == resourceTracker) {
                            currentTracker->inParentDirtyList = false;

                            if (previousTracker != nullptr) {
                                previousTracker->nextShared = currentTracker->nextShared;
                            } else {
                                resourceTracker->parent->dirtySharedList = currentTracker->nextShared;
                            }

                            currentTracker = currentTracker->nextShared;
                        } else {
                            if (initializedDirtyRect) {
                                resourceTracker->parent->textureSliceOrDirtyRect =
                                    resourceTracker->parent->textureSliceOrDirtyRect.Merge(
                                        currentTracker->textureSliceOrDirtyRect);
                            } else {
                                resourceTracker->parent->textureSliceOrDirtyRect =
                                    currentTracker->textureSliceOrDirtyRect;
                                initializedDirtyRect = true;
                            }

                            previousTracker = currentTracker;
                            currentTracker = currentTracker->nextShared;
                        }
                    }
                }
            } else {
                if (resourceTracker->parent->dirtySharedList != nullptr &&
                    resourceTracker->parent->textureSliceOrDirtyRect.Intersects(
                        resourceTracker->textureSliceOrDirtyRect)) {
                    // There's an intersection with the current dirty area of the parent and the slice. We must verify
                    // if the intersection is against a slice that was used in this command or not. Any slice we can
                    // find that wasn't used by this command must be reverted to the layout of the parent.
                    ResourceTracker *previousTracker = nullptr;
                    ResourceTracker *currentTracker = resourceTracker->parent->dirtySharedList;
                    bool initializedDirtyRect = false;
                    while (currentTracker != nullptr) {
                        currentTracker->ResetIfOutdated(m_TrackingFrame);

                        if (currentTracker->textureSliceOrDirtyRect.Intersects(
                                resourceTracker->textureSliceOrDirtyRect)) {
                            if (currentTracker->commandFrame == m_TrackingFrame &&
                                currentTracker->textureSliceCommandIndex == commandIndex) {
                                RUNIC_LOG_ERROR("RUNIC: render graph: Texture slices that overlap can't be used in the "
                                                "same command.");
                                return;
                            } else {
                                // Delete the slice from the dirty list and revert it to the usage of the parent.
                                if (currentTracker->textureDriverId.id != 0) {
                                    AddTextureBarrierToCommand(
                                        currentTracker->textureDriverId, currentTracker->usageAccess, newUsageAccess,
                                        currentTracker->usage, resourceTracker->parent->usage,
                                        currentTracker->textureSubresources, m_CommandNormalizationBarriers,
                                        command->normalizationBarrierIndex, command->normalizationBarrierCount);

                                    // Merge the area of the slice with the current tracking area of the command and
                                    // indicate it's a write usage as well.
                                    searchTrackerRect =
                                        searchTrackerRect.Merge(currentTracker->textureSliceOrDirtyRect);
                                    writeUsage = true;
                                }

                                currentTracker->inParentDirtyList = false;

                                if (previousTracker != nullptr) {
                                    previousTracker->nextShared = currentTracker->nextShared;
                                } else {
                                    resourceTracker->parent->dirtySharedList = currentTracker->nextShared;
                                }

                                currentTracker = currentTracker->nextShared;
                            }
                        } else {
                            // Recalculate the dirty rect of the parent so the deleted slices are excluded.
                            if (initializedDirtyRect) {
                                resourceTracker->parent->textureSliceOrDirtyRect =
                                    resourceTracker->parent->textureSliceOrDirtyRect.Merge(
                                        currentTracker->textureSliceOrDirtyRect);
                            } else {
                                resourceTracker->parent->textureSliceOrDirtyRect =
                                    currentTracker->textureSliceOrDirtyRect;
                                initializedDirtyRect = true;
                            }

                            previousTracker = currentTracker;
                            currentTracker = currentTracker->nextShared;
                        }
                    }
                }

                // If it wasn't in the list, assume the usage is the same as the parent. Consider the parent's current
                // usage access as its own.
                resourceTracker->usage = resourceTracker->parent->usage;
                resourceTracker->usageAccess = resourceTracker->parent->usageAccess;

                if (resourceTracker->usage != newResourceUsage) {
                    // Insert to the dirty list if the requested usage is different.
                    resourceTracker->nextShared = resourceTracker->parent->dirtySharedList;
                    resourceTracker->parent->dirtySharedList = resourceTracker;
                    resourceTracker->inParentDirtyList = true;
                    // Godot tests the list after setting it, so the merge branch always runs (kept as Godot has it).
                    if (resourceTracker->parent->dirtySharedList != nullptr) {
                        resourceTracker->parent->textureSliceOrDirtyRect =
                            resourceTracker->parent->textureSliceOrDirtyRect.Merge(
                                resourceTracker->textureSliceOrDirtyRect);
                    } else {
                        resourceTracker->parent->textureSliceOrDirtyRect = resourceTracker->textureSliceOrDirtyRect;
                    }
                }
            }
        } else {
            ResourceTracker *currentTracker = resourceTracker->dirtySharedList;
            if (currentTracker != nullptr) {
                // Consider the usage as write if we must transition any of the slices.
                writeUsage = true;
            }

            while (currentTracker != nullptr) {
                currentTracker->ResetIfOutdated(m_TrackingFrame);

                if (currentTracker->textureDriverId.id != 0) {
                    // Transition all slices to the layout of the parent resource.
                    AddTextureBarrierToCommand(currentTracker->textureDriverId, currentTracker->usageAccess,
                                               newUsageAccess, currentTracker->usage, resourceTracker->usage,
                                               currentTracker->textureSubresources, m_CommandNormalizationBarriers,
                                               command->normalizationBarrierIndex, command->normalizationBarrierCount);
                }

                currentTracker->inParentDirtyList = false;
                currentTracker = currentTracker->nextShared;
            }

            resourceTracker->dirtySharedList = nullptr;
        }

        // Use the resource's parent tracker directly for all search operations.
        const bool resourceHasParent = resourceTracker->parent != nullptr;
        ResourceTracker *searchTracker = resourceHasParent ? resourceTracker->parent : resourceTracker;
        const bool differentUsage = resourceTracker->usage != newResourceUsage;
        const bool writeUsageAfterWrite = (writeUsage && searchTracker->writeCommandOrListIndex >= 0);
        if (differentUsage || writeUsageAfterWrite) {
            // A barrier must be pushed if the usage is different of it's a write usage and there was already a command
            // that wrote to this resource previously.
            if (resourceTracker->textureDriverId.id != 0) {
                if (IsEmpty(resourceTracker->usageAccess)) {
                    // FIXME: If the tracker does not know the previous type of usage, assume the generic memory write
                    // one. Tracking access bits across texture slices can be tricky, so this failsafe can be removed
                    // once that's improved.
                    resourceTracker->usageAccess = BarrierAccess::MemoryWrite;
                }

                AddTextureBarrierToCommand(resourceTracker->textureDriverId, resourceTracker->usageAccess,
                                           newUsageAccess, resourceTracker->usage, newResourceUsage,
                                           resourceTracker->textureSubresources, m_CommandTransitionBarriers,
                                           command->transitionBarrierIndex, command->transitionBarrierCount);
            } else if (resourceTracker->bufferDriverId.id != 0) {
                if (kUseBufferBarriers) {
                    AddBufferBarrierToCommand(resourceTracker->bufferDriverId, resourceTracker->usageAccess,
                                              newUsageAccess, command->bufferBarrierIndex, command->bufferBarrierCount);
                }
                // Memory barriers are pushed regardless of buffer barriers being used or not.
                command->memoryBarrier.srcAccess = command->memoryBarrier.srcAccess | resourceTracker->usageAccess;
                command->memoryBarrier.dstAccess = command->memoryBarrier.dstAccess | newUsageAccess;
            } else if (resourceTracker->accelerationStructureDriverId.id != 0) {
                // Make sure the acceleration structure has been built before accessing it from raytracing shaders.
                AddAccelerationStructureBarrierToCommand(
                    resourceTracker->accelerationStructureDriverId, resourceTracker->usageAccess, newUsageAccess,
                    m_CommandAccelerationStructureBarriers, command->accelerationStructureBarrierIndex,
                    command->accelerationStructureBarrierCount);
                command->memoryBarrier.srcAccess = command->memoryBarrier.srcAccess | resourceTracker->usageAccess;
                command->memoryBarrier.dstAccess = command->memoryBarrier.dstAccess | newUsageAccess;
            } else {
                RUNIC_ASSERT(false && "Resource tracker does not contain a valid buffer or texture ID.");
            }
        }

        // Runic (EDT-1): the barrier above waits on the access before this one: for a read after another read, that
        // read, or nothing when the usage is the same, since the first reader after the write carried the write's
        // barrier. But levels sort commands by their dependencies alone: a later reader that depends on less (here
        // only on the write) sorts into an earlier level than that first reader, ahead of its barrier. So every
        // reader of this frame's write carries the write's memory dependency itself; readers sorting into the same
        // level share one barrier. Godot 4.8's graph has this gap (Phase A found it in the editor's two screens,
        // which read one uploaded index buffer); a texture read the same way still relies on the first reader's
        // layout transition.
        if (!writeUsage && searchTracker->writeCommandOrListIndex >= 0 && !IsEmpty(searchTracker->writeAccess)) {
            command->memoryBarrier.srcAccess = command->memoryBarrier.srcAccess | searchTracker->writeAccess;
            command->memoryBarrier.dstAccess = command->memoryBarrier.dstAccess | newUsageAccess;
        }

        // Always update the access of the tracker according to the latest usage.
        resourceTracker->usageAccess = newUsageAccess;

        // Always accumulate the stages of the tracker with the commands that use it.
        searchTracker->currentFrameStages = searchTracker->currentFrameStages | command->selfStages;

        if (!IsEmpty(searchTracker->previousFrameStages)) {
            // Add to the command the stages the tracker was used on in the previous frame.
            command->previousStages = command->previousStages | searchTracker->previousFrameStages;
            searchTracker->previousFrameStages = PipelineStages::None;

            // Runic (REN-6, P54): a slice took its parent's previous-frame stages, but the parent keeps the access it
            // recorded in that frame, and a later barrier of the whole texture this frame would name that access
            // without its stages (Godot 4.8 does: a drawable texture blitted, read back, blitted and read back again
            // waits on a transfer read from the copy stage it no longer names). The access is unknown from here, so
            // the barrier takes Godot's own failsafe for an unknown access across slices (the generic memory write).
            if (resourceHasParent) {
                searchTracker->usageAccess = BarrierAccess::None;
            }
        }

        if (differentUsage) {
            // Even if the usage of the resource isn't a write usage explicitly, a different usage implies a transition
            // and it should therefore be considered a write. However, this is not necessary if the driver does not
            // consider different usages as different states (e.g. no image layouts).
            writeUsage = writeUsage ||
                         (m_DriverTexturesRequireLayoutTransitions && bool(resourceTracker->textureDriverId)) ||
                         m_DriverBuffersRequireTransitions;
            resourceTracker->usage = newResourceUsage;
        }

        const bool writeUsageHasPartialCoverage =
            !differentUsage && CheckCommandPartialCoverage(resourceTracker, commandIndex);
        if (searchTracker->writeCommandOrListIndex >= 0) {
            if (searchTracker->writeCommandListEnabled) {
                // Make this command adjacent to any commands that wrote to this resource and intersect with the slice
                // if it applies. For buffers or textures that never use slices, this list will only be one element
                // long at most.
                std::int32_t previousWriteListIndex = kNoGraphIndex;
                std::int32_t writeListIndex = searchTracker->writeCommandOrListIndex;
                while (writeListIndex >= 0) {
                    const RecordedSliceListNode &writeListNode = m_WriteSliceListNodes[writeListIndex];
                    if (!resourceHasParent || searchTrackerRect.Intersects(writeListNode.subresources)) {
                        if (writeListNode.commandIndex == commandIndex) {
                            if (!resourceHasParent) {
                                RUNIC_LOG_ERROR("RUNIC: render graph: Command can't have itself as a dependency.");
                                return;
                            }
                        } else if (!writeListNode.partialCoverage ||
                                   CheckCommandIntersection(resourceTracker, writeListNode.commandIndex,
                                                            commandIndex)) {
                            CheckDiscardableAttachmentDependency(searchTracker, writeListNode.commandIndex,
                                                                 commandIndex);

                            // Command is dependent on this command. Add this command to the adjacency list of the write
                            // command.
                            AddAdjacentCommand(writeListNode.commandIndex, commandIndex, command);

                            if (resourceHasParent && writeUsage &&
                                searchTrackerRect.Encloses(writeListNode.subresources) &&
                                !writeUsageHasPartialCoverage) {
                                // Eliminate redundant writes from the list.
                                if (previousWriteListIndex >= 0) {
                                    RecordedSliceListNode &previousListNode =
                                        m_WriteSliceListNodes[previousWriteListIndex];
                                    previousListNode.nextListIndex = writeListNode.nextListIndex;
                                } else {
                                    searchTracker->writeCommandOrListIndex = writeListNode.nextListIndex;
                                }

                                writeListIndex = writeListNode.nextListIndex;
                                continue;
                            }
                        }
                    }

                    previousWriteListIndex = writeListIndex;
                    writeListIndex = writeListNode.nextListIndex;
                }
            } else {
                // The index is just the latest command index that wrote to the resource.
                if (searchTracker->writeCommandOrListIndex == commandIndex) {
                    RUNIC_LOG_ERROR("RUNIC: render graph: Command can't have itself as a dependency.");
                    return;
                } else {
                    CheckDiscardableAttachmentDependency(searchTracker, searchTracker->writeCommandOrListIndex,
                                                         commandIndex);
                    AddAdjacentCommand(searchTracker->writeCommandOrListIndex, commandIndex, command);
                }
            }
        }

        if (writeUsage) {
            searchTracker->writeAccess = newUsageAccess; // Runic (EDT-1)
            const bool useWriteList = resourceHasParent || writeUsageHasPartialCoverage;
            if (useWriteList) {
                if (!searchTracker->writeCommandListEnabled && searchTracker->writeCommandOrListIndex >= 0) {
                    // Write command list was not being used but there was a write command recorded. Add a new node
                    // with the entire parent resource's subresources and the recorded command index to the list.
                    const TextureSubresourceRange &trackerSubresources = searchTracker->textureSubresources;
                    const Math::Rect2i trackerRect(
                        int(trackerSubresources.baseMipmap), int(trackerSubresources.baseLayer),
                        int(trackerSubresources.mipmapCount), int(trackerSubresources.layerCount));
                    searchTracker->writeCommandOrListIndex =
                        AddToWriteList(searchTracker->writeCommandOrListIndex, trackerRect, kNoGraphIndex, false);
                }

                searchTracker->writeCommandOrListIndex =
                    AddToWriteList(commandIndex, searchTrackerRect, searchTracker->writeCommandOrListIndex,
                                   writeUsageHasPartialCoverage);
                searchTracker->writeCommandListEnabled = true;
            } else {
                searchTracker->writeCommandOrListIndex = commandIndex;
                searchTracker->writeCommandListEnabled = false;
            }

            // We add this command to the adjacency list of all commands that were reading from the entire resource.
            std::int32_t readFullCommandListIndex = searchTracker->readFullCommandListIndex;
            while (readFullCommandListIndex >= 0) {
                const std::int32_t readFullCommandIndex = m_CommandListNodes[readFullCommandListIndex].commandIndex;
                const std::int32_t readFullNextIndex = m_CommandListNodes[readFullCommandListIndex].nextListIndex;
                if (readFullCommandIndex == commandIndex) {
                    if (!resourceHasParent) {
                        // Only slices are allowed to be in different usages in the same command as they are guaranteed
                        // to have no overlap in the same command.
                        RUNIC_LOG_ERROR("RUNIC: render graph: Command can't have itself as a dependency.");
                        return;
                    }
                } else {
                    // Add this command to the adjacency list of each command that was reading this resource.
                    AddAdjacentCommand(readFullCommandIndex, commandIndex, command);
                }

                readFullCommandListIndex = readFullNextIndex;
            }

            if (!useWriteList) {
                // Clear the full list if this resource is not a slice.
                searchTracker->readFullCommandListIndex = kNoGraphIndex;
            }

            // We add this command to the adjacency list of all commands that were reading from resource slices.
            std::int32_t previousSliceCommandListIndex = kNoGraphIndex;
            std::int32_t readSliceCommandListIndex = searchTracker->readSliceCommandListIndex;
            while (readSliceCommandListIndex >= 0) {
                const RecordedSliceListNode &readListNode = m_ReadSliceListNodes[readSliceCommandListIndex];
                if (!useWriteList || searchTrackerRect.Encloses(readListNode.subresources)) {
                    if (previousSliceCommandListIndex >= 0) {
                        // Erase this element and connect the previous one to the next element.
                        m_ReadSliceListNodes[previousSliceCommandListIndex].nextListIndex = readListNode.nextListIndex;
                    } else {
                        // Erase this element from the head of the list.
                        RUNIC_ASSERT(searchTracker->readSliceCommandListIndex == readSliceCommandListIndex);
                        searchTracker->readSliceCommandListIndex = readListNode.nextListIndex;
                    }

                    // Advance to the next element.
                    readSliceCommandListIndex = readListNode.nextListIndex;
                } else {
                    previousSliceCommandListIndex = readSliceCommandListIndex;
                    readSliceCommandListIndex = readListNode.nextListIndex;
                }

                if (!resourceHasParent || searchTrackerRect.Intersects(readListNode.subresources)) {
                    // Add this command to the adjacency list of each command that was reading this resource.
                    // We only add the dependency if there's an intersection between slices or this resource isn't a
                    // slice.
                    AddAdjacentCommand(readListNode.commandIndex, commandIndex, command);
                }
            }
        } else if (resourceHasParent) {
            // We add a read dependency to the tracker to indicate this command reads from the resource slice.
            searchTracker->readSliceCommandListIndex =
                AddToSliceReadList(commandIndex, resourceTrackerRect, searchTracker->readSliceCommandListIndex);
        } else {
            // We add a read dependency to the tracker to indicate this command reads from the entire resource.
            searchTracker->readFullCommandListIndex =
                AddToCommandList(commandIndex, searchTracker->readFullCommandListIndex);
        }
    }
}

void RenderGraph::AddTextureBarrierToCommand(DriverTextureId textureId, BarrierAccess srcAccess,
                                             BarrierAccess dstAccess, ResourceUsage prevUsage, ResourceUsage nextUsage,
                                             TextureSubresourceRange subresources,
                                             std::vector<TextureBarrier> &barrierVector, std::int32_t &barrierIndex,
                                             std::int32_t &barrierCount) {
    if (!m_DriverHonorsBarriers) {
        return;
    }

    if (barrierIndex < 0) {
        barrierIndex = std::int32_t(barrierVector.size());
    }

    TextureBarrier textureBarrier;
    textureBarrier.texture = textureId;
    textureBarrier.srcAccess = srcAccess;
    textureBarrier.dstAccess = dstAccess;
    textureBarrier.prevLayout = UsageToImageLayout(prevUsage);
    textureBarrier.nextLayout = UsageToImageLayout(nextUsage);
    textureBarrier.subresources = subresources;
    barrierVector.push_back(textureBarrier);
    barrierCount++;
}

void RenderGraph::AddBufferBarrierToCommand(DriverBufferId bufferId, BarrierAccess srcAccess, BarrierAccess dstAccess,
                                            std::int32_t &barrierIndex, std::int32_t &barrierCount) {
    if (!m_DriverHonorsBarriers) {
        return;
    }

    if (barrierIndex < 0) {
        barrierIndex = std::int32_t(m_CommandBufferBarriers.size());
    }

    BufferBarrier bufferBarrier;
    bufferBarrier.buffer = bufferId;
    bufferBarrier.srcAccess = srcAccess;
    bufferBarrier.dstAccess = dstAccess;
    bufferBarrier.offset = 0;
    bufferBarrier.size = kBufferWholeSize;
    m_CommandBufferBarriers.push_back(bufferBarrier);
    barrierCount++;
}

void RenderGraph::AddAccelerationStructureBarrierToCommand(DriverAccelerationStructureId accelerationStructureId,
                                                           BarrierAccess srcAccess, BarrierAccess dstAccess,
                                                           std::vector<AccelerationStructureBarrier> &barrierVector,
                                                           std::int32_t &barrierIndex, std::int32_t &barrierCount) {
    if (!m_DriverHonorsBarriers) {
        return;
    }

    if (barrierIndex < 0) {
        barrierIndex = std::int32_t(barrierVector.size());
    }

    AccelerationStructureBarrier accelBarrier;
    accelBarrier.accelerationStructure = accelerationStructureId;
    accelBarrier.srcAccess = srcAccess;
    accelBarrier.dstAccess = dstAccess;
    accelBarrier.offset = 0;
    accelBarrier.size = kBufferWholeSize;
    barrierVector.push_back(accelBarrier);
    barrierCount++;
}

void RenderGraph::RunRaytracingListCommand(DriverCommandBufferId commandBuffer, const std::uint8_t *instructionData,
                                           std::uint32_t instructionDataSize) {
    std::uint32_t instructionDataCursor = 0;
    while (instructionDataCursor < instructionDataSize) {
        RUNIC_ASSERT((instructionDataCursor + sizeof(RaytracingListInstruction)) <= instructionDataSize);

        const RaytracingListInstruction *instruction =
            reinterpret_cast<const RaytracingListInstruction *>(&instructionData[instructionDataCursor]);
        switch (instruction->type) {
        case RaytracingListInstruction::Type::BindPipeline: {
            const auto *bindPipelineInstruction =
                reinterpret_cast<const RaytracingListBindPipelineInstruction *>(instruction);
            m_Driver->CommandBindRaytracingPipeline(commandBuffer, bindPipelineInstruction->pipeline);
            instructionDataCursor += sizeof(RaytracingListBindPipelineInstruction);
        } break;
        case RaytracingListInstruction::Type::BindUniformSet: {
            const auto *bindUniformSetInstruction =
                reinterpret_cast<const RaytracingListBindUniformSetInstruction *>(instruction);
            m_Driver->CommandBindRaytracingUniformSet(commandBuffer, bindUniformSetInstruction->uniformSet,
                                                      bindUniformSetInstruction->shader,
                                                      bindUniformSetInstruction->setIndex);
            instructionDataCursor += sizeof(RaytracingListBindUniformSetInstruction);
        } break;
        case RaytracingListInstruction::Type::TraceRays: {
            const auto *traceRaysInstruction =
                reinterpret_cast<const RaytracingListTraceRaysInstruction *>(instruction);
            m_Driver->CommandTraceRays(commandBuffer, traceRaysInstruction->raygenSbt, traceRaysInstruction->missSbt,
                                       traceRaysInstruction->hitSbt, traceRaysInstruction->width,
                                       traceRaysInstruction->height, traceRaysInstruction->depth);
            instructionDataCursor += sizeof(RaytracingListTraceRaysInstruction);
        } break;
        case RaytracingListInstruction::Type::SetPushConstant: {
            const auto *setPushConstantInstruction =
                reinterpret_cast<const RaytracingListSetPushConstantInstruction *>(instruction);
            const std::span<const std::uint32_t> pushConstantDataView(
                reinterpret_cast<const std::uint32_t *>(setPushConstantInstruction->Data()),
                setPushConstantInstruction->size / sizeof(std::uint32_t));
            m_Driver->CommandBindPushConstants(commandBuffer, setPushConstantInstruction->shader, 0,
                                               pushConstantDataView);
            instructionDataCursor += sizeof(RaytracingListSetPushConstantInstruction);
            instructionDataCursor += setPushConstantInstruction->size;
        } break;
        case RaytracingListInstruction::Type::UniformSetPrepareForUse: {
            const auto *uniformSetPrepareForUseInstruction =
                reinterpret_cast<const RaytracingListUniformSetPrepareForUseInstruction *>(instruction);
            m_Driver->CommandUniformSetPrepareForUse(commandBuffer, uniformSetPrepareForUseInstruction->uniformSet,
                                                     uniformSetPrepareForUseInstruction->shader,
                                                     uniformSetPrepareForUseInstruction->setIndex);
            instructionDataCursor += sizeof(RaytracingListUniformSetPrepareForUseInstruction);
        } break;
        default:
            RUNIC_ASSERT(false && "Unknown raytracing list instruction type.");
            return;
        }
    }
}

void RenderGraph::RunComputeListCommand(DriverCommandBufferId commandBuffer, const std::uint8_t *instructionData,
                                        std::uint32_t instructionDataSize) {
    std::uint32_t instructionDataCursor = 0;
    while (instructionDataCursor < instructionDataSize) {
        RUNIC_ASSERT((instructionDataCursor + sizeof(ComputeListInstruction)) <= instructionDataSize);

        const ComputeListInstruction *instruction =
            reinterpret_cast<const ComputeListInstruction *>(&instructionData[instructionDataCursor]);
        switch (instruction->type) {
        case ComputeListInstruction::Type::BindPipeline: {
            const auto *bindPipelineInstruction =
                reinterpret_cast<const ComputeListBindPipelineInstruction *>(instruction);
            m_Driver->CommandBindComputePipeline(commandBuffer, bindPipelineInstruction->pipeline);
            instructionDataCursor += sizeof(ComputeListBindPipelineInstruction);
        } break;
        case ComputeListInstruction::Type::BindUniformSets: {
            const auto *bindUniformSetsInstruction =
                reinterpret_cast<const ComputeListBindUniformSetsInstruction *>(instruction);
            m_Driver->CommandBindComputeUniformSets(
                commandBuffer,
                std::span<const DriverUniformSetId>(bindUniformSetsInstruction->UniformSetIds(),
                                                    bindUniformSetsInstruction->setCount),
                bindUniformSetsInstruction->shader, bindUniformSetsInstruction->firstSetIndex,
                bindUniformSetsInstruction->setCount, bindUniformSetsInstruction->dynamicOffsetsMask);
            instructionDataCursor += sizeof(ComputeListBindUniformSetsInstruction) +
                                     sizeof(DriverUniformSetId) * bindUniformSetsInstruction->setCount;
        } break;
        case ComputeListInstruction::Type::Dispatch: {
            const auto *dispatchInstruction = reinterpret_cast<const ComputeListDispatchInstruction *>(instruction);
            m_Driver->CommandComputeDispatch(commandBuffer, dispatchInstruction->xGroups, dispatchInstruction->yGroups,
                                             dispatchInstruction->zGroups);
            instructionDataCursor += sizeof(ComputeListDispatchInstruction);
        } break;
        case ComputeListInstruction::Type::DispatchIndirect: {
            const auto *dispatchIndirectInstruction =
                reinterpret_cast<const ComputeListDispatchIndirectInstruction *>(instruction);
            m_Driver->CommandComputeDispatchIndirect(commandBuffer, dispatchIndirectInstruction->buffer,
                                                     dispatchIndirectInstruction->offset);
            instructionDataCursor += sizeof(ComputeListDispatchIndirectInstruction);
        } break;
        case ComputeListInstruction::Type::SetPushConstant: {
            const auto *setPushConstantInstruction =
                reinterpret_cast<const ComputeListSetPushConstantInstruction *>(instruction);
            const std::span<const std::uint32_t> pushConstantDataView(
                reinterpret_cast<const std::uint32_t *>(setPushConstantInstruction->Data()),
                setPushConstantInstruction->size / sizeof(std::uint32_t));
            m_Driver->CommandBindPushConstants(commandBuffer, setPushConstantInstruction->shader, 0,
                                               pushConstantDataView);
            instructionDataCursor += sizeof(ComputeListSetPushConstantInstruction);
            instructionDataCursor += setPushConstantInstruction->size;
        } break;
        case ComputeListInstruction::Type::UniformSetPrepareForUse: {
            const auto *uniformSetPrepareForUseInstruction =
                reinterpret_cast<const ComputeListUniformSetPrepareForUseInstruction *>(instruction);
            m_Driver->CommandUniformSetPrepareForUse(commandBuffer, uniformSetPrepareForUseInstruction->uniformSet,
                                                     uniformSetPrepareForUseInstruction->shader,
                                                     uniformSetPrepareForUseInstruction->setIndex);
            instructionDataCursor += sizeof(ComputeListUniformSetPrepareForUseInstruction);
        } break;
        default:
            RUNIC_ASSERT(false && "Unknown compute list instruction type.");
            return;
        }

        instructionDataCursor = GraphAlign(instructionDataCursor);
    }
}

void RenderGraph::GetDrawListRenderPassAndFramebuffer(const RecordedDrawListCommand *drawListCommand,
                                                      DriverRenderPassId &renderPass,
                                                      DriverFramebufferId &framebuffer) {
    // Max number of attachments that can be encoded into the key.
    constexpr std::uint32_t kMaxKeyAttachments = 21;
    // Bits per attachment in the key: the load op in two, the store op in one.
    constexpr std::uint32_t kKeyBitsPerAttachment = 3;
    constexpr std::uint32_t kKeyStoreOpShift = 2;
    RUNIC_ASSERT(drawListCommand->trackersCount <= kMaxKeyAttachments &&
                 "Max number of attachments that can be encoded into the key.");

    // Build a unique key from the load and store ops for each attachment.
    const AttachmentLoadOp *loadOps = drawListCommand->LoadOps();
    const AttachmentStoreOp *storeOps = drawListCommand->StoreOps();
    std::uint64_t key = 0;
    for (std::uint32_t i = 0; i < drawListCommand->trackersCount; i++) {
        key |= std::uint64_t(loadOps[i]) << (i * kKeyBitsPerAttachment);
        key |= std::uint64_t(storeOps[i]) << (i * kKeyBitsPerAttachment + kKeyStoreOpShift);
    }

    // Check the storage map if the render pass and the framebuffer needs to be created.
    FramebufferCache *framebufferCache = drawListCommand->framebufferCache;
    auto it = framebufferCache->storageMap.find(key);
    if (it == framebufferCache->storageMap.end()) {
        FramebufferStorage storage;
        const std::span<const AttachmentLoadOp> loadOpsView(loadOps, drawListCommand->trackersCount);
        const std::span<const AttachmentStoreOp> storeOpsView(storeOps, drawListCommand->trackersCount);
        storage.renderPass = m_RenderPassCreationFunction(m_Driver, loadOpsView, storeOpsView,
                                                          framebufferCache->renderPassCreationUserData);
        if (!storage.renderPass) {
            RUNIC_LOG_ERROR("RUNIC: render graph: the render pass of a framebuffer cache couldn't be created");
            return;
        }

        storage.framebuffer = m_Driver->FramebufferCreate(storage.renderPass, framebufferCache->textures,
                                                          framebufferCache->width, framebufferCache->height);
        if (!storage.framebuffer) {
            RUNIC_LOG_ERROR("RUNIC: render graph: the framebuffer of a framebuffer cache couldn't be created");
            return;
        }

        it = framebufferCache->storageMap.insert({key, storage}).first;
    }

    renderPass = it->second.renderPass;
    framebuffer = it->second.framebuffer;
}

namespace {
// Godot's PRINT_DRAW_LIST_STATS counter.
std::uint32_t s_DrawListTotalSize = 0;

// Godot's String(Rect2i): "[P: (x, y), S: (w, h)]".
std::string RectToString(const Math::Rect2i &rect) {
    return "[P: (" + std::to_string(rect.position.x) + ", " + std::to_string(rect.position.y) + "), S: (" +
           std::to_string(rect.size.x) + ", " + std::to_string(rect.size.y) + ")]";
}

// Godot's String(Color): "(r, g, b, a)".
std::string ColorToString(const ClearColor &color) {
    return "(" + std::to_string(color.r) + ", " + std::to_string(color.g) + ", " + std::to_string(color.b) + ", " +
           std::to_string(color.a) + ")";
}
} // namespace

void RenderGraph::RunDrawListCommand(DriverCommandBufferId commandBuffer, const std::uint8_t *instructionData,
                                     std::uint32_t instructionDataSize) {
    if (kPrintDrawListStats) {
        s_DrawListTotalSize += instructionDataSize;
    }

    std::uint32_t instructionDataCursor = 0;
    while (instructionDataCursor < instructionDataSize) {
        RUNIC_ASSERT((instructionDataCursor + sizeof(DrawListInstruction)) <= instructionDataSize);

        const DrawListInstruction *instruction =
            reinterpret_cast<const DrawListInstruction *>(&instructionData[instructionDataCursor]);
        switch (instruction->type) {
        case DrawListInstruction::Type::BindIndexBuffer: {
            const auto *bindIndexBufferInstruction =
                reinterpret_cast<const DrawListBindIndexBufferInstruction *>(instruction);
            m_Driver->CommandRenderBindIndexBuffer(commandBuffer, bindIndexBufferInstruction->buffer,
                                                   bindIndexBufferInstruction->format,
                                                   bindIndexBufferInstruction->offset);
            instructionDataCursor += sizeof(DrawListBindIndexBufferInstruction);
        } break;
        case DrawListInstruction::Type::BindPipeline: {
            const auto *bindPipelineInstruction =
                reinterpret_cast<const DrawListBindPipelineInstruction *>(instruction);
            m_Driver->CommandBindRenderPipeline(commandBuffer, bindPipelineInstruction->pipeline);
            instructionDataCursor += sizeof(DrawListBindPipelineInstruction);
        } break;
        case DrawListInstruction::Type::BindUniformSets: {
            const auto *bindUniformSetsInstruction =
                reinterpret_cast<const DrawListBindUniformSetsInstruction *>(instruction);
            m_Driver->CommandBindRenderUniformSets(
                commandBuffer,
                std::span<const DriverUniformSetId>(bindUniformSetsInstruction->UniformSetIds(),
                                                    bindUniformSetsInstruction->setCount),
                bindUniformSetsInstruction->shader, bindUniformSetsInstruction->firstSetIndex,
                bindUniformSetsInstruction->setCount, bindUniformSetsInstruction->dynamicOffsetsMask);
            instructionDataCursor += sizeof(DrawListBindUniformSetsInstruction) +
                                     sizeof(DriverUniformSetId) * bindUniformSetsInstruction->setCount;
        } break;
        case DrawListInstruction::Type::BindVertexBuffers: {
            const auto *bindVertexBuffersInstruction =
                reinterpret_cast<const DrawListBindVertexBuffersInstruction *>(instruction);
            m_Driver->CommandRenderBindVertexBuffers(commandBuffer, bindVertexBuffersInstruction->vertexBuffersCount,
                                                     bindVertexBuffersInstruction->VertexBuffers(),
                                                     bindVertexBuffersInstruction->VertexBufferOffsets(),
                                                     bindVertexBuffersInstruction->dynamicOffsetsMask);
            instructionDataCursor += sizeof(DrawListBindVertexBuffersInstruction);
            instructionDataCursor += sizeof(DriverBufferId) * bindVertexBuffersInstruction->vertexBuffersCount;
            instructionDataCursor += sizeof(std::uint64_t) * bindVertexBuffersInstruction->vertexBuffersCount;
        } break;
        case DrawListInstruction::Type::ClearAttachments: {
            const auto *clearAttachmentsInstruction =
                reinterpret_cast<const DrawListClearAttachmentsInstruction *>(instruction);
            const std::span<const AttachmentClear> attachmentsClearView(
                clearAttachmentsInstruction->AttachmentsClear(), clearAttachmentsInstruction->attachmentsClearCount);
            const std::span<const Math::Rect2i> attachmentsClearRectView(
                clearAttachmentsInstruction->AttachmentsClearRect(),
                clearAttachmentsInstruction->attachmentsClearRectCount);
            m_Driver->CommandRenderClearAttachments(commandBuffer, attachmentsClearView, attachmentsClearRectView);
            instructionDataCursor += sizeof(DrawListClearAttachmentsInstruction);
            instructionDataCursor += sizeof(AttachmentClear) * clearAttachmentsInstruction->attachmentsClearCount;
            instructionDataCursor += sizeof(Math::Rect2i) * clearAttachmentsInstruction->attachmentsClearRectCount;
        } break;
        case DrawListInstruction::Type::Draw: {
            const auto *drawInstruction = reinterpret_cast<const DrawListDrawInstruction *>(instruction);
            m_Driver->CommandRenderDraw(commandBuffer, drawInstruction->vertexCount, drawInstruction->instanceCount, 0,
                                        0);
            instructionDataCursor += sizeof(DrawListDrawInstruction);
        } break;
        case DrawListInstruction::Type::DrawIndexed: {
            const auto *drawIndexedInstruction = reinterpret_cast<const DrawListDrawIndexedInstruction *>(instruction);
            m_Driver->CommandRenderDrawIndexed(commandBuffer, drawIndexedInstruction->indexCount,
                                               drawIndexedInstruction->instanceCount,
                                               drawIndexedInstruction->firstIndex, 0, 0);
            instructionDataCursor += sizeof(DrawListDrawIndexedInstruction);
        } break;
        case DrawListInstruction::Type::DrawIndirect: {
            const auto *drawIndirectInstruction =
                reinterpret_cast<const DrawListDrawIndirectInstruction *>(instruction);
            m_Driver->CommandRenderDrawIndirect(commandBuffer, drawIndirectInstruction->buffer,
                                                drawIndirectInstruction->offset, drawIndirectInstruction->drawCount,
                                                drawIndirectInstruction->stride);
            instructionDataCursor += sizeof(DrawListDrawIndirectInstruction);
        } break;
        case DrawListInstruction::Type::DrawIndexedIndirect: {
            const auto *drawIndexedIndirectInstruction =
                reinterpret_cast<const DrawListDrawIndexedIndirectInstruction *>(instruction);
            m_Driver->CommandRenderDrawIndexedIndirect(
                commandBuffer, drawIndexedIndirectInstruction->buffer, drawIndexedIndirectInstruction->offset,
                drawIndexedIndirectInstruction->drawCount, drawIndexedIndirectInstruction->stride);
            instructionDataCursor += sizeof(DrawListDrawIndexedIndirectInstruction);
        } break;
        case DrawListInstruction::Type::ExecuteCommands: {
            const auto *executeCommandsInstruction =
                reinterpret_cast<const DrawListExecuteCommandsInstruction *>(instruction);
            m_Driver->CommandBufferExecuteSecondary(commandBuffer,
                                                    SpanOfOne(executeCommandsInstruction->commandBuffer));
            instructionDataCursor += sizeof(DrawListExecuteCommandsInstruction);
        } break;
        case DrawListInstruction::Type::NextSubpass: {
            const auto *nextSubpassInstruction = reinterpret_cast<const DrawListNextSubpassInstruction *>(instruction);
            m_Driver->CommandNextRenderSubpass(commandBuffer, nextSubpassInstruction->commandBufferType);
            instructionDataCursor += sizeof(DrawListNextSubpassInstruction);
        } break;
        case DrawListInstruction::Type::SetBlendConstants: {
            const auto *setBlendConstantsInstruction =
                reinterpret_cast<const DrawListSetBlendConstantsInstruction *>(instruction);
            m_Driver->CommandRenderSetBlendConstants(commandBuffer, setBlendConstantsInstruction->color);
            instructionDataCursor += sizeof(DrawListSetBlendConstantsInstruction);
        } break;
        case DrawListInstruction::Type::SetLineWidth: {
            const auto *setLineWidthInstruction =
                reinterpret_cast<const DrawListSetLineWidthInstruction *>(instruction);
            m_Driver->CommandRenderSetLineWidth(commandBuffer, setLineWidthInstruction->width);
            instructionDataCursor += sizeof(DrawListSetLineWidthInstruction);
        } break;
        case DrawListInstruction::Type::SetPushConstant: {
            const auto *setPushConstantInstruction =
                reinterpret_cast<const DrawListSetPushConstantInstruction *>(instruction);
            const std::span<const std::uint32_t> pushConstantDataView(
                reinterpret_cast<const std::uint32_t *>(setPushConstantInstruction->Data()),
                setPushConstantInstruction->size / sizeof(std::uint32_t));
            m_Driver->CommandBindPushConstants(commandBuffer, setPushConstantInstruction->shader, 0,
                                               pushConstantDataView);
            instructionDataCursor += sizeof(DrawListSetPushConstantInstruction);
            instructionDataCursor += setPushConstantInstruction->size;
        } break;
        case DrawListInstruction::Type::SetScissor: {
            const auto *setScissorInstruction = reinterpret_cast<const DrawListSetScissorInstruction *>(instruction);
            m_Driver->CommandRenderSetScissor(commandBuffer, SpanOfOne(setScissorInstruction->rect));
            instructionDataCursor += sizeof(DrawListSetScissorInstruction);
        } break;
        case DrawListInstruction::Type::SetViewport: {
            const auto *setViewportInstruction = reinterpret_cast<const DrawListSetViewportInstruction *>(instruction);
            m_Driver->CommandRenderSetViewport(commandBuffer, SpanOfOne(setViewportInstruction->rect));
            instructionDataCursor += sizeof(DrawListSetViewportInstruction);
        } break;
        case DrawListInstruction::Type::UniformSetPrepareForUse: {
            const auto *uniformSetPrepareForUseInstruction =
                reinterpret_cast<const DrawListUniformSetPrepareForUseInstruction *>(instruction);
            m_Driver->CommandUniformSetPrepareForUse(commandBuffer, uniformSetPrepareForUseInstruction->uniformSet,
                                                     uniformSetPrepareForUseInstruction->shader,
                                                     uniformSetPrepareForUseInstruction->setIndex);
            instructionDataCursor += sizeof(DrawListUniformSetPrepareForUseInstruction);
        } break;
        default:
            RUNIC_ASSERT(false && "Unknown draw list instruction type.");
            return;
        }

        instructionDataCursor = GraphAlign(instructionDataCursor);
    }
}

void RenderGraph::AddDrawListBeginInternal(FramebufferCache *framebufferCache, DriverRenderPassId renderPass,
                                           DriverFramebufferId framebuffer, Math::Rect2i region,
                                           std::span<const AttachmentOperation> attachmentOperations,
                                           std::span<const RenderPassClearValue> attachmentClearValues,
                                           PipelineStages stages, std::uint32_t breadcrumb, bool splitCmdBuffer) {
    RUNIC_ASSERT(attachmentOperations.size() == attachmentClearValues.size());

    m_DrawInstructionList.Clear();
    m_DrawInstructionList.index++;
    m_DrawInstructionList.framebufferCache = framebufferCache;
    m_DrawInstructionList.renderPass = renderPass;
    m_DrawInstructionList.framebuffer = framebuffer;
    m_DrawInstructionList.region = region;
    m_DrawInstructionList.stages = stages;
    m_DrawInstructionList.attachmentOperations.resize(attachmentOperations.size());
    m_DrawInstructionList.attachmentClearValues.resize(attachmentClearValues.size());

    for (std::uint32_t i = 0; i < attachmentOperations.size(); i++) {
        m_DrawInstructionList.attachmentOperations[i] = attachmentOperations[i];
        m_DrawInstructionList.attachmentClearValues[i] = attachmentClearValues[i];
    }

    m_DrawInstructionList.splitCmdBuffer = splitCmdBuffer;

    m_DrawInstructionList.breadcrumb = breadcrumb;

    m_WorkaroundsState.boundAnyDrawListPipeline = false;
}

void RenderGraph::RunSecondaryCommandBufferTask(const SecondaryCommandBuffer *secondary) {
    constexpr std::uint32_t kFirstSubpass = 0;
    m_Driver->CommandBufferBeginSecondary(secondary->commandBuffer, secondary->renderPass, kFirstSubpass,
                                          secondary->framebuffer);
    RunDrawListCommand(secondary->commandBuffer, secondary->instructionData.data(),
                       std::uint32_t(secondary->instructionData.size()));
    m_Driver->CommandBufferEnd(secondary->commandBuffer);
}

void RenderGraph::WaitForSecondaryCommandBufferTasks() {
    for (std::uint32_t i = 0; i < m_Frames[m_Frame].secondaryCommandBuffersUsed; i++) {
        std::unique_ptr<Core::JobGroup> &task = m_Frames[m_Frame].secondaryCommandBuffers[i].task;
        if (task != nullptr) {
            m_WorkerPool->Wait(*task);
            task.reset();
        }
    }
}

void RenderGraph::RunRenderCommands(std::int32_t level, const RecordedCommandSort *sortedCommands,
                                    std::uint32_t sortedCommandsCount, DriverCommandBufferId &commandBuffer,
                                    CommandBufferPool &commandBufferPool, std::int32_t &currentLabelIndex,
                                    std::int32_t &currentLabelLevel) {
    m_Driver->CommandGroupBegin(commandBuffer);
    for (std::uint32_t i = 0; i < sortedCommandsCount; i++) {
        const std::uint32_t commandIndex = sortedCommands[i].index;
        const std::uint32_t commandDataOffset = m_CommandDataOffsets[commandIndex];
        const RecordedCommand *command = reinterpret_cast<const RecordedCommand *>(&m_CommandData[commandDataOffset]);
        RunLabelCommandChange(commandBuffer, command->labelIndex, level, false, true, &sortedCommands[i],
                              sortedCommandsCount - i, currentLabelIndex, currentLabelLevel);

        switch (command->type) {
        case RecordedCommand::Type::BottomLevelAccelerationStructureBuild: {
            const auto *blasBuildCommand =
                reinterpret_cast<const RecordedBottomLevelAccelerationStructureBuildCommand *>(command);
            m_Driver->CommandBuildBlas(commandBuffer, blasBuildCommand->accelerationStructure,
                                       blasBuildCommand->scratchBuffer);
        } break;
        case RecordedCommand::Type::TopLevelAccelerationStructureBuild: {
            const auto *tlasBuildCommand =
                reinterpret_cast<const RecordedTopLevelAccelerationStructureBuildCommand *>(command);
            m_Driver->CommandBuildTlas(commandBuffer, tlasBuildCommand->accelerationStructure,
                                       tlasBuildCommand->scratchBuffer, tlasBuildCommand->instanceBuffer,
                                       tlasBuildCommand->instanceOffset, tlasBuildCommand->instanceCount);
        } break;
        case RecordedCommand::Type::BufferClear: {
            const auto *bufferClearCommand = reinterpret_cast<const RecordedBufferClearCommand *>(command);
            m_Driver->CommandClearBuffer(commandBuffer, bufferClearCommand->buffer, bufferClearCommand->offset,
                                         bufferClearCommand->size);
        } break;
        case RecordedCommand::Type::BufferCopy: {
            const auto *bufferCopyCommand = reinterpret_cast<const RecordedBufferCopyCommand *>(command);
            m_Driver->CommandCopyBuffer(commandBuffer, bufferCopyCommand->source, bufferCopyCommand->destination,
                                        SpanOfOne(bufferCopyCommand->region));
        } break;
        case RecordedCommand::Type::BufferGetData: {
            const auto *bufferGetDataCommand = reinterpret_cast<const RecordedBufferGetDataCommand *>(command);
            m_Driver->CommandCopyBuffer(commandBuffer, bufferGetDataCommand->source, bufferGetDataCommand->destination,
                                        SpanOfOne(bufferGetDataCommand->region));
        } break;
        case RecordedCommand::Type::BufferUpdate: {
            const auto *bufferUpdateCommand = reinterpret_cast<const RecordedBufferUpdateCommand *>(command);
            const RecordedBufferCopy *commandBufferCopies = bufferUpdateCommand->BufferCopies();
            for (std::uint32_t j = 0; j < bufferUpdateCommand->bufferCopiesCount; j++) {
                m_Driver->CommandCopyBuffer(commandBuffer, commandBufferCopies[j].source,
                                            bufferUpdateCommand->destination, SpanOfOne(commandBufferCopies[j].region));
            }
        } break;
        case RecordedCommand::Type::DriverCallback: {
            const auto *driverCallbackCommand = reinterpret_cast<const RecordedDriverCallbackCommand *>(command);
            driverCallbackCommand->callback(m_Driver, commandBuffer, driverCallbackCommand->userdata);
        } break;
        case RecordedCommand::Type::RaytracingList: {
            const auto *raytracingListCommand = reinterpret_cast<const RecordedRaytracingListCommand *>(command);
            RunRaytracingListCommand(commandBuffer, raytracingListCommand->InstructionData(),
                                     raytracingListCommand->instructionDataSize);
        } break;
        case RecordedCommand::Type::ComputeList: {
            if (m_DriverWorkarounds.avoidComputeAfterDraw && m_WorkaroundsState.drawListFound) {
                // Avoid compute after draw workaround. Refer to the comment that enables this in the Vulkan driver for
                // more information.
                m_WorkaroundsState.drawListFound = false;

                // Create or reuse a command buffer and finish recording the current one.
                m_Driver->CommandBufferEnd(commandBuffer);

                while (commandBufferPool.buffersUsed >= commandBufferPool.buffers.size()) {
                    const DriverCommandBufferId newCommandBuffer =
                        m_Driver->CommandBufferCreate(commandBufferPool.pool);
                    const DriverSemaphoreId commandSemaphore = m_Driver->SemaphoreCreate();
                    commandBufferPool.buffers.push_back(newCommandBuffer);
                    commandBufferPool.semaphores.push_back(commandSemaphore);
                }

                // Start recording on the next usable command buffer from the pool.
                const std::uint32_t commandBufferIndex = commandBufferPool.buffersUsed++;
                commandBuffer = commandBufferPool.buffers[commandBufferIndex];
                m_Driver->CommandBufferBegin(commandBuffer);
            }

            const auto *computeListCommand = reinterpret_cast<const RecordedComputeListCommand *>(command);
            m_Driver->CommandBeginComputePass(commandBuffer);
            RunComputeListCommand(commandBuffer, computeListCommand->InstructionData(),
                                  computeListCommand->instructionDataSize);
            m_Driver->CommandEndComputePass(commandBuffer);
        } break;
        case RecordedCommand::Type::DrawList: {
            if (m_DriverWorkarounds.avoidComputeAfterDraw) {
                // Indicate that a draw list was encountered for the workaround.
                m_WorkaroundsState.drawListFound = true;
            }

            const auto *drawListCommand = reinterpret_cast<const RecordedDrawListCommand *>(command);

            if (drawListCommand->splitCmdBuffer) {
                // Create or reuse a command buffer and finish recording the current one.
                m_Driver->CommandBufferEnd(commandBuffer);

                while (commandBufferPool.buffersUsed >= commandBufferPool.buffers.size()) {
                    const DriverCommandBufferId newCommandBuffer =
                        m_Driver->CommandBufferCreate(commandBufferPool.pool);
                    const DriverSemaphoreId commandSemaphore = m_Driver->SemaphoreCreate();
                    commandBufferPool.buffers.push_back(newCommandBuffer);
                    commandBufferPool.semaphores.push_back(commandSemaphore);
                }

                // Start recording on the next usable command buffer from the pool.
                const std::uint32_t commandBufferIndex = commandBufferPool.buffersUsed++;
                commandBuffer = commandBufferPool.buffers[commandBufferIndex];
                m_Driver->CommandBufferBegin(commandBuffer);
            }

            const std::span<const RenderPassClearValue> clearValues(drawListCommand->ClearValues(),
                                                                    drawListCommand->clearValuesCount);
            m_Driver->CommandInsertBreadcrumb(commandBuffer, drawListCommand->breadcrumb);
            DriverRenderPassId renderPass;
            DriverFramebufferId framebuffer;
            if (drawListCommand->framebufferCache != nullptr) {
                GetDrawListRenderPassAndFramebuffer(drawListCommand, renderPass, framebuffer);
            } else {
                renderPass = drawListCommand->renderPass;
                framebuffer = drawListCommand->framebuffer;
            }

            if (framebuffer && renderPass) {
                m_Driver->CommandBeginRenderPass(commandBuffer, renderPass, framebuffer,
                                                 drawListCommand->commandBufferType, drawListCommand->region,
                                                 clearValues);
                RunDrawListCommand(commandBuffer, drawListCommand->InstructionData(),
                                   drawListCommand->instructionDataSize);
                m_Driver->CommandEndRenderPass(commandBuffer);
            }
        } break;
        case RecordedCommand::Type::TextureClearColor: {
            const auto *textureClearColorCommand = reinterpret_cast<const RecordedTextureClearColorCommand *>(command);
            m_Driver->CommandClearColorTexture(commandBuffer, textureClearColorCommand->texture,
                                               TextureLayout::CopyDstOptimal, textureClearColorCommand->color,
                                               textureClearColorCommand->range);
        } break;
        case RecordedCommand::Type::TextureClearDepthStencil: {
            const auto *textureClearDepthStencilCommand =
                reinterpret_cast<const RecordedTextureClearDepthStencilCommand *>(command);
            m_Driver->CommandClearDepthStencilTexture(
                commandBuffer, textureClearDepthStencilCommand->texture, TextureLayout::CopyDstOptimal,
                textureClearDepthStencilCommand->depth, textureClearDepthStencilCommand->stencil,
                textureClearDepthStencilCommand->range);
        } break;
        case RecordedCommand::Type::TextureCopy: {
            const auto *textureCopyCommand = reinterpret_cast<const RecordedTextureCopyCommand *>(command);
            const std::span<const TextureCopyRegion> commandTextureCopyRegionsView(
                textureCopyCommand->TextureCopyRegions(), textureCopyCommand->textureCopyRegionsCount);
            m_Driver->CommandCopyTexture(commandBuffer, textureCopyCommand->fromTexture, TextureLayout::CopySrcOptimal,
                                         textureCopyCommand->toTexture, TextureLayout::CopyDstOptimal,
                                         commandTextureCopyRegionsView);
        } break;
        case RecordedCommand::Type::TextureGetData: {
            const auto *textureGetDataCommand = reinterpret_cast<const RecordedTextureGetDataCommand *>(command);
            const std::span<const BufferTextureCopyRegion> commandBufferTextureCopyRegionsView(
                textureGetDataCommand->BufferTextureCopyRegions(),
                textureGetDataCommand->bufferTextureCopyRegionsCount);
            m_Driver->CommandCopyTextureToBuffer(commandBuffer, textureGetDataCommand->fromTexture,
                                                 TextureLayout::CopySrcOptimal, textureGetDataCommand->toBuffer,
                                                 commandBufferTextureCopyRegionsView);
        } break;
        case RecordedCommand::Type::TextureResolve: {
            const auto *textureResolveCommand = reinterpret_cast<const RecordedTextureResolveCommand *>(command);
            m_Driver->CommandResolveTexture(
                commandBuffer, textureResolveCommand->fromTexture, TextureLayout::ResolveSrcOptimal,
                textureResolveCommand->srcLayer, textureResolveCommand->srcMipmap, textureResolveCommand->toTexture,
                TextureLayout::ResolveDstOptimal, textureResolveCommand->dstLayer, textureResolveCommand->dstMipmap);
        } break;
        case RecordedCommand::Type::TextureUpdate: {
            const auto *textureUpdateCommand = reinterpret_cast<const RecordedTextureUpdateCommand *>(command);
            const RecordedBufferToTextureCopy *commandBufferToTextureCopies =
                textureUpdateCommand->BufferToTextureCopies();
            for (std::uint32_t j = 0; j < textureUpdateCommand->bufferToTextureCopiesCount; j++) {
                m_Driver->CommandCopyBufferToTexture(commandBuffer, commandBufferToTextureCopies[j].fromBuffer,
                                                     textureUpdateCommand->toTexture, TextureLayout::CopyDstOptimal,
                                                     SpanOfOne(commandBufferToTextureCopies[j].region));
            }
        } break;
        case RecordedCommand::Type::CaptureTimestamp: {
            const auto *textureCaptureTimestampCommand =
                reinterpret_cast<const RecordedCaptureTimestampCommand *>(command);
            m_Driver->CommandTimestampWrite(commandBuffer, textureCaptureTimestampCommand->pool,
                                            textureCaptureTimestampCommand->index);
        } break;
        default: {
            RUNIC_ASSERT(false && "Unknown recorded command type.");
            return;
        }
        }
    }
    m_Driver->CommandGroupEnd(commandBuffer);
}

void RenderGraph::RunLabelCommandChange(DriverCommandBufferId commandBuffer, std::int32_t newLabelIndex,
                                        std::int32_t newLevel, bool ignorePreviousValue, bool useLabelForEmpty,
                                        const RecordedCommandSort *sortedCommands, std::uint32_t sortedCommandsCount,
                                        std::int32_t &currentLabelIndex, std::int32_t &currentLabelLevel) {
    if (m_CommandLabelCount == 0) {
        // Ignore any label operations if no labels were pushed.
        return;
    }

    if (ignorePreviousValue || newLabelIndex != currentLabelIndex || newLevel != currentLabelLevel) {
        if (!ignorePreviousValue && (useLabelForEmpty || currentLabelIndex >= 0 || currentLabelLevel >= 0)) {
            // End the current label.
            m_Driver->CommandEndLabel(commandBuffer);
        }

        // The label of the commands that have none.
        constexpr const char *kEmptyLabelName = "Command Graph";
        constexpr LabelColor kEmptyLabelColor{1.0f, 1.0f, 1.0f, 1.0f};

        std::string labelName;
        LabelColor labelColor{0.0f};
        if (newLabelIndex >= 0) {
            const char *labelChars = &m_CommandLabelChars[m_CommandLabelOffsets[newLabelIndex]];
            labelName.append(labelChars);
            labelColor = m_CommandLabelColors[newLabelIndex];
        } else if (useLabelForEmpty) {
            labelName = kEmptyLabelName;
            labelColor = kEmptyLabelColor;
        } else {
            return;
        }

        // Add the level to the name.
        labelName += " (L" + std::to_string(newLevel) + ")";

        if (sortedCommands != nullptr && sortedCommandsCount > 0) {
            // Analyze the commands in the level that have the same label to detect what type of operations are
            // performed.
            bool copyCommands = false;
            bool computeCommands = false;
            bool drawCommands = false;
            bool customCommands = false;
            for (std::uint32_t i = 0; i < sortedCommandsCount; i++) {
                const std::uint32_t commandIndex = sortedCommands[i].index;
                const std::uint32_t commandDataOffset = m_CommandDataOffsets[commandIndex];
                const RecordedCommand *command =
                    reinterpret_cast<const RecordedCommand *>(&m_CommandData[commandDataOffset]);
                if (command->labelIndex != newLabelIndex) {
                    break;
                }

                switch (command->type) {
                case RecordedCommand::Type::BufferClear:
                case RecordedCommand::Type::BufferCopy:
                case RecordedCommand::Type::BufferGetData:
                case RecordedCommand::Type::BufferUpdate:
                case RecordedCommand::Type::TextureClearColor:
                case RecordedCommand::Type::TextureClearDepthStencil:
                case RecordedCommand::Type::TextureCopy:
                case RecordedCommand::Type::TextureGetData:
                case RecordedCommand::Type::TextureResolve:
                case RecordedCommand::Type::TextureUpdate: {
                    copyCommands = true;
                } break;
                case RecordedCommand::Type::ComputeList: {
                    computeCommands = true;
                } break;
                case RecordedCommand::Type::DrawList: {
                    drawCommands = true;
                } break;
                case RecordedCommand::Type::DriverCallback: {
                    customCommands = true;
                } break;
                default: {
                    // Ignore command.
                } break;
                }

                if (copyCommands && computeCommands && drawCommands && customCommands) {
                    // There's no more command types to find.
                    break;
                }
            }

            if (copyCommands || computeCommands || drawCommands || customCommands) {
                // Add the operations to the name.
                const bool plusAfterCopy = copyCommands && (computeCommands || drawCommands || customCommands);
                const bool plusAfterCompute = computeCommands && (drawCommands || customCommands);
                const bool plusAfterDraw = drawCommands && customCommands;
                labelName += " (";
                labelName += copyCommands ? "Copy" : "";
                labelName += plusAfterCopy ? "+" : "";
                labelName += computeCommands ? "Compute" : "";
                labelName += plusAfterCompute ? "+" : "";
                labelName += drawCommands ? "Draw" : "";
                labelName += plusAfterDraw ? "+" : "";
                labelName += customCommands ? "Custom" : "";
                labelName += ")";
            }
        }

        // Start the new label.
        m_Driver->CommandBeginLabel(commandBuffer, labelName.c_str(), labelColor);

        currentLabelIndex = newLabelIndex;
        currentLabelLevel = newLevel;
    }
}

void RenderGraph::BoostPriorityForRenderCommands(RecordedCommandSort *sortedCommands, std::uint32_t sortedCommandsCount,
                                                 std::uint32_t &boostedPriority) {
    if (sortedCommandsCount == 0) {
        return;
    }

    constexpr std::uint32_t kBoostedPriorityValue = 0;
    if (boostedPriority > 0) {
        bool performSort = false;
        for (std::uint32_t j = 0; j < sortedCommandsCount; j++) {
            if (sortedCommands[j].priority == boostedPriority) {
                sortedCommands[j].priority = kBoostedPriorityValue;
                performSort = true;
            }
        }

        if (performSort) {
            // Godot sorts with its SortArray; the order is total (the index breaks ties), so std::sort gives the same.
            std::sort(sortedCommands, sortedCommands + sortedCommandsCount);
        }
    }

    if (sortedCommands[sortedCommandsCount - 1].priority != kBoostedPriorityValue) {
        boostedPriority = sortedCommands[sortedCommandsCount - 1].priority;
    }
}

void RenderGraph::GroupBarriersForRenderCommands(DriverCommandBufferId commandBuffer,
                                                 const RecordedCommandSort *sortedCommands,
                                                 std::uint32_t sortedCommandsCount, bool fullMemoryBarrier) {
    if (!m_DriverHonorsBarriers) {
        return;
    }

    m_BarrierGroup.Clear();
    m_BarrierGroup.srcStages = PipelineStages::TopOfPipe;
    m_BarrierGroup.dstStages = PipelineStages::BottomOfPipe;

    for (std::uint32_t i = 0; i < sortedCommandsCount; i++) {
        const std::uint32_t commandIndex = sortedCommands[i].index;
        const std::uint32_t commandDataOffset = m_CommandDataOffsets[commandIndex];
        const RecordedCommand *command = reinterpret_cast<const RecordedCommand *>(&m_CommandData[commandDataOffset]);

        if (kPrintCommandRecording) {
            RUNIC_LOG_INFO("RUNIC: render graph: Grouping barriers for #{}", commandIndex);
        }

        // Merge command's stage bits with the barrier group.
        m_BarrierGroup.srcStages = m_BarrierGroup.srcStages | command->previousStages;
        m_BarrierGroup.dstStages = m_BarrierGroup.dstStages | command->nextStages;

        // Merge command's memory barrier bits with the barrier group.
        m_BarrierGroup.memoryBarrier.srcAccess =
            m_BarrierGroup.memoryBarrier.srcAccess | command->memoryBarrier.srcAccess;
        m_BarrierGroup.memoryBarrier.dstAccess =
            m_BarrierGroup.memoryBarrier.dstAccess | command->memoryBarrier.dstAccess;

        // Gather texture barriers.
        for (std::int32_t j = 0; j < command->normalizationBarrierCount; j++) {
            const TextureBarrier &recordedBarrier =
                m_CommandNormalizationBarriers[command->normalizationBarrierIndex + j];
            m_BarrierGroup.normalizationBarriers.push_back(recordedBarrier);
            if (kPrintCommandRecording) {
                RUNIC_LOG_INFO("RUNIC: render graph: Normalization Barrier #{}",
                               m_BarrierGroup.normalizationBarriers.size() - 1);
            }
        }

        for (std::int32_t j = 0; j < command->transitionBarrierCount; j++) {
            const TextureBarrier &recordedBarrier = m_CommandTransitionBarriers[command->transitionBarrierIndex + j];
            m_BarrierGroup.transitionBarriers.push_back(recordedBarrier);
            if (kPrintCommandRecording) {
                RUNIC_LOG_INFO("RUNIC: render graph: Transition Barrier #{}",
                               m_BarrierGroup.transitionBarriers.size() - 1);
            }
        }

        if (kUseBufferBarriers) {
            // Gather buffer barriers.
            for (std::int32_t j = 0; j < command->bufferBarrierCount; j++) {
                const BufferBarrier &recordedBarrier = m_CommandBufferBarriers[command->bufferBarrierIndex + j];
                m_BarrierGroup.bufferBarriers.push_back(recordedBarrier);
            }
        }

        // Gather acceleration structure barriers.
        for (std::int32_t j = 0; j < command->accelerationStructureBarrierCount; j++) {
            const AccelerationStructureBarrier &recordedBarrier =
                m_CommandAccelerationStructureBarriers[command->accelerationStructureBarrierIndex + j];
            m_BarrierGroup.accelerationStructureBarriers.push_back(recordedBarrier);
        }
    }

    if (fullMemoryBarrier) {
        m_BarrierGroup.srcStages = PipelineStages::AllCommands;
        m_BarrierGroup.dstStages = PipelineStages::AllCommands;
        m_BarrierGroup.memoryBarrier.srcAccess = BarrierAccess::MemoryRead | BarrierAccess::MemoryWrite;
        m_BarrierGroup.memoryBarrier.dstAccess = BarrierAccess::MemoryRead | BarrierAccess::MemoryWrite;
    }

    const bool isMemoryBarrierEmpty =
        IsEmpty(m_BarrierGroup.memoryBarrier.srcAccess) && IsEmpty(m_BarrierGroup.memoryBarrier.dstAccess);
    const bool areTextureBarriersEmpty =
        m_BarrierGroup.normalizationBarriers.empty() && m_BarrierGroup.transitionBarriers.empty();
    const bool areBufferBarriersEmpty = kUseBufferBarriers ? m_BarrierGroup.bufferBarriers.empty() : true;
    const bool areAccelerationStructureBarriersEmpty = m_BarrierGroup.accelerationStructureBarriers.empty();
    if (isMemoryBarrierEmpty && areTextureBarriersEmpty && areBufferBarriersEmpty &&
        areAccelerationStructureBarriersEmpty) {
        // Commands don't require synchronization.
        return;
    }

    const std::span<const MemoryAccessBarrier> memoryBarriers =
        !isMemoryBarrierEmpty ? SpanOfOne(m_BarrierGroup.memoryBarrier) : std::span<const MemoryAccessBarrier>();
    const std::span<const TextureBarrier> textureBarriers = m_BarrierGroup.normalizationBarriers.empty()
                                                                ? m_BarrierGroup.transitionBarriers
                                                                : m_BarrierGroup.normalizationBarriers;
    const std::span<const BufferBarrier> bufferBarriers =
        (kUseBufferBarriers && !areBufferBarriersEmpty) ? std::span<const BufferBarrier>(m_BarrierGroup.bufferBarriers)
                                                        : std::span<const BufferBarrier>();
    const std::span<const AccelerationStructureBarrier> accelerationStructureBarriers =
        !areAccelerationStructureBarriersEmpty
            ? std::span<const AccelerationStructureBarrier>(m_BarrierGroup.accelerationStructureBarriers)
            : std::span<const AccelerationStructureBarrier>();

    m_Driver->CommandPipelineBarrier(commandBuffer, m_BarrierGroup.srcStages, m_BarrierGroup.dstStages, memoryBarriers,
                                     bufferBarriers, textureBarriers, accelerationStructureBarriers);

    const bool separateTextureBarriers =
        !m_BarrierGroup.normalizationBarriers.empty() && !m_BarrierGroup.transitionBarriers.empty();
    if (separateTextureBarriers) {
        m_Driver->CommandPipelineBarrier(commandBuffer, m_BarrierGroup.srcStages, m_BarrierGroup.dstStages,
                                         std::span<const MemoryAccessBarrier>(), std::span<const BufferBarrier>(),
                                         m_BarrierGroup.transitionBarriers,
                                         std::span<const AccelerationStructureBarrier>());
    }
}

void RenderGraph::PrintRenderCommands(const RecordedCommandSort *sortedCommands, std::uint32_t sortedCommandsCount) {
    for (std::uint32_t i = 0; i < sortedCommandsCount; i++) {
        const std::uint32_t commandIndex = sortedCommands[i].index;
        const std::uint32_t commandLevel = sortedCommands[i].level;
        const std::uint32_t commandDataOffset = m_CommandDataOffsets[commandIndex];
        const RecordedCommand *command = reinterpret_cast<const RecordedCommand *>(&m_CommandData[commandDataOffset]);
        switch (command->type) {
        case RecordedCommand::Type::BufferClear: {
            const auto *bufferClearCommand = reinterpret_cast<const RecordedBufferClearCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} BUFFER CLEAR DESTINATION {}", commandIndex, commandLevel,
                           bufferClearCommand->buffer.id);
        } break;
        case RecordedCommand::Type::BufferCopy: {
            const auto *bufferCopyCommand = reinterpret_cast<const RecordedBufferCopyCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} BUFFER COPY SOURCE {} DESTINATION {}", commandIndex,
                           commandLevel, bufferCopyCommand->source.id, bufferCopyCommand->destination.id);
        } break;
        case RecordedCommand::Type::BufferGetData: {
            const auto *bufferGetDataCommand = reinterpret_cast<const RecordedBufferGetDataCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} BUFFER GET DATA DESTINATION {}", commandIndex,
                           commandLevel, bufferGetDataCommand->destination.id);
        } break;
        case RecordedCommand::Type::BufferUpdate: {
            const auto *bufferUpdateCommand = reinterpret_cast<const RecordedBufferUpdateCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} BUFFER UPDATE DESTINATION {} COPIES {}", commandIndex,
                           commandLevel, bufferUpdateCommand->destination.id, bufferUpdateCommand->bufferCopiesCount);
        } break;
        case RecordedCommand::Type::DriverCallback: {
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} DRIVER CALLBACK", commandIndex, commandLevel);
        } break;
        case RecordedCommand::Type::ComputeList: {
            const auto *computeListCommand = reinterpret_cast<const RecordedComputeListCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} COMPUTE LIST SIZE {}", commandIndex, commandLevel,
                           computeListCommand->instructionDataSize);
        } break;
        case RecordedCommand::Type::DrawList: {
            const auto *drawListCommand = reinterpret_cast<const RecordedDrawListCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} DRAW LIST SIZE {}", commandIndex, commandLevel,
                           drawListCommand->instructionDataSize);
        } break;
        case RecordedCommand::Type::TextureClearColor: {
            const auto *textureClearColorCommand = reinterpret_cast<const RecordedTextureClearColorCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} TEXTURE CLEAR COLOR {} COLOR {}", commandIndex,
                           commandLevel, textureClearColorCommand->texture.id,
                           ColorToString(textureClearColorCommand->color));
        } break;
        case RecordedCommand::Type::TextureClearDepthStencil: {
            const auto *textureClearDepthStencilCommand =
                reinterpret_cast<const RecordedTextureClearDepthStencilCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} TEXTURE CLEAR DEPTH STENCIL {} DEPTH {} STENCIL {}",
                           commandIndex, commandLevel, textureClearDepthStencilCommand->texture.id,
                           textureClearDepthStencilCommand->depth, textureClearDepthStencilCommand->stencil);
        } break;
        case RecordedCommand::Type::TextureCopy: {
            const auto *textureCopyCommand = reinterpret_cast<const RecordedTextureCopyCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} TEXTURE COPY FROM {} TO {}", commandIndex, commandLevel,
                           textureCopyCommand->fromTexture.id, textureCopyCommand->toTexture.id);
        } break;
        case RecordedCommand::Type::TextureGetData: {
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} TEXTURE GET DATA", commandIndex, commandLevel);
        } break;
        case RecordedCommand::Type::TextureResolve: {
            const auto *textureResolveCommand = reinterpret_cast<const RecordedTextureResolveCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} TEXTURE RESOLVE FROM {} TO {}", commandIndex, commandLevel,
                           textureResolveCommand->fromTexture.id, textureResolveCommand->toTexture.id);
        } break;
        case RecordedCommand::Type::TextureUpdate: {
            const auto *textureUpdateCommand = reinterpret_cast<const RecordedTextureUpdateCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} TEXTURE UPDATE TO {}", commandIndex, commandLevel,
                           textureUpdateCommand->toTexture.id);
        } break;
        case RecordedCommand::Type::CaptureTimestamp: {
            const auto *textureCaptureTimestampCommand =
                reinterpret_cast<const RecordedCaptureTimestampCommand *>(command);
            RUNIC_LOG_INFO("RUNIC: render graph: {} LEVEL {} CAPTURE TIMESTAMP POOL {} INDEX {}", commandIndex,
                           commandLevel, textureCaptureTimestampCommand->pool.id,
                           textureCaptureTimestampCommand->index);
        } break;
        default:
            RUNIC_ASSERT(false && "Unknown recorded command type.");
            return;
        }
    }
}

void RenderGraph::PrintDrawList(const std::uint8_t *instructionData, std::uint32_t instructionDataSize) {
    std::uint32_t instructionDataCursor = 0;
    while (instructionDataCursor < instructionDataSize) {
        RUNIC_ASSERT((instructionDataCursor + sizeof(DrawListInstruction)) <= instructionDataSize);

        const DrawListInstruction *instruction =
            reinterpret_cast<const DrawListInstruction *>(&instructionData[instructionDataCursor]);
        switch (instruction->type) {
        case DrawListInstruction::Type::BindIndexBuffer: {
            const auto *bindIndexBufferInstruction =
                reinterpret_cast<const DrawListBindIndexBufferInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND INDEX BUFFER ID {} FORMAT {} OFFSET {}",
                           bindIndexBufferInstruction->buffer.id, static_cast<int>(bindIndexBufferInstruction->format),
                           bindIndexBufferInstruction->offset);
            instructionDataCursor += sizeof(DrawListBindIndexBufferInstruction);
        } break;
        case DrawListInstruction::Type::BindPipeline: {
            const auto *bindPipelineInstruction =
                reinterpret_cast<const DrawListBindPipelineInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND PIPELINE ID {}", bindPipelineInstruction->pipeline.id);
            instructionDataCursor += sizeof(DrawListBindPipelineInstruction);
        } break;
        case DrawListInstruction::Type::BindUniformSets: {
            const auto *bindUniformSetsInstruction =
                reinterpret_cast<const DrawListBindUniformSetsInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND UNIFORM SETS COUNT {}", bindUniformSetsInstruction->setCount);
            for (std::uint32_t i = 0; i < bindUniformSetsInstruction->setCount; i++) {
                RUNIC_LOG_INFO("RUNIC: render graph: \tBIND UNIFORM SET ID {} START INDEX {} DYNAMIC_OFFSETS {}",
                               bindUniformSetsInstruction->UniformSetIds()[i].id,
                               bindUniformSetsInstruction->firstSetIndex,
                               bindUniformSetsInstruction->dynamicOffsetsMask);
            }
            instructionDataCursor += sizeof(DrawListBindUniformSetsInstruction) +
                                     sizeof(DriverUniformSetId) * bindUniformSetsInstruction->setCount;
        } break;
        case DrawListInstruction::Type::BindVertexBuffers: {
            const auto *bindVertexBuffersInstruction =
                reinterpret_cast<const DrawListBindVertexBuffersInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND VERTEX BUFFERS COUNT {}",
                           bindVertexBuffersInstruction->vertexBuffersCount);
            instructionDataCursor += sizeof(DrawListBindVertexBuffersInstruction);
            instructionDataCursor += sizeof(DriverBufferId) * bindVertexBuffersInstruction->vertexBuffersCount;
            instructionDataCursor += sizeof(std::uint64_t) * bindVertexBuffersInstruction->vertexBuffersCount;
        } break;
        case DrawListInstruction::Type::ClearAttachments: {
            const auto *clearAttachmentsInstruction =
                reinterpret_cast<const DrawListClearAttachmentsInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tATTACHMENTS CLEAR COUNT {} RECT COUNT {}",
                           clearAttachmentsInstruction->attachmentsClearCount,
                           clearAttachmentsInstruction->attachmentsClearRectCount);
            instructionDataCursor += sizeof(DrawListClearAttachmentsInstruction);
            instructionDataCursor += sizeof(AttachmentClear) * clearAttachmentsInstruction->attachmentsClearCount;
            instructionDataCursor += sizeof(Math::Rect2i) * clearAttachmentsInstruction->attachmentsClearRectCount;
        } break;
        case DrawListInstruction::Type::Draw: {
            const auto *drawInstruction = reinterpret_cast<const DrawListDrawInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tDRAW VERTICES {} INSTANCES {}", drawInstruction->vertexCount,
                           drawInstruction->instanceCount);
            instructionDataCursor += sizeof(DrawListDrawInstruction);
        } break;
        case DrawListInstruction::Type::DrawIndexed: {
            const auto *drawIndexedInstruction = reinterpret_cast<const DrawListDrawIndexedInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tDRAW INDICES {} INSTANCES {} FIRST INDEX {}",
                           drawIndexedInstruction->indexCount, drawIndexedInstruction->instanceCount,
                           drawIndexedInstruction->firstIndex);
            instructionDataCursor += sizeof(DrawListDrawIndexedInstruction);
        } break;
        case DrawListInstruction::Type::DrawIndirect: {
            const auto *drawIndirectInstruction =
                reinterpret_cast<const DrawListDrawIndirectInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tDRAW INDIRECT BUFFER ID {} OFFSET {} DRAW COUNT {} STRIDE {}",
                           drawIndirectInstruction->buffer.id, drawIndirectInstruction->offset,
                           drawIndirectInstruction->drawCount, drawIndirectInstruction->stride);
            instructionDataCursor += sizeof(DrawListDrawIndirectInstruction);
        } break;
        case DrawListInstruction::Type::DrawIndexedIndirect: {
            const auto *drawIndexedIndirectInstruction =
                reinterpret_cast<const DrawListDrawIndexedIndirectInstruction *>(instruction);
            RUNIC_LOG_INFO(
                "RUNIC: render graph: \tDRAW INDEXED INDIRECT BUFFER ID {} OFFSET {} DRAW COUNT {} STRIDE {}",
                drawIndexedIndirectInstruction->buffer.id, drawIndexedIndirectInstruction->offset,
                drawIndexedIndirectInstruction->drawCount, drawIndexedIndirectInstruction->stride);
            instructionDataCursor += sizeof(DrawListDrawIndexedIndirectInstruction);
        } break;
        case DrawListInstruction::Type::ExecuteCommands: {
            RUNIC_LOG_INFO("RUNIC: render graph: \tEXECUTE COMMANDS");
            instructionDataCursor += sizeof(DrawListExecuteCommandsInstruction);
        } break;
        case DrawListInstruction::Type::NextSubpass: {
            RUNIC_LOG_INFO("RUNIC: render graph: \tNEXT SUBPASS");
            instructionDataCursor += sizeof(DrawListNextSubpassInstruction);
        } break;
        case DrawListInstruction::Type::SetBlendConstants: {
            const auto *setBlendConstantsInstruction =
                reinterpret_cast<const DrawListSetBlendConstantsInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tSET BLEND CONSTANTS COLOR {}",
                           ColorToString(setBlendConstantsInstruction->color));
            instructionDataCursor += sizeof(DrawListSetBlendConstantsInstruction);
        } break;
        case DrawListInstruction::Type::SetLineWidth: {
            const auto *setLineWidthInstruction =
                reinterpret_cast<const DrawListSetLineWidthInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tSET LINE WIDTH {}", setLineWidthInstruction->width);
            instructionDataCursor += sizeof(DrawListSetLineWidthInstruction);
        } break;
        case DrawListInstruction::Type::SetPushConstant: {
            const auto *setPushConstantInstruction =
                reinterpret_cast<const DrawListSetPushConstantInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tSET PUSH CONSTANT SIZE {}", setPushConstantInstruction->size);
            instructionDataCursor += sizeof(DrawListSetPushConstantInstruction);
            instructionDataCursor += setPushConstantInstruction->size;
        } break;
        case DrawListInstruction::Type::SetScissor: {
            const auto *setScissorInstruction = reinterpret_cast<const DrawListSetScissorInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tSET SCISSOR {}", RectToString(setScissorInstruction->rect));
            instructionDataCursor += sizeof(DrawListSetScissorInstruction);
        } break;
        case DrawListInstruction::Type::SetViewport: {
            const auto *setViewportInstruction = reinterpret_cast<const DrawListSetViewportInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tSET VIEWPORT {}", RectToString(setViewportInstruction->rect));
            instructionDataCursor += sizeof(DrawListSetViewportInstruction);
        } break;
        case DrawListInstruction::Type::UniformSetPrepareForUse: {
            const auto *uniformSetPrepareForUseInstruction =
                reinterpret_cast<const DrawListUniformSetPrepareForUseInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tUNIFORM SET PREPARE FOR USE ID {} SHADER ID {} INDEX {}",
                           uniformSetPrepareForUseInstruction->uniformSet.id,
                           uniformSetPrepareForUseInstruction->shader.id, uniformSetPrepareForUseInstruction->setIndex);
            instructionDataCursor += sizeof(DrawListUniformSetPrepareForUseInstruction);
        } break;
        default:
            RUNIC_ASSERT(false && "Unknown draw list instruction type.");
            return;
        }

        instructionDataCursor = GraphAlign(instructionDataCursor);
    }
}

void RenderGraph::PrintRaytracingList(const std::uint8_t *instructionData, std::uint32_t instructionDataSize) {
    std::uint32_t instructionDataCursor = 0;
    while (instructionDataCursor < instructionDataSize) {
        RUNIC_ASSERT((instructionDataCursor + sizeof(RaytracingListInstruction)) <= instructionDataSize);

        const RaytracingListInstruction *instruction =
            reinterpret_cast<const RaytracingListInstruction *>(&instructionData[instructionDataCursor]);
        switch (instruction->type) {
        case RaytracingListInstruction::Type::BindPipeline: {
            const auto *bindPipelineInstruction =
                reinterpret_cast<const RaytracingListBindPipelineInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND PIPELINE ID {}", bindPipelineInstruction->pipeline.id);
            instructionDataCursor += sizeof(RaytracingListBindPipelineInstruction);
        } break;
        case RaytracingListInstruction::Type::BindUniformSet: {
            const auto *bindUniformSetInstruction =
                reinterpret_cast<const RaytracingListBindUniformSetInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND UNIFORM SET ID {} SHADER ID {}",
                           bindUniformSetInstruction->uniformSet.id, bindUniformSetInstruction->shader.id);
            instructionDataCursor += sizeof(RaytracingListBindUniformSetInstruction);
        } break;
        case RaytracingListInstruction::Type::SetPushConstant: {
            const auto *setPushConstantInstruction =
                reinterpret_cast<const RaytracingListSetPushConstantInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tSET PUSH CONSTANT SIZE {}", setPushConstantInstruction->size);
            instructionDataCursor += sizeof(RaytracingListSetPushConstantInstruction);
            instructionDataCursor += setPushConstantInstruction->size;
        } break;
        case RaytracingListInstruction::Type::TraceRays: {
            const auto *traceRaysInstruction =
                reinterpret_cast<const RaytracingListTraceRaysInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tTRACE RAYS WIDTH {} HEIGHT {}", traceRaysInstruction->width,
                           traceRaysInstruction->height);
            instructionDataCursor += sizeof(RaytracingListTraceRaysInstruction);
        } break;
        case RaytracingListInstruction::Type::UniformSetPrepareForUse: {
            const auto *uniformSetPrepareForUseInstruction =
                reinterpret_cast<const RaytracingListUniformSetPrepareForUseInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tUNIFORM SET PREPARE FOR USE ID {} SHADER ID {} INDEX {}",
                           uniformSetPrepareForUseInstruction->uniformSet.id,
                           uniformSetPrepareForUseInstruction->shader.id, uniformSetPrepareForUseInstruction->setIndex);
            instructionDataCursor += sizeof(RaytracingListUniformSetPrepareForUseInstruction);
        } break;
        default:
            RUNIC_ASSERT(false && "Unknown raytracing list instruction type.");
            return;
        }
    }
}

void RenderGraph::PrintComputeList(const std::uint8_t *instructionData, std::uint32_t instructionDataSize) {
    std::uint32_t instructionDataCursor = 0;
    while (instructionDataCursor < instructionDataSize) {
        RUNIC_ASSERT((instructionDataCursor + sizeof(ComputeListInstruction)) <= instructionDataSize);

        const ComputeListInstruction *instruction =
            reinterpret_cast<const ComputeListInstruction *>(&instructionData[instructionDataCursor]);
        switch (instruction->type) {
        case ComputeListInstruction::Type::BindPipeline: {
            const auto *bindPipelineInstruction =
                reinterpret_cast<const ComputeListBindPipelineInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND PIPELINE ID {}", bindPipelineInstruction->pipeline.id);
            instructionDataCursor += sizeof(ComputeListBindPipelineInstruction);
        } break;
        case ComputeListInstruction::Type::BindUniformSets: {
            const auto *bindUniformSetsInstruction =
                reinterpret_cast<const ComputeListBindUniformSetsInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tBIND UNIFORM SETS COUNT {}", bindUniformSetsInstruction->setCount);
            for (std::uint32_t i = 0; i < bindUniformSetsInstruction->setCount; i++) {
                RUNIC_LOG_INFO("RUNIC: render graph: \tBIND UNIFORM SET ID {} START INDEX {} DYNAMIC_OFFSETS {}",
                               bindUniformSetsInstruction->UniformSetIds()[i].id,
                               bindUniformSetsInstruction->firstSetIndex,
                               bindUniformSetsInstruction->dynamicOffsetsMask);
            }
            instructionDataCursor += sizeof(ComputeListBindUniformSetsInstruction) +
                                     sizeof(DriverUniformSetId) * bindUniformSetsInstruction->setCount;
        } break;
        case ComputeListInstruction::Type::Dispatch: {
            const auto *dispatchInstruction = reinterpret_cast<const ComputeListDispatchInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tDISPATCH {} {} {}", dispatchInstruction->xGroups,
                           dispatchInstruction->yGroups, dispatchInstruction->zGroups);
            instructionDataCursor += sizeof(ComputeListDispatchInstruction);
        } break;
        case ComputeListInstruction::Type::DispatchIndirect: {
            const auto *dispatchIndirectInstruction =
                reinterpret_cast<const ComputeListDispatchIndirectInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tDISPATCH INDIRECT BUFFER ID {} OFFSET {}",
                           dispatchIndirectInstruction->buffer.id, dispatchIndirectInstruction->offset);
            instructionDataCursor += sizeof(ComputeListDispatchIndirectInstruction);
        } break;
        case ComputeListInstruction::Type::SetPushConstant: {
            const auto *setPushConstantInstruction =
                reinterpret_cast<const ComputeListSetPushConstantInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tSET PUSH CONSTANT SIZE {}", setPushConstantInstruction->size);
            instructionDataCursor += sizeof(ComputeListSetPushConstantInstruction);
            instructionDataCursor += setPushConstantInstruction->size;
        } break;
        case ComputeListInstruction::Type::UniformSetPrepareForUse: {
            const auto *uniformSetPrepareForUseInstruction =
                reinterpret_cast<const ComputeListUniformSetPrepareForUseInstruction *>(instruction);
            RUNIC_LOG_INFO("RUNIC: render graph: \tUNIFORM SET PREPARE FOR USE ID {} SHADER ID {} INDEX {}",
                           uniformSetPrepareForUseInstruction->uniformSet.id,
                           uniformSetPrepareForUseInstruction->shader.id, uniformSetPrepareForUseInstruction->setIndex);
            instructionDataCursor += sizeof(ComputeListUniformSetPrepareForUseInstruction);
        } break;
        default:
            RUNIC_ASSERT(false && "Unknown compute list instruction type.");
            return;
        }

        instructionDataCursor = GraphAlign(instructionDataCursor);
    }
}

void RenderGraph::Initialize(DeviceDriver *driver, RenderPassCreationFunction renderPassCreationFunction,
                             std::uint32_t frameCount, DriverCommandQueueFamilyId secondaryCommandQueueFamily,
                             std::uint32_t secondaryCommandBuffersPerFrame, Core::WorkerPool *workerPool) {
    RUNIC_ASSERT(driver != nullptr);
    RUNIC_ASSERT(renderPassCreationFunction != nullptr);
    RUNIC_ASSERT(frameCount > 0);

    m_Driver = driver;
    m_DriverWorkarounds = driver->GetDriverWorkarounds();
    m_RenderPassCreationFunction = renderPassCreationFunction;
    m_WorkerPool = workerPool;
    m_Frames.resize(frameCount);

    for (std::uint32_t i = 0; i < frameCount; i++) {
        m_Frames[i].secondaryCommandBuffers.resize(secondaryCommandBuffersPerFrame);

        for (std::uint32_t j = 0; j < secondaryCommandBuffersPerFrame; j++) {
            SecondaryCommandBuffer &secondary = m_Frames[i].secondaryCommandBuffers[j];
            secondary.commandPool =
                m_Driver->CommandPoolCreate(secondaryCommandQueueFamily, CommandBufferType::Secondary);
            secondary.commandBuffer = m_Driver->CommandBufferCreate(secondary.commandPool);
            secondary.task.reset();
            secondary.graph = this;
        }
    }

    m_DriverHonorsBarriers = m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers) != 0;
    m_DriverBufferClearsWithCopyEngine = m_Driver->ApiTraitGet(ApiTrait::BufferClearsWithCopyEngine) != 0;
    m_DriverTextureClearsWithCopyEngine = m_Driver->ApiTraitGet(ApiTrait::TextureClearsWithCopyEngine) != 0;
    m_DriverBuffersRequireTransitions = m_Driver->ApiTraitGet(ApiTrait::BuffersRequireTransitions) != 0;
    m_DriverTexturesRequireLayoutTransitions = m_Driver->ApiTraitGet(ApiTrait::TexturesRequireLayoutTransitions) != 0;
}

void RenderGraph::Finalize() {
    if (!m_Frames.empty()) {
        WaitForSecondaryCommandBufferTasks();
    }

    for (Frame &f : m_Frames) {
        for (SecondaryCommandBuffer &secondary : f.secondaryCommandBuffers) {
            if (secondary.commandPool.id != 0) {
                m_Driver->CommandPoolFree(secondary.commandPool);
            }
        }
    }

    m_Frames.clear();
}

void RenderGraph::Begin() {
    m_CommandData.clear();
    m_CommandDataOffsets.clear();
    m_CommandNormalizationBarriers.clear();
    m_CommandTransitionBarriers.clear();
    m_CommandBufferBarriers.clear();
    m_CommandAccelerationStructureBarriers.clear();
    m_CommandLabelChars.clear();
    m_CommandLabelColors.clear();
    m_CommandLabelOffsets.clear();
    m_CommandListNodes.clear();
    m_ReadSliceListNodes.clear();
    m_WriteSliceListNodes.clear();
    m_CommandCount = 0;
    m_CommandLabelCount = 0;
    m_CommandTimestampIndex = kNoGraphIndex;
    m_CommandSynchronizationIndex = kNoGraphIndex;
    m_CommandSynchronizationPending = false;
    m_CommandLabelIndex = kNoGraphIndex;
    m_Frames[m_Frame].secondaryCommandBuffersUsed = 0;
    m_DrawInstructionList.index = 0;
    m_ComputeInstructionList.index = 0;
    m_TrackingFrame++;

    m_WriteDependencyCounters.clear();
}

void RenderGraph::AddBlasBuild(DriverAccelerationStructureId accelerationStructure, DriverBufferId scratchBuffer,
                               ResourceTracker *dstTracker, std::span<ResourceTracker *const> srcTrackers) {
    std::int32_t commandIndex;
    auto *command = static_cast<RecordedBottomLevelAccelerationStructureBuildCommand *>(
        AllocateCommand(sizeof(RecordedBottomLevelAccelerationStructureBuildCommand), commandIndex));
    command->type = RecordedCommand::Type::BottomLevelAccelerationStructureBuild;
    command->selfStages = PipelineStages::AccelerationStructureBuild;
    command->accelerationStructure = accelerationStructure;
    command->scratchBuffer = scratchBuffer;

    thread_local std::vector<ResourceTracker *> trackers;
    thread_local std::vector<ResourceUsage> usages;

    // Sources and destination.
    const std::uint32_t resourceCount = std::uint32_t(srcTrackers.size()) + 1;
    trackers.resize(resourceCount);
    usages.resize(resourceCount);

    for (std::uint32_t i = 0; i < srcTrackers.size(); ++i) {
        trackers[i] = srcTrackers[i];
        usages[i] = ResourceUsage::StorageBufferRead;
    }

    trackers[resourceCount - 1] = dstTracker;
    usages[resourceCount - 1] = ResourceUsage::AccelerationStructureReadWrite;

    AddCommandToGraph(trackers.data(), usages.data(), std::uint32_t(usages.size()), commandIndex, command);
}

void RenderGraph::AddTlasBuild(DriverAccelerationStructureId accelerationStructure, DriverBufferId scratchBuffer,
                               DriverBufferId instanceBuffer, std::uint32_t instanceOffset, std::uint32_t instanceCount,
                               ResourceTracker *dstTracker, std::span<ResourceTracker *const> srcTrackers) {
    std::int32_t commandIndex;
    auto *command = static_cast<RecordedTopLevelAccelerationStructureBuildCommand *>(
        AllocateCommand(sizeof(RecordedTopLevelAccelerationStructureBuildCommand), commandIndex));
    command->type = RecordedCommand::Type::TopLevelAccelerationStructureBuild;
    command->selfStages = PipelineStages::AccelerationStructureBuild;
    command->accelerationStructure = accelerationStructure;
    command->scratchBuffer = scratchBuffer;
    command->instanceBuffer = instanceBuffer;
    command->instanceOffset = instanceOffset;
    command->instanceCount = instanceCount;

    thread_local std::vector<ResourceTracker *> trackers;
    thread_local std::vector<ResourceUsage> usages;

    // Sources and destination.
    const std::uint32_t resourceCount = std::uint32_t(srcTrackers.size()) + 1;
    trackers.resize(resourceCount);
    usages.resize(resourceCount);

    for (std::uint32_t i = 0; i < srcTrackers.size(); ++i) {
        trackers[i] = srcTrackers[i];
        usages[i] = ResourceUsage::AccelerationStructureRead;
    }

    trackers[resourceCount - 1] = dstTracker;
    usages[resourceCount - 1] = ResourceUsage::AccelerationStructureReadWrite;

    AddCommandToGraph(trackers.data(), usages.data(), std::uint32_t(usages.size()), commandIndex, command);
}

void RenderGraph::AddBufferClear(DriverBufferId dst, ResourceTracker *dstTracker, std::uint32_t offset,
                                 std::uint32_t size) {
    RUNIC_ASSERT(dstTracker != nullptr);

    std::int32_t commandIndex;
    auto *command =
        static_cast<RecordedBufferClearCommand *>(AllocateCommand(sizeof(RecordedBufferClearCommand), commandIndex));
    command->type = RecordedCommand::Type::BufferClear;
    command->buffer = dst;
    command->offset = offset;
    command->size = size;

    ResourceUsage usage;
    if (m_DriverBufferClearsWithCopyEngine) {
        command->selfStages = PipelineStages::Copy;
        usage = ResourceUsage::CopyTo;
    } else {
        // If the driver is uncapable of using the copy engine for clearing the buffer (e.g. D3D12), we must transition
        // it to storage buffer read/write usage.
        command->selfStages = PipelineStages::ClearStorage;
        usage = ResourceUsage::StorageBufferReadWrite;
    }

    AddCommandToGraph(&dstTracker, &usage, 1, commandIndex, command);
}

void RenderGraph::AddBufferCopy(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst,
                                ResourceTracker *dstTracker, BufferCopyRegion region) {
    // Source tracker is allowed to be null as it could be a read-only buffer.
    RUNIC_ASSERT(dstTracker != nullptr);

    std::int32_t commandIndex;
    auto *command =
        static_cast<RecordedBufferCopyCommand *>(AllocateCommand(sizeof(RecordedBufferCopyCommand), commandIndex));
    command->type = RecordedCommand::Type::BufferCopy;
    command->selfStages = PipelineStages::Copy;
    command->source = src;
    command->destination = dst;
    command->region = region;

    ResourceTracker *trackers[2] = {dstTracker, srcTracker};
    ResourceUsage usages[2] = {ResourceUsage::CopyTo, ResourceUsage::CopyFrom};
    AddCommandToGraph(trackers, usages, srcTracker != nullptr ? 2 : 1, commandIndex, command);
}

void RenderGraph::AddBufferGetData(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst,
                                   BufferCopyRegion region) {
    // Source tracker is allowed to be null as it could be a read-only buffer.
    std::int32_t commandIndex;
    auto *command = static_cast<RecordedBufferGetDataCommand *>(
        AllocateCommand(sizeof(RecordedBufferGetDataCommand), commandIndex));
    command->type = RecordedCommand::Type::BufferGetData;
    command->selfStages = PipelineStages::Copy;
    command->source = src;
    command->destination = dst;
    command->region = region;

    if (srcTracker != nullptr) {
        ResourceUsage usage = ResourceUsage::CopyFrom;
        AddCommandToGraph(&srcTracker, &usage, 1, commandIndex, command);
    } else {
        AddCommandToGraph(nullptr, nullptr, 0, commandIndex, command);
    }
}

void RenderGraph::AddBufferUpdate(DriverBufferId dst, ResourceTracker *dstTracker,
                                  std::span<const RecordedBufferCopy> bufferCopies) {
    RUNIC_ASSERT(dstTracker != nullptr);

    const std::size_t bufferCopiesSize = bufferCopies.size() * sizeof(RecordedBufferCopy);
    const std::uint64_t commandSize = sizeof(RecordedBufferUpdateCommand) + bufferCopiesSize;
    std::int32_t commandIndex;
    auto *command =
        static_cast<RecordedBufferUpdateCommand *>(AllocateCommand(std::uint32_t(commandSize), commandIndex));
    command->type = RecordedCommand::Type::BufferUpdate;
    command->selfStages = PipelineStages::Copy;
    command->destination = dst;
    command->bufferCopiesCount = std::uint32_t(bufferCopies.size());

    RecordedBufferCopy *commandBufferCopies = command->BufferCopies();
    for (std::uint32_t i = 0; i < command->bufferCopiesCount; i++) {
        commandBufferCopies[i] = bufferCopies[i];
    }

    ResourceUsage bufferUsage = ResourceUsage::CopyTo;
    AddCommandToGraph(&dstTracker, &bufferUsage, 1, commandIndex, command);
}

void RenderGraph::AddDriverCallback(Detail::DriverCallback callback, void *userdata,
                                    std::span<ResourceTracker *const> trackers, std::span<const ResourceUsage> usages) {
    RUNIC_ASSERT(trackers.size() == usages.size());

    std::int32_t commandIndex;
    auto *command = static_cast<RecordedDriverCallbackCommand *>(
        AllocateCommand(sizeof(RecordedDriverCallbackCommand), commandIndex));
    command->type = RecordedCommand::Type::DriverCallback;
    command->callback = callback;
    command->userdata = userdata;
    AddCommandToGraph(const_cast<ResourceTracker **>(trackers.data()), const_cast<ResourceUsage *>(usages.data()),
                      std::uint32_t(trackers.size()), commandIndex, command);
}

void RenderGraph::AddRaytracingListBegin() {
    m_RaytracingInstructionList.Clear();
    m_RaytracingInstructionList.index++;
}

void RenderGraph::AddRaytracingListBindPipeline(DriverRaytracingPipelineId pipeline) {
    auto *instruction = reinterpret_cast<RaytracingListBindPipelineInstruction *>(
        AllocateRaytracingListInstruction(sizeof(RaytracingListBindPipelineInstruction)));
    instruction->type = RaytracingListInstruction::Type::BindPipeline;
    instruction->pipeline = pipeline;
    m_RaytracingInstructionList.stages = m_RaytracingInstructionList.stages | PipelineStages::RayTracingShader;
}

void RenderGraph::AddRaytracingListBindUniformSet(DriverShaderId shader, DriverUniformSetId uniformSet,
                                                  std::uint32_t setIndex) {
    auto *instruction = reinterpret_cast<RaytracingListBindUniformSetInstruction *>(
        AllocateRaytracingListInstruction(sizeof(RaytracingListBindUniformSetInstruction)));
    instruction->type = RaytracingListInstruction::Type::BindUniformSet;
    instruction->shader = shader;
    instruction->uniformSet = uniformSet;
    instruction->setIndex = setIndex;
}

void RenderGraph::AddRaytracingListSetPushConstant(DriverShaderId shader, const void *data, std::uint32_t dataSize) {
    const std::uint32_t instructionSize = sizeof(RaytracingListSetPushConstantInstruction) + dataSize;
    auto *instruction = reinterpret_cast<RaytracingListSetPushConstantInstruction *>(
        AllocateRaytracingListInstruction(instructionSize));
    instruction->type = RaytracingListInstruction::Type::SetPushConstant;
    instruction->size = dataSize;
    instruction->shader = shader;
    std::memcpy(instruction->Data(), data, dataSize);
}

void RenderGraph::AddRaytracingListTraceRays(const ShaderBindingTable &raygenSbt, const ShaderBindingTable &missSbt,
                                             const ShaderBindingTable &hitSbt, std::uint32_t width,
                                             std::uint32_t height, std::uint32_t depth) {
    auto *instruction = reinterpret_cast<RaytracingListTraceRaysInstruction *>(
        AllocateRaytracingListInstruction(sizeof(RaytracingListTraceRaysInstruction)));
    instruction->type = RaytracingListInstruction::Type::TraceRays;
    instruction->raygenSbt = raygenSbt;
    instruction->missSbt = missSbt;
    instruction->hitSbt = hitSbt;
    instruction->width = width;
    instruction->height = height;
    instruction->depth = depth;
}

void RenderGraph::AddRaytracingListUniformSetPrepareForUse(DriverShaderId shader, DriverUniformSetId uniformSet,
                                                           std::uint32_t setIndex) {
    auto *instruction = reinterpret_cast<RaytracingListUniformSetPrepareForUseInstruction *>(
        AllocateRaytracingListInstruction(sizeof(RaytracingListUniformSetPrepareForUseInstruction)));
    instruction->type = RaytracingListInstruction::Type::UniformSetPrepareForUse;
    instruction->shader = shader;
    instruction->uniformSet = uniformSet;
    instruction->setIndex = setIndex;
}

void RenderGraph::AddRaytracingListUsage(ResourceTracker *tracker, ResourceUsage usage) {
    RUNIC_ASSERT(tracker != nullptr);

    tracker->ResetIfOutdated(m_TrackingFrame);

    if (tracker->raytracingListIndex != m_RaytracingInstructionList.index) {
        m_RaytracingInstructionList.commandTrackers.push_back(tracker);
        m_RaytracingInstructionList.commandTrackerUsages.push_back(usage);
        tracker->raytracingListIndex = m_RaytracingInstructionList.index;
        tracker->raytracingListUsage = usage;
    } else if (tracker->raytracingListUsage != usage) {
        // Godot's DEV_ENABLED check, in every build (D27).
        RUNIC_LOG_ERROR("RUNIC: render graph: Tracker can't have more than one type of usage in the same raytracing "
                        "list. Raytracing list usage is {} and the requested usage is {}.",
                        static_cast<int>(tracker->raytracingListUsage), static_cast<int>(usage));
        return;
    }
}

void RenderGraph::AddRaytracingListUsages(std::span<ResourceTracker *const> trackers,
                                          std::span<const ResourceUsage> usages) {
    RUNIC_ASSERT(trackers.size() == usages.size());

    for (std::uint32_t i = 0; i < trackers.size(); i++) {
        AddRaytracingListUsage(trackers[i], usages[i]);
    }
}

void RenderGraph::AddRaytracingListEnd() {
    std::int32_t commandIndex;
    const std::uint32_t instructionDataSize = std::uint32_t(m_RaytracingInstructionList.data.size());
    const std::uint32_t commandSize = sizeof(RecordedRaytracingListCommand) + instructionDataSize;
    auto *command = static_cast<RecordedRaytracingListCommand *>(AllocateCommand(commandSize, commandIndex));
    command->type = RecordedCommand::Type::RaytracingList;
    command->selfStages = m_RaytracingInstructionList.stages;
    command->instructionDataSize = instructionDataSize;
    std::memcpy(command->InstructionData(), m_RaytracingInstructionList.data.data(), instructionDataSize);
    AddCommandToGraph(m_RaytracingInstructionList.commandTrackers.data(),
                      m_RaytracingInstructionList.commandTrackerUsages.data(),
                      std::uint32_t(m_RaytracingInstructionList.commandTrackers.size()), commandIndex, command);
}

void RenderGraph::AddComputeListBegin(BreadcrumbMarker phase, std::uint32_t breadcrumbData) {
    // The marker's bits Godot keeps: its mask takes the low 16 bits, where the markers (shifted by 16) have none, so
    // only the data remains (kept as Godot has it).
    constexpr std::uint32_t kBreadcrumbPhaseMask = (1u << 16) - 1;
    m_ComputeInstructionList.Clear();
    m_ComputeInstructionList.breadcrumb = breadcrumbData | (static_cast<std::uint32_t>(phase) & kBreadcrumbPhaseMask);
    m_ComputeInstructionList.index++;
}

void RenderGraph::AddComputeListBindPipeline(DriverPipelineId pipeline) {
    auto *instruction = reinterpret_cast<ComputeListBindPipelineInstruction *>(
        AllocateComputeListInstruction(sizeof(ComputeListBindPipelineInstruction)));
    instruction->type = ComputeListInstruction::Type::BindPipeline;
    instruction->pipeline = pipeline;
    m_ComputeInstructionList.stages = m_ComputeInstructionList.stages | PipelineStages::ComputeShader;
}

void RenderGraph::AddComputeListBindUniformSet(DriverShaderId shader, DriverUniformSetId uniformSet,
                                               std::uint32_t setIndex) {
    AddComputeListBindUniformSets(shader, SpanOfOne(uniformSet), setIndex, kSingleSet);
}

void RenderGraph::AddComputeListBindUniformSets(DriverShaderId shader, std::span<const DriverUniformSetId> uniformSets,
                                                std::uint32_t firstSetIndex, std::uint32_t setCount) {
    RUNIC_ASSERT(uniformSets.size() >= setCount);

    const std::uint32_t instructionSize =
        sizeof(ComputeListBindUniformSetsInstruction) + sizeof(DriverUniformSetId) * setCount;
    auto *instruction =
        reinterpret_cast<ComputeListBindUniformSetsInstruction *>(AllocateComputeListInstruction(instructionSize));
    instruction->type = ComputeListInstruction::Type::BindUniformSets;
    instruction->shader = shader;
    instruction->firstSetIndex = firstSetIndex;
    instruction->setCount = setCount;
    instruction->dynamicOffsetsMask =
        m_Driver->UniformSetsGetDynamicOffsets(uniformSets, shader, firstSetIndex, setCount);

    DriverUniformSetId *ids = instruction->UniformSetIds();
    for (std::uint32_t i = 0; i < setCount; i++) {
        ids[i] = uniformSets[i];
    }
}

void RenderGraph::AddComputeListDispatch(std::uint32_t xGroups, std::uint32_t yGroups, std::uint32_t zGroups) {
    auto *instruction = reinterpret_cast<ComputeListDispatchInstruction *>(
        AllocateComputeListInstruction(sizeof(ComputeListDispatchInstruction)));
    instruction->type = ComputeListInstruction::Type::Dispatch;
    instruction->xGroups = xGroups;
    instruction->yGroups = yGroups;
    instruction->zGroups = zGroups;
}

void RenderGraph::AddComputeListDispatchIndirect(DriverBufferId buffer, std::uint32_t offset) {
    auto *instruction = reinterpret_cast<ComputeListDispatchIndirectInstruction *>(
        AllocateComputeListInstruction(sizeof(ComputeListDispatchIndirectInstruction)));
    instruction->type = ComputeListInstruction::Type::DispatchIndirect;
    instruction->buffer = buffer;
    instruction->offset = offset;
    m_ComputeInstructionList.stages = m_ComputeInstructionList.stages | PipelineStages::DrawIndirect;
}

void RenderGraph::AddComputeListSetPushConstant(DriverShaderId shader, const void *data, std::uint32_t dataSize) {
    const std::uint32_t instructionSize = sizeof(ComputeListSetPushConstantInstruction) + dataSize;
    auto *instruction =
        reinterpret_cast<ComputeListSetPushConstantInstruction *>(AllocateComputeListInstruction(instructionSize));
    instruction->type = ComputeListInstruction::Type::SetPushConstant;
    instruction->size = dataSize;
    instruction->shader = shader;
    std::memcpy(instruction->Data(), data, dataSize);
}

void RenderGraph::AddComputeListUniformSetPrepareForUse(DriverShaderId shader, DriverUniformSetId uniformSet,
                                                        std::uint32_t setIndex) {
    auto *instruction = reinterpret_cast<ComputeListUniformSetPrepareForUseInstruction *>(
        AllocateComputeListInstruction(sizeof(ComputeListUniformSetPrepareForUseInstruction)));
    instruction->type = ComputeListInstruction::Type::UniformSetPrepareForUse;
    instruction->shader = shader;
    instruction->uniformSet = uniformSet;
    instruction->setIndex = setIndex;
}

void RenderGraph::AddComputeListUsage(ResourceTracker *tracker, ResourceUsage usage) {
    RUNIC_ASSERT(tracker != nullptr);

    tracker->ResetIfOutdated(m_TrackingFrame);

    if (tracker->computeListIndex != m_ComputeInstructionList.index) {
        m_ComputeInstructionList.commandTrackers.push_back(tracker);
        m_ComputeInstructionList.commandTrackerUsages.push_back(usage);
        tracker->computeListIndex = m_ComputeInstructionList.index;
        tracker->computeListUsage = usage;
    } else if (tracker->computeListUsage != usage) {
        // Godot's DEV_ENABLED check, in every build (D27).
        RUNIC_LOG_ERROR("RUNIC: render graph: Tracker can't have more than one type of usage in the same compute "
                        "list. Compute list usage is {} and the requested usage is {}.",
                        UsageToString(tracker->computeListUsage), UsageToString(usage));
        return;
    }
}

void RenderGraph::AddComputeListUsages(std::span<ResourceTracker *const> trackers,
                                       std::span<const ResourceUsage> usages) {
    RUNIC_ASSERT(trackers.size() == usages.size());

    for (std::uint32_t i = 0; i < trackers.size(); i++) {
        AddComputeListUsage(trackers[i], usages[i]);
    }
}

void RenderGraph::AddComputeListEnd() {
    std::int32_t commandIndex;
    const std::uint32_t instructionDataSize = std::uint32_t(m_ComputeInstructionList.data.size());
    const std::uint32_t commandSize = sizeof(RecordedComputeListCommand) + instructionDataSize;
    auto *command = static_cast<RecordedComputeListCommand *>(AllocateCommand(commandSize, commandIndex));
    command->type = RecordedCommand::Type::ComputeList;
    command->selfStages = m_ComputeInstructionList.stages;
    command->instructionDataSize = instructionDataSize;
    std::memcpy(command->InstructionData(), m_ComputeInstructionList.data.data(), instructionDataSize);
    AddCommandToGraph(m_ComputeInstructionList.commandTrackers.data(),
                      m_ComputeInstructionList.commandTrackerUsages.data(),
                      std::uint32_t(m_ComputeInstructionList.commandTrackers.size()), commandIndex, command);
}

void RenderGraph::AddDrawListBegin(FramebufferCache *framebufferCache, Math::Rect2i region,
                                   std::span<const AttachmentOperation> attachmentOperations,
                                   std::span<const RenderPassClearValue> attachmentClearValues, PipelineStages stages,
                                   std::uint32_t breadcrumb, bool splitCmdBuffer) {
    AddDrawListBeginInternal(framebufferCache, DriverRenderPassId(), DriverFramebufferId(), region,
                             attachmentOperations, attachmentClearValues, stages, breadcrumb, splitCmdBuffer);
}

void RenderGraph::AddDrawListBegin(DriverRenderPassId renderPass, DriverFramebufferId framebuffer, Math::Rect2i region,
                                   std::span<const AttachmentOperation> attachmentOperations,
                                   std::span<const RenderPassClearValue> attachmentClearValues, PipelineStages stages,
                                   std::uint32_t breadcrumb, bool splitCmdBuffer) {
    AddDrawListBeginInternal(nullptr, renderPass, framebuffer, region, attachmentOperations, attachmentClearValues,
                             stages, breadcrumb, splitCmdBuffer);
}

void RenderGraph::AddDrawListBindIndexBuffer(DriverBufferId buffer, IndexFormat format, std::uint32_t offset) {
    auto *instruction = reinterpret_cast<DrawListBindIndexBufferInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListBindIndexBufferInstruction)));
    instruction->type = DrawListInstruction::Type::BindIndexBuffer;
    instruction->buffer = buffer;
    instruction->format = format;
    instruction->offset = offset;

    if (instruction->buffer.id != 0) {
        m_DrawInstructionList.stages = m_DrawInstructionList.stages | PipelineStages::VertexInput;
    }
}

void RenderGraph::AddDrawListBindPipeline(DriverPipelineId pipeline, PipelineStages pipelineStageBits) {
    auto *instruction = reinterpret_cast<DrawListBindPipelineInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListBindPipelineInstruction)));
    instruction->type = DrawListInstruction::Type::BindPipeline;
    instruction->pipeline = pipeline;
    m_DrawInstructionList.stages = m_DrawInstructionList.stages | pipelineStageBits;

    m_WorkaroundsState.boundAnyDrawListPipeline = true;
}

void RenderGraph::AddDrawListBindUniformSet(DriverShaderId shader, DriverUniformSetId uniformSet,
                                            std::uint32_t setIndex) {
    AddDrawListBindUniformSets(shader, SpanOfOne(uniformSet), setIndex, kSingleSet);
}

void RenderGraph::AddDrawListBindUniformSets(DriverShaderId shader, std::span<const DriverUniformSetId> uniformSets,
                                             std::uint32_t firstIndex, std::uint32_t setCount) {
    RUNIC_ASSERT(uniformSets.size() >= setCount);

    const std::uint32_t instructionSize =
        sizeof(DrawListBindUniformSetsInstruction) + sizeof(DriverUniformSetId) * setCount;
    auto *instruction =
        reinterpret_cast<DrawListBindUniformSetsInstruction *>(AllocateDrawListInstruction(instructionSize));
    instruction->type = DrawListInstruction::Type::BindUniformSets;
    instruction->shader = shader;
    instruction->firstSetIndex = firstIndex;
    instruction->setCount = setCount;
    instruction->dynamicOffsetsMask = m_Driver->UniformSetsGetDynamicOffsets(uniformSets, shader, firstIndex, setCount);

    for (std::uint32_t i = 0; i < setCount; i++) {
        instruction->UniformSetIds()[i] = uniformSets[i];
    }
}

void RenderGraph::AddDrawListBindVertexBuffers(std::span<const DriverBufferId> vertexBuffers,
                                               std::span<const std::uint64_t> vertexBufferOffsets) {
    RUNIC_ASSERT(vertexBuffers.size() == vertexBufferOffsets.size());

    const std::uint32_t instructionSize =
        std::uint32_t(sizeof(DrawListBindVertexBuffersInstruction) + sizeof(DriverBufferId) * vertexBuffers.size() +
                      sizeof(std::uint64_t) * vertexBufferOffsets.size());
    auto *instruction =
        reinterpret_cast<DrawListBindVertexBuffersInstruction *>(AllocateDrawListInstruction(instructionSize));
    instruction->type = DrawListInstruction::Type::BindVertexBuffers;
    instruction->vertexBuffersCount = std::uint32_t(vertexBuffers.size());
    instruction->dynamicOffsetsMask = m_Driver->BufferGetDynamicOffsets(vertexBuffers);

    DriverBufferId *instructionVertexBuffers = instruction->VertexBuffers();
    std::uint64_t *instructionVertexBufferOffsets = instruction->VertexBufferOffsets();
    for (std::uint32_t i = 0; i < instruction->vertexBuffersCount; i++) {
        instructionVertexBuffers[i] = vertexBuffers[i];
        instructionVertexBufferOffsets[i] = vertexBufferOffsets[i];
    }

    if (instruction->vertexBuffersCount > 0) {
        m_DrawInstructionList.stages = m_DrawInstructionList.stages | PipelineStages::VertexInput;
    }
}

void RenderGraph::AddDrawListClearAttachments(std::span<const AttachmentClear> attachmentsClear,
                                              std::span<const Math::Rect2i> attachmentsClearRect) {
    const std::uint32_t instructionSize =
        std::uint32_t(sizeof(DrawListClearAttachmentsInstruction) + sizeof(AttachmentClear) * attachmentsClear.size() +
                      sizeof(Math::Rect2i) * attachmentsClearRect.size());
    auto *instruction =
        reinterpret_cast<DrawListClearAttachmentsInstruction *>(AllocateDrawListInstruction(instructionSize));
    instruction->type = DrawListInstruction::Type::ClearAttachments;
    instruction->attachmentsClearCount = std::uint32_t(attachmentsClear.size());
    instruction->attachmentsClearRectCount = std::uint32_t(attachmentsClearRect.size());

    AttachmentClear *instructionAttachmentsClear = instruction->AttachmentsClear();
    Math::Rect2i *instructionAttachmentsClearRect = instruction->AttachmentsClearRect();
    for (std::uint32_t i = 0; i < instruction->attachmentsClearCount; i++) {
        instructionAttachmentsClear[i] = attachmentsClear[i];
    }

    for (std::uint32_t i = 0; i < instruction->attachmentsClearRectCount; i++) {
        instructionAttachmentsClearRect[i] = attachmentsClearRect[i];
    }
}

void RenderGraph::AddDrawListDraw(std::uint32_t vertexCount, std::uint32_t instanceCount) {
    auto *instruction =
        reinterpret_cast<DrawListDrawInstruction *>(AllocateDrawListInstruction(sizeof(DrawListDrawInstruction)));
    instruction->type = DrawListInstruction::Type::Draw;
    instruction->vertexCount = vertexCount;
    instruction->instanceCount = instanceCount;
}

void RenderGraph::AddDrawListDrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount,
                                         std::uint32_t firstIndex) {
    auto *instruction = reinterpret_cast<DrawListDrawIndexedInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListDrawIndexedInstruction)));
    instruction->type = DrawListInstruction::Type::DrawIndexed;
    instruction->indexCount = indexCount;
    instruction->instanceCount = instanceCount;
    instruction->firstIndex = firstIndex;
}

void RenderGraph::AddDrawListDrawIndirect(DriverBufferId buffer, std::uint32_t offset, std::uint32_t drawCount,
                                          std::uint32_t stride) {
    auto *instruction = reinterpret_cast<DrawListDrawIndirectInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListDrawIndirectInstruction)));
    instruction->type = DrawListInstruction::Type::DrawIndirect;
    instruction->buffer = buffer;
    instruction->offset = offset;
    instruction->drawCount = drawCount;
    instruction->stride = stride;
    m_DrawInstructionList.stages = m_DrawInstructionList.stages | PipelineStages::DrawIndirect;
}

void RenderGraph::AddDrawListDrawIndexedIndirect(DriverBufferId buffer, std::uint32_t offset, std::uint32_t drawCount,
                                                 std::uint32_t stride) {
    auto *instruction = reinterpret_cast<DrawListDrawIndexedIndirectInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListDrawIndexedIndirectInstruction)));
    instruction->type = DrawListInstruction::Type::DrawIndexedIndirect;
    instruction->buffer = buffer;
    instruction->offset = offset;
    instruction->drawCount = drawCount;
    instruction->stride = stride;
    m_DrawInstructionList.stages = m_DrawInstructionList.stages | PipelineStages::DrawIndirect;
}

void RenderGraph::AddDrawListExecuteCommands(DriverCommandBufferId commandBuffer) {
    auto *instruction = reinterpret_cast<DrawListExecuteCommandsInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListExecuteCommandsInstruction)));
    instruction->type = DrawListInstruction::Type::ExecuteCommands;
    instruction->commandBuffer = commandBuffer;
}

void RenderGraph::AddDrawListNextSubpass(CommandBufferType commandBufferType) {
    auto *instruction = reinterpret_cast<DrawListNextSubpassInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListNextSubpassInstruction)));
    instruction->type = DrawListInstruction::Type::NextSubpass;
    instruction->commandBufferType = commandBufferType;
}

void RenderGraph::AddDrawListSetBlendConstants(const ClearColor &color) {
    auto *instruction = reinterpret_cast<DrawListSetBlendConstantsInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListSetBlendConstantsInstruction)));
    instruction->type = DrawListInstruction::Type::SetBlendConstants;
    instruction->color = color;
}

void RenderGraph::AddDrawListSetLineWidth(float width) {
    auto *instruction = reinterpret_cast<DrawListSetLineWidthInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListSetLineWidthInstruction)));
    instruction->type = DrawListInstruction::Type::SetLineWidth;
    instruction->width = width;
}

void RenderGraph::AddDrawListSetPushConstant(DriverShaderId shader, const void *data, std::uint32_t dataSize) {
    const std::uint32_t instructionSize = sizeof(DrawListSetPushConstantInstruction) + dataSize;
    auto *instruction =
        reinterpret_cast<DrawListSetPushConstantInstruction *>(AllocateDrawListInstruction(instructionSize));
    instruction->type = DrawListInstruction::Type::SetPushConstant;
    instruction->size = dataSize;
    instruction->shader = shader;
    std::memcpy(instruction->Data(), data, dataSize);
}

void RenderGraph::AddDrawListSetScissor(Math::Rect2i rect) {
    auto *instruction = reinterpret_cast<DrawListSetScissorInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListSetScissorInstruction)));
    instruction->type = DrawListInstruction::Type::SetScissor;
    instruction->rect = rect;
}

void RenderGraph::AddDrawListSetViewport(Math::Rect2i rect) {
    auto *instruction = reinterpret_cast<DrawListSetViewportInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListSetViewportInstruction)));
    instruction->type = DrawListInstruction::Type::SetViewport;
    instruction->rect = rect;
}

void RenderGraph::AddDrawListUniformSetPrepareForUse(DriverShaderId shader, DriverUniformSetId uniformSet,
                                                     std::uint32_t setIndex) {
    auto *instruction = reinterpret_cast<DrawListUniformSetPrepareForUseInstruction *>(
        AllocateDrawListInstruction(sizeof(DrawListUniformSetPrepareForUseInstruction)));
    instruction->type = DrawListInstruction::Type::UniformSetPrepareForUse;
    instruction->shader = shader;
    instruction->uniformSet = uniformSet;
    instruction->setIndex = setIndex;
}

void RenderGraph::AddDrawListUsage(ResourceTracker *tracker, ResourceUsage usage) {
    tracker->ResetIfOutdated(m_TrackingFrame);

    if (tracker->drawListIndex != m_DrawInstructionList.index) {
        m_DrawInstructionList.commandTrackers.push_back(tracker);
        m_DrawInstructionList.commandTrackerUsages.push_back(usage);
        tracker->drawListIndex = m_DrawInstructionList.index;
        tracker->drawListUsage = usage;
    } else if (tracker->drawListUsage != usage) {
        // Godot's DEV_ENABLED check, in every build (D27).
        RUNIC_LOG_ERROR("RUNIC: render graph: Tracker can't have more than one type of usage in the same draw list. "
                        "Draw list usage is {} and the requested usage is {}.",
                        UsageToString(tracker->drawListUsage), UsageToString(usage));
        return;
    }
}

void RenderGraph::AddDrawListUsages(std::span<ResourceTracker *const> trackers, std::span<const ResourceUsage> usages) {
    RUNIC_ASSERT(trackers.size() == usages.size());

    for (std::uint32_t i = 0; i < trackers.size(); i++) {
        AddDrawListUsage(trackers[i], usages[i]);
    }
}

void RenderGraph::AddDrawListEnd() {
    FramebufferCache *framebufferCache = m_DrawInstructionList.framebufferCache;
    std::int32_t commandIndex;
    const std::uint32_t clearValuesSize =
        std::uint32_t(sizeof(RenderPassClearValue) * m_DrawInstructionList.attachmentClearValues.size());
    const std::uint32_t trackersCount =
        framebufferCache != nullptr ? std::uint32_t(framebufferCache->trackers.size()) : 0;
    const std::uint32_t trackersAndOpsSize = std::uint32_t(
        (sizeof(ResourceTracker *) + sizeof(AttachmentLoadOp) + sizeof(AttachmentStoreOp)) * trackersCount);
    const std::uint32_t instructionDataSize = std::uint32_t(m_DrawInstructionList.data.size());
    const std::uint32_t commandSize =
        sizeof(RecordedDrawListCommand) + clearValuesSize + trackersAndOpsSize + instructionDataSize;
    auto *command = static_cast<RecordedDrawListCommand *>(AllocateCommand(commandSize, commandIndex));
    command->type = RecordedCommand::Type::DrawList;
    command->selfStages = m_DrawInstructionList.stages;
    command->framebufferCache = framebufferCache;
    command->renderPass = m_DrawInstructionList.renderPass;
    command->framebuffer = m_DrawInstructionList.framebuffer;
    command->instructionDataSize = instructionDataSize;
    command->commandBufferType = CommandBufferType::Primary;
    command->region = m_DrawInstructionList.region;
    command->breadcrumb = m_DrawInstructionList.breadcrumb;
    command->splitCmdBuffer = m_DrawInstructionList.splitCmdBuffer;
    command->clearValuesCount = std::uint32_t(m_DrawInstructionList.attachmentClearValues.size());
    command->trackersCount = trackersCount;

    AttachmentStoreOp attachmentStoreOpDontCare = AttachmentStoreOp::DontCare;
    if (m_DriverWorkarounds.avoidStoreOpDontCareInDrawListWithNoBoundPipeline &&
        !m_WorkaroundsState.boundAnyDrawListPipeline) {
        attachmentStoreOpDontCare = AttachmentStoreOp::Store;
    }

    // Initialize the load and store operations to their default behaviors. The store behavior will be modified if a
    // command depends on the result of this render pass.
    const std::uint32_t attachmentOpCount = std::uint32_t(m_DrawInstructionList.attachmentOperations.size());
    ResourceTracker **trackers = command->Trackers();
    AttachmentLoadOp *loadOps = command->LoadOps();
    AttachmentStoreOp *storeOps = command->StoreOps();
    for (std::uint32_t i = 0; i < command->trackersCount; i++) {
        ResourceTracker *resourceTracker = framebufferCache->trackers[i];
        if (resourceTracker != nullptr) {
            if (i < command->clearValuesCount && i < attachmentOpCount &&
                m_DrawInstructionList.attachmentOperations[i] == AttachmentOperation::Clear) {
                loadOps[i] = AttachmentLoadOp::Clear;
            } else if (i < attachmentOpCount &&
                       m_DrawInstructionList.attachmentOperations[i] == AttachmentOperation::Ignore) {
                loadOps[i] = AttachmentLoadOp::DontCare;
            } else if (resourceTracker->isDiscardable) {
                const bool resourceHasParent = resourceTracker->parent != nullptr;
                ResourceTracker *searchTracker = resourceHasParent ? resourceTracker->parent : resourceTracker;
                searchTracker->ResetIfOutdated(m_TrackingFrame);
                const bool resourceWasModifiedThisFrame = searchTracker->writeCommandOrListIndex >= 0;
                loadOps[i] = resourceWasModifiedThisFrame ? AttachmentLoadOp::Load : AttachmentLoadOp::DontCare;
            } else {
                loadOps[i] = AttachmentLoadOp::Load;
            }

            storeOps[i] = resourceTracker->isDiscardable ? attachmentStoreOpDontCare : AttachmentStoreOp::Store;
        } else {
            loadOps[i] = AttachmentLoadOp::DontCare;
            storeOps[i] = AttachmentStoreOp::DontCare;
        }

        trackers[i] = resourceTracker;
    }

    RenderPassClearValue *clearValues = command->ClearValues();
    for (std::uint32_t i = 0; i < command->clearValuesCount; i++) {
        clearValues[i] = m_DrawInstructionList.attachmentClearValues[i];
    }

    std::memcpy(command->InstructionData(), m_DrawInstructionList.data.data(), instructionDataSize);
    AddCommandToGraph(m_DrawInstructionList.commandTrackers.data(), m_DrawInstructionList.commandTrackerUsages.data(),
                      std::uint32_t(m_DrawInstructionList.commandTrackers.size()), commandIndex, command);
}

void RenderGraph::AddTextureClearColor(DriverTextureId dst, ResourceTracker *dstTracker, const ClearColor &color,
                                       const TextureSubresourceRange &range) {
    RUNIC_ASSERT(dstTracker != nullptr);

    std::int32_t commandIndex;
    auto *command = static_cast<RecordedTextureClearColorCommand *>(
        AllocateCommand(sizeof(RecordedTextureClearColorCommand), commandIndex));
    command->type = RecordedCommand::Type::TextureClearColor;
    command->texture = dst;
    command->color = color;
    command->range = range;

    ResourceUsage usage;
    if (m_DriverTextureClearsWithCopyEngine) {
        command->selfStages = PipelineStages::Copy;
        usage = ResourceUsage::CopyTo;
    } else {
        // If the driver is uncapable of using the copy engine for clearing the image (e.g. D3D12), we must either
        // transition the resource to a render target or a storage image as that's the only two ways it can perform
        // the operation.
        if (dstTracker->textureUsage & static_cast<std::uint32_t>(TextureUsage::ColorAttachment)) {
            command->selfStages = PipelineStages::ColorAttachmentOutput;
            usage = ResourceUsage::AttachmentColorReadWrite;
        } else {
            command->selfStages = PipelineStages::ClearStorage;
            usage = ResourceUsage::StorageImageReadWrite;
        }
    }

    AddCommandToGraph(&dstTracker, &usage, 1, commandIndex, command);
}

void RenderGraph::AddTextureClearDepthStencil(DriverTextureId dst, ResourceTracker *dstTracker, float depth,
                                              std::uint8_t stencil, const TextureSubresourceRange &range) {
    RUNIC_ASSERT(dstTracker != nullptr);

    std::int32_t commandIndex;
    auto *command = static_cast<RecordedTextureClearDepthStencilCommand *>(
        AllocateCommand(sizeof(RecordedTextureClearDepthStencilCommand), commandIndex));
    command->type = RecordedCommand::Type::TextureClearDepthStencil;
    command->texture = dst;
    command->depth = depth;
    command->stencil = stencil;
    command->range = range;

    ResourceUsage usage;
    if (m_DriverTextureClearsWithCopyEngine) {
        command->selfStages = PipelineStages::Copy;
        usage = ResourceUsage::CopyTo;
    } else {
        // If the driver is uncapable of using the copy engine for clearing the image (e.g. D3D12), we must transition
        // the resource to a depth stencil as that's the only way it can perform the operation.
        command->selfStages = PipelineStages::EarlyFragmentTests | PipelineStages::LateFragmentTests;
        usage = ResourceUsage::AttachmentDepthStencilReadWrite;
    }

    AddCommandToGraph(&dstTracker, &usage, 1, commandIndex, command);
}

void RenderGraph::AddTextureCopy(DriverTextureId src, ResourceTracker *srcTracker, DriverTextureId dst,
                                 ResourceTracker *dstTracker, std::span<const TextureCopyRegion> textureCopyRegions) {
    RUNIC_ASSERT(srcTracker != nullptr);
    RUNIC_ASSERT(dstTracker != nullptr);

    std::int32_t commandIndex;
    const std::uint64_t commandSize =
        sizeof(RecordedTextureCopyCommand) + textureCopyRegions.size() * sizeof(TextureCopyRegion);
    auto *command =
        static_cast<RecordedTextureCopyCommand *>(AllocateCommand(std::uint32_t(commandSize), commandIndex));
    command->type = RecordedCommand::Type::TextureCopy;
    command->selfStages = PipelineStages::Copy;
    command->fromTexture = src;
    command->toTexture = dst;
    command->textureCopyRegionsCount = std::uint32_t(textureCopyRegions.size());

    TextureCopyRegion *commandTextureCopyRegions = command->TextureCopyRegions();
    for (std::uint32_t i = 0; i < command->textureCopyRegionsCount; i++) {
        commandTextureCopyRegions[i] = textureCopyRegions[i];
    }

    ResourceTracker *trackers[2] = {dstTracker, srcTracker};
    ResourceUsage usages[2] = {ResourceUsage::CopyTo, ResourceUsage::CopyFrom};
    AddCommandToGraph(trackers, usages, 2, commandIndex, command);
}

void RenderGraph::AddTextureGetData(DriverTextureId src, ResourceTracker *srcTracker, DriverBufferId dst,
                                    std::span<const BufferTextureCopyRegion> bufferTextureCopyRegions,
                                    ResourceTracker *dstTracker) {
    RUNIC_ASSERT(srcTracker != nullptr);

    std::int32_t commandIndex;
    const std::uint64_t commandSize =
        sizeof(RecordedTextureGetDataCommand) + bufferTextureCopyRegions.size() * sizeof(BufferTextureCopyRegion);
    auto *command =
        static_cast<RecordedTextureGetDataCommand *>(AllocateCommand(std::uint32_t(commandSize), commandIndex));
    command->type = RecordedCommand::Type::TextureGetData;
    command->selfStages = PipelineStages::Copy;
    command->fromTexture = src;
    command->toBuffer = dst;
    command->bufferTextureCopyRegionsCount = std::uint32_t(bufferTextureCopyRegions.size());

    BufferTextureCopyRegion *commandBufferTextureCopyRegions = command->BufferTextureCopyRegions();
    for (std::uint32_t i = 0; i < command->bufferTextureCopyRegionsCount; i++) {
        commandBufferTextureCopyRegions[i] = bufferTextureCopyRegions[i];
    }

    if (dstTracker != nullptr) {
        // Add the optional destination tracker if it was provided.
        ResourceTracker *trackers[2] = {dstTracker, srcTracker};
        ResourceUsage usages[2] = {ResourceUsage::CopyTo, ResourceUsage::CopyFrom};
        AddCommandToGraph(trackers, usages, 2, commandIndex, command);
    } else {
        ResourceUsage usage = ResourceUsage::CopyFrom;
        AddCommandToGraph(&srcTracker, &usage, 1, commandIndex, command);
    }
}

void RenderGraph::AddTextureResolve(DriverTextureId src, ResourceTracker *srcTracker, DriverTextureId dst,
                                    ResourceTracker *dstTracker, std::uint32_t srcLayer, std::uint32_t srcMipmap,
                                    std::uint32_t dstLayer, std::uint32_t dstMipmap) {
    RUNIC_ASSERT(srcTracker != nullptr);
    RUNIC_ASSERT(dstTracker != nullptr);

    std::int32_t commandIndex;
    auto *command = static_cast<RecordedTextureResolveCommand *>(
        AllocateCommand(sizeof(RecordedTextureResolveCommand), commandIndex));
    command->type = RecordedCommand::Type::TextureResolve;
    command->selfStages = PipelineStages::Resolve;
    command->fromTexture = src;
    command->toTexture = dst;
    command->srcLayer = srcLayer;
    command->srcMipmap = srcMipmap;
    command->dstLayer = dstLayer;
    command->dstMipmap = dstMipmap;

    ResourceTracker *trackers[2] = {dstTracker, srcTracker};
    ResourceUsage usages[2] = {ResourceUsage::ResolveTo, ResourceUsage::ResolveFrom};
    AddCommandToGraph(trackers, usages, 2, commandIndex, command);
}

void RenderGraph::AddTextureUpdate(DriverTextureId dst, ResourceTracker *dstTracker,
                                   std::span<const RecordedBufferToTextureCopy> bufferCopies,
                                   std::span<ResourceTracker *const> bufferTrackers) {
    RUNIC_ASSERT(dstTracker != nullptr);

    std::int32_t commandIndex;
    const std::uint64_t commandSize =
        sizeof(RecordedTextureUpdateCommand) + bufferCopies.size() * sizeof(RecordedBufferToTextureCopy);
    auto *command =
        static_cast<RecordedTextureUpdateCommand *>(AllocateCommand(std::uint32_t(commandSize), commandIndex));
    command->type = RecordedCommand::Type::TextureUpdate;
    command->selfStages = PipelineStages::Copy;
    command->toTexture = dst;
    command->bufferToTextureCopiesCount = std::uint32_t(bufferCopies.size());

    RecordedBufferToTextureCopy *bufferToTextureCopies = command->BufferToTextureCopies();
    for (std::uint32_t i = 0; i < command->bufferToTextureCopiesCount; i++) {
        bufferToTextureCopies[i] = bufferCopies[i];
    }

    if (bufferTrackers.size() > 0) {
        // Add the optional buffer trackers if they were provided.
        thread_local std::vector<ResourceTracker *> trackers;
        thread_local std::vector<ResourceUsage> usages;
        trackers.clear();
        usages.clear();
        for (std::uint32_t i = 0; i < bufferTrackers.size(); i++) {
            trackers.push_back(bufferTrackers[i]);
            usages.push_back(ResourceUsage::CopyFrom);
        }

        trackers.push_back(dstTracker);
        usages.push_back(ResourceUsage::CopyTo);

        AddCommandToGraph(trackers.data(), usages.data(), std::uint32_t(trackers.size()), commandIndex, command);
    } else {
        ResourceUsage usage = ResourceUsage::CopyTo;
        AddCommandToGraph(&dstTracker, &usage, 1, commandIndex, command);
    }
}

void RenderGraph::AddCaptureTimestamp(DriverQueryPoolId queryPool, std::uint32_t index) {
    std::int32_t commandIndex;
    auto *command = static_cast<RecordedCaptureTimestampCommand *>(
        AllocateCommand(sizeof(RecordedCaptureTimestampCommand), commandIndex));
    command->type = RecordedCommand::Type::CaptureTimestamp;
    command->selfStages = PipelineStages::None;
    command->pool = queryPool;
    command->index = index;
    AddCommandToGraph(nullptr, nullptr, 0, commandIndex, command);
}

void RenderGraph::AddSynchronization() {
    // Synchronization is only acknowledged if commands have been recorded on the graph already.
    if (m_CommandCount > 0) {
        m_CommandSynchronizationPending = true;
    }
}

void RenderGraph::BeginLabel(std::span<const char> labelName, const LabelColor &color) {
    const std::uint32_t commandLabelOffset = std::uint32_t(m_CommandLabelChars.size());
    const int commandLabelSize = int(labelName.size());
    m_CommandLabelChars.resize(commandLabelOffset + commandLabelSize + 1);
    std::memcpy(&m_CommandLabelChars[commandLabelOffset], labelName.data(), commandLabelSize);
    m_CommandLabelChars[commandLabelOffset + commandLabelSize] = '\0';
    m_CommandLabelColors.push_back(color);
    m_CommandLabelOffsets.push_back(commandLabelOffset);
    m_CommandLabelIndex = std::int32_t(m_CommandLabelCount);
    m_CommandLabelCount++;
}

void RenderGraph::EndLabel() { m_CommandLabelIndex = kNoGraphIndex; }

void RenderGraph::End(bool reorderCommands, bool fullBarriers, DriverCommandBufferId &commandBuffer,
                      CommandBufferPool &commandBufferPool) {
    if (m_CommandCount == 0) {
        // No commands have been logged, do nothing.
        return;
    }

    thread_local std::vector<RecordedCommandSort> commandsSorted;
    if (reorderCommands) {
        thread_local std::vector<std::int64_t> commandStack;
        thread_local std::vector<std::int32_t> sortedCommandIndices;
        thread_local std::vector<std::uint32_t> commandDegrees;
        std::int32_t adjacencyListIndex = 0;
        std::int32_t commandIndex;

        // Count all the incoming connections to every node by traversing their adjacency list.
        commandDegrees.resize(m_CommandCount);
        std::memset(commandDegrees.data(), 0, sizeof(std::uint32_t) * commandDegrees.size());
        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            const RecordedCommand &recordedCommand =
                *reinterpret_cast<const RecordedCommand *>(&m_CommandData[m_CommandDataOffsets[i]]);
            adjacencyListIndex = recordedCommand.adjacentCommandListIndex;
            while (adjacencyListIndex >= 0) {
                const RecordedCommandListNode &commandListNode = m_CommandListNodes[adjacencyListIndex];
                RUNIC_ASSERT((commandListNode.commandIndex != std::int32_t(i)) &&
                             "Command can't have itself as a dependency.");
                commandDegrees[commandListNode.commandIndex] += 1;
                adjacencyListIndex = commandListNode.nextListIndex;
            }
        }

        // Push to the stack all nodes that have no incoming connections.
        commandStack.clear();
        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            if (commandDegrees[i] == 0) {
                commandStack.push_back(i);
            }
        }

        sortedCommandIndices.clear();
        while (!commandStack.empty()) {
            // Pop command from the stack.
            commandIndex = std::int32_t(commandStack[commandStack.size() - 1]);
            commandStack.resize(commandStack.size() - 1);

            // Add it to the sorted commands.
            sortedCommandIndices.push_back(commandIndex);

            // Search for its adjacents and lower their degree for every visit. If the degree reaches zero, we push the
            // command to the stack.
            const std::uint32_t commandDataOffset = m_CommandDataOffsets[commandIndex];
            const RecordedCommand &recordedCommand =
                *reinterpret_cast<const RecordedCommand *>(&m_CommandData[commandDataOffset]);
            adjacencyListIndex = recordedCommand.adjacentCommandListIndex;
            while (adjacencyListIndex >= 0) {
                const RecordedCommandListNode &commandListNode = m_CommandListNodes[adjacencyListIndex];
                std::uint32_t &commandDegree = commandDegrees[commandListNode.commandIndex];
                RUNIC_ASSERT(commandDegree > 0);
                commandDegree--;
                if (commandDegree == 0) {
                    commandStack.push_back(commandListNode.commandIndex);
                }

                adjacencyListIndex = commandListNode.nextListIndex;
            }
        }

        // Batch buffer, texture, draw lists and compute operations together.
        static constexpr std::uint32_t kPriorityTable[] = {
            0, // TYPE_NONE
            6, // TYPE_BOTTOM_LEVEL_ACCELERATION_STRUCTURE_BUILD
            6, // TYPE_TOP_LEVEL_ACCELERATION_STRUCTURE_BUILD
            1, // TYPE_BUFFER_CLEAR
            1, // TYPE_BUFFER_COPY
            1, // TYPE_BUFFER_GET_DATA
            1, // TYPE_BUFFER_UPDATE
            4, // TYPE_COMPUTE_LIST
            7, // TYPE_RAYTRACING_LIST
            3, // TYPE_DRAW_LIST
            2, // TYPE_TEXTURE_CLEAR_COLOR
            2, // TYPE_TEXTURE_CLEAR_DEPTH_STENCIL
            2, // TYPE_TEXTURE_COPY
            2, // TYPE_TEXTURE_GET_DATA
            2, // TYPE_TEXTURE_RESOLVE
            2, // TYPE_TEXTURE_UPDATE
            2, // TYPE_CAPTURE_TIMESTAMP
            5, // TYPE_DRIVER_CALLBACK
        };
        static_assert(std::size(kPriorityTable) == static_cast<std::size_t>(RecordedCommand::Type::Max),
                      "PriorityTable must have one entry per RecordedCommand::Type");

        commandsSorted.clear();
        commandsSorted.resize(m_CommandCount);

        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            const std::int32_t sortedCommandIndex = sortedCommandIndices[i];
            const std::uint32_t commandDataOffset = m_CommandDataOffsets[sortedCommandIndex];
            const RecordedCommand recordedCommand =
                *reinterpret_cast<const RecordedCommand *>(&m_CommandData[commandDataOffset]);
            const std::uint32_t nextCommandLevel = commandsSorted[sortedCommandIndex].level + 1;
            adjacencyListIndex = recordedCommand.adjacentCommandListIndex;
            while (adjacencyListIndex >= 0) {
                const RecordedCommandListNode &commandListNode = m_CommandListNodes[adjacencyListIndex];
                std::uint32_t &adjacentCommandLevel = commandsSorted[commandListNode.commandIndex].level;
                if (adjacentCommandLevel < nextCommandLevel) {
                    adjacentCommandLevel = nextCommandLevel;
                }

                adjacencyListIndex = commandListNode.nextListIndex;
            }

            commandsSorted[sortedCommandIndex].index = sortedCommandIndex;
            commandsSorted[sortedCommandIndex].priority =
                kPriorityTable[static_cast<std::size_t>(recordedCommand.type)];
        }
    } else {
        commandsSorted.clear();
        commandsSorted.resize(m_CommandCount);

        for (std::uint32_t i = 0; i < m_CommandCount; i++) {
            commandsSorted[i].index = std::int32_t(i);
        }
    }

    WaitForSecondaryCommandBufferTasks();

    if (m_CommandCount > 0) {
        std::int32_t currentLabelIndex = kNoGraphIndex;
        std::int32_t currentLabelLevel = kNoGraphIndex;
        RunLabelCommandChange(commandBuffer, kNoGraphIndex, kNoGraphIndex, true, true, nullptr, 0, currentLabelIndex,
                              currentLabelLevel);

        if (m_DriverWorkarounds.avoidComputeAfterDraw) {
            // Reset the state of the workaround.
            m_WorkaroundsState.drawListFound = false;
        }

        if (kPrintDrawListStats) {
            s_DrawListTotalSize = 0;
        }

        if (reorderCommands) {
            if (kPrintRenderGraph) {
                RUNIC_LOG_INFO("RUNIC: render graph: BEFORE SORT");
                PrintRenderCommands(commandsSorted.data(), m_CommandCount);
            }

            // Godot sorts with its SortArray; the order is total (the index breaks ties), so std::sort gives the same.
            std::sort(commandsSorted.begin(), commandsSorted.end());

            if (kPrintRenderGraph) {
                RUNIC_LOG_INFO("RUNIC: render graph: AFTER SORT");
                PrintRenderCommands(commandsSorted.data(), m_CommandCount);
            }

            if (kPrintCommandRecording) {
                RUNIC_LOG_INFO("RUNIC: render graph: Recording {} commands", m_CommandCount);
            }

            std::uint32_t boostedPriority = 0;
            std::uint32_t currentLevel = commandsSorted[0].level;
            std::uint32_t currentLevelStart = 0;
            for (std::uint32_t i = 0; i < m_CommandCount; i++) {
                if (currentLevel != commandsSorted[i].level) {
                    RecordedCommandSort *levelCommandPtr = &commandsSorted[currentLevelStart];
                    const std::uint32_t levelCommandCount = i - currentLevelStart;
                    BoostPriorityForRenderCommands(levelCommandPtr, levelCommandCount, boostedPriority);
                    GroupBarriersForRenderCommands(commandBuffer, levelCommandPtr, levelCommandCount, fullBarriers);
                    RunRenderCommands(std::int32_t(currentLevel), levelCommandPtr, levelCommandCount, commandBuffer,
                                      commandBufferPool, currentLabelIndex, currentLabelLevel);
                    currentLevel = commandsSorted[i].level;
                    currentLevelStart = i;
                }
            }

            RecordedCommandSort *levelCommandPtr = &commandsSorted[currentLevelStart];
            const std::uint32_t levelCommandCount = m_CommandCount - currentLevelStart;
            BoostPriorityForRenderCommands(levelCommandPtr, levelCommandCount, boostedPriority);
            GroupBarriersForRenderCommands(commandBuffer, levelCommandPtr, levelCommandCount, fullBarriers);
            RunRenderCommands(std::int32_t(currentLevel), levelCommandPtr, levelCommandCount, commandBuffer,
                              commandBufferPool, currentLabelIndex, currentLabelLevel);

            if (kPrintRenderGraph) {
                RUNIC_LOG_INFO("RUNIC: render graph: COMMANDS {} LEVELS {}", m_CommandCount, currentLevel + 1);
            }
        } else {
            for (std::uint32_t i = 0; i < m_CommandCount; i++) {
                GroupBarriersForRenderCommands(commandBuffer, &commandsSorted[i], 1, fullBarriers);
                RunRenderCommands(std::int32_t(i), &commandsSorted[i], 1, commandBuffer, commandBufferPool,
                                  currentLabelIndex, currentLabelLevel);
            }
        }

        RunLabelCommandChange(commandBuffer, kNoGraphIndex, kNoGraphIndex, false, false, nullptr, 0, currentLabelIndex,
                              currentLabelLevel);

        if (kPrintDrawListStats) {
            RUNIC_LOG_INFO("RUNIC: render graph: Draw list {} bytes", s_DrawListTotalSize);
        }
        if (kPrintCommandRecording) {
            RUNIC_LOG_INFO("RUNIC: render graph: Recorded {} commands", m_CommandCount);
        }
    }

    // Advance the frame counter. It's not necessary to do this if no commands are recorded because that means no
    // secondary command buffers were used.
    m_Frame = (m_Frame + 1) % std::uint32_t(m_Frames.size());
}

namespace {
// Godot's PRINT_RESOURCE_TRACKER_TOTAL counter.
std::uint32_t s_ResourceTrackerTotal = 0;
} // namespace

RenderGraph::ResourceTracker *RenderGraph::ResourceTrackerCreate() {
    if (kPrintResourceTrackerTotal) {
        RUNIC_LOG_INFO("RUNIC: render graph: Resource trackers: {}", ++s_ResourceTrackerTotal);
    }
    return new ResourceTracker;
}

void RenderGraph::ResourceTrackerFree(ResourceTracker *tracker) {
    if (tracker == nullptr) {
        return;
    }

    if (tracker->inParentDirtyList) {
        // Delete the tracker from the parent's dirty linked list.
        if (tracker->parent->dirtySharedList == tracker) {
            tracker->parent->dirtySharedList = tracker->nextShared;
        } else {
            ResourceTracker *node = tracker->parent->dirtySharedList;
            while (node != nullptr) {
                if (node->nextShared == tracker) {
                    node->nextShared = tracker->nextShared;
                    node = nullptr;
                } else {
                    node = node->nextShared;
                }
            }
        }
    }

    delete tracker;

    if (kPrintResourceTrackerTotal) {
        RUNIC_LOG_INFO("RUNIC: render graph: Resource trackers: {}", --s_ResourceTrackerTotal);
    }
}

RenderGraph::FramebufferCache *RenderGraph::FramebufferCacheCreate() { return new FramebufferCache; }

void RenderGraph::FramebufferCacheFree(DeviceDriver *driver, FramebufferCache *cache) {
    RUNIC_ASSERT(driver != nullptr);

    if (cache == nullptr) {
        return;
    }

    for (auto &[key, storage] : cache->storageMap) {
        driver->FramebufferFree(storage.framebuffer);
        driver->RenderPassFree(storage.renderPass);
    }

    delete cache;
}

} // namespace Runic::Renderer::Detail
