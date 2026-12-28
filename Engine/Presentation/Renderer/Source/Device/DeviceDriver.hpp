#pragma once
/**************************************************************************/
/*  rendering_device_driver.h                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device_driver.h; rewritten in Runic types.

// The driver interface under the render device: what a graphics API must do, in the device's own
// terms. The Vulkan driver (Source/Drivers/Vulkan/) implements it; the render graph's tests use a
// recording driver. Stage A keeps the part of Godot's RenderingDeviceDriver the first rung uses:
// no secondary command buffers, texture slices, multiview, VRS, ray tracing or timestamps yet.
// The pipeline stage and access bits keep Godot's values (not Vulkan's): the driver translates.

#include "RenderDeviceTypes.hpp"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Runic::Renderer::Detail {

// A driver object: an opaque value only the driver reads (Vulkan's driver keeps a pointer or a
// Vulkan handle in it). 0 is no object.
template <class Tag> struct DriverId {
    std::uint64_t id = 0;
    constexpr explicit operator bool() const { return id != 0; }
    friend constexpr bool operator==(DriverId, DriverId) = default;
};

using DriverBufferId = DriverId<struct DriverBufferTag>;
using DriverTextureId = DriverId<struct DriverTextureTag>;
using DriverShaderId = DriverId<struct DriverShaderTag>;
using DriverUniformSetId = DriverId<struct DriverUniformSetTag>;
using DriverPipelineId = DriverId<struct DriverPipelineTag>;
using DriverSamplerId = DriverId<struct DriverSamplerTag>;
using DriverRenderPassId = DriverId<struct DriverRenderPassTag>;
using DriverFramebufferId = DriverId<struct DriverFramebufferTag>;
using DriverCommandPoolId = DriverId<struct DriverCommandPoolTag>;
using DriverCommandBufferId = DriverId<struct DriverCommandBufferTag>;
using DriverFenceId = DriverId<struct DriverFenceTag>;
using DriverSemaphoreId = DriverId<struct DriverSemaphoreTag>;
using DriverSwapChainId = DriverId<struct DriverSwapChainTag>;
using SurfaceId = DriverId<struct SurfaceTag>;

// ---- barriers --------------------------------------------------------------------------------------

enum class TextureLayout : std::uint8_t {
    Undefined,
    General,
    StorageOptimal,
    ColorAttachmentOptimal,
    DepthStencilAttachmentOptimal,
    DepthStencilReadOnlyOptimal,
    ShaderReadOnlyOptimal,
    CopySrcOptimal,
    CopyDstOptimal,
    ResolveSrcOptimal,
    ResolveDstOptimal,
    PresentSrc, // Runic: Godot's swapchain render pass ends in this layout inside the driver
};

enum class PipelineStages : std::uint32_t {
    None = 0,
    TopOfPipe = 1u << 0,
    DrawIndirect = 1u << 1,
    VertexInput = 1u << 2,
    VertexShader = 1u << 3,
    FragmentShader = 1u << 7,
    EarlyFragmentTests = 1u << 8,
    LateFragmentTests = 1u << 9,
    ColorAttachmentOutput = 1u << 10,
    ComputeShader = 1u << 11,
    Copy = 1u << 12,
    BottomOfPipe = 1u << 13,
    Resolve = 1u << 14,
    AllGraphics = 1u << 15,
    AllCommands = 1u << 16,
    ClearStorage = 1u << 17,
};
} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {
RUNIC_RENDERER_FLAGS(Detail::PipelineStages);
}

namespace Runic::Renderer::Detail {

enum class BarrierAccess : std::uint32_t {
    None = 0,
    IndirectCommandRead = 1u << 0,
    IndexRead = 1u << 1,
    VertexAttributeRead = 1u << 2,
    UniformRead = 1u << 3,
    InputAttachmentRead = 1u << 4,
    ShaderRead = 1u << 5,
    ShaderWrite = 1u << 6,
    ColorAttachmentRead = 1u << 7,
    ColorAttachmentWrite = 1u << 8,
    DepthStencilAttachmentRead = 1u << 9,
    DepthStencilAttachmentWrite = 1u << 10,
    CopyRead = 1u << 11,
    CopyWrite = 1u << 12,
    HostRead = 1u << 13,
    HostWrite = 1u << 14,
    MemoryRead = 1u << 15,
    MemoryWrite = 1u << 16,
    ResolveRead = 1u << 25,
    ResolveWrite = 1u << 26,
};
} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {
RUNIC_RENDERER_FLAGS(Detail::BarrierAccess);
}

namespace Runic::Renderer::Detail {

inline constexpr std::uint64_t kWholeBufferSize = ~std::uint64_t{0};

struct MemoryBarrier {
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
};

struct BufferBarrier {
    DriverBufferId buffer;
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
    std::uint64_t offset = 0;
    std::uint64_t size = kWholeBufferSize;
};

struct TextureBarrier {
    DriverTextureId texture;
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
    TextureLayout prevLayout = TextureLayout::Undefined;
    TextureLayout nextLayout = TextureLayout::Undefined;
    bool depth = false; // the aspect: depth, or color
};

// ---- the rest of the vocabulary ----------------------------------------------------------------------

// Where a buffer's memory lives: GPU only, or mapped for the CPU to write (upload) or read (readback).
enum class MemoryKind : std::uint8_t { GpuOnly, Upload, Readback };

enum class AttachmentLoadOp : std::uint8_t { Load, Clear, DontCare };
enum class AttachmentStoreOp : std::uint8_t { Store, DontCare };

struct RenderPassAttachment {
    DataFormat format = DataFormat::Undefined;
    AttachmentLoadOp load = AttachmentLoadOp::DontCare;
    AttachmentStoreOp store = AttachmentStoreOp::Store;
    TextureLayout initialLayout = TextureLayout::Undefined;
    TextureLayout finalLayout = TextureLayout::Undefined;
};

// A clear value of a render pass attachment: a color, or a depth.
struct ClearValue {
    ClearColor color{0.0f};
    float depth = 1.0f;
    bool depthAttachment = false; // which of the two the attachment takes
};

struct BufferCopyRegion {
    std::uint64_t srcOffset = 0;
    std::uint64_t dstOffset = 0;
    std::uint64_t size = 0;
};

// A layer of a texture's first mipmap to or from a packed buffer (slices: a 3D texture's depth).
struct BufferTextureCopyRegion {
    std::uint64_t bufferOffset = 0;
    Extent size;
    bool depth = false;
    std::uint32_t layer = 0;
    std::uint32_t slices = 1;
};

struct PixelRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    Extent size;
};

struct DriverCapabilities {
    std::uint32_t maxPushConstantBytes = 0;
    std::uint64_t minUniformBufferOffsetAlignment = 0;
    std::uint64_t minStorageBufferOffsetAlignment = 0;
    std::uint64_t bufferImageCopyOffsetAlignment = 0;
};

// What a pipeline is built from (the driver keeps no device handles).
struct DriverRenderPipelineSpec {
    DriverShaderId shader;
    DriverRenderPassId renderPass; // any render pass compatible with the framebuffer format
    std::uint32_t colorAttachmentCount = 0;
    const VertexLayout *vertexLayout = nullptr;
    PrimitiveTopology topology = PrimitiveTopology::Triangles;
    CullMode cull = CullMode::None;
    FrontFace frontFace = FrontFace::Clockwise;
    bool depthTest = false;
    bool depthWrite = false;
    CompareOp depthCompare = CompareOp::LessOrEqual;
    bool depthClamp = false;
    bool depthBias = false;
    bool wireframe = false;
    std::span<const ColorBlend> blend; // one per color attachment, or empty
    std::span<const SpecializationConstant> specializationConstants;
};

// The uniform a set binds, in driver objects: a buffer, or one texture and/or sampler per array
// element.
struct DriverUniform {
    std::uint32_t binding = 0;
    UniformType type = UniformType::UniformBuffer;
    DriverBufferId buffer;
    std::vector<DriverTextureId> textures;
    std::vector<DriverSamplerId> samplers;
};

enum class ObjectKind : std::uint8_t {
    Buffer,
    Texture,
    Shader,
    UniformSet,
    Pipeline,
    RenderPass,
    Framebuffer,
    Sampler,
};

class DeviceDriver {
  public:
    virtual ~DeviceDriver() = default;

    virtual const DriverCapabilities &Capabilities() const = 0;
    // Godot's API trait "honors pipeline barriers": a driver that does not gets no barriers.
    virtual bool HonorsBarriers() const = 0;
    // Godot 4.8's API trait "textures require layout transitions": a driver without image layouts does not count a
    // texture's change of usage as a write.
    virtual bool TexturesRequireLayoutTransitions() const = 0;

    // ---- buffers and textures ----
    virtual DriverBufferId BufferCreate(std::uint64_t size, BufferUsage usage, MemoryKind memory) = 0;
    virtual void BufferFree(DriverBufferId buffer) = 0;
    virtual std::byte *BufferMap(DriverBufferId buffer) = 0; // Upload and Readback memory only
    virtual void BufferUnmap(DriverBufferId buffer) = 0;

    virtual DriverTextureId TextureCreate(const TextureSpec &spec) = 0;
    // A view of original's memory (Godot's texture_create_shared): freed before original.
    virtual DriverTextureId TextureCreateShared(DriverTextureId original, const TextureSpec &originalSpec,
                                                const TextureViewSpec &view) = 0;
    virtual void TextureFree(DriverTextureId texture) = 0;
    virtual DriverSamplerId SamplerCreate(const SamplerSpec &spec) = 0;
    virtual void SamplerFree(DriverSamplerId sampler) = 0;

    // ---- shaders, uniform sets, pipelines ----
    // The layout is the one reflected from the stages' SPIR-V (REN-2).
    virtual DriverShaderId ShaderCreate(const ShaderSpec &spec, const ShaderLayout &layout) = 0;
    virtual void ShaderFree(DriverShaderId shader) = 0;
    virtual DriverUniformSetId UniformSetCreate(std::span<const DriverUniform> uniforms,
                                                DriverShaderId shader, std::uint32_t setIndex) = 0;
    virtual void UniformSetFree(DriverUniformSetId set) = 0;
    virtual DriverPipelineId RenderPipelineCreate(const DriverRenderPipelineSpec &spec) = 0;
    virtual DriverPipelineId ComputePipelineCreate(DriverShaderId shader,
                                                   std::span<const SpecializationConstant> constants) = 0;
    virtual void PipelineFree(DriverPipelineId pipeline) = 0;

    // ---- the pipeline cache (Godot's pipeline_cache_*) ----
    // Creates the cache every pipeline is built through, from data a PipelineCacheSerialize wrote
    // before (empty: none). Returns the bytes of cache data it used: 0 when the data is not from
    // this GPU and driver, or is broken (then the cache starts empty).
    virtual std::uint64_t PipelineCacheCreate(std::span<const std::byte> data) = 0;
    // The cache's data with its header, to give PipelineCacheCreate on a later run.
    virtual std::vector<std::byte> PipelineCacheSerialize() = 0;

    // ---- render passes and framebuffers ----
    virtual DriverRenderPassId RenderPassCreate(std::span<const RenderPassAttachment> attachments) = 0;
    virtual void RenderPassFree(DriverRenderPassId pass) = 0;
    virtual DriverFramebufferId FramebufferCreate(DriverRenderPassId pass,
                                                  std::span<const DriverTextureId> attachments,
                                                  Extent size) = 0;
    virtual void FramebufferFree(DriverFramebufferId framebuffer) = 0;

    // ---- synchronization and submission ----
    virtual DriverFenceId FenceCreate() = 0;
    virtual void FenceWait(DriverFenceId fence) = 0; // returns with the fence reset
    virtual void FenceFree(DriverFenceId fence) = 0;
    virtual DriverSemaphoreId SemaphoreCreate() = 0;
    virtual void SemaphoreFree(DriverSemaphoreId semaphore) = 0;

    virtual DriverCommandPoolId CommandPoolCreate() = 0;
    virtual void CommandPoolReset(DriverCommandPoolId pool) = 0;
    virtual void CommandPoolFree(DriverCommandPoolId pool) = 0;
    virtual DriverCommandBufferId CommandBufferCreate(DriverCommandPoolId pool) = 0;
    virtual void CommandBufferBegin(DriverCommandBufferId buffer) = 0;
    virtual void CommandBufferEnd(DriverCommandBufferId buffer) = 0;

    // Submits the command buffers (waiting on the images the swapchains acquired) and signals the
    // fence, then presents the swapchains. False when a swapchain went out of date: the device
    // rebuilds it at its next PrepareScreen.
    virtual bool QueueExecuteAndPresent(std::span<const DriverCommandBufferId> buffers,
                                        DriverFenceId fence,
                                        std::span<const DriverSwapChainId> swapChains) = 0;
    virtual void WaitIdle() = 0;

    // ---- swapchains (one per surface) ----
    virtual DriverSwapChainId SwapChainCreate(SurfaceId surface) = 0;
    // Rebuilds the swapchain at the surface's current size; false while the surface has no area.
    virtual bool SwapChainResize(DriverSwapChainId swapChain, std::uint32_t desiredImageCount) = 0;
    // The framebuffer of the image acquired for frameIndex; none with resizeRequired set when the
    // swapchain must be rebuilt first.
    virtual DriverFramebufferId SwapChainAcquireFramebuffer(DriverSwapChainId swapChain,
                                                            std::uint32_t frameIndex,
                                                            bool &resizeRequired) = 0;
    virtual DriverRenderPassId SwapChainRenderPass(DriverSwapChainId swapChain) = 0;
    virtual DataFormat SwapChainFormat(DriverSwapChainId swapChain) = 0;
    virtual Extent SwapChainExtent(DriverSwapChainId swapChain) = 0;
    virtual std::uint32_t SwapChainImageCount(DriverSwapChainId swapChain) = 0;
    virtual void SwapChainFree(DriverSwapChainId swapChain) = 0;

    // ---- commands ----
    virtual void CommandPipelineBarrier(DriverCommandBufferId buffer, PipelineStages srcStages,
                                        PipelineStages dstStages,
                                        std::span<const MemoryBarrier> memoryBarriers,
                                        std::span<const BufferBarrier> bufferBarriers,
                                        std::span<const TextureBarrier> textureBarriers) = 0;
    virtual void CommandCopyBuffer(DriverCommandBufferId buffer, DriverBufferId src,
                                   DriverBufferId dst, const BufferCopyRegion &region) = 0;
    virtual void CommandCopyBufferToTexture(DriverCommandBufferId buffer, DriverBufferId src, DriverTextureId dst,
                                            TextureLayout dstLayout, const BufferTextureCopyRegion &region) = 0;
    virtual void CommandCopyTextureToBuffer(DriverCommandBufferId buffer, DriverTextureId src,
                                            TextureLayout srcLayout, DriverBufferId dst,
                                            const BufferTextureCopyRegion &region) = 0;

    virtual void CommandBeginRenderPass(DriverCommandBufferId buffer, DriverRenderPassId pass,
                                        DriverFramebufferId framebuffer, const PixelRect &region,
                                        std::span<const ClearValue> clearValues) = 0;
    virtual void CommandEndRenderPass(DriverCommandBufferId buffer) = 0;
    virtual void CommandSetViewport(DriverCommandBufferId buffer, const PixelRect &rect) = 0;
    virtual void CommandSetScissor(DriverCommandBufferId buffer, const PixelRect &rect) = 0;
    virtual void CommandBindRenderPipeline(DriverCommandBufferId buffer, DriverPipelineId pipeline) = 0;
    virtual void CommandBindComputePipeline(DriverCommandBufferId buffer, DriverPipelineId pipeline) = 0;
    virtual void CommandBindUniformSet(DriverCommandBufferId buffer, DriverUniformSetId set,
                                       DriverShaderId shader, std::uint32_t setIndex,
                                       bool compute) = 0;
    virtual void CommandBindVertexBuffer(DriverCommandBufferId buffer, DriverBufferId vertices,
                                         std::uint64_t offset) = 0;
    virtual void CommandBindVertexBuffers(DriverCommandBufferId buffer, std::span<const DriverBufferId> vertices,
                                          std::span<const std::uint64_t> offsets) = 0;
    virtual void CommandBindIndexBuffer(DriverCommandBufferId buffer, DriverBufferId indices, IndexFormat format,
                                        std::uint64_t offset) = 0;
    virtual void CommandDrawIndexed(DriverCommandBufferId buffer, std::uint32_t indexCount, std::uint32_t instanceCount,
                                    std::uint32_t firstIndex) = 0;
    virtual void CommandSetDepthBias(DriverCommandBufferId buffer, float constantFactor, float slopeFactor) = 0;
    virtual void CommandPushConstants(DriverCommandBufferId buffer, DriverShaderId shader,
                                      std::span<const std::byte> data) = 0;
    virtual void CommandDraw(DriverCommandBufferId buffer, std::uint32_t vertexCount,
                             std::uint32_t instanceCount) = 0;
    virtual void CommandDispatch(DriverCommandBufferId buffer, std::uint32_t x, std::uint32_t y,
                                 std::uint32_t z) = 0;

    virtual void CommandBeginLabel(DriverCommandBufferId buffer, std::string_view name,
                                   const LabelColor &color) = 0;
    virtual void CommandEndLabel(DriverCommandBufferId buffer) = 0;

    // ---- names for tools ----
    virtual void SetObjectName(ObjectKind kind, std::uint64_t driverId, std::string_view name) = 0;
};

} // namespace Runic::Renderer::Detail
