#pragma once
/**************************************************************************/
/*  rendering_device_driver_vulkan.h                                      */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_device_driver_vulkan.h; rewritten in Runic types.

// The Vulkan driver: the logical device with one graphics queue that also presents, memory through
// the Vulkan Memory Allocator, and every DeviceDriver call in Vulkan. Device functions come from the
// driver's own volk table, so several devices can live in one process.

#include "Device/DeviceDriver.hpp"
#include "Drivers/Vulkan/VulkanContext.hpp"

#include <volk.h>

#include <vk_mem_alloc.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace Runic::Renderer::Detail {

class VulkanDriver final : public DeviceDriver {
  public:
    // Opens a device on gpu; presentSurface (when given) must be presentable from its queue.
    static Core::Result<std::unique_ptr<VulkanDriver>> Create(VulkanContext &context, const VulkanGpu &gpu,
                                                              std::uint32_t framesInFlight);
    ~VulkanDriver() override;

    // True when the GPU's graphics queue can present to the surface.
    static bool CanPresent(const VulkanGpu &gpu, VkSurfaceKHR surface);
    // The index of the GPU's graphics queue family, or none.
    static bool FindGraphicsQueueFamily(const VulkanGpu &gpu, std::uint32_t &family);

    std::string ApiVersionText() const;

    const DriverCapabilities &Capabilities() const override { return m_Capabilities; }
    bool HonorsBarriers() const override { return true; }
    bool TexturesRequireLayoutTransitions() const override { return true; }

    DriverBufferId BufferCreate(std::uint64_t size, BufferUsage usage, MemoryKind memory) override;
    void BufferFree(DriverBufferId buffer) override;
    std::byte *BufferMap(DriverBufferId buffer) override;
    void BufferUnmap(DriverBufferId buffer) override;

    DriverTextureId TextureCreate(const TextureSpec &spec) override;
    DriverTextureId TextureCreateShared(DriverTextureId original, const TextureSpec &originalSpec,
                                        const TextureViewSpec &view) override;
    void TextureFree(DriverTextureId texture) override;
    DriverSamplerId SamplerCreate(const SamplerSpec &spec) override;
    void SamplerFree(DriverSamplerId sampler) override;

    DriverShaderId ShaderCreate(const ShaderSpec &spec, const ShaderLayout &layout) override;
    void ShaderFree(DriverShaderId shader) override;
    DriverUniformSetId UniformSetCreate(std::span<const DriverUniform> uniforms, DriverShaderId shader,
                                        std::uint32_t setIndex) override;
    void UniformSetFree(DriverUniformSetId set) override;
    DriverPipelineId RenderPipelineCreate(const DriverRenderPipelineSpec &spec) override;
    DriverPipelineId ComputePipelineCreate(DriverShaderId shader,
                                           std::span<const SpecializationConstant> constants) override;
    void PipelineFree(DriverPipelineId pipeline) override;

    DriverRenderPassId RenderPassCreate(std::span<const RenderPassAttachment> attachments) override;
    void RenderPassFree(DriverRenderPassId pass) override;
    DriverFramebufferId FramebufferCreate(DriverRenderPassId pass, std::span<const DriverTextureId> attachments,
                                          Extent size) override;
    void FramebufferFree(DriverFramebufferId framebuffer) override;

    DriverFenceId FenceCreate() override;
    void FenceWait(DriverFenceId fence) override;
    void FenceFree(DriverFenceId fence) override;
    DriverSemaphoreId SemaphoreCreate() override;
    void SemaphoreFree(DriverSemaphoreId semaphore) override;

    DriverCommandPoolId CommandPoolCreate() override;
    void CommandPoolReset(DriverCommandPoolId pool) override;
    void CommandPoolFree(DriverCommandPoolId pool) override;
    DriverCommandBufferId CommandBufferCreate(DriverCommandPoolId pool) override;
    void CommandBufferBegin(DriverCommandBufferId buffer) override;
    void CommandBufferEnd(DriverCommandBufferId buffer) override;

    bool QueueExecuteAndPresent(std::span<const DriverCommandBufferId> buffers, DriverFenceId fence,
                                std::span<const DriverSwapChainId> swapChains) override;
    void WaitIdle() override;

    DriverSwapChainId SwapChainCreate(SurfaceId surface) override;
    bool SwapChainResize(DriverSwapChainId swapChain, std::uint32_t desiredImageCount) override;
    DriverFramebufferId SwapChainAcquireFramebuffer(DriverSwapChainId swapChain, std::uint32_t frameIndex,
                                                    bool &resizeRequired) override;
    DriverRenderPassId SwapChainRenderPass(DriverSwapChainId swapChain) override;
    DataFormat SwapChainFormat(DriverSwapChainId swapChain) override;
    Extent SwapChainExtent(DriverSwapChainId swapChain) override;
    std::uint32_t SwapChainImageCount(DriverSwapChainId swapChain) override;
    void SwapChainFree(DriverSwapChainId swapChain) override;

    void CommandPipelineBarrier(DriverCommandBufferId buffer, PipelineStages srcStages, PipelineStages dstStages,
                                std::span<const MemoryBarrier> memoryBarriers,
                                std::span<const BufferBarrier> bufferBarriers,
                                std::span<const TextureBarrier> textureBarriers) override;
    void CommandCopyBuffer(DriverCommandBufferId buffer, DriverBufferId src, DriverBufferId dst,
                           const BufferCopyRegion &region) override;
    void CommandCopyBufferToTexture(DriverCommandBufferId buffer, DriverBufferId src, DriverTextureId dst,
                                    TextureLayout dstLayout, const BufferTextureCopyRegion &region) override;
    void CommandCopyTextureToBuffer(DriverCommandBufferId buffer, DriverTextureId src, TextureLayout srcLayout,
                                    DriverBufferId dst, const BufferTextureCopyRegion &region) override;
    void CommandBeginRenderPass(DriverCommandBufferId buffer, DriverRenderPassId pass, DriverFramebufferId framebuffer,
                                const PixelRect &region, std::span<const ClearValue> clearValues) override;
    void CommandEndRenderPass(DriverCommandBufferId buffer) override;
    void CommandSetViewport(DriverCommandBufferId buffer, const PixelRect &rect) override;
    void CommandSetScissor(DriverCommandBufferId buffer, const PixelRect &rect) override;
    void CommandBindRenderPipeline(DriverCommandBufferId buffer, DriverPipelineId pipeline) override;
    void CommandBindComputePipeline(DriverCommandBufferId buffer, DriverPipelineId pipeline) override;
    void CommandBindUniformSet(DriverCommandBufferId buffer, DriverUniformSetId set, DriverShaderId shader,
                               std::uint32_t setIndex, bool compute) override;
    void CommandBindVertexBuffer(DriverCommandBufferId buffer, DriverBufferId vertices, std::uint64_t offset) override;
    void CommandBindVertexBuffers(DriverCommandBufferId buffer, std::span<const DriverBufferId> vertices,
                                  std::span<const std::uint64_t> offsets) override;
    void CommandBindIndexBuffer(DriverCommandBufferId buffer, DriverBufferId indices, IndexFormat format,
                                std::uint64_t offset) override;
    void CommandDrawIndexed(DriverCommandBufferId buffer, std::uint32_t indexCount, std::uint32_t instanceCount,
                            std::uint32_t firstIndex) override;
    void CommandSetDepthBias(DriverCommandBufferId buffer, float constantFactor, float slopeFactor) override;
    void CommandPushConstants(DriverCommandBufferId buffer, DriverShaderId shader,
                              std::span<const std::byte> data) override;
    void CommandDraw(DriverCommandBufferId buffer, std::uint32_t vertexCount, std::uint32_t instanceCount) override;
    void CommandDispatch(DriverCommandBufferId buffer, std::uint32_t x, std::uint32_t y, std::uint32_t z) override;
    void CommandBeginLabel(DriverCommandBufferId buffer, std::string_view name, const LabelColor &color) override;
    void CommandEndLabel(DriverCommandBufferId buffer) override;

    void SetObjectName(ObjectKind kind, std::uint64_t driverId, std::string_view name) override;

    std::uint64_t PipelineCacheCreate(std::span<const std::byte> data) override;
    std::vector<std::byte> PipelineCacheSerialize() override;

    struct SwapChain;

  private:
    explicit VulkanDriver(VulkanContext &context) : m_Context(context) {}
    Core::Result<void> Initialize(const VulkanGpu &gpu, std::uint32_t framesInFlight);
    void SwapChainRelease(SwapChain &swapChain);
    void NameHandle(VkObjectType type, std::uint64_t handle, std::string_view name);

    VulkanContext &m_Context;
    VkPhysicalDevice m_PhysicalDevice = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties m_Properties{};
    VkDevice m_Device = VK_NULL_HANDLE;
    VolkDeviceTable m_Vk{};
    std::uint32_t m_QueueFamily = 0;
    VkQueue m_Queue = VK_NULL_HANDLE;
    VmaAllocator m_Allocator = VK_NULL_HANDLE;
    VkPipelineCache m_PipelineCache = VK_NULL_HANDLE; // every pipeline is created through it
    DriverCapabilities m_Capabilities;
    bool m_SamplerAnisotropy = false;
    bool m_DepthClamp = false;
    bool m_FillModeNonSolid = false;
    std::uint32_t m_FramesInFlight = 0;
    // The image-acquired semaphores the next submission waits on.
    std::vector<VkSemaphore> m_PendingAcquireSemaphores;
};

} // namespace Runic::Renderer::Detail
