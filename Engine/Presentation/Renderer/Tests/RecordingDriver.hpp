// A driver that records the commands the render graph gives it, so the graph's tests read the order
// of commands and the barriers between them without a GPU.

#pragma once

#include "Device/DeviceDriver.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Runic::Renderer::Testing {

using namespace Runic::Renderer::Detail;

struct RecordedBarrier {
    PipelineStages srcStages = PipelineStages::None;
    PipelineStages dstStages = PipelineStages::None;
    std::vector<MemoryBarrier> memory;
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

    const DriverCapabilities &Capabilities() const override { return m_Capabilities; }
    bool HonorsBarriers() const override { return honorsBarriers; }
    bool TexturesRequireLayoutTransitions() const override { return texturesRequireLayoutTransitions; }

    DriverBufferId BufferCreate(std::uint64_t, BufferUsage, MemoryKind) override { return {++m_Next}; }
    void BufferFree(DriverBufferId) override {}
    std::byte *BufferMap(DriverBufferId) override { return nullptr; }
    void BufferUnmap(DriverBufferId) override {}
    DriverTextureId TextureCreate(const TextureSpec &) override { return {++m_Next}; }
    DriverTextureId TextureCreateShared(DriverTextureId, const TextureSpec &, const TextureViewSpec &) override {
        return {++m_Next};
    }
    DriverSamplerId SamplerCreate(const SamplerSpec &) override { return {++m_Next}; }
    void SamplerFree(DriverSamplerId) override {}
    void TextureFree(DriverTextureId) override {}
    DriverShaderId ShaderCreate(const ShaderSpec &, const ShaderLayout &) override {
        return {++m_Next};
    }
    std::uint64_t PipelineCacheCreate(std::span<const std::byte>) override { return 0; }
    std::vector<std::byte> PipelineCacheSerialize() override { return {}; }
    void ShaderFree(DriverShaderId) override {}
    DriverUniformSetId UniformSetCreate(std::span<const DriverUniform>, DriverShaderId,
                                        std::uint32_t) override {
        return {++m_Next};
    }
    void UniformSetFree(DriverUniformSetId) override {}
    DriverPipelineId RenderPipelineCreate(const DriverRenderPipelineSpec &) override { return {++m_Next}; }
    DriverPipelineId ComputePipelineCreate(DriverShaderId, std::span<const SpecializationConstant>) override {
        return {++m_Next};
    }
    void PipelineFree(DriverPipelineId) override {}
    DriverRenderPassId RenderPassCreate(std::span<const RenderPassAttachment>) override { return {++m_Next}; }
    void RenderPassFree(DriverRenderPassId) override {}
    DriverFramebufferId FramebufferCreate(DriverRenderPassId, std::span<const DriverTextureId>,
                                          Extent) override {
        return {++m_Next};
    }
    void FramebufferFree(DriverFramebufferId) override {}
    DriverFenceId FenceCreate() override { return {++m_Next}; }
    void FenceWait(DriverFenceId) override {}
    void FenceFree(DriverFenceId) override {}
    DriverSemaphoreId SemaphoreCreate() override { return {++m_Next}; }
    void SemaphoreFree(DriverSemaphoreId) override {}
    DriverCommandPoolId CommandPoolCreate() override { return {++m_Next}; }
    void CommandPoolReset(DriverCommandPoolId) override {}
    void CommandPoolFree(DriverCommandPoolId) override {}
    DriverCommandBufferId CommandBufferCreate(DriverCommandPoolId) override { return {++m_Next}; }
    void CommandBufferBegin(DriverCommandBufferId) override {}
    void CommandBufferEnd(DriverCommandBufferId) override {}
    bool QueueExecuteAndPresent(std::span<const DriverCommandBufferId>, DriverFenceId,
                                std::span<const DriverSwapChainId>) override {
        return true;
    }
    void WaitIdle() override {}
    DriverSwapChainId SwapChainCreate(SurfaceId) override { return {++m_Next}; }
    bool SwapChainResize(DriverSwapChainId, std::uint32_t) override { return true; }
    DriverFramebufferId SwapChainAcquireFramebuffer(DriverSwapChainId, std::uint32_t, bool &) override {
        return {++m_Next};
    }
    DriverRenderPassId SwapChainRenderPass(DriverSwapChainId) override { return {++m_Next}; }
    DataFormat SwapChainFormat(DriverSwapChainId) override { return DataFormat::B8G8R8A8Unorm; }
    Extent SwapChainExtent(DriverSwapChainId) override { return {}; }
    std::uint32_t SwapChainImageCount(DriverSwapChainId) override { return 0; }
    void SwapChainFree(DriverSwapChainId) override {}

    void CommandPipelineBarrier(DriverCommandBufferId, PipelineStages src, PipelineStages dst,
                                std::span<const MemoryBarrier> memory,
                                std::span<const BufferBarrier> buffers,
                                std::span<const TextureBarrier> textures) override {
        RecordedCall call{"barrier"};
        call.barrier = {src, dst, {memory.begin(), memory.end()}, {buffers.begin(), buffers.end()},
                        {textures.begin(), textures.end()}};
        calls.push_back(call);
    }
    void CommandCopyBuffer(DriverCommandBufferId, DriverBufferId, DriverBufferId dst,
                           const BufferCopyRegion &) override {
        calls.push_back({"copy", dst.id});
    }
    void CommandCopyBufferToTexture(DriverCommandBufferId, DriverBufferId, DriverTextureId dst, TextureLayout,
                                    const BufferTextureCopyRegion &) override {
        calls.push_back({"copy-to-texture", dst.id});
    }
    void CommandCopyTextureToBuffer(DriverCommandBufferId, DriverTextureId src, TextureLayout,
                                    DriverBufferId, const BufferTextureCopyRegion &) override {
        calls.push_back({"copy-texture", src.id});
    }
    void CommandBeginRenderPass(DriverCommandBufferId, DriverRenderPassId, DriverFramebufferId fb,
                                const PixelRect &, std::span<const ClearValue>) override {
        calls.push_back({"begin-pass", fb.id});
    }
    void CommandEndRenderPass(DriverCommandBufferId) override { calls.push_back({"end-pass"}); }
    void CommandSetViewport(DriverCommandBufferId, const PixelRect &) override {
        calls.push_back({"viewport"});
    }
    void CommandSetScissor(DriverCommandBufferId, const PixelRect &) override {
        calls.push_back({"scissor"});
    }
    void CommandBindRenderPipeline(DriverCommandBufferId, DriverPipelineId p) override {
        calls.push_back({"bind-render-pipeline", p.id});
    }
    void CommandBindComputePipeline(DriverCommandBufferId, DriverPipelineId p) override {
        calls.push_back({"bind-compute-pipeline", p.id});
    }
    void CommandBindUniformSet(DriverCommandBufferId, DriverUniformSetId set, DriverShaderId,
                               std::uint32_t, bool) override {
        calls.push_back({"bind-set", set.id});
    }
    void CommandBindVertexBuffer(DriverCommandBufferId, DriverBufferId b, std::uint64_t) override {
        calls.push_back({"bind-vertices", b.id});
    }
    void CommandBindVertexBuffers(DriverCommandBufferId, std::span<const DriverBufferId> b,
                                  std::span<const std::uint64_t>) override {
        calls.push_back({"bind-vertices", b.empty() ? 0 : b.front().id});
    }
    void CommandBindIndexBuffer(DriverCommandBufferId, DriverBufferId b, IndexFormat, std::uint64_t) override {
        calls.push_back({"bind-indices", b.id});
    }
    void CommandDrawIndexed(DriverCommandBufferId, std::uint32_t indices, std::uint32_t, std::uint32_t) override {
        calls.push_back({"draw-indexed", indices});
    }
    void CommandSetDepthBias(DriverCommandBufferId, float, float) override { calls.push_back({"depth-bias"}); }
    void CommandPushConstants(DriverCommandBufferId, DriverShaderId, std::span<const std::byte>) override {
        calls.push_back({"push"});
    }
    void CommandDraw(DriverCommandBufferId, std::uint32_t vertices, std::uint32_t) override {
        calls.push_back({"draw", vertices});
    }
    void CommandDispatch(DriverCommandBufferId, std::uint32_t x, std::uint32_t, std::uint32_t) override {
        calls.push_back({"dispatch", x});
    }
    void CommandBeginLabel(DriverCommandBufferId, std::string_view name, const LabelColor &) override {
        RecordedCall call{"begin-label"};
        call.label = std::string(name);
        calls.push_back(call);
    }
    void CommandEndLabel(DriverCommandBufferId) override { calls.push_back({"end-label"}); }
    void SetObjectName(ObjectKind, std::uint64_t, std::string_view) override {}

  private:
    DriverCapabilities m_Capabilities;
    std::uint64_t m_Next = 0;
};

} // namespace Runic::Renderer::Testing
