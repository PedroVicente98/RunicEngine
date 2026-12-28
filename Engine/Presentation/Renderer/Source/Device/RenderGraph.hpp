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

// The render graph (Godot's RenderingDeviceGraph): the device records every command here instead of into a command
// buffer. Each command names the resources it uses and how (a ResourceUsage); the graph links it to the commands before
// it that wrote what it reads or used what it writes, and computes the barriers (stages, access, image layouts) the
// transitions need, texture slices and partial coverage included. At the end of the frame it sorts the commands into
// levels, sorts each level by kind and priority, issues one grouped barrier per level and records the commands into the
// frame's command buffers, opening and closing debug labels around them.

#include "Device/DeviceDriver.hpp"
#include "Rect2i.hpp"
#include "WorkerPool.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

// Buffer barriers have not shown any significant improvement or shown to be even detrimental to performance. However,
// there are currently some known cases where using them can solve problems that using singular memory barriers does
// not, probably due to driver issues (see comment on PR #84976
// https://github.com/godotengine/godot/pull/84976#issuecomment-1878566830). Godot's USE_BUFFER_BARRIERS.
inline constexpr bool kUseBufferBarriers = true;

// No command, list node, barrier or label: Godot's -1 in the graph's indices.
inline constexpr std::int32_t kNoGraphIndex = -1;
// A tracker no frame has used yet.
inline constexpr std::int64_t kNoGraphFrame = -1;
// A tracker with no usage recorded this frame (Godot's UINT32_MAX).
inline constexpr std::uint32_t kNoUsageIndex = UINT32_MAX;

class RenderGraph {
  public:
    struct RaytracingListInstruction {
        enum class Type : std::uint8_t {
            None,
            BindPipeline,
            BindUniformSet,
            SetPushConstant,
            TraceRays,
            UniformSetPrepareForUse,
        };

        Type type = Type::None;
    };

    struct ComputeListInstruction {
        enum class Type : std::uint8_t {
            None,
            BindPipeline,
            BindUniformSets,
            Dispatch,
            DispatchIndirect,
            SetPushConstant,
            UniformSetPrepareForUse
        };

        Type type = Type::None;
    };

    struct DrawListInstruction {
        enum class Type : std::uint8_t {
            None,
            BindIndexBuffer,
            BindPipeline,
            BindUniformSets,
            BindVertexBuffers,
            ClearAttachments,
            Draw,
            DrawIndexed,
            DrawIndirect,
            DrawIndexedIndirect,
            ExecuteCommands,
            NextSubpass,
            SetBlendConstants,
            SetLineWidth,
            SetPushConstant,
            SetScissor,
            SetViewport,
            UniformSetPrepareForUse
        };

        Type type = Type::None;
    };

    struct RecordedCommand {
        enum class Type : std::uint8_t {
            None,
            BottomLevelAccelerationStructureBuild,
            TopLevelAccelerationStructureBuild,
            BufferClear,
            BufferCopy,
            BufferGetData,
            BufferUpdate,
            ComputeList,
            RaytracingList,
            DrawList,
            TextureClearColor,
            TextureClearDepthStencil,
            TextureCopy,
            TextureGetData,
            TextureResolve,
            TextureUpdate,
            CaptureTimestamp,
            DriverCallback,
            Max
        };

        Type type = Type::None;
        std::int32_t adjacentCommandListIndex = kNoGraphIndex;
        MemoryAccessBarrier memoryBarrier;
        std::int32_t normalizationBarrierIndex = kNoGraphIndex;
        int normalizationBarrierCount = 0;
        std::int32_t transitionBarrierIndex = kNoGraphIndex;
        std::int32_t transitionBarrierCount = 0;
        // Godot's USE_BUFFER_BARRIERS fields (kUseBufferBarriers).
        std::int32_t bufferBarrierIndex = kNoGraphIndex;
        std::int32_t bufferBarrierCount = 0;
        std::int32_t accelerationStructureBarrierIndex = kNoGraphIndex;
        std::int32_t accelerationStructureBarrierCount = 0;
        std::int32_t labelIndex = kNoGraphIndex;
        PipelineStages previousStages = PipelineStages::None;
        PipelineStages nextStages = PipelineStages::None;
        PipelineStages selfStages = PipelineStages::None;
    };

    struct RecordedBufferCopy {
        DriverBufferId source;
        BufferCopyRegion region;
    };

    struct RecordedBufferToTextureCopy {
        DriverBufferId fromBuffer;
        BufferTextureCopyRegion region;
    };

    enum class ResourceUsage : std::uint8_t {
        None,
        CopyFrom,
        CopyTo,
        ResolveFrom,
        ResolveTo,
        UniformBufferRead,
        IndirectBufferRead,
        TextureBufferRead,
        TextureBufferReadWrite,
        StorageBufferRead,
        StorageBufferReadWrite,
        VertexBufferRead,
        IndexBufferRead,
        TextureSample,
        StorageImageRead,
        StorageImageReadWrite,
        AttachmentColorReadWrite,
        AttachmentDepthStencilReadWrite,
        AttachmentFragmentShadingRateRead,
        AttachmentFragmentDensityMapRead,
        AttachmentRasterizationRateMapRead,
        General,
        AccelerationStructureRead,
        AccelerationStructureReadWrite,
        Max
    };

    struct ResourceTracker {
        std::uint32_t referenceCount = 0;
        std::int64_t commandFrame = kNoGraphFrame;
        std::int32_t commandIndex = kNoGraphIndex;
        std::uint32_t usageIndex = kNoUsageIndex;
        PipelineStages previousFrameStages = PipelineStages::None;
        PipelineStages currentFrameStages = PipelineStages::None;
        std::int32_t readFullCommandListIndex = kNoGraphIndex;
        std::int32_t readSliceCommandListIndex = kNoGraphIndex;
        std::int32_t writeCommandOrListIndex = kNoGraphIndex;
        std::int32_t drawListIndex = kNoGraphIndex;
        ResourceUsage drawListUsage = ResourceUsage::None;
        std::int32_t computeListIndex = kNoGraphIndex;
        std::int32_t raytracingListIndex = kNoGraphIndex;
        ResourceUsage computeListUsage = ResourceUsage::None;
        ResourceUsage raytracingListUsage = ResourceUsage::None;
        ResourceUsage usage = ResourceUsage::None;
        BarrierAccess usageAccess = BarrierAccess::None;
        // Runic (EDT-1): the access of this frame's last write (writeCommandOrListIndex's), which every reader carries.
        BarrierAccess writeAccess = BarrierAccess::None;
        DriverBufferId bufferDriverId;
        DriverTextureId textureDriverId;
        DriverAccelerationStructureId accelerationStructureDriverId;
        TextureSubresourceRange textureSubresources;
        Math::IVec2 textureSize{0};
        std::uint32_t textureUsage = 0;
        std::int32_t textureSliceCommandIndex = kNoGraphIndex;
        ResourceTracker *parent = nullptr;
        ResourceTracker *dirtySharedList = nullptr;
        ResourceTracker *nextShared = nullptr;
        Math::Rect2i textureSliceOrDirtyRect;
        bool inParentDirtyList = false;
        bool writeCommandListEnabled = false;
        bool isDiscardable = false;

        void ResetIfOutdated(std::int64_t newCommandFrame) {
            if (newCommandFrame != commandFrame) {
                commandFrame = newCommandFrame;
                commandIndex = kNoGraphIndex;
                usageIndex = kNoUsageIndex;
                previousFrameStages = currentFrameStages;
                currentFrameStages = PipelineStages::None;
                readFullCommandListIndex = kNoGraphIndex;
                readSliceCommandListIndex = kNoGraphIndex;
                writeCommandOrListIndex = kNoGraphIndex;
                writeAccess = BarrierAccess::None; // Runic (EDT-1)
                drawListIndex = kNoGraphIndex;
                computeListIndex = kNoGraphIndex;
                raytracingListIndex = kNoGraphIndex;
                textureSliceCommandIndex = kNoGraphIndex;
                writeCommandListEnabled = false;
            }
        }
    };

    using RenderPassCreationFunction = DriverRenderPassId (*)(DeviceDriver *driver,
                                                              std::span<const AttachmentLoadOp> loadOps,
                                                              std::span<const AttachmentStoreOp> storeOps,
                                                              void *userData);

    struct FramebufferStorage {
        DriverFramebufferId framebuffer;
        DriverRenderPassId renderPass;
    };

    struct FramebufferCache {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<DriverTextureId> textures;
        std::vector<ResourceTracker *> trackers;
        std::unordered_map<std::uint64_t, FramebufferStorage> storageMap;
        void *renderPassCreationUserData = nullptr;
    };

    struct CommandBufferPool {
        // Provided by RenderingDevice.
        DriverCommandPoolId pool;

        // Created internally by RenderingDeviceGraph.
        std::vector<DriverCommandBufferId> buffers;
        std::vector<DriverSemaphoreId> semaphores;
        std::uint32_t buffersUsed = 0;
    };

    struct WorkaroundsState {
        bool drawListFound = false;
        bool boundAnyDrawListPipeline = false;
    };

    enum class AttachmentOperation : std::uint8_t {
        // Loads or ignores if the attachment is discardable.
        Default,
        // Clear the attachment to a value.
        Clear,
        // Ignore any contents from the attachment.
        Ignore,
    };

  private:
    struct InstructionList {
        std::vector<std::uint8_t> data;
        std::vector<ResourceTracker *> commandTrackers;
        std::vector<ResourceUsage> commandTrackerUsages;
        PipelineStages stages = PipelineStages::None;
        std::int32_t index = 0;

        void Clear() {
            data.clear();
            commandTrackers.clear();
            commandTrackerUsages.clear();
            stages = PipelineStages::None;
        }
    };

    struct ComputeInstructionList : InstructionList {
        // Godot keeps it in debug and dev builds; Runic keeps the breadcrumbs in every build (D27).
        std::uint32_t breadcrumb = 0;
    };

    struct RaytracingInstructionList : InstructionList {
        // No extra contents.
    };

    struct DrawInstructionList : InstructionList {
        FramebufferCache *framebufferCache = nullptr;
        DriverRenderPassId renderPass;
        DriverFramebufferId framebuffer;
        Math::Rect2i region;
        std::vector<AttachmentOperation> attachmentOperations;
        std::vector<RenderPassClearValue> attachmentClearValues;
        std::uint32_t breadcrumb = 0;
        bool splitCmdBuffer = false;
    };

    struct RecordedCommandSort {
        std::uint32_t level = 0;
        std::uint32_t priority = 0;
        std::int32_t index = kNoGraphIndex;

        RecordedCommandSort() = default;

        bool operator<(const RecordedCommandSort &other) const {
            if (level < other.level) {
                return true;
            } else if (level > other.level) {
                return false;
            }

            if (priority < other.priority) {
                return true;
            } else if (priority > other.priority) {
                return false;
            }

            return index < other.index;
        }
    };

    struct RecordedCommandListNode {
        std::int32_t commandIndex = kNoGraphIndex;
        std::int32_t nextListIndex = kNoGraphIndex;
    };

    struct RecordedSliceListNode {
        std::int32_t commandIndex = kNoGraphIndex;
        std::int32_t nextListIndex = kNoGraphIndex;
        Math::Rect2i subresources;
        bool partialCoverage = false;
    };

    struct RecordedBottomLevelAccelerationStructureBuildCommand : RecordedCommand {
        DriverAccelerationStructureId accelerationStructure;
        DriverBufferId scratchBuffer;
    };

    struct RecordedTopLevelAccelerationStructureBuildCommand : RecordedCommand {
        DriverAccelerationStructureId accelerationStructure;
        DriverBufferId scratchBuffer;
        DriverBufferId instanceBuffer;
        std::uint32_t instanceOffset = 0;
        std::uint32_t instanceCount = 0;
    };

    struct RecordedBufferClearCommand : RecordedCommand {
        DriverBufferId buffer;
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };

    struct RecordedBufferCopyCommand : RecordedCommand {
        DriverBufferId source;
        DriverBufferId destination;
        BufferCopyRegion region;
    };

    struct RecordedBufferGetDataCommand : RecordedCommand {
        DriverBufferId source;
        DriverBufferId destination;
        BufferCopyRegion region;
    };

    struct RecordedBufferUpdateCommand : RecordedCommand {
        DriverBufferId destination;
        std::uint32_t bufferCopiesCount = 0;

        RecordedBufferCopy *BufferCopies() { return reinterpret_cast<RecordedBufferCopy *>(&this[1]); }

        const RecordedBufferCopy *BufferCopies() const {
            return reinterpret_cast<const RecordedBufferCopy *>(&this[1]);
        }
    };

    struct RecordedDriverCallbackCommand : RecordedCommand {
        Detail::DriverCallback callback = nullptr;
        void *userdata = nullptr;
    };

    struct RecordedRaytracingListCommand : RecordedCommand {
        std::uint32_t instructionDataSize = 0;

        std::uint8_t *InstructionData() { return reinterpret_cast<std::uint8_t *>(&this[1]); }

        const std::uint8_t *InstructionData() const { return reinterpret_cast<const std::uint8_t *>(&this[1]); }
    };

    struct RecordedComputeListCommand : RecordedCommand {
        std::uint32_t instructionDataSize = 0;
        std::uint32_t breadcrumb = 0;

        std::uint8_t *InstructionData() { return reinterpret_cast<std::uint8_t *>(&this[1]); }

        const std::uint8_t *InstructionData() const { return reinterpret_cast<const std::uint8_t *>(&this[1]); }
    };

    struct RecordedDrawListCommand : RecordedCommand {
        FramebufferCache *framebufferCache = nullptr;
        DriverFramebufferId framebuffer;
        DriverRenderPassId renderPass;
        std::uint32_t instructionDataSize = 0;
        CommandBufferType commandBufferType = CommandBufferType::Primary;
        Math::Rect2i region;
        std::uint32_t clearValuesCount = 0;
        std::uint32_t trackersCount = 0;
        std::uint32_t breadcrumb = 0;
        bool splitCmdBuffer = false;

        RenderPassClearValue *ClearValues() { return reinterpret_cast<RenderPassClearValue *>(&this[1]); }

        const RenderPassClearValue *ClearValues() const {
            return reinterpret_cast<const RenderPassClearValue *>(&this[1]);
        }

        ResourceTracker **Trackers() { return reinterpret_cast<ResourceTracker **>(&ClearValues()[clearValuesCount]); }

        ResourceTracker *const *Trackers() const {
            return reinterpret_cast<ResourceTracker *const *>(&ClearValues()[clearValuesCount]);
        }

        AttachmentLoadOp *LoadOps() { return reinterpret_cast<AttachmentLoadOp *>(&Trackers()[trackersCount]); }

        const AttachmentLoadOp *LoadOps() const {
            return reinterpret_cast<const AttachmentLoadOp *>(&Trackers()[trackersCount]);
        }

        AttachmentStoreOp *StoreOps() { return reinterpret_cast<AttachmentStoreOp *>(&LoadOps()[trackersCount]); }

        const AttachmentStoreOp *StoreOps() const {
            return reinterpret_cast<const AttachmentStoreOp *>(&LoadOps()[trackersCount]);
        }

        std::uint8_t *InstructionData() { return reinterpret_cast<std::uint8_t *>(&StoreOps()[trackersCount]); }

        const std::uint8_t *InstructionData() const {
            return reinterpret_cast<const std::uint8_t *>(&StoreOps()[trackersCount]);
        }
    };

    struct RecordedTextureClearColorCommand : RecordedCommand {
        DriverTextureId texture;
        TextureSubresourceRange range;
        ClearColor color{0.0f};
    };

    struct RecordedTextureClearDepthStencilCommand : RecordedCommand {
        DriverTextureId texture;
        TextureSubresourceRange range;
        float depth = 0.0f;
        std::uint8_t stencil = 0;
    };

    struct RecordedTextureCopyCommand : RecordedCommand {
        DriverTextureId fromTexture;
        DriverTextureId toTexture;
        std::uint32_t textureCopyRegionsCount = 0;

        TextureCopyRegion *TextureCopyRegions() { return reinterpret_cast<TextureCopyRegion *>(&this[1]); }

        const TextureCopyRegion *TextureCopyRegions() const {
            return reinterpret_cast<const TextureCopyRegion *>(&this[1]);
        }
    };

    struct RecordedTextureGetDataCommand : RecordedCommand {
        DriverTextureId fromTexture;
        DriverBufferId toBuffer;
        std::uint32_t bufferTextureCopyRegionsCount = 0;

        BufferTextureCopyRegion *BufferTextureCopyRegions() {
            return reinterpret_cast<BufferTextureCopyRegion *>(&this[1]);
        }

        const BufferTextureCopyRegion *BufferTextureCopyRegions() const {
            return reinterpret_cast<const BufferTextureCopyRegion *>(&this[1]);
        }
    };

    struct RecordedTextureResolveCommand : RecordedCommand {
        DriverTextureId fromTexture;
        DriverTextureId toTexture;
        std::uint32_t srcLayer = 0;
        std::uint32_t srcMipmap = 0;
        std::uint32_t dstLayer = 0;
        std::uint32_t dstMipmap = 0;
    };

    struct RecordedTextureUpdateCommand : RecordedCommand {
        DriverTextureId toTexture;
        std::uint32_t bufferToTextureCopiesCount = 0;

        RecordedBufferToTextureCopy *BufferToTextureCopies() {
            return reinterpret_cast<RecordedBufferToTextureCopy *>(&this[1]);
        }

        const RecordedBufferToTextureCopy *BufferToTextureCopies() const {
            return reinterpret_cast<const RecordedBufferToTextureCopy *>(&this[1]);
        }
    };

    struct RecordedCaptureTimestampCommand : RecordedCommand {
        DriverQueryPoolId pool;
        std::uint32_t index = 0;
    };

    struct DrawListBindIndexBufferInstruction : DrawListInstruction {
        DriverBufferId buffer;
        IndexFormat format = IndexFormat::Uint16;
        std::uint32_t offset = 0;
    };

    struct DrawListBindPipelineInstruction : DrawListInstruction {
        DriverPipelineId pipeline;
    };

    struct DrawListBindUniformSetsInstruction : DrawListInstruction {
        DriverShaderId shader;
        std::uint32_t firstSetIndex = 0;
        std::uint32_t setCount = 0;
        std::uint32_t dynamicOffsetsMask = 0u;

        DriverUniformSetId *UniformSetIds() { return reinterpret_cast<DriverUniformSetId *>(&this[1]); }

        const DriverUniformSetId *UniformSetIds() const {
            return reinterpret_cast<const DriverUniformSetId *>(&this[1]);
        }
    };

    struct DrawListBindVertexBuffersInstruction : DrawListInstruction {
        std::uint32_t vertexBuffersCount = 0;
        std::uint64_t dynamicOffsetsMask = 0;

        DriverBufferId *VertexBuffers() { return reinterpret_cast<DriverBufferId *>(&this[1]); }

        const DriverBufferId *VertexBuffers() const { return reinterpret_cast<const DriverBufferId *>(&this[1]); }

        std::uint64_t *VertexBufferOffsets() {
            return reinterpret_cast<std::uint64_t *>(&VertexBuffers()[vertexBuffersCount]);
        }

        const std::uint64_t *VertexBufferOffsets() const {
            return reinterpret_cast<const std::uint64_t *>(&VertexBuffers()[vertexBuffersCount]);
        }
    };

    struct DrawListClearAttachmentsInstruction : DrawListInstruction {
        std::uint32_t attachmentsClearCount = 0;
        std::uint32_t attachmentsClearRectCount = 0;

        AttachmentClear *AttachmentsClear() { return reinterpret_cast<AttachmentClear *>(&this[1]); }

        const AttachmentClear *AttachmentsClear() const { return reinterpret_cast<const AttachmentClear *>(&this[1]); }

        Math::Rect2i *AttachmentsClearRect() {
            return reinterpret_cast<Math::Rect2i *>(&AttachmentsClear()[attachmentsClearCount]);
        }

        const Math::Rect2i *AttachmentsClearRect() const {
            return reinterpret_cast<const Math::Rect2i *>(&AttachmentsClear()[attachmentsClearCount]);
        }
    };

    struct DrawListDrawInstruction : DrawListInstruction {
        std::uint32_t vertexCount = 0;
        std::uint32_t instanceCount = 0;
    };

    struct DrawListDrawIndexedInstruction : DrawListInstruction {
        std::uint32_t indexCount = 0;
        std::uint32_t instanceCount = 0;
        std::uint32_t firstIndex = 0;
    };

    struct DrawListDrawIndirectInstruction : DrawListInstruction {
        DriverBufferId buffer;
        std::uint32_t offset = 0;
        std::uint32_t drawCount = 0;
        std::uint32_t stride = 0;
    };

    struct DrawListDrawIndexedIndirectInstruction : DrawListInstruction {
        DriverBufferId buffer;
        std::uint32_t offset = 0;
        std::uint32_t drawCount = 0;
        std::uint32_t stride = 0;
    };

    struct DrawListEndRenderPassInstruction : DrawListInstruction {
        // No contents.
    };

    struct DrawListExecuteCommandsInstruction : DrawListInstruction {
        DriverCommandBufferId commandBuffer;
    };

    struct DrawListSetPushConstantInstruction : DrawListInstruction {
        std::uint32_t size = 0;
        DriverShaderId shader;

        std::uint8_t *Data() { return reinterpret_cast<std::uint8_t *>(&this[1]); }

        const std::uint8_t *Data() const { return reinterpret_cast<const std::uint8_t *>(&this[1]); }
    };

    struct DrawListNextSubpassInstruction : DrawListInstruction {
        CommandBufferType commandBufferType = CommandBufferType::Primary;
    };

    struct DrawListSetBlendConstantsInstruction : DrawListInstruction {
        ClearColor color{0.0f};
    };

    struct DrawListSetLineWidthInstruction : DrawListInstruction {
        float width = 0.0f;
    };

    struct DrawListSetScissorInstruction : DrawListInstruction {
        Math::Rect2i rect;
    };

    struct DrawListSetViewportInstruction : DrawListInstruction {
        Math::Rect2i rect;
    };

    struct DrawListUniformSetPrepareForUseInstruction : DrawListInstruction {
        DriverUniformSetId uniformSet;
        DriverShaderId shader;
        std::uint32_t setIndex = 0;
    };

    struct RaytracingListBuildAccelerationStructureInstruction : RaytracingListInstruction {
        DriverAccelerationStructureId accelerationStructure;
        AccelerationStructureType accelerationStructureType = AccelerationStructureType::BottomLevel;
    };

    struct RaytracingListBindPipelineInstruction : RaytracingListInstruction {
        DriverRaytracingPipelineId pipeline;
    };

    struct RaytracingListBindUniformSetInstruction : RaytracingListInstruction {
        DriverUniformSetId uniformSet;
        DriverShaderId shader;
        std::uint32_t setIndex = 0;
    };

    struct RaytracingListSetPushConstantInstruction : RaytracingListInstruction {
        std::uint32_t size = 0;
        DriverShaderId shader;

        std::uint8_t *Data() { return reinterpret_cast<std::uint8_t *>(&this[1]); }

        const std::uint8_t *Data() const { return reinterpret_cast<const std::uint8_t *>(&this[1]); }
    };

    struct RaytracingListTraceRaysInstruction : RaytracingListInstruction {
        ShaderBindingTable raygenSbt;
        ShaderBindingTable missSbt;
        ShaderBindingTable hitSbt;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t depth = 0;
    };

    struct RaytracingListUniformSetPrepareForUseInstruction : RaytracingListInstruction {
        DriverUniformSetId uniformSet;
        DriverShaderId shader;
        std::uint32_t setIndex = 0;
    };

    struct ComputeListBindPipelineInstruction : ComputeListInstruction {
        DriverPipelineId pipeline;
    };

    struct ComputeListBindUniformSetsInstruction : ComputeListInstruction {
        DriverShaderId shader;
        std::uint32_t firstSetIndex = 0;
        std::uint32_t setCount = 0;
        std::uint32_t dynamicOffsetsMask = 0u;

        DriverUniformSetId *UniformSetIds() { return reinterpret_cast<DriverUniformSetId *>(&this[1]); }

        const DriverUniformSetId *UniformSetIds() const {
            return reinterpret_cast<const DriverUniformSetId *>(&this[1]);
        }
    };

    struct ComputeListDispatchInstruction : ComputeListInstruction {
        std::uint32_t xGroups = 0;
        std::uint32_t yGroups = 0;
        std::uint32_t zGroups = 0;
    };

    struct ComputeListDispatchIndirectInstruction : ComputeListInstruction {
        DriverBufferId buffer;
        std::uint32_t offset = 0;
    };

    struct ComputeListSetPushConstantInstruction : ComputeListInstruction {
        std::uint32_t size = 0;
        DriverShaderId shader;

        std::uint8_t *Data() { return reinterpret_cast<std::uint8_t *>(&this[1]); }

        const std::uint8_t *Data() const { return reinterpret_cast<const std::uint8_t *>(&this[1]); }
    };

    struct ComputeListUniformSetPrepareForUseInstruction : ComputeListInstruction {
        DriverUniformSetId uniformSet;
        DriverShaderId shader;
        std::uint32_t setIndex = 0;
    };

    struct BarrierGroup {
        PipelineStages srcStages = PipelineStages::None;
        PipelineStages dstStages = PipelineStages::None;
        MemoryAccessBarrier memoryBarrier;
        std::vector<TextureBarrier> normalizationBarriers;
        std::vector<TextureBarrier> transitionBarriers;
        // Godot's USE_BUFFER_BARRIERS field (kUseBufferBarriers).
        std::vector<BufferBarrier> bufferBarriers;
        std::vector<AccelerationStructureBarrier> accelerationStructureBarriers;

        void Clear() {
            srcStages = PipelineStages::None;
            dstStages = PipelineStages::None;
            memoryBarrier.srcAccess = BarrierAccess::None;
            memoryBarrier.dstAccess = BarrierAccess::None;
            normalizationBarriers.clear();
            transitionBarriers.clear();
            if (kUseBufferBarriers) {
                bufferBarriers.clear();
            }
            accelerationStructureBarriers.clear();
        }
    };

    // Godot runs a secondary command buffer as a task of its WorkerThreadPool; Runic runs it as a job of Core's
    // WorkerPool, with the group it waits on (a group is neither copied nor moved, so it is held by pointer).
    struct SecondaryCommandBuffer {
        std::vector<std::uint8_t> instructionData;
        DriverCommandBufferId commandBuffer;
        DriverCommandPoolId commandPool;
        DriverRenderPassId renderPass;
        DriverFramebufferId framebuffer;
        std::unique_ptr<Core::JobGroup> task;
        RenderGraph *graph = nullptr;
    };

    struct Frame {
        std::vector<SecondaryCommandBuffer> secondaryCommandBuffers;
        std::uint32_t secondaryCommandBuffersUsed = 0;
    };

    DeviceDriver *m_Driver = nullptr;
    DriverWorkarounds m_DriverWorkarounds;
    RenderPassCreationFunction m_RenderPassCreationFunction = nullptr;
    Core::WorkerPool *m_WorkerPool = nullptr;
    std::int64_t m_TrackingFrame = 0;
    std::vector<std::uint8_t> m_CommandData;
    std::vector<std::uint32_t> m_CommandDataOffsets;
    std::vector<TextureBarrier> m_CommandNormalizationBarriers;
    std::vector<TextureBarrier> m_CommandTransitionBarriers;
    std::vector<BufferBarrier> m_CommandBufferBarriers;
    std::vector<AccelerationStructureBarrier> m_CommandAccelerationStructureBarriers;
    std::vector<char> m_CommandLabelChars;
    std::vector<LabelColor> m_CommandLabelColors;
    std::vector<std::uint32_t> m_CommandLabelOffsets;
    std::int32_t m_CommandLabelIndex = kNoGraphIndex;
    DrawInstructionList m_DrawInstructionList;
    ComputeInstructionList m_ComputeInstructionList;
    RaytracingInstructionList m_RaytracingInstructionList;
    std::uint32_t m_CommandCount = 0;
    std::uint32_t m_CommandLabelCount = 0;
    std::vector<RecordedCommandListNode> m_CommandListNodes;
    std::vector<RecordedSliceListNode> m_ReadSliceListNodes;
    std::vector<RecordedSliceListNode> m_WriteSliceListNodes;
    std::int32_t m_CommandTimestampIndex = kNoGraphIndex;
    std::int32_t m_CommandSynchronizationIndex = kNoGraphIndex;
    bool m_CommandSynchronizationPending = false;
    BarrierGroup m_BarrierGroup;
    bool m_DriverHonorsBarriers : 1 = false;
    bool m_DriverBufferClearsWithCopyEngine : 1 = false;
    bool m_DriverTextureClearsWithCopyEngine : 1 = false;
    bool m_DriverBuffersRequireTransitions : 1 = false;
    bool m_DriverTexturesRequireLayoutTransitions : 1 = false;
    WorkaroundsState m_WorkaroundsState;
    std::vector<Frame> m_Frames;
    std::uint32_t m_Frame = 0;

    // Godot's DEV_ENABLED write_dependency_counters (an RBMap Godot only clears), in every build (D27).
    std::map<ResourceTracker *, std::uint32_t> m_WriteDependencyCounters;

    static std::string UsageToString(ResourceUsage usage);
    static bool IsWriteUsage(ResourceUsage usage);
    static TextureLayout UsageToImageLayout(ResourceUsage usage);
    static BarrierAccess UsageToAccessBits(ResourceUsage usage);
    bool CheckCommandIntersection(ResourceTracker *resourceTracker, std::int32_t previousCommandIndex,
                                  std::int32_t commandIndex) const;
    bool CheckCommandPartialCoverage(ResourceTracker *resourceTracker, std::int32_t commandIndex) const;
    std::int32_t AddToCommandList(std::int32_t commandIndex, std::int32_t listIndex);
    void AddAdjacentCommand(std::int32_t previousCommandIndex, std::int32_t commandIndex, RecordedCommand *command);
    std::int32_t AddToSliceReadList(std::int32_t commandIndex, Math::Rect2i subresources, std::int32_t listIndex);
    std::int32_t AddToWriteList(std::int32_t commandIndex, Math::Rect2i subresources, std::int32_t listIndex,
                                bool partialCoverage);
    RecordedCommand *AllocateCommand(std::uint32_t commandSize, std::int32_t &commandIndex);
    DrawListInstruction *AllocateDrawListInstruction(std::uint32_t instructionSize);
    ComputeListInstruction *AllocateComputeListInstruction(std::uint32_t instructionSize);
    void CheckDiscardableAttachmentDependency(ResourceTracker *resourceTracker, std::int32_t previousCommandIndex,
                                              std::int32_t commandIndex);
    RaytracingListInstruction *AllocateRaytracingListInstruction(std::uint32_t instructionSize);
    void AddCommandToGraph(ResourceTracker **resourceTrackers, ResourceUsage *resourceUsages,
                           std::uint32_t resourceCount, std::int32_t commandIndex, RecordedCommand *command);
    void AddTextureBarrierToCommand(DriverTextureId textureId, BarrierAccess srcAccess, BarrierAccess dstAccess,
                                    ResourceUsage prevUsage, ResourceUsage nextUsage,
                                    TextureSubresourceRange subresources, std::vector<TextureBarrier> &barrierVector,
                                    std::int32_t &barrierIndex, std::int32_t &barrierCount);
    // Godot's USE_BUFFER_BARRIERS function (kUseBufferBarriers).
    void AddBufferBarrierToCommand(DriverBufferId bufferId, BarrierAccess srcAccess, BarrierAccess dstAccess,
                                   std::int32_t &barrierIndex, std::int32_t &barrierCount);
    void AddAccelerationStructureBarrierToCommand(DriverAccelerationStructureId accelerationStructureId,
                                                  BarrierAccess srcAccess, BarrierAccess dstAccess,
                                                  std::vector<AccelerationStructureBarrier> &barrierVector,
                                                  std::int32_t &barrierIndex, std::int32_t &barrierCount);
    void RunComputeListCommand(DriverCommandBufferId commandBuffer, const std::uint8_t *instructionData,
                               std::uint32_t instructionDataSize);
    void GetDrawListRenderPassAndFramebuffer(const RecordedDrawListCommand *drawListCommand,
                                             DriverRenderPassId &renderPass, DriverFramebufferId &framebuffer);
    void RunRaytracingListCommand(DriverCommandBufferId commandBuffer, const std::uint8_t *instructionData,
                                  std::uint32_t instructionDataSize);
    void RunDrawListCommand(DriverCommandBufferId commandBuffer, const std::uint8_t *instructionData,
                            std::uint32_t instructionDataSize);
    void AddDrawListBeginInternal(FramebufferCache *framebufferCache, DriverRenderPassId renderPass,
                                  DriverFramebufferId framebuffer, Math::Rect2i region,
                                  std::span<const AttachmentOperation> attachmentOperations,
                                  std::span<const RenderPassClearValue> attachmentClearValues, PipelineStages stages,
                                  std::uint32_t breadcrumb, bool splitCmdBuffer);
    void RunSecondaryCommandBufferTask(const SecondaryCommandBuffer *secondary);
    void WaitForSecondaryCommandBufferTasks();
    void RunRenderCommands(std::int32_t level, const RecordedCommandSort *sortedCommands,
                           std::uint32_t sortedCommandsCount, DriverCommandBufferId &commandBuffer,
                           CommandBufferPool &commandBufferPool, std::int32_t &currentLabelIndex,
                           std::int32_t &currentLabelLevel);
    void RunLabelCommandChange(DriverCommandBufferId commandBuffer, std::int32_t newLabelIndex, std::int32_t newLevel,
                               bool ignorePreviousValue, bool useLabelForEmpty,
                               const RecordedCommandSort *sortedCommands, std::uint32_t sortedCommandsCount,
                               std::int32_t &currentLabelIndex, std::int32_t &currentLabelLevel);
    void BoostPriorityForRenderCommands(RecordedCommandSort *sortedCommands, std::uint32_t sortedCommandsCount,
                                        std::uint32_t &boostedPriority);
    void GroupBarriersForRenderCommands(DriverCommandBufferId commandBuffer, const RecordedCommandSort *sortedCommands,
                                        std::uint32_t sortedCommandsCount, bool fullMemoryBarrier);
    void PrintRenderCommands(const RecordedCommandSort *sortedCommands, std::uint32_t sortedCommandsCount);
    void PrintDrawList(const std::uint8_t *instructionData, std::uint32_t instructionDataSize);
    void PrintComputeList(const std::uint8_t *instructionData, std::uint32_t instructionDataSize);
    void PrintRaytracingList(const std::uint8_t *instructionData, std::uint32_t instructionDataSize);

  public:
    RenderGraph();
    ~RenderGraph();
    RenderGraph(const RenderGraph &) = delete;
    RenderGraph &operator=(const RenderGraph &) = delete;
    // Godot runs secondary command buffers on its global WorkerThreadPool; Runic's graph takes Core's pool here
    // (nullptr runs them on the calling thread).
    void Initialize(DeviceDriver *driver, RenderPassCreationFunction renderPassCreationFunction,
                    std::uint32_t frameCount, DriverCommandQueueFamilyId secondaryCommandQueueFamily,
                    std::uint32_t secondaryCommandBuffersPerFrame, Core::WorkerPool *workerPool);
    void Finalize();
    void Begin();
    void AddBlasBuild(DriverAccelerationStructureId blas, DriverBufferId scratchBuffer, ResourceTracker *dstTracker,
                      std::span<ResourceTracker *const> srcTrackers);
    void AddTlasBuild(DriverAccelerationStructureId tlas, DriverBufferId scratchBuffer, DriverBufferId instanceBuffer,
                      std::uint32_t instanceOffset, std::uint32_t instanceCount, ResourceTracker *dstTracker,
                      std::span<ResourceTracker *const> srcTrackers);
    void AddBufferClear(DriverBufferId dst, ResourceTracker *dstTracker, std::uint32_t offset, std::uint32_t size);
    void AddBufferCopy(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst, ResourceTracker *dstTracker,
                       BufferCopyRegion region);
    void AddBufferGetData(DriverBufferId src, ResourceTracker *srcTracker, DriverBufferId dst, BufferCopyRegion region);
    void AddBufferUpdate(DriverBufferId dst, ResourceTracker *dstTracker,
                         std::span<const RecordedBufferCopy> bufferCopies);
    void AddDriverCallback(Detail::DriverCallback callback, void *userdata, std::span<ResourceTracker *const> trackers,
                           std::span<const ResourceUsage> usages);
    void AddRaytracingListBegin();
    void AddRaytracingListBindPipeline(DriverRaytracingPipelineId pipeline);
    void AddRaytracingListBindUniformSet(DriverShaderId shader, DriverUniformSetId uniformSet, std::uint32_t setIndex);
    void AddRaytracingListSetPushConstant(DriverShaderId shader, const void *data, std::uint32_t dataSize);
    void AddRaytracingListTraceRays(const ShaderBindingTable &raygenSbt, const ShaderBindingTable &missSbt,
                                    const ShaderBindingTable &hitSbt, std::uint32_t width, std::uint32_t height,
                                    std::uint32_t depth);
    void AddRaytracingListUniformSetPrepareForUse(DriverShaderId shader, DriverUniformSetId uniformSet,
                                                  std::uint32_t setIndex);
    void AddRaytracingListUsage(ResourceTracker *tracker, ResourceUsage usage);
    void AddRaytracingListUsages(std::span<ResourceTracker *const> trackers, std::span<const ResourceUsage> usages);
    void AddRaytracingListEnd();
    void AddComputeListBegin(BreadcrumbMarker phase = BreadcrumbMarker::None, std::uint32_t breadcrumbData = 0);
    void AddComputeListBindPipeline(DriverPipelineId pipeline);
    void AddComputeListBindUniformSet(DriverShaderId shader, DriverUniformSetId uniformSet, std::uint32_t setIndex);
    void AddComputeListBindUniformSets(DriverShaderId shader, std::span<const DriverUniformSetId> uniformSet,
                                       std::uint32_t firstSetIndex, std::uint32_t setCount);
    void AddComputeListDispatch(std::uint32_t xGroups, std::uint32_t yGroups, std::uint32_t zGroups);
    void AddComputeListDispatchIndirect(DriverBufferId buffer, std::uint32_t offset);
    void AddComputeListSetPushConstant(DriverShaderId shader, const void *data, std::uint32_t dataSize);
    void AddComputeListUniformSetPrepareForUse(DriverShaderId shader, DriverUniformSetId uniformSet,
                                               std::uint32_t setIndex);
    void AddComputeListUsage(ResourceTracker *tracker, ResourceUsage usage);
    void AddComputeListUsages(std::span<ResourceTracker *const> trackers, std::span<const ResourceUsage> usages);
    void AddComputeListEnd();
    void AddDrawListBegin(FramebufferCache *framebufferCache, Math::Rect2i region,
                          std::span<const AttachmentOperation> attachmentOperations,
                          std::span<const RenderPassClearValue> attachmentClearValues, PipelineStages stages,
                          std::uint32_t breadcrumb = 0, bool splitCmdBuffer = false);
    void AddDrawListBegin(DriverRenderPassId renderPass, DriverFramebufferId framebuffer, Math::Rect2i region,
                          std::span<const AttachmentOperation> attachmentOperations,
                          std::span<const RenderPassClearValue> attachmentClearValues, PipelineStages stages,
                          std::uint32_t breadcrumb = 0, bool splitCmdBuffer = false);
    void AddDrawListBindIndexBuffer(DriverBufferId buffer, IndexFormat format, std::uint32_t offset);
    void AddDrawListBindPipeline(DriverPipelineId pipeline, PipelineStages pipelineStageBits);
    void AddDrawListBindUniformSet(DriverShaderId shader, DriverUniformSetId uniformSet, std::uint32_t setIndex);
    void AddDrawListBindUniformSets(DriverShaderId shader, std::span<const DriverUniformSetId> uniformSet,
                                    std::uint32_t firstIndex, std::uint32_t setCount);
    void AddDrawListBindVertexBuffers(std::span<const DriverBufferId> vertexBuffers,
                                      std::span<const std::uint64_t> vertexBufferOffsets);
    void AddDrawListClearAttachments(std::span<const AttachmentClear> attachmentsClear,
                                     std::span<const Math::Rect2i> attachmentsClearRect);
    void AddDrawListDraw(std::uint32_t vertexCount, std::uint32_t instanceCount);
    void AddDrawListDrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount, std::uint32_t firstIndex);
    void AddDrawListDrawIndirect(DriverBufferId buffer, std::uint32_t offset, std::uint32_t drawCount,
                                 std::uint32_t stride);
    void AddDrawListDrawIndexedIndirect(DriverBufferId buffer, std::uint32_t offset, std::uint32_t drawCount,
                                        std::uint32_t stride);
    void AddDrawListExecuteCommands(DriverCommandBufferId commandBuffer);
    void AddDrawListNextSubpass(CommandBufferType commandBufferType);
    void AddDrawListSetBlendConstants(const ClearColor &color);
    void AddDrawListSetLineWidth(float width);
    void AddDrawListSetPushConstant(DriverShaderId shader, const void *data, std::uint32_t dataSize);
    void AddDrawListSetScissor(Math::Rect2i rect);
    void AddDrawListSetViewport(Math::Rect2i rect);
    void AddDrawListUniformSetPrepareForUse(DriverShaderId shader, DriverUniformSetId uniformSet,
                                            std::uint32_t setIndex);
    void AddDrawListUsage(ResourceTracker *tracker, ResourceUsage usage);
    void AddDrawListUsages(std::span<ResourceTracker *const> trackers, std::span<const ResourceUsage> usages);
    void AddDrawListEnd();
    void AddTextureClearColor(DriverTextureId dst, ResourceTracker *dstTracker, const ClearColor &color,
                              const TextureSubresourceRange &range);
    void AddTextureClearDepthStencil(DriverTextureId dst, ResourceTracker *dstTracker, float depth,
                                     std::uint8_t stencil, const TextureSubresourceRange &range);
    void AddTextureCopy(DriverTextureId src, ResourceTracker *srcTracker, DriverTextureId dst,
                        ResourceTracker *dstTracker, std::span<const TextureCopyRegion> textureCopyRegions);
    void AddTextureGetData(DriverTextureId src, ResourceTracker *srcTracker, DriverBufferId dst,
                           std::span<const BufferTextureCopyRegion> bufferTextureCopyRegions,
                           ResourceTracker *dstTracker = nullptr);
    void AddTextureResolve(DriverTextureId src, ResourceTracker *srcTracker, DriverTextureId dst,
                           ResourceTracker *dstTracker, std::uint32_t srcLayer, std::uint32_t srcMipmap,
                           std::uint32_t dstLayer, std::uint32_t dstMipmap);
    void AddTextureUpdate(DriverTextureId dst, ResourceTracker *dstTracker,
                          std::span<const RecordedBufferToTextureCopy> bufferCopies,
                          std::span<ResourceTracker *const> bufferTrackers = {});
    void AddCaptureTimestamp(DriverQueryPoolId queryPool, std::uint32_t index);
    void AddSynchronization();
    void BeginLabel(std::span<const char> labelName, const LabelColor &color);
    void EndLabel();
    void End(bool reorderCommands, bool fullBarriers, DriverCommandBufferId &commandBuffer,
             CommandBufferPool &commandBufferPool);
    static ResourceTracker *ResourceTrackerCreate();
    static void ResourceTrackerFree(ResourceTracker *tracker);
    static FramebufferCache *FramebufferCacheCreate();
    static void FramebufferCacheFree(DeviceDriver *driver, FramebufferCache *cache);
};

} // namespace Runic::Renderer::Detail
