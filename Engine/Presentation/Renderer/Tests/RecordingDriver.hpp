// A driver that records the commands the render graph gives it, so the graph's tests read the order
// of commands and the barriers between them without a GPU. It implements Godot's whole driver interface: the calls
// the graph records are kept, every other call answers as an empty driver would.

#pragma once

#include "Device/DeviceDriver.hpp"
#include "Device/ShaderContainer.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Runic::Renderer::Testing {

using namespace Runic::Renderer::Detail;

struct RecordedBarrier {
    PipelineStages srcStages = PipelineStages::None;
    PipelineStages dstStages = PipelineStages::None;
    std::vector<MemoryAccessBarrier> memory;
    std::vector<BufferBarrier> buffers;
    std::vector<TextureBarrier> textures;
};

// One driver call: its kind, and for a barrier the barrier, for a label its text, for a copy or a
// dispatch the object it names.
struct RecordedCall {
    std::string kind; // "barrier", "copy", "copy-texture", "dispatch", "draw", "begin-pass", ...
    std::uint64_t object = 0;
    std::string label;
    RecordedBarrier barrier;

    RecordedCall(std::string kind_, std::uint64_t object_ = 0, std::string label_ = {})
        : kind(std::move(kind_)), object(object_), label(std::move(label_)) {}
};

// No shader is made on the recording driver: its container format makes no container.
class RecordingShaderContainerFormat final : public ShaderContainerFormat {
  public:
    std::unique_ptr<ShaderContainer> CreateContainer() const override { return nullptr; }
    ShaderLanguageVersion GetShaderLanguageVersion() const override { return {}; }
    ShaderSpirvVersion GetShaderSpirvVersion(ShaderStage) const override { return {}; }
};

class RecordingDriver final : public DeviceDriver {
  public:
    std::vector<RecordedCall> calls;
    bool honorsBarriers = true;
    bool texturesRequireLayoutTransitions = true;

    // The kinds of the calls in order, for EXPECT_EQ against a short list.
    std::vector<std::string> Kinds() const {
        std::vector<std::string> kinds;
        for (const RecordedCall &call : calls) {
            kinds.push_back(call.kind);
        }
        return kinds;
    }
    std::vector<RecordedBarrier> Barriers() const {
        std::vector<RecordedBarrier> barriers;
        for (const RecordedCall &call : calls) {
            if (call.kind == "barrier") {
                barriers.push_back(call.barrier);
            }
        }
        return barriers;
    }

    // ---- what the graph records ----
    std::uint64_t ApiTraitGet(ApiTrait trait) override {
        switch (trait) {
        case ApiTrait::HonorsPipelineBarriers:
            return honorsBarriers ? 1u : 0u;
        case ApiTrait::TexturesRequireLayoutTransitions:
            return texturesRequireLayoutTransitions ? 1u : 0u;
        default:
            return DeviceDriver::ApiTraitGet(trait);
        }
    }
    void CommandPipelineBarrier(DriverCommandBufferId, PipelineStages src, PipelineStages dst,
                                std::span<const MemoryAccessBarrier> memory, std::span<const BufferBarrier> buffers,
                                std::span<const TextureBarrier> textures,
                                std::span<const AccelerationStructureBarrier>) override {
        RecordedCall call{"barrier"};
        call.barrier = {src, dst, {memory.begin(), memory.end()}, {buffers.begin(), buffers.end()},
                        {textures.begin(), textures.end()}};
        calls.push_back(call);
    }
    void CommandCopyBuffer(DriverCommandBufferId, DriverBufferId, DriverBufferId dst,
                           std::span<const BufferCopyRegion>) override {
        calls.push_back({"copy", dst.id});
    }
    void CommandCopyBufferToTexture(DriverCommandBufferId, DriverBufferId, DriverTextureId dst, TextureLayout,
                                    std::span<const BufferTextureCopyRegion>) override {
        calls.push_back({"copy-to-texture", dst.id});
    }
    void CommandCopyTextureToBuffer(DriverCommandBufferId, DriverTextureId src, TextureLayout, DriverBufferId,
                                    std::span<const BufferTextureCopyRegion>) override {
        calls.push_back({"copy-texture", src.id});
    }
    void CommandBeginRenderPass(DriverCommandBufferId, DriverRenderPassId, DriverFramebufferId fb, CommandBufferType,
                                const Math::Rect2i &, std::span<const RenderPassClearValue>) override {
        calls.push_back({"begin-pass", fb.id});
    }
    void CommandEndRenderPass(DriverCommandBufferId) override { calls.push_back({"end-pass"}); }
    void CommandRenderSetViewport(DriverCommandBufferId, std::span<const Math::Rect2i>) override {
        calls.push_back({"viewport"});
    }
    void CommandRenderSetScissor(DriverCommandBufferId, std::span<const Math::Rect2i>) override {
        calls.push_back({"scissor"});
    }
    void CommandBindRenderPipeline(DriverCommandBufferId, DriverPipelineId p) override {
        calls.push_back({"bind-render-pipeline", p.id});
    }
    void CommandBindComputePipeline(DriverCommandBufferId, DriverPipelineId p) override {
        calls.push_back({"bind-compute-pipeline", p.id});
    }
    void CommandBindRenderUniformSets(DriverCommandBufferId, std::span<const DriverUniformSetId> sets, DriverShaderId,
                                      std::uint32_t, std::uint32_t, std::uint32_t) override {
        calls.push_back({"bind-set", sets.empty() ? 0 : sets.front().id});
    }
    void CommandBindComputeUniformSets(DriverCommandBufferId, std::span<const DriverUniformSetId> sets, DriverShaderId,
                                       std::uint32_t, std::uint32_t, std::uint32_t) override {
        calls.push_back({"bind-set", sets.empty() ? 0 : sets.front().id});
    }
    void CommandRenderBindVertexBuffers(DriverCommandBufferId, std::uint32_t count, const DriverBufferId *buffers,
                                        const std::uint64_t *, std::uint64_t) override {
        calls.push_back({"bind-vertices", count == 0 ? 0 : buffers[0].id});
    }
    void CommandRenderBindIndexBuffer(DriverCommandBufferId, DriverBufferId b, IndexFormat, std::uint64_t) override {
        calls.push_back({"bind-indices", b.id});
    }
    void CommandRenderDrawIndexed(DriverCommandBufferId, std::uint32_t indices, std::uint32_t, std::uint32_t,
                                  std::int32_t, std::uint32_t) override {
        calls.push_back({"draw-indexed", indices});
    }
    void CommandBindPushConstants(DriverCommandBufferId, DriverShaderId, std::uint32_t,
                                  std::span<const std::uint32_t>) override {
        calls.push_back({"push"});
    }
    void CommandRenderDraw(DriverCommandBufferId, std::uint32_t vertices, std::uint32_t, std::uint32_t,
                           std::uint32_t) override {
        calls.push_back({"draw", vertices});
    }
    void CommandComputeDispatch(DriverCommandBufferId, std::uint32_t x, std::uint32_t, std::uint32_t) override {
        calls.push_back({"dispatch", x});
    }
    void CommandBeginLabel(DriverCommandBufferId, const char *name, const ClearColor &) override {
        RecordedCall call{"begin-label"};
        call.label = std::string(name);
        calls.push_back(call);
    }
    void CommandEndLabel(DriverCommandBufferId) override { calls.push_back({"end-label"}); }

    // ---- the rest of the interface ----
    Core::Result<void> Initialize(std::uint32_t, std::uint32_t) override { return {}; }
    DriverBufferId BufferCreate(std::uint64_t, DriverBufferUsage, MemoryAllocationType, std::uint64_t) override {
        return {++m_Next};
    }
    bool BufferSetTexelFormat(DriverBufferId, DataFormat) override { return true; }
    void BufferFree(DriverBufferId) override {}
    std::uint64_t BufferGetAllocationSize(DriverBufferId) override { return 0; }
    std::uint8_t *BufferMap(DriverBufferId) override { return nullptr; }
    void BufferUnmap(DriverBufferId) override {}
    std::uint8_t *BufferPersistentMapAdvance(DriverBufferId, std::uint64_t) override { return nullptr; }
    std::uint64_t BufferGetDynamicOffsets(std::span<const DriverBufferId>) override { return 0; }
    std::uint64_t BufferGetDeviceAddress(DriverBufferId) override { return 0; }
    DriverTextureId TextureCreate(const TextureFormat &, const TextureView &) override { return {++m_Next}; }
    TextureSamples TextureGetNearestSupportedSamples(const TextureFormat &) override {
        return TextureSamples::Samples1;
    }
    DriverTextureId TextureCreateFromExtension(std::uint64_t, TextureType, DataFormat, std::uint32_t, bool,
                                               std::uint32_t) override {
        return {++m_Next};
    }
    DriverTextureId TextureCreateShared(DriverTextureId, const TextureView &) override { return {++m_Next}; }
    DriverTextureId TextureCreateSharedFromSlice(DriverTextureId, const TextureView &, TextureSliceType, std::uint32_t,
                                                 std::uint32_t, std::uint32_t, std::uint32_t) override {
        return {++m_Next};
    }
    void TextureFree(DriverTextureId) override {}
    std::uint64_t TextureGetAllocationSize(DriverTextureId) override { return 0; }
    void TextureGetCopyableLayout(DriverTextureId, const TextureSubresource &, TextureCopyableLayout *) override {}
    std::vector<std::uint8_t> TextureGetData(DriverTextureId, std::uint32_t) override { return {}; }
    TextureUsage TextureGetUsagesSupportedByFormat(DataFormat, bool) override { return TextureUsage::None; }
    bool TextureCanMakeSharedWithFormat(DriverTextureId, DataFormat, bool &) override { return false; }
    DriverSamplerId SamplerCreate(const SamplerState &) override { return {++m_Next}; }
    void SamplerFree(DriverSamplerId) override {}
    bool SamplerIsFormatSupportedForFilter(DataFormat, SamplerFilter) override { return false; }
    DriverVertexFormatId VertexFormatCreate(std::span<const VertexAttribute>,
                                            const VertexAttributeBindingsMap &) override {
        return {++m_Next};
    }
    void VertexFormatFree(DriverVertexFormatId) override {}
    DriverFenceId FenceCreate() override { return {++m_Next}; }
    Core::Result<void> FenceWait(DriverFenceId) override { return {}; }
    void FenceFree(DriverFenceId) override {}
    DriverSemaphoreId SemaphoreCreate() override { return {++m_Next}; }
    void SemaphoreFree(DriverSemaphoreId) override {}
    DriverCommandQueueFamilyId CommandQueueFamilyGet(CommandQueueFamilyBits, SurfaceId) override { return {++m_Next}; }
    DriverCommandQueueId CommandQueueCreate(DriverCommandQueueFamilyId, bool) override { return {++m_Next}; }
    Core::Result<void> CommandQueueExecuteAndPresent(DriverCommandQueueId, std::span<const DriverSemaphoreId>,
                                                     std::span<const DriverCommandBufferId>,
                                                     std::span<const DriverSemaphoreId>, DriverFenceId,
                                                     std::span<const DriverSwapChainId>) override {
        return {};
    }
    void CommandQueueFree(DriverCommandQueueId) override {}
    DriverCommandPoolId CommandPoolCreate(DriverCommandQueueFamilyId, CommandBufferType) override { return {++m_Next}; }
    bool CommandPoolReset(DriverCommandPoolId) override { return true; }
    void CommandPoolFree(DriverCommandPoolId) override {}
    DriverCommandBufferId CommandBufferCreate(DriverCommandPoolId) override { return {++m_Next}; }
    bool CommandBufferBegin(DriverCommandBufferId) override { return true; }
    bool CommandBufferBeginSecondary(DriverCommandBufferId, DriverRenderPassId, std::uint32_t,
                                     DriverFramebufferId) override {
        return true;
    }
    void CommandBufferEnd(DriverCommandBufferId) override {}
    void CommandBufferExecuteSecondary(DriverCommandBufferId, std::span<const DriverCommandBufferId>) override {}
    DriverSwapChainId SwapChainCreate(SurfaceId) override { return {++m_Next}; }
    Core::Result<void> SwapChainResize(DriverCommandQueueId, DriverSwapChainId, std::uint32_t) override { return {}; }
    DriverFramebufferId SwapChainAcquireFramebuffer(DriverCommandQueueId, DriverSwapChainId, bool &) override {
        return {++m_Next};
    }
    DriverRenderPassId SwapChainGetRenderPass(DriverSwapChainId) override { return {}; }
    DataFormat SwapChainGetFormat(DriverSwapChainId) override { return DataFormat::B8G8R8A8Unorm; }
    ColorSpace SwapChainGetColorSpace(DriverSwapChainId) override { return ColorSpace::Rec709NonlinearSrgb; }
    bool SwapChainGetHdrOutputSupported(DriverSwapChainId) override { return false; }
    void SwapChainFree(DriverSwapChainId) override {}
    DriverFramebufferId FramebufferCreate(DriverRenderPassId, std::span<const DriverTextureId>, std::uint32_t,
                                          std::uint32_t) override {
        return {++m_Next};
    }
    void FramebufferFree(DriverFramebufferId) override {}
    DriverShaderId ShaderCreateFromContainer(const ShaderContainer &, std::span<const ImmutableSampler>) override {
        return {++m_Next};
    }
    void ShaderFree(DriverShaderId) override {}
    void ShaderDestroyModules(DriverShaderId) override {}
    DriverUniformSetId UniformSetCreate(std::span<const BoundUniform>, DriverShaderId, std::uint32_t, int) override {
        return {++m_Next};
    }
    void UniformSetFree(DriverUniformSetId) override {}
    std::uint32_t UniformSetsGetDynamicOffsets(std::span<const DriverUniformSetId>, DriverShaderId, std::uint32_t,
                                               std::uint32_t) const override {
        return 0;
    }
    void CommandUniformSetPrepareForUse(DriverCommandBufferId, DriverUniformSetId, DriverShaderId,
                                        std::uint32_t) override {}
    void CommandClearBuffer(DriverCommandBufferId, DriverBufferId, std::uint64_t, std::uint64_t) override {}
    void CommandCopyTexture(DriverCommandBufferId, DriverTextureId, TextureLayout, DriverTextureId, TextureLayout,
                            std::span<const TextureCopyRegion>) override {}
    void CommandResolveTexture(DriverCommandBufferId, DriverTextureId, TextureLayout, std::uint32_t, std::uint32_t,
                               DriverTextureId, TextureLayout, std::uint32_t, std::uint32_t) override {}
    void CommandClearColorTexture(DriverCommandBufferId, DriverTextureId, TextureLayout, const ClearColor &,
                                  const TextureSubresourceRange &) override {}
    void CommandClearDepthStencilTexture(DriverCommandBufferId, DriverTextureId, TextureLayout, float, std::uint8_t,
                                         const TextureSubresourceRange &) override {}
    void PipelineFree(DriverPipelineId) override {}
    bool PipelineCacheCreate(const std::vector<std::uint8_t> &) override { return false; }
    void PipelineCacheFree() override {}
    std::size_t PipelineCacheQuerySize() override { return 0; }
    std::vector<std::uint8_t> PipelineCacheSerialize() override { return {}; }
    DriverRenderPassId RenderPassCreate(std::span<const Attachment>, std::span<const Subpass>,
                                        std::span<const SubpassDependency>, std::uint32_t,
                                        AttachmentReference) override {
        return {++m_Next};
    }
    void RenderPassFree(DriverRenderPassId) override {}
    void CommandNextRenderSubpass(DriverCommandBufferId, CommandBufferType) override {}
    void CommandRenderClearAttachments(DriverCommandBufferId, std::span<const AttachmentClear>,
                                       std::span<const Math::Rect2i>) override {}
    void CommandRenderDrawIndexedIndirect(DriverCommandBufferId, DriverBufferId, std::uint64_t, std::uint32_t,
                                          std::uint32_t) override {}
    void CommandRenderDrawIndexedIndirectCount(DriverCommandBufferId, DriverBufferId, std::uint64_t, DriverBufferId,
                                               std::uint64_t, std::uint32_t, std::uint32_t) override {}
    void CommandRenderDrawIndirect(DriverCommandBufferId, DriverBufferId, std::uint64_t, std::uint32_t,
                                   std::uint32_t) override {}
    void CommandRenderDrawIndirectCount(DriverCommandBufferId, DriverBufferId, std::uint64_t, DriverBufferId,
                                        std::uint64_t, std::uint32_t, std::uint32_t) override {}
    void CommandRenderSetBlendConstants(DriverCommandBufferId, const ClearColor &) override {}
    void CommandRenderSetLineWidth(DriverCommandBufferId, float) override {}
    DriverPipelineId RenderPipelineCreate(DriverShaderId, DriverVertexFormatId, PrimitiveTopology,
                                          PipelineRasterizationState, PipelineMultisampleState,
                                          PipelineDepthStencilState, PipelineColorBlendState,
                                          std::span<const std::int32_t>, PipelineDynamicState, DriverRenderPassId,
                                          std::uint32_t, std::span<const PipelineSpecializationConstant>) override {
        return {++m_Next};
    }
    void CommandComputeDispatchIndirect(DriverCommandBufferId, DriverBufferId, std::uint64_t) override {}
    DriverPipelineId ComputePipelineCreate(DriverShaderId, std::span<const PipelineSpecializationConstant>) override {
        return {++m_Next};
    }
    DriverAccelerationStructureId BlasCreate(std::span<const AccelerationStructureGeometry>,
                                             AccelerationStructureFlags) override {
        return {++m_Next};
    }
    DriverAccelerationStructureId TlasCreate(std::uint32_t, AccelerationStructureFlags) override { return {++m_Next}; }
    void AccelerationStructureInstanceWrite(std::uint8_t *, const AccelerationStructureInstance &) override {}
    void AccelerationStructureFree(DriverAccelerationStructureId) override {}
    std::uint32_t AccelerationStructureGetScratchSizeBytes(DriverAccelerationStructureId) override { return 0; }
    DriverRaytracingPipelineId RaytracingPipelineCreate(std::span<const PipelineShader>, std::span<const std::uint32_t>,
                                                        std::span<const std::uint32_t>, std::span<const HitGroup>,
                                                        std::uint32_t, DriverShaderId) override {
        return {++m_Next};
    }
    void RaytracingPipelineFree(DriverRaytracingPipelineId) override {}
    bool RaytracingPipelineGetShaderGroupHandles(DriverRaytracingPipelineId, std::uint32_t,
                                                 std::span<const std::uint32_t>, std::uint8_t *,
                                                 std::uint32_t) override {
        return false;
    }
    void CommandBuildBlas(DriverCommandBufferId, DriverAccelerationStructureId, DriverBufferId) override {}
    void CommandBuildTlas(DriverCommandBufferId, DriverAccelerationStructureId, DriverBufferId, DriverBufferId,
                          std::uint32_t, std::uint32_t) override {}
    void CommandBindRaytracingPipeline(DriverCommandBufferId, DriverRaytracingPipelineId) override {}
    void CommandBindRaytracingUniformSet(DriverCommandBufferId, DriverUniformSetId, DriverShaderId,
                                         std::uint32_t) override {}
    void CommandTraceRays(DriverCommandBufferId, const ShaderBindingTable &, const ShaderBindingTable &,
                          const ShaderBindingTable &, std::uint32_t, std::uint32_t, std::uint32_t) override {}
    DriverQueryPoolId TimestampQueryPoolCreate(std::uint32_t) override { return {++m_Next}; }
    void TimestampQueryPoolFree(DriverQueryPoolId) override {}
    void TimestampQueryPoolGetResults(DriverQueryPoolId, std::uint32_t, std::uint64_t *) override {}
    std::uint64_t TimestampQueryResultToTime(std::uint64_t) override { return 0; }
    void CommandTimestampQueryPoolReset(DriverCommandBufferId, DriverQueryPoolId, std::uint32_t) override {}
    void CommandTimestampWrite(DriverCommandBufferId, DriverQueryPoolId, std::uint32_t) override {}
    void CommandInsertBreadcrumb(DriverCommandBufferId, std::uint32_t) override {}
    void BeginSegment(std::uint32_t, std::uint32_t) override {}
    void EndSegment() override {}
    void SetObjectName(ObjectType, std::uint64_t, std::string_view) override {}
    std::uint64_t GetResourceNativeHandle(DriverResource, std::uint64_t) override { return 0; }
    std::uint64_t GetTotalMemoryUsed() override { return 0; }
    std::uint64_t GetLazilyMemoryUsed() override { return 0; }
    std::uint64_t LimitGet(Limit) override { return 0; }
    bool HasFeature(Feature) override { return false; }
    const MultiviewCapabilities &GetMultiviewCapabilities() override { return m_Multiview; }
    const FragmentShadingRateCapabilities &GetFragmentShadingRateCapabilities() override {
        return m_FragmentShadingRate;
    }
    const FragmentDensityMapCapabilities &GetFragmentDensityMapCapabilities() override { return m_FragmentDensityMap; }
    std::string GetApiName() const override { return {}; }
    std::string GetApiVersion() const override { return {}; }
    std::string GetPipelineCacheUuid() const override { return {}; }
    const DriverCapabilities &GetCapabilities() const override { return m_Capabilities; }
    const ShaderContainerFormat &GetShaderContainerFormat() const override { return m_ShaderContainerFormat; }

  private:
    DriverCapabilities m_Capabilities;
    MultiviewCapabilities m_Multiview;
    FragmentShadingRateCapabilities m_FragmentShadingRate;
    FragmentDensityMapCapabilities m_FragmentDensityMap;
    RecordingShaderContainerFormat m_ShaderContainerFormat;
    std::uint64_t m_Next = 0;
};

} // namespace Runic::Renderer::Testing
