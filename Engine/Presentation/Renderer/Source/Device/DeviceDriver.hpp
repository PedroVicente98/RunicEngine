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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device_driver.h, servers/rendering/rendering_device_driver.cpp; rewritten in Runic types.

// The driver interface under the render device (Godot's RenderingDeviceDriver), whole: what a graphics API must do,
// in the device's own terms. The Vulkan driver (Source/Drivers/Vulkan/) implements it; the render graph's tests use a
// recording driver. Godot's design principles hold: little validation, errors as an empty id or false, enums and
// structures that follow Vulkan's values (the Vulkan driver asserts it), no allocation in quick calls, ids backed by
// the native handles or addresses, and no call back into the device.

#include "Basis.hpp"
#include "PagedAllocator.hpp"
#include "Rect2i.hpp"
#include "RenderDeviceTypes.hpp"

#include "Result.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

class ShaderContainer;
class ShaderContainerFormat;

// This helps using a single paged allocator for many resource types (Godot's VersatileResourceTemplate): one slot
// holds the largest of the types, and each type is built in it and destroyed out of it.
template <typename... ResourceTypes> struct VersatileResourceTemplate {
    static constexpr std::size_t kResourceSizes[] = {sizeof(ResourceTypes)...};
    static constexpr std::size_t kMaxResourceSize = std::max({sizeof(ResourceTypes)...});
    // Godot's slot is bytes only; the alignment keeps every type's fields aligned whatever the sizes (a Runic
    // addition: Godot's sizes happen to be multiples of their alignment).
    alignas(ResourceTypes...) std::uint8_t data[kMaxResourceSize];

    template <typename T> static T *Allocate(Core::PagedAllocator<VersatileResourceTemplate, true> &allocator) {
        // A Runic check: a type larger than the slot would overflow it (Godot does not check).
        static_assert(sizeof(T) <= kMaxResourceSize && alignof(T) <= alignof(VersatileResourceTemplate));
        T *obj = reinterpret_cast<T *>(allocator.Allocate());
        ::new (obj) T;
        return obj;
    }

    template <typename T>
    static void Free(Core::PagedAllocator<VersatileResourceTemplate, true> &allocator, T *object) {
        object->~T();
        allocator.Free(reinterpret_cast<VersatileResourceTemplate *>(object));
    }
};

// A driver object: an opaque value only the driver reads (Vulkan's driver keeps a pointer or a Vulkan handle in it).
// 0 is no object. Godot's ID and DEFINE_ID.
template <class Tag> struct DriverId {
    std::uint64_t id = 0;
    constexpr explicit operator bool() const { return id != 0; }
    friend constexpr bool operator==(DriverId, DriverId) = default;
    friend constexpr bool operator<(DriverId a, DriverId b) { return a.id < b.id; }
};

using DriverBufferId = DriverId<struct DriverBufferTag>;
using DriverTextureId = DriverId<struct DriverTextureTag>;
using DriverSamplerId = DriverId<struct DriverSamplerTag>;
using DriverVertexFormatId = DriverId<struct DriverVertexFormatTag>;
using DriverCommandQueueId = DriverId<struct DriverCommandQueueTag>;
using DriverCommandQueueFamilyId = DriverId<struct DriverCommandQueueFamilyTag>;
using DriverCommandPoolId = DriverId<struct DriverCommandPoolTag>;
using DriverCommandBufferId = DriverId<struct DriverCommandBufferTag>;
using DriverSwapChainId = DriverId<struct DriverSwapChainTag>;
using DriverFramebufferId = DriverId<struct DriverFramebufferTag>;
using DriverShaderId = DriverId<struct DriverShaderTag>;
using DriverUniformSetId = DriverId<struct DriverUniformSetTag>;
using DriverPipelineId = DriverId<struct DriverPipelineTag>;
using DriverRenderPassId = DriverId<struct DriverRenderPassTag>;
using DriverQueryPoolId = DriverId<struct DriverQueryPoolTag>;
using DriverFenceId = DriverId<struct DriverFenceTag>;
using DriverSemaphoreId = DriverId<struct DriverSemaphoreTag>;
using DriverAccelerationStructureId = DriverId<struct DriverAccelerationStructureTag>;
using DriverRaytracingPipelineId = DriverId<struct DriverRaytracingPipelineTag>;
// A surface of the context (Godot's RenderingContextDriver::SurfaceID).
using SurfaceId = DriverId<struct SurfaceTag>;

// ---- memory ------------------------------------------------------------------------------------------------------

enum class MemoryAllocationType : std::uint8_t {
    Cpu, // for images, CPU allocation also means linear; GPU is tiling optimal
    Gpu,
    GpuMappable, // on UMA devices, or discrete devices with ReBAR
};

// ---- buffers -----------------------------------------------------------------------------------------------------

enum class DriverBufferUsage : std::uint32_t {
    None = 0,
    TransferFrom = 1u << 0,
    TransferTo = 1u << 1,
    Texel = 1u << 2,
    Uniform = 1u << 4,
    Storage = 1u << 5,
    Index = 1u << 6,
    Vertex = 1u << 7,
    Indirect = 1u << 8,
    ShaderBindingTable = 1u << 10,
    DeviceAddress = 1u << 17,
    AccelerationStructureBuildInputReadOnly = 1u << 19,
    AccelerationStructureStorage = 1u << 20,
    // No Vulkan equivalent: an unclaimed bit.
    DynamicPersistent = 1u << 31,
};
} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {
RUNIC_RENDERER_FLAGS(Detail::DriverBufferUsage);
}

namespace Runic::Renderer::Detail {

inline constexpr std::uint64_t kBufferWholeSize = ~0ULL;

// ---- textures ----------------------------------------------------------------------------------------------------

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
    FragmentShadingRateAttachmentOptimal,
    FragmentDensityMapAttachmentOptimal,
};
inline constexpr std::size_t kTextureLayoutCount =
    static_cast<std::size_t>(TextureLayout::FragmentDensityMapAttachmentOptimal) + 1;

enum class TextureAspect : std::uint8_t { Color = 0, Depth = 1, Stencil = 2 };

// Godot's TextureUsageMethod: the driver's own texture usages, past TextureUsage's last bit.
inline constexpr std::uint32_t kTextureUsageVrsFragmentShadingRateBit =
    static_cast<std::uint32_t>(TextureUsage::DepthResolveAttachment) << 1;
inline constexpr std::uint32_t kTextureUsageVrsFragmentDensityMapBit =
    static_cast<std::uint32_t>(TextureUsage::DepthResolveAttachment) << 2;

enum class TextureAspectBits : std::uint32_t {
    None = 0,
    Color = 1u << static_cast<unsigned>(TextureAspect::Color),
    Depth = 1u << static_cast<unsigned>(TextureAspect::Depth),
    Stencil = 1u << static_cast<unsigned>(TextureAspect::Stencil),
};
} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {
RUNIC_RENDERER_FLAGS(Detail::TextureAspectBits);
}

namespace Runic::Renderer::Detail {

struct TextureSubresource {
    TextureAspect aspect = TextureAspect::Color;
    std::uint32_t layer = 0;
    std::uint32_t mipmap = 0;
};

struct TextureSubresourceLayers {
    TextureAspectBits aspect = TextureAspectBits::None;
    std::uint32_t mipmap = 0;
    std::uint32_t baseLayer = 0;
    std::uint32_t layerCount = 0;
};

struct TextureSubresourceRange {
    TextureAspectBits aspect = TextureAspectBits::None;
    std::uint32_t baseMipmap = 0;
    std::uint32_t mipmapCount = 0;
    std::uint32_t baseLayer = 0;
    std::uint32_t layerCount = 0;
};

struct TextureCopyableLayout {
    std::uint64_t size = 0;
    std::uint64_t rowPitch = 0;
};

// ---- vertex arrays -----------------------------------------------------------------------------------------------

// Godot's VertexAttributeBindingsMap.
using VertexAttributeBindingsMap = std::unordered_map<std::uint32_t, VertexAttributeBinding>;

// ---- barriers ----------------------------------------------------------------------------------------------------

enum class PipelineStages : std::uint32_t {
    None = 0,
    TopOfPipe = 1u << 0,
    DrawIndirect = 1u << 1,
    VertexInput = 1u << 2,
    VertexShader = 1u << 3,
    TessellationControlShader = 1u << 4,
    TessellationEvaluationShader = 1u << 5,
    GeometryShader = 1u << 6,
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
    RayTracingShader = 1u << 21,
    FragmentShadingRateAttachment = 1u << 22,
    FragmentDensityProcess = 1u << 23,
    AccelerationStructureBuild = 1u << 25,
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
    AccelerationStructureRead = 1u << 21,
    AccelerationStructureWrite = 1u << 22,
    FragmentShadingRateAttachmentRead = 1u << 23,
    FragmentDensityMapAttachmentRead = 1u << 24,
    ResolveRead = 1u << 25,
    ResolveWrite = 1u << 26,
    StorageClear = 1u << 27,
};
} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {
RUNIC_RENDERER_FLAGS(Detail::BarrierAccess);
}

namespace Runic::Renderer::Detail {

// Godot's MemoryAccessBarrier.
struct MemoryAccessBarrier {
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
};

struct BufferBarrier {
    DriverBufferId buffer;
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

struct TextureBarrier {
    DriverTextureId texture;
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
    TextureLayout prevLayout = TextureLayout::Undefined;
    TextureLayout nextLayout = TextureLayout::Undefined;
    TextureSubresourceRange subresources;
};

struct AccelerationStructureBarrier {
    DriverAccelerationStructureId accelerationStructure;
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

// ---- command buffers ---------------------------------------------------------------------------------------------

enum class CommandQueueFamilyBits : std::uint32_t {
    None = 0,
    Graphics = 0x1,
    Compute = 0x2,
    Transfer = 0x4,
};
} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {
RUNIC_RENDERER_FLAGS(Detail::CommandQueueFamilyBits);
}

namespace Runic::Renderer::Detail {

enum class CommandBufferType : std::uint8_t { Primary, Secondary };

// ---- shaders -----------------------------------------------------------------------------------------------------

inline constexpr std::uint32_t kNoBinding = 0xffffffff; // Godot's binding index as specified in the shader

struct ImmutableSampler {
    UniformType type = UniformType::Sampler;
    std::uint32_t binding = kNoBinding;
    std::vector<std::uint64_t> ids;
};

// ---- uniform sets ------------------------------------------------------------------------------------------------

struct BoundUniform {
    UniformType type = UniformType::Sampler;
    std::uint32_t binding = kNoBinding;
    std::vector<std::uint64_t> ids;
    // An immutable sampler: skipped when the set is made, since the pipeline layout holds it.
    bool immutableSampler = false;

    bool IsDynamic() const {
        return type == UniformType::StorageBufferDynamic || type == UniformType::UniformBufferDynamic;
    }
};

// ---- transfers ---------------------------------------------------------------------------------------------------

struct BufferCopyRegion {
    std::uint64_t srcOffset = 0;
    std::uint64_t dstOffset = 0;
    std::uint64_t size = 0;
};

struct TextureCopyRegion {
    TextureSubresourceLayers srcSubresources;
    Math::IVec3 srcOffset{0};
    TextureSubresourceLayers dstSubresources;
    Math::IVec3 dstOffset{0};
    Math::IVec3 size{0};
};

struct BufferTextureCopyRegion {
    std::uint64_t bufferOffset = 0;
    std::uint64_t rowPitch = 0;
    TextureSubresource textureSubresource;
    Math::IVec3 textureOffset{0};
    Math::IVec3 textureRegionSize{0};
};

// ---- rendering ---------------------------------------------------------------------------------------------------

enum class AttachmentLoadOp : std::uint8_t { Load = 0, Clear = 1, DontCare = 2 };
enum class AttachmentStoreOp : std::uint8_t { Store = 0, DontCare = 1 };

struct Attachment {
    DataFormat format = DataFormat::Undefined;
    TextureSamples samples = TextureSamples::Samples1;
    AttachmentLoadOp loadOp = AttachmentLoadOp::DontCare;
    AttachmentStoreOp storeOp = AttachmentStoreOp::DontCare;
    AttachmentLoadOp stencilLoadOp = AttachmentLoadOp::DontCare;
    AttachmentStoreOp stencilStoreOp = AttachmentStoreOp::DontCare;
    TextureLayout initialLayout = TextureLayout::Undefined;
    TextureLayout finalLayout = TextureLayout::Undefined;
};

struct AttachmentReference {
    static constexpr std::uint32_t kUnused = 0xffffffff;
    std::uint32_t attachment = kUnused;
    TextureLayout layout = TextureLayout::Undefined;
    TextureAspectBits aspect = TextureAspectBits::None;
};

struct Subpass {
    std::vector<AttachmentReference> inputReferences;
    std::vector<AttachmentReference> colorReferences;
    AttachmentReference depthStencilReference;
    AttachmentReference depthResolveReference;
    std::vector<AttachmentReference> resolveReferences;
    std::vector<std::uint32_t> preserveAttachments;
    AttachmentReference fragmentShadingRateReference;
    Math::IVec2 fragmentShadingRateTexelSize{0};
};

inline constexpr std::uint32_t kExternalSubpass = 0xffffffff;
struct SubpassDependency {
    std::uint32_t srcSubpass = kExternalSubpass;
    std::uint32_t dstSubpass = kExternalSubpass;
    PipelineStages srcStages = PipelineStages::None;
    PipelineStages dstStages = PipelineStages::None;
    BarrierAccess srcAccess = BarrierAccess::None;
    BarrierAccess dstAccess = BarrierAccess::None;
};

// Godot's RenderPassClearValue: a color, or a depth and stencil, laid out as VkClearValue. Godot's depth and stencil
// sit in an anonymous struct, which -Wpedantic refuses, so here they are named.
struct ClearDepthStencil {
    float depth;
    std::uint32_t stencil;
};
union RenderPassClearValue {
    ClearColor color;
    ClearDepthStencil depthStencil;

    RenderPassClearValue() : color(0.0f) {}
};

struct AttachmentClear {
    TextureAspectBits aspect = TextureAspectBits::None;
    std::uint32_t colorAttachment = kNoBinding;
    RenderPassClearValue value;
};

// ---- ray tracing -------------------------------------------------------------------------------------------------

struct AccelerationStructureGeometry {
    AccelerationStructureGeometryFlags flags = AccelerationStructureGeometryFlags::None;
    DriverBufferId vertexBuffer;
    std::uint32_t vertexOffset = 0;
    std::uint32_t vertexStride = 0;
    std::uint32_t vertexCount = 0;
    DataFormat vertexFormat = DataFormat::Undefined;
    DriverBufferId indexBuffer;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    IndexFormat indexFormat = IndexFormat::Uint16;
};

struct AccelerationStructureInstance {
    Math::Basis basis; // Godot's Transform3D: the basis and the origin
    Math::Vec3 origin{0.0f};
    std::uint32_t id = 0;
    std::uint8_t mask = 0;
    std::uint32_t hitSbtOffset = 0;
    AccelerationStructureInstanceFlags flags = AccelerationStructureInstanceFlags::None;
    DriverAccelerationStructureId blas;
};

struct PipelineShader {
    DriverShaderId shader;
    std::span<const PipelineSpecializationConstant> specializationConstants;
    ShaderStage shaderStage = ShaderStage::Vertex;
};

inline constexpr std::uint32_t kNoShaderIndex = UINT32_MAX;
struct HitGroup {
    std::uint32_t closestHitShaderIndex = kNoShaderIndex;
    std::uint32_t anyHitShaderIndex = kNoShaderIndex;
    std::uint32_t intersectionShaderIndex = kNoShaderIndex;
};

struct ShaderBindingTable {
    DriverBufferId buffer;
    std::uint32_t offset = 0;
    std::uint32_t stride = 0;
    std::uint32_t size = 0;
};

// ---- misc --------------------------------------------------------------------------------------------------------

enum class ObjectType : std::uint8_t {
    Texture,
    Sampler,
    Buffer,
    Shader,
    UniformSet,
    Pipeline,
    AccelerationStructure,
    RaytracingPipeline,
};

struct MultiviewCapabilities {
    bool isSupported = false;
    bool geometryShaderIsSupported = false;
    bool tessellationShaderIsSupported = false;
    std::uint32_t maxViewCount = 0;
    std::uint32_t maxInstanceCount = 0;
};

struct FragmentShadingRateCapabilities {
    Math::IVec2 minTexelSize{0};
    Math::IVec2 maxTexelSize{0};
    Math::IVec2 maxFragmentSize{0};
    bool pipelineSupported = false;
    bool primitiveSupported = false;
    bool attachmentSupported = false;
};

struct FragmentDensityMapCapabilities {
    Math::IVec2 minTexelSize{0};
    Math::IVec2 maxTexelSize{0};
    Math::IVec2 offsetGranularity{0};
    bool attachmentSupported = false;
    bool dynamicAttachmentSupported = false;
    bool nonSubsampledImagesSupported = false;
    bool invocationsSupported = false;
    bool offsetSupported = false;
};

enum class ApiTrait : std::uint8_t {
    HonorsPipelineBarriers,
    ShaderChangeInvalidation,
    TextureTransferAlignment,
    TextureDataRowPitchStep,
    SecondaryViewportScissor,
    BufferClearsWithCopyEngine,
    TextureClearsWithCopyEngine,
    UseGeneralInCopyQueues,
    BuffersRequireTransitions,
    TexturesRequireLayoutTransitions,
    TextureOutputsRequireClears,
    AccelerationStructureInstanceSize,
    ShaderGroupHandleSize,
    ShaderGroupBaseAlignment,
    ShaderGroupHandleAlignment,
};

enum class ShaderChangeInvalidation : std::uint8_t {
    AllBoundUniformSets,
    IncompatibleSetsPlusCascade,    // what Vulkan does
    AllOrNoneAccordingToLayoutHash, // what D3D12 does
};

enum class DeviceFamily : std::uint8_t { Unknown, OpenGl, Vulkan, DirectX, Metal };

struct DriverCapabilities {
    DeviceFamily deviceFamily = DeviceFamily::Unknown;
    std::uint32_t versionMajor = 1;
    std::uint32_t versionMinor = 0;
};

// Godot's DriverCallback: work a driver runs on a command buffer for the device.
class DeviceDriver;
using DriverCallback = void (*)(DeviceDriver *driver, DriverCommandBufferId commandBuffer, void *userdata);

class DeviceDriver {
  public:
    virtual ~DeviceDriver();

    // ---- generic ----
    virtual Core::Result<void> Initialize(std::uint32_t deviceIndex, std::uint32_t frameCount) = 0;

    // ---- buffers ----
    // A GPU buffer, freed with BufferFree. framesDrawn: for the checks of dynamic persistent buffers.
    virtual DriverBufferId BufferCreate(std::uint64_t size, DriverBufferUsage usage,
                                        MemoryAllocationType allocationType, std::uint64_t framesDrawn) = 0;
    // Only for a buffer with DriverBufferUsage::Texel.
    virtual bool BufferSetTexelFormat(DriverBufferId buffer, DataFormat format) = 0;
    virtual void BufferFree(DriverBufferId buffer) = 0;
    virtual std::uint64_t BufferGetAllocationSize(DriverBufferId buffer) = 0;
    virtual std::uint8_t *BufferMap(DriverBufferId buffer) = 0;
    virtual void BufferUnmap(DriverBufferId buffer) = 0;
    virtual std::uint8_t *BufferPersistentMapAdvance(DriverBufferId buffer, std::uint64_t framesDrawn) = 0;
    virtual std::uint64_t BufferGetDynamicOffsets(std::span<const DriverBufferId> buffers) = 0;
    virtual void BufferFlush(DriverBufferId) {}
    // Only for a buffer with DriverBufferUsage::DeviceAddress.
    virtual std::uint64_t BufferGetDeviceAddress(DriverBufferId buffer) = 0;

    // ---- textures ----
    virtual DriverTextureId TextureCreate(const TextureFormat &format, const TextureView &view) = 0;
    virtual TextureSamples TextureGetNearestSupportedSamples(const TextureFormat &format) = 0;
    virtual DriverTextureId TextureCreateFromExtension(std::uint64_t nativeTexture, TextureType type, DataFormat format,
                                                       std::uint32_t arrayLayers, bool depthStencil,
                                                       std::uint32_t mipmaps) = 0;
    // The shared textures take only an original texture, never a view (the device makes sure of it).
    virtual DriverTextureId TextureCreateShared(DriverTextureId originalTexture, const TextureView &view) = 0;
    virtual DriverTextureId TextureCreateSharedFromSlice(DriverTextureId originalTexture, const TextureView &view,
                                                         TextureSliceType sliceType, std::uint32_t layer,
                                                         std::uint32_t layers, std::uint32_t mipmap,
                                                         std::uint32_t mipmaps) = 0;
    virtual void TextureFree(DriverTextureId texture) = 0;
    virtual std::uint64_t TextureGetAllocationSize(DriverTextureId texture) = 0;
    // The layout of buffer to texture copies; copying several subresources to or from one buffer, the caller aligns
    // each region's start (ApiTrait::TextureTransferAlignment).
    virtual void TextureGetCopyableLayout(DriverTextureId texture, const TextureSubresource &subresource,
                                          TextureCopyableLayout *layout) = 0;
    // The data of a layer of a CPU texture made with TextureUsage::CpuRead.
    virtual std::vector<std::uint8_t> TextureGetData(DriverTextureId texture, std::uint32_t layer) = 0;
    virtual TextureUsage TextureGetUsagesSupportedByFormat(DataFormat format, bool cpuReadable) = 0;
    virtual bool TextureCanMakeSharedWithFormat(DriverTextureId texture, DataFormat format,
                                                bool &rawReinterpretation) = 0;

    // ---- samplers ----
    virtual DriverSamplerId SamplerCreate(const SamplerState &state) = 0;
    virtual void SamplerFree(DriverSamplerId sampler) = 0;
    virtual bool SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter filter) = 0;

    // ---- vertex arrays ----
    virtual DriverVertexFormatId VertexFormatCreate(std::span<const VertexAttribute> vertexAttribs,
                                                    const VertexAttributeBindingsMap &vertexBindings) = 0;
    virtual void VertexFormatFree(DriverVertexFormatId vertexFormat) = 0;

    // ---- barriers ----
    virtual void
    CommandPipelineBarrier(DriverCommandBufferId commandBuffer, PipelineStages srcStages, PipelineStages dstStages,
                           std::span<const MemoryAccessBarrier> memoryBarriers,
                           std::span<const BufferBarrier> bufferBarriers,
                           std::span<const TextureBarrier> textureBarriers,
                           std::span<const AccelerationStructureBarrier> accelerationStructureBarriers) = 0;

    // ---- fences ----
    virtual DriverFenceId FenceCreate() = 0;
    virtual Core::Result<void> FenceWait(DriverFenceId fence) = 0;
    virtual void FenceFree(DriverFenceId fence) = 0;

    // ---- semaphores ----
    virtual DriverSemaphoreId SemaphoreCreate() = 0;
    virtual void SemaphoreFree(DriverSemaphoreId semaphore) = 0;

    // ---- command buffers ----
    // A family with every bit asked for (none otherwise); with a surface, one that presents to it. No bits and a
    // surface: the dedicated presentation family first.
    virtual DriverCommandQueueFamilyId CommandQueueFamilyGet(CommandQueueFamilyBits commandQueueFamilyBits,
                                                             SurfaceId surface = {}) = 0;
    virtual DriverCommandQueueId CommandQueueCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                                    bool identifyAsMainQueue = false) = 0;
    virtual Core::Result<void> CommandQueueExecuteAndPresent(DriverCommandQueueId commandQueue,
                                                             std::span<const DriverSemaphoreId> waitSemaphores,
                                                             std::span<const DriverCommandBufferId> commandBuffers,
                                                             std::span<const DriverSemaphoreId> commandSemaphores,
                                                             DriverFenceId commandFence,
                                                             std::span<const DriverSwapChainId> swapChains) = 0;
    virtual void CommandQueueFree(DriverCommandQueueId commandQueue) = 0;

    virtual DriverCommandPoolId CommandPoolCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                                  CommandBufferType commandBufferType) = 0;
    virtual bool CommandPoolReset(DriverCommandPoolId commandPool) = 0;
    virtual void CommandPoolFree(DriverCommandPoolId commandPool) = 0;

    virtual DriverCommandBufferId CommandBufferCreate(DriverCommandPoolId commandPool) = 0;
    virtual bool CommandBufferBegin(DriverCommandBufferId commandBuffer) = 0;
    virtual bool CommandBufferBeginSecondary(DriverCommandBufferId commandBuffer, DriverRenderPassId renderPass,
                                             std::uint32_t subpass, DriverFramebufferId framebuffer) = 0;
    virtual void CommandBufferEnd(DriverCommandBufferId commandBuffer) = 0;
    virtual void CommandBufferExecuteSecondary(DriverCommandBufferId commandBuffer,
                                               std::span<const DriverCommandBufferId> secondaryCommandBuffers) = 0;

    // ---- swap chains ----
    // Not usable until resized once.
    virtual DriverSwapChainId SwapChainCreate(SurfaceId surface) = 0;
    // The swap chain must not be in use: wait for the rendering that uses it first. Fails with kSwapChainSkipped
    // (Godot's ERR_SKIP) while the surface has no area, as a minimized window.
    static constexpr std::string_view kSwapChainSkipped = "swap chain skipped: the surface has no area";
    virtual Core::Result<void> SwapChainResize(DriverCommandQueueId commandQueue, DriverSwapChainId swapChain,
                                               std::uint32_t desiredFramebufferCount) = 0;
    // The framebuffer to draw into; once per frame.
    virtual DriverFramebufferId SwapChainAcquireFramebuffer(DriverCommandQueueId commandQueue,
                                                            DriverSwapChainId swapChain, bool &resizeRequired) = 0;
    virtual DriverRenderPassId SwapChainGetRenderPass(DriverSwapChainId swapChain) = 0;
    // The pre-transform rotation in degrees: 0 on PC; 0, 90, 180 or 270 on Android.
    virtual int SwapChainGetPreRotationDegrees(DriverSwapChainId) { return 0; }
    virtual DataFormat SwapChainGetFormat(DriverSwapChainId swapChain) = 0;
    virtual ColorSpace SwapChainGetColorSpace(DriverSwapChainId swapChain) = 0;
    virtual bool SwapChainGetHdrOutputSupported(DriverSwapChainId swapChain) = 0;
    // The frame pacing hint (Android's Swappy); other platforms ignore it.
    virtual void SwapChainSetMaxFps(DriverSwapChainId, int) {}
    // Wait for the rendering that uses it first.
    virtual void SwapChainFree(DriverSwapChainId swapChain) = 0;

    // ---- framebuffers ----
    virtual DriverFramebufferId FramebufferCreate(DriverRenderPassId renderPass,
                                                  std::span<const DriverTextureId> attachments, std::uint32_t width,
                                                  std::uint32_t height) = 0;
    virtual void FramebufferFree(DriverFramebufferId framebuffer) = 0;

    // ---- shaders ----
    // The pipeline state object of the shader and its inputs; immutable samplers stay in the pipeline layout as long
    // as they are valid, so uniform sets leave them out.
    virtual DriverShaderId ShaderCreateFromContainer(const ShaderContainer &shaderContainer,
                                                     std::span<const ImmutableSampler> immutableSamplers) = 0;
    // Only with ShaderChangeInvalidation::AllOrNoneAccordingToLayoutHash.
    virtual std::uint32_t ShaderGetLayoutHash(DriverShaderId) { return 0; }
    virtual void ShaderFree(DriverShaderId shader) = 0;
    virtual void ShaderDestroyModules(DriverShaderId shader) = 0;

    // ---- uniform sets ----
    virtual DriverUniformSetId UniformSetCreate(std::span<const BoundUniform> uniforms, DriverShaderId shader,
                                                std::uint32_t setIndex, int linearPoolIndex) = 0;
    virtual void LinearUniformSetPoolsReset(int) {}
    virtual void UniformSetFree(DriverUniformSetId uniformSet) = 0;
    virtual bool UniformSetsHaveLinearPools() const { return false; }
    virtual std::uint32_t UniformSetsGetDynamicOffsets(std::span<const DriverUniformSetId> uniformSets,
                                                       DriverShaderId shader, std::uint32_t firstSetIndex,
                                                       std::uint32_t setCount) const = 0;
    virtual void CommandUniformSetPrepareForUse(DriverCommandBufferId commandBuffer, DriverUniformSetId uniformSet,
                                                DriverShaderId shader, std::uint32_t setIndex) = 0;

    // ---- transfers ----
    virtual void CommandClearBuffer(DriverCommandBufferId commandBuffer, DriverBufferId buffer, std::uint64_t offset,
                                    std::uint64_t size) = 0;
    virtual void CommandCopyBuffer(DriverCommandBufferId commandBuffer, DriverBufferId srcBuffer,
                                   DriverBufferId dstBuffer, std::span<const BufferCopyRegion> regions) = 0;
    virtual void CommandCopyTexture(DriverCommandBufferId commandBuffer, DriverTextureId srcTexture,
                                    TextureLayout srcTextureLayout, DriverTextureId dstTexture,
                                    TextureLayout dstTextureLayout, std::span<const TextureCopyRegion> regions) = 0;
    virtual void CommandResolveTexture(DriverCommandBufferId commandBuffer, DriverTextureId srcTexture,
                                       TextureLayout srcTextureLayout, std::uint32_t srcLayer, std::uint32_t srcMipmap,
                                       DriverTextureId dstTexture, TextureLayout dstTextureLayout,
                                       std::uint32_t dstLayer, std::uint32_t dstMipmap) = 0;
    virtual void CommandClearColorTexture(DriverCommandBufferId commandBuffer, DriverTextureId texture,
                                          TextureLayout textureLayout, const ClearColor &color,
                                          const TextureSubresourceRange &subresources) = 0;
    virtual void CommandClearDepthStencilTexture(DriverCommandBufferId commandBuffer, DriverTextureId texture,
                                                 TextureLayout textureLayout, float depth, std::uint8_t stencil,
                                                 const TextureSubresourceRange &subresources) = 0;
    virtual void CommandCopyBufferToTexture(DriverCommandBufferId commandBuffer, DriverBufferId srcBuffer,
                                            DriverTextureId dstTexture, TextureLayout dstTextureLayout,
                                            std::span<const BufferTextureCopyRegion> regions) = 0;
    virtual void CommandCopyTextureToBuffer(DriverCommandBufferId commandBuffer, DriverTextureId srcTexture,
                                            TextureLayout srcTextureLayout, DriverBufferId dstBuffer,
                                            std::span<const BufferTextureCopyRegion> regions) = 0;

    // ---- pipelines ----
    virtual void PipelineFree(DriverPipelineId pipeline) = 0;
    virtual void CommandBindPushConstants(DriverCommandBufferId commandBuffer, DriverShaderId shader,
                                          std::uint32_t firstIndex, std::span<const std::uint32_t> data) = 0;
    virtual bool PipelineCacheCreate(const std::vector<std::uint8_t> &data) = 0;
    virtual void PipelineCacheFree() = 0;
    virtual std::size_t PipelineCacheQuerySize() = 0;
    virtual std::vector<std::uint8_t> PipelineCacheSerialize() = 0;

    // ---- rendering ----
    virtual DriverRenderPassId RenderPassCreate(std::span<const Attachment> attachments,
                                                std::span<const Subpass> subpasses,
                                                std::span<const SubpassDependency> subpassDependencies,
                                                std::uint32_t viewCount,
                                                AttachmentReference fragmentDensityMapAttachment) = 0;
    virtual void RenderPassFree(DriverRenderPassId renderPass) = 0;

    virtual void CommandBeginRenderPass(DriverCommandBufferId commandBuffer, DriverRenderPassId renderPass,
                                        DriverFramebufferId framebuffer, CommandBufferType commandBufferType,
                                        const Math::Rect2i &rect,
                                        std::span<const RenderPassClearValue> clearValues) = 0;
    virtual void CommandEndRenderPass(DriverCommandBufferId commandBuffer) = 0;
    virtual void CommandNextRenderSubpass(DriverCommandBufferId commandBuffer, CommandBufferType commandBufferType) = 0;
    virtual void CommandRenderSetViewport(DriverCommandBufferId commandBuffer,
                                          std::span<const Math::Rect2i> viewports) = 0;
    virtual void CommandRenderSetScissor(DriverCommandBufferId commandBuffer,
                                         std::span<const Math::Rect2i> scissors) = 0;
    virtual void CommandRenderClearAttachments(DriverCommandBufferId commandBuffer,
                                               std::span<const AttachmentClear> attachmentClears,
                                               std::span<const Math::Rect2i> rects) = 0;

    virtual void CommandBindRenderPipeline(DriverCommandBufferId commandBuffer, DriverPipelineId pipeline) = 0;
    virtual void CommandBindRenderUniformSets(DriverCommandBufferId commandBuffer,
                                              std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                              std::uint32_t firstSetIndex, std::uint32_t setCount,
                                              std::uint32_t dynamicOffsets) = 0;

    virtual void CommandRenderDraw(DriverCommandBufferId commandBuffer, std::uint32_t vertexCount,
                                   std::uint32_t instanceCount, std::uint32_t baseVertex,
                                   std::uint32_t firstInstance) = 0;
    virtual void CommandRenderDrawIndexed(DriverCommandBufferId commandBuffer, std::uint32_t indexCount,
                                          std::uint32_t instanceCount, std::uint32_t firstIndex,
                                          std::int32_t vertexOffset, std::uint32_t firstInstance) = 0;
    virtual void CommandRenderDrawIndexedIndirect(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                                  std::uint64_t offset, std::uint32_t drawCount,
                                                  std::uint32_t stride) = 0;
    virtual void CommandRenderDrawIndexedIndirectCount(DriverCommandBufferId commandBuffer,
                                                       DriverBufferId indirectBuffer, std::uint64_t offset,
                                                       DriverBufferId countBuffer, std::uint64_t countBufferOffset,
                                                       std::uint32_t maxDrawCount, std::uint32_t stride) = 0;
    virtual void CommandRenderDrawIndirect(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                           std::uint64_t offset, std::uint32_t drawCount, std::uint32_t stride) = 0;
    virtual void CommandRenderDrawIndirectCount(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                                std::uint64_t offset, DriverBufferId countBuffer,
                                                std::uint64_t countBufferOffset, std::uint32_t maxDrawCount,
                                                std::uint32_t stride) = 0;

    virtual void CommandRenderBindVertexBuffers(DriverCommandBufferId commandBuffer, std::uint32_t bindingCount,
                                                const DriverBufferId *buffers, const std::uint64_t *offsets,
                                                std::uint64_t dynamicOffsets) = 0;
    virtual void CommandRenderBindIndexBuffer(DriverCommandBufferId commandBuffer, DriverBufferId buffer,
                                              IndexFormat format, std::uint64_t offset) = 0;

    virtual void CommandRenderSetBlendConstants(DriverCommandBufferId commandBuffer, const ClearColor &constants) = 0;
    virtual void CommandRenderSetLineWidth(DriverCommandBufferId commandBuffer, float width) = 0;

    virtual DriverPipelineId
    RenderPipelineCreate(DriverShaderId shader, DriverVertexFormatId vertexFormat, PrimitiveTopology renderPrimitive,
                         PipelineRasterizationState rasterizationState, PipelineMultisampleState multisampleState,
                         PipelineDepthStencilState depthStencilState, PipelineColorBlendState blendState,
                         std::span<const std::int32_t> colorAttachments, PipelineDynamicState dynamicState,
                         DriverRenderPassId renderPass, std::uint32_t renderSubpass,
                         std::span<const PipelineSpecializationConstant> specializationConstants) = 0;

    // ---- compute ----
    virtual void CommandBeginComputePass(DriverCommandBufferId commandBuffer);
    virtual void CommandEndComputePass(DriverCommandBufferId commandBuffer);
    virtual void CommandBindComputePipeline(DriverCommandBufferId commandBuffer, DriverPipelineId pipeline) = 0;
    virtual void CommandBindComputeUniformSets(DriverCommandBufferId commandBuffer,
                                               std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                               std::uint32_t firstSetIndex, std::uint32_t setCount,
                                               std::uint32_t dynamicOffsets) = 0;
    virtual void CommandComputeDispatch(DriverCommandBufferId commandBuffer, std::uint32_t xGroups,
                                        std::uint32_t yGroups, std::uint32_t zGroups) = 0;
    virtual void CommandComputeDispatchIndirect(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                                std::uint64_t offset) = 0;
    virtual DriverPipelineId
    ComputePipelineCreate(DriverShaderId shader,
                          std::span<const PipelineSpecializationConstant> specializationConstants) = 0;

    // ---- ray tracing ----
    virtual DriverAccelerationStructureId BlasCreate(std::span<const AccelerationStructureGeometry> geometries,
                                                     AccelerationStructureFlags flags) = 0;
    virtual DriverAccelerationStructureId TlasCreate(std::uint32_t maxInstanceCount,
                                                     AccelerationStructureFlags flags) = 0;
    virtual void AccelerationStructureInstanceWrite(std::uint8_t *driverInstance,
                                                    const AccelerationStructureInstance &instance) = 0;
    virtual void AccelerationStructureFree(DriverAccelerationStructureId accelerationStructure) = 0;
    virtual std::uint32_t
    AccelerationStructureGetScratchSizeBytes(DriverAccelerationStructureId accelerationStructure) = 0;
    virtual DriverRaytracingPipelineId RaytracingPipelineCreate(std::span<const PipelineShader> shaders,
                                                                std::span<const std::uint32_t> raygenShaderIndices,
                                                                std::span<const std::uint32_t> missShaderIndices,
                                                                std::span<const HitGroup> hitGroups,
                                                                std::uint32_t maxTraceRecursionDepth,
                                                                DriverShaderId layoutDefiningShader) = 0;
    virtual void RaytracingPipelineFree(DriverRaytracingPipelineId pipeline) = 0;
    virtual bool RaytracingPipelineGetShaderGroupHandles(DriverRaytracingPipelineId pipeline,
                                                         std::uint32_t groupIndexOffset,
                                                         std::span<const std::uint32_t> groupIndices,
                                                         std::uint8_t *data, std::uint32_t dataStrideBytes) = 0;
    virtual void CommandBuildBlas(DriverCommandBufferId commandBuffer,
                                  DriverAccelerationStructureId accelerationStructure,
                                  DriverBufferId scratchBuffer) = 0;
    virtual void CommandBuildTlas(DriverCommandBufferId commandBuffer,
                                  DriverAccelerationStructureId accelerationStructure, DriverBufferId scratchBuffer,
                                  DriverBufferId instanceBuffer, std::uint32_t instanceOffset,
                                  std::uint32_t instanceCount) = 0;
    virtual void CommandBindRaytracingPipeline(DriverCommandBufferId commandBuffer,
                                               DriverRaytracingPipelineId pipeline) = 0;
    virtual void CommandBindRaytracingUniformSet(DriverCommandBufferId commandBuffer, DriverUniformSetId uniformSet,
                                                 DriverShaderId shader, std::uint32_t setIndex) = 0;
    virtual void CommandTraceRays(DriverCommandBufferId commandBuffer, const ShaderBindingTable &raygenSbt,
                                  const ShaderBindingTable &missSbt, const ShaderBindingTable &hitSbt,
                                  std::uint32_t width, std::uint32_t height, std::uint32_t depth) = 0;

    // ---- queries ----
    virtual DriverQueryPoolId TimestampQueryPoolCreate(std::uint32_t queryCount) = 0;
    virtual void TimestampQueryPoolFree(DriverQueryPoolId poolId) = 0;
    virtual void TimestampQueryPoolGetResults(DriverQueryPoolId poolId, std::uint32_t queryCount,
                                              std::uint64_t *results) = 0;
    virtual std::uint64_t TimestampQueryResultToTime(std::uint64_t result) = 0;
    virtual void CommandTimestampQueryPoolReset(DriverCommandBufferId commandBuffer, DriverQueryPoolId poolId,
                                                std::uint32_t queryCount) = 0;
    virtual void CommandTimestampWrite(DriverCommandBufferId commandBuffer, DriverQueryPoolId poolId,
                                       std::uint32_t index) = 0;

    // ---- labels ----
    virtual void CommandBeginLabel(DriverCommandBufferId commandBuffer, const char *labelName,
                                   const ClearColor &color) = 0;
    virtual void CommandEndLabel(DriverCommandBufferId commandBuffer) = 0;
    // A coherent batch of commands begins or ends (a driver may flush its encoder state); nothing by default.
    virtual void CommandGroupBegin(DriverCommandBufferId) {}
    virtual void CommandGroupEnd(DriverCommandBufferId) {}

    // ---- debug ----
    virtual void CommandInsertBreadcrumb(DriverCommandBufferId commandBuffer, std::uint32_t data) = 0;

    // ---- submission ----
    virtual void BeginSegment(std::uint32_t frameIndex, std::uint32_t framesDrawn) = 0;
    virtual void EndSegment() = 0;

    // ---- misc ----
    virtual void SetObjectName(ObjectType type, std::uint64_t driverId, std::string_view name) = 0;
    virtual std::uint64_t GetResourceNativeHandle(DriverResource type, std::uint64_t driverId) = 0;
    virtual std::uint64_t GetTotalMemoryUsed() = 0;
    virtual std::uint64_t GetLazilyMemoryUsed() = 0;
    virtual std::uint64_t LimitGet(Limit limit) = 0;
    virtual std::uint64_t ApiTraitGet(ApiTrait trait);
    virtual bool HasFeature(Feature feature) = 0;
    virtual const MultiviewCapabilities &GetMultiviewCapabilities() = 0;
    virtual const FragmentShadingRateCapabilities &GetFragmentShadingRateCapabilities() = 0;
    virtual const FragmentDensityMapCapabilities &GetFragmentDensityMapCapabilities() = 0;
    virtual std::string GetApiName() const = 0;
    virtual std::string GetApiVersion() const = 0;
    virtual std::string GetPipelineCacheUuid() const = 0;
    virtual const DriverCapabilities &GetCapabilities() const = 0;
    virtual const ShaderContainerFormat &GetShaderContainerFormat() const = 0;
    virtual bool IsCompositeAlphaSupported(DriverCommandQueueId) const { return false; }
    virtual DriverWorkarounds GetDriverWorkarounds() const { return DriverWorkarounds(); }
};

} // namespace Runic::Renderer::Detail
