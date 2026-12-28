/**************************************************************************/
/*  rendering_device_driver_vulkan.cpp                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_device_driver_vulkan.cpp; rewritten in Runic types.

#include "Drivers/Vulkan/VulkanDriver.hpp"

#include "Assert.hpp"
#include "Log.hpp"
#include "Shaders/ShaderCommon.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <iterator>
#include <limits>
#include <string>

namespace Runic::Renderer::Detail {

namespace {

constexpr float kQueuePriority = 1.0f;
constexpr std::uint64_t kWaitForever = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint32_t kNoImage = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t kWindowDefinedExtent = std::numeric_limits<std::uint32_t>::max();
constexpr const char *kShaderEntryPoint = "main";
constexpr std::uint32_t kSingleBinding = 1;

// Godot's PipelineCacheHeader: what the cache data was made on. Data saved by another GPU, driver
// or ABI, or whose size or hash does not match, is ignored (the driver would refuse or misread it).
struct PipelineCacheHeader {
    std::uint32_t magic;
    std::uint32_t dataSize;
    std::uint64_t dataHash;
    std::uint32_t vendorId;
    std::uint32_t deviceId;
    std::uint32_t driverVersion;
    std::uint8_t uuid[VK_UUID_SIZE];
    std::uint8_t driverAbi;
};
// Godot's magic number: 868 plus the Vulkan cache header version.
constexpr std::uint32_t kPipelineCacheMagicBase = 868;
constexpr std::uint32_t kPipelineCacheMagic = kPipelineCacheMagicBase + VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
constexpr std::uint8_t kDriverAbi = sizeof(void *); // 32- and 64-bit builds keep separate caches
constexpr std::uint64_t kNoCacheDataUsed = 0;
constexpr std::string_view kPipelineCacheName = "engine:pipeline_cache";
// Vulkan calls take arrays; these pass exactly one structure (a queue, a set, a pipeline, a fence...).
constexpr std::uint32_t kOneItem = 1;
constexpr std::uint32_t kFirstQueue = 0;
constexpr std::uint32_t kFirstSubpass = 0;
constexpr std::uint32_t kFirstMip = 0;
constexpr std::uint32_t kFirstLayer = 0;
constexpr std::uint32_t kOneDepthSlice = 1;
constexpr VkDeviceSize kFromStart = 0;
constexpr std::uint32_t kPushConstantsStart = 0;
constexpr std::uint32_t kNoDescriptorCopies = 0;
constexpr VkFlags kNoFlags = 0;
constexpr std::uint32_t kNoDynamicOffsets = 0;
constexpr std::uint32_t kFirstVertex = 0;
constexpr std::uint32_t kFirstInstance = 0;
constexpr VkAccessFlags kNoAccess = 0;
constexpr std::uint32_t kVertexBinding = 0;
constexpr std::uint32_t kFirstViewport = 0;
constexpr std::uint32_t kOneViewport = 1;
constexpr std::uint32_t kOneLayer = 1;
constexpr std::uint32_t kOneMip = 1;
constexpr float kMinDepth = 0.0f;
constexpr float kMaxDepth = 1.0f;
constexpr float kLineWidth = 1.0f;

// ---- the objects behind the driver IDs ----

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VmaAllocationInfo info{};
    MemoryKind memory = MemoryKind::GpuOnly;
    std::uint64_t size = 0;
};

struct Texture {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE; // none for a swapchain's image and for a shared view
    VkFormat format = VK_FORMAT_UNDEFINED;
    Extent size;
    bool depth = false;
};

struct Sampler {
    VkSampler handle = VK_NULL_HANDLE;
};

struct Shader {
    std::vector<VkShaderModule> modules;
    std::vector<VkShaderStageFlagBits> stages;
    std::vector<VkDescriptorSetLayout> setLayouts;
    std::vector<std::vector<UniformBinding>> sets;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderStageFlags pushConstantStages = 0;
};

struct UniformSet {
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
};

struct Pipeline {
    VkPipeline handle = VK_NULL_HANDLE;
};

struct Framebuffer {
    VkFramebuffer handle = VK_NULL_HANDLE;
    Extent size;
};

template <class T> T *As(std::uint64_t id) { return reinterpret_cast<T *>(id); }
template <class T> std::uint64_t IdOf(T *object) { return reinterpret_cast<std::uint64_t>(object); }
template <class T> std::uint64_t HandleId(T handle) { return reinterpret_cast<std::uint64_t>(handle); }

// Godot's RD_TO_VK_FORMAT (rendering_device_driver_vulkan.cpp): DataFormat in order.
constexpr std::array<VkFormat, kDataFormatCount> kRdToVkFormat = {
    VK_FORMAT_R4G4_UNORM_PACK8,
    VK_FORMAT_R4G4B4A4_UNORM_PACK16,
    VK_FORMAT_B4G4R4A4_UNORM_PACK16,
    VK_FORMAT_R5G6B5_UNORM_PACK16,
    VK_FORMAT_B5G6R5_UNORM_PACK16,
    VK_FORMAT_R5G5B5A1_UNORM_PACK16,
    VK_FORMAT_B5G5R5A1_UNORM_PACK16,
    VK_FORMAT_A1R5G5B5_UNORM_PACK16,
    VK_FORMAT_R8_UNORM,
    VK_FORMAT_R8_SNORM,
    VK_FORMAT_R8_USCALED,
    VK_FORMAT_R8_SSCALED,
    VK_FORMAT_R8_UINT,
    VK_FORMAT_R8_SINT,
    VK_FORMAT_R8_SRGB,
    VK_FORMAT_R8G8_UNORM,
    VK_FORMAT_R8G8_SNORM,
    VK_FORMAT_R8G8_USCALED,
    VK_FORMAT_R8G8_SSCALED,
    VK_FORMAT_R8G8_UINT,
    VK_FORMAT_R8G8_SINT,
    VK_FORMAT_R8G8_SRGB,
    VK_FORMAT_R8G8B8_UNORM,
    VK_FORMAT_R8G8B8_SNORM,
    VK_FORMAT_R8G8B8_USCALED,
    VK_FORMAT_R8G8B8_SSCALED,
    VK_FORMAT_R8G8B8_UINT,
    VK_FORMAT_R8G8B8_SINT,
    VK_FORMAT_R8G8B8_SRGB,
    VK_FORMAT_B8G8R8_UNORM,
    VK_FORMAT_B8G8R8_SNORM,
    VK_FORMAT_B8G8R8_USCALED,
    VK_FORMAT_B8G8R8_SSCALED,
    VK_FORMAT_B8G8R8_UINT,
    VK_FORMAT_B8G8R8_SINT,
    VK_FORMAT_B8G8R8_SRGB,
    VK_FORMAT_R8G8B8A8_UNORM,
    VK_FORMAT_R8G8B8A8_SNORM,
    VK_FORMAT_R8G8B8A8_USCALED,
    VK_FORMAT_R8G8B8A8_SSCALED,
    VK_FORMAT_R8G8B8A8_UINT,
    VK_FORMAT_R8G8B8A8_SINT,
    VK_FORMAT_R8G8B8A8_SRGB,
    VK_FORMAT_B8G8R8A8_UNORM,
    VK_FORMAT_B8G8R8A8_SNORM,
    VK_FORMAT_B8G8R8A8_USCALED,
    VK_FORMAT_B8G8R8A8_SSCALED,
    VK_FORMAT_B8G8R8A8_UINT,
    VK_FORMAT_B8G8R8A8_SINT,
    VK_FORMAT_B8G8R8A8_SRGB,
    VK_FORMAT_A8B8G8R8_UNORM_PACK32,
    VK_FORMAT_A8B8G8R8_SNORM_PACK32,
    VK_FORMAT_A8B8G8R8_USCALED_PACK32,
    VK_FORMAT_A8B8G8R8_SSCALED_PACK32,
    VK_FORMAT_A8B8G8R8_UINT_PACK32,
    VK_FORMAT_A8B8G8R8_SINT_PACK32,
    VK_FORMAT_A8B8G8R8_SRGB_PACK32,
    VK_FORMAT_A2R10G10B10_UNORM_PACK32,
    VK_FORMAT_A2R10G10B10_SNORM_PACK32,
    VK_FORMAT_A2R10G10B10_USCALED_PACK32,
    VK_FORMAT_A2R10G10B10_SSCALED_PACK32,
    VK_FORMAT_A2R10G10B10_UINT_PACK32,
    VK_FORMAT_A2R10G10B10_SINT_PACK32,
    VK_FORMAT_A2B10G10R10_UNORM_PACK32,
    VK_FORMAT_A2B10G10R10_SNORM_PACK32,
    VK_FORMAT_A2B10G10R10_USCALED_PACK32,
    VK_FORMAT_A2B10G10R10_SSCALED_PACK32,
    VK_FORMAT_A2B10G10R10_UINT_PACK32,
    VK_FORMAT_A2B10G10R10_SINT_PACK32,
    VK_FORMAT_R16_UNORM,
    VK_FORMAT_R16_SNORM,
    VK_FORMAT_R16_USCALED,
    VK_FORMAT_R16_SSCALED,
    VK_FORMAT_R16_UINT,
    VK_FORMAT_R16_SINT,
    VK_FORMAT_R16_SFLOAT,
    VK_FORMAT_R16G16_UNORM,
    VK_FORMAT_R16G16_SNORM,
    VK_FORMAT_R16G16_USCALED,
    VK_FORMAT_R16G16_SSCALED,
    VK_FORMAT_R16G16_UINT,
    VK_FORMAT_R16G16_SINT,
    VK_FORMAT_R16G16_SFLOAT,
    VK_FORMAT_R16G16B16_UNORM,
    VK_FORMAT_R16G16B16_SNORM,
    VK_FORMAT_R16G16B16_USCALED,
    VK_FORMAT_R16G16B16_SSCALED,
    VK_FORMAT_R16G16B16_UINT,
    VK_FORMAT_R16G16B16_SINT,
    VK_FORMAT_R16G16B16_SFLOAT,
    VK_FORMAT_R16G16B16A16_UNORM,
    VK_FORMAT_R16G16B16A16_SNORM,
    VK_FORMAT_R16G16B16A16_USCALED,
    VK_FORMAT_R16G16B16A16_SSCALED,
    VK_FORMAT_R16G16B16A16_UINT,
    VK_FORMAT_R16G16B16A16_SINT,
    VK_FORMAT_R16G16B16A16_SFLOAT,
    VK_FORMAT_R32_UINT,
    VK_FORMAT_R32_SINT,
    VK_FORMAT_R32_SFLOAT,
    VK_FORMAT_R32G32_UINT,
    VK_FORMAT_R32G32_SINT,
    VK_FORMAT_R32G32_SFLOAT,
    VK_FORMAT_R32G32B32_UINT,
    VK_FORMAT_R32G32B32_SINT,
    VK_FORMAT_R32G32B32_SFLOAT,
    VK_FORMAT_R32G32B32A32_UINT,
    VK_FORMAT_R32G32B32A32_SINT,
    VK_FORMAT_R32G32B32A32_SFLOAT,
    VK_FORMAT_R64_UINT,
    VK_FORMAT_R64_SINT,
    VK_FORMAT_R64_SFLOAT,
    VK_FORMAT_R64G64_UINT,
    VK_FORMAT_R64G64_SINT,
    VK_FORMAT_R64G64_SFLOAT,
    VK_FORMAT_R64G64B64_UINT,
    VK_FORMAT_R64G64B64_SINT,
    VK_FORMAT_R64G64B64_SFLOAT,
    VK_FORMAT_R64G64B64A64_UINT,
    VK_FORMAT_R64G64B64A64_SINT,
    VK_FORMAT_R64G64B64A64_SFLOAT,
    VK_FORMAT_B10G11R11_UFLOAT_PACK32,
    VK_FORMAT_E5B9G9R9_UFLOAT_PACK32,
    VK_FORMAT_D16_UNORM,
    VK_FORMAT_X8_D24_UNORM_PACK32,
    VK_FORMAT_D32_SFLOAT,
    VK_FORMAT_S8_UINT,
    VK_FORMAT_D16_UNORM_S8_UINT,
    VK_FORMAT_D24_UNORM_S8_UINT,
    VK_FORMAT_D32_SFLOAT_S8_UINT,
    VK_FORMAT_BC1_RGB_UNORM_BLOCK,
    VK_FORMAT_BC1_RGB_SRGB_BLOCK,
    VK_FORMAT_BC1_RGBA_UNORM_BLOCK,
    VK_FORMAT_BC1_RGBA_SRGB_BLOCK,
    VK_FORMAT_BC2_UNORM_BLOCK,
    VK_FORMAT_BC2_SRGB_BLOCK,
    VK_FORMAT_BC3_UNORM_BLOCK,
    VK_FORMAT_BC3_SRGB_BLOCK,
    VK_FORMAT_BC4_UNORM_BLOCK,
    VK_FORMAT_BC4_SNORM_BLOCK,
    VK_FORMAT_BC5_UNORM_BLOCK,
    VK_FORMAT_BC5_SNORM_BLOCK,
    VK_FORMAT_BC6H_UFLOAT_BLOCK,
    VK_FORMAT_BC6H_SFLOAT_BLOCK,
    VK_FORMAT_BC7_UNORM_BLOCK,
    VK_FORMAT_BC7_SRGB_BLOCK,
    VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK,
    VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK,
    VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK,
    VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK,
    VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK,
    VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK,
    VK_FORMAT_EAC_R11_UNORM_BLOCK,
    VK_FORMAT_EAC_R11_SNORM_BLOCK,
    VK_FORMAT_EAC_R11G11_UNORM_BLOCK,
    VK_FORMAT_EAC_R11G11_SNORM_BLOCK,
    VK_FORMAT_ASTC_4x4_UNORM_BLOCK,
    VK_FORMAT_ASTC_4x4_SRGB_BLOCK,
    VK_FORMAT_ASTC_5x4_UNORM_BLOCK,
    VK_FORMAT_ASTC_5x4_SRGB_BLOCK,
    VK_FORMAT_ASTC_5x5_UNORM_BLOCK,
    VK_FORMAT_ASTC_5x5_SRGB_BLOCK,
    VK_FORMAT_ASTC_6x5_UNORM_BLOCK,
    VK_FORMAT_ASTC_6x5_SRGB_BLOCK,
    VK_FORMAT_ASTC_6x6_UNORM_BLOCK,
    VK_FORMAT_ASTC_6x6_SRGB_BLOCK,
    VK_FORMAT_ASTC_8x5_UNORM_BLOCK,
    VK_FORMAT_ASTC_8x5_SRGB_BLOCK,
    VK_FORMAT_ASTC_8x6_UNORM_BLOCK,
    VK_FORMAT_ASTC_8x6_SRGB_BLOCK,
    VK_FORMAT_ASTC_8x8_UNORM_BLOCK,
    VK_FORMAT_ASTC_8x8_SRGB_BLOCK,
    VK_FORMAT_ASTC_10x5_UNORM_BLOCK,
    VK_FORMAT_ASTC_10x5_SRGB_BLOCK,
    VK_FORMAT_ASTC_10x6_UNORM_BLOCK,
    VK_FORMAT_ASTC_10x6_SRGB_BLOCK,
    VK_FORMAT_ASTC_10x8_UNORM_BLOCK,
    VK_FORMAT_ASTC_10x8_SRGB_BLOCK,
    VK_FORMAT_ASTC_10x10_UNORM_BLOCK,
    VK_FORMAT_ASTC_10x10_SRGB_BLOCK,
    VK_FORMAT_ASTC_12x10_UNORM_BLOCK,
    VK_FORMAT_ASTC_12x10_SRGB_BLOCK,
    VK_FORMAT_ASTC_12x12_UNORM_BLOCK,
    VK_FORMAT_ASTC_12x12_SRGB_BLOCK,
    VK_FORMAT_G8B8G8R8_422_UNORM,
    VK_FORMAT_B8G8R8G8_422_UNORM,
    VK_FORMAT_G8_B8_R8_3PLANE_420_UNORM,
    VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
    VK_FORMAT_G8_B8_R8_3PLANE_422_UNORM,
    VK_FORMAT_G8_B8R8_2PLANE_422_UNORM,
    VK_FORMAT_G8_B8_R8_3PLANE_444_UNORM,
    VK_FORMAT_R10X6_UNORM_PACK16,
    VK_FORMAT_R10X6G10X6_UNORM_2PACK16,
    VK_FORMAT_R10X6G10X6B10X6A10X6_UNORM_4PACK16,
    VK_FORMAT_G10X6B10X6G10X6R10X6_422_UNORM_4PACK16,
    VK_FORMAT_B10X6G10X6R10X6G10X6_422_UNORM_4PACK16,
    VK_FORMAT_G10X6_B10X6_R10X6_3PLANE_420_UNORM_3PACK16,
    VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16,
    VK_FORMAT_G10X6_B10X6_R10X6_3PLANE_422_UNORM_3PACK16,
    VK_FORMAT_G10X6_B10X6R10X6_2PLANE_422_UNORM_3PACK16,
    VK_FORMAT_G10X6_B10X6_R10X6_3PLANE_444_UNORM_3PACK16,
    VK_FORMAT_R12X4_UNORM_PACK16,
    VK_FORMAT_R12X4G12X4_UNORM_2PACK16,
    VK_FORMAT_R12X4G12X4B12X4A12X4_UNORM_4PACK16,
    VK_FORMAT_G12X4B12X4G12X4R12X4_422_UNORM_4PACK16,
    VK_FORMAT_B12X4G12X4R12X4G12X4_422_UNORM_4PACK16,
    VK_FORMAT_G12X4_B12X4_R12X4_3PLANE_420_UNORM_3PACK16,
    VK_FORMAT_G12X4_B12X4R12X4_2PLANE_420_UNORM_3PACK16,
    VK_FORMAT_G12X4_B12X4_R12X4_3PLANE_422_UNORM_3PACK16,
    VK_FORMAT_G12X4_B12X4R12X4_2PLANE_422_UNORM_3PACK16,
    VK_FORMAT_G12X4_B12X4_R12X4_3PLANE_444_UNORM_3PACK16,
    VK_FORMAT_G16B16G16R16_422_UNORM,
    VK_FORMAT_B16G16R16G16_422_UNORM,
    VK_FORMAT_G16_B16_R16_3PLANE_420_UNORM,
    VK_FORMAT_G16_B16R16_2PLANE_420_UNORM,
    VK_FORMAT_G16_B16_R16_3PLANE_422_UNORM,
    VK_FORMAT_G16_B16R16_2PLANE_422_UNORM,
    VK_FORMAT_G16_B16_R16_3PLANE_444_UNORM,
    VK_FORMAT_ASTC_4x4_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_5x4_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_5x5_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_6x5_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_6x6_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_8x5_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_8x6_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_8x8_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_10x5_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_10x6_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_10x8_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_10x10_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_12x10_SFLOAT_BLOCK,
    VK_FORMAT_ASTC_12x12_SFLOAT_BLOCK,
};

VkFormat ToVk(DataFormat format) {
    const auto index = static_cast<std::size_t>(format);
    return index < kDataFormatCount ? kRdToVkFormat[index] : VK_FORMAT_UNDEFINED;
}

// The DataFormat of a Vulkan format (a surface's), Undefined when the table has none.
DataFormat FromVk(VkFormat format) {
    const auto found = std::find(kRdToVkFormat.begin(), kRdToVkFormat.end(), format);
    return found == kRdToVkFormat.end() ? DataFormat::Undefined
                                        : static_cast<DataFormat>(std::distance(kRdToVkFormat.begin(), found));
}

VkImageLayout ToVk(TextureLayout layout) {
    switch (layout) {
    case TextureLayout::Undefined: return VK_IMAGE_LAYOUT_UNDEFINED;
    case TextureLayout::General:
    case TextureLayout::StorageOptimal: return VK_IMAGE_LAYOUT_GENERAL;
    case TextureLayout::ColorAttachmentOptimal: return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    case TextureLayout::DepthStencilAttachmentOptimal: return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    case TextureLayout::DepthStencilReadOnlyOptimal: return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    case TextureLayout::ShaderReadOnlyOptimal: return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case TextureLayout::CopySrcOptimal:
    case TextureLayout::ResolveSrcOptimal: return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case TextureLayout::CopyDstOptimal:
    case TextureLayout::ResolveDstOptimal: return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    case TextureLayout::PresentSrc: return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    }
    return VK_IMAGE_LAYOUT_UNDEFINED;
}

VkPipelineStageFlags ToVk(PipelineStages stages) {
    struct Pair {
        PipelineStages runic;
        VkPipelineStageFlags vk;
    };
    static constexpr Pair kPairs[] = {
        {PipelineStages::TopOfPipe, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT},
        {PipelineStages::DrawIndirect, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT},
        {PipelineStages::VertexInput, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT},
        {PipelineStages::VertexShader, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT},
        {PipelineStages::FragmentShader, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT},
        {PipelineStages::EarlyFragmentTests, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT},
        {PipelineStages::LateFragmentTests, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT},
        {PipelineStages::ColorAttachmentOutput, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT},
        {PipelineStages::ComputeShader, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT},
        {PipelineStages::Copy, VK_PIPELINE_STAGE_TRANSFER_BIT},
        {PipelineStages::BottomOfPipe, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT},
        {PipelineStages::Resolve, VK_PIPELINE_STAGE_TRANSFER_BIT},
        {PipelineStages::AllGraphics, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT},
        {PipelineStages::AllCommands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT},
        {PipelineStages::ClearStorage, VK_PIPELINE_STAGE_TRANSFER_BIT},
    };
    VkPipelineStageFlags flags = 0;
    for (const Pair &pair : kPairs) {
        if (HasAll(stages, pair.runic)) {
            flags |= pair.vk;
        }
    }
    return flags;
}

VkAccessFlags ToVk(BarrierAccess access) {
    struct Pair {
        BarrierAccess runic;
        VkAccessFlags vk;
    };
    static constexpr Pair kPairs[] = {
        {BarrierAccess::IndirectCommandRead, VK_ACCESS_INDIRECT_COMMAND_READ_BIT},
        {BarrierAccess::IndexRead, VK_ACCESS_INDEX_READ_BIT},
        {BarrierAccess::VertexAttributeRead, VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT},
        {BarrierAccess::UniformRead, VK_ACCESS_UNIFORM_READ_BIT},
        {BarrierAccess::InputAttachmentRead, VK_ACCESS_INPUT_ATTACHMENT_READ_BIT},
        {BarrierAccess::ShaderRead, VK_ACCESS_SHADER_READ_BIT},
        {BarrierAccess::ShaderWrite, VK_ACCESS_SHADER_WRITE_BIT},
        {BarrierAccess::ColorAttachmentRead, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT},
        {BarrierAccess::ColorAttachmentWrite, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        {BarrierAccess::DepthStencilAttachmentRead, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT},
        {BarrierAccess::DepthStencilAttachmentWrite, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT},
        {BarrierAccess::CopyRead, VK_ACCESS_TRANSFER_READ_BIT},
        {BarrierAccess::CopyWrite, VK_ACCESS_TRANSFER_WRITE_BIT},
        {BarrierAccess::HostRead, VK_ACCESS_HOST_READ_BIT},
        {BarrierAccess::HostWrite, VK_ACCESS_HOST_WRITE_BIT},
        {BarrierAccess::MemoryRead, VK_ACCESS_MEMORY_READ_BIT},
        {BarrierAccess::MemoryWrite, VK_ACCESS_MEMORY_WRITE_BIT},
        {BarrierAccess::ResolveRead, VK_ACCESS_TRANSFER_READ_BIT},
        {BarrierAccess::ResolveWrite, VK_ACCESS_TRANSFER_WRITE_BIT},
    };
    VkAccessFlags flags = 0;
    for (const Pair &pair : kPairs) {
        if (HasAll(access, pair.runic)) {
            flags |= pair.vk;
        }
    }
    return flags;
}

// Godot's RD_STAGE_TO_VK_SHADER_STAGE_BITS: ShaderStage in order.
constexpr std::array<VkShaderStageFlagBits, kShaderStageCount> kRdStageToVkShaderStageBits = {
    VK_SHADER_STAGE_VERTEX_BIT,
    VK_SHADER_STAGE_FRAGMENT_BIT,
    VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
    VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
    VK_SHADER_STAGE_COMPUTE_BIT,
    VK_SHADER_STAGE_RAYGEN_BIT_KHR,
    VK_SHADER_STAGE_ANY_HIT_BIT_KHR,
    VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
    VK_SHADER_STAGE_MISS_BIT_KHR,
    VK_SHADER_STAGE_INTERSECTION_BIT_KHR,
};

VkShaderStageFlagBits ToVk(ShaderStage stage) { return kRdStageToVkShaderStageBits[static_cast<std::size_t>(stage)]; }

VkShaderStageFlags ToVk(ShaderStages stages) {
    VkShaderStageFlags flags = 0;
    for (std::size_t i = 0; i < kShaderStageCount; i++) {
        if (HasAll(stages, StageBit(static_cast<ShaderStage>(i)))) {
            flags |= kRdStageToVkShaderStageBits[i];
        }
    }
    return flags;
}

// The descriptor type of each UniformType, as Godot's uniform_set_create writes them.
VkDescriptorType ToVk(UniformType type) {
    switch (type) {
    case UniformType::Sampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
    case UniformType::SamplerWithTexture: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    case UniformType::Texture:
        return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    case UniformType::StorageImage:
        return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    case UniformType::TextureBuffer:
    case UniformType::SamplerWithTextureBuffer:
        return VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
    case UniformType::ImageBuffer:
        return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
    case UniformType::UniformBuffer:
        return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case UniformType::StorageBuffer:
        return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    case UniformType::InputAttachment:
        return VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
    case UniformType::UniformBufferDynamic:
        return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    case UniformType::StorageBufferDynamic:
        return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
    case UniformType::AccelerationStructure:
        return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    }
    return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}

// Godot's RD_TO_VK_PRIMITIVE: PrimitiveTopology in order.
constexpr std::array<VkPrimitiveTopology, static_cast<std::size_t>(PrimitiveTopology::TesselationPatch) + 1>
    kRdToVkPrimitive = {
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_PATCH_LIST,
};

VkPrimitiveTopology ToVk(PrimitiveTopology topology) { return kRdToVkPrimitive[static_cast<std::size_t>(topology)]; }

VkCullModeFlags ToVk(CullMode cull) {
    switch (cull) {
    case CullMode::None: return VK_CULL_MODE_NONE;
    case CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
    case CullMode::Back: return VK_CULL_MODE_BACK_BIT;
    }
    return VK_CULL_MODE_NONE;
}

VkAttachmentLoadOp ToVk(AttachmentLoadOp load) {
    switch (load) {
    case AttachmentLoadOp::Load: return VK_ATTACHMENT_LOAD_OP_LOAD;
    case AttachmentLoadOp::Clear: return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case AttachmentLoadOp::DontCare: return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
    return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
}

VkBufferUsageFlags ToVk(BufferUsage usage) {
    // Every buffer can be the source and destination of a copy: uploads and readbacks use them.
    VkBufferUsageFlags flags = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (HasAll(usage, BufferUsage::Uniform)) {
        flags |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    }
    if (HasAll(usage, BufferUsage::Storage)) {
        flags |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    }
    if (HasAll(usage, BufferUsage::Vertex)) {
        flags |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    }
    if (HasAll(usage, BufferUsage::Index)) {
        flags |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    }
    if (HasAll(usage, BufferUsage::Indirect)) {
        flags |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    }
    return flags;
}

VkImageUsageFlags ToVk(TextureUsage usage) {
    VkImageUsageFlags flags = 0;
    if (HasAll(usage, TextureUsage::Sampling)) {
        flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if (HasAll(usage, TextureUsage::ColorAttachment)) {
        flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if (HasAll(usage, TextureUsage::DepthStencilAttachment)) {
        flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    }
    if (HasAll(usage, TextureUsage::Storage)) {
        flags |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if (HasAll(usage, TextureUsage::CanUpdate) || HasAll(usage, TextureUsage::CanCopyTo)) {
        flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    if (HasAll(usage, TextureUsage::CanCopyFrom)) {
        flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    return flags;
}

VkImageAspectFlags AspectOf(bool depth) { return depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT; }

VkCompareOp ToVk(CompareOp op) {
    switch (op) {
    case CompareOp::Never:
        return VK_COMPARE_OP_NEVER;
    case CompareOp::Less:
        return VK_COMPARE_OP_LESS;
    case CompareOp::Equal:
        return VK_COMPARE_OP_EQUAL;
    case CompareOp::LessOrEqual:
        return VK_COMPARE_OP_LESS_OR_EQUAL;
    case CompareOp::Greater:
        return VK_COMPARE_OP_GREATER;
    case CompareOp::NotEqual:
        return VK_COMPARE_OP_NOT_EQUAL;
    case CompareOp::GreaterOrEqual:
        return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case CompareOp::Always:
        return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_ALWAYS;
}

// Godot's BlendFactor is VkBlendFactor, value for value.
static_assert(static_cast<int>(BlendFactor::Zero) == VK_BLEND_FACTOR_ZERO);
static_assert(static_cast<int>(BlendFactor::One) == VK_BLEND_FACTOR_ONE);
static_assert(static_cast<int>(BlendFactor::SrcColor) == VK_BLEND_FACTOR_SRC_COLOR);
static_assert(static_cast<int>(BlendFactor::OneMinusSrcColor) == VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR);
static_assert(static_cast<int>(BlendFactor::DstColor) == VK_BLEND_FACTOR_DST_COLOR);
static_assert(static_cast<int>(BlendFactor::OneMinusDstColor) == VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR);
static_assert(static_cast<int>(BlendFactor::SrcAlpha) == VK_BLEND_FACTOR_SRC_ALPHA);
static_assert(static_cast<int>(BlendFactor::OneMinusSrcAlpha) == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
static_assert(static_cast<int>(BlendFactor::DstAlpha) == VK_BLEND_FACTOR_DST_ALPHA);
static_assert(static_cast<int>(BlendFactor::OneMinusDstAlpha) == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA);
static_assert(static_cast<int>(BlendFactor::ConstantColor) == VK_BLEND_FACTOR_CONSTANT_COLOR);
static_assert(static_cast<int>(BlendFactor::OneMinusConstantColor) == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR);
static_assert(static_cast<int>(BlendFactor::ConstantAlpha) == VK_BLEND_FACTOR_CONSTANT_ALPHA);
static_assert(static_cast<int>(BlendFactor::OneMinusConstantAlpha) == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA);
static_assert(static_cast<int>(BlendFactor::SrcAlphaSaturate) == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE);
static_assert(static_cast<int>(BlendFactor::Src1Color) == VK_BLEND_FACTOR_SRC1_COLOR);
static_assert(static_cast<int>(BlendFactor::OneMinusSrc1Color) == VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR);
static_assert(static_cast<int>(BlendFactor::Src1Alpha) == VK_BLEND_FACTOR_SRC1_ALPHA);
static_assert(static_cast<int>(BlendFactor::OneMinusSrc1Alpha) == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA);

VkBlendFactor ToVk(BlendFactor factor) { return static_cast<VkBlendFactor>(factor); }

VkBlendOp ToVk(BlendOp op) {
    switch (op) {
    case BlendOp::Add:
        return VK_BLEND_OP_ADD;
    case BlendOp::Subtract:
        return VK_BLEND_OP_SUBTRACT;
    case BlendOp::ReverseSubtract:
        return VK_BLEND_OP_REVERSE_SUBTRACT;
    case BlendOp::Min:
        return VK_BLEND_OP_MIN;
    case BlendOp::Max:
        return VK_BLEND_OP_MAX;
    }
    return VK_BLEND_OP_ADD;
}

VkFilter ToVk(SamplerFilter filter) { return filter == SamplerFilter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; }

VkSamplerAddressMode ToVk(SamplerRepeat repeat) {
    switch (repeat) {
    case SamplerRepeat::Repeat:
        return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case SamplerRepeat::MirroredRepeat:
        return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case SamplerRepeat::ClampToEdge:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case SamplerRepeat::ClampToBorder:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    case SamplerRepeat::MirrorClampToEdge:
        return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    }
    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
}

VkBorderColor ToVk(SamplerBorderColor color) {
    switch (color) {
    case SamplerBorderColor::FloatTransparentBlack:
        return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    case SamplerBorderColor::IntTransparentBlack:
        return VK_BORDER_COLOR_INT_TRANSPARENT_BLACK;
    case SamplerBorderColor::FloatOpaqueBlack:
        return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    case SamplerBorderColor::IntOpaqueBlack:
        return VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    case SamplerBorderColor::FloatOpaqueWhite:
        return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    case SamplerBorderColor::IntOpaqueWhite:
        return VK_BORDER_COLOR_INT_OPAQUE_WHITE;
    }
    return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
}

// Godot's RD_TEX_TYPE_TO_VK_IMG_TYPE: TextureType in order.
constexpr std::array<VkImageType, kTextureTypeCount> kRdTexTypeToVkImgType = {
    VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_3D, VK_IMAGE_TYPE_2D,
    VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_2D,
};

VkImageType ImageTypeOf(TextureType type) { return kRdTexTypeToVkImgType[static_cast<std::size_t>(type)]; }

VkImageViewType ToVk(TextureType type) {
    switch (type) {
    case TextureType::Texture1D:
        return VK_IMAGE_VIEW_TYPE_1D;
    case TextureType::Texture1DArray:
        return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
    case TextureType::Texture2D:
        return VK_IMAGE_VIEW_TYPE_2D;
    case TextureType::Texture2DArray:
        return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case TextureType::Texture3D:
        return VK_IMAGE_VIEW_TYPE_3D;
    case TextureType::TextureCube:
        return VK_IMAGE_VIEW_TYPE_CUBE;
    case TextureType::TextureCubeArray:
        return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    }
    return VK_IMAGE_VIEW_TYPE_2D;
}

// The image layout a descriptor of this type reads its texture in (the graph moves it there).
VkImageLayout DescriptorLayout(UniformType type) {
    return type == UniformType::StorageImage ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

VkRect2D ToVkRect(const PixelRect &rect) {
    return {{rect.x, rect.y}, {rect.size.width, rect.size.height}};
}

std::string VersionText(std::uint32_t version) {
    return std::format("{}.{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version),
                       VK_API_VERSION_PATCH(version));
}

} // namespace

// ---- the swapchain ----

struct VulkanDriver::SwapChain {
    SurfaceId surface;
    VkSwapchainKHR handle = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    Extent extent;
    std::vector<Texture *> images;
    std::vector<DriverFramebufferId> framebuffers;
    DriverRenderPassId renderPass;
    // One semaphore per frame in flight for acquiring, one per image for presenting (the image's
    // semaphore is free again when the image comes back from the presentation engine).
    std::vector<VkSemaphore> acquireSemaphores;
    std::vector<VkSemaphore> presentSemaphores;
    std::uint32_t imageIndex = kNoImage;
};

// ---- device ----

bool VulkanDriver::FindGraphicsQueueFamily(const VulkanGpu &gpu, std::uint32_t &family) {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu.handle, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu.handle, &count, families.data());
    const VkQueueFlags wanted = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    for (std::uint32_t i = 0; i < count; ++i) {
        if ((families[i].queueFlags & wanted) == wanted) {
            family = i;
            return true;
        }
    }
    return false;
}

bool VulkanDriver::CanPresent(const VulkanGpu &gpu, VkSurfaceKHR surface) {
    std::uint32_t family = 0;
    if (!FindGraphicsQueueFamily(gpu, family)) {
        return false;
    }
    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(gpu.handle, family, surface, &supported);
    return supported == VK_TRUE;
}

Core::Result<std::unique_ptr<VulkanDriver>> VulkanDriver::Create(VulkanContext &context, const VulkanGpu &gpu,
                                                                std::uint32_t framesInFlight) {
    std::unique_ptr<VulkanDriver> driver(new VulkanDriver(context));
    if (auto initialized = driver->Initialize(gpu, framesInFlight); !initialized) {
        return initialized.GetError();
    }
    return driver;
}

Core::Result<void> VulkanDriver::Initialize(const VulkanGpu &gpu, std::uint32_t framesInFlight) {
    m_PhysicalDevice = gpu.handle;
    m_FramesInFlight = framesInFlight;
    vkGetPhysicalDeviceProperties(m_PhysicalDevice, &m_Properties);
    if (!FindGraphicsQueueFamily(gpu, m_QueueFamily)) {
        return Core::Fail(std::format("{} has no graphics queue", gpu.name));
    }

    VkDeviceQueueCreateInfo queueInfo = VulkanStruct<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    queueInfo.queueFamilyIndex = m_QueueFamily;
    queueInfo.queueCount = kOneItem;
    queueInfo.pQueuePriorities = &kQueuePriority;

    std::vector<const char *> extensions;
    std::uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &count, available.data());
    const bool hasSwapchain = std::any_of(available.begin(), available.end(), [](const VkExtensionProperties &e) {
        return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
    });
    if (hasSwapchain && m_Context.SurfacesEnabled()) {
        extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }

    // The optional features the renderer uses where the GPU has them (Godot's: anisotropic filtering,
    // depth clamp for shadow pancaking, line fill for the wireframe view).
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(m_PhysicalDevice, &supported);
    VkPhysicalDeviceFeatures enabled{};
    enabled.samplerAnisotropy = supported.samplerAnisotropy;
    enabled.depthClamp = supported.depthClamp;
    enabled.imageCubeArray = supported.imageCubeArray;
    enabled.independentBlend = supported.independentBlend;
    enabled.fillModeNonSolid = supported.fillModeNonSolid; // the wireframe view mode
    m_FillModeNonSolid = supported.fillModeNonSolid == VK_TRUE;
    m_SamplerAnisotropy = supported.samplerAnisotropy == VK_TRUE;
    m_DepthClamp = supported.depthClamp == VK_TRUE;

    VkDeviceCreateInfo createInfo = VulkanStruct<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    createInfo.pEnabledFeatures = &enabled;
    createInfo.queueCreateInfoCount = kOneItem;
    createInfo.pQueueCreateInfos = &queueInfo;
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();
    const VkResult created = vkCreateDevice(m_PhysicalDevice, &createInfo, nullptr, &m_Device);
    if (created != VK_SUCCESS) {
        return Core::Fail(std::format("vkCreateDevice failed on {} (VkResult {})", gpu.name, static_cast<int>(created)));
    }
    volkLoadDeviceTable(&m_Vk, m_Device);
    m_Vk.vkGetDeviceQueue(m_Device, m_QueueFamily, kFirstQueue, &m_Queue);

    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo allocatorInfo{};
    allocatorInfo.physicalDevice = m_PhysicalDevice;
    allocatorInfo.device = m_Device;
    allocatorInfo.instance = m_Context.Instance();
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_2;
    allocatorInfo.pVulkanFunctions = &functions;
    if (vmaCreateAllocator(&allocatorInfo, &m_Allocator) != VK_SUCCESS) {
        return Core::Fail("vmaCreateAllocator failed");
    }

    const VkPhysicalDeviceLimits &limits = m_Properties.limits;
    m_Capabilities.maxPushConstantBytes = limits.maxPushConstantsSize;
    m_Capabilities.minUniformBufferOffsetAlignment = limits.minUniformBufferOffsetAlignment;
    m_Capabilities.minStorageBufferOffsetAlignment = limits.minStorageBufferOffsetAlignment;
    m_Capabilities.bufferImageCopyOffsetAlignment = limits.optimalBufferCopyOffsetAlignment;
    return {};
}

VulkanDriver::~VulkanDriver() {
    if (m_Device != VK_NULL_HANDLE) {
        m_Vk.vkDeviceWaitIdle(m_Device);
    }
    if (m_PipelineCache != VK_NULL_HANDLE) {
        m_Vk.vkDestroyPipelineCache(m_Device, m_PipelineCache, nullptr);
    }
    if (m_Allocator != VK_NULL_HANDLE) {
        vmaDestroyAllocator(m_Allocator);
    }
    if (m_Device != VK_NULL_HANDLE) {
        m_Vk.vkDestroyDevice(m_Device, nullptr);
    }
}

std::string VulkanDriver::ApiVersionText() const { return VersionText(m_Properties.apiVersion); }

// ---- buffers ----

DriverBufferId VulkanDriver::BufferCreate(std::uint64_t size, BufferUsage usage, MemoryKind memory) {
    VkBufferCreateInfo createInfo = VulkanStruct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    createInfo.size = size;
    createInfo.usage = ToVk(usage);
    createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocationInfo{};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
    switch (memory) {
    case MemoryKind::GpuOnly: break;
    case MemoryKind::Upload:
        allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        break;
    case MemoryKind::Readback:
        allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        break;
    }

    auto *buffer = new Buffer();
    buffer->memory = memory;
    buffer->size = size;
    const VkResult result =
        vmaCreateBuffer(m_Allocator, &createInfo, &allocationInfo, &buffer->handle, &buffer->allocation, &buffer->info);
    if (result != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: renderer: could not create a buffer of {} bytes (VkResult {})", size,
                        static_cast<int>(result));
        delete buffer;
        return {};
    }
    return DriverBufferId{IdOf(buffer)};
}

void VulkanDriver::BufferFree(DriverBufferId id) {
    Buffer *buffer = As<Buffer>(id.id);
    vmaDestroyBuffer(m_Allocator, buffer->handle, buffer->allocation);
    delete buffer;
}

std::byte *VulkanDriver::BufferMap(DriverBufferId id) {
    Buffer *buffer = As<Buffer>(id.id);
    RUNIC_ASSERT_MSG(buffer->memory != MemoryKind::GpuOnly, "only upload and readback buffers map");
    if (buffer->memory == MemoryKind::Readback) {
        vmaInvalidateAllocation(m_Allocator, buffer->allocation, kFromStart, VK_WHOLE_SIZE);
    }
    return static_cast<std::byte *>(buffer->info.pMappedData);
}

void VulkanDriver::BufferUnmap(DriverBufferId id) {
    Buffer *buffer = As<Buffer>(id.id);
    if (buffer->memory == MemoryKind::Upload) {
        vmaFlushAllocation(m_Allocator, buffer->allocation, kFromStart, VK_WHOLE_SIZE);
    }
}

// ---- textures ----

DriverTextureId VulkanDriver::TextureCreate(const TextureSpec &spec) {
    auto *texture = new Texture();
    texture->format = ToVk(spec.format);
    texture->size = spec.size;
    texture->depth = FormatHasDepth(spec.format);

    VkImageCreateInfo imageInfo = VulkanStruct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    imageInfo.imageType = ImageTypeOf(spec.type);
    imageInfo.format = texture->format;
    imageInfo.extent = {spec.size.width, spec.size.height,
                        spec.type == TextureType::Texture3D ? spec.depth : kOneDepthSlice};
    imageInfo.mipLevels = spec.mipmaps;
    imageInfo.arrayLayers = spec.arrayLayers;
    if (spec.type == TextureType::TextureCube || spec.type == TextureType::TextureCubeArray) {
        imageInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
    // Views in other formats (Godot's shareable formats): a mutable image with its format list.
    std::vector<VkFormat> viewFormats;
    VkImageFormatListCreateInfo formatList =
        VulkanStruct<VkImageFormatListCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO);
    if (!spec.viewFormats.empty()) {
        viewFormats.push_back(texture->format);
        for (DataFormat format : spec.viewFormats) {
            if (ToVk(format) != texture->format) {
                viewFormats.push_back(ToVk(format));
            }
        }
        imageInfo.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        formatList.viewFormatCount = static_cast<std::uint32_t>(viewFormats.size());
        formatList.pViewFormats = viewFormats.data();
        imageInfo.pNext = &formatList;
    }
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = ToVk(spec.usage);
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo{};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
    VkResult result = vmaCreateImage(m_Allocator, &imageInfo, &allocationInfo, &texture->image, &texture->allocation, nullptr);
    if (result != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: renderer: could not create a {}x{} texture (VkResult {})", spec.size.width,
                        spec.size.height, static_cast<int>(result));
        delete texture;
        return {};
    }

    VkImageViewCreateInfo viewInfo = VulkanStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    viewInfo.image = texture->image;
    viewInfo.viewType = ToVk(spec.type);
    viewInfo.format = texture->format;
    viewInfo.subresourceRange = {AspectOf(texture->depth), kFirstMip, spec.mipmaps, kFirstLayer, spec.arrayLayers};
    result = m_Vk.vkCreateImageView(m_Device, &viewInfo, nullptr, &texture->view);
    if (result != VK_SUCCESS) {
        vmaDestroyImage(m_Allocator, texture->image, texture->allocation);
        delete texture;
        return {};
    }
    return DriverTextureId{IdOf(texture)};
}

DriverTextureId VulkanDriver::TextureCreateShared(DriverTextureId originalId, const TextureSpec &originalSpec,
                                                  const TextureViewSpec &view) {
    const Texture *original = As<Texture>(originalId.id);
    const DataFormat format = view.format == DataFormat::Undefined ? originalSpec.format : view.format;
    const std::uint32_t layers = view.layerCount != 0 ? view.layerCount : originalSpec.arrayLayers - view.baseLayer;
    const std::uint32_t mipmaps = view.mipmapCount != 0 ? view.mipmapCount : originalSpec.mipmaps - view.baseMipmap;
    auto *texture = new Texture();
    texture->image = original->image;
    texture->format = ToVk(format);
    texture->size = original->size;
    texture->depth = original->depth;
    VkImageViewCreateInfo viewInfo = VulkanStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    viewInfo.image = texture->image;
    viewInfo.viewType = ToVk(view.type.value_or(originalSpec.type));
    viewInfo.format = texture->format;
    viewInfo.subresourceRange = {AspectOf(texture->depth), view.baseMipmap, mipmaps, view.baseLayer, layers};
    if (m_Vk.vkCreateImageView(m_Device, &viewInfo, nullptr, &texture->view) != VK_SUCCESS) {
        delete texture;
        return {};
    }
    return DriverTextureId{IdOf(texture)};
}

DriverSamplerId VulkanDriver::SamplerCreate(const SamplerSpec &spec) {
    VkSamplerCreateInfo info = VulkanStruct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    info.magFilter = ToVk(spec.magFilter);
    info.minFilter = ToVk(spec.minFilter);
    info.mipmapMode =
        spec.mipFilter == SamplerFilter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = ToVk(spec.repeatU);
    info.addressModeV = ToVk(spec.repeatV);
    info.addressModeW = ToVk(spec.repeatW);
    info.mipLodBias = spec.lodBias;
    // Godot turns anisotropy off where the GPU lacks it.
    info.anisotropyEnable = spec.useAnisotropy && m_SamplerAnisotropy ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy = std::min(spec.anisotropyMax, m_Properties.limits.maxSamplerAnisotropy);
    info.compareEnable = spec.enableCompare ? VK_TRUE : VK_FALSE;
    info.compareOp = ToVk(spec.compareOp);
    info.minLod = spec.minLod;
    info.maxLod = spec.maxLod;
    info.borderColor = ToVk(spec.borderColor);
    info.unnormalizedCoordinates = spec.unnormalizedUvw ? VK_TRUE : VK_FALSE;
    auto *sampler = new Sampler();
    if (m_Vk.vkCreateSampler(m_Device, &info, nullptr, &sampler->handle) != VK_SUCCESS) {
        delete sampler;
        return {};
    }
    return DriverSamplerId{IdOf(sampler)};
}

void VulkanDriver::SamplerFree(DriverSamplerId id) {
    Sampler *sampler = As<Sampler>(id.id);
    m_Vk.vkDestroySampler(m_Device, sampler->handle, nullptr);
    delete sampler;
}

void VulkanDriver::TextureFree(DriverTextureId id) {
    Texture *texture = As<Texture>(id.id);
    m_Vk.vkDestroyImageView(m_Device, texture->view, nullptr);
    if (texture->allocation != VK_NULL_HANDLE) {
        vmaDestroyImage(m_Allocator, texture->image, texture->allocation);
    }
    delete texture;
}

// ---- shaders, uniform sets and pipelines ----

DriverShaderId VulkanDriver::ShaderCreate(const ShaderSpec &spec, const ShaderLayout &shaderLayout) {
    auto *shader = new Shader();
    const auto fail = [&](const char *what) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: {}", spec.name, what);
        ShaderFree(DriverShaderId{IdOf(shader)});
        return DriverShaderId{};
    };
    VkShaderStageFlags allStages = 0;
    for (const ShaderStageCode &stage : spec.stages) {
        VkShaderModuleCreateInfo moduleInfo = VulkanStruct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        moduleInfo.codeSize = stage.spirv.size_bytes();
        moduleInfo.pCode = stage.spirv.data();
        VkShaderModule module = VK_NULL_HANDLE;
        if (m_Vk.vkCreateShaderModule(m_Device, &moduleInfo, nullptr, &module) != VK_SUCCESS) {
            return fail("vkCreateShaderModule failed");
        }
        shader->modules.push_back(module);
        shader->stages.push_back(ToVk(stage.stage));
        allStages |= ToVk(stage.stage);
    }
    shader->sets = shaderLayout.uniformSets;
    for (const std::vector<UniformBinding> &set : shaderLayout.uniformSets) {
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        for (const UniformBinding &binding : set) {
            bindings.push_back({binding.binding, ToVk(binding.type), binding.arraySize, ToVk(binding.stages), nullptr});
        }
        VkDescriptorSetLayoutCreateInfo layoutInfo = VulkanStruct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        layoutInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
        layoutInfo.pBindings = bindings.data();
        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        if (m_Vk.vkCreateDescriptorSetLayout(m_Device, &layoutInfo, nullptr, &layout) != VK_SUCCESS) {
            return fail("vkCreateDescriptorSetLayout failed");
        }
        shader->setLayouts.push_back(layout);
    }
    VkPushConstantRange pushRange{allStages, kPushConstantsStart, shaderLayout.pushConstantBytes};
    VkPipelineLayoutCreateInfo layoutInfo = VulkanStruct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    layoutInfo.setLayoutCount = static_cast<std::uint32_t>(shader->setLayouts.size());
    layoutInfo.pSetLayouts = shader->setLayouts.data();
    if (shaderLayout.pushConstantBytes > 0) {
        layoutInfo.pushConstantRangeCount = kOneItem;
        layoutInfo.pPushConstantRanges = &pushRange;
        shader->pushConstantStages = allStages;
    }
    if (m_Vk.vkCreatePipelineLayout(m_Device, &layoutInfo, nullptr, &shader->layout) != VK_SUCCESS) {
        return fail("vkCreatePipelineLayout failed");
    }
    return DriverShaderId{IdOf(shader)};
}

void VulkanDriver::ShaderFree(DriverShaderId id) {
    Shader *shader = As<Shader>(id.id);
    for (VkShaderModule module : shader->modules) {
        m_Vk.vkDestroyShaderModule(m_Device, module, nullptr);
    }
    for (VkDescriptorSetLayout layout : shader->setLayouts) {
        m_Vk.vkDestroyDescriptorSetLayout(m_Device, layout, nullptr);
    }
    if (shader->layout != VK_NULL_HANDLE) {
        m_Vk.vkDestroyPipelineLayout(m_Device, shader->layout, nullptr);
    }
    delete shader;
}

DriverUniformSetId VulkanDriver::UniformSetCreate(std::span<const DriverUniform> uniforms, DriverShaderId shaderId,
                                                  std::uint32_t setIndex) {
    const Shader *shader = As<Shader>(shaderId.id);
    if (setIndex >= shader->setLayouts.size()) {
        return {};
    }
    // One pool per set, sized for it (Godot pools sets by layout; a later rung brings that back).
    std::vector<VkDescriptorPoolSize> sizes;
    for (const DriverUniform &uniform : uniforms) {
        const std::size_t elements =
            std::max({uniform.textures.size(), uniform.samplers.size(), std::size_t{kSingleBinding}});
        sizes.push_back({ToVk(uniform.type), static_cast<std::uint32_t>(elements)});
    }
    auto *set = new UniformSet();
    VkDescriptorPoolCreateInfo poolInfo = VulkanStruct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    poolInfo.maxSets = kOneItem;
    poolInfo.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    poolInfo.pPoolSizes = sizes.data();
    if (m_Vk.vkCreateDescriptorPool(m_Device, &poolInfo, nullptr, &set->pool) != VK_SUCCESS) {
        delete set;
        return {};
    }
    VkDescriptorSetAllocateInfo allocateInfo = VulkanStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    allocateInfo.descriptorPool = set->pool;
    allocateInfo.descriptorSetCount = kOneItem;
    allocateInfo.pSetLayouts = &shader->setLayouts[setIndex];
    if (m_Vk.vkAllocateDescriptorSets(m_Device, &allocateInfo, &set->set) != VK_SUCCESS) {
        m_Vk.vkDestroyDescriptorPool(m_Device, set->pool, nullptr);
        delete set;
        return {};
    }

    std::vector<VkDescriptorBufferInfo> bufferInfos(uniforms.size());
    std::vector<std::vector<VkDescriptorImageInfo>> imageInfos(uniforms.size());
    std::vector<VkWriteDescriptorSet> writes;
    for (std::size_t i = 0; i < uniforms.size(); ++i) {
        const DriverUniform &uniform = uniforms[i];
        VkWriteDescriptorSet write = VulkanStruct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        write.dstSet = set->set;
        write.dstBinding = uniform.binding;
        write.descriptorCount = kSingleBinding;
        write.descriptorType = ToVk(uniform.type);
        if (uniform.type == UniformType::UniformBuffer || uniform.type == UniformType::StorageBuffer) {
            bufferInfos[i] = {As<Buffer>(uniform.buffer.id)->handle, kFromStart, VK_WHOLE_SIZE};
            write.pBufferInfo = &bufferInfos[i];
        } else {
            const std::size_t elements = std::max(uniform.textures.size(), uniform.samplers.size());
            for (std::size_t e = 0; e < elements; ++e) {
                VkDescriptorImageInfo info{VK_NULL_HANDLE, VK_NULL_HANDLE, DescriptorLayout(uniform.type)};
                if (e < uniform.samplers.size()) {
                    info.sampler = As<Sampler>(uniform.samplers[e].id)->handle;
                }
                if (e < uniform.textures.size()) {
                    info.imageView = As<Texture>(uniform.textures[e].id)->view;
                }
                imageInfos[i].push_back(info);
            }
            write.descriptorCount = static_cast<std::uint32_t>(elements);
            write.pImageInfo = imageInfos[i].data();
        }
        writes.push_back(write);
    }
    m_Vk.vkUpdateDescriptorSets(m_Device, static_cast<std::uint32_t>(writes.size()), writes.data(), kNoDescriptorCopies, nullptr);
    return DriverUniformSetId{IdOf(set)};
}

void VulkanDriver::UniformSetFree(DriverUniformSetId id) {
    UniformSet *set = As<UniformSet>(id.id);
    m_Vk.vkDestroyDescriptorPool(m_Device, set->pool, nullptr);
    delete set;
}

DriverPipelineId VulkanDriver::RenderPipelineCreate(const DriverRenderPipelineSpec &spec) {
    const Shader *shader = As<Shader>(spec.shader.id);
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    for (std::size_t i = 0; i < shader->modules.size(); ++i) {
        VkPipelineShaderStageCreateInfo stage = VulkanStruct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
        stage.stage = shader->stages[i];
        stage.module = shader->modules[i];
        stage.pName = kShaderEntryPoint;
        stages.push_back(stage);
    }

    // One Vulkan binding per vertex buffer the attributes name, with that buffer's stride and rate.
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkPipelineVertexInputStateCreateInfo vertexInput = VulkanStruct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    if (spec.vertexLayout != nullptr && !spec.vertexLayout->attributes.empty()) {
        for (const VertexAttribute &attribute : spec.vertexLayout->attributes) {
            attributes.push_back({attribute.location, attribute.binding, ToVk(attribute.format), attribute.offset});
            const bool known =
                std::any_of(bindings.begin(), bindings.end(),
                            [&](const VkVertexInputBindingDescription &b) { return b.binding == attribute.binding; });
            if (!known) {
                bindings.push_back({attribute.binding, attribute.stride,
                                    attribute.frequency == VertexFrequency::Instance ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                                     : VK_VERTEX_INPUT_RATE_VERTEX});
            }
        }
        vertexInput.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size());
        vertexInput.pVertexBindingDescriptions = bindings.data();
        vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
        vertexInput.pVertexAttributeDescriptions = attributes.data();
    }
    // The same constants for every stage: an entry a stage does not use changes nothing there.
    std::vector<VkSpecializationMapEntry> entries;
    for (std::size_t i = 0; i < spec.specializationConstants.size(); ++i) {
        entries.push_back({spec.specializationConstants[i].constantId,
                           static_cast<std::uint32_t>(i * sizeof(std::uint32_t)), sizeof(std::uint32_t)});
    }
    std::vector<std::uint32_t> constantData;
    for (const SpecializationConstant &constant : spec.specializationConstants) {
        constantData.push_back(constant.bits);
    }
    const VkSpecializationInfo specialization{static_cast<std::uint32_t>(entries.size()), entries.data(),
                                              constantData.size() * sizeof(std::uint32_t), constantData.data()};
    if (!entries.empty()) {
        for (VkPipelineShaderStageCreateInfo &stage : stages) {
            stage.pSpecializationInfo = &specialization;
        }
    }

    VkPipelineInputAssemblyStateCreateInfo assembly = VulkanStruct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    assembly.topology = ToVk(spec.topology);
    VkPipelineViewportStateCreateInfo viewport = VulkanStruct<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    viewport.viewportCount = kOneViewport;
    viewport.scissorCount = kOneViewport;
    VkPipelineRasterizationStateCreateInfo raster = VulkanStruct<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    // Godot's wireframe raster state; a GPU without line fill draws filled (Godot's fallback).
    raster.polygonMode = spec.wireframe && m_FillModeNonSolid ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    raster.cullMode = ToVk(spec.cull);
    raster.frontFace =
        spec.frontFace == FrontFace::Clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.depthClampEnable = spec.depthClamp && m_DepthClamp ? VK_TRUE : VK_FALSE;
    raster.depthBiasEnable = spec.depthBias ? VK_TRUE : VK_FALSE;
    raster.lineWidth = kLineWidth;
    VkPipelineMultisampleStateCreateInfo multisample = VulkanStruct<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth = VulkanStruct<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    depth.depthTestEnable = spec.depthTest ? VK_TRUE : VK_FALSE;
    depth.depthWriteEnable = spec.depthWrite ? VK_TRUE : VK_FALSE;
    depth.depthCompareOp = ToVk(spec.depthCompare);
    std::vector<VkPipelineColorBlendAttachmentState> blendAttachments(spec.colorAttachmentCount);
    constexpr VkColorComponentFlags kAllChannels =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    for (std::size_t i = 0; i < blendAttachments.size(); ++i) {
        VkPipelineColorBlendAttachmentState &attachment = blendAttachments[i];
        attachment.colorWriteMask = kAllChannels;
        if (i < spec.blend.size()) {
            const ColorBlend &blend = spec.blend[i];
            attachment.blendEnable = blend.enable ? VK_TRUE : VK_FALSE;
            attachment.srcColorBlendFactor = ToVk(blend.srcColor);
            attachment.dstColorBlendFactor = ToVk(blend.dstColor);
            attachment.colorBlendOp = ToVk(blend.colorOp);
            attachment.srcAlphaBlendFactor = ToVk(blend.srcAlpha);
            attachment.dstAlphaBlendFactor = ToVk(blend.dstAlpha);
            attachment.alphaBlendOp = ToVk(blend.alphaOp);
            attachment.colorWriteMask = blend.writeColor ? kAllChannels : 0;
        }
    }
    VkPipelineColorBlendStateCreateInfo blend = VulkanStruct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    blend.attachmentCount = static_cast<std::uint32_t>(blendAttachments.size());
    blend.pAttachments = blendAttachments.data();
    std::vector<VkDynamicState> dynamicStates{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    if (spec.depthBias) {
        dynamicStates.push_back(VK_DYNAMIC_STATE_DEPTH_BIAS);
    }
    VkPipelineDynamicStateCreateInfo dynamic = VulkanStruct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamicStates.size());
    dynamic.pDynamicStates = dynamicStates.data();

    VkGraphicsPipelineCreateInfo createInfo = VulkanStruct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    createInfo.stageCount = static_cast<std::uint32_t>(stages.size());
    createInfo.pStages = stages.data();
    createInfo.pVertexInputState = &vertexInput;
    createInfo.pInputAssemblyState = &assembly;
    createInfo.pViewportState = &viewport;
    createInfo.pRasterizationState = &raster;
    createInfo.pMultisampleState = &multisample;
    createInfo.pDepthStencilState = &depth;
    createInfo.pColorBlendState = &blend;
    createInfo.pDynamicState = &dynamic;
    createInfo.layout = shader->layout;
    createInfo.renderPass = reinterpret_cast<VkRenderPass>(spec.renderPass.id);
    auto *pipeline = new Pipeline();
    if (m_Vk.vkCreateGraphicsPipelines(m_Device, m_PipelineCache, kOneItem, &createInfo, nullptr, &pipeline->handle) !=
        VK_SUCCESS) {
        delete pipeline;
        return {};
    }
    return DriverPipelineId{IdOf(pipeline)};
}

DriverPipelineId VulkanDriver::ComputePipelineCreate(DriverShaderId shaderId,
                                                     std::span<const SpecializationConstant> constants) {
    const Shader *shader = As<Shader>(shaderId.id);
    if (shader->modules.size() != 1 || shader->stages[0] != VK_SHADER_STAGE_COMPUTE_BIT) {
        return {};
    }
    VkComputePipelineCreateInfo createInfo = VulkanStruct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    createInfo.stage = VulkanStruct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    createInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    createInfo.stage.module = shader->modules[0];
    createInfo.stage.pName = kShaderEntryPoint;
    std::vector<VkSpecializationMapEntry> entries;
    std::vector<std::uint32_t> constantData;
    for (std::size_t i = 0; i < constants.size(); ++i) {
        entries.push_back(
            {constants[i].constantId, static_cast<std::uint32_t>(i * sizeof(std::uint32_t)), sizeof(std::uint32_t)});
        constantData.push_back(constants[i].bits);
    }
    const VkSpecializationInfo specialization{static_cast<std::uint32_t>(entries.size()), entries.data(),
                                              constantData.size() * sizeof(std::uint32_t), constantData.data()};
    if (!entries.empty()) {
        createInfo.stage.pSpecializationInfo = &specialization;
    }
    createInfo.layout = shader->layout;
    auto *pipeline = new Pipeline();
    if (m_Vk.vkCreateComputePipelines(m_Device, m_PipelineCache, kOneItem, &createInfo, nullptr, &pipeline->handle) !=
        VK_SUCCESS) {
        delete pipeline;
        return {};
    }
    return DriverPipelineId{IdOf(pipeline)};
}

void VulkanDriver::PipelineFree(DriverPipelineId id) {
    Pipeline *pipeline = As<Pipeline>(id.id);
    m_Vk.vkDestroyPipeline(m_Device, pipeline->handle, nullptr);
    delete pipeline;
}

// ---- render passes and framebuffers ----

DriverRenderPassId VulkanDriver::RenderPassCreate(std::span<const RenderPassAttachment> attachments) {
    std::vector<VkAttachmentDescription> descriptions;
    std::vector<VkAttachmentReference> colorReferences;
    VkAttachmentReference depthReference{};
    bool hasDepth = false;
    for (std::uint32_t i = 0; i < attachments.size(); ++i) {
        const RenderPassAttachment &attachment = attachments[i];
        VkAttachmentDescription description{};
        description.format = ToVk(attachment.format);
        description.samples = VK_SAMPLE_COUNT_1_BIT;
        description.loadOp = ToVk(attachment.load);
        description.storeOp = attachment.store == AttachmentStoreOp::Store ? VK_ATTACHMENT_STORE_OP_STORE
                                                                           : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        description.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        description.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        description.initialLayout = ToVk(attachment.initialLayout);
        description.finalLayout = ToVk(attachment.finalLayout);
        descriptions.push_back(description);
        if (FormatHasDepth(attachment.format)) {
            depthReference = {i, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
            hasDepth = true;
        } else {
            colorReferences.push_back({i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
        }
    }
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = static_cast<std::uint32_t>(colorReferences.size());
    subpass.pColorAttachments = colorReferences.data();
    subpass.pDepthStencilAttachment = hasDepth ? &depthReference : nullptr;

    // A swapchain image is written after the acquire semaphore's wait (at the color output stage):
    // the pass's layout transition must wait for it too (VkSubpassDependency from EXTERNAL).
    VkSubpassDependency acquireDependency{};
    acquireDependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    acquireDependency.dstSubpass = kFirstSubpass;
    acquireDependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    acquireDependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    acquireDependency.srcAccessMask = kNoAccess;
    acquireDependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo createInfo = VulkanStruct<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    createInfo.attachmentCount = static_cast<std::uint32_t>(descriptions.size());
    createInfo.pAttachments = descriptions.data();
    createInfo.subpassCount = kOneItem;
    createInfo.pSubpasses = &subpass;
    // Every pass carries it, swapchain or not: passes that differ in dependencies are incompatible,
    // and a pipeline is made with the offscreen pass of the formats it draws to.
    createInfo.dependencyCount = kOneItem;
    createInfo.pDependencies = &acquireDependency;
    VkRenderPass pass = VK_NULL_HANDLE;
    if (m_Vk.vkCreateRenderPass(m_Device, &createInfo, nullptr, &pass) != VK_SUCCESS) {
        return {};
    }
    return DriverRenderPassId{HandleId(pass)};
}

void VulkanDriver::RenderPassFree(DriverRenderPassId pass) {
    m_Vk.vkDestroyRenderPass(m_Device, reinterpret_cast<VkRenderPass>(pass.id), nullptr);
}

DriverFramebufferId VulkanDriver::FramebufferCreate(DriverRenderPassId pass, std::span<const DriverTextureId> attachments,
                                                    Extent size) {
    std::vector<VkImageView> views;
    for (DriverTextureId attachment : attachments) {
        views.push_back(As<Texture>(attachment.id)->view);
    }
    VkFramebufferCreateInfo createInfo = VulkanStruct<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    createInfo.renderPass = reinterpret_cast<VkRenderPass>(pass.id);
    createInfo.attachmentCount = static_cast<std::uint32_t>(views.size());
    createInfo.pAttachments = views.data();
    createInfo.width = size.width;
    createInfo.height = size.height;
    createInfo.layers = kOneLayer;
    auto *framebuffer = new Framebuffer();
    framebuffer->size = size;
    if (m_Vk.vkCreateFramebuffer(m_Device, &createInfo, nullptr, &framebuffer->handle) != VK_SUCCESS) {
        delete framebuffer;
        return {};
    }
    return DriverFramebufferId{IdOf(framebuffer)};
}

void VulkanDriver::FramebufferFree(DriverFramebufferId id) {
    Framebuffer *framebuffer = As<Framebuffer>(id.id);
    m_Vk.vkDestroyFramebuffer(m_Device, framebuffer->handle, nullptr);
    delete framebuffer;
}

// ---- synchronization ----

DriverFenceId VulkanDriver::FenceCreate() {
    VkFenceCreateInfo createInfo = VulkanStruct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    VkFence fence = VK_NULL_HANDLE;
    m_Vk.vkCreateFence(m_Device, &createInfo, nullptr, &fence);
    return DriverFenceId{HandleId(fence)};
}

void VulkanDriver::FenceWait(DriverFenceId id) {
    auto fence = reinterpret_cast<VkFence>(id.id);
    m_Vk.vkWaitForFences(m_Device, kOneItem, &fence, VK_TRUE, kWaitForever);
    m_Vk.vkResetFences(m_Device, kOneItem, &fence);
}

void VulkanDriver::FenceFree(DriverFenceId id) { m_Vk.vkDestroyFence(m_Device, reinterpret_cast<VkFence>(id.id), nullptr); }

DriverSemaphoreId VulkanDriver::SemaphoreCreate() {
    VkSemaphoreCreateInfo createInfo = VulkanStruct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    VkSemaphore semaphore = VK_NULL_HANDLE;
    m_Vk.vkCreateSemaphore(m_Device, &createInfo, nullptr, &semaphore);
    return DriverSemaphoreId{HandleId(semaphore)};
}

void VulkanDriver::SemaphoreFree(DriverSemaphoreId id) {
    m_Vk.vkDestroySemaphore(m_Device, reinterpret_cast<VkSemaphore>(id.id), nullptr);
}

DriverCommandPoolId VulkanDriver::CommandPoolCreate() {
    VkCommandPoolCreateInfo createInfo = VulkanStruct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    createInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    createInfo.queueFamilyIndex = m_QueueFamily;
    VkCommandPool pool = VK_NULL_HANDLE;
    m_Vk.vkCreateCommandPool(m_Device, &createInfo, nullptr, &pool);
    return DriverCommandPoolId{HandleId(pool)};
}

void VulkanDriver::CommandPoolReset(DriverCommandPoolId pool) {
    m_Vk.vkResetCommandPool(m_Device, reinterpret_cast<VkCommandPool>(pool.id), kNoFlags);
}

void VulkanDriver::CommandPoolFree(DriverCommandPoolId pool) {
    m_Vk.vkDestroyCommandPool(m_Device, reinterpret_cast<VkCommandPool>(pool.id), nullptr);
}

DriverCommandBufferId VulkanDriver::CommandBufferCreate(DriverCommandPoolId pool) {
    VkCommandBufferAllocateInfo allocateInfo = VulkanStruct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    allocateInfo.commandPool = reinterpret_cast<VkCommandPool>(pool.id);
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = kOneItem;
    VkCommandBuffer buffer = VK_NULL_HANDLE;
    m_Vk.vkAllocateCommandBuffers(m_Device, &allocateInfo, &buffer);
    return DriverCommandBufferId{HandleId(buffer)};
}

void VulkanDriver::CommandBufferBegin(DriverCommandBufferId buffer) {
    VkCommandBufferBeginInfo beginInfo = VulkanStruct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    m_Vk.vkBeginCommandBuffer(reinterpret_cast<VkCommandBuffer>(buffer.id), &beginInfo);
}

void VulkanDriver::CommandBufferEnd(DriverCommandBufferId buffer) {
    m_Vk.vkEndCommandBuffer(reinterpret_cast<VkCommandBuffer>(buffer.id));
}

bool VulkanDriver::QueueExecuteAndPresent(std::span<const DriverCommandBufferId> buffers, DriverFenceId fence,
                                          std::span<const DriverSwapChainId> swapChains) {
    std::vector<VkCommandBuffer> commandBuffers;
    for (DriverCommandBufferId buffer : buffers) {
        commandBuffers.push_back(reinterpret_cast<VkCommandBuffer>(buffer.id));
    }
    std::vector<VkSemaphore> presentSemaphores;
    for (DriverSwapChainId id : swapChains) {
        const SwapChain *swapChain = As<SwapChain>(id.id);
        presentSemaphores.push_back(swapChain->presentSemaphores[swapChain->imageIndex]);
    }
    // The command buffers wait for the acquired images where they first write them.
    const std::vector<VkPipelineStageFlags> waitStages(m_PendingAcquireSemaphores.size(),
                                                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkSubmitInfo submitInfo = VulkanStruct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submitInfo.waitSemaphoreCount = static_cast<std::uint32_t>(m_PendingAcquireSemaphores.size());
    submitInfo.pWaitSemaphores = m_PendingAcquireSemaphores.data();
    submitInfo.pWaitDstStageMask = waitStages.data();
    submitInfo.commandBufferCount = static_cast<std::uint32_t>(commandBuffers.size());
    submitInfo.pCommandBuffers = commandBuffers.data();
    submitInfo.signalSemaphoreCount = static_cast<std::uint32_t>(presentSemaphores.size());
    submitInfo.pSignalSemaphores = presentSemaphores.data();
    const VkResult submitted = m_Vk.vkQueueSubmit(m_Queue, kOneItem, &submitInfo, reinterpret_cast<VkFence>(fence.id));
    m_PendingAcquireSemaphores.clear();
    RUNIC_ASSERT_MSG(submitted != VK_ERROR_DEVICE_LOST, "RUNIC: the Vulkan device was lost");
    if (submitted != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: renderer: vkQueueSubmit failed (VkResult {})", static_cast<int>(submitted));
        return false;
    }
    if (swapChains.empty()) {
        return true;
    }

    std::vector<VkSwapchainKHR> handles;
    std::vector<std::uint32_t> imageIndices;
    for (DriverSwapChainId id : swapChains) {
        const SwapChain *swapChain = As<SwapChain>(id.id);
        handles.push_back(swapChain->handle);
        imageIndices.push_back(swapChain->imageIndex);
    }
    std::vector<VkResult> results(handles.size(), VK_SUCCESS);
    VkPresentInfoKHR presentInfo = VulkanStruct<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
    presentInfo.waitSemaphoreCount = static_cast<std::uint32_t>(presentSemaphores.size());
    presentInfo.pWaitSemaphores = presentSemaphores.data();
    presentInfo.swapchainCount = static_cast<std::uint32_t>(handles.size());
    presentInfo.pSwapchains = handles.data();
    presentInfo.pImageIndices = imageIndices.data();
    presentInfo.pResults = results.data();
    const VkResult presented = m_Vk.vkQueuePresentKHR(m_Queue, &presentInfo);

    bool anyOutOfDate = false;
    for (std::size_t i = 0; i < swapChains.size(); ++i) {
        SwapChain *swapChain = As<SwapChain>(swapChains[i].id);
        swapChain->imageIndex = kNoImage;
        if (results[i] == VK_ERROR_OUT_OF_DATE_KHR || results[i] == VK_SUBOPTIMAL_KHR) {
            m_Context.SurfaceSetNeedsResize(swapChain->surface, true);
            anyOutOfDate = true;
        }
    }
    if (presented != VK_SUCCESS && presented != VK_SUBOPTIMAL_KHR && presented != VK_ERROR_OUT_OF_DATE_KHR) {
        RUNIC_LOG_ERROR("RUNIC: renderer: vkQueuePresentKHR failed (VkResult {})", static_cast<int>(presented));
    }
    return !anyOutOfDate;
}

void VulkanDriver::WaitIdle() { m_Vk.vkDeviceWaitIdle(m_Device); }

// ---- swapchains ----

DriverSwapChainId VulkanDriver::SwapChainCreate(SurfaceId surface) {
    auto *swapChain = new SwapChain();
    swapChain->surface = surface;
    for (std::uint32_t i = 0; i < m_FramesInFlight; ++i) {
        swapChain->acquireSemaphores.push_back(reinterpret_cast<VkSemaphore>(SemaphoreCreate().id));
    }
    return DriverSwapChainId{IdOf(swapChain)};
}

void VulkanDriver::SwapChainRelease(SwapChain &swapChain) {
    for (DriverFramebufferId framebuffer : swapChain.framebuffers) {
        FramebufferFree(framebuffer);
    }
    for (Texture *image : swapChain.images) {
        TextureFree(DriverTextureId{IdOf(image)});
    }
    for (VkSemaphore semaphore : swapChain.presentSemaphores) {
        m_Vk.vkDestroySemaphore(m_Device, semaphore, nullptr);
    }
    swapChain.framebuffers.clear();
    swapChain.images.clear();
    swapChain.presentSemaphores.clear();
    swapChain.imageIndex = kNoImage;
}

bool VulkanDriver::SwapChainResize(DriverSwapChainId id, std::uint32_t desiredImageCount) {
    SwapChain *swapChain = As<SwapChain>(id.id);
    const VkSurfaceKHR surface = m_Context.SurfaceHandle(swapChain->surface);

    VkSurfaceCapabilitiesKHR capabilities{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_PhysicalDevice, surface, &capabilities);
    Extent extent{capabilities.currentExtent.width, capabilities.currentExtent.height};
    if (capabilities.currentExtent.width == kWindowDefinedExtent) {
        // The window decides (Wayland, headless): its drawable size, within the surface's limits.
        const Extent windowSize = m_Context.SurfaceSize(swapChain->surface);
        extent.width = std::clamp(windowSize.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
        extent.height =
            std::clamp(windowSize.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0) {
        return false; // minimized: no swapchain until the window has an area again
    }

    // Format: an 8-bit UNORM format in sRGB space, as Godot prefers.
    std::uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, surface, &formatCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, surface, &formatCount, formats.data());
    if (formats.empty()) {
        return false;
    }
    VkSurfaceFormatKHR chosen = formats[0];
    for (const VkSurfaceFormatKHR &format : formats) {
        if ((format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = format;
            break;
        }
    }

    std::uint32_t imageCount = std::max(desiredImageCount, capabilities.minImageCount);
    if (capabilities.maxImageCount > 0) {
        imageCount = std::min(imageCount, capabilities.maxImageCount);
    }
    VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if ((capabilities.supportedCompositeAlpha & compositeAlpha) == 0) {
        compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    }

    VkSwapchainCreateInfoKHR createInfo = VulkanStruct<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
    createInfo.surface = surface;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = chosen.format;
    createInfo.imageColorSpace = chosen.colorSpace;
    createInfo.imageExtent = {extent.width, extent.height};
    createInfo.imageArrayLayers = kOneLayer;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.preTransform = capabilities.currentTransform;
    createInfo.compositeAlpha = compositeAlpha;
    createInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR; // vsync; the only mode every driver has
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = swapChain->handle;
    VkSwapchainKHR handle = VK_NULL_HANDLE;
    const VkResult created = m_Vk.vkCreateSwapchainKHR(m_Device, &createInfo, nullptr, &handle);
    // The old swapchain and its images go whether or not the new one came.
    SwapChainRelease(*swapChain);
    if (swapChain->handle != VK_NULL_HANDLE) {
        m_Vk.vkDestroySwapchainKHR(m_Device, swapChain->handle, nullptr);
        swapChain->handle = VK_NULL_HANDLE;
    }
    if (created != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: renderer: vkCreateSwapchainKHR failed (VkResult {})", static_cast<int>(created));
        return false;
    }
    swapChain->handle = handle;
    swapChain->format = chosen.format;
    swapChain->colorSpace = chosen.colorSpace;
    swapChain->extent = extent;

    if (!swapChain->renderPass) {
        const RenderPassAttachment attachment{FromVk(chosen.format), AttachmentLoadOp::Clear, AttachmentStoreOp::Store,
                                              TextureLayout::Undefined, TextureLayout::PresentSrc};
        swapChain->renderPass = RenderPassCreate({&attachment, kOneItem});
    }

    std::uint32_t count = 0;
    m_Vk.vkGetSwapchainImagesKHR(m_Device, handle, &count, nullptr);
    std::vector<VkImage> images(count);
    m_Vk.vkGetSwapchainImagesKHR(m_Device, handle, &count, images.data());
    for (VkImage image : images) {
        auto *texture = new Texture();
        texture->image = image;
        texture->format = chosen.format;
        texture->size = extent;
        VkImageViewCreateInfo viewInfo = VulkanStruct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = chosen.format;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, kFirstMip, kOneMip, kFirstLayer, kOneLayer};
        m_Vk.vkCreateImageView(m_Device, &viewInfo, nullptr, &texture->view);
        swapChain->images.push_back(texture);
        const DriverTextureId textureId{IdOf(texture)};
        swapChain->framebuffers.push_back(FramebufferCreate(swapChain->renderPass, {&textureId, kOneItem}, extent));
        swapChain->presentSemaphores.push_back(reinterpret_cast<VkSemaphore>(SemaphoreCreate().id));
    }
    m_Context.SurfaceSetNeedsResize(swapChain->surface, false);
    return true;
}

DriverFramebufferId VulkanDriver::SwapChainAcquireFramebuffer(DriverSwapChainId id, std::uint32_t frameIndex,
                                                              bool &resizeRequired) {
    SwapChain *swapChain = As<SwapChain>(id.id);
    if (swapChain->handle == VK_NULL_HANDLE || m_Context.SurfaceNeedsResize(swapChain->surface)) {
        resizeRequired = true;
        return {};
    }
    VkSemaphore semaphore = swapChain->acquireSemaphores[frameIndex % swapChain->acquireSemaphores.size()];
    const VkResult result =
        m_Vk.vkAcquireNextImageKHR(m_Device, swapChain->handle, kWaitForever, semaphore, VK_NULL_HANDLE, &swapChain->imageIndex);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        // The semaphore was not signaled: it stays usable.
        resizeRequired = true;
        return {};
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        RUNIC_LOG_ERROR("RUNIC: renderer: vkAcquireNextImageKHR failed (VkResult {})", static_cast<int>(result));
        return {};
    }
    m_PendingAcquireSemaphores.push_back(semaphore);
    return swapChain->framebuffers[swapChain->imageIndex];
}

DriverRenderPassId VulkanDriver::SwapChainRenderPass(DriverSwapChainId id) { return As<SwapChain>(id.id)->renderPass; }
DataFormat VulkanDriver::SwapChainFormat(DriverSwapChainId id) { return FromVk(As<SwapChain>(id.id)->format); }
Extent VulkanDriver::SwapChainExtent(DriverSwapChainId id) { return As<SwapChain>(id.id)->extent; }
std::uint32_t VulkanDriver::SwapChainImageCount(DriverSwapChainId id) {
    return static_cast<std::uint32_t>(As<SwapChain>(id.id)->images.size());
}

void VulkanDriver::SwapChainFree(DriverSwapChainId id) {
    SwapChain *swapChain = As<SwapChain>(id.id);
    SwapChainRelease(*swapChain);
    if (swapChain->handle != VK_NULL_HANDLE) {
        m_Vk.vkDestroySwapchainKHR(m_Device, swapChain->handle, nullptr);
    }
    if (swapChain->renderPass) {
        RenderPassFree(swapChain->renderPass);
    }
    for (VkSemaphore semaphore : swapChain->acquireSemaphores) {
        m_Vk.vkDestroySemaphore(m_Device, semaphore, nullptr);
    }
    delete swapChain;
}

// ---- commands ----

void VulkanDriver::CommandPipelineBarrier(DriverCommandBufferId buffer, PipelineStages srcStages,
                                          PipelineStages dstStages, std::span<const MemoryBarrier> memoryBarriers,
                                          std::span<const BufferBarrier> bufferBarriers,
                                          std::span<const TextureBarrier> textureBarriers) {
    std::vector<VkMemoryBarrier> memory;
    for (const MemoryBarrier &barrier : memoryBarriers) {
        VkMemoryBarrier vk = VulkanStruct<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        vk.srcAccessMask = ToVk(barrier.srcAccess);
        vk.dstAccessMask = ToVk(barrier.dstAccess);
        memory.push_back(vk);
    }
    std::vector<VkBufferMemoryBarrier> buffers;
    for (const BufferBarrier &barrier : bufferBarriers) {
        VkBufferMemoryBarrier vk = VulkanStruct<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
        vk.srcAccessMask = ToVk(barrier.srcAccess);
        vk.dstAccessMask = ToVk(barrier.dstAccess);
        vk.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk.buffer = As<Buffer>(barrier.buffer.id)->handle;
        vk.offset = barrier.offset;
        vk.size = barrier.size == kWholeBufferSize ? VK_WHOLE_SIZE : barrier.size;
        buffers.push_back(vk);
    }
    std::vector<VkImageMemoryBarrier> images;
    for (const TextureBarrier &barrier : textureBarriers) {
        VkImageMemoryBarrier vk = VulkanStruct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
        vk.srcAccessMask = ToVk(barrier.srcAccess);
        vk.dstAccessMask = ToVk(barrier.dstAccess);
        vk.oldLayout = ToVk(barrier.prevLayout);
        vk.newLayout = ToVk(barrier.nextLayout);
        vk.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vk.image = As<Texture>(barrier.texture.id)->image;
        // The whole image, every mipmap and layer (Stage A tracks whole textures, as the graph does).
        vk.subresourceRange = {AspectOf(barrier.depth), kFirstMip, VK_REMAINING_MIP_LEVELS, kFirstLayer,
                               VK_REMAINING_ARRAY_LAYERS};
        images.push_back(vk);
    }
    m_Vk.vkCmdPipelineBarrier(reinterpret_cast<VkCommandBuffer>(buffer.id), ToVk(srcStages), ToVk(dstStages), kNoFlags,
                              static_cast<std::uint32_t>(memory.size()), memory.data(),
                              static_cast<std::uint32_t>(buffers.size()), buffers.data(),
                              static_cast<std::uint32_t>(images.size()), images.data());
}

void VulkanDriver::CommandCopyBuffer(DriverCommandBufferId buffer, DriverBufferId src, DriverBufferId dst,
                                     const BufferCopyRegion &region) {
    const VkBufferCopy copy{region.srcOffset, region.dstOffset, region.size};
    m_Vk.vkCmdCopyBuffer(reinterpret_cast<VkCommandBuffer>(buffer.id), As<Buffer>(src.id)->handle,
                         As<Buffer>(dst.id)->handle, kOneItem, &copy);
}

void VulkanDriver::CommandCopyBufferToTexture(DriverCommandBufferId buffer, DriverBufferId src, DriverTextureId dst,
                                              TextureLayout dstLayout, const BufferTextureCopyRegion &region) {
    VkBufferImageCopy copy{};
    copy.bufferOffset = region.bufferOffset;
    copy.imageSubresource = {AspectOf(region.depth), kFirstMip, region.layer, kOneLayer};
    copy.imageExtent = {region.size.width, region.size.height, region.slices};
    m_Vk.vkCmdCopyBufferToImage(reinterpret_cast<VkCommandBuffer>(buffer.id), As<Buffer>(src.id)->handle,
                                As<Texture>(dst.id)->image, ToVk(dstLayout), kOneItem, &copy);
}

void VulkanDriver::CommandCopyTextureToBuffer(DriverCommandBufferId buffer, DriverTextureId src, TextureLayout srcLayout,
                                              DriverBufferId dst, const BufferTextureCopyRegion &region) {
    VkBufferImageCopy copy{};
    copy.bufferOffset = region.bufferOffset;
    copy.imageSubresource = {AspectOf(region.depth), kFirstMip, region.layer, kOneLayer};
    copy.imageExtent = {region.size.width, region.size.height, region.slices};
    m_Vk.vkCmdCopyImageToBuffer(reinterpret_cast<VkCommandBuffer>(buffer.id), As<Texture>(src.id)->image,
                                ToVk(srcLayout), As<Buffer>(dst.id)->handle, kOneItem, &copy);
}

void VulkanDriver::CommandBeginRenderPass(DriverCommandBufferId buffer, DriverRenderPassId pass,
                                          DriverFramebufferId framebuffer, const PixelRect &region,
                                          std::span<const ClearValue> clearValues) {
    std::vector<VkClearValue> clears;
    for (const ClearValue &value : clearValues) {
        VkClearValue clear{};
        if (value.depthAttachment) {
            clear.depthStencil.depth = value.depth;
        } else {
            std::memcpy(clear.color.float32, &value.color, sizeof(clear.color.float32));
        }
        clears.push_back(clear);
    }
    VkRenderPassBeginInfo beginInfo = VulkanStruct<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    beginInfo.renderPass = reinterpret_cast<VkRenderPass>(pass.id);
    beginInfo.framebuffer = As<Framebuffer>(framebuffer.id)->handle;
    beginInfo.renderArea = ToVkRect(region);
    beginInfo.clearValueCount = static_cast<std::uint32_t>(clears.size());
    beginInfo.pClearValues = clears.data();
    m_Vk.vkCmdBeginRenderPass(reinterpret_cast<VkCommandBuffer>(buffer.id), &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
}

void VulkanDriver::CommandEndRenderPass(DriverCommandBufferId buffer) {
    m_Vk.vkCmdEndRenderPass(reinterpret_cast<VkCommandBuffer>(buffer.id));
}

void VulkanDriver::CommandSetViewport(DriverCommandBufferId buffer, const PixelRect &rect) {
    const VkViewport viewport{static_cast<float>(rect.x), static_cast<float>(rect.y),
                              static_cast<float>(rect.size.width), static_cast<float>(rect.size.height),
                              kMinDepth, kMaxDepth};
    m_Vk.vkCmdSetViewport(reinterpret_cast<VkCommandBuffer>(buffer.id), kFirstViewport, kOneViewport, &viewport);
}

void VulkanDriver::CommandSetScissor(DriverCommandBufferId buffer, const PixelRect &rect) {
    const VkRect2D scissor = ToVkRect(rect);
    m_Vk.vkCmdSetScissor(reinterpret_cast<VkCommandBuffer>(buffer.id), kFirstViewport, kOneViewport, &scissor);
}

void VulkanDriver::CommandBindRenderPipeline(DriverCommandBufferId buffer, DriverPipelineId pipeline) {
    m_Vk.vkCmdBindPipeline(reinterpret_cast<VkCommandBuffer>(buffer.id), VK_PIPELINE_BIND_POINT_GRAPHICS,
                           As<Pipeline>(pipeline.id)->handle);
}

void VulkanDriver::CommandBindComputePipeline(DriverCommandBufferId buffer, DriverPipelineId pipeline) {
    m_Vk.vkCmdBindPipeline(reinterpret_cast<VkCommandBuffer>(buffer.id), VK_PIPELINE_BIND_POINT_COMPUTE,
                           As<Pipeline>(pipeline.id)->handle);
}

void VulkanDriver::CommandBindUniformSet(DriverCommandBufferId buffer, DriverUniformSetId set, DriverShaderId shader,
                                         std::uint32_t setIndex, bool compute) {
    const VkDescriptorSet handle = As<UniformSet>(set.id)->set;
    m_Vk.vkCmdBindDescriptorSets(reinterpret_cast<VkCommandBuffer>(buffer.id),
                                 compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS,
                                 As<Shader>(shader.id)->layout, setIndex, kOneItem, &handle, kNoDynamicOffsets, nullptr);
}

void VulkanDriver::CommandBindVertexBuffer(DriverCommandBufferId buffer, DriverBufferId vertices, std::uint64_t offset) {
    const VkBuffer handle = As<Buffer>(vertices.id)->handle;
    const VkDeviceSize vkOffset = offset;
    m_Vk.vkCmdBindVertexBuffers(reinterpret_cast<VkCommandBuffer>(buffer.id), kVertexBinding, kSingleBinding, &handle,
                                &vkOffset);
}

void VulkanDriver::CommandBindVertexBuffers(DriverCommandBufferId buffer, std::span<const DriverBufferId> vertices,
                                            std::span<const std::uint64_t> offsets) {
    std::vector<VkBuffer> handles;
    std::vector<VkDeviceSize> vkOffsets;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        handles.push_back(As<Buffer>(vertices[i].id)->handle);
        vkOffsets.push_back(i < offsets.size() ? offsets[i] : kFromStart);
    }
    m_Vk.vkCmdBindVertexBuffers(reinterpret_cast<VkCommandBuffer>(buffer.id), kVertexBinding,
                                static_cast<std::uint32_t>(handles.size()), handles.data(), vkOffsets.data());
}

void VulkanDriver::CommandBindIndexBuffer(DriverCommandBufferId buffer, DriverBufferId indices, IndexFormat format,
                                          std::uint64_t offset) {
    m_Vk.vkCmdBindIndexBuffer(reinterpret_cast<VkCommandBuffer>(buffer.id), As<Buffer>(indices.id)->handle, offset,
                              format == IndexFormat::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
}

void VulkanDriver::CommandDrawIndexed(DriverCommandBufferId buffer, std::uint32_t indexCount,
                                      std::uint32_t instanceCount, std::uint32_t firstIndex) {
    constexpr std::int32_t kNoVertexOffset = 0;
    m_Vk.vkCmdDrawIndexed(reinterpret_cast<VkCommandBuffer>(buffer.id), indexCount, instanceCount, firstIndex,
                          kNoVertexOffset, kFirstInstance);
}

void VulkanDriver::CommandSetDepthBias(DriverCommandBufferId buffer, float constantFactor, float slopeFactor) {
    constexpr float kNoBiasClamp = 0.0f;
    m_Vk.vkCmdSetDepthBias(reinterpret_cast<VkCommandBuffer>(buffer.id), constantFactor, kNoBiasClamp, slopeFactor);
}

void VulkanDriver::CommandPushConstants(DriverCommandBufferId buffer, DriverShaderId shaderId,
                                        std::span<const std::byte> data) {
    const Shader *shader = As<Shader>(shaderId.id);
    m_Vk.vkCmdPushConstants(reinterpret_cast<VkCommandBuffer>(buffer.id), shader->layout, shader->pushConstantStages, kPushConstantsStart,
                            static_cast<std::uint32_t>(data.size()), data.data());
}

void VulkanDriver::CommandDraw(DriverCommandBufferId buffer, std::uint32_t vertexCount, std::uint32_t instanceCount) {
    m_Vk.vkCmdDraw(reinterpret_cast<VkCommandBuffer>(buffer.id), vertexCount, instanceCount, kFirstVertex, kFirstInstance);
}

void VulkanDriver::CommandDispatch(DriverCommandBufferId buffer, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    m_Vk.vkCmdDispatch(reinterpret_cast<VkCommandBuffer>(buffer.id), x, y, z);
}

void VulkanDriver::CommandBeginLabel(DriverCommandBufferId buffer, std::string_view name, const LabelColor &color) {
    if (!m_Context.DebugUtilsEnabled()) {
        return;
    }
    const std::string text(name);
    VkDebugUtilsLabelEXT label = VulkanStruct<VkDebugUtilsLabelEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT);
    label.pLabelName = text.c_str();
    std::memcpy(label.color, &color, sizeof(label.color));
    vkCmdBeginDebugUtilsLabelEXT(reinterpret_cast<VkCommandBuffer>(buffer.id), &label);
}

void VulkanDriver::CommandEndLabel(DriverCommandBufferId buffer) {
    if (m_Context.DebugUtilsEnabled()) {
        vkCmdEndDebugUtilsLabelEXT(reinterpret_cast<VkCommandBuffer>(buffer.id));
    }
}

// ---- names ----

void VulkanDriver::NameHandle(VkObjectType type, std::uint64_t handle, std::string_view name) {
    if (!m_Context.DebugUtilsEnabled() || name.empty()) {
        return;
    }
    const std::string text(name);
    VkDebugUtilsObjectNameInfoEXT info = VulkanStruct<VkDebugUtilsObjectNameInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT);
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = text.c_str();
    vkSetDebugUtilsObjectNameEXT(m_Device, &info);
}

void VulkanDriver::SetObjectName(ObjectKind kind, std::uint64_t driverId, std::string_view name) {
    switch (kind) {
    case ObjectKind::Buffer: NameHandle(VK_OBJECT_TYPE_BUFFER, HandleId(As<Buffer>(driverId)->handle), name); break;
    case ObjectKind::Texture: {
        const Texture *texture = As<Texture>(driverId);
        NameHandle(VK_OBJECT_TYPE_IMAGE, HandleId(texture->image), name);
        NameHandle(VK_OBJECT_TYPE_IMAGE_VIEW, HandleId(texture->view), name);
    } break;
    case ObjectKind::Shader: {
        const Shader *shader = As<Shader>(driverId);
        for (VkShaderModule module : shader->modules) {
            NameHandle(VK_OBJECT_TYPE_SHADER_MODULE, HandleId(module), name);
        }
        NameHandle(VK_OBJECT_TYPE_PIPELINE_LAYOUT, HandleId(shader->layout), name);
    } break;
    case ObjectKind::UniformSet:
        NameHandle(VK_OBJECT_TYPE_DESCRIPTOR_SET, HandleId(As<UniformSet>(driverId)->set), name);
        break;
    case ObjectKind::Pipeline: NameHandle(VK_OBJECT_TYPE_PIPELINE, HandleId(As<Pipeline>(driverId)->handle), name); break;
    case ObjectKind::RenderPass: NameHandle(VK_OBJECT_TYPE_RENDER_PASS, driverId, name); break;
    case ObjectKind::Framebuffer:
        NameHandle(VK_OBJECT_TYPE_FRAMEBUFFER, HandleId(As<Framebuffer>(driverId)->handle), name);
        break;
    case ObjectKind::Sampler:
        NameHandle(VK_OBJECT_TYPE_SAMPLER, HandleId(As<Sampler>(driverId)->handle), name);
        break;
    }
}

// ---- the pipeline cache ----

namespace {

PipelineCacheHeader CurrentCacheHeader(const VkPhysicalDeviceProperties &properties) {
    PipelineCacheHeader header;
    std::memset(&header, 0, sizeof(header)); // the padding too: the header is written as bytes
    header.magic = kPipelineCacheMagic;
    header.vendorId = properties.vendorID;
    header.deviceId = properties.deviceID;
    header.driverVersion = properties.driverVersion;
    std::memcpy(header.uuid, properties.pipelineCacheUUID, VK_UUID_SIZE);
    header.driverAbi = kDriverAbi;
    return header;
}

std::uint64_t HashCacheData(std::span<const std::byte> data) {
    return Hash64(std::string_view(reinterpret_cast<const char *>(data.data()), data.size()));
}

} // namespace

std::uint64_t VulkanDriver::PipelineCacheCreate(std::span<const std::byte> data) {
    const PipelineCacheHeader current = CurrentCacheHeader(m_Properties);
    std::span<const std::byte> cacheData;
    if (data.size() > sizeof(PipelineCacheHeader)) {
        PipelineCacheHeader loaded;
        std::memcpy(&loaded, data.data(), sizeof(loaded));
        const std::span<const std::byte> loadedData = data.subspan(sizeof(PipelineCacheHeader));
        if (loaded.magic == current.magic && loaded.dataSize == loadedData.size() &&
            loaded.dataHash == HashCacheData(loadedData) && loaded.vendorId == current.vendorId &&
            loaded.deviceId == current.deviceId && loaded.driverVersion == current.driverVersion &&
            std::memcmp(loaded.uuid, current.uuid, VK_UUID_SIZE) == 0 && loaded.driverAbi == current.driverAbi) {
            cacheData = loadedData;
        } else {
            RUNIC_LOG_INFO("RUNIC: renderer: the pipeline cache is from another GPU or driver, or broken; starting empty");
        }
    } else if (!data.empty()) {
        RUNIC_LOG_INFO("RUNIC: renderer: the pipeline cache is too short; starting empty");
    }

    VkPipelineCacheCreateInfo info = VulkanStruct<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
    info.initialDataSize = cacheData.size();
    info.pInitialData = cacheData.data();
    if (m_Vk.vkCreatePipelineCache(m_Device, &info, nullptr, &m_PipelineCache) != VK_SUCCESS) {
        m_PipelineCache = VK_NULL_HANDLE;
        RUNIC_LOG_WARNING("RUNIC: renderer: vkCreatePipelineCache failed; pipelines are built without a cache");
        return kNoCacheDataUsed;
    }
    NameHandle(VK_OBJECT_TYPE_PIPELINE_CACHE, reinterpret_cast<std::uint64_t>(m_PipelineCache), kPipelineCacheName);
    return cacheData.size();
}

std::vector<std::byte> VulkanDriver::PipelineCacheSerialize() {
    if (m_PipelineCache == VK_NULL_HANDLE) {
        return {};
    }
    std::size_t size = 0;
    if (m_Vk.vkGetPipelineCacheData(m_Device, m_PipelineCache, &size, nullptr) != VK_SUCCESS) {
        return {};
    }
    std::vector<std::byte> buffer(sizeof(PipelineCacheHeader) + size);
    const VkResult result =
        m_Vk.vkGetPipelineCacheData(m_Device, m_PipelineCache, &size, buffer.data() + sizeof(PipelineCacheHeader));
    // Incomplete is fine: the cache may have grown since its size was asked (Godot's note).
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return {};
    }
    buffer.resize(sizeof(PipelineCacheHeader) + size);
    PipelineCacheHeader header = CurrentCacheHeader(m_Properties);
    header.dataSize = static_cast<std::uint32_t>(size);
    header.dataHash = HashCacheData(std::span<const std::byte>(buffer).subspan(sizeof(PipelineCacheHeader)));
    std::memcpy(buffer.data(), &header, sizeof(header));
    return buffer;
}

} // namespace Runic::Renderer::Detail
