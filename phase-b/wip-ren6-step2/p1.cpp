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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_device_driver_vulkan.cpp; rewritten in Runic types.

#include "Drivers/Vulkan/VulkanDriver.hpp"

#include "Assert.hpp"
#include "Drivers/Vulkan/VulkanHooks.hpp"
#include "Log.hpp"

#include <smolv.h>
#include <vulkan/vk_enum_string_helper.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <format>
#include <limits>
#include <string>

namespace Runic::Renderer::Detail {

namespace {

// Godot disables ray tracing only on macOS and iOS (MoltenVK); Runic builds neither.
constexpr bool kVulkanRaytracingEnabled = true;

// Print every native command the driver records (Godot's PRINT_NATIVE_COMMANDS).
constexpr bool kPrintNativeCommands = false;

// Enable the use of re-spirv for optimizing shaders after applying specialization constants.
constexpr bool kRespvEnabled = true;

// Only enable function inlining for re-spirv when dealing with a shader that uses specialization constants.
constexpr bool kRespvOnlyInlineShadersWithSpecConstants = true;

// Print additional information about every shader optimized with re-spirv.
constexpr bool kRespvVerbose = false;

// Disable dead code elimination when using re-spirv.
constexpr bool kRespvDontRemoveDeadCode = false;

// Godot keeps the breadcrumb buffer in debug and dev builds; Runic keeps it in every build.
constexpr std::uint32_t kBreadcrumbBufferEntries = 512u;

constexpr std::uint32_t kMaxDynamicBuffers = 8u; // Minimum guaranteed by Vulkan.

// Godot's project setting rendering/rendering_device/vulkan/max_descriptors_per_pool, at its default.
constexpr std::uint32_t kMaxDescriptorsPerPool = 64;

// Godot's ARRAY_SIZE.
template <class T, std::size_t N> constexpr std::uint32_t ArraySize(const T (&)[N]) {
    return static_cast<std::uint32_t>(N);
}

template <class T> T *As(std::uint64_t id) { return reinterpret_cast<T *>(id); }
template <class T> std::uint64_t IdOf(T *object) { return reinterpret_cast<std::uint64_t>(object); }
template <class T> std::uint64_t HandleId(T handle) { return reinterpret_cast<std::uint64_t>(handle); }
template <class T> T HandleOf(std::uint64_t id) { return reinterpret_cast<T>(id); }

template <class E> constexpr std::underlying_type_t<E> Raw(E value) {
    return static_cast<std::underlying_type_t<E>>(value);
}
template <class E> constexpr bool HasFlag(E value, E flag) { return (Raw(value) & Raw(flag)) != 0; }
template <class E> constexpr E ClearFlag(E value, E flag) { return static_cast<E>(Raw(value) & ~Raw(flag)); }

// Godot's PowerVR Rogue workaround: shader modules and pipelines are created one at a time.
class PowervrRogueShaderCrashWorkaroundLock {
  public:
    explicit PowervrRogueShaderCrashWorkaroundLock(std::mutex *mutex) : m_Mutex(mutex) {
        if (m_Mutex != nullptr) {
            m_Mutex->lock();
        }
    }
    ~PowervrRogueShaderCrashWorkaroundLock() {
        if (m_Mutex != nullptr) {
            m_Mutex->unlock();
        }
    }
    PowervrRogueShaderCrashWorkaroundLock(const PowervrRogueShaderCrashWorkaroundLock &) = delete;
    PowervrRogueShaderCrashWorkaroundLock &operator=(const PowervrRogueShaderCrashWorkaroundLock &) = delete;

  private:
    std::mutex *m_Mutex;
};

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

constexpr VkFormat RdToVkFormat(DataFormat format) {
    const auto index = static_cast<std::size_t>(format);
    return index < kDataFormatCount ? kRdToVkFormat[index] : VK_FORMAT_UNDEFINED;
}

constexpr std::array<VkImageLayout, kTextureLayoutCount> kRdToVkLayout = {
    VK_IMAGE_LAYOUT_UNDEFINED,                                    // TextureLayout::Undefined
    VK_IMAGE_LAYOUT_GENERAL,                                      // TextureLayout::General
    VK_IMAGE_LAYOUT_GENERAL,                                      // TextureLayout::StorageOptimal
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,                     // TextureLayout::ColorAttachmentOptimal
    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,             // TextureLayout::DepthStencilAttachmentOptimal
    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,              // TextureLayout::DepthStencilReadOnlyOptimal
    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,                     // TextureLayout::ShaderReadOnlyOptimal
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,                         // TextureLayout::CopySrcOptimal
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,                         // TextureLayout::CopyDstOptimal
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,                         // TextureLayout::ResolveSrcOptimal
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,                         // TextureLayout::ResolveDstOptimal
    VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR, // TextureLayout::FragmentShadingRateAttachmentOptimal
    VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT,             // TextureLayout::FragmentDensityMapAttachmentOptimal
};

constexpr VkImageLayout RdToVkLayout(TextureLayout layout) { return kRdToVkLayout[static_cast<std::size_t>(layout)]; }

VkPipelineStageFlags RdToVkPipelineStages(PipelineStages stages) {
    VkPipelineStageFlags vkFlags = 0;
    if (HasFlag(stages, PipelineStages::Copy) || HasFlag(stages, PipelineStages::Resolve)) {
        // Transfer has been split into copy and resolve bits. Clear them and merge them into one bit.
        vkFlags |= VK_PIPELINE_STAGE_TRANSFER_BIT;
        stages = ClearFlag(stages, PipelineStages::Copy);
        stages = ClearFlag(stages, PipelineStages::Resolve);
    }

    if (HasFlag(stages, PipelineStages::ClearStorage)) {
        // Vulkan should never use this as API_TRAIT_CLEAR_RESOURCES_WITH_VIEWS is not specified.
        // Therefore, storage is never cleared with an explicit command.
        stages = ClearFlag(stages, PipelineStages::ClearStorage);
    }

    // The rest of the flags have compatible numeric values with Vulkan.
    return VkPipelineStageFlags(Raw(stages)) | vkFlags;
}

VkAccessFlags RdToVkAccessFlags(BarrierAccess access) {
    VkAccessFlags vkFlags = 0;
    if (HasFlag(access, BarrierAccess::CopyRead) || HasFlag(access, BarrierAccess::ResolveRead)) {
        vkFlags |= VK_ACCESS_TRANSFER_READ_BIT;
        access = ClearFlag(access, BarrierAccess::CopyRead);
        access = ClearFlag(access, BarrierAccess::ResolveRead);
    }

    if (HasFlag(access, BarrierAccess::CopyWrite) || HasFlag(access, BarrierAccess::ResolveWrite)) {
        vkFlags |= VK_ACCESS_TRANSFER_WRITE_BIT;
        access = ClearFlag(access, BarrierAccess::CopyWrite);
        access = ClearFlag(access, BarrierAccess::ResolveWrite);
    }

    if (HasFlag(access, BarrierAccess::StorageClear)) {
        // Vulkan should never use this as API_TRAIT_CLEAR_RESOURCES_WITH_VIEWS is not specified.
        // Therefore, storage is never cleared with an explicit command.
        access = ClearFlag(access, BarrierAccess::StorageClear);
    }

    // The rest of the flags have compatible numeric values with Vulkan.
    return VkAccessFlags(Raw(access)) | vkFlags;
}

// CompareOp == VkCompareOp.
static_assert(Raw(CompareOp::Never) == VK_COMPARE_OP_NEVER);
static_assert(Raw(CompareOp::Less) == VK_COMPARE_OP_LESS);
static_assert(Raw(CompareOp::Equal) == VK_COMPARE_OP_EQUAL);
static_assert(Raw(CompareOp::LessOrEqual) == VK_COMPARE_OP_LESS_OR_EQUAL);
static_assert(Raw(CompareOp::Greater) == VK_COMPARE_OP_GREATER);
static_assert(Raw(CompareOp::NotEqual) == VK_COMPARE_OP_NOT_EQUAL);
static_assert(Raw(CompareOp::GreaterOrEqual) == VK_COMPARE_OP_GREATER_OR_EQUAL);
static_assert(Raw(CompareOp::Always) == VK_COMPARE_OP_ALWAYS);

static_assert(sizeof(PixelRect) == sizeof(VkRect2D));

} // namespace

std::uint32_t VulkanDriver::SubgroupCapabilities::SupportedStagesFlagsRd() const {
    std::uint32_t flags = 0;

    if (supportedStages & VK_SHADER_STAGE_VERTEX_BIT) {
        flags += Raw(ShaderStages::Vertex);
    }
    if (supportedStages & VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT) {
        flags += Raw(ShaderStages::TesselationControl);
    }
    if (supportedStages & VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT) {
        flags += Raw(ShaderStages::TesselationEvaluation);
    }
    if (supportedStages & VK_SHADER_STAGE_GEOMETRY_BIT) {
        // FIXME: Add shader stage geometry bit.
    }
    if (supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) {
        flags += Raw(ShaderStages::Fragment);
    }
    if (supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) {
        flags += Raw(ShaderStages::Compute);
    }
    if (supportedStages & VK_SHADER_STAGE_RAYGEN_BIT_KHR) {
        flags += Raw(ShaderStages::Raygen);
    }
    if (supportedStages & VK_SHADER_STAGE_ANY_HIT_BIT_KHR) {
        flags += Raw(ShaderStages::AnyHit);
    }
    if (supportedStages & VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR) {
        flags += Raw(ShaderStages::ClosestHit);
    }
    if (supportedStages & VK_SHADER_STAGE_MISS_BIT_KHR) {
        flags += Raw(ShaderStages::Miss);
    }
    if (supportedStages & VK_SHADER_STAGE_INTERSECTION_BIT_KHR) {
        flags += Raw(ShaderStages::Intersection);
    }

    return flags;
}

namespace {
// The text after the first ", " of a description (Godot's substr(2)).
constexpr std::size_t kDescriptionSeparatorLength = 2;
std::string WithoutFirstSeparator(const std::string &text) {
    return text.size() < kDescriptionSeparatorLength ? std::string() : text.substr(kDescriptionSeparatorLength);
}
} // namespace

std::string VulkanDriver::SubgroupCapabilities::SupportedStagesDesc() const {
    std::string res;

    if (supportedStages & VK_SHADER_STAGE_VERTEX_BIT) {
        res += ", STAGE_VERTEX";
    }
    if (supportedStages & VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT) {
        res += ", STAGE_TESSELLATION_CONTROL";
    }
    if (supportedStages & VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT) {
        res += ", STAGE_TESSELLATION_EVALUATION";
    }
    if (supportedStages & VK_SHADER_STAGE_GEOMETRY_BIT) {
        res += ", STAGE_GEOMETRY";
    }
    if (supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) {
        res += ", STAGE_FRAGMENT";
    }
    if (supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) {
        res += ", STAGE_COMPUTE";
    }

    if (supportedStages & VK_SHADER_STAGE_RAYGEN_BIT_KHR) {
        res += ", STAGE_RAYGEN_KHR";
    }
    if (supportedStages & VK_SHADER_STAGE_ANY_HIT_BIT_KHR) {
        res += ", STAGE_ANY_HIT_KHR";
    }
    if (supportedStages & VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR) {
        res += ", STAGE_CLOSEST_HIT_KHR";
    }
    if (supportedStages & VK_SHADER_STAGE_MISS_BIT_KHR) {
        res += ", STAGE_MISS_KHR";
    }
    if (supportedStages & VK_SHADER_STAGE_INTERSECTION_BIT_KHR) {
        res += ", STAGE_INTERSECTION_KHR";
    }
    if (supportedStages & VK_SHADER_STAGE_CALLABLE_BIT_KHR) {
        res += ", STAGE_CALLABLE_KHR";
    }
    if (supportedStages & VK_SHADER_STAGE_TASK_BIT_NV) {
        res += ", STAGE_TASK_NV";
    }
    if (supportedStages & VK_SHADER_STAGE_MESH_BIT_NV) {
        res += ", STAGE_MESH_NV";
    }

    return WithoutFirstSeparator(res); // Remove first ", ".
}

std::uint32_t VulkanDriver::SubgroupCapabilities::SupportedOperationsFlagsRd() const {
    std::uint32_t flags = 0;

    if (supportedOperations & VK_SUBGROUP_FEATURE_BASIC_BIT) {
        flags += Raw(SubgroupOperations::Basic);
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_VOTE_BIT) {
        flags += Raw(SubgroupOperations::Vote);
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_ARITHMETIC_BIT) {
        flags += Raw(SubgroupOperations::Arithmetic);
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_BALLOT_BIT) {
        flags += Raw(SubgroupOperations::Ballot);
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_SHUFFLE_BIT) {
        flags += Raw(SubgroupOperations::Shuffle);
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT) {
        flags += Raw(SubgroupOperations::ShuffleRelative);
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_CLUSTERED_BIT) {
        flags += Raw(SubgroupOperations::Clustered);
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_QUAD_BIT) {
        flags += Raw(SubgroupOperations::Quad);
    }

    return flags;
}

std::string VulkanDriver::SubgroupCapabilities::SupportedOperationsDesc() const {
    std::string res;

    if (supportedOperations & VK_SUBGROUP_FEATURE_BASIC_BIT) {
        res += ", FEATURE_BASIC";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_VOTE_BIT) {
        res += ", FEATURE_VOTE";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_ARITHMETIC_BIT) {
        res += ", FEATURE_ARITHMETIC";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_BALLOT_BIT) {
        res += ", FEATURE_BALLOT";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_SHUFFLE_BIT) {
        res += ", FEATURE_SHUFFLE";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT) {
        res += ", FEATURE_SHUFFLE_RELATIVE";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_CLUSTERED_BIT) {
        res += ", FEATURE_CLUSTERED";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_QUAD_BIT) {
        res += ", FEATURE_QUAD";
    }
    if (supportedOperations & VK_SUBGROUP_FEATURE_PARTITIONED_BIT_NV) {
        res += ", FEATURE_PARTITIONED_NV";
    }

    return WithoutFirstSeparator(res); // Remove first ", ".
}
