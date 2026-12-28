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
#include "Drivers/Vulkan/VulkanHooks.hpp"
#include "Log.hpp"
#include "Time.hpp"

#include <smolv.h>
#include <vulkan/vk_enum_string_helper.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <format>
#include <fstream>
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

// Record numerous statistics about pipeline creation such as time and shader sizes. When combined with enabling
// and disabling re-spirv, this can be used to measure its effects (Godot's RECORD_PIPELINE_STATISTICS).
constexpr bool kRecordPipelineStatistics = false;
constexpr std::string_view kRecordPipelineStatisticsPath = "./pipelines.csv";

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

// Godot's OS::get_ticks_usec: microseconds on the monotonic clock (only differences are used).
std::uint64_t TicksUsec() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(Core::MonotonicNow().time_since_epoch()).count());
}

// Godot's FileAccess::store_csv_line with its default delimiter: a value holding a quote, the delimiter or a new
// line is quoted, its quotes doubled.
constexpr char kCsvDelimiter = ',';
constexpr char kCsvQuote = '"';
constexpr char kCsvNewLine = '\n';
void StoreCsvLine(std::ofstream &file, const std::vector<std::string> &values) {
    std::string line;
    for (std::size_t i = 0; i < values.size(); ++i) {
        std::string value = values[i];
        if (value.find(kCsvQuote) != std::string::npos || value.find(kCsvDelimiter) != std::string::npos ||
            value.find(kCsvNewLine) != std::string::npos) {
            std::string quoted(1, kCsvQuote);
            for (char c : value) {
                quoted += c;
                if (c == kCsvQuote) {
                    quoted += kCsvQuote;
                }
            }
            quoted += kCsvQuote;
            value = quoted;
        }
        if (i < values.size() - 1) {
            value += kCsvDelimiter;
        }
        line += value;
    }
    file << line << kCsvNewLine;
}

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

static_assert(sizeof(Math::Rect2i) == sizeof(VkRect2D));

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
/*****************/
/**** GENERIC ****/
/*****************/

void VulkanDriver::RegisterRequestedDeviceExtension(const std::string &extensionName, bool required) {
    if (DeviceExtensionRequested(extensionName)) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: device extension {} requested twice", extensionName);
        return;
    }
    m_RequestedDeviceExtensions.emplace_back(extensionName, required);
}

bool VulkanDriver::DeviceExtensionRequested(const std::string &extensionName) const {
    return std::any_of(m_RequestedDeviceExtensions.begin(), m_RequestedDeviceExtensions.end(),
                       [&](const auto &requested) { return requested.first == extensionName; });
}

bool VulkanDriver::DeviceExtensionEnabled(const char *extensionName) const {
    return m_EnabledDeviceExtensionNames.contains(extensionName);
}

namespace {
constexpr bool kRequired = true;
constexpr bool kOptional = false;
} // namespace

Core::Result<void> VulkanDriver::InitializeDeviceExtensions() {
    m_EnabledDeviceExtensionNames.clear();

    // Runic: a device without surfaces (no window, as the tests' and the tools') presents nothing, and the swap chain
    // extension needs VK_KHR_surface.
    if (m_ContextDriver->SurfacesEnabled()) {
        RegisterRequestedDeviceExtension(VK_KHR_SWAPCHAIN_EXTENSION_NAME, kRequired);
    }
    RegisterRequestedDeviceExtension(VK_KHR_MULTIVIEW_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_FRAGMENT_DENSITY_MAP_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_STORAGE_BUFFER_STORAGE_CLASS_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_16BIT_STORAGE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_MAINTENANCE_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_ASTC_DECODE_MODE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_TEXTURE_COMPRESSION_ASTC_HDR_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_NV_RAY_TRACING_VALIDATION_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_RAY_QUERY_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_SPIRV_1_4_EXTENSION_NAME, kOptional);

    // We don't actually use this extension, but some runtime components on some platforms
    // can and will fill the validation layers with useless info otherwise if not enabled.
    RegisterRequestedDeviceExtension(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, kOptional);

    if (m_ContextDriver->GenerateSpirvDebugInfoEnabled()) {
        RegisterRequestedDeviceExtension(VK_KHR_SHADER_NON_SEMANTIC_INFO_EXTENSION_NAME, kRequired);
    }

    if (m_ContextDriver->ExtraGpuMemoryTrackingEnabled()) {
        RegisterRequestedDeviceExtension(VK_EXT_DEVICE_MEMORY_REPORT_EXTENSION_NAME, kOptional);
    }
    RegisterRequestedDeviceExtension(VK_EXT_DEVICE_FAULT_EXTENSION_NAME, kOptional);

    {
        // Debug marker extensions.
        // Should be last element in the array.
        // Godot asks for them in dev builds or with --verbose; Runic always does.
        constexpr bool kWantDebugMarkers = true;
        if (kWantDebugMarkers) {
            RegisterRequestedDeviceExtension(VK_EXT_DEBUG_MARKER_EXTENSION_NAME, kOptional);
        }
    }

    RegisterRequestedDeviceExtension(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME, kOptional);

    std::uint32_t deviceExtensionCount = 0;
    VkResult err = vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &deviceExtensionCount, nullptr);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan device extension count (VkResult error {}).", Raw(err)));
    }
    if (deviceExtensionCount == 0) {
        return Core::Fail("Couldn't find any Vulkan device extensions. Do you have a compatible Vulkan installable "
                          "client driver (ICD) installed?");
    }

    std::vector<VkExtensionProperties> deviceExtensions(deviceExtensionCount);
    err =
        vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &deviceExtensionCount, deviceExtensions.data());
    if (err != VK_SUCCESS) {
        return Core::Fail(
            std::format("Couldn't get Vulkan device extension properties (VkResult error {}).", Raw(err)));
    }

    for (std::uint32_t i = 0; i < deviceExtensionCount; i++) {
        RUNIC_LOG_TRACE("RUNIC: vulkan: found device extension {}", deviceExtensions[i].extensionName);
    }

    // Enable all extensions that are supported and requested.
    for (std::uint32_t i = 0; i < deviceExtensionCount; i++) {
        const std::string extensionName(deviceExtensions[i].extensionName);
        if (DeviceExtensionRequested(extensionName)) {
            m_EnabledDeviceExtensionNames.insert(extensionName);
        }
    }

    // Now check our requested extensions.
    for (const auto &[extensionName, required] : m_RequestedDeviceExtensions) {
        if (!m_EnabledDeviceExtensionNames.contains(extensionName)) {
            if (required) {
                return Core::Fail("Required Vulkan device extension " + extensionName + " not found.");
            }
            RUNIC_LOG_DEBUG("RUNIC: vulkan: optional device extension {} not found", extensionName);
        }
    }

    return {};
}

namespace {
// Adreno device IDs: the 5xx family is [0x5000000, 0x6000000), the 6xx family starts at 0x6000000.
constexpr std::uint32_t kAdreno5xxFirstDeviceId = 0x5000000;
constexpr std::uint32_t kAdreno6xxFirstDeviceId = 0x6000000;
constexpr std::uint32_t kAdreno660DeviceId = 0x6060001;
constexpr std::uint32_t kAdrenoComputeAfterDrawFixedDriver = VK_MAKE_VERSION(512, 503, 0);
constexpr std::uint32_t kAdrenoResetDescriptorPoolBrokenDriverBegin = VK_MAKE_VERSION(512u, 597u, 0u);
constexpr std::uint32_t kAdrenoResetDescriptorPoolFixedDriverBegin = VK_MAKE_VERSION(512u, 671u, 0u);
constexpr const char *kTurnipDeviceName = "Turnip";
constexpr const char *kAdrenoUbershaderCrashCompiler = "Compiler Version: EV031.32.02.";
constexpr const char *kPowervrRogueDeviceName = "Rogue";
constexpr const char *kPowervrBxm8256DeviceName = "BXM-8-256";
} // namespace

void VulkanDriver::CheckDriverWorkarounds(const VkPhysicalDeviceProperties &deviceProperties,
                                          const VkPhysicalDeviceDriverPropertiesKHR *driverProperties) {
    // Workaround a driver bug on Adreno 5XX GPUs that causes a crash when
    // there are empty descriptor set layouts placed between non-empty ones.
    m_Adreno5xxEmptyDescriptorSetLayoutWorkaround = deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
                                                    deviceProperties.deviceID >= kAdreno5xxFirstDeviceId &&
                                                    deviceProperties.deviceID < kAdreno6xxFirstDeviceId;

    // Workaround for the Adreno 6XX family of devices.
    //
    // There's a known issue with the Vulkan driver in this family of devices where it'll crash if a dynamic state for
    // drawing is used in a command buffer before a dispatch call is issued. As both dynamic scissor and viewport are
    // basic requirements for the engine to not bake this state into the PSO, the only known way to fix this issue is
    // to reset the command buffer entirely.
    //
    // As the render graph has no built in limitations of whether it'll issue compute work before anything needs to
    // draw on the frame, and there's no guarantee that compute work will never be dependent on rasterization in the
    // future, this workaround will end recording on the current command buffer any time a compute list is encountered
    // after a draw list was executed. A new command buffer will be created afterwards and the appropriate
    // synchronization primitives will be inserted.
    //
    // Executing this workaround has the added cost of synchronization between all the command buffers that are
    // created as well as all the individual submissions. This performance hit is accepted for the sake of being able
    // to support these devices without limiting the design of the renderer.
    //
    // This bug was fixed in driver version 512.503.0, so we only enabled it on devices older than this.
    //
    m_DriverWorkarounds.avoidComputeAfterDraw = deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
                                                deviceProperties.deviceID >= kAdreno6xxFirstDeviceId && // Adreno 6xx
                                                deviceProperties.driverVersion < kAdrenoComputeAfterDrawFixedDriver &&
                                                std::strstr(deviceProperties.deviceName, kTurnipDeviceName) == nullptr;

    // Don't print pipeline compilation errors on Adreno 660, as they are expected to happen on this device with
    // ubershaders. Unhandled error cases will still pop up elsewhere in RD. (eg. when attempting to bind an invalid
    // pipeline.)
    m_DriverWorkarounds.dontPrintOnRenderPipelineCreationFailure =
        deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
        deviceProperties.deviceID == kAdreno660DeviceId && // Adreno 660
        std::strstr(deviceProperties.deviceName, kTurnipDeviceName) == nullptr;

    // Workaround a driver bug on Adreno 730 GPUs that keeps leaking memory on each call to vkResetDescriptorPool.
    // Which eventually run out of memory. In such case we should not be using linear allocated pools
    // Bug introduced in driver 512.597.0 and fixed in 512.671.0.
    // Confirmed by Qualcomm.
    if (m_LinearDescriptorPoolsEnabled) {
        m_LinearDescriptorPoolsEnabled =
            deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
            (deviceProperties.driverVersion < kAdrenoResetDescriptorPoolBrokenDriverBegin ||
             deviceProperties.driverVersion > kAdrenoResetDescriptorPoolFixedDriverBegin);
    }

    if (driverProperties != nullptr) {
        // Workaround for Adreno drivers where ubershaders with a lot of constant literals crash the compiler.
        m_DriverWorkarounds.disableUbershaders =
            deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
            std::strstr(driverProperties->driverInfo, kAdrenoUbershaderCrashCompiler) != nullptr;
    }

    // Workaround for a bug in NVIDIA drivers where submitting a render pass with no bound pipeline and an attachment
    // using the "Don't Care" store operation causes a crash.
    m_DriverWorkarounds.avoidStoreOpDontCareInDrawListWithNoBoundPipeline =
        (deviceProperties.vendorID == ContextDriver::Vendor::kNvidia);

    // Workaround for shader compilers ("libufwriter.so") in PowerVR Rogue GPUs (and some B-Series BXM-8-256) where
    // creating shader modules or pipelines concurrently causes a crash.
    if (deviceProperties.vendorID == ContextDriver::Vendor::kImgtec &&
        (std::strstr(deviceProperties.deviceName, kPowervrRogueDeviceName) != nullptr ||
         std::strstr(deviceProperties.deviceName, kPowervrBxm8256DeviceName) != nullptr)) {
        // Non-null mutex pointer enables the workaround.
        m_PowervrRogueShaderCrashWorkaroundMutex = std::make_unique<std::mutex>();
    }
}

void VulkanDriver::GetDeviceProperties() {
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();

    if (functions.GetPhysicalDeviceProperties2 != nullptr &&
        DeviceExtensionEnabled(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
        VkPhysicalDeviceProperties2KHR deviceProps = {};
        deviceProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2_KHR;

        VkPhysicalDeviceDriverPropertiesKHR driverProps = {};
        driverProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES_KHR;
        deviceProps.pNext = &driverProps;

        functions.GetPhysicalDeviceProperties2(m_PhysicalDevice, &deviceProps);
        m_PhysicalDeviceProperties = deviceProps.properties;

        CheckDriverWorkarounds(m_PhysicalDeviceProperties, &driverProps);

    } else {
        vkGetPhysicalDeviceProperties(m_PhysicalDevice, &m_PhysicalDeviceProperties);

        CheckDriverWorkarounds(m_PhysicalDeviceProperties, nullptr);
    }
}

Core::Result<void> VulkanDriver::CheckDeviceFeatures() {
    vkGetPhysicalDeviceFeatures(m_PhysicalDevice, &m_PhysicalDeviceFeatures);

    // Check for required features.
    if (!m_PhysicalDeviceFeatures.imageCubeArray || !m_PhysicalDeviceFeatures.independentBlend) {
        std::string errorString = std::format("Your GPU ({}) does not support the following features which are "
                                              "required to use Vulkan-based renderers in Godot:\n\n",
                                              m_ContextDevice.name);
        if (!m_PhysicalDeviceFeatures.imageCubeArray) {
            errorString += "- No support for image cube arrays.\n";
        }
        if (!m_PhysicalDeviceFeatures.independentBlend) {
            errorString += "- No support for independentBlend.\n";
        }
        errorString +=
            "\nThis is usually a hardware limitation, so updating graphics drivers won't help in most cases.";

        // Godot shows this in an alert; Runic returns it to the caller, which reports it.
        return Core::Fail(std::move(errorString));
    }

    // Opt-in to the features we actually need/use. These can be changed in the future.
    // We do this for multiple reasons:
    //
    //	1. Certain features (like sparse* stuff) cause unnecessary internal driver allocations.
    //	2. Others like shaderStorageImageMultisample are a huge red flag
    //	   (MSAA + Storage is rarely needed).
    //	3. Most features when turned off aren't actually off (we just promise the driver not to use them)
    //	   and it is validation what will complain. This allows us to target a minimum baseline.
    //
    // TODO: Allow the user to override these settings (i.e. turn off more stuff) using profiles
    // so they can target a broad range of HW. For example Mali HW does not have
    // shaderClipDistance/shaderCullDistance; thus validation would complain if such feature is used;
    // allowing them to fix the problem without even owning Mali HW to test on.
    //
    // The excluded features are:
    // - robustBufferAccess (can hamper performance on some hardware)
    // - occlusionQueryPrecise
    // - pipelineStatisticsQuery
    // - shaderStorageImageMultisample (unsupported by Intel Arc, prevents from using MSAA storage accidentally)
    // - shaderResourceResidency
    // - sparseBinding (we don't use sparse features and enabling them cause extra internal allocations inside the
    //   Vulkan driver we don't need)
    // - sparseResidencyBuffer
    // - sparseResidencyImage2D
    // - sparseResidencyImage3D
    // - sparseResidency2Samples
    // - sparseResidency4Samples
    // - sparseResidency8Samples
    // - sparseResidency16Samples
    // - sparseResidencyAliased
    // - inheritedQueries

    const auto enableIf = [this](VkBool32 VkPhysicalDeviceFeatures::*feature) {
        if (m_PhysicalDeviceFeatures.*feature) {
            m_RequestedDeviceFeatures.*feature = m_PhysicalDeviceFeatures.*feature;
        }
    };

    m_RequestedDeviceFeatures = {};
    enableIf(&VkPhysicalDeviceFeatures::fullDrawIndexUint32);
    enableIf(&VkPhysicalDeviceFeatures::imageCubeArray);
    enableIf(&VkPhysicalDeviceFeatures::independentBlend);
    enableIf(&VkPhysicalDeviceFeatures::geometryShader);
    enableIf(&VkPhysicalDeviceFeatures::tessellationShader);
    enableIf(&VkPhysicalDeviceFeatures::sampleRateShading);
    enableIf(&VkPhysicalDeviceFeatures::dualSrcBlend);
    enableIf(&VkPhysicalDeviceFeatures::logicOp);
    enableIf(&VkPhysicalDeviceFeatures::multiDrawIndirect);
    enableIf(&VkPhysicalDeviceFeatures::drawIndirectFirstInstance);
    enableIf(&VkPhysicalDeviceFeatures::depthClamp);
    enableIf(&VkPhysicalDeviceFeatures::depthBiasClamp);
    enableIf(&VkPhysicalDeviceFeatures::fillModeNonSolid);
    enableIf(&VkPhysicalDeviceFeatures::depthBounds);
    enableIf(&VkPhysicalDeviceFeatures::wideLines);
    enableIf(&VkPhysicalDeviceFeatures::largePoints);
    enableIf(&VkPhysicalDeviceFeatures::alphaToOne);
    enableIf(&VkPhysicalDeviceFeatures::multiViewport);
    enableIf(&VkPhysicalDeviceFeatures::samplerAnisotropy);
    enableIf(&VkPhysicalDeviceFeatures::textureCompressionETC2);
    enableIf(&VkPhysicalDeviceFeatures::textureCompressionASTC_LDR);
    enableIf(&VkPhysicalDeviceFeatures::textureCompressionBC);
    enableIf(&VkPhysicalDeviceFeatures::vertexPipelineStoresAndAtomics);
    enableIf(&VkPhysicalDeviceFeatures::fragmentStoresAndAtomics);
    enableIf(&VkPhysicalDeviceFeatures::shaderTessellationAndGeometryPointSize);
    enableIf(&VkPhysicalDeviceFeatures::shaderImageGatherExtended);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageExtendedFormats);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageReadWithoutFormat);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageWriteWithoutFormat);
    enableIf(&VkPhysicalDeviceFeatures::shaderUniformBufferArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderSampledImageArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageBufferArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderClipDistance);
    enableIf(&VkPhysicalDeviceFeatures::shaderCullDistance);
    enableIf(&VkPhysicalDeviceFeatures::shaderFloat64);
    enableIf(&VkPhysicalDeviceFeatures::shaderInt64);
    enableIf(&VkPhysicalDeviceFeatures::shaderInt16);
    enableIf(&VkPhysicalDeviceFeatures::shaderResourceMinLod);
    enableIf(&VkPhysicalDeviceFeatures::variableMultisampleRate);

    return {};
}

namespace {
std::uint32_t AlignUp(std::uint32_t size, std::uint32_t alignment) {
    return (size + (alignment - 1)) & ~(alignment - 1);
}

// Chains a Vulkan structure in front of the others (Godot's x.pNext = next; next = &x).
template <class T> void ChainFront(T &structure, VkStructureType type, void *&next) {
    structure.sType = type;
    structure.pNext = next;
    next = &structure;
}
} // namespace

Core::Result<void> VulkanDriver::CheckDeviceCapabilities() {
    // Fill device family and version.
    m_DeviceCapabilities.deviceFamily = DeviceFamily::Vulkan;
    m_DeviceCapabilities.versionMajor = VK_API_VERSION_MAJOR(m_PhysicalDeviceProperties.apiVersion);
    m_DeviceCapabilities.versionMinor = VK_API_VERSION_MINOR(m_PhysicalDeviceProperties.apiVersion);

    // Cache extension availability we query often.
    m_FramebufferDepthResolve = DeviceExtensionEnabled(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);

    bool useFdmOffsets = false;
    if (VulkanHooks::GetSingleton() != nullptr) {
        useFdmOffsets = VulkanHooks::GetSingleton()->UseFragmentDensityOffsets();
    }

    // References:
    // https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VK_KHR_multiview.html
    // https://www.khronos.org/blog/vulkan-subgroup-tutorial
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (functions.GetPhysicalDeviceFeatures2 != nullptr) {
        // We must check that the corresponding extension is present before assuming a feature as enabled.
        // See also: https://github.com/godotengine/godot/issues/65409

        void *nextFeatures = nullptr;
        VkPhysicalDeviceVulkan12Features deviceFeaturesVk12 = {};
        VkPhysicalDeviceShaderFloat16Int8FeaturesKHR shaderFeatures = {};
        VkPhysicalDeviceBufferDeviceAddressFeaturesKHR bufferDeviceAddressFeatures = {};
        VkPhysicalDeviceVulkanMemoryModelFeaturesKHR vulkanMemoryModelFeatures = {};
        VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsrFeatures = {};
        VkPhysicalDeviceFragmentDensityMapFeaturesEXT fdmFeatures = {};
        VkPhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM fdmoFeaturesQcom = {};
        VkPhysicalDevice16BitStorageFeaturesKHR storageFeature = {};
        VkPhysicalDeviceMultiviewFeatures multiviewFeatures = {};
        VkPhysicalDevicePipelineCreationCacheControlFeatures pipelineCacheControlFeatures = {};
        VkPhysicalDeviceVulkanMemoryModelFeatures memoryModelFeatures = {};
        VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationStructureFeatures = {};
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR raytracingPipelineFeatures = {};
        VkPhysicalDeviceSynchronization2FeaturesKHR sync2Features = {};
        VkPhysicalDeviceRayTracingValidationFeaturesNV raytracingValidationFeatures = {};
        VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures = {};

        const bool use12Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_2;
        if (use12Features) {
            ChainFront(deviceFeaturesVk12, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, nextFeatures);
        } else {
            if (DeviceExtensionEnabled(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
                ChainFront(shaderFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR,
                           nextFeatures);
            }
            if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
                ChainFront(bufferDeviceAddressFeatures,
                           VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_KHR, nextFeatures);
            }
            if (DeviceExtensionEnabled(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME)) {
                ChainFront(vulkanMemoryModelFeatures,
                           VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES_KHR, nextFeatures);
            }
        }

        if (DeviceExtensionEnabled(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
            ChainFront(fsrFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME)) {
            ChainFront(fdmFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT, nextFeatures);
        }

        if (useFdmOffsets && DeviceExtensionEnabled(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME)) {
            ChainFront(fdmoFeaturesQcom, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_FEATURES_QCOM,
                       nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_16BIT_STORAGE_EXTENSION_NAME)) {
            ChainFront(storageFeature, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES_KHR, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_MULTIVIEW_EXTENSION_NAME)) {
            ChainFront(multiviewFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) {
            ChainFront(pipelineCacheControlFeatures,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
            ChainFront(memoryModelFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES,
                       nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)) {
            ChainFront(accelerationStructureFeatures,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME)) {
            ChainFront(raytracingPipelineFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR,
                       nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_NV_RAY_TRACING_VALIDATION_EXTENSION_NAME)) {
            ChainFront(raytracingValidationFeatures,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME)) {
            ChainFront(sync2Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_QUERY_EXTENSION_NAME)) {
            ChainFront(rayQueryFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, nextFeatures);
        }

        VkPhysicalDeviceFeatures2 deviceFeatures2 = {};
        deviceFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        deviceFeatures2.pNext = nextFeatures;
        functions.GetPhysicalDeviceFeatures2(m_PhysicalDevice, &deviceFeatures2);

        if (use12Features) {
            if (DeviceExtensionEnabled(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
                m_ShaderCapabilities.shaderFloat16IsSupported = deviceFeaturesVk12.shaderFloat16;
                m_ShaderCapabilities.shaderInt8IsSupported = deviceFeaturesVk12.shaderInt8;
            }
            if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
                m_BufferDeviceAddressSupport = deviceFeaturesVk12.bufferDeviceAddress;
            }
            if (DeviceExtensionEnabled(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME)) {
                m_VulkanMemoryModelSupport = deviceFeaturesVk12.vulkanMemoryModel;
                m_VulkanMemoryModelDeviceScopeSupport = deviceFeaturesVk12.vulkanMemoryModelDeviceScope;
            }
        } else {
            if (DeviceExtensionEnabled(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
                m_ShaderCapabilities.shaderFloat16IsSupported = shaderFeatures.shaderFloat16;
                m_ShaderCapabilities.shaderInt8IsSupported = shaderFeatures.shaderInt8;
            }
            if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
                m_BufferDeviceAddressSupport = bufferDeviceAddressFeatures.bufferDeviceAddress;
            }
            if (DeviceExtensionEnabled(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME)) {
                m_VulkanMemoryModelSupport = vulkanMemoryModelFeatures.vulkanMemoryModel;
                m_VulkanMemoryModelDeviceScopeSupport = vulkanMemoryModelFeatures.vulkanMemoryModelDeviceScope;
            }
        }

        if (DeviceExtensionEnabled(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
            m_FsrCapabilities.pipelineSupported = fsrFeatures.pipelineFragmentShadingRate;
            m_FsrCapabilities.primitiveSupported = fsrFeatures.primitiveFragmentShadingRate;
            m_FsrCapabilities.attachmentSupported = fsrFeatures.attachmentFragmentShadingRate;
        }

        if (DeviceExtensionEnabled(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME)) {
            m_FdmCapabilities.attachmentSupported = fdmFeatures.fragmentDensityMap;
            m_FdmCapabilities.dynamicAttachmentSupported = fdmFeatures.fragmentDensityMapDynamic;
            m_FdmCapabilities.nonSubsampledImagesSupported = fdmFeatures.fragmentDensityMapNonSubsampledImages;
        }

        if (DeviceExtensionEnabled(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME)) {
            m_FdmCapabilities.offsetSupported = fdmoFeaturesQcom.fragmentDensityMapOffset;
        }

        // Multiple VRS techniques can't co-exist during the existence of one device, so we must
        // choose one at creation time and only report one of them as available.
        ChooseVrsCapabilities();

        if (DeviceExtensionEnabled(VK_KHR_MULTIVIEW_EXTENSION_NAME)) {
            m_MultiviewCapabilities.isSupported = multiviewFeatures.multiview;
            m_MultiviewCapabilities.geometryShaderIsSupported = multiviewFeatures.multiviewGeometryShader;
            m_MultiviewCapabilities.tessellationShaderIsSupported = multiviewFeatures.multiviewTessellationShader;
        }

        if (DeviceExtensionEnabled(VK_KHR_16BIT_STORAGE_EXTENSION_NAME)) {
            m_StorageBufferCapabilities.storageBuffer16BitAccessIsSupported = storageFeature.storageBuffer16BitAccess;
            m_StorageBufferCapabilities.uniformAndStorageBuffer16BitAccessIsSupported =
                storageFeature.uniformAndStorageBuffer16BitAccess;
            m_StorageBufferCapabilities.storagePushConstant16IsSupported = storageFeature.storagePushConstant16;
            m_StorageBufferCapabilities.storageInputOutput16 = storageFeature.storageInputOutput16;
        }

        if (DeviceExtensionEnabled(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) {
            m_PipelineCacheControlSupport = pipelineCacheControlFeatures.pipelineCreationCacheControl;
        }

        if (DeviceExtensionEnabled(VK_EXT_DEVICE_FAULT_EXTENSION_NAME)) {
            m_DeviceFaultSupport = true;
        }
        if (DeviceExtensionEnabled(VK_EXT_DEVICE_MEMORY_REPORT_EXTENSION_NAME)) {
            m_DeviceMemoryReportSupport = true;
        }

        if (DeviceExtensionEnabled(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)) {
            m_AccelerationStructureCapabilities.accelerationStructureSupport =
                accelerationStructureFeatures.accelerationStructure;
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME)) {
            m_RaytracingCapabilities.raytracingPipelineSupport = raytracingPipelineFeatures.rayTracingPipeline;
            m_RaytracingCapabilities.validation = raytracingValidationFeatures.rayTracingValidation;
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_QUERY_EXTENSION_NAME)) {
            m_RayQuerySupport = rayQueryFeatures.rayQuery;
        }
    }

    if (functions.GetPhysicalDeviceProperties2 != nullptr) {
        void *nextProperties = nullptr;
        VkPhysicalDeviceFragmentShadingRatePropertiesKHR fsrProperties = {};
        VkPhysicalDeviceFragmentDensityMapPropertiesEXT fdmProperties = {};
        VkPhysicalDeviceFragmentDensityMapOffsetPropertiesQCOM fdmoProperties = {};
        VkPhysicalDeviceMultiviewProperties multiviewProperties = {};
        VkPhysicalDeviceSubgroupProperties subgroupProperties = {};
        VkPhysicalDeviceSubgroupSizeControlProperties subgroupSizeControlProperties = {};
        VkPhysicalDeviceAccelerationStructurePropertiesKHR accelerationStructureProperties = {};
        VkPhysicalDeviceRayTracingPipelinePropertiesKHR raytracingProperties = {};
        VkPhysicalDeviceProperties2 physicalDeviceProperties2 = {};

        const bool use11Properties = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_1;
        if (use11Properties) {
            ChainFront(subgroupProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, nextProperties);

            m_SubgroupCapabilities.sizeControlIsSupported =
                DeviceExtensionEnabled(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME);
            if (m_SubgroupCapabilities.sizeControlIsSupported) {
                ChainFront(subgroupSizeControlProperties,
                           VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES, nextProperties);
            }
        }

        if (m_MultiviewCapabilities.isSupported) {
            ChainFront(multiviewProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES, nextProperties);
        }

        if (m_FsrCapabilities.attachmentSupported) {
            ChainFront(fsrProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR,
                       nextProperties);
        }

        if (m_FdmCapabilities.attachmentSupported) {
            ChainFront(fdmProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_PROPERTIES_EXT,
                       nextProperties);
        }

        if (m_FdmCapabilities.offsetSupported) {
            ChainFront(fdmoProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_PROPERTIES_QCOM,
                       nextProperties);
        }

        if (m_AccelerationStructureCapabilities.accelerationStructureSupport) {
            ChainFront(accelerationStructureProperties,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR, nextProperties);
        }

        if (m_RaytracingCapabilities.raytracingPipelineSupport) {
            ChainFront(raytracingProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR,
                       nextProperties);
        }

        physicalDeviceProperties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        physicalDeviceProperties2.pNext = nextProperties;
        functions.GetPhysicalDeviceProperties2(m_PhysicalDevice, &physicalDeviceProperties2);

        m_SubgroupCapabilities.size = subgroupProperties.subgroupSize;
        m_SubgroupCapabilities.minSize = subgroupProperties.subgroupSize;
        m_SubgroupCapabilities.maxSize = subgroupProperties.subgroupSize;
        m_SubgroupCapabilities.supportedStages = subgroupProperties.supportedStages;
        m_SubgroupCapabilities.supportedOperations = subgroupProperties.supportedOperations;

        // Note: quadOperationsInAllStages will be true if:
        // - supportedStages has VK_SHADER_STAGE_ALL_GRAPHICS + VK_SHADER_STAGE_COMPUTE_BIT.
        // - supportedOperations has VK_SUBGROUP_FEATURE_QUAD_BIT.
        m_SubgroupCapabilities.quadOperationsInAllStages = subgroupProperties.quadOperationsInAllStages;

        if (m_SubgroupCapabilities.sizeControlIsSupported &&
            (subgroupSizeControlProperties.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT)) {
            m_SubgroupCapabilities.minSize = subgroupSizeControlProperties.minSubgroupSize;
            m_SubgroupCapabilities.maxSize = subgroupSizeControlProperties.maxSubgroupSize;
        }

        if (m_FsrCapabilities.pipelineSupported || m_FsrCapabilities.primitiveSupported ||
            m_FsrCapabilities.attachmentSupported) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Shading Rate supported:");
            if (m_FsrCapabilities.pipelineSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   Pipeline fragment shading rate");
            }
            if (m_FsrCapabilities.primitiveSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   Primitive fragment shading rate");
            }
            if (m_FsrCapabilities.attachmentSupported) {
                // TODO: Expose these somehow to the end user.
                m_FsrCapabilities.minTexelSize.x =
                    static_cast<int>(fsrProperties.minFragmentShadingRateAttachmentTexelSize.width);
                m_FsrCapabilities.minTexelSize.y =
                    static_cast<int>(fsrProperties.minFragmentShadingRateAttachmentTexelSize.height);
                m_FsrCapabilities.maxTexelSize.x =
                    static_cast<int>(fsrProperties.maxFragmentShadingRateAttachmentTexelSize.width);
                m_FsrCapabilities.maxTexelSize.y =
                    static_cast<int>(fsrProperties.maxFragmentShadingRateAttachmentTexelSize.height);
                m_FsrCapabilities.maxFragmentSize.x =
                    static_cast<int>(fsrProperties.maxFragmentSize.width); // either 4 or 8
                m_FsrCapabilities.maxFragmentSize.y =
                    static_cast<int>(fsrProperties.maxFragmentSize.height); // generally the same as width

                RUNIC_LOG_DEBUG("RUNIC: vulkan:   Attachment fragment shading rate, min texel size: ({}, {}), max "
                                "texel size: ({}, {}), max fragment size: ({}, {})",
                                m_FsrCapabilities.minTexelSize.x, m_FsrCapabilities.minTexelSize.y,
                                m_FsrCapabilities.maxTexelSize.x, m_FsrCapabilities.maxTexelSize.y,
                                m_FsrCapabilities.maxFragmentSize.x, m_FsrCapabilities.maxFragmentSize.y);
            }

        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Variable Rate Shading not supported");
        }

        if (m_FdmCapabilities.attachmentSupported || m_FdmCapabilities.dynamicAttachmentSupported ||
            m_FdmCapabilities.nonSubsampledImagesSupported) {
            m_FdmCapabilities.minTexelSize.x = static_cast<int>(fdmProperties.minFragmentDensityTexelSize.width);
            m_FdmCapabilities.minTexelSize.y = static_cast<int>(fdmProperties.minFragmentDensityTexelSize.height);
            m_FdmCapabilities.maxTexelSize.x = static_cast<int>(fdmProperties.maxFragmentDensityTexelSize.width);
            m_FdmCapabilities.maxTexelSize.y = static_cast<int>(fdmProperties.maxFragmentDensityTexelSize.height);
            m_FdmCapabilities.invocationsSupported = fdmProperties.fragmentDensityInvocations;

            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map supported, min texel size: ({}, {}), max "
                            "texel size: ({}, {})",
                            m_FdmCapabilities.minTexelSize.x, m_FdmCapabilities.minTexelSize.y,
                            m_FdmCapabilities.maxTexelSize.x, m_FdmCapabilities.maxTexelSize.y);

            if (m_FdmCapabilities.dynamicAttachmentSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   - dynamic fragment density map supported");
            }

            if (m_FdmCapabilities.nonSubsampledImagesSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   - non-subsampled images supported");
            }
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map not supported");
        }

        if (m_FdmCapabilities.offsetSupported) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map Offset supported");

            m_FdmCapabilities.offsetGranularity.x =
                static_cast<int>(fdmoProperties.fragmentDensityOffsetGranularity.width);
            m_FdmCapabilities.offsetGranularity.y =
                static_cast<int>(fdmoProperties.fragmentDensityOffsetGranularity.height);

            RUNIC_LOG_DEBUG("RUNIC: vulkan:   Offset granularity: ({}, {})", m_FdmCapabilities.offsetGranularity.x,
                            m_FdmCapabilities.offsetGranularity.y);
        } else if (useFdmOffsets) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map Offset not supported");
        }

        if (m_MultiviewCapabilities.isSupported) {
            m_MultiviewCapabilities.maxViewCount = multiviewProperties.maxMultiviewViewCount;
            m_MultiviewCapabilities.maxInstanceCount = multiviewProperties.maxMultiviewInstanceIndex;

            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan multiview supported:");
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   max view count: {}", m_MultiviewCapabilities.maxViewCount);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   max instances: {}", m_MultiviewCapabilities.maxInstanceCount);
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan multiview not supported");
        }

        RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan subgroup:");
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   size: {}", m_SubgroupCapabilities.size);
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   min size: {}", m_SubgroupCapabilities.minSize);
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   max size: {}", m_SubgroupCapabilities.maxSize);
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   stages: {}", m_SubgroupCapabilities.SupportedStagesDesc());
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   supported ops: {}", m_SubgroupCapabilities.SupportedOperationsDesc());
        if (m_SubgroupCapabilities.quadOperationsInAllStages) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   quad operations in all stages");
        }

        if (m_AccelerationStructureCapabilities.accelerationStructureSupport) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Acceleration Structure supported");
            m_AccelerationStructureCapabilities.minAccelerationStructureScratchOffsetAlignment =
                accelerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   min acceleration structure scratch offset alignment: {}",
                            m_AccelerationStructureCapabilities.minAccelerationStructureScratchOffsetAlignment);
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Acceleration Structure not supported");
        }

        if (m_RaytracingCapabilities.raytracingPipelineSupport) {
            m_RaytracingCapabilities.shaderGroupHandleSize = raytracingProperties.shaderGroupHandleSize;
            m_RaytracingCapabilities.shaderGroupHandleAlignment = raytracingProperties.shaderGroupHandleAlignment;
            m_RaytracingCapabilities.shaderGroupHandleSizeAligned = AlignUp(
                m_RaytracingCapabilities.shaderGroupHandleSize, m_RaytracingCapabilities.shaderGroupHandleAlignment);
            m_RaytracingCapabilities.shaderGroupBaseAlignment = raytracingProperties.shaderGroupBaseAlignment;

            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Raytracing supported");
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group handle size: {}",
                            m_RaytracingCapabilities.shaderGroupHandleSize);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group handle alignment: {}",
                            m_RaytracingCapabilities.shaderGroupHandleAlignment);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group handle size aligned: {}",
                            m_RaytracingCapabilities.shaderGroupHandleSizeAligned);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group base alignment: {}",
                            m_RaytracingCapabilities.shaderGroupBaseAlignment);
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Raytracing not supported");
        }
    }

    return {};
}

void VulkanDriver::ChooseVrsCapabilities() {
    const bool preferFdmOnQualcomm = m_PhysicalDeviceProperties.vendorID == ContextDriver::Vendor::kQualcomm;
    if (m_FdmCapabilities.attachmentSupported && (!m_FsrCapabilities.attachmentSupported || preferFdmOnQualcomm)) {
        // If available, we prefer using fragment density maps on Qualcomm as they adjust tile distribution when using
        // this technique. Performance as a result is higher than when using fragment shading rate.
        m_FsrCapabilities = FragmentShadingRateCapabilities();
    } else if (m_FsrCapabilities.attachmentSupported) {
        // Disable any possibility of fragment density maps being used.
        m_FdmCapabilities = FragmentDensityMapCapabilities();
    } else {
        // Do not report or enable any VRS capabilities if attachment is not supported.
        m_FsrCapabilities = FragmentShadingRateCapabilities();
        m_FdmCapabilities = FragmentDensityMapCapabilities();
    }
}

Core::Result<void> VulkanDriver::AddQueueCreateInfo(std::vector<VkDeviceQueueCreateInfo> &queueCreateInfo) {
    const auto queueFamilyCount = static_cast<std::uint32_t>(m_QueueFamilyProperties.size());
    m_QueueFamilies.resize(queueFamilyCount);

    const VkQueueFlags queueFlagsMask = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
    constexpr std::uint32_t kMaxQueueCountPerFamily = 1;
    static const float kQueuePriorities[kMaxQueueCountPerFamily] = {};
    for (std::uint32_t i = 0; i < queueFamilyCount; i++) {
        if ((m_QueueFamilyProperties[i].queueFlags & queueFlagsMask) == 0) {
            // We ignore creating queues in families that don't support any of the operations we require.
            continue;
        }

        VkDeviceQueueCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        createInfo.queueFamilyIndex = i;
        createInfo.queueCount = std::min(m_QueueFamilyProperties[i].queueCount, kMaxQueueCountPerFamily);
        createInfo.pQueuePriorities = kQueuePriorities;
        queueCreateInfo.push_back(createInfo);

        // Prepare the vectors where the queues will be filled out.
        m_QueueFamilies[i] = std::vector<Queue>(createInfo.queueCount);
    }

    return {};
}

Core::Result<void> VulkanDriver::InitializeDevice(const std::vector<VkDeviceQueueCreateInfo> &queueCreateInfo) {
    std::vector<const char *> enabledExtensionNames;
    enabledExtensionNames.reserve(m_EnabledDeviceExtensionNames.size());
    for (const std::string &extensionName : m_EnabledDeviceExtensionNames) {
        enabledExtensionNames.push_back(extensionName.c_str());
    }

    void *createInfoNext = nullptr;
    VkPhysicalDeviceShaderFloat16Int8FeaturesKHR shaderFeatures = {};
    shaderFeatures.shaderFloat16 = m_ShaderCapabilities.shaderFloat16IsSupported;
    shaderFeatures.shaderInt8 = m_ShaderCapabilities.shaderInt8IsSupported;
    ChainFront(shaderFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR, createInfoNext);

    VkPhysicalDeviceBufferDeviceAddressFeaturesKHR bufferDeviceAddressFeatures = {};
    if (m_BufferDeviceAddressSupport) {
        bufferDeviceAddressFeatures.bufferDeviceAddress = m_BufferDeviceAddressSupport;
        ChainFront(bufferDeviceAddressFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceVulkanMemoryModelFeaturesKHR vulkanMemoryModelFeatures = {};
    if (m_VulkanMemoryModelSupport && m_VulkanMemoryModelDeviceScopeSupport) {
        vulkanMemoryModelFeatures.vulkanMemoryModel = m_VulkanMemoryModelSupport;
        vulkanMemoryModelFeatures.vulkanMemoryModelDeviceScope = m_VulkanMemoryModelDeviceScopeSupport;
        ChainFront(vulkanMemoryModelFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsrFeatures = {};
    if (m_FsrCapabilities.pipelineSupported || m_FsrCapabilities.primitiveSupported ||
        m_FsrCapabilities.attachmentSupported) {
        fsrFeatures.pipelineFragmentShadingRate = m_FsrCapabilities.pipelineSupported;
        fsrFeatures.primitiveFragmentShadingRate = m_FsrCapabilities.primitiveSupported;
        fsrFeatures.attachmentFragmentShadingRate = m_FsrCapabilities.attachmentSupported;
        ChainFront(fsrFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR, createInfoNext);
    }

    VkPhysicalDeviceFragmentDensityMapFeaturesEXT fdmFeatures = {};
    if (m_FdmCapabilities.attachmentSupported || m_FdmCapabilities.dynamicAttachmentSupported ||
        m_FdmCapabilities.nonSubsampledImagesSupported) {
        fdmFeatures.fragmentDensityMap = m_FdmCapabilities.attachmentSupported;
        fdmFeatures.fragmentDensityMapDynamic = m_FdmCapabilities.dynamicAttachmentSupported;
        fdmFeatures.fragmentDensityMapNonSubsampledImages = m_FdmCapabilities.nonSubsampledImagesSupported;
        ChainFront(fdmFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT, createInfoNext);
    }

    VkPhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM fdmOffsetFeatures = {};
    if (m_FdmCapabilities.offsetSupported) {
        fdmOffsetFeatures.fragmentDensityMapOffset = VK_TRUE;
        ChainFront(fdmOffsetFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_FEATURES_QCOM,
                   createInfoNext);
    }

    VkPhysicalDevicePipelineCreationCacheControlFeatures pipelineCacheControlFeatures = {};
    if (m_PipelineCacheControlSupport) {
        pipelineCacheControlFeatures.pipelineCreationCacheControl = m_PipelineCacheControlSupport;
        ChainFront(pipelineCacheControlFeatures,
                   VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES, createInfoNext);
    }

    VkPhysicalDeviceFaultFeaturesEXT deviceFaultFeatures = {};
    if (m_DeviceFaultSupport) {
        ChainFront(deviceFaultFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT, createInfoNext);
    }

    VkDeviceDeviceMemoryReportCreateInfoEXT memoryReportInfo = {};
    if (m_DeviceMemoryReportSupport) {
        memoryReportInfo.pfnUserCallback = VulkanContext::MemoryReportCallback;
        memoryReportInfo.flags = 0;
        memoryReportInfo.pUserData = this;
        ChainFront(memoryReportInfo, VK_STRUCTURE_TYPE_DEVICE_DEVICE_MEMORY_REPORT_CREATE_INFO_EXT, createInfoNext);
    }

    VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationStructureFeatures = {};
    if (m_AccelerationStructureCapabilities.accelerationStructureSupport) {
        accelerationStructureFeatures.accelerationStructure =
            m_AccelerationStructureCapabilities.accelerationStructureSupport;
        ChainFront(accelerationStructureFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceRayTracingPipelineFeaturesKHR raytracingPipelineFeatures = {};
    if (m_RaytracingCapabilities.raytracingPipelineSupport) {
        raytracingPipelineFeatures.rayTracingPipeline = m_RaytracingCapabilities.raytracingPipelineSupport;
        ChainFront(raytracingPipelineFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceRayTracingValidationFeaturesNV raytracingValidationFeatures = {};
    if (m_RaytracingCapabilities.validation) {
        raytracingValidationFeatures.rayTracingValidation = m_RaytracingCapabilities.validation;
        ChainFront(raytracingValidationFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV,
                   createInfoNext);
    }

    VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures = {};
    if (m_RayQuerySupport) {
        rayQueryFeatures.rayQuery = m_RayQuerySupport;
        ChainFront(rayQueryFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, createInfoNext);
    }

    VkPhysicalDeviceVulkan11Features vulkan11Features = {};
    VkPhysicalDevice16BitStorageFeaturesKHR storageFeatures = {};
    VkPhysicalDeviceMultiviewFeatures multiviewFeatures = {};
    const bool enable12Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_2;
    if (enable12Features) {
        // In Vulkan 1.2 and newer we use a newer struct to enable various features.
        vulkan11Features.storageBuffer16BitAccess = m_StorageBufferCapabilities.storageBuffer16BitAccessIsSupported;
        vulkan11Features.uniformAndStorageBuffer16BitAccess =
            m_StorageBufferCapabilities.uniformAndStorageBuffer16BitAccessIsSupported;
        vulkan11Features.storagePushConstant16 = m_StorageBufferCapabilities.storagePushConstant16IsSupported;
        vulkan11Features.storageInputOutput16 = m_StorageBufferCapabilities.storageInputOutput16;
        vulkan11Features.multiview = m_MultiviewCapabilities.isSupported;
        vulkan11Features.multiviewGeometryShader = m_MultiviewCapabilities.geometryShaderIsSupported;
        vulkan11Features.multiviewTessellationShader = m_MultiviewCapabilities.tessellationShaderIsSupported;
        vulkan11Features.variablePointersStorageBuffer = VK_FALSE;
        vulkan11Features.variablePointers = VK_FALSE;
        vulkan11Features.protectedMemory = VK_FALSE;
        vulkan11Features.samplerYcbcrConversion = VK_FALSE;
        vulkan11Features.shaderDrawParameters = VK_FALSE;
        ChainFront(vulkan11Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, createInfoNext);
    } else {
        // On Vulkan 1.0 and 1.1 we use our older structs to initialize these features.
        storageFeatures.storageBuffer16BitAccess = m_StorageBufferCapabilities.storageBuffer16BitAccessIsSupported;
        storageFeatures.uniformAndStorageBuffer16BitAccess =
            m_StorageBufferCapabilities.uniformAndStorageBuffer16BitAccessIsSupported;
        storageFeatures.storagePushConstant16 = m_StorageBufferCapabilities.storagePushConstant16IsSupported;
        storageFeatures.storageInputOutput16 = m_StorageBufferCapabilities.storageInputOutput16;
        ChainFront(storageFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES_KHR, createInfoNext);

        const bool enable11Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_1;
        if (enable11Features) {
            multiviewFeatures.multiview = m_MultiviewCapabilities.isSupported;
            multiviewFeatures.multiviewGeometryShader = m_MultiviewCapabilities.geometryShaderIsSupported;
            multiviewFeatures.multiviewTessellationShader = m_MultiviewCapabilities.tessellationShaderIsSupported;
            ChainFront(multiviewFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, createInfoNext);
        }
    }

    VkDeviceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = createInfoNext;
    createInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueCreateInfo.size());
    createInfo.pQueueCreateInfos = queueCreateInfo.data();
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(enabledExtensionNames.size());
    createInfo.ppEnabledExtensionNames = enabledExtensionNames.data();
    createInfo.pEnabledFeatures = &m_RequestedDeviceFeatures;

    if (VulkanHooks::GetSingleton() != nullptr) {
        const bool deviceCreated = VulkanHooks::GetSingleton()->CreateVulkanDevice(&createInfo, &m_VkDevice);
        if (!deviceCreated) {
            return Core::Fail("Couldn't create a Vulkan device through the VulkanHooks singleton.");
        }
    } else {
        const VkResult err = vkCreateDevice(m_PhysicalDevice, &createInfo,
                                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DEVICE), &m_VkDevice);
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't create Vulkan device (VkResult error {}).", Raw(err)));
        }
    }

    for (std::uint32_t i = 0; i < m_QueueFamilies.size(); i++) {
        for (std::uint32_t j = 0; j < m_QueueFamilies[i].size(); j++) {
            vkGetDeviceQueue(m_VkDevice, i, j, &m_QueueFamilies[i][j].queue);
        }
    }

    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (functions.GetDeviceProcAddr != nullptr) {
        const auto load = [&](auto &function, const char *name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(
                functions.GetDeviceProcAddr(m_VkDevice, name));
        };
        load(m_DeviceFunctions.CreateSwapchainKHR, "vkCreateSwapchainKHR");
        load(m_DeviceFunctions.DestroySwapchainKHR, "vkDestroySwapchainKHR");
        load(m_DeviceFunctions.GetSwapchainImagesKHR, "vkGetSwapchainImagesKHR");
        load(m_DeviceFunctions.AcquireNextImageKHR, "vkAcquireNextImageKHR");
        load(m_DeviceFunctions.QueuePresentKHR, "vkQueuePresentKHR");

        if (DeviceExtensionEnabled(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CreateRenderPass2KHR, "vkCreateRenderPass2KHR");
            load(m_DeviceFunctions.EndRenderPass2KHR, "vkCmdEndRenderPass2KHR");
        }

        // Debug marker extensions.
        if (DeviceExtensionEnabled(VK_EXT_DEBUG_MARKER_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CmdDebugMarkerBeginEXT, "vkCmdDebugMarkerBeginEXT");
            load(m_DeviceFunctions.CmdDebugMarkerEndEXT, "vkCmdDebugMarkerEndEXT");
            load(m_DeviceFunctions.CmdDebugMarkerInsertEXT, "vkCmdDebugMarkerInsertEXT");
            load(m_DeviceFunctions.DebugMarkerSetObjectNameEXT, "vkDebugMarkerSetObjectNameEXT");
        }

        // Debug device fault extension.
        if (m_DeviceFaultSupport) {
            load(m_DeviceFunctions.GetDeviceFaultInfoEXT, "vkGetDeviceFaultInfoEXT");
        }

        // Device raytracing extensions.
        if (DeviceExtensionEnabled(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CreateAccelerationStructureKHR, "vkCreateAccelerationStructureKHR");
            load(m_DeviceFunctions.DestroyAccelerationStructureKHR, "vkDestroyAccelerationStructureKHR");
            load(m_DeviceFunctions.GetAccelerationStructureBuildSizesKHR, "vkGetAccelerationStructureBuildSizesKHR");
            load(m_DeviceFunctions.CmdBuildAccelerationStructuresKHR, "vkCmdBuildAccelerationStructuresKHR");
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CreateRaytracingPipelinesKHR, "vkCreateRayTracingPipelinesKHR");
            load(m_DeviceFunctions.GetRayTracingShaderGroupHandlesKHR, "vkGetRayTracingShaderGroupHandlesKHR");
            load(m_DeviceFunctions.CmdTraceRaysKHR, "vkCmdTraceRaysKHR");
        }
    }

    return {};
}

namespace {
// Above 256 MiB is a good indicator for ReBAR or cache-coherent UMA support.
constexpr VkDeviceSize kReBarHeapMinSize = 256ull * 1024 * 1024;

// Godot's patch 0004 to VMA (thirdparty/vulkan/patches/0004-VMA-ignore-maxMemoryAllocationCount.patch, GH-125146)
// through VMA's public interface, since third-party code is never edited. Godot's flag
// VMA_ALLOCATOR_CREATE_IGNORE_MAX_MEMORY_ALLOCATION_COUNT_BIT skips the one check VMA makes before vkAllocateMemory
// (VMA_DEBUG_DONT_EXCEED_MAX_MEMORY_ALLOCATION_COUNT: no more device memory allocations than the device's
// maxMemoryAllocationCount). Runic's VMA is built without that check (VulkanMemoryAllocator.cpp), and its
// vkAllocateMemory and vkFreeMemory are these functions, which make the same check, per device, unless the device
// ignores the count. VMA's other use of the count (it stops preferring dedicated allocations past three quarters of
// it) is untouched, as with Godot's patch.
struct MemoryAllocationCount {
    std::uint32_t maxCount = 0;
    bool ignoreMaxCount = false;
    std::uint32_t count = 0;
};

std::mutex s_MemoryAllocationCountsMutex;
std::unordered_map<VkDevice, MemoryAllocationCount> s_MemoryAllocationCounts;

VKAPI_ATTR VkResult VKAPI_CALL AllocateMemoryCounted(VkDevice device, const VkMemoryAllocateInfo *allocateInfo,
                                                     const VkAllocationCallbacks *allocator, VkDeviceMemory *memory) {
    {
        std::lock_guard lock(s_MemoryAllocationCountsMutex);
        const auto found = s_MemoryAllocationCounts.find(device);
        RUNIC_ASSERT(found != s_MemoryAllocationCounts.end());
        MemoryAllocationCount &counted = found->second;
        if (!counted.ignoreMaxCount && counted.count >= counted.maxCount) {
            return VK_ERROR_TOO_MANY_OBJECTS;
        }
        counted.count++;
    }
    const VkResult result = vkAllocateMemory(device, allocateInfo, allocator, memory);
    if (result != VK_SUCCESS) {
        std::lock_guard lock(s_MemoryAllocationCountsMutex);
        s_MemoryAllocationCounts[device].count--;
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL FreeMemoryCounted(VkDevice device, VkDeviceMemory memory,
                                             const VkAllocationCallbacks *allocator) {
    vkFreeMemory(device, memory, allocator);
    if (memory != VK_NULL_HANDLE) {
        std::lock_guard lock(s_MemoryAllocationCountsMutex);
        s_MemoryAllocationCounts[device].count--;
    }
}
} // namespace

Core::Result<void> VulkanDriver::InitializeAllocator() {
    VmaAllocatorCreateInfo allocatorInfo = {};
    allocatorInfo.physicalDevice = m_PhysicalDevice;
    allocatorInfo.device = m_VkDevice;
    allocatorInfo.instance = m_ContextDriver->InstanceGet();
    const bool use13Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_3;
    if (use13Features) {
        allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_KHR_MAINTENANCE5_BIT;
    }
    if (m_BufferDeviceAddressSupport) {
        allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    }
    // See GH-125146 for context (Godot's VMA_ALLOCATOR_CREATE_IGNORE_MAX_MEMORY_ALLOCATION_COUNT_BIT: the functions
    // above).
    const bool ignoreMaxMemoryAllocationCount =
        m_PhysicalDeviceProperties.vendorID == ContextDriver::Vendor::kAmd &&
        m_PhysicalDeviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    {
        std::lock_guard lock(s_MemoryAllocationCountsMutex);
        s_MemoryAllocationCounts[m_VkDevice] = MemoryAllocationCount{
            m_PhysicalDeviceProperties.limits.maxMemoryAllocationCount, ignoreMaxMemoryAllocationCount};
    }
    // The allocator calls the global Vulkan functions volk loaded (VMA_STATIC_VULKAN_FUNCTIONS, as in Godot's volk
    // build), but for the two that count the device's memory allocations.
    VmaVulkanFunctions vulkanFunctions = {};
    vulkanFunctions.vkAllocateMemory = AllocateMemoryCounted;
    vulkanFunctions.vkFreeMemory = FreeMemoryCounted;
    allocatorInfo.pVulkanFunctions = &vulkanFunctions;
    const VkResult err = vmaCreateAllocator(&allocatorInfo, &m_Allocator);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't create Vulkan memory allocator (VkResult error {}).", Raw(err)));
    }

    // Check for device local, host visible and host coherent memory support.
    const VkPhysicalDeviceMemoryProperties *memoryProperties = nullptr;
    vmaGetMemoryProperties(m_Allocator, &memoryProperties);

    const VkMemoryPropertyFlags deviceLocalHostVisibleHostCoherentFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    for (std::uint32_t i = 0; i < memoryProperties->memoryTypeCount; i++) {
        const VkMemoryType &memoryType = memoryProperties->memoryTypes[i];

        if ((memoryType.propertyFlags & deviceLocalHostVisibleHostCoherentFlags) ==
            deviceLocalHostVisibleHostCoherentFlags) {
            if (memoryProperties->memoryHeaps[memoryType.heapIndex].size > kReBarHeapMinSize) {
                m_DeviceLocalHostVisibleHostCoherentMemorySupport = true;
                break;
            }
        }
    }

    return {};
}

namespace {
// Godot's pipeline cache magic number: 868 plus the Vulkan cache header version.
constexpr std::uint32_t kPipelineCacheMagicBase = 868;
constexpr std::uint8_t kDriverAbi = sizeof(void *); // 32- and 64-bit builds keep separate caches
constexpr const char *kHexDigits = "0123456789abcdef";
constexpr unsigned kNibbleBits = 4;
constexpr std::uint8_t kNibbleMask = 0xF;

// Godot's String::hex_encode_buffer.
std::string HexEncodeBuffer(const std::uint8_t *buffer, std::size_t length) {
    std::string text;
    text.reserve(length * 2);
    for (std::size_t i = 0; i < length; i++) {
        text += kHexDigits[buffer[i] >> kNibbleBits];
        text += kHexDigits[buffer[i] & kNibbleMask];
    }
    return text;
}
} // namespace

Core::Result<void> VulkanDriver::InitializePipelineCache() {
    m_PipelinesCache.buffer.resize(sizeof(PipelineCacheHeader));
    PipelineCacheHeader header = {};
    header.magic = kPipelineCacheMagicBase + VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
    header.deviceId = m_PhysicalDeviceProperties.deviceID;
    header.vendorId = m_PhysicalDeviceProperties.vendorID;
    header.driverVersion = m_PhysicalDeviceProperties.driverVersion;
    std::memcpy(header.uuid, m_PhysicalDeviceProperties.pipelineCacheUUID, VK_UUID_SIZE);
    header.driverAbi = kDriverAbi;
    std::memcpy(m_PipelinesCache.buffer.data(), &header, sizeof(header));

    m_PipelineCacheId = HexEncodeBuffer(m_PhysicalDeviceProperties.pipelineCacheUUID, VK_UUID_SIZE);
    m_PipelineCacheId += "-driver-" + std::to_string(m_PhysicalDeviceProperties.driverVersion);

    return {};
}

namespace {
void ConvertSubpassAttachments(const VkAttachmentReference2 *attachmentReferences2,
                               std::uint32_t attachmentReferencesCount,
                               std::vector<VkAttachmentReference> &attachmentReferences) {
    attachmentReferences.resize(attachmentReferencesCount);
    for (std::uint32_t i = 0; i < attachmentReferencesCount; i++) {
        // Ignore sType, pNext and aspectMask (which is currently unused).
        attachmentReferences[i].attachment = attachmentReferences2[i].attachment;
        attachmentReferences[i].layout = attachmentReferences2[i].layout;
    }
}

// Godot's TightLocalVector::ptr(): null for an empty vector.
template <class T> const T *PtrOrNull(const std::vector<T> &values) { return values.empty() ? nullptr : values.data(); }
} // namespace

VkResult VulkanDriver::CreateRenderPass(VkDevice device, const VkRenderPassCreateInfo2 *createInfo,
                                        const VkAllocationCallbacks *allocator, VkRenderPass *renderPass) {
    if (m_DeviceFunctions.CreateRenderPass2KHR != nullptr) {
        return m_DeviceFunctions.CreateRenderPass2KHR(device, createInfo, allocator, renderPass);
    }
    // Compatibility fallback with regular create render pass but by converting the inputs from the newer version to
    // the older one.
    std::vector<VkAttachmentDescription> attachments(createInfo->attachmentCount);
    for (std::uint32_t i = 0; i < createInfo->attachmentCount; i++) {
        // Ignores sType and pNext from the attachment.
        const VkAttachmentDescription2 &src = createInfo->pAttachments[i];
        VkAttachmentDescription &dst = attachments[i];
        dst.flags = src.flags;
        dst.format = src.format;
        dst.samples = src.samples;
        dst.loadOp = src.loadOp;
        dst.storeOp = src.storeOp;
        dst.stencilLoadOp = src.stencilLoadOp;
        dst.stencilStoreOp = src.stencilStoreOp;
        dst.initialLayout = src.initialLayout;
        dst.finalLayout = src.finalLayout;
    }

    constexpr std::uint32_t kAttachmentVectorsPerSubpass = 4;
    constexpr std::uint32_t kInputAttachments = 0;
    constexpr std::uint32_t kColorAttachments = 1;
    constexpr std::uint32_t kResolveAttachments = 2;
    constexpr std::uint32_t kDepthAttachment = 3;
    constexpr std::uint32_t kOneDepthAttachment = 1;
    std::vector<std::vector<VkAttachmentReference>> subpassesAttachments(createInfo->subpassCount *
                                                                         kAttachmentVectorsPerSubpass);
    std::vector<VkSubpassDescription> subpasses(createInfo->subpassCount);

    for (std::uint32_t i = 0; i < createInfo->subpassCount; i++) {
        const std::uint32_t vectorBaseIndex = i * kAttachmentVectorsPerSubpass;
        const std::uint32_t inputAttachmentsIndex = vectorBaseIndex + kInputAttachments;
        const std::uint32_t colorAttachmentsIndex = vectorBaseIndex + kColorAttachments;
        const std::uint32_t resolveAttachmentsIndex = vectorBaseIndex + kResolveAttachments;
        const std::uint32_t depthAttachmentIndex = vectorBaseIndex + kDepthAttachment;
        const VkSubpassDescription2 &srcSubpass = createInfo->pSubpasses[i];
        ConvertSubpassAttachments(srcSubpass.pInputAttachments, srcSubpass.inputAttachmentCount,
                                  subpassesAttachments[inputAttachmentsIndex]);
        ConvertSubpassAttachments(srcSubpass.pColorAttachments, srcSubpass.colorAttachmentCount,
                                  subpassesAttachments[colorAttachmentsIndex]);
        ConvertSubpassAttachments(srcSubpass.pResolveAttachments,
                                  (srcSubpass.pResolveAttachments != nullptr) ? srcSubpass.colorAttachmentCount : 0,
                                  subpassesAttachments[resolveAttachmentsIndex]);
        ConvertSubpassAttachments(srcSubpass.pDepthStencilAttachment,
                                  (srcSubpass.pDepthStencilAttachment != nullptr) ? kOneDepthAttachment : 0,
                                  subpassesAttachments[depthAttachmentIndex]);

        // Ignores sType and pNext from the subpass.
        VkSubpassDescription &dstSubpass = subpasses[i];
        dstSubpass.flags = srcSubpass.flags;
        dstSubpass.pipelineBindPoint = srcSubpass.pipelineBindPoint;
        dstSubpass.inputAttachmentCount = srcSubpass.inputAttachmentCount;
        dstSubpass.pInputAttachments = PtrOrNull(subpassesAttachments[inputAttachmentsIndex]);
        dstSubpass.colorAttachmentCount = srcSubpass.colorAttachmentCount;
        dstSubpass.pColorAttachments = PtrOrNull(subpassesAttachments[colorAttachmentsIndex]);
        dstSubpass.pResolveAttachments = PtrOrNull(subpassesAttachments[resolveAttachmentsIndex]);
        dstSubpass.pDepthStencilAttachment = PtrOrNull(subpassesAttachments[depthAttachmentIndex]);
        dstSubpass.preserveAttachmentCount = srcSubpass.preserveAttachmentCount;
        dstSubpass.pPreserveAttachments = srcSubpass.pPreserveAttachments;
    }

    std::vector<VkSubpassDependency> dependencies(createInfo->dependencyCount);

    for (std::uint32_t i = 0; i < createInfo->dependencyCount; i++) {
        // Ignores sType and pNext from the dependency, and viewMask which is currently unused.
        const VkSubpassDependency2 &srcDependency = createInfo->pDependencies[i];
        VkSubpassDependency &dstDependency = dependencies[i];
        dstDependency.srcSubpass = srcDependency.srcSubpass;
        dstDependency.dstSubpass = srcDependency.dstSubpass;
        dstDependency.srcStageMask = srcDependency.srcStageMask;
        dstDependency.dstStageMask = srcDependency.dstStageMask;
        dstDependency.srcAccessMask = srcDependency.srcAccessMask;
        dstDependency.dstAccessMask = srcDependency.dstAccessMask;
        dstDependency.dependencyFlags = srcDependency.dependencyFlags;
    }

    VkRenderPassCreateInfo vkCreateInfo = {};
    vkCreateInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    vkCreateInfo.pNext = createInfo->pNext;
    vkCreateInfo.flags = createInfo->flags;
    vkCreateInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    vkCreateInfo.pAttachments = PtrOrNull(attachments);
    vkCreateInfo.subpassCount = static_cast<std::uint32_t>(subpasses.size());
    vkCreateInfo.pSubpasses = PtrOrNull(subpasses);
    vkCreateInfo.dependencyCount = static_cast<std::uint32_t>(dependencies.size());
    vkCreateInfo.pDependencies = PtrOrNull(dependencies);
    return vkCreateRenderPass(m_VkDevice, &vkCreateInfo, allocator, renderPass);
}

bool VulkanDriver::ReleaseImageSemaphore(CommandQueue *commandQueue, std::uint32_t semaphoreIndex,
                                         bool releaseOnSwapChain) {
    SwapChain *swapChain = commandQueue->imageSemaphoresSwapChains[semaphoreIndex];
    if (swapChain != nullptr) {
        // Clear the swap chain from the command queue's vector.
        commandQueue->imageSemaphoresSwapChains[semaphoreIndex] = nullptr;

        if (releaseOnSwapChain) {
            // Remove the acquired semaphore from the swap chain's vectors.
            for (std::uint32_t i = 0; i < swapChain->commandQueuesAcquired.size(); i++) {
                if (swapChain->commandQueuesAcquired[i] == commandQueue &&
                    swapChain->commandQueuesAcquiredSemaphores[i] == semaphoreIndex) {
                    swapChain->commandQueuesAcquired.erase(swapChain->commandQueuesAcquired.begin() + i);
                    swapChain->commandQueuesAcquiredSemaphores.erase(
                        swapChain->commandQueuesAcquiredSemaphores.begin() + i);
                    break;
                }
            }
        }

        return true;
    }

    return false;
}

bool VulkanDriver::RecreateImageSemaphore(CommandQueue *commandQueue, std::uint32_t semaphoreIndex,
                                          bool releaseOnSwapChain) {
    ReleaseImageSemaphore(commandQueue, semaphoreIndex, releaseOnSwapChain);

    VkSemaphore semaphore = VK_NULL_HANDLE;
    VkSemaphoreCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    const VkResult err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &semaphore);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan semaphore (VkResult error {})", Raw(err));
        return false;
    }

    // Indicate the semaphore is free again and destroy the previous one before storing the new one.
    vkDestroySemaphore(m_VkDevice, commandQueue->imageSemaphores[semaphoreIndex],
                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));

    commandQueue->imageSemaphores[semaphoreIndex] = semaphore;
    commandQueue->freeImageSemaphores.push_back(semaphoreIndex);

    return true;
}

// Debug marker extensions.
VkDebugReportObjectTypeEXT VulkanDriver::ConvertToDebugReportObjectType(VkObjectType objectType) {
    switch (objectType) {
    case VK_OBJECT_TYPE_UNKNOWN:
        return VK_DEBUG_REPORT_OBJECT_TYPE_UNKNOWN_EXT;
    case VK_OBJECT_TYPE_INSTANCE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_INSTANCE_EXT;
    case VK_OBJECT_TYPE_PHYSICAL_DEVICE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PHYSICAL_DEVICE_EXT;
    case VK_OBJECT_TYPE_DEVICE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DEVICE_EXT;
    case VK_OBJECT_TYPE_QUEUE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_QUEUE_EXT;
    case VK_OBJECT_TYPE_SEMAPHORE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SEMAPHORE_EXT;
    case VK_OBJECT_TYPE_COMMAND_BUFFER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_COMMAND_BUFFER_EXT;
    case VK_OBJECT_TYPE_FENCE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_FENCE_EXT;
    case VK_OBJECT_TYPE_DEVICE_MEMORY:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DEVICE_MEMORY_EXT;
    case VK_OBJECT_TYPE_BUFFER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_BUFFER_EXT;
    case VK_OBJECT_TYPE_IMAGE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_IMAGE_EXT;
    case VK_OBJECT_TYPE_EVENT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_EVENT_EXT;
    case VK_OBJECT_TYPE_QUERY_POOL:
        return VK_DEBUG_REPORT_OBJECT_TYPE_QUERY_POOL_EXT;
    case VK_OBJECT_TYPE_BUFFER_VIEW:
        return VK_DEBUG_REPORT_OBJECT_TYPE_BUFFER_VIEW_EXT;
    case VK_OBJECT_TYPE_IMAGE_VIEW:
        return VK_DEBUG_REPORT_OBJECT_TYPE_IMAGE_VIEW_EXT;
    case VK_OBJECT_TYPE_SHADER_MODULE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SHADER_MODULE_EXT;
    case VK_OBJECT_TYPE_PIPELINE_CACHE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PIPELINE_CACHE_EXT;
    case VK_OBJECT_TYPE_PIPELINE_LAYOUT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PIPELINE_LAYOUT_EXT;
    case VK_OBJECT_TYPE_RENDER_PASS:
        return VK_DEBUG_REPORT_OBJECT_TYPE_RENDER_PASS_EXT;
    case VK_OBJECT_TYPE_PIPELINE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PIPELINE_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT_EXT;
    case VK_OBJECT_TYPE_SAMPLER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SAMPLER_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_POOL:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_POOL_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_SET:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_SET_EXT;
    case VK_OBJECT_TYPE_FRAMEBUFFER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT;
    case VK_OBJECT_TYPE_COMMAND_POOL:
        return VK_DEBUG_REPORT_OBJECT_TYPE_COMMAND_POOL_EXT;
    case VK_OBJECT_TYPE_SAMPLER_YCBCR_CONVERSION:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SAMPLER_YCBCR_CONVERSION_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_UPDATE_TEMPLATE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_EXT;
    case VK_OBJECT_TYPE_SURFACE_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SURFACE_KHR_EXT;
    case VK_OBJECT_TYPE_SWAPCHAIN_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SWAPCHAIN_KHR_EXT;
    case VK_OBJECT_TYPE_DISPLAY_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DISPLAY_KHR_EXT;
    case VK_OBJECT_TYPE_DISPLAY_MODE_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DISPLAY_MODE_KHR_EXT;
    case VK_OBJECT_TYPE_DEBUG_REPORT_CALLBACK_EXT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DEBUG_REPORT_CALLBACK_EXT_EXT;
    case VK_OBJECT_TYPE_CU_MODULE_NVX:
        return VK_DEBUG_REPORT_OBJECT_TYPE_CU_MODULE_NVX_EXT;
    case VK_OBJECT_TYPE_CU_FUNCTION_NVX:
        return VK_DEBUG_REPORT_OBJECT_TYPE_CU_FUNCTION_NVX_EXT;
    case VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR_EXT;
    case VK_OBJECT_TYPE_VALIDATION_CACHE_EXT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_VALIDATION_CACHE_EXT_EXT;
    case VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_NV:
        return VK_DEBUG_REPORT_OBJECT_TYPE_ACCELERATION_STRUCTURE_NV_EXT;
    default:
        break;
    }

    return VK_DEBUG_REPORT_OBJECT_TYPE_UNKNOWN_EXT;
}

void VulkanDriver::SetObjectNameInternal(VkObjectType objectType, std::uint64_t objectHandle,
                                         std::string_view objectName) {
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    const std::string objData(objectName);
    if (functions.SetDebugUtilsObjectNameEXT != nullptr) {
        VkDebugUtilsObjectNameInfoEXT nameInfo;
        nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
        nameInfo.pNext = nullptr;
        nameInfo.objectType = objectType;
        nameInfo.objectHandle = objectHandle;
        nameInfo.pObjectName = objData.c_str();
        functions.SetDebugUtilsObjectNameEXT(m_VkDevice, &nameInfo);
    } else if (functions.DebugMarkerSetObjectNameEXT != nullptr) {
        // Debug marker extensions.
        VkDebugMarkerObjectNameInfoEXT nameInfo;
        nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_MARKER_OBJECT_NAME_INFO_EXT;
        nameInfo.pNext = nullptr;
        nameInfo.objectType = ConvertToDebugReportObjectType(objectType);
        nameInfo.object = objectHandle;
        nameInfo.pObjectName = objData.c_str();
        functions.DebugMarkerSetObjectNameEXT(m_VkDevice, &nameInfo);
    }
}

namespace {
constexpr std::uint32_t kBreadcrumbWordsPerEntry = 2u;
constexpr std::uint64_t kNotDrawnYet = UINT64_MAX;
} // namespace

Core::Result<void> VulkanDriver::Initialize(std::uint32_t deviceIndex, std::uint32_t frameCount) {
    m_ContextDevice = m_ContextDriver->DeviceGet(deviceIndex);
    m_PhysicalDevice = m_ContextDriver->PhysicalDeviceGet(deviceIndex);
    m_FrameCount = frameCount;

    // Copy the queue family properties the context already retrieved.
    const std::uint32_t queueFamilyCount = m_ContextDriver->QueueFamilyGetCount(deviceIndex);
    m_QueueFamilyProperties.resize(queueFamilyCount);
    for (std::uint32_t i = 0; i < queueFamilyCount; i++) {
        m_QueueFamilyProperties[i] = m_ContextDriver->QueueFamilyGet(deviceIndex, i);
    }

    const auto failWith = [](const char *what, const Core::Error &error) {
        return Core::Fail(std::string("Couldn't initialize Vulkan ") + what +
                          ". This may be caused by an incompatible or outdated graphics driver. " + error.message);
    };

    if (auto result = InitializeDeviceExtensions(); !result) {
        return failWith("device extensions", result.GetError());
    }

    GetDeviceProperties();

    if (auto result = CheckDeviceFeatures(); !result) {
        return failWith("device features", result.GetError());
    }

    if (auto result = CheckDeviceCapabilities(); !result) {
        return failWith("device capabilities", result.GetError());
    }

    std::vector<VkDeviceQueueCreateInfo> queueCreateInfo;
    if (auto result = AddQueueCreateInfo(queueCreateInfo); !result) {
        return failWith("device queue", result.GetError());
    }

    if (auto result = InitializeDevice(queueCreateInfo); !result) {
        return failWith("device", result.GetError());
    }

    if (auto result = InitializeAllocator(); !result) {
        return failWith("memory allocator", result.GetError());
    }

    if (auto result = InitializePipelineCache(); !result) {
        return failWith("pipeline cache", result.GetError());
    }

    m_MaxDescriptorSetsPerPool = kMaxDescriptorsPerPool;

    m_BreadcrumbBuffer = BufferCreate(kBreadcrumbWordsPerEntry * sizeof(std::uint32_t) * kBreadcrumbBufferEntries,
                                      DriverBufferUsage::TransferTo, MemoryAllocationType::Cpu, kNotDrawnYet);

    m_ShaderContainerFormat.SetDebugInfoEnabled(m_ContextDriver->GenerateSpirvDebugInfoEnabled());

    if (kRecordPipelineStatistics) {
        m_PipelineStatistics.fileAccess.open(std::string(kRecordPipelineStatisticsPath),
                                             std::ios::out | std::ios::trunc);
        if (!m_PipelineStatistics.fileAccess) {
            return Core::Fail("Couldn't write Vulkan pipeline statistics file.");
        }

        StoreCsvLine(m_PipelineStatistics.fileAccess, {"name", "hash", "stage", "spec", "glslang", "re-spirv", "time"});
        m_PipelineStatistics.fileAccess.flush();
    }

    return {};
}

/****************/
/**** MEMORY ****/
/****************/

namespace {
constexpr std::uint32_t kSmallAllocationMaxSize = 4096;
constexpr float kSmallAllocsPoolPriority = 0.5f;
} // namespace

VmaPool VulkanDriver::FindOrCreateSmallAllocsPool(std::uint32_t memTypeIndex) {
    if (const auto found = m_SmallAllocsPools.find(memTypeIndex); found != m_SmallAllocsPools.end()) {
        return found->second;
    }

    RUNIC_LOG_DEBUG("RUNIC: vulkan: creating VMA small objects pool for memory type index {}", memTypeIndex);

    VmaPoolCreateInfo pci = {};
    pci.memoryTypeIndex = memTypeIndex;
    pci.flags = 0;
    pci.blockSize = 0;
    pci.minBlockCount = 0;
    pci.maxBlockCount = SIZE_MAX;
    pci.priority = kSmallAllocsPoolPriority;
    pci.minAllocationAlignment = 0;
    pci.pMemoryAllocateNext = nullptr;
    VmaPool pool = VK_NULL_HANDLE;
    const VkResult res = vmaCreatePool(m_Allocator, &pci, &pool);
    m_SmallAllocsPools[memTypeIndex] = pool; // Don't try to create it again if failed the first time.
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan memory allocator pool (VkResult error {})", Raw(res));
    }

    return pool;
}
/*****************/
/**** BUFFERS ****/
/*****************/

// DriverBufferUsage == VkBufferUsageFlagBits.
static_assert(Raw(DriverBufferUsage::TransferFrom) == VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
static_assert(Raw(DriverBufferUsage::TransferTo) == VK_BUFFER_USAGE_TRANSFER_DST_BIT);
static_assert(Raw(DriverBufferUsage::Texel) == VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Uniform) == VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Storage) == VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Index) == VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Vertex) == VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Indirect) == VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::ShaderBindingTable) == VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR);
static_assert(Raw(DriverBufferUsage::DeviceAddress) == VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
static_assert(Raw(DriverBufferUsage::AccelerationStructureBuildInputReadOnly) ==
              VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR);
static_assert(Raw(DriverBufferUsage::AccelerationStructureStorage) ==
              VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);

namespace {
constexpr std::uint32_t kBufferBaseAlignment = 16u; // 16 bytes is reasonable.
// We can encode the frame index in 2 bits since m_FrameCount won't be > 4.
constexpr std::uint64_t kDynamicOffsetBitsPerBuffer = 2UL;
constexpr std::uint64_t kPreviousFrame = 1ul;

// Godot's STEPIFY: value rounded up to a multiple of step.
constexpr std::uint64_t Stepify(std::uint64_t value, std::uint64_t step) { return ((value + step - 1) / step) * step; }
} // namespace

DriverBufferId VulkanDriver::BufferCreate(std::uint64_t size, DriverBufferUsage usage,
                                          MemoryAllocationType allocationType, std::uint64_t framesDrawn) {
    std::uint32_t alignment = kBufferBaseAlignment;
    if (HasFlag(usage, DriverBufferUsage::Uniform)) {
        // Some GPUs (e.g. NVIDIA) have absurdly high alignments, like 256 bytes.
        alignment = std::max(
            alignment, static_cast<std::uint32_t>(m_PhysicalDeviceProperties.limits.minUniformBufferOffsetAlignment));
    }
    if (HasFlag(usage, DriverBufferUsage::Storage)) {
        // This shouldn't be a problem since it's often <= 16 bytes. But do it just in case.
        alignment = std::max(
            alignment, static_cast<std::uint32_t>(m_PhysicalDeviceProperties.limits.minStorageBufferOffsetAlignment));
    }
    // Align the size. This is specially important for DriverBufferUsage::DynamicPersistent buffers.
    // For the rest, it should work thanks to VMA taking care of the details. But still align just in case.
    size = Stepify(size, alignment);

    const std::uint64_t originalSize = size;
    if (HasFlag(usage, DriverBufferUsage::DynamicPersistent)) {
        size = size * m_FrameCount;
    }
    VkBufferCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    createInfo.size = size;
    createInfo.usage = Raw(ClearFlag(usage, DriverBufferUsage::DynamicPersistent));
    createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaMemoryUsage vmaUsage = VMA_MEMORY_USAGE_UNKNOWN;
    std::uint32_t vmaFlagsToRemove = 0;
    const bool extraGpuMemoryTracking = m_ContextDriver->ExtraGpuMemoryTrackingEnabled();

    VmaAllocationCreateInfo allocCreateInfo = {};
    switch (allocationType) {
    case MemoryAllocationType::Cpu: {
        const bool isSrc = HasFlag(usage, DriverBufferUsage::TransferFrom);
        const bool isDst = HasFlag(usage, DriverBufferUsage::TransferTo);
        if (isSrc && !isDst) {
            // Looks like a staging buffer: CPU maps, writes sequentially, then GPU copies to VRAM.
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
            allocCreateInfo.preferredFlags |= VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            vmaFlagsToRemove |= VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        }
        if (isDst && !isSrc) {
            // Looks like a readback buffer: GPU copies from VRAM, then CPU maps and reads.
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
            allocCreateInfo.preferredFlags |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
            vmaFlagsToRemove |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        }
        vmaUsage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        allocCreateInfo.requiredFlags = (VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    } break;
    case MemoryAllocationType::Gpu: {
        vmaUsage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (!extraGpuMemoryTracking) {
            // We must set it right now or else vmaFindMemoryTypeIndexForBufferInfo will use wrong parameters.
            allocCreateInfo.usage = vmaUsage;
        }
        if (HasFlag(usage, DriverBufferUsage::DynamicPersistent)) {
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        }
        allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        if (size <= kSmallAllocationMaxSize) {
            std::uint32_t memTypeIndex = 0;
            vmaFindMemoryTypeIndexForBufferInfo(m_Allocator, &createInfo, &allocCreateInfo, &memTypeIndex);
            allocCreateInfo.pool = FindOrCreateSmallAllocsPool(memTypeIndex);
        }
    } break;
    case MemoryAllocationType::GpuMappable: {
        if (m_DeviceLocalHostVisibleHostCoherentMemorySupport) {
            vmaUsage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
            allocCreateInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        } else {
            RUNIC_LOG_ERROR("RUNIC: vulkan: GPU mappable buffers are unsupported on this device");
            return DriverBufferId();
        }
    } break;
    }

    VkBuffer vkBuffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo allocInfo = {};

    if (!extraGpuMemoryTracking) {
        allocCreateInfo.preferredFlags &= ~vmaFlagsToRemove;
        allocCreateInfo.usage = vmaUsage;
        const VkResult err =
            vmaCreateBuffer(m_Allocator, &createInfo, &allocCreateInfo, &vkBuffer, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't create buffer of size: {} (VkResult error {})", size, Raw(err));
            return DriverBufferId();
        }
    } else {
        VkResult err = vkCreateBuffer(m_VkDevice, &createInfo,
                                      VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER), &vkBuffer);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't create buffer of size: {} (VkResult error {})", size, Raw(err));
            return DriverBufferId();
        }
        err = vmaAllocateMemoryForBuffer(m_Allocator, vkBuffer, &allocCreateInfo, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't allocate memory for buffer of size: {} (VkResult error {})", size,
                            Raw(err));
            return DriverBufferId();
        }
        err = vmaBindBufferMemory2(m_Allocator, allocation, 0, vkBuffer, nullptr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't bind memory to buffer of size: {} (VkResult error {})", size,
                            Raw(err));
            return DriverBufferId();
        }
    }

    // Bookkeep.
    BufferInfo *bufInfo = nullptr;
    if (HasFlag(usage, DriverBufferUsage::DynamicPersistent)) {
        void *persistentPtr = nullptr;
        const VkResult err = vmaMapMemory(m_Allocator, allocation, &persistentPtr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't map Vulkan buffer memory (VkResult error {})", Raw(err));
            return DriverBufferId();
        }

        BufferDynamicInfo *dynBuffer = VersatileResource::Allocate<BufferDynamicInfo>(m_ResourcesAllocator);
        bufInfo = dynBuffer;
        dynBuffer->lastFrameMapped = framesDrawn - kPreviousFrame;
        dynBuffer->frameIdx = 0u;
        dynBuffer->persistentPtr = static_cast<std::uint8_t *>(persistentPtr);
    } else {
        bufInfo = VersatileResource::Allocate<BufferInfo>(m_ResourcesAllocator);
    }
    bufInfo->vkBuffer = vkBuffer;
    bufInfo->allocation.handle = allocation;
    bufInfo->allocation.size = allocInfo.size;
    bufInfo->size = originalSize;

    return DriverBufferId{IdOf(bufInfo)};
}

bool VulkanDriver::BufferSetTexelFormat(DriverBufferId buffer, DataFormat format) {
    BufferInfo *bufInfo = As<BufferInfo>(buffer.id);

    RUNIC_ASSERT(!bufInfo->vkView);

    VkBufferViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO;
    viewCreateInfo.buffer = bufInfo->vkBuffer;
    viewCreateInfo.format = RdToVkFormat(format);
    viewCreateInfo.range = bufInfo->allocation.size;

    const VkResult res =
        vkCreateBufferView(m_VkDevice, &viewCreateInfo,
                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER_VIEW), &bufInfo->vkView);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan buffer view (VkResult error {})", Raw(res));
        return false;
    }

    return true;
}

void VulkanDriver::BufferFree(DriverBufferId buffer) {
    BufferInfo *bufInfo = As<BufferInfo>(buffer.id);
    if (bufInfo->vkView) {
        vkDestroyBufferView(m_VkDevice, bufInfo->vkView,
                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER_VIEW));
    }

    if (bufInfo->IsDynamic()) {
        vmaUnmapMemory(m_Allocator, bufInfo->allocation.handle);
    }

    if (!m_ContextDriver->ExtraGpuMemoryTrackingEnabled()) {
        vmaDestroyBuffer(m_Allocator, bufInfo->vkBuffer, bufInfo->allocation.handle);
    } else {
        vkDestroyBuffer(m_VkDevice, bufInfo->vkBuffer, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER));
        vmaFreeMemory(m_Allocator, bufInfo->allocation.handle);
    }

    if (bufInfo->IsDynamic()) {
        VersatileResource::Free(m_ResourcesAllocator, static_cast<BufferDynamicInfo *>(bufInfo));
    } else {
        VersatileResource::Free(m_ResourcesAllocator, bufInfo);
    }
}

std::uint64_t VulkanDriver::BufferGetAllocationSize(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    return bufInfo->allocation.size;
}

std::uint8_t *VulkanDriver::BufferMap(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    if (bufInfo->IsDynamic()) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: buffer must NOT have DriverBufferUsage::DynamicPersistent. Use "
                        "BufferPersistentMapAdvance() instead.");
        return nullptr;
    }
    void *dataPtr = nullptr;
    const VkResult err = vmaMapMemory(m_Allocator, bufInfo->allocation.handle, &dataPtr);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't map buffer memory (VkResult error {})", Raw(err));
        return nullptr;
    }
    return static_cast<std::uint8_t *>(dataPtr);
}

void VulkanDriver::BufferUnmap(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    vmaUnmapMemory(m_Allocator, bufInfo->allocation.handle);
}

std::uint8_t *VulkanDriver::BufferPersistentMapAdvance(DriverBufferId buffer, std::uint64_t framesDrawn) {
    BufferDynamicInfo *bufInfo = As<BufferDynamicInfo>(buffer.id);
    if (!bufInfo->IsDynamic()) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: buffer must have DriverBufferUsage::DynamicPersistent. Use BufferMap() instead.");
        return nullptr;
    }
    if (bufInfo->lastFrameMapped == framesDrawn) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: buffers with DriverBufferUsage::DynamicPersistent must only be mapped once "
                        "per frame. Otherwise there could be race conditions with the GPU. Amalgamate all data "
                        "uploading into one map(), use an extra buffer, or remove the bit.");
        return nullptr;
    }
    bufInfo->lastFrameMapped = framesDrawn;
    bufInfo->frameIdx = (bufInfo->frameIdx + 1u) % m_FrameCount;
    return bufInfo->persistentPtr + bufInfo->frameIdx * bufInfo->size;
}

std::uint64_t VulkanDriver::BufferGetDynamicOffsets(std::span<const DriverBufferId> buffers) {
    std::uint64_t mask = 0u;
    std::uint64_t shift = 0u;

    for (const DriverBufferId &buf : buffers) {
        const BufferInfo *bufInfo = As<const BufferInfo>(buf.id);
        if (!bufInfo->IsDynamic()) {
            continue;
        }
        mask |= static_cast<std::uint64_t>(bufInfo->frameIdx) << shift;
        shift += kDynamicOffsetBitsPerBuffer;
    }

    return mask;
}

void VulkanDriver::BufferFlush(DriverBufferId buffer) {
    BufferDynamicInfo *bufInfo = As<BufferDynamicInfo>(buffer.id);

    VkMemoryPropertyFlags memPropsFlags = 0;
    vmaGetAllocationMemoryProperties(m_Allocator, bufInfo->allocation.handle, &memPropsFlags);

    const bool needsFlushing = !(memPropsFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    if (needsFlushing) {
        if (bufInfo->IsDynamic()) {
            m_PendingFlushes.allocations.push_back(bufInfo->allocation.handle);
            m_PendingFlushes.offsets.push_back(bufInfo->frameIdx * bufInfo->size);
            m_PendingFlushes.sizes.push_back(bufInfo->size);
        } else {
            m_PendingFlushes.allocations.push_back(bufInfo->allocation.handle);
            m_PendingFlushes.offsets.push_back(0u);
            m_PendingFlushes.sizes.push_back(VK_WHOLE_SIZE);
        }
    }
}

std::uint64_t VulkanDriver::BufferGetDeviceAddress(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    VkBufferDeviceAddressInfo addressInfo = {};
    addressInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    addressInfo.pNext = nullptr;
    addressInfo.buffer = bufInfo->vkBuffer;
    return vkGetBufferDeviceAddress(m_VkDevice, &addressInfo);
}
/*****************/
/**** TEXTURE ****/
/*****************/

namespace {
constexpr std::array<VkImageType, kTextureTypeCount> kRdTexTypeToVkImgType = {
    VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_3D, VK_IMAGE_TYPE_2D,
    VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_2D,
};

constexpr std::array<VkSampleCountFlagBits, kTextureSamplesCount> kRdToVkSampleCount = {
    VK_SAMPLE_COUNT_1_BIT,  VK_SAMPLE_COUNT_2_BIT,  VK_SAMPLE_COUNT_4_BIT,  VK_SAMPLE_COUNT_8_BIT,
    VK_SAMPLE_COUNT_16_BIT, VK_SAMPLE_COUNT_32_BIT, VK_SAMPLE_COUNT_64_BIT,
};

constexpr VkSampleCountFlagBits RdToVkSampleCount(TextureSamples samples) {
    return kRdToVkSampleCount[static_cast<std::size_t>(samples)];
}

// TextureType == VkImageViewType.
static_assert(Raw(TextureType::Texture1D) == VK_IMAGE_VIEW_TYPE_1D);
static_assert(Raw(TextureType::Texture2D) == VK_IMAGE_VIEW_TYPE_2D);
static_assert(Raw(TextureType::Texture3D) == VK_IMAGE_VIEW_TYPE_3D);
static_assert(Raw(TextureType::TextureCube) == VK_IMAGE_VIEW_TYPE_CUBE);
static_assert(Raw(TextureType::Texture1DArray) == VK_IMAGE_VIEW_TYPE_1D_ARRAY);
static_assert(Raw(TextureType::Texture2DArray) == VK_IMAGE_VIEW_TYPE_2D_ARRAY);
static_assert(Raw(TextureType::TextureCubeArray) == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY);

// TextureSwizzle == VkComponentSwizzle.
static_assert(Raw(TextureSwizzle::Identity) == VK_COMPONENT_SWIZZLE_IDENTITY);
static_assert(Raw(TextureSwizzle::Zero) == VK_COMPONENT_SWIZZLE_ZERO);
static_assert(Raw(TextureSwizzle::One) == VK_COMPONENT_SWIZZLE_ONE);
static_assert(Raw(TextureSwizzle::R) == VK_COMPONENT_SWIZZLE_R);
static_assert(Raw(TextureSwizzle::G) == VK_COMPONENT_SWIZZLE_G);
static_assert(Raw(TextureSwizzle::B) == VK_COMPONENT_SWIZZLE_B);
static_assert(Raw(TextureSwizzle::A) == VK_COMPONENT_SWIZZLE_A);

// TextureAspectBits == VkImageAspectFlagBits.
static_assert(Raw(TextureAspectBits::Color) == VK_IMAGE_ASPECT_COLOR_BIT);
static_assert(Raw(TextureAspectBits::Depth) == VK_IMAGE_ASPECT_DEPTH_BIT);
static_assert(Raw(TextureAspectBits::Stencil) == VK_IMAGE_ASPECT_STENCIL_BIT);

constexpr std::uint32_t Usage(TextureUsage usage) { return Raw(usage); }

// The usage bits of the attachments a fragment density map applies to.
constexpr std::uint32_t kSubsampledAttachmentUsages =
    Usage(TextureUsage::ColorAttachment) | Usage(TextureUsage::DepthStencilAttachment) |
    Usage(TextureUsage::InputAttachment) | Usage(TextureUsage::DepthResolveAttachment);

VkComponentMapping ToVkComponents(const TextureView &view) {
    VkComponentMapping components = {};
    components.r = static_cast<VkComponentSwizzle>(view.swizzleR);
    components.g = static_cast<VkComponentSwizzle>(view.swizzleG);
    components.b = static_cast<VkComponentSwizzle>(view.swizzleB);
    components.a = static_cast<VkComponentSwizzle>(view.swizzleA);
    return components;
}

constexpr std::uint32_t kFirstMipmap = 0;
constexpr std::uint32_t kOneMipmap = 1;
// Godot's get_shift_from_power_of_2.
std::uint32_t ShiftFromPowerOf2(std::uint32_t value) { return static_cast<std::uint32_t>(std::countr_zero(value)); }
} // namespace

VkSampleCountFlagBits VulkanDriver::EnsureSupportedSampleCount(TextureSamples requestedSampleCount) {
    const VkSampleCountFlags sampleCountFlags = (m_PhysicalDeviceProperties.limits.framebufferColorSampleCounts &
                                                 m_PhysicalDeviceProperties.limits.framebufferDepthSampleCounts);

    if ((sampleCountFlags & RdToVkSampleCount(requestedSampleCount))) {
        // The requested sample count is supported.
        return RdToVkSampleCount(requestedSampleCount);
    }
    // Find the closest lower supported sample count.
    VkSampleCountFlagBits sampleCount = RdToVkSampleCount(requestedSampleCount);
    while (sampleCount > VK_SAMPLE_COUNT_1_BIT) {
        if (sampleCountFlags & sampleCount) {
            return sampleCount;
        }
        sampleCount = static_cast<VkSampleCountFlagBits>(sampleCount >> 1);
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

TextureSamples VulkanDriver::TextureGetNearestSupportedSamples(const TextureFormat &format) {
    return static_cast<TextureSamples>(
        ShiftFromPowerOf2(static_cast<std::uint32_t>(EnsureSupportedSampleCount(format.samples))));
}

DriverTextureId VulkanDriver::TextureCreate(const TextureFormat &format, const TextureView &view) {
    VkImageCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;

    std::vector<VkFormat> vkAllowedFormats;
    VkImageFormatListCreateInfoKHR formatListCreateInfo = {};
    if (!format.shareableFormats.empty()) {
        createInfo.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;

        if (DeviceExtensionEnabled(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME)) {
            vkAllowedFormats.resize(format.shareableFormats.size());
            for (std::size_t i = 0; i < format.shareableFormats.size(); i++) {
                vkAllowedFormats[i] = RdToVkFormat(format.shareableFormats[i]);
            }

            formatListCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR;
            formatListCreateInfo.viewFormatCount = static_cast<std::uint32_t>(format.shareableFormats.size());
            formatListCreateInfo.pViewFormats = vkAllowedFormats.data();

            createInfo.pNext = &formatListCreateInfo;
        }
    }

    if (format.textureType == TextureType::TextureCube || format.textureType == TextureType::TextureCubeArray) {
        createInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
    /*if (format.textureType == TextureType::Texture2D || format.textureType == TextureType::Texture2DArray) {
        createInfo.flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
    }*/

    const bool useSubsampledImages =
        VulkanHooks::GetSingleton() != nullptr && VulkanHooks::GetSingleton()->UseSubsampledImages();
    if (m_FdmCapabilities.attachmentSupported && useSubsampledImages && format.isSubsampled &&
        (format.usageBits & kSubsampledAttachmentUsages)) {
        createInfo.flags |= VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT;
    }

    if (m_FdmCapabilities.offsetSupported &&
        (format.usageBits & (kSubsampledAttachmentUsages | Usage(TextureUsage::VrsAttachment)))) {
        createInfo.flags |= VK_IMAGE_CREATE_FRAGMENT_DENSITY_MAP_OFFSET_BIT_QCOM;
    }

    createInfo.imageType = kRdTexTypeToVkImgType[static_cast<std::size_t>(format.textureType)];

    createInfo.format = RdToVkFormat(format.format);

    createInfo.extent.width = format.width;
    createInfo.extent.height = format.height;
    createInfo.extent.depth = format.depth;

    createInfo.mipLevels = format.mipmaps;
    createInfo.arrayLayers = format.arrayLayers;

    if (TextureGetNearestSupportedSamples(format) != format.samples) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: unsupported sample count");
        return DriverTextureId();
    }
    createInfo.samples = RdToVkSampleCount(format.samples);
    createInfo.tiling =
        (format.usageBits & Usage(TextureUsage::CpuRead)) ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;

    // Usage.
    if ((format.usageBits & Usage(TextureUsage::Sampling))) {
        createInfo.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::Storage))) {
        createInfo.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::ColorAttachment))) {
        createInfo.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if ((format.usageBits &
         (Usage(TextureUsage::DepthStencilAttachment) | Usage(TextureUsage::DepthResolveAttachment)))) {
        createInfo.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::InputAttachment))) {
        createInfo.usage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::VrsAttachment)) &&
        (format.usageBits & kTextureUsageVrsFragmentShadingRateBit)) {
        createInfo.usage |= VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
    }
    if ((format.usageBits & Usage(TextureUsage::VrsAttachment)) &&
        (format.usageBits & kTextureUsageVrsFragmentDensityMapBit)) {
        createInfo.usage |= VK_IMAGE_USAGE_FRAGMENT_DENSITY_MAP_BIT_EXT;
    }
    if ((format.usageBits & Usage(TextureUsage::CanUpdate))) {
        createInfo.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::CanCopyFrom))) {
        createInfo.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::CanCopyTo))) {
        createInfo.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // Allocate memory.

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    const std::uint32_t imageSize = ImageFormatRequiredSize(format.format, format.width, format.height, format.depth,
                                                            format.mipmaps, &width, &height);

    VmaAllocationCreateInfo allocCreateInfo = {};
    allocCreateInfo.flags =
        (format.usageBits & Usage(TextureUsage::CpuRead)) ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : 0;

    if (format.usageBits & Usage(TextureUsage::Transient)) {
        std::uint32_t memoryTypeIndex = 0;
        VmaAllocationCreateInfo lazyMemoryRequirements = allocCreateInfo;
        lazyMemoryRequirements.usage = VMA_MEMORY_USAGE_GPU_LAZILY_ALLOCATED;
        const VkResult result =
            vmaFindMemoryTypeIndex(m_Allocator, UINT32_MAX, &lazyMemoryRequirements, &memoryTypeIndex);
        if (VK_SUCCESS == result) {
            allocCreateInfo = lazyMemoryRequirements;
            createInfo.usage |= VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
            // VUID-VkImageCreateInfo-usage-00963 :
            // If usage includes VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
            // then bits other than VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            // and VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT must not be set.
            createInfo.usage &= (VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT);
        } else {
            allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        }
    } else if (format.usageBits & Usage(TextureUsage::CpuRead)) {
        allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    } else {
        allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    }

    if (imageSize <= kSmallAllocationMaxSize) {
        std::uint32_t memTypeIndex = 0;
        vmaFindMemoryTypeIndexForImageInfo(m_Allocator, &createInfo, &allocCreateInfo, &memTypeIndex);
        allocCreateInfo.pool = FindOrCreateSmallAllocsPool(memTypeIndex);
    }

    // Create.

    VkImage vkImage = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo allocInfo = {};
    const bool extraGpuMemoryTracking = m_ContextDriver->ExtraGpuMemoryTrackingEnabled();

    if (!extraGpuMemoryTracking) {
        allocCreateInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        const VkResult err =
            vmaCreateImage(m_Allocator, &createInfo, &allocCreateInfo, &vkImage, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image in memory for use with extra GPU memory "
                            "tracking (VkResult error {})",
                            Raw(err));
            return DriverTextureId();
        }
    } else {
        VkResult err = vkCreateImage(m_VkDevice, &createInfo,
                                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE), &vkImage);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image (VkResult error {})", Raw(err));
            return DriverTextureId();
        }
        err = vmaAllocateMemoryForImage(m_Allocator, vkImage, &allocCreateInfo, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate memory for Vulkan image (VkResult error {})", Raw(err));
            return DriverTextureId();
        }
        err = vmaBindImageMemory2(m_Allocator, allocation, 0, vkImage, nullptr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't bind memory to Vulkan image (VkResult error {})", Raw(err));
            return DriverTextureId();
        }
    }

    // Create view.

    VkImageViewCreateInfo imageViewCreateInfo = {};
    imageViewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    imageViewCreateInfo.image = vkImage;
    imageViewCreateInfo.viewType = static_cast<VkImageViewType>(format.textureType);
    imageViewCreateInfo.format = RdToVkFormat(view.format);
    imageViewCreateInfo.components = ToVkComponents(view);
    imageViewCreateInfo.subresourceRange.levelCount = createInfo.mipLevels;
    imageViewCreateInfo.subresourceRange.layerCount = createInfo.arrayLayers;
    if ((format.usageBits &
         (Usage(TextureUsage::DepthStencilAttachment) | Usage(TextureUsage::DepthResolveAttachment)))) {
        imageViewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    } else {
        imageViewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    }

    VkImageViewASTCDecodeModeEXT decodeMode;
    if (DeviceExtensionEnabled(VK_EXT_ASTC_DECODE_MODE_EXTENSION_NAME)) {
        if (imageViewCreateInfo.format >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK &&
            imageViewCreateInfo.format <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK) {
            decodeMode.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_ASTC_DECODE_MODE_EXT;
            decodeMode.pNext = nullptr;
            decodeMode.decodeMode = VK_FORMAT_R8G8B8A8_UNORM;
            imageViewCreateInfo.pNext = &decodeMode;
        }
    }

    VkImageView vkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &vkImageView);
    if (err != VK_SUCCESS) {
        if (!extraGpuMemoryTracking) {
            vmaDestroyImage(m_Allocator, vkImage, allocation);
        } else {
            vkDestroyImage(m_VkDevice, vkImage, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE));
            vmaFreeMemory(m_Allocator, allocation);
        }

        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image view (VkResult error {})", Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    TextureInfo *texInfo = VersatileResource::Allocate<TextureInfo>(m_ResourcesAllocator);
    texInfo->vkImage = vkImage;
    texInfo->vkView = vkImageView;
    texInfo->rdFormat = format.format;
    texInfo->vkCreateInfo = createInfo;
    texInfo->vkCreateInfo.pNext = nullptr; // the format list lived on this call's stack
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->vkViewCreateInfo.pNext = nullptr;
    texInfo->allocation.handle = allocation;
    texInfo->isSubsampled = (createInfo.flags & VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT) != 0;
    texInfo->transient = (format.usageBits & Usage(TextureUsage::Transient)) != 0;
    vmaGetAllocationInfo(m_Allocator, texInfo->allocation.handle, &texInfo->allocation.info);

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateImageView: 0x{:X} for 0x{:X}", HandleId(vkImageView), HandleId(vkImage));
    }

    return DriverTextureId{IdOf(texInfo)};
}

DriverTextureId VulkanDriver::TextureCreateFromExtension(std::uint64_t nativeTexture, TextureType type,
                                                         DataFormat format, std::uint32_t arrayLayers,
                                                         bool depthStencil, std::uint32_t mipmaps) {
    VkImage vkImage = HandleOf<VkImage>(nativeTexture);

    // We only need to create a view into the already existing natively-provided texture.

    VkImageViewCreateInfo imageViewCreateInfo = {};
    imageViewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    imageViewCreateInfo.image = vkImage;
    imageViewCreateInfo.viewType = static_cast<VkImageViewType>(type);
    imageViewCreateInfo.format = RdToVkFormat(format);
    imageViewCreateInfo.components.r = VK_COMPONENT_SWIZZLE_R;
    imageViewCreateInfo.components.g = VK_COMPONENT_SWIZZLE_G;
    imageViewCreateInfo.components.b = VK_COMPONENT_SWIZZLE_B;
    imageViewCreateInfo.components.a = VK_COMPONENT_SWIZZLE_A;
    imageViewCreateInfo.subresourceRange.baseMipLevel = kFirstMipmap;
    imageViewCreateInfo.subresourceRange.levelCount = mipmaps;
    imageViewCreateInfo.subresourceRange.layerCount = arrayLayers;
    imageViewCreateInfo.subresourceRange.aspectMask =
        depthStencil ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;

    VkImageView vkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &vkImageView);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image view for extension texture (VkResult error {})",
                        Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    TextureInfo *texInfo = VersatileResource::Allocate<TextureInfo>(m_ResourcesAllocator);
    texInfo->vkView = vkImageView;
    texInfo->rdFormat = format;
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->createdFromExtension = true;
    return DriverTextureId{IdOf(texInfo)};
}

DriverTextureId VulkanDriver::TextureCreateShared(DriverTextureId originalTexture, const TextureView &view) {
    const TextureInfo *ownerTexInfo = As<const TextureInfo>(originalTexture.id);
    if (!ownerTexInfo->allocation.handle && !ownerTexInfo->createdFromExtension) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: a shared texture needs an owner with memory or from an extension");
        return DriverTextureId();
    }
    VkImageViewCreateInfo imageViewCreateInfo = ownerTexInfo->vkViewCreateInfo;
    imageViewCreateInfo.format = RdToVkFormat(view.format);
    imageViewCreateInfo.components = ToVkComponents(view);

    VkImageViewUsageCreateInfo usageInfo = {};
    if (DeviceExtensionEnabled(VK_KHR_MAINTENANCE_2_EXTENSION_NAME)) {
        // May need to make VK_KHR_maintenance2 mandatory and thus has Vulkan 1.1 be our minimum supported version
        // if we require setting this information. Vulkan 1.0 may simply not care.
        if (imageViewCreateInfo.format != ownerTexInfo->vkViewCreateInfo.format) {
            usageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO;
            usageInfo.usage = ownerTexInfo->vkCreateInfo.usage;

            // Certain features may not be available for the format of the view.
            {
                VkFormatProperties properties = {};
                vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, RdToVkFormat(view.format), &properties);
                const VkFormatFeatureFlags &supportedFlags = ownerTexInfo->vkCreateInfo.tiling == VK_IMAGE_TILING_LINEAR
                                                                 ? properties.linearTilingFeatures
                                                                 : properties.optimalTilingFeatures;
                if ((usageInfo.usage & VK_IMAGE_USAGE_STORAGE_BIT) &&
                    !(supportedFlags & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
                    usageInfo.usage &= ~static_cast<std::uint32_t>(VK_IMAGE_USAGE_STORAGE_BIT);
                }
                if ((usageInfo.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &&
                    !(supportedFlags & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) {
                    usageInfo.usage &= ~static_cast<std::uint32_t>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
                }
            }

            imageViewCreateInfo.pNext = &usageInfo;
        }
    }

    VkImageView newVkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &newVkImageView);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image view for shared texture (VkResult error {})",
                        Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    TextureInfo *texInfo = VersatileResource::Allocate<TextureInfo>(m_ResourcesAllocator);
    *texInfo = *ownerTexInfo;
    texInfo->vkView = newVkImageView;
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->vkViewCreateInfo.pNext = nullptr; // the usage info lived on this call's stack
    texInfo->allocation = {};

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateImageView: 0x{:X} for 0x{:X}", HandleId(newVkImageView),
                       HandleId(ownerTexInfo->vkViewCreateInfo.image));
    }

    return DriverTextureId{IdOf(texInfo)};
}

DriverTextureId VulkanDriver::TextureCreateSharedFromSlice(DriverTextureId originalTexture, const TextureView &view,
                                                           TextureSliceType sliceType, std::uint32_t layer,
                                                           std::uint32_t layers, std::uint32_t mipmap,
                                                           std::uint32_t mipmaps) {
    const TextureInfo *ownerTexInfo = As<const TextureInfo>(originalTexture.id);
    if (!ownerTexInfo->allocation.handle && !ownerTexInfo->createdFromExtension) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: a shared texture needs an owner with memory or from an extension");
        return DriverTextureId();
    }

    VkImageViewCreateInfo imageViewCreateInfo = ownerTexInfo->vkViewCreateInfo;
    switch (sliceType) {
    case TextureSliceType::Slice2D: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    } break;
    case TextureSliceType::Slice3D: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
    } break;
    case TextureSliceType::SliceCubemap: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    } break;
    case TextureSliceType::Slice2DArray: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    } break;
    default: {
        return DriverTextureId();
    }
    }
    imageViewCreateInfo.format = RdToVkFormat(view.format);
    imageViewCreateInfo.components = ToVkComponents(view);
    imageViewCreateInfo.subresourceRange.baseMipLevel = mipmap;
    imageViewCreateInfo.subresourceRange.levelCount = mipmaps;
    imageViewCreateInfo.subresourceRange.baseArrayLayer = layer;
    imageViewCreateInfo.subresourceRange.layerCount = layers;

    VkImageView newVkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &newVkImageView);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: couldn't create Vulkan image view for shared texture from slice (VkResult error {})",
            Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    TextureInfo *texInfo = VersatileResource::Allocate<TextureInfo>(m_ResourcesAllocator);
    *texInfo = *ownerTexInfo;
    texInfo->vkView = newVkImageView;
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->allocation = {};

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateImageView: 0x{:X} for 0x{:X} ({} {} {} {})", HandleId(newVkImageView),
                       HandleId(ownerTexInfo->vkViewCreateInfo.image), mipmap, mipmaps, layer, layers);
    }

    return DriverTextureId{IdOf(texInfo)};
}

void VulkanDriver::TextureFree(DriverTextureId texture) {
    TextureInfo *texInfo = As<TextureInfo>(texture.id);
    vkDestroyImageView(m_VkDevice, texInfo->vkView, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW));
    if (texInfo->allocation.handle) {
        if (!m_ContextDriver->ExtraGpuMemoryTrackingEnabled()) {
            vmaDestroyImage(m_Allocator, texInfo->vkViewCreateInfo.image, texInfo->allocation.handle);
        } else {
            vkDestroyImage(m_VkDevice, texInfo->vkImage, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER));
            vmaFreeMemory(m_Allocator, texInfo->allocation.handle);
        }
    }
    VersatileResource::Free(m_ResourcesAllocator, texInfo);
}

std::uint64_t VulkanDriver::TextureGetAllocationSize(DriverTextureId texture) {
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);
    return texInfo->allocation.info.size;
}

void VulkanDriver::TextureGetCopyableLayout(DriverTextureId texture, const TextureSubresource &subresource,
                                            TextureCopyableLayout *layout) {
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);

    const std::uint32_t w = std::max(1u, texInfo->vkCreateInfo.extent.width >> subresource.mipmap);
    const std::uint32_t h = std::max(1u, texInfo->vkCreateInfo.extent.height >> subresource.mipmap);
    const std::uint32_t d = std::max(1u, texInfo->vkCreateInfo.extent.depth >> subresource.mipmap);

    std::uint32_t bw = 0;
    std::uint32_t bh = 0;
    FormatBlockDimensions(texInfo->rdFormat, bw, bh);

    std::uint32_t sbw = 0;
    std::uint32_t sbh = 0;
    *layout = {};
    layout->size = ImageFormatRequiredSize(texInfo->rdFormat, w, h, d, kOneMipmap, &sbw, &sbh);
    layout->rowPitch = layout->size / ((sbh / bh) * d);
}

std::vector<std::uint8_t> VulkanDriver::TextureGetData(DriverTextureId texture, std::uint32_t layer) {
    const TextureInfo *tex = As<const TextureInfo>(texture.id);

    const DataFormat texFormat = tex->rdFormat;
    const std::uint32_t texWidth = tex->vkCreateInfo.extent.width;
    const std::uint32_t texHeight = tex->vkCreateInfo.extent.height;
    const std::uint32_t texDepth = tex->vkCreateInfo.extent.depth;
    const std::uint32_t texMipmaps = tex->vkCreateInfo.mipLevels;

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 0;
    std::uint32_t tightMipSize =
        ImageFormatRequiredSize(texFormat, texWidth, texHeight, texDepth, texMipmaps, &width, &height, &depth);

    std::vector<std::uint8_t> imageData(tightMipSize);

    std::uint32_t blockw = 0;
    std::uint32_t blockh = 0;
    FormatBlockDimensions(texFormat, blockw, blockh);
    const std::uint32_t blockSize = FormatBlockByteSize(texFormat);
    const std::uint32_t pixelSize = FormatPixelSize(texFormat);

    void *dataPtr = nullptr;
    const VkResult err = vmaMapMemory(m_Allocator, tex->allocation.handle, &dataPtr);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't map Vulkan memory for texture (VkResult error {})", Raw(err));
        return {};
    }

    {
        std::uint8_t *w = imageData.data();

        std::uint32_t mipmapOffset = 0;
        for (std::uint32_t mmI = 0; mmI < texMipmaps; mmI++) {
            const std::uint32_t imageTotal =
                ImageFormatRequiredSize(texFormat, texWidth, texHeight, texDepth, mmI + 1, &width, &height, &depth);

            std::uint8_t *writePtrMipmap = w + mipmapOffset;
            tightMipSize = imageTotal - mipmapOffset;

            VkImageSubresource vkSubres = {};
            vkSubres.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            vkSubres.arrayLayer = layer;
            vkSubres.mipLevel = mmI;

            VkSubresourceLayout vkLayout = {};
            vkGetImageSubresourceLayout(m_VkDevice, tex->vkViewCreateInfo.image, &vkSubres, &vkLayout);

            for (std::uint32_t z = 0; z < depth; z++) {
                std::uint8_t *writePtr = writePtrMipmap + z * tightMipSize / depth;
                const std::uint8_t *sliceReadPtr =
                    static_cast<const std::uint8_t *>(dataPtr) + vkLayout.offset + z * vkLayout.depthPitch;

                if (blockSize > 1) {
                    // Compressed.
                    const std::uint32_t lineWidth = (blockSize * (width / blockw));
                    for (std::uint32_t y = 0; y < height / blockh; y++) {
                        const std::uint8_t *rptr = sliceReadPtr + y * vkLayout.rowPitch;
                        std::uint8_t *wptr = writePtr + y * lineWidth;

                        std::memcpy(wptr, rptr, lineWidth);
                    }
                } else {
                    // Uncompressed.
                    for (std::uint32_t y = 0; y < height; y++) {
                        const std::uint8_t *rptr = sliceReadPtr + y * vkLayout.rowPitch;
                        std::uint8_t *wptr = writePtr + y * pixelSize * width;
                        std::memcpy(wptr, rptr, static_cast<std::uint64_t>(pixelSize) * width);
                    }
                }
            }

            mipmapOffset = imageTotal;
        }
    }

    vmaUnmapMemory(m_Allocator, tex->allocation.handle);

    return imageData;
}

TextureUsage VulkanDriver::TextureGetUsagesSupportedByFormat(DataFormat format, bool cpuReadable) {
    if (format >= DataFormat::Astc4x4SfloatBlock && format <= DataFormat::Astc12x12SfloatBlock &&
        !DeviceExtensionEnabled(VK_EXT_TEXTURE_COMPRESSION_ASTC_HDR_EXTENSION_NAME)) {
        // Formats that were introduced later with extensions must not reach vkGetPhysicalDeviceFormatProperties if
        // the extension isn't available. This means it's not supported.
        return TextureUsage::None;
    }
    VkFormatProperties properties = {};
    vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, RdToVkFormat(format), &properties);

    const VkFormatFeatureFlags &flags =
        cpuReadable ? properties.linearTilingFeatures : properties.optimalTilingFeatures;

    // Everything supported by default makes an all-or-nothing check easier for the caller.
    auto supported = static_cast<TextureUsage>(std::numeric_limits<std::uint32_t>::max());

    if (!(flags & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        supported = ClearFlag(supported, TextureUsage::Sampling);
    }
    if (!(flags & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) {
        supported = ClearFlag(supported, TextureUsage::ColorAttachment);
    }
    if (!(flags & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        supported = ClearFlag(supported, TextureUsage::DepthStencilAttachment);
        supported = ClearFlag(supported, TextureUsage::DepthResolveAttachment);
    }
    if (!(flags & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
        supported = ClearFlag(supported, TextureUsage::Storage);
    }
    if (!(flags & VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT)) {
        supported = ClearFlag(supported, TextureUsage::StorageAtomic);
    }
    if (format != DataFormat::R8Uint && format != DataFormat::R8G8Unorm) {
        supported = ClearFlag(supported, TextureUsage::VrsAttachment);
    }

    return supported;
}

bool VulkanDriver::TextureCanMakeSharedWithFormat(DriverTextureId, DataFormat, bool &rawReinterpretation) {
    rawReinterpretation = false;
    return true;
}

/*****************/
/**** SAMPLER ****/
/*****************/

// SamplerRepeat == VkSamplerAddressMode.
static_assert(Raw(SamplerRepeat::Repeat) == VK_SAMPLER_ADDRESS_MODE_REPEAT);
static_assert(Raw(SamplerRepeat::MirroredRepeat) == VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
static_assert(Raw(SamplerRepeat::ClampToEdge) == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
static_assert(Raw(SamplerRepeat::ClampToBorder) == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER);
static_assert(Raw(SamplerRepeat::MirrorClampToEdge) == VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE);

// SamplerBorderColor == VkBorderColor.
static_assert(Raw(SamplerBorderColor::FloatTransparentBlack) == VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK);
static_assert(Raw(SamplerBorderColor::IntTransparentBlack) == VK_BORDER_COLOR_INT_TRANSPARENT_BLACK);
static_assert(Raw(SamplerBorderColor::FloatOpaqueBlack) == VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK);
static_assert(Raw(SamplerBorderColor::IntOpaqueBlack) == VK_BORDER_COLOR_INT_OPAQUE_BLACK);
static_assert(Raw(SamplerBorderColor::FloatOpaqueWhite) == VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE);
static_assert(Raw(SamplerBorderColor::IntOpaqueWhite) == VK_BORDER_COLOR_INT_OPAQUE_WHITE);

DriverSamplerId VulkanDriver::SamplerCreate(const SamplerState &state) {
    VkSamplerCreateInfo samplerCreateInfo = {};
    samplerCreateInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerCreateInfo.pNext = nullptr;
    samplerCreateInfo.flags = 0;
    samplerCreateInfo.magFilter = state.magFilter == SamplerFilter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    samplerCreateInfo.minFilter = state.minFilter == SamplerFilter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    samplerCreateInfo.mipmapMode =
        state.mipFilter == SamplerFilter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerCreateInfo.addressModeU = static_cast<VkSamplerAddressMode>(state.repeatU);
    samplerCreateInfo.addressModeV = static_cast<VkSamplerAddressMode>(state.repeatV);
    samplerCreateInfo.addressModeW = static_cast<VkSamplerAddressMode>(state.repeatW);
    samplerCreateInfo.mipLodBias = state.lodBias;
    samplerCreateInfo.anisotropyEnable = state.useAnisotropy && (m_PhysicalDeviceFeatures.samplerAnisotropy == VK_TRUE);
    samplerCreateInfo.maxAnisotropy = state.anisotropyMax;
    samplerCreateInfo.compareEnable = state.enableCompare;
    samplerCreateInfo.compareOp = static_cast<VkCompareOp>(state.compareOp);
    samplerCreateInfo.minLod = state.minLod;
    samplerCreateInfo.maxLod = state.maxLod;
    samplerCreateInfo.borderColor = static_cast<VkBorderColor>(state.borderColor);
    samplerCreateInfo.unnormalizedCoordinates = state.unnormalizedUvw;

    VkSampler vkSampler = VK_NULL_HANDLE;
    const VkResult res = vkCreateSampler(m_VkDevice, &samplerCreateInfo,
                                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SAMPLER), &vkSampler);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan sampler (VkResult error {})", Raw(res));
        return DriverSamplerId();
    }

    return DriverSamplerId{HandleId(vkSampler)};
}

void VulkanDriver::SamplerFree(DriverSamplerId sampler) {
    vkDestroySampler(m_VkDevice, HandleOf<VkSampler>(sampler.id),
                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SAMPLER));
}

bool VulkanDriver::SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter filter) {
    switch (filter) {
    case SamplerFilter::Nearest: {
        return true;
    }
    case SamplerFilter::Linear: {
        VkFormatProperties properties = {};
        vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, RdToVkFormat(format), &properties);
        return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
    }
    }
    return false;
}

/**********************/
/**** VERTEX ARRAY ****/
/**********************/

DriverVertexFormatId VulkanDriver::VertexFormatCreate(std::span<const VertexAttribute> vertexAttribs,
                                                      const VertexAttributeBindingsMap &vertexBindings) {
    // Pre-bookkeep.
    VertexFormatInfo *vfInfo = VersatileResource::Allocate<VertexFormatInfo>(m_ResourcesAllocator);

    vfInfo->vkBindings.reserve(vertexBindings.size());
    for (const auto &[bindingIndex, binding] : vertexBindings) {
        VkVertexInputBindingDescription vkBinding = {};
        vkBinding.binding = bindingIndex;
        vkBinding.stride = binding.stride;
        vkBinding.inputRate = binding.frequency == VertexFrequency::Instance ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                             : VK_VERTEX_INPUT_RATE_VERTEX;
        vfInfo->vkBindings.push_back(vkBinding);
    }
    vfInfo->vkAttributes.resize(vertexAttribs.size());
    for (std::uint32_t i = 0; i < vertexAttribs.size(); i++) {
        vfInfo->vkAttributes[i] = {};
        vfInfo->vkAttributes[i].binding = vertexAttribs[i].binding;
        vfInfo->vkAttributes[i].location = vertexAttribs[i].location;
        vfInfo->vkAttributes[i].format = RdToVkFormat(vertexAttribs[i].format);
        vfInfo->vkAttributes[i].offset = vertexAttribs[i].offset;
    }

    vfInfo->vkCreateInfo = {};
    vfInfo->vkCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vfInfo->vkCreateInfo.vertexBindingDescriptionCount = static_cast<std::uint32_t>(vfInfo->vkBindings.size());
    vfInfo->vkCreateInfo.pVertexBindingDescriptions = PtrOrNull(vfInfo->vkBindings);
    vfInfo->vkCreateInfo.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(vfInfo->vkAttributes.size());
    vfInfo->vkCreateInfo.pVertexAttributeDescriptions = PtrOrNull(vfInfo->vkAttributes);

    return DriverVertexFormatId{IdOf(vfInfo)};
}

void VulkanDriver::VertexFormatFree(DriverVertexFormatId vertexFormat) {
    VertexFormatInfo *vfInfo = As<VertexFormatInfo>(vertexFormat.id);
    VersatileResource::Free(m_ResourcesAllocator, vfInfo);
}
/******************/
/**** BARRIERS ****/
/******************/

// PipelineStages == VkPipelineStageFlagBits.
static_assert(Raw(PipelineStages::TopOfPipe) == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT);
static_assert(Raw(PipelineStages::DrawIndirect) == VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT);
static_assert(Raw(PipelineStages::VertexInput) == VK_PIPELINE_STAGE_VERTEX_INPUT_BIT);
static_assert(Raw(PipelineStages::VertexShader) == VK_PIPELINE_STAGE_VERTEX_SHADER_BIT);
static_assert(Raw(PipelineStages::TessellationControlShader) == VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT);
static_assert(Raw(PipelineStages::TessellationEvaluationShader) ==
              VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT);
static_assert(Raw(PipelineStages::GeometryShader) == VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT);
static_assert(Raw(PipelineStages::FragmentShader) == VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
static_assert(Raw(PipelineStages::EarlyFragmentTests) == VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
static_assert(Raw(PipelineStages::LateFragmentTests) == VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
static_assert(Raw(PipelineStages::ColorAttachmentOutput) == VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
static_assert(Raw(PipelineStages::ComputeShader) == VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
static_assert(Raw(PipelineStages::BottomOfPipe) == VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
static_assert(Raw(PipelineStages::AllGraphics) == VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT);
static_assert(Raw(PipelineStages::AllCommands) == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
static_assert(Raw(PipelineStages::FragmentShadingRateAttachment) ==
              VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR);
static_assert(Raw(PipelineStages::FragmentDensityProcess) == VK_PIPELINE_STAGE_FRAGMENT_DENSITY_PROCESS_BIT_EXT);
static_assert(Raw(PipelineStages::RayTracingShader) == VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR);
static_assert(Raw(PipelineStages::AccelerationStructureBuild) ==
              VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);

// BarrierAccess == VkAccessFlagBits.
static_assert(Raw(BarrierAccess::IndirectCommandRead) == VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
static_assert(Raw(BarrierAccess::IndexRead) == VK_ACCESS_INDEX_READ_BIT);
static_assert(Raw(BarrierAccess::VertexAttributeRead) == VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT);
static_assert(Raw(BarrierAccess::UniformRead) == VK_ACCESS_UNIFORM_READ_BIT);
static_assert(Raw(BarrierAccess::InputAttachmentRead) == VK_ACCESS_INPUT_ATTACHMENT_READ_BIT);
static_assert(Raw(BarrierAccess::ShaderRead) == VK_ACCESS_SHADER_READ_BIT);
static_assert(Raw(BarrierAccess::ShaderWrite) == VK_ACCESS_SHADER_WRITE_BIT);
static_assert(Raw(BarrierAccess::ColorAttachmentRead) == VK_ACCESS_COLOR_ATTACHMENT_READ_BIT);
static_assert(Raw(BarrierAccess::ColorAttachmentWrite) == VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
static_assert(Raw(BarrierAccess::DepthStencilAttachmentRead) == VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
static_assert(Raw(BarrierAccess::DepthStencilAttachmentWrite) == VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
static_assert(Raw(BarrierAccess::HostRead) == VK_ACCESS_HOST_READ_BIT);
static_assert(Raw(BarrierAccess::HostWrite) == VK_ACCESS_HOST_WRITE_BIT);
static_assert(Raw(BarrierAccess::MemoryRead) == VK_ACCESS_MEMORY_READ_BIT);
static_assert(Raw(BarrierAccess::MemoryWrite) == VK_ACCESS_MEMORY_WRITE_BIT);
static_assert(Raw(BarrierAccess::FragmentShadingRateAttachmentRead) ==
              VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR);
static_assert(Raw(BarrierAccess::FragmentDensityMapAttachmentRead) == VK_ACCESS_FRAGMENT_DENSITY_MAP_READ_BIT_EXT);
static_assert(Raw(BarrierAccess::AccelerationStructureRead) == VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR);
static_assert(Raw(BarrierAccess::AccelerationStructureWrite) == VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);

namespace {
VkPipelineStageFlags RemovePipelineStageShaderBits(VkPipelineStageFlags flags) {
    flags &= ~(VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
               VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT | VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT |
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    return flags;
}

constexpr VkDependencyFlags kNoDependencyFlags = 0;
constexpr std::uint32_t kNoBarriers = 0;
} // namespace

void VulkanDriver::CommandPipelineBarrier(DriverCommandBufferId commandBuffer, PipelineStages srcStages,
                                          PipelineStages dstStages, std::span<const MemoryAccessBarrier> memoryBarriers,
                                          std::span<const BufferBarrier> bufferBarriers,
                                          std::span<const TextureBarrier> textureBarriers,
                                          std::span<const AccelerationStructureBarrier> accelerationStructureBarriers) {
    std::vector<VkMemoryBarrier> vkMemoryBarriers(memoryBarriers.size());
    for (std::uint32_t i = 0; i < memoryBarriers.size(); i++) {
        vkMemoryBarriers[i] = {};
        vkMemoryBarriers[i].sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        vkMemoryBarriers[i].srcAccessMask =
            RdToVkAccessFlags(memoryBarriers[i].srcAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkMemoryBarriers[i].dstAccessMask =
            RdToVkAccessFlags(memoryBarriers[i].dstAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    }

    std::vector<VkBufferMemoryBarrier> vkBufferBarriers(bufferBarriers.size());
    for (std::uint32_t i = 0; i < bufferBarriers.size(); i++) {
        vkBufferBarriers[i] = {};
        vkBufferBarriers[i].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        vkBufferBarriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkBufferBarriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkBufferBarriers[i].srcAccessMask =
            RdToVkAccessFlags(bufferBarriers[i].srcAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkBufferBarriers[i].dstAccessMask =
            RdToVkAccessFlags(bufferBarriers[i].dstAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkBufferBarriers[i].buffer = As<const BufferInfo>(bufferBarriers[i].buffer.id)->vkBuffer;
        vkBufferBarriers[i].offset = bufferBarriers[i].offset;
        vkBufferBarriers[i].size = bufferBarriers[i].size;
    }

    std::vector<VkImageMemoryBarrier> vkImageBarriers(textureBarriers.size());
    for (std::uint32_t i = 0; i < textureBarriers.size(); i++) {
        const TextureInfo *texInfo = As<const TextureInfo>(textureBarriers[i].texture.id);
        vkImageBarriers[i] = {};
        vkImageBarriers[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        vkImageBarriers[i].srcAccessMask = RdToVkAccessFlags(textureBarriers[i].srcAccess);
        vkImageBarriers[i].dstAccessMask = RdToVkAccessFlags(textureBarriers[i].dstAccess);
        vkImageBarriers[i].oldLayout = RdToVkLayout(textureBarriers[i].prevLayout);
        vkImageBarriers[i].newLayout = RdToVkLayout(textureBarriers[i].nextLayout);
        vkImageBarriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkImageBarriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkImageBarriers[i].image = texInfo->vkViewCreateInfo.image;
        vkImageBarriers[i].subresourceRange.aspectMask =
            static_cast<VkImageAspectFlags>(Raw(textureBarriers[i].subresources.aspect));
        vkImageBarriers[i].subresourceRange.baseMipLevel = textureBarriers[i].subresources.baseMipmap;
        vkImageBarriers[i].subresourceRange.levelCount = textureBarriers[i].subresources.mipmapCount;
        vkImageBarriers[i].subresourceRange.baseArrayLayer = textureBarriers[i].subresources.baseLayer;
        vkImageBarriers[i].subresourceRange.layerCount = textureBarriers[i].subresources.layerCount;
    }

    const VkPipelineStageFlags srcStageFlags = RdToVkPipelineStages(srcStages);
    const VkPipelineStageFlags dstStageFlags = RdToVkPipelineStages(dstStages);
    VkPipelineStageFlags accelSrcStages = srcStageFlags;
    VkPipelineStageFlags accelDstStages = dstStageFlags;

    std::vector<VkBufferMemoryBarrier> vkAccelBarriers(accelerationStructureBarriers.size());
    for (std::uint32_t i = 0; i < accelerationStructureBarriers.size(); i++) {
        const VkAccessFlags srcAccess = RdToVkAccessFlags(accelerationStructureBarriers[i].srcAccess);
        const VkAccessFlags dstAccess = RdToVkAccessFlags(accelerationStructureBarriers[i].dstAccess);

        if (!m_RayQuerySupport) {
            // If the rayQuery feature is not enabled and a memory barrier srcAccessMask includes
            // VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR, srcStageMask must not include any of the
            // VK_PIPELINE_STAGE_*_SHADER_BIT stages except VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR
            if ((srcAccess & VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR) != 0) {
                accelSrcStages &= RemovePipelineStageShaderBits(accelSrcStages);
            }

            // If the rayQuery feature is not enabled and a memory barrier dstAccessMask includes
            // VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR, dstStageMask must not include any of the
            // VK_PIPELINE_STAGE_*_SHADER_BIT stages except VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR
            if ((dstAccess & VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR) != 0) {
                accelDstStages = RemovePipelineStageShaderBits(accelDstStages);
            }
        }

        const AccelerationStructureInfo *accelInfo =
            As<const AccelerationStructureInfo>(accelerationStructureBarriers[i].accelerationStructure.id);
        vkAccelBarriers[i] = {};
        vkAccelBarriers[i].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        vkAccelBarriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkAccelBarriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkAccelBarriers[i].srcAccessMask = srcAccess;
        vkAccelBarriers[i].dstAccessMask = dstAccess;
        vkAccelBarriers[i].buffer = As<const BufferInfo>(accelInfo->buffer.id)->vkBuffer;
        vkAccelBarriers[i].offset = accelerationStructureBarriers[i].offset;
        vkAccelBarriers[i].size = accelerationStructureBarriers[i].size;
    }

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCmdPipelineBarrier MEMORY {} BUFFER {} TEXTURE {} ACCELERATION STRUCTURE {}",
                       memoryBarriers.size(), bufferBarriers.size(), textureBarriers.size(),
                       accelerationStructureBarriers.size());
        for (std::uint32_t i = 0; i < memoryBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkMemoryBarrier #{} src 0x{:X} dst 0x{:X}", i,
                           vkMemoryBarriers[i].srcAccessMask, vkMemoryBarriers[i].dstAccessMask);
        }

        for (std::uint32_t i = 0; i < bufferBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkBufferMemoryBarrier #{} src 0x{:X} dst 0x{:X} buffer 0x{:x}", i,
                           vkBufferBarriers[i].srcAccessMask, vkBufferBarriers[i].dstAccessMask,
                           HandleId(vkBufferBarriers[i].buffer));
        }

        for (std::uint32_t i = 0; i < textureBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkImageMemoryBarrier #{} src 0x{:X} dst 0x{:X} image 0x{:x} old {} new "
                           "{} ({} {} {} {})",
                           i, vkImageBarriers[i].srcAccessMask, vkImageBarriers[i].dstAccessMask,
                           HandleId(vkImageBarriers[i].image), Raw(vkImageBarriers[i].oldLayout),
                           Raw(vkImageBarriers[i].newLayout), vkImageBarriers[i].subresourceRange.baseMipLevel,
                           vkImageBarriers[i].subresourceRange.levelCount,
                           vkImageBarriers[i].subresourceRange.baseArrayLayer,
                           vkImageBarriers[i].subresourceRange.layerCount);
        }

        for (std::uint32_t i = 0; i < accelerationStructureBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkBufferMemoryBarrier #{} src 0x{:X} dst 0x{:X} acceleration structure "
                           "buffer 0x{:x}",
                           i, vkAccelBarriers[i].srcAccessMask, vkAccelBarriers[i].dstAccessMask,
                           HandleId(vkAccelBarriers[i].buffer));
        }
    }

    const CommandBufferInfo *commandBufferInfo = As<const CommandBufferInfo>(commandBuffer.id);
    vkCmdPipelineBarrier(commandBufferInfo->vkCommandBuffer, srcStageFlags, dstStageFlags, kNoDependencyFlags,
                         static_cast<std::uint32_t>(memoryBarriers.size()), PtrOrNull(vkMemoryBarriers),
                         static_cast<std::uint32_t>(bufferBarriers.size()), PtrOrNull(vkBufferBarriers),
                         static_cast<std::uint32_t>(textureBarriers.size()), PtrOrNull(vkImageBarriers));

    if (!accelerationStructureBarriers.empty()) {
        vkCmdPipelineBarrier(commandBufferInfo->vkCommandBuffer, accelSrcStages, accelDstStages, kNoDependencyFlags,
                             kNoBarriers, nullptr, static_cast<std::uint32_t>(accelerationStructureBarriers.size()),
                             PtrOrNull(vkAccelBarriers), kNoBarriers, nullptr);
    }
}

/****************/
/**** FENCES ****/
/****************/

namespace {
constexpr std::uint32_t kOneFence = 1;
constexpr VkBool32 kWaitAll = VK_TRUE;
constexpr std::uint64_t kWaitForever = UINT64_MAX;
} // namespace

DriverFenceId VulkanDriver::FenceCreate() {
    VkFence vkFence = VK_NULL_HANDLE;
    VkFenceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    const VkResult err =
        vkCreateFence(m_VkDevice, &createInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FENCE), &vkFence);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan fence (VkResult error {})", Raw(err));
        return DriverFenceId();
    }

    auto *fence = new Fence();
    fence->vkFence = vkFence;
    fence->queueSignaledFrom = nullptr;
    return DriverFenceId{IdOf(fence)};
}

Core::Result<void> VulkanDriver::FenceWait(DriverFenceId fenceId) {
    Fence *fence = As<Fence>(fenceId.id);
    const VkResult fenceStatus = vkGetFenceStatus(m_VkDevice, fence->vkFence);
    if (fenceStatus == VK_NOT_READY) {
        const VkResult err = vkWaitForFences(m_VkDevice, kOneFence, &fence->vkFence, kWaitAll, kWaitForever);
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't wait for Vulkan fence (VkResult error {}).", Raw(err)));
        }
    }

    const VkResult err = vkResetFences(m_VkDevice, kOneFence, &fence->vkFence);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't reset Vulkan fence (VkResult error {}).", Raw(err)));
    }

    if (fence->queueSignaledFrom != nullptr) {
        // Release all semaphores that the command queue associated to the fence waited on the last time it was
        // submitted.
        std::vector<std::pair<Fence *, std::uint32_t>> &pairs = fence->queueSignaledFrom->imageSemaphoresForFences;
        std::uint32_t i = 0;
        while (i < pairs.size()) {
            if (pairs[i].first == fence) {
                ReleaseImageSemaphore(fence->queueSignaledFrom, pairs[i].second, true);
                fence->queueSignaledFrom->freeImageSemaphores.push_back(pairs[i].second);
                pairs.erase(pairs.begin() + i);
            } else {
                i++;
            }
        }

        fence->queueSignaledFrom = nullptr;
    }

    return {};
}

void VulkanDriver::FenceFree(DriverFenceId fenceId) {
    Fence *fence = As<Fence>(fenceId.id);
    vkDestroyFence(m_VkDevice, fence->vkFence, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FENCE));
    delete fence;
}

/********************/
/**** SEMAPHORES ****/
/********************/

DriverSemaphoreId VulkanDriver::SemaphoreCreate() {
    VkSemaphore semaphore = VK_NULL_HANDLE;
    VkSemaphoreCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    const VkResult err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &semaphore);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan semaphore (VkResult error {})", Raw(err));
        return DriverSemaphoreId();
    }

    return DriverSemaphoreId{HandleId(semaphore)};
}

void VulkanDriver::SemaphoreFree(DriverSemaphoreId semaphore) {
    vkDestroySemaphore(m_VkDevice, HandleOf<VkSemaphore>(semaphore.id),
                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));
}
/******************/
/**** COMMANDS ****/
/******************/

// ----- QUEUE FAMILY -----

namespace {
// Since 0 is a valid index and we use 0 as the error case, family IDs start from 1 instead.
constexpr std::uint64_t kFamilyIdOffset = 1;
constexpr std::uint32_t kNoIndex = UINT32_MAX;
constexpr std::uint32_t kOneSubmit = 1;
constexpr std::uint32_t kOneCommandBuffer = 1;
} // namespace

DriverCommandQueueFamilyId VulkanDriver::CommandQueueFamilyGet(CommandQueueFamilyBits commandQueueFamilyBits,
                                                               SurfaceId surface) {
    // Pick the queue with the least amount of bits that can fulfill the requirements.
    VkQueueFlags pickedQueueFlags = VK_QUEUE_FLAG_BITS_MAX_ENUM;
    std::uint32_t pickedFamilyIndex = kNoIndex;
    for (std::uint32_t i = 0; i < m_QueueFamilyProperties.size(); i++) {
        if (m_QueueFamilies[i].empty()) {
            // Ignore empty queue families.
            continue;
        }

        if (surface && !m_ContextDriver->QueueFamilySupportsPresent(m_PhysicalDevice, i, surface)) {
            // Present is not an actual bit but something that must be queried manually.
            continue;
        }

        // Preferring a queue with less bits will get us closer to getting a queue that performs better for our
        // requirements. For example, dedicated compute and transfer queues are usually indicated as such.
        const VkQueueFlags optionQueueFlags = m_QueueFamilyProperties[i].queueFlags;
        const bool includesAllBits = (Raw(commandQueueFamilyBits) & optionQueueFlags) == Raw(commandQueueFamilyBits);
        const bool preferLessBits = optionQueueFlags < pickedQueueFlags;
        if (includesAllBits && preferLessBits) {
            pickedFamilyIndex = i;
            pickedQueueFlags = optionQueueFlags;
        }
    }

    if (pickedFamilyIndex >= m_QueueFamilyProperties.size()) {
        return DriverCommandQueueFamilyId();
    }

    // Since 0 is a valid index and we use 0 as the error case, we make the index start from 1 instead.
    return DriverCommandQueueFamilyId{pickedFamilyIndex + kFamilyIdOffset};
}

// ----- QUEUE -----

DriverCommandQueueId VulkanDriver::CommandQueueCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                                      bool identifyAsMainQueue) {
    RUNIC_ASSERT(commandQueueFamily.id != 0);

    // Make a virtual queue on top of a real queue. Use the queue from the family with the least amount of virtual
    // queues created.
    const auto familyIndex = static_cast<std::uint32_t>(commandQueueFamily.id - kFamilyIdOffset);
    std::vector<Queue> &queueFamily = m_QueueFamilies[familyIndex];
    std::uint32_t pickedQueueIndex = kNoIndex;
    std::uint32_t pickedVirtualCount = kNoIndex;
    for (std::uint32_t i = 0; i < queueFamily.size(); i++) {
        if (queueFamily[i].virtualCount < pickedVirtualCount) {
            pickedQueueIndex = i;
            pickedVirtualCount = queueFamily[i].virtualCount;
        }
    }

    if (pickedQueueIndex >= queueFamily.size()) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't find a Vulkan command queue in the picked family");
        return DriverCommandQueueId();
    }

    // Create the virtual queue.
    auto *commandQueue = new CommandQueue();
    commandQueue->queueFamily = familyIndex;
    commandQueue->queueIndex = pickedQueueIndex;
    queueFamily[pickedQueueIndex].virtualCount++;

    // If is was identified as the main queue and a hook is active, indicate it as such to the hook.
    if (identifyAsMainQueue && (VulkanHooks::GetSingleton() != nullptr)) {
        VulkanHooks::GetSingleton()->SetDirectQueueFamilyAndIndex(familyIndex, pickedQueueIndex);
    }

    return DriverCommandQueueId{IdOf(commandQueue)};
}

Core::Result<void> VulkanDriver::CommandQueueExecuteAndPresent(DriverCommandQueueId commandQueueId,
                                                               std::span<const DriverSemaphoreId> waitSemaphores,
                                                               std::span<const DriverCommandBufferId> commandBuffers,
                                                               std::span<const DriverSemaphoreId> commandSemaphores,
                                                               DriverFenceId commandFence,
                                                               std::span<const DriverSwapChainId> swapChains) {
    RUNIC_ASSERT(commandQueueId.id != 0);

    VkResult err = VK_SUCCESS;
    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);
    Queue &deviceQueue = m_QueueFamilies[commandQueue->queueFamily][commandQueue->queueIndex];
    Fence *fence = As<Fence>(commandFence.id);
    VkFence vkFence = (fence != nullptr) ? fence->vkFence : VK_NULL_HANDLE;

    thread_local std::vector<VkSemaphore> tWaitSemaphores;
    thread_local std::vector<VkPipelineStageFlags> tWaitSemaphoresStages;
    tWaitSemaphores.clear();
    tWaitSemaphoresStages.clear();

    if (!commandQueue->pendingSemaphoresForExecute.empty()) {
        for (std::uint32_t i = 0; i < commandQueue->pendingSemaphoresForExecute.size(); i++) {
            VkSemaphore waitSemaphore = commandQueue->imageSemaphores[commandQueue->pendingSemaphoresForExecute[i]];
            tWaitSemaphores.push_back(waitSemaphore);
            tWaitSemaphoresStages.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        }

        commandQueue->pendingSemaphoresForExecute.clear();
    }

    for (std::uint32_t i = 0; i < waitSemaphores.size(); i++) {
        // FIXME: Allow specifying the stage mask in more detail.
        tWaitSemaphores.push_back(HandleOf<VkSemaphore>(waitSemaphores[i].id));
        tWaitSemaphoresStages.push_back(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }

    if (!m_PendingFlushes.allocations.empty()) {
        // We must do this now, even if commandBuffers is empty; because afterwards m_PendingFlushes.allocations
        // could become dangling. We cannot delay this call for the next frame(s).
        err = vmaFlushAllocations(m_Allocator, static_cast<std::uint32_t>(m_PendingFlushes.allocations.size()),
                                  m_PendingFlushes.allocations.data(), m_PendingFlushes.offsets.data(),
                                  m_PendingFlushes.sizes.data());
        m_PendingFlushes.allocations.clear();
        m_PendingFlushes.offsets.clear();
        m_PendingFlushes.sizes.clear();
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't flush Vulkan memory allocations (VkResult error {}).", Raw(err)));
        }
    }

    if (!commandBuffers.empty()) {
        thread_local std::vector<VkCommandBuffer> tCommandBuffers;
        thread_local std::vector<VkSemaphore> tPresentSemaphores;
        thread_local std::vector<VkSemaphore> tSignalSemaphores;
        tCommandBuffers.clear();
        tPresentSemaphores.clear();
        tSignalSemaphores.clear();

        for (std::uint32_t i = 0; i < commandBuffers.size(); i++) {
            const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBuffers[i].id);
            tCommandBuffers.push_back(commandBuffer->vkCommandBuffer);
        }

        for (std::uint32_t i = 0; i < commandSemaphores.size(); i++) {
            tSignalSemaphores.push_back(HandleOf<VkSemaphore>(commandSemaphores[i].id));
        }

        for (std::uint32_t i = 0; i < swapChains.size(); i++) {
            const SwapChain *swapChain = As<const SwapChain>(swapChains[i].id);
            VkSemaphore semaphore = swapChain->presentSemaphores[swapChain->imageIndex];
            tPresentSemaphores.push_back(semaphore);
            tSignalSemaphores.push_back(semaphore);
        }

        VkSubmitInfo submitInfo = {};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.waitSemaphoreCount = static_cast<std::uint32_t>(tWaitSemaphores.size());
        submitInfo.pWaitSemaphores = PtrOrNull(tWaitSemaphores);
        submitInfo.pWaitDstStageMask = PtrOrNull(tWaitSemaphoresStages);
        submitInfo.commandBufferCount = static_cast<std::uint32_t>(tCommandBuffers.size());
        submitInfo.pCommandBuffers = PtrOrNull(tCommandBuffers);
        submitInfo.signalSemaphoreCount = static_cast<std::uint32_t>(tSignalSemaphores.size());
        submitInfo.pSignalSemaphores = PtrOrNull(tSignalSemaphores);

        {
            std::lock_guard lock(deviceQueue.submitMutex);
            err = vkQueueSubmit(deviceQueue.queue, kOneSubmit, &submitInfo, vkFence);
        }

        if (err == VK_ERROR_DEVICE_LOST) {
            PrintLostDeviceInfo();
            RUNIC_LOG_ERROR("RUNIC: vulkan: Vulkan device was lost. This could be due to a driver issue, a hardware "
                            "issue, or the driver resetting itself because it was unresponsive for too long (TDR).");
            std::abort(); // Godot's CRASH_NOW_MSG
        }
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't submit to Vulkan queue (VkResult error {}).", Raw(err)));
        }

        if (fence != nullptr && !commandQueue->pendingSemaphoresForFence.empty()) {
            fence->queueSignaledFrom = commandQueue;

            // Indicate to the fence that it should release the semaphores that were waited on this submission the
            // next time the fence is waited on.
            for (std::uint32_t i = 0; i < commandQueue->pendingSemaphoresForFence.size(); i++) {
                commandQueue->imageSemaphoresForFences.emplace_back(fence, commandQueue->pendingSemaphoresForFence[i]);
            }

            commandQueue->pendingSemaphoresForFence.clear();
        }

        if (!tPresentSemaphores.empty()) {
            // If command buffers were executed, swap chains must wait on the present semaphore used by the command
            // queue.
            tWaitSemaphores = tPresentSemaphores;
        }
    }

    if (!swapChains.empty()) {
        thread_local std::vector<VkSwapchainKHR> tSwapchains;
        thread_local std::vector<std::uint32_t> tImageIndices;
        thread_local std::vector<VkResult> tResults;
        tSwapchains.clear();
        tImageIndices.clear();

        for (std::uint32_t i = 0; i < swapChains.size(); i++) {
            SwapChain *swapChain = As<SwapChain>(swapChains[i].id);
            tSwapchains.push_back(swapChain->vkSwapchain);
            RUNIC_ASSERT(swapChain->imageIndex < swapChain->images.size());
            tImageIndices.push_back(swapChain->imageIndex);
        }

        tResults.resize(tSwapchains.size());

        VkPresentInfoKHR presentInfo = {};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = static_cast<std::uint32_t>(tWaitSemaphores.size());
        presentInfo.pWaitSemaphores = PtrOrNull(tWaitSemaphores);
        presentInfo.swapchainCount = static_cast<std::uint32_t>(tSwapchains.size());
        presentInfo.pSwapchains = tSwapchains.data();
        presentInfo.pImageIndices = tImageIndices.data();
        presentInfo.pResults = tResults.data();

        {
            std::lock_guard lock(deviceQueue.submitMutex);
            err = m_DeviceFunctions.QueuePresentKHR(deviceQueue.queue, &presentInfo);
        }

        // Set the index to an invalid value. If any of the swap chains returned out of date, indicate it should be
        // resized the next time it's acquired.
        bool anyResultIsOutOfDate = false;
        for (std::uint32_t i = 0; i < swapChains.size(); i++) {
            SwapChain *swapChain = As<SwapChain>(swapChains[i].id);
            swapChain->imageIndex = kNoIndex;
            if (tResults[i] == VK_ERROR_OUT_OF_DATE_KHR) {
                m_ContextDriver->SurfaceSetNeedsResize(swapChain->surface, true);
                anyResultIsOutOfDate = true;
            }
        }

        if (anyResultIsOutOfDate || err == VK_ERROR_OUT_OF_DATE_KHR) {
            // It is possible for presentation to fail with out of date while acquire might've succeeded previously.
            // This case will be considered a silent failure as it can be triggered easily by resizing a window in the
            // OS natively.
            return Core::Fail("out of date");
        }

        // Handling VK_SUBOPTIMAL_KHR the same as VK_SUCCESS is completely intentional.
        //
        // Godot does not currently support native rotation in Android when creating the swap chain. It intentionally
        // uses VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR instead of the current transform bits available in the surface
        // capabilities. Choosing the transform that leads to optimal presentation leads to distortion that makes the
        // application unusable, as the rotation of all the content is not handled at the moment.
        //
        // VK_SUBOPTIMAL_KHR is accepted as a successful case even if it's not the most efficient solution to work
        // around this problem. This behavior should not be changed unless the swap chain recreation uses the current
        // transform bits, as it'll lead to very low performance in Android by entering an endless loop where it'll
        // always resize the swap chain every frame.

        if (err != VK_SUCCESS && err != VK_SUBOPTIMAL_KHR) {
            return Core::Fail("Couldn't present to Vulkan queue (VkResult error " + GetVulkanResult(err) + ").");
        }
    }

    return {};
}

void VulkanDriver::CommandQueueFree(DriverCommandQueueId commandQueueId) {
    RUNIC_ASSERT(commandQueueId);

    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);

    // Erase all the semaphores used for image acquisition.
    for (VkSemaphore semaphore : commandQueue->imageSemaphores) {
        vkDestroySemaphore(m_VkDevice, semaphore, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));
    }

    // Retrieve the queue family corresponding to the virtual queue.
    RUNIC_ASSERT(commandQueue->queueFamily < m_QueueFamilies.size());
    std::vector<Queue> &queueFamily = m_QueueFamilies[commandQueue->queueFamily];

    // Decrease the virtual queue count.
    RUNIC_ASSERT(commandQueue->queueIndex < queueFamily.size());
    RUNIC_ASSERT(queueFamily[commandQueue->queueIndex].virtualCount > 0);
    queueFamily[commandQueue->queueIndex].virtualCount--;

    // Destroy the virtual queue structure.
    delete commandQueue;
}

// ----- POOL -----

DriverCommandPoolId VulkanDriver::CommandPoolCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                                    CommandBufferType commandBufferType) {
    RUNIC_ASSERT(commandQueueFamily.id != 0);

    const auto familyIndex = static_cast<std::uint32_t>(commandQueueFamily.id - kFamilyIdOffset);
    VkCommandPoolCreateInfo cmdPoolInfo = {};
    cmdPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cmdPoolInfo.queueFamilyIndex = familyIndex;

    if (!kCommandPoolResetEnabled) {
        cmdPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    }

    VkCommandPool vkCommandPool = VK_NULL_HANDLE;
    const VkResult res = vkCreateCommandPool(
        m_VkDevice, &cmdPoolInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_COMMAND_POOL), &vkCommandPool);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan command pool (VkResult error {})", Raw(res));
        return DriverCommandPoolId();
    }

    auto *commandPool = new CommandPool();
    commandPool->vkCommandPool = vkCommandPool;
    commandPool->bufferType = commandBufferType;
    return DriverCommandPoolId{IdOf(commandPool)};
}

bool VulkanDriver::CommandPoolReset(DriverCommandPoolId commandPoolId) {
    RUNIC_ASSERT(commandPoolId);

    CommandPool *commandPool = As<CommandPool>(commandPoolId.id);
    constexpr VkCommandPoolResetFlags kKeepResources = 0;
    const VkResult err = vkResetCommandPool(m_VkDevice, commandPool->vkCommandPool, kKeepResources);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't reset Vulkan command pool (VkResult error {})", Raw(err));
        return false;
    }

    return true;
}

void VulkanDriver::CommandPoolFree(DriverCommandPoolId commandPoolId) {
    RUNIC_ASSERT(commandPoolId);

    CommandPool *commandPool = As<CommandPool>(commandPoolId.id);
    for (CommandBufferInfo *commandBuffer : commandPool->commandBuffersCreated) {
        VersatileResource::Free(m_ResourcesAllocator, commandBuffer);
    }

    vkDestroyCommandPool(m_VkDevice, commandPool->vkCommandPool,
                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_COMMAND_POOL));
    delete commandPool;
}

// ----- BUFFER -----

DriverCommandBufferId VulkanDriver::CommandBufferCreate(DriverCommandPoolId commandPoolId) {
    RUNIC_ASSERT(commandPoolId);

    CommandPool *commandPool = As<CommandPool>(commandPoolId.id);
    VkCommandBufferAllocateInfo cmdBufInfo = {};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdBufInfo.commandPool = commandPool->vkCommandPool;
    cmdBufInfo.commandBufferCount = kOneCommandBuffer;

    if (commandPool->bufferType == CommandBufferType::Secondary) {
        cmdBufInfo.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    } else {
        cmdBufInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    }

    VkCommandBuffer vkCommandBuffer = VK_NULL_HANDLE;
    const VkResult err = vkAllocateCommandBuffers(m_VkDevice, &cmdBufInfo, &vkCommandBuffer);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate Vulkan command buffer (VkResult error {})", Raw(err));
        return DriverCommandBufferId();
    }

    CommandBufferInfo *commandBuffer = VersatileResource::Allocate<CommandBufferInfo>(m_ResourcesAllocator);
    commandBuffer->vkCommandBuffer = vkCommandBuffer;
    commandPool->commandBuffersCreated.push_back(commandBuffer);
    return DriverCommandBufferId{IdOf(commandBuffer)};
}

bool VulkanDriver::CommandBufferBegin(DriverCommandBufferId commandBufferId) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);

    VkCommandBufferBeginInfo cmdBufBeginInfo = {};
    cmdBufBeginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    cmdBufBeginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    const VkResult err = vkBeginCommandBuffer(commandBuffer->vkCommandBuffer, &cmdBufBeginInfo);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't begin Vulkan command buffer (VkResult error {})", Raw(err));
        return false;
    }

    return true;
}

bool VulkanDriver::CommandBufferBeginSecondary(DriverCommandBufferId commandBufferId, DriverRenderPassId renderPassId,
                                               std::uint32_t subpass, DriverFramebufferId framebufferId) {
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);

    VkCommandBufferInheritanceInfo inheritanceInfo = {};
    inheritanceInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
    inheritanceInfo.renderPass = renderPass->vkRenderPass;
    inheritanceInfo.subpass = subpass;
    inheritanceInfo.framebuffer = framebuffer->vkFramebuffer;

    VkCommandBufferBeginInfo cmdBufBeginInfo = {};
    cmdBufBeginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    cmdBufBeginInfo.flags =
        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    cmdBufBeginInfo.pInheritanceInfo = &inheritanceInfo;

    const VkResult err = vkBeginCommandBuffer(commandBuffer->vkCommandBuffer, &cmdBufBeginInfo);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't begin Vulkan command buffer (VkResult error {})", Raw(err));
        return false;
    }

    return true;
}

void VulkanDriver::CommandBufferEnd(DriverCommandBufferId commandBufferId) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    vkEndCommandBuffer(commandBuffer->vkCommandBuffer);
}

void VulkanDriver::CommandBufferExecuteSecondary(DriverCommandBufferId commandBufferId,
                                                 std::span<const DriverCommandBufferId> secondaryCommandBuffers) {
    thread_local std::vector<VkCommandBuffer> tSecondaryCommandBuffers;
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    tSecondaryCommandBuffers.resize(secondaryCommandBuffers.size());
    for (std::uint32_t i = 0; i < secondaryCommandBuffers.size(); i++) {
        CommandBufferInfo *secondaryCommandBuffer = As<CommandBufferInfo>(secondaryCommandBuffers[i].id);
        tSecondaryCommandBuffers[i] = secondaryCommandBuffer->vkCommandBuffer;
    }

    vkCmdExecuteCommands(commandBuffer->vkCommandBuffer, static_cast<std::uint32_t>(secondaryCommandBuffers.size()),
                         PtrOrNull(tSecondaryCommandBuffers));
}
/********************/
/**** SWAP CHAIN ****/
/********************/

namespace {
struct FormatCandidate {
    VkFormat format;
    VkColorSpaceKHR colorspace;
    ColorSpace rddColorspace;
};

// Godot's OS::is_layered_allowed: Runic windows are never layered (transparent to the desktop).
constexpr bool kLayeredAllowed = false;
constexpr std::uint32_t kUndefinedExtent = 0xFFFFFFFF;
constexpr std::uint32_t kOneLayer = 1;
constexpr std::uint32_t kOneAttachment = 1;
constexpr int kRotation0 = 0;
constexpr int kRotation90 = 90;
constexpr int kRotation180 = 180;
constexpr int kRotation270 = 270;
constexpr std::uint64_t kAcquireTimeout = UINT64_MAX;

// The formats a surface offers, in Godot's retry loop. False (logged) when Vulkan fails.
bool GetSurfaceFormats(const VulkanContext::Functions &functions, VkPhysicalDevice physicalDevice, VkSurfaceKHR surface,
                       std::vector<VkSurfaceFormatKHR> &formats) {
    std::uint32_t formatCount = 0;
    // Loop until we get the full format list. This shouldn't have to loop more than twice on most systems.
    while (true) {
        VkResult err = functions.GetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, nullptr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't retrieve Vulkan surface formats (VkResult error {})", Raw(err));
            return false;
        }

        formats.resize(formatCount);
        err = functions.GetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, formats.data());
        if (err == VK_SUCCESS) {
            break;
        }

        if (err != VK_INCOMPLETE) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't retrieve Vulkan surface formats (VkResult error {})", Raw(err));
            return false;
        }
    }
    formats.resize(formatCount);
    return true;
}
} // namespace

bool VulkanDriver::DetermineSwapChainFormat(SurfaceId surfaceId, VkFormat &format, VkColorSpaceKHR &colorSpace,
                                            ColorSpace &rddColorSpace) {
    RUNIC_ASSERT(surfaceId);

    VulkanContext::Surface *surface = As<VulkanContext::Surface>(surfaceId.id);
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();

    // Retrieve the formats supported by the surface.
    std::vector<VkSurfaceFormatKHR> formats;
    if (!GetSurfaceFormats(functions, m_PhysicalDevice, surface->vkSurface, formats)) {
        return false;
    }
    const auto formatCount = static_cast<std::uint32_t>(formats.size());

    // If the format list includes just one entry of VK_FORMAT_UNDEFINED, the surface has no preferred format.
    if (formatCount == 1 && formats[0].format == VK_FORMAT_UNDEFINED) {
        format = VK_FORMAT_B8G8R8A8_UNORM;
        colorSpace = formats[0].colorSpace;
        return true;
    }

    const bool colorspaceSupported = m_ContextDriver->IsColorspaceSupported();
    const bool hdrOutputRequested = m_ContextDriver->SurfaceGetHdrOutputEnabled(surfaceId);

    // Determine which formats to prefer based on the requested capabilities.
    std::vector<FormatCandidate> preferredFormats;
    if (hdrOutputRequested) {
        // Our preferred HDR format is 16-bit float + extended linear.
        if (m_ContextDriver->IsColorspaceExternallyManaged()) {
            // When the colorspace is managed externally to the driver we need to disable its color management.
            // The colorspace which disables color management is VK_COLOR_SPACE_PASS_THROUGH_EXT.
            preferredFormats.push_back(
                {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709Linear});

            // SRGB_NONLINEAR_KHR is required for some NVIDIA drivers that support HDR output but do not support
            // PASS_THROUGH_EXT.
            preferredFormats.push_back(
                {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709Linear});
        } else if (colorspaceSupported) {
            preferredFormats.push_back(
                {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, ColorSpace::Rec709Linear});
        }
    }

    // Some drivers may use wp-color-management even when performing SDR.
    // https://github.com/godotengine/godot/pull/102987#discussion_r2913373482
    if (m_ContextDriver->IsColorspaceExternallyManaged()) {
        preferredFormats.push_back(
            {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709NonlinearSrgb});
        preferredFormats.push_back(
            {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709NonlinearSrgb});
    }

    // These formats are always considered for SDR.
    preferredFormats.push_back(
        {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709NonlinearSrgb});
    preferredFormats.push_back(
        {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709NonlinearSrgb});

    bool found = false;
    for (const FormatCandidate &candidate : preferredFormats) {
        for (std::uint32_t i = 0; i < formatCount; i++) {
            if (formats[i].format == candidate.format && formats[i].colorSpace == candidate.colorspace) {
                format = formats[i].format;
                colorSpace = formats[i].colorSpace;
                rddColorSpace = candidate.rddColorspace;
                found = true;
                break;
            }
        }

        if (found) {
            break;
        }
    }

    // Warnings for when HDR capabilities are requested but not found.
    if (hdrOutputRequested) {
        if (!colorspaceSupported && !m_ContextDriver->IsColorspaceExternallyManaged()) {
            RUNIC_LOG_WARNING("RUNIC: vulkan: HDR output requested but the vulkan driver does not support "
                              "VK_EXT_swapchain_colorspace, falling back to SDR.");
        }

        if (rddColorSpace == ColorSpace::Rec709NonlinearSrgb) {
            RUNIC_LOG_WARNING(
                "RUNIC: vulkan: HDR output requested but no HDR compatible format was found, falling back to SDR.");
        }
    }

    return found;
}

void VulkanDriver::SwapChainRelease(SwapChain *swapChain) {
    // Destroy views and framebuffers associated to the swapchain's images.
    for (DriverFramebufferId framebuffer : swapChain->framebuffers) {
        FramebufferFree(framebuffer);
    }

    for (VkImageView view : swapChain->imageViews) {
        vkDestroyImageView(m_VkDevice, view, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW));
    }

    swapChain->imageIndex = kNoIndex;
    swapChain->images.clear();
    swapChain->imageViews.clear();
    swapChain->framebuffers.clear();

    if (swapChain->vkSwapchain != VK_NULL_HANDLE) {
        m_DeviceFunctions.DestroySwapchainKHR(m_VkDevice, swapChain->vkSwapchain,
                                              VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SWAPCHAIN_KHR));
        swapChain->vkSwapchain = VK_NULL_HANDLE;
    }

    if (swapChain->renderPass.id != 0) {
        RenderPassFree(swapChain->renderPass);
        swapChain->renderPass = DriverRenderPassId();
    }

    for (std::uint32_t i = 0; i < swapChain->commandQueuesAcquired.size(); i++) {
        RecreateImageSemaphore(swapChain->commandQueuesAcquired[i], swapChain->commandQueuesAcquiredSemaphores[i],
                               false);
    }

    swapChain->commandQueuesAcquired.clear();
    swapChain->commandQueuesAcquiredSemaphores.clear();

    for (VkSemaphore semaphore : swapChain->presentSemaphores) {
        vkDestroySemaphore(m_VkDevice, semaphore, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));
    }

    swapChain->presentSemaphores.clear();
}

DriverSwapChainId VulkanDriver::SwapChainCreate(SurfaceId surface) {
    RUNIC_ASSERT(surface);

    // Create an empty swap chain until it is resized.
    auto *swapChain = new SwapChain();
    swapChain->surface = surface;
    return DriverSwapChainId{IdOf(swapChain)};
}

Core::Result<void> VulkanDriver::SwapChainResize(DriverCommandQueueId commandQueueId, DriverSwapChainId swapChainId,
                                                 std::uint32_t desiredFramebufferCount) {
    RUNIC_ASSERT(commandQueueId.id != 0);
    RUNIC_ASSERT(swapChainId.id != 0);

    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);
    SwapChain *swapChain = As<SwapChain>(swapChainId.id);

    // Release all current contents of the swap chain.
    SwapChainRelease(swapChain);

    // Validate if the command queue being used supports creating the swap chain for this surface.
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (!m_ContextDriver->QueueFamilySupportsPresent(m_PhysicalDevice, commandQueue->queueFamily, swapChain->surface)) {
        return Core::Fail("Surface is not supported by device. Did the GPU go offline? Was the window created on "
                          "another monitor? Check previous errors and try launching with --gpu-validation.");
    }

    // Retrieve the surface's capabilities.
    VulkanContext::Surface *surface = As<VulkanContext::Surface>(swapChain->surface.id);
    VkSurfaceCapabilitiesKHR surfaceCapabilities = {};
    VkResult err =
        functions.GetPhysicalDeviceSurfaceCapabilitiesKHR(m_PhysicalDevice, surface->vkSurface, &surfaceCapabilities);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan surface capabilities (VkResult error {}).", Raw(err)));
    }

    // No swapchain yet, this is the first time we're creating it.
    if (!swapChain->vkSwapchain) {
        if (surfaceCapabilities.currentExtent.width == kUndefinedExtent) {
            // The current extent is currently undefined, so the current surface width and height will be clamped to
            // the surface's capabilities. We make sure to overwrite surfaceCapabilities.currentExtent.width so that
            // the same check further below does not set extent.width = CLAMP( surface->width, ... ) on the first run
            // of this function, because that'd be potentially unswapped.
            surfaceCapabilities.currentExtent.width = std::clamp(
                surface->width, surfaceCapabilities.minImageExtent.width, surfaceCapabilities.maxImageExtent.width);
            surfaceCapabilities.currentExtent.height = std::clamp(
                surface->height, surfaceCapabilities.minImageExtent.height, surfaceCapabilities.maxImageExtent.height);
        }

        // We must SWAP() only once otherwise we'll keep ping-ponging between
        // the right and wrong resolutions after multiple calls to SwapChainResize().
        if (surfaceCapabilities.currentTransform & VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ||
            surfaceCapabilities.currentTransform & VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) {
            // Swap to get identity width and height.
            std::swap(surfaceCapabilities.currentExtent.width, surfaceCapabilities.currentExtent.height);
        }
    }

    VkExtent2D extent;
    if (surfaceCapabilities.currentExtent.width == kUndefinedExtent) {
        // The current extent is currently undefined, so the current surface width and height will be clamped to the
        // surface's capabilities. We can only be here on the second call to SwapChainResize(), by which time
        // surface->width & surface->height should already be swapped if needed.
        extent.width = std::clamp(surface->width, surfaceCapabilities.minImageExtent.width,
                                  surfaceCapabilities.maxImageExtent.width);
        extent.height = std::clamp(surface->height, surfaceCapabilities.minImageExtent.height,
                                   surfaceCapabilities.maxImageExtent.height);
    } else {
        // Grab the dimensions from the current extent.
        extent = surfaceCapabilities.currentExtent;
        surface->width = extent.width;
        surface->height = extent.height;
    }

    if (surface->width == 0 || surface->height == 0) {
        // The surface doesn't have valid dimensions, so we can't create a swap chain (Godot's ERR_SKIP).
        return Core::Fail(std::string(kSwapChainSkipped));
    }

    // Find what present modes are supported.
    std::uint32_t presentModesCount = 0;
    err = functions.GetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, surface->vkSurface, &presentModesCount,
                                                            nullptr);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan surface present modes (VkResult error {}).", Raw(err)));
    }

    std::vector<VkPresentModeKHR> presentModes(presentModesCount);
    err = functions.GetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, surface->vkSurface, &presentModesCount,
                                                            presentModes.data());
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan surface present modes (VkResult error {}).", Raw(err)));
    }

    // Choose the present mode based on the display server setting.
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    std::string presentModeName = "Enabled";
    switch (surface->vsyncMode) {
    case VSyncMode::Mailbox:
        presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
        presentModeName = "Mailbox";
        break;
    case VSyncMode::Adaptive:
        presentMode = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
        presentModeName = "Adaptive";
        break;
    case VSyncMode::Enabled:
        presentMode = VK_PRESENT_MODE_FIFO_KHR;
        presentModeName = "Enabled";
        break;
    case VSyncMode::Disabled:
        presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
        presentModeName = "Disabled";
        break;
    }

    const bool presentModeAvailable =
        std::find(presentModes.begin(), presentModes.end(), presentMode) != presentModes.end();
    if (!presentModeAvailable) {
        // Present mode is not available, fall back to FIFO which is guaranteed to be supported.
        RUNIC_LOG_WARNING(
            "RUNIC: vulkan: The requested V-Sync mode {} is not available. Falling back to V-Sync mode Enabled.",
            presentModeName);
        surface->vsyncMode = VSyncMode::Enabled;
        presentMode = VK_PRESENT_MODE_FIFO_KHR;
    }

    // Clamp the desired image count to the surface's capabilities.
    std::uint32_t desiredSwapchainImages = std::max(desiredFramebufferCount, surfaceCapabilities.minImageCount);
    if (surfaceCapabilities.maxImageCount > 0) {
        // Only clamp to the max image count if it's defined. A max image count of 0 means there's no upper limit to
        // the amount of images.
        desiredSwapchainImages = std::min(desiredSwapchainImages, surfaceCapabilities.maxImageCount);
    }

    // Refer to the comment in CommandQueueExecuteAndPresent() for more details.
    const VkSurfaceTransformFlagBitsKHR surfaceTransformBits = surfaceCapabilities.currentTransform;

    VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (kLayeredAllowed || !(surfaceCapabilities.supportedCompositeAlpha & compositeAlpha)) {
        // Find a supported composite alpha mode - one of these is guaranteed to be set.
        const VkCompositeAlphaFlagBitsKHR compositeAlphaFlags[] = {
            VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR};

        for (std::uint32_t i = 0; i < ArraySize(compositeAlphaFlags); i++) {
            if (surfaceCapabilities.supportedCompositeAlpha & compositeAlphaFlags[i]) {
                compositeAlpha = compositeAlphaFlags[i];
                break;
            }
        }
        m_HasCompAlpha[commandQueueId.id] = (compositeAlpha != VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    }

    // Determine the format and color space for the swap chain.
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ColorSpace rddColorSpace = ColorSpace::Rec709NonlinearSrgb;
    if (!DetermineSwapChainFormat(swapChain->surface, format, colorSpace, rddColorSpace)) {
        return Core::Fail("Vulkan surface did not return any valid formats.");
    }
    swapChain->format = format;
    swapChain->colorSpace = colorSpace;
    swapChain->rddColorSpace = rddColorSpace;

    VkSwapchainCreateInfoKHR swapCreateInfo = {};
    swapCreateInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swapCreateInfo.surface = surface->vkSurface;
    swapCreateInfo.minImageCount = desiredSwapchainImages;
    swapCreateInfo.imageFormat = swapChain->format;
    swapCreateInfo.imageColorSpace = swapChain->colorSpace;
    swapCreateInfo.imageExtent = extent;
    swapCreateInfo.imageArrayLayers = kOneLayer;
    swapCreateInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swapCreateInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swapCreateInfo.preTransform = surfaceTransformBits;
    switch (swapCreateInfo.preTransform) {
    case VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation0;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation90;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation180;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation270;
        break;
    default:
        RUNIC_LOG_WARNING("RUNIC: vulkan: Unexpected swapCreateInfo.preTransform = {}.",
                          static_cast<std::uint32_t>(swapCreateInfo.preTransform));
        swapChain->preTransformRotationDegrees = kRotation0;
        break;
    }
    swapCreateInfo.compositeAlpha = compositeAlpha;
    swapCreateInfo.presentMode = presentMode;
    swapCreateInfo.clipped = VK_TRUE;
    err = m_DeviceFunctions.CreateSwapchainKHR(m_VkDevice, &swapCreateInfo,
                                               VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SWAPCHAIN_KHR),
                                               &swapChain->vkSwapchain);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't create Vulkan swapchain (VkResult error {}).", Raw(err)));
    }

    std::uint32_t imageCount = 0;
    err = m_DeviceFunctions.GetSwapchainImagesKHR(m_VkDevice, swapChain->vkSwapchain, &imageCount, nullptr);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan swapchain images (VkResult error {}).", Raw(err)));
    }

    swapChain->images.resize(imageCount);
    err = m_DeviceFunctions.GetSwapchainImagesKHR(m_VkDevice, swapChain->vkSwapchain, &imageCount,
                                                  swapChain->images.data());
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan swapchain images (VkResult error {}).", Raw(err)));
    }

    VkImageViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewCreateInfo.format = swapChain->format;
    viewCreateInfo.components.r = VK_COMPONENT_SWIZZLE_R;
    viewCreateInfo.components.g = VK_COMPONENT_SWIZZLE_G;
    viewCreateInfo.components.b = VK_COMPONENT_SWIZZLE_B;
    viewCreateInfo.components.a = VK_COMPONENT_SWIZZLE_A;
    viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewCreateInfo.subresourceRange.levelCount = kOneMipmap;
    viewCreateInfo.subresourceRange.layerCount = kOneLayer;

    swapChain->imageViews.reserve(imageCount);

    VkImageView imageView = VK_NULL_HANDLE;
    for (std::uint32_t i = 0; i < imageCount; i++) {
        viewCreateInfo.image = swapChain->images[i];
        err = vkCreateImageView(m_VkDevice, &viewCreateInfo,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &imageView);
        if (err != VK_SUCCESS) {
            return Core::Fail(
                std::format("Couldn't create Vulkan image view for swapchain image (VkResult error {}).", Raw(err)));
        }

        swapChain->imageViews.push_back(imageView);
    }

    swapChain->framebuffers.reserve(imageCount);

    // Create the render pass for the chosen format.
    VkAttachmentDescription2KHR attachment = {};
    attachment.sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2_KHR;
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference2KHR colorReference = {};
    colorReference.sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
    colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription2KHR subpass = {};
    subpass.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2_KHR;
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = kOneAttachment;
    subpass.pColorAttachments = &colorReference;

    VkRenderPassCreateInfo2KHR passInfo = {};
    passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2_KHR;
    passInfo.attachmentCount = kOneAttachment;
    passInfo.pAttachments = &attachment;
    passInfo.subpassCount = kOneAttachment;
    passInfo.pSubpasses = &subpass;

    VkRenderPass vkRenderPass = VK_NULL_HANDLE;
    err = CreateRenderPass(m_VkDevice, &passInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_RENDER_PASS),
                           &vkRenderPass);
    if (err != VK_SUCCESS) {
        return Core::Fail(
            std::format("Couldn't create Vulkan render pass for swapchain (VkResult error {}).", Raw(err)));
    }

    RenderPassInfo *renderPassInfo = VersatileResource::Allocate<RenderPassInfo>(m_ResourcesAllocator);
    renderPassInfo->vkRenderPass = vkRenderPass;

    RUNIC_ASSERT(swapChain->renderPass.id == 0);
    swapChain->renderPass = DriverRenderPassId{IdOf(renderPassInfo)};

    VkFramebufferCreateInfo fbCreateInfo = {};
    fbCreateInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbCreateInfo.renderPass = vkRenderPass;
    fbCreateInfo.attachmentCount = kOneAttachment;
    fbCreateInfo.width = surface->width;
    fbCreateInfo.height = surface->height;
    fbCreateInfo.layers = kOneLayer;

    VkFramebuffer vkFramebuffer = VK_NULL_HANDLE;
    for (std::uint32_t i = 0; i < imageCount; i++) {
        fbCreateInfo.pAttachments = &swapChain->imageViews[i];
        err = vkCreateFramebuffer(m_VkDevice, &fbCreateInfo,
                                  VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FRAMEBUFFER), &vkFramebuffer);
        if (err != VK_SUCCESS) {
            return Core::Fail(
                std::format("Couldn't create Vulkan framebuffer for swapchain image (VkResult error {}).", Raw(err)));
        }

        auto *framebuffer = new Framebuffer();
        framebuffer->vkFramebuffer = vkFramebuffer;
        framebuffer->swapChainImage = swapChain->images[i];
        framebuffer->swapChainImageSubresourceRange = viewCreateInfo.subresourceRange;
        swapChain->framebuffers.push_back(DriverFramebufferId{IdOf(framebuffer)});
    }

    VkSemaphore vkSemaphore = VK_NULL_HANDLE;
    for (std::uint32_t i = 0; i < imageCount; i++) {
        VkSemaphoreCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &vkSemaphore);
        if (err != VK_SUCCESS) {
            return Core::Fail(
                std::format("Couldn't create Vulkan semaphore for swapchain image (VkResult error {}).", Raw(err)));
        }

        swapChain->presentSemaphores.push_back(vkSemaphore);
    }

    // Once everything's been created correctly, indicate the surface no longer needs to be resized.
    m_ContextDriver->SurfaceSetNeedsResize(swapChain->surface, false);

    return {};
}

DriverFramebufferId VulkanDriver::SwapChainAcquireFramebuffer(DriverCommandQueueId commandQueueId,
                                                              DriverSwapChainId swapChainId, bool &resizeRequired) {
    RUNIC_ASSERT(commandQueueId);
    RUNIC_ASSERT(swapChainId);

    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);
    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    if ((swapChain->vkSwapchain == VK_NULL_HANDLE) || m_ContextDriver->SurfaceGetNeedsResize(swapChain->surface)) {
        // The surface does not have a valid swap chain or it indicates it requires a resize.
        resizeRequired = true;
        return DriverFramebufferId();
    }

    VkResult err = VK_SUCCESS;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    std::uint32_t semaphoreIndex = 0;
    if (commandQueue->freeImageSemaphores.empty()) {
        // Add a new semaphore if none are free.
        VkSemaphoreCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &semaphore);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan semaphore for acquiring swapchain image (VkResult "
                            "error {})",
                            Raw(err));
            return DriverFramebufferId();
        }

        semaphoreIndex = static_cast<std::uint32_t>(commandQueue->imageSemaphores.size());
        commandQueue->imageSemaphores.push_back(semaphore);
        commandQueue->imageSemaphoresSwapChains.push_back(swapChain);
    } else {
        // Pick a free semaphore.
        const auto freeIndex = static_cast<std::uint32_t>(commandQueue->freeImageSemaphores.size() - 1);
        semaphoreIndex = commandQueue->freeImageSemaphores[freeIndex];
        commandQueue->imageSemaphoresSwapChains[semaphoreIndex] = swapChain;
        commandQueue->freeImageSemaphores.erase(commandQueue->freeImageSemaphores.begin() + freeIndex);
        semaphore = commandQueue->imageSemaphores[semaphoreIndex];
    }

    // Store in the swap chain the acquired semaphore.
    swapChain->commandQueuesAcquired.push_back(commandQueue);
    swapChain->commandQueuesAcquiredSemaphores.push_back(semaphoreIndex);

    err = m_DeviceFunctions.AcquireNextImageKHR(m_VkDevice, swapChain->vkSwapchain, kAcquireTimeout, semaphore,
                                                VK_NULL_HANDLE, &swapChain->imageIndex);
    if (err == VK_ERROR_OUT_OF_DATE_KHR) {
        // Out of date leaves the semaphore in a signaled state that will never finish, so it's necessary to recreate
        // it.
        const bool semaphoreRecreated = RecreateImageSemaphore(commandQueue, semaphoreIndex, true);
        if (!semaphoreRecreated) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't recreate Vulkan semaphore after swapchain becoming out of date");
            return DriverFramebufferId();
        }

        // Swap chain is out of date and must be recreated.
        resizeRequired = true;
        return DriverFramebufferId();
    }
    if (err != VK_SUCCESS && err != VK_SUBOPTIMAL_KHR) {
        // Swap chain failed to present but the reason is unknown.
        // Refer to the comment in CommandQueueExecuteAndPresent() as to why VK_SUBOPTIMAL_KHR is handled the same as
        // VK_SUCCESS.
        return DriverFramebufferId();
    }

    // Indicate the command queue should wait on these semaphores on the next submission and that it should
    // indicate they're free again on the next fence.
    commandQueue->pendingSemaphoresForExecute.push_back(semaphoreIndex);
    commandQueue->pendingSemaphoresForFence.push_back(semaphoreIndex);

    // Return the corresponding framebuffer to the new current image.
    const DriverFramebufferId framebufferId = swapChain->framebuffers[swapChain->imageIndex];
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);
    framebuffer->swapChainAcquired = true;
    return framebufferId;
}

DriverRenderPassId VulkanDriver::SwapChainGetRenderPass(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    return swapChain->renderPass;
}

int VulkanDriver::SwapChainGetPreRotationDegrees(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    return swapChain->preTransformRotationDegrees;
}

DataFormat VulkanDriver::SwapChainGetFormat(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    switch (swapChain->format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
        return DataFormat::B8G8R8A8Unorm;
    case VK_FORMAT_R8G8B8A8_UNORM:
        return DataFormat::R8G8B8A8Unorm;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return DataFormat::R16G16B16A16Sfloat;
    default:
        RUNIC_ASSERT_MSG(false, "Unknown swap chain format.");
        return DataFormat::Undefined;
    }
}

ColorSpace VulkanDriver::SwapChainGetColorSpace(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    return swapChain->rddColorSpace;
}

bool VulkanDriver::SwapChainGetHdrOutputSupported(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    VulkanContext::Surface *surface = As<VulkanContext::Surface>(swapChain->surface.id);
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();

    // Retrieve the formats supported by the surface.
    std::vector<VkSurfaceFormatKHR> formats;
    if (!GetSurfaceFormats(functions, m_PhysicalDevice, surface->vkSurface, formats)) {
        return false;
    }
    const auto formatCount = static_cast<std::uint32_t>(formats.size());

    // If the format list includes just one entry of VK_FORMAT_UNDEFINED, the surface has no preferred format.
    // Just to be safe, we assume this means HDR will not be supported.
    if (formatCount == 1 && formats[0].format == VK_FORMAT_UNDEFINED) {
        return false;
    }

    const bool colorspaceSupported = m_ContextDriver->IsColorspaceSupported();

    // Determine which formats to prefer based on the requested capabilities.
    // Our preferred HDR format is 16-bit float + extended linear.
    std::vector<FormatCandidate> hdrFormats;
    if (m_ContextDriver->IsColorspaceExternallyManaged()) {
        // When the colorspace is managed externally to the driver we need to disable its color management.
        // The colorspace which disables color management is VK_COLOR_SPACE_PASS_THROUGH_EXT.
        hdrFormats.push_back(
            {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709Linear});

        // SRGB_NONLINEAR_KHR is required for some NVIDIA drivers that support HDR output but do not support
        // PASS_THROUGH_EXT.
        hdrFormats.push_back(
            {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709Linear});
    } else if (colorspaceSupported) {
        hdrFormats.push_back(
            {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, ColorSpace::Rec709Linear});
    } else {
        return false;
    }

    for (const FormatCandidate &candidate : hdrFormats) {
        for (std::uint32_t i = 0; i < formatCount; i++) {
            if (formats[i].format == candidate.format && formats[i].colorSpace == candidate.colorspace) {
                return true;
            }
        }
    }

    return false;
}

void VulkanDriver::SwapChainSetMaxFps(DriverSwapChainId swapChainId, int) {
    // Godot paces frames here only with Android's Swappy, which Runic does not build.
    RUNIC_ASSERT(swapChainId.id != 0);
}

void VulkanDriver::SwapChainFree(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    SwapChainRelease(swapChain);

    delete swapChain;
}

/*********************/
/**** FRAMEBUFFER ****/
/*********************/

DriverFramebufferId VulkanDriver::FramebufferCreate(DriverRenderPassId renderPassId,
                                                    std::span<const DriverTextureId> attachments, std::uint32_t width,
                                                    std::uint32_t height) {
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);

    const std::uint32_t fragmentDensityMapOffsetsLayers = 0;
    std::vector<VkImageView> vkImgViews(attachments.size());
    for (std::uint32_t i = 0; i < attachments.size(); i++) {
        const TextureInfo *texture = As<const TextureInfo>(attachments[i].id);
        vkImgViews[i] = texture->vkView;
    }

    VkFramebufferCreateInfo framebufferCreateInfo = {};
    framebufferCreateInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebufferCreateInfo.renderPass = renderPass->vkRenderPass;
    framebufferCreateInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    framebufferCreateInfo.pAttachments = PtrOrNull(vkImgViews);
    framebufferCreateInfo.width = width;
    framebufferCreateInfo.height = height;
    framebufferCreateInfo.layers = kOneLayer;

    VkFramebuffer vkFramebuffer = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateFramebuffer(m_VkDevice, &framebufferCreateInfo,
                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FRAMEBUFFER), &vkFramebuffer);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan framebuffer (VkResult error {})", Raw(err));
        return DriverFramebufferId();
    }

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateFramebuffer 0x{:X} with {} attachments", HandleId(vkFramebuffer),
                       attachments.size());
        for (std::uint32_t i = 0; i < attachments.size(); i++) {
            const TextureInfo *attachmentInfo = As<const TextureInfo>(attachments[i].id);
            RUNIC_LOG_INFO("RUNIC: vulkan:   Attachment #{}: IMAGE 0x{:X} VIEW 0x{:X}", i,
                           HandleId(attachmentInfo->vkViewCreateInfo.image), HandleId(attachmentInfo->vkView));
        }
    }

    auto *framebuffer = new Framebuffer();
    framebuffer->vkFramebuffer = vkFramebuffer;
    framebuffer->fragmentDensityMapOffsetsLayers = fragmentDensityMapOffsetsLayers;
    return DriverFramebufferId{IdOf(framebuffer)};
}

void VulkanDriver::FramebufferFree(DriverFramebufferId framebufferId) {
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);
    vkDestroyFramebuffer(m_VkDevice, framebuffer->vkFramebuffer,
                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FRAMEBUFFER));
    delete framebuffer;
}
/****************/
/**** SHADER ****/
/****************/

namespace {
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

// The immutable sampler IDs are VkSampler handles, read in place as Godot does.
static_assert(sizeof(VkSampler) == sizeof(std::uint64_t));

constexpr std::uint32_t kOneDescriptor = 1;
constexpr std::uint32_t kPlaceholderBinding = 0;
constexpr std::uint32_t kOnePushConstantRange = 1;
constexpr const char *kShaderEntryPoint = "main";

constexpr ShaderStages StageBit(std::uint32_t stage) { return static_cast<ShaderStages>(1U << stage); }
const char *StageName(ShaderStage stage) { return ShaderStageName(stage); }
} // namespace

DriverShaderId VulkanDriver::ShaderCreateFromContainer(const ShaderContainer &shaderContainer,
                                                       std::span<const ImmutableSampler> immutableSamplers) {
    const ShaderReflection shaderRefl = shaderContainer.GetShaderReflection();
    ShaderInfo shaderInfo;
    shaderInfo.name = shaderContainer.shaderName;

    for (std::uint32_t i = 0; i < kShaderStageCount; i++) {
        if (HasAll(shaderRefl.pushConstantStages, StageBit(i))) {
            shaderInfo.vkPushConstantStages |= kRdStageToVkShaderStageBits[i];
        }
    }

    // Set bindings.
    std::vector<std::vector<VkDescriptorSetLayoutBinding>> vkSetBindings;
    vkSetBindings.resize(shaderRefl.uniformSets.size());
    for (std::uint32_t i = 0; i < shaderRefl.uniformSets.size(); i++) {
        for (std::uint32_t j = 0; j < shaderRefl.uniformSets[i].size(); j++) {
            const ShaderUniform &uniform = shaderRefl.uniformSets[i][j];
            VkDescriptorSetLayoutBinding layoutBinding = {};
            layoutBinding.binding = uniform.binding;
            layoutBinding.descriptorCount = kOneDescriptor;
            for (std::uint32_t k = 0; k < kShaderStageCount; k++) {
                if (HasAll(uniform.stages, StageBit(k))) {
                    layoutBinding.stageFlags |= kRdStageToVkShaderStageBits[k];
                }
            }

            switch (uniform.type) {
            case UniformType::Sampler: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
                layoutBinding.descriptorCount = uniform.length;
                // Immutable samplers: here they get set in the layoutbinding, given that they will not be changed
                // later.
                constexpr int kNoImmutableBinding = -1;
                int immutableBindIndex = kNoImmutableBinding;
                if (m_ImmutableSamplersEnabled && !immutableSamplers.empty()) {
                    for (std::size_t k = 0; k < immutableSamplers.size(); k++) {
                        if (immutableSamplers[k].binding == layoutBinding.binding) {
                            immutableBindIndex = static_cast<int>(k);
                            break;
                        }
                    }
                    if (immutableBindIndex >= 0) {
                        layoutBinding.pImmutableSamplers =
                            reinterpret_cast<const VkSampler *>(immutableSamplers[immutableBindIndex].ids.data());
                    }
                }
            } break;
            case UniformType::SamplerWithTexture: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::Texture: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::StorageImage: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::TextureBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::ImageBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
            } break;
            case UniformType::UniformBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            } break;
            case UniformType::UniformBufferDynamic: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            } break;
            case UniformType::StorageBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            } break;
            case UniformType::StorageBufferDynamic: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            } break;
            case UniformType::InputAttachment: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
            } break;
            case UniformType::AccelerationStructure: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            } break;
            default: {
                RUNIC_ASSERT(false);
            }
            }

            vkSetBindings[i].push_back(layoutBinding);
        }
    }

    // Modules.
    VkResult res = VK_SUCCESS;
    std::string errorText;
    std::vector<std::uint8_t> decompressedCode;
    VkShaderModule vkModule = VK_NULL_HANDLE;
    std::vector<std::uint8_t> decodedSpirv;
    const bool useRespv = kRespvEnabled && !m_ShaderContainerFormat.GetDebugInfoEnabled();
    const bool storeRespv = useRespv && !shaderRefl.specializationConstants.empty();
    const std::size_t stageCount = shaderRefl.stagesVector.size();
    shaderInfo.vkStagesCreateInfo.reserve(stageCount);
    shaderInfo.originalStageSize.reserve(stageCount);

    if (kRecordPipelineStatistics) {
        shaderInfo.spirvStageBytes.reserve(stageCount);
    }

    if (storeRespv) {
        shaderInfo.respvStageShaders.reserve(stageCount);
    }

    for (std::size_t i = 0; i < stageCount; i++) {
        const ShaderContainer::Shader &shader = shaderContainer.shaders[i];
        const bool requiresDecompression = (shader.codeDecompressedSize > 0);
        if (requiresDecompression) {
            decompressedCode.resize(shader.codeDecompressedSize);
            const bool decompressed = shaderContainer.DecompressCode(
                shader.codeCompressedBytes.data(), static_cast<std::uint32_t>(shader.codeCompressedBytes.size()),
                shader.codeCompressionFlags, decompressedCode.data(),
                static_cast<std::uint32_t>(decompressedCode.size()));
            if (!decompressed) {
                errorText =
                    std::format("Failed to decompress code on shader stage {}.", StageName(shaderRefl.stagesVector[i]));
                break;
            }
        }

        const std::uint8_t *smolvInput =
            requiresDecompression ? decompressedCode.data() : shader.codeCompressedBytes.data();
        const std::size_t smolvInputSize =
            requiresDecompression ? decompressedCode.size() : shader.codeCompressedBytes.size();
        if (shader.codeCompressionFlags & VulkanShaderContainer::kCompressionFlagSmolv) {
            decodedSpirv.resize(smolv::GetDecodedBufferSize(smolvInput, smolvInputSize));
            if (decodedSpirv.empty()) {
                errorText =
                    std::format("Malformed smolv input on shader stage {}.", StageName(shaderRefl.stagesVector[i]));
                break;
            }

            if (!smolv::Decode(smolvInput, smolvInputSize, decodedSpirv.data(), decodedSpirv.size())) {
                errorText =
                    std::format("Malformed smolv input on shader stage {}.", StageName(shaderRefl.stagesVector[i]));
                break;
            }
        } else {
            decodedSpirv.assign(smolvInput, smolvInput + smolvInputSize);
        }

        shaderInfo.originalStageSize.push_back(decodedSpirv.size());

        if (useRespv) {
            const bool inlineData = storeRespv || !kRespvOnlyInlineShadersWithSpecConstants;
            respv::Shader respvShader(decodedSpirv.data(), decodedSpirv.size(), inlineData);
            if (respvShader.empty()) {
                if (kRespvVerbose) {
                    RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv failed to parse the shader, skipping optimization.");
                }
                if (storeRespv) {
                    shaderInfo.respvStageShaders.push_back(respv::Shader());
                }
            } else if (storeRespv) {
                shaderInfo.respvStageShaders.push_back(respvShader);
            } else {
                std::vector<std::uint8_t> respvOptimizedData;
                constexpr std::size_t kNoSpecConstants = 0;
                if (respv::Optimizer::run(respvShader, nullptr, kNoSpecConstants, respvOptimizedData)) {
                    if (kRespvVerbose) {
                        RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv transformed the shader from {} bytes to {} bytes.",
                                       decodedSpirv.size(), respvOptimizedData.size());
                    }
                    decodedSpirv = std::move(respvOptimizedData);
                } else if (kRespvVerbose) {
                    RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv failed to optimize the shader.");
                }
            }
        }

        if (kRecordPipelineStatistics) {
            shaderInfo.spirvStageBytes.push_back(decodedSpirv);
        }

        VkShaderModuleCreateInfo shaderModuleCreateInfo = {};
        shaderModuleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        shaderModuleCreateInfo.codeSize = decodedSpirv.size();
        shaderModuleCreateInfo.pCode = reinterpret_cast<const std::uint32_t *>(decodedSpirv.data());

        {
            PowervrRogueShaderCrashWorkaroundLock lock(m_PowervrRogueShaderCrashWorkaroundMutex.get());
            res = vkCreateShaderModule(m_VkDevice, &shaderModuleCreateInfo,
                                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE), &vkModule);
        }

        if (res != VK_SUCCESS) {
            errorText = std::format("Error ({}) creating module for shader stage {}.", Raw(res),
                                    StageName(shaderRefl.stagesVector[i]));
            break;
        }

        VkPipelineShaderStageCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        createInfo.stage = kRdStageToVkShaderStageBits[static_cast<std::size_t>(shaderRefl.stagesVector[i])];
        createInfo.module = vkModule;
        createInfo.pName = kShaderEntryPoint;
        shaderInfo.vkStagesCreateInfo.push_back(createInfo);
    }

    // Descriptor sets.
    if (errorText.empty()) {
        // For Adreno 5XX driver bug.
        VkDescriptorSetLayoutBinding placeholderBinding = {};
        placeholderBinding.binding = kPlaceholderBinding;
        placeholderBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        placeholderBinding.descriptorCount = kOneDescriptor;
        placeholderBinding.stageFlags = VK_SHADER_STAGE_ALL;

        for (std::uint32_t i = 0; i < shaderRefl.uniformSets.size(); i++) {
            // Empty ones are fine if they were not used according to spec (binding count will be 0).
            VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {};
            layoutCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            layoutCreateInfo.bindingCount = static_cast<std::uint32_t>(vkSetBindings[i].size());
            layoutCreateInfo.pBindings = PtrOrNull(vkSetBindings[i]);

            // ...not so fine on Adreno 5XX.
            if (m_Adreno5xxEmptyDescriptorSetLayoutWorkaround && layoutCreateInfo.bindingCount == 0) {
                layoutCreateInfo.bindingCount = kOneDescriptor;
                layoutCreateInfo.pBindings = &placeholderBinding;
            }

            VkDescriptorSetLayout layout = VK_NULL_HANDLE;
            res = vkCreateDescriptorSetLayout(
                m_VkDevice, &layoutCreateInfo,
                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT), &layout);
            if (res != VK_SUCCESS) {
                errorText = std::format("Error ({}) creating descriptor set layout for set {}.", Raw(res), i);
                break;
            }

            shaderInfo.vkDescriptorSetLayouts.push_back(layout);
        }
    }

    if (errorText.empty()) {
        // Pipeline layout.
        VkPipelineLayoutCreateInfo pipelineLayoutCreateInfo = {};
        pipelineLayoutCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipelineLayoutCreateInfo.setLayoutCount = static_cast<std::uint32_t>(shaderInfo.vkDescriptorSetLayouts.size());
        pipelineLayoutCreateInfo.pSetLayouts = PtrOrNull(shaderInfo.vkDescriptorSetLayouts);

        VkPushConstantRange pushConstantRange = {};
        if (shaderRefl.pushConstantSize > 0) {
            pushConstantRange.stageFlags = shaderInfo.vkPushConstantStages;
            pushConstantRange.size = shaderRefl.pushConstantSize;
            pipelineLayoutCreateInfo.pushConstantRangeCount = kOnePushConstantRange;
            pipelineLayoutCreateInfo.pPushConstantRanges = &pushConstantRange;
        }

        res = vkCreatePipelineLayout(m_VkDevice, &pipelineLayoutCreateInfo,
                                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_LAYOUT),
                                     &shaderInfo.vkPipelineLayout);
        if (res != VK_SUCCESS) {
            errorText = std::format("Couldn't create Vulkan pipeline layout (VkResult error {}).", Raw(res));
        }
    }

    if (!errorText.empty()) {
        // Clean up if failed.
        for (const VkPipelineShaderStageCreateInfo &stage : shaderInfo.vkStagesCreateInfo) {
            vkDestroyShaderModule(m_VkDevice, stage.module,
                                  VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE));
        }
        for (VkDescriptorSetLayout layout : shaderInfo.vkDescriptorSetLayouts) {
            vkDestroyDescriptorSetLayout(m_VkDevice, layout,
                                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT));
        }

        RUNIC_LOG_ERROR("RUNIC: vulkan: {}", errorText);
        return DriverShaderId();
    }

    // Bookkeep.
    ShaderInfo *shaderInfoPtr = VersatileResource::Allocate<ShaderInfo>(m_ResourcesAllocator);
    *shaderInfoPtr = std::move(shaderInfo);
    return DriverShaderId{IdOf(shaderInfoPtr)};
}

void VulkanDriver::ShaderFree(DriverShaderId shader) {
    ShaderInfo *shaderInfo = As<ShaderInfo>(shader.id);

    for (VkDescriptorSetLayout layout : shaderInfo->vkDescriptorSetLayouts) {
        vkDestroyDescriptorSetLayout(m_VkDevice, layout,
                                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT));
    }

    vkDestroyPipelineLayout(m_VkDevice, shaderInfo->vkPipelineLayout,
                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_LAYOUT));

    ShaderDestroyModules(shader);

    VersatileResource::Free(m_ResourcesAllocator, shaderInfo);
}

void VulkanDriver::ShaderDestroyModules(DriverShaderId shader) {
    ShaderInfo *si = As<ShaderInfo>(shader.id);

    for (VkPipelineShaderStageCreateInfo &stage : si->vkStagesCreateInfo) {
        if (stage.module) {
            vkDestroyShaderModule(m_VkDevice, stage.module,
                                  VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE));
            stage.module = VK_NULL_HANDLE;
        }
    }
    si->vkStagesCreateInfo.clear();
}
/*********************/
/**** UNIFORM SET ****/
/*********************/

namespace {
constexpr int kNoLinearPool = -1;
constexpr std::uint32_t kOneSet = 1;
constexpr std::uint32_t kIdsPerSamplerWithResource = 2; // a sampler ID, then the texture or buffer ID
constexpr std::uint32_t kSamplerSlot = 0;
constexpr std::uint32_t kResourceSlot = 1;
constexpr std::uint32_t kFirstId = 0;
constexpr std::uint32_t kOneAccelerationStructure = 1;
constexpr std::uint32_t kNoCopies = 0;
constexpr VkDescriptorPoolCreateFlags kLinearPoolFlags = 0;
constexpr VkDescriptorPoolResetFlags kNoResetFlags = 0;
constexpr std::uint32_t kDynamicOffsetShift = 4u;
constexpr std::uint32_t kMaxFrameIndexInMask = 16u;

// Godot's ALLOCA_ARRAY storage for one uniform set: each array keeps its address until the descriptors are written.
struct DescriptorWriteStorage {
    std::vector<std::vector<VkDescriptorImageInfo>> imageInfos;
    std::vector<std::vector<VkDescriptorBufferInfo>> bufferInfos;
    std::vector<std::vector<VkBufferView>> bufferViews;
    std::vector<std::unique_ptr<VkWriteDescriptorSetAccelerationStructureKHR>> accelerationStructureWrites;

    template <typename T> T *Make(std::vector<std::vector<T>> &arrays, std::size_t count) {
        arrays.emplace_back(count);
        return arrays.back().data();
    }
};
} // namespace

VkDescriptorPool VulkanDriver::DescriptorSetPoolCreate(const DescriptorSetPoolKey &key, bool linearPool) {
    // Here comes more vulkan API strangeness.
    std::array<VkDescriptorPoolSize, kUniformTypeCount> vkSizes = {};
    std::uint32_t vkSizesCount = 0;
    {
        auto add = [&](VkDescriptorType type, std::uint32_t count) {
            VkDescriptorPoolSize &currVkSize = vkSizes[vkSizesCount];
            currVkSize = {};
            currVkSize.type = type;
            currVkSize.descriptorCount = count * m_MaxDescriptorSetsPerPool;
            vkSizesCount++;
        };
        auto count = [&](UniformType type) -> std::uint32_t { return key.uniformType[Raw(type)]; };

        if (count(UniformType::Sampler)) {
            add(VK_DESCRIPTOR_TYPE_SAMPLER, count(UniformType::Sampler));
        }
        if (count(UniformType::SamplerWithTexture)) {
            add(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count(UniformType::SamplerWithTexture));
        }
        if (count(UniformType::Texture)) {
            add(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, count(UniformType::Texture));
        }
        if (count(UniformType::StorageImage)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, count(UniformType::StorageImage));
        }
        if (count(UniformType::TextureBuffer) || count(UniformType::SamplerWithTextureBuffer)) {
            add(VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
                count(UniformType::TextureBuffer) + count(UniformType::SamplerWithTextureBuffer));
        }
        if (count(UniformType::ImageBuffer)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, count(UniformType::ImageBuffer));
        }
        if (count(UniformType::UniformBuffer)) {
            add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count(UniformType::UniformBuffer));
        }
        if (count(UniformType::UniformBufferDynamic)) {
            add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, count(UniformType::UniformBufferDynamic));
        }
        if (count(UniformType::StorageBuffer)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, count(UniformType::StorageBuffer));
        }
        if (count(UniformType::StorageBufferDynamic)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, count(UniformType::StorageBufferDynamic));
        }
        if (count(UniformType::InputAttachment)) {
            add(VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, count(UniformType::InputAttachment));
        }
        if (count(UniformType::AccelerationStructure)) {
            add(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, count(UniformType::AccelerationStructure));
        }
        RUNIC_ASSERT(vkSizesCount <= kUniformTypeCount);
    }

    VkDescriptorPoolCreateInfo descriptorSetPoolCreateInfo = {};
    descriptorSetPoolCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    if (m_LinearDescriptorPoolsEnabled && linearPool) {
        descriptorSetPoolCreateInfo.flags = kLinearPoolFlags;
    } else {
        // Can't think how somebody may NOT need this flag.
        descriptorSetPoolCreateInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    }
    descriptorSetPoolCreateInfo.maxSets = m_MaxDescriptorSetsPerPool;
    descriptorSetPoolCreateInfo.poolSizeCount = vkSizesCount;
    descriptorSetPoolCreateInfo.pPoolSizes = vkSizes.data();

    VkDescriptorPool vkPool = VK_NULL_HANDLE;
    const VkResult res =
        vkCreateDescriptorPool(m_VkDevice, &descriptorSetPoolCreateInfo,
                               VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_POOL), &vkPool);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan descriptor pool (VkResult error {})", Raw(res));
        return VK_NULL_HANDLE;
    }

    return vkPool;
}

void VulkanDriver::DescriptorSetPoolUnreference(DescriptorSetPools::iterator poolSetsIt,
                                                VkDescriptorPool vkDescriptorPool, int linearPoolIndex) {
    auto poolRcsIt = poolSetsIt->second.find(vkDescriptorPool);
    poolRcsIt->second--;
    if (poolRcsIt->second == 0) {
        vkDestroyDescriptorPool(m_VkDevice, vkDescriptorPool,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_POOL));
        poolSetsIt->second.erase(vkDescriptorPool);
        if (poolSetsIt->second.empty()) {
            if (m_LinearDescriptorPoolsEnabled && linearPoolIndex >= 0) {
                m_LinearDescriptorSetPools[linearPoolIndex].erase(poolSetsIt);
            } else {
                m_DescriptorSetPools.erase(poolSetsIt);
            }
        }
    }
}

DriverUniformSetId VulkanDriver::UniformSetCreate(std::span<const BoundUniform> uniforms, DriverShaderId shader,
                                                  std::uint32_t setIndex, int linearPoolIndex) {
    if (!m_LinearDescriptorPoolsEnabled) {
        linearPoolIndex = kNoLinearPool;
    }
    DescriptorSetPoolKey poolKey;

    // We first gather dynamic arrays in a local array because the growth of a vector is not efficient when the
    // number of elements is unknown.
    std::array<const BufferInfo *, kMaxDynamicBuffers> dynamicBuffers = {};
    std::uint32_t numDynamicBuffers = 0u;

    // Immutable samplers will be skipped so we need to track the number of vkWrites used.
    std::vector<VkWriteDescriptorSet> vkWrites(uniforms.size());
    DescriptorWriteStorage storage;
    std::uint32_t writesAmount = 0;
    for (std::uint32_t i = 0; i < uniforms.size(); i++) {
        const BoundUniform &uniform = uniforms[i];

        vkWrites[writesAmount] = {};
        vkWrites[writesAmount].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;

        bool addWrite = true;
        std::uint32_t numDescriptors = 1;

        switch (uniform.type) {
        case UniformType::Sampler: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());

            if (uniform.immutableSampler && m_ImmutableSamplersEnabled) {
                addWrite = false;
            } else {
                VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

                for (std::uint32_t j = 0; j < numDescriptors; j++) {
                    vkImgInfos[j] = {};
                    vkImgInfos[j].sampler = HandleOf<VkSampler>(uniform.ids[j]);
                    vkImgInfos[j].imageView = VK_NULL_HANDLE;
                    vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                }

                vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
                vkWrites[writesAmount].pImageInfo = vkImgInfos;
            }
        } break;
        case UniformType::SamplerWithTexture: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size()) / kIdsPerSamplerWithResource;
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const TextureInfo *texture =
                    As<const TextureInfo>(uniform.ids[j * kIdsPerSamplerWithResource + kResourceSlot]);
                if (texture->transient) {
                    RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used for sampling "
                                    "in a shader.");
                }
                vkImgInfos[j] = {};
                vkImgInfos[j].sampler = HandleOf<VkSampler>(uniform.ids[j * kIdsPerSamplerWithResource + kSamplerSlot]);
                vkImgInfos[j].imageView = texture->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::Texture: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const TextureInfo *texture = As<const TextureInfo>(uniform.ids[j]);
                if (texture->transient) {
                    RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used for sampling "
                                    "in a shader.");
                }
                vkImgInfos[j] = {};
                vkImgInfos[j].imageView = texture->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::StorageImage: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const TextureInfo *texture = As<const TextureInfo>(uniform.ids[j]);
                if (texture->transient) {
                    RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used for sampling "
                                    "in a shader.");
                }
                vkImgInfos[j] = {};
                vkImgInfos[j].imageView = texture->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::TextureBuffer: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorBufferInfo *vkBufInfos = storage.Make(storage.bufferInfos, numDescriptors);
            VkBufferView *vkBufViews = storage.Make(storage.bufferViews, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[j]);
                vkBufInfos[j] = {};
                vkBufInfos[j].buffer = bufInfo->vkBuffer;
                vkBufInfos[j].range = bufInfo->size;

                vkBufViews[j] = bufInfo->vkView;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
            vkWrites[writesAmount].pBufferInfo = vkBufInfos;
            vkWrites[writesAmount].pTexelBufferView = vkBufViews;
        } break;
        case UniformType::SamplerWithTextureBuffer: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size()) / kIdsPerSamplerWithResource;
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);
            VkDescriptorBufferInfo *vkBufInfos = storage.Make(storage.bufferInfos, numDescriptors);
            VkBufferView *vkBufViews = storage.Make(storage.bufferViews, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                vkImgInfos[j] = {};
                vkImgInfos[j].sampler = HandleOf<VkSampler>(uniform.ids[j * kIdsPerSamplerWithResource + kSamplerSlot]);

                const BufferInfo *bufInfo =
                    As<const BufferInfo>(uniform.ids[j * kIdsPerSamplerWithResource + kResourceSlot]);
                vkBufInfos[j] = {};
                vkBufInfos[j].buffer = bufInfo->vkBuffer;
                vkBufInfos[j].range = bufInfo->size;

                vkBufViews[j] = bufInfo->vkView;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
            vkWrites[writesAmount].pBufferInfo = vkBufInfos;
            vkWrites[writesAmount].pTexelBufferView = vkBufViews;
        } break;
        case UniformType::ImageBuffer: {
            // Godot: CRASH_NOW_MSG("Unimplemented!"); // TODO.
            RUNIC_LOG_ERROR("RUNIC: vulkan: Unimplemented!");
            std::abort();
        } break;
        case UniformType::UniformBuffer: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer with BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_UNIFORM_BUFFER instead of "
                                "UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::UniformBufferDynamic: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (!bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer without BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC instead of "
                                "UNIFORM_TYPE_UNIFORM_BUFFER.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }
            if (numDynamicBuffers >= kMaxDynamicBuffers) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Uniform set exceeded the limit of dynamic/persistent buffers. ({}).",
                                kMaxDynamicBuffers);
                return DriverUniformSetId();
            }

            dynamicBuffers[numDynamicBuffers++] = bufInfo;
            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::StorageBuffer: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer with BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_STORAGE_BUFFER instead of "
                                "UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::StorageBufferDynamic: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (!bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer without BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC instead of "
                                "UNIFORM_TYPE_STORAGE_BUFFER.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }
            if (numDynamicBuffers >= kMaxDynamicBuffers) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Uniform set exceeded the limit of dynamic/persistent buffers. ({}).",
                                kMaxDynamicBuffers);
                return DriverUniformSetId();
            }

            dynamicBuffers[numDynamicBuffers++] = bufInfo;
            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::InputAttachment: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < uniform.ids.size(); j++) {
                vkImgInfos[j] = {};
                vkImgInfos[j].imageView = As<const TextureInfo>(uniform.ids[j])->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::AccelerationStructure: {
            const AccelerationStructureInfo *accelInfo = As<const AccelerationStructureInfo>(uniform.ids[kFirstId]);
            auto &accelerationStructureWrite = storage.accelerationStructureWrites.emplace_back(
                std::make_unique<VkWriteDescriptorSetAccelerationStructureKHR>());
            accelerationStructureWrite->sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
            accelerationStructureWrite->accelerationStructureCount = kOneAccelerationStructure;
            accelerationStructureWrite->pAccelerationStructures = &accelInfo->vkAccelerationStructure;

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            vkWrites[writesAmount].pNext = accelerationStructureWrite.get();
        } break;
        default: {
            RUNIC_ASSERT(false);
        }
        }

        if (addWrite) {
            vkWrites[writesAmount].dstBinding = uniform.binding;
            vkWrites[writesAmount].descriptorCount = numDescriptors;
            writesAmount++;
        }

        if (poolKey.uniformType[Raw(uniform.type)] == kMaxUniformPoolElement) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: Uniform set reached the limit of bindings for the same type ({}).",
                            kMaxUniformPoolElement);
            return DriverUniformSetId();
        }
        poolKey.uniformType[Raw(uniform.type)] += numDescriptors;
    }

    const bool linearPool = linearPoolIndex >= 0;
    DescriptorSetPools &pools = linearPool ? m_LinearDescriptorSetPools[linearPoolIndex] : m_DescriptorSetPools;
    auto poolSetsIt = pools.find(poolKey);
    if (poolSetsIt == pools.end()) {
        poolSetsIt = pools.emplace(poolKey, std::unordered_map<VkDescriptorPool, std::uint32_t>()).first;
    }

    VkDescriptorSetAllocateInfo descriptorSetAllocateInfo = {};
    descriptorSetAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptorSetAllocateInfo.descriptorSetCount = kOneSet;
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    descriptorSetAllocateInfo.pSetLayouts = &shaderInfo->vkDescriptorSetLayouts[setIndex];

    VkDescriptorSet vkDescriptorSet = VK_NULL_HANDLE;
    for (auto &[pool, count] : poolSetsIt->second) {
        if (count < m_MaxDescriptorSetsPerPool) {
            descriptorSetAllocateInfo.descriptorPool = pool;
            const VkResult res = vkAllocateDescriptorSets(m_VkDevice, &descriptorSetAllocateInfo, &vkDescriptorSet);

            // Break early on success.
            if (res == VK_SUCCESS) {
                break;
            }

            // "Fragmented pool" and "out of memory pool" errors are handled by creating more pools. Any other error
            // is unexpected.
            if (res != VK_ERROR_FRAGMENTED_POOL && res != VK_ERROR_OUT_OF_POOL_MEMORY) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate Vulkan descriptor sets (VkResult error {})",
                                Raw(res));
                return DriverUniformSetId();
            }
        }
    }

    // Create a new pool when no allocations could be made from the existing pools.
    if (vkDescriptorSet == VK_NULL_HANDLE) {
        descriptorSetAllocateInfo.descriptorPool = DescriptorSetPoolCreate(poolKey, linearPool);
        const VkResult res = vkAllocateDescriptorSets(m_VkDevice, &descriptorSetAllocateInfo, &vkDescriptorSet);

        // All errors are unexpected at this stage.
        if (res != VK_SUCCESS) {
            vkDestroyDescriptorPool(m_VkDevice, descriptorSetAllocateInfo.descriptorPool,
                                    VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_POOL));
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate Vulkan descriptor sets (VkResult error {})", Raw(res));
            return DriverUniformSetId();
        }
    }

    RUNIC_ASSERT(descriptorSetAllocateInfo.descriptorPool != VK_NULL_HANDLE && vkDescriptorSet != VK_NULL_HANDLE);
    poolSetsIt->second[descriptorSetAllocateInfo.descriptorPool]++;

    for (std::uint32_t i = 0; i < writesAmount; i++) {
        vkWrites[i].dstSet = vkDescriptorSet;
    }
    vkUpdateDescriptorSets(m_VkDevice, writesAmount, PtrOrNull(vkWrites), kNoCopies, nullptr);

    // Bookkeep.

    UniformSetInfo *usi = VersatileResource::Allocate<UniformSetInfo>(m_ResourcesAllocator);
    usi->vkDescriptorSet = vkDescriptorSet;
    if (linearPoolIndex >= 0) {
        usi->vkLinearDescriptorPool = descriptorSetAllocateInfo.descriptorPool;
    } else {
        usi->vkDescriptorPool = descriptorSetAllocateInfo.descriptorPool;
    }
    usi->poolSetsIt = poolSetsIt;
    usi->dynamicBuffers.assign(dynamicBuffers.begin(), dynamicBuffers.begin() + numDynamicBuffers);

    return DriverUniformSetId{IdOf(usi)};
}

void VulkanDriver::UniformSetFree(DriverUniformSetId uniformSet) {
    UniformSetInfo *usi = As<UniformSetInfo>(uniformSet.id);

    if (usi->vkLinearDescriptorPool) {
        // Nothing to do. All sets are freed at once using vkResetDescriptorPool.
        //
        // We can NOT decrease the reference count (i.e. call DescriptorSetPoolUnreference())
        // because the pool is linear (i.e. the freed set can't be recycled) and further calls to
        // UniformSetCreate() need usi->poolSetsIt->second to stay so that we can
        // tell if the pool has ran out of space and we need to create a new pool.
    } else {
        vkFreeDescriptorSets(m_VkDevice, usi->vkDescriptorPool, kOneSet, &usi->vkDescriptorSet);
        DescriptorSetPoolUnreference(usi->poolSetsIt, usi->vkDescriptorPool, kNoLinearPool);
    }

    VersatileResource::Free(m_ResourcesAllocator, usi);
}

bool VulkanDriver::UniformSetsHaveLinearPools() const { return true; }

std::uint32_t VulkanDriver::UniformSetsGetDynamicOffsets(std::span<const DriverUniformSetId> uniformSets,
                                                         DriverShaderId, std::uint32_t, std::uint32_t setCount) const {
    std::uint32_t mask = 0u;
    std::uint32_t shift = 0u;
    std::size_t currDynamicOffset = 0u;

    for (std::uint32_t i = 0; i < setCount; i++) {
        const UniformSetInfo *usi = As<const UniformSetInfo>(uniformSets[i].id);
        // At this point this assert should already have been validated.
        RUNIC_ASSERT(currDynamicOffset + usi->dynamicBuffers.size() <= kMaxDynamicBuffers);

        for (const BufferInfo *dynamicBuffer : usi->dynamicBuffers) {
            RUNIC_ASSERT(dynamicBuffer->frameIdx < kMaxFrameIndexInMask);
            mask |= dynamicBuffer->frameIdx << shift;
            shift += kDynamicOffsetShift;
        }
        currDynamicOffset += usi->dynamicBuffers.size();
    }

    return mask;
}

void VulkanDriver::LinearUniformSetPoolsReset(int linearPoolIndex) {
    if (m_LinearDescriptorPoolsEnabled) {
        DescriptorSetPools &poolsToReset = m_LinearDescriptorSetPools[linearPoolIndex];
        for (auto &[key, poolMap] : poolsToReset) {
            for (auto &[pool, count] : poolMap) {
                vkResetDescriptorPool(m_VkDevice, pool, kNoResetFlags);
                count = 0;
            }
        }
    }
}

// ----- COMMANDS -----

void VulkanDriver::CommandUniformSetPrepareForUse(DriverCommandBufferId, DriverUniformSetId, DriverShaderId,
                                                  std::uint32_t) {}
/******************/
/**** TRANSFER ****/
/******************/

static_assert(sizeof(BufferCopyRegion) == sizeof(VkBufferCopy) &&
              offsetof(BufferCopyRegion, srcOffset) == offsetof(VkBufferCopy, srcOffset) &&
              offsetof(BufferCopyRegion, dstOffset) == offsetof(VkBufferCopy, dstOffset) &&
              offsetof(BufferCopyRegion, size) == offsetof(VkBufferCopy, size));

namespace {
constexpr std::uint32_t kOneRegion = 1;
constexpr std::uint32_t kOneSubresourceRange = 1;
constexpr std::uint32_t kFillWithZero = 0;
constexpr std::uint32_t kSmallestExtent = 1u;

void TextureSubresourceRangeToVk(const TextureSubresourceRange &subresources, VkImageSubresourceRange *vkSubresources) {
    *vkSubresources = {};
    vkSubresources->aspectMask = static_cast<VkImageAspectFlags>(Raw(subresources.aspect));
    vkSubresources->baseMipLevel = subresources.baseMipmap;
    vkSubresources->levelCount = subresources.mipmapCount;
    vkSubresources->baseArrayLayer = subresources.baseLayer;
    vkSubresources->layerCount = subresources.layerCount;
}

void TextureSubresourceLayersToVk(const TextureSubresourceLayers &subresources,
                                  VkImageSubresourceLayers *vkSubresources) {
    *vkSubresources = {};
    vkSubresources->aspectMask = static_cast<VkImageAspectFlags>(Raw(subresources.aspect));
    vkSubresources->mipLevel = subresources.mipmap;
    vkSubresources->baseArrayLayer = subresources.baseLayer;
    vkSubresources->layerCount = subresources.layerCount;
}

void BufferTextureCopyRegionToVk(const BufferTextureCopyRegion &copyRegion, std::uint32_t bufferRowLength,
                                 VkBufferImageCopy *vkCopyRegion) {
    *vkCopyRegion = {};
    vkCopyRegion->bufferOffset = copyRegion.bufferOffset;
    vkCopyRegion->bufferRowLength = bufferRowLength;
    vkCopyRegion->imageSubresource.aspectMask =
        static_cast<VkImageAspectFlags>(1u << Raw(copyRegion.textureSubresource.aspect));
    vkCopyRegion->imageSubresource.mipLevel = copyRegion.textureSubresource.mipmap;
    vkCopyRegion->imageSubresource.baseArrayLayer = copyRegion.textureSubresource.layer;
    vkCopyRegion->imageSubresource.layerCount = kOneLayer;
    vkCopyRegion->imageOffset.x = copyRegion.textureOffset.x;
    vkCopyRegion->imageOffset.y = copyRegion.textureOffset.y;
    vkCopyRegion->imageOffset.z = copyRegion.textureOffset.z;
    vkCopyRegion->imageExtent.width = static_cast<std::uint32_t>(copyRegion.textureRegionSize.x);
    vkCopyRegion->imageExtent.height = static_cast<std::uint32_t>(copyRegion.textureRegionSize.y);
    vkCopyRegion->imageExtent.depth = static_cast<std::uint32_t>(copyRegion.textureRegionSize.z);
}

void TextureCopyRegionToVk(const TextureCopyRegion &copyRegion, VkImageCopy *vkCopyRegion) {
    *vkCopyRegion = {};
    TextureSubresourceLayersToVk(copyRegion.srcSubresources, &vkCopyRegion->srcSubresource);
    vkCopyRegion->srcOffset.x = copyRegion.srcOffset.x;
    vkCopyRegion->srcOffset.y = copyRegion.srcOffset.y;
    vkCopyRegion->srcOffset.z = copyRegion.srcOffset.z;
    TextureSubresourceLayersToVk(copyRegion.dstSubresources, &vkCopyRegion->dstSubresource);
    vkCopyRegion->dstOffset.x = copyRegion.dstOffset.x;
    vkCopyRegion->dstOffset.y = copyRegion.dstOffset.y;
    vkCopyRegion->dstOffset.z = copyRegion.dstOffset.z;
    vkCopyRegion->extent.width = static_cast<std::uint32_t>(copyRegion.size.x);
    vkCopyRegion->extent.height = static_cast<std::uint32_t>(copyRegion.size.y);
    vkCopyRegion->extent.depth = static_cast<std::uint32_t>(copyRegion.size.z);
}

// The buffer row length in texels Godot derives from a region's row pitch.
std::vector<VkBufferImageCopy> BufferTextureCopyRegionsToVk(DataFormat format,
                                                            std::span<const BufferTextureCopyRegion> regions) {
    const std::uint32_t pixelSize = FormatPixelSize(format);
    const std::uint32_t blockSize = FormatBlockByteSize(format);
    std::uint32_t blockW = 0;
    std::uint32_t blockH = 0;
    FormatBlockDimensions(format, blockW, blockH);

    std::vector<VkBufferImageCopy> vkCopyRegions(regions.size());
    for (std::uint32_t i = 0; i < regions.size(); i++) {
        BufferTextureCopyRegionToVk(regions[i],
                                    static_cast<std::uint32_t>(regions[i].rowPitch * blockW / (pixelSize * blockSize)),
                                    &vkCopyRegions[i]);
    }
    return vkCopyRegions;
}
} // namespace

void VulkanDriver::CommandClearBuffer(DriverCommandBufferId commandBufferId, DriverBufferId buffer,
                                      std::uint64_t offset, std::uint64_t size) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    vkCmdFillBuffer(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset, size, kFillWithZero);
}

void VulkanDriver::CommandCopyBuffer(DriverCommandBufferId commandBufferId, DriverBufferId srcBuffer,
                                     DriverBufferId dstBuffer, std::span<const BufferCopyRegion> regions) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *srcBufInfo = As<const BufferInfo>(srcBuffer.id);
    const BufferInfo *dstBufInfo = As<const BufferInfo>(dstBuffer.id);
    vkCmdCopyBuffer(commandBuffer->vkCommandBuffer, srcBufInfo->vkBuffer, dstBufInfo->vkBuffer,
                    static_cast<std::uint32_t>(regions.size()), reinterpret_cast<const VkBufferCopy *>(regions.data()));
}

void VulkanDriver::CommandCopyTexture(DriverCommandBufferId commandBufferId, DriverTextureId srcTexture,
                                      TextureLayout srcTextureLayout, DriverTextureId dstTexture,
                                      TextureLayout dstTextureLayout, std::span<const TextureCopyRegion> regions) {
    std::vector<VkImageCopy> vkCopyRegions(regions.size());
    for (std::uint32_t i = 0; i < regions.size(); i++) {
        TextureCopyRegionToVk(regions[i], &vkCopyRegions[i]);
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *srcTexInfo = As<const TextureInfo>(srcTexture.id);
    const TextureInfo *dstTexInfo = As<const TextureInfo>(dstTexture.id);

    if (srcTexInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT srcTexture must not be used in CommandCopyTexture.");
    }
    if (dstTexInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT dstTexture must not be used in CommandCopyTexture.");
    }

    vkCmdCopyImage(commandBuffer->vkCommandBuffer, srcTexInfo->vkViewCreateInfo.image, RdToVkLayout(srcTextureLayout),
                   dstTexInfo->vkViewCreateInfo.image, RdToVkLayout(dstTextureLayout),
                   static_cast<std::uint32_t>(regions.size()), PtrOrNull(vkCopyRegions));
}

void VulkanDriver::CommandResolveTexture(DriverCommandBufferId commandBufferId, DriverTextureId srcTexture,
                                         TextureLayout srcTextureLayout, std::uint32_t srcLayer,
                                         std::uint32_t srcMipmap, DriverTextureId dstTexture,
                                         TextureLayout dstTextureLayout, std::uint32_t dstLayer,
                                         std::uint32_t dstMipmap) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *srcTexInfo = As<const TextureInfo>(srcTexture.id);
    const TextureInfo *dstTexInfo = As<const TextureInfo>(dstTexture.id);

    VkImageResolve vkResolve = {};
    vkResolve.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vkResolve.srcSubresource.mipLevel = srcMipmap;
    vkResolve.srcSubresource.baseArrayLayer = srcLayer;
    vkResolve.srcSubresource.layerCount = kOneLayer;
    vkResolve.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vkResolve.dstSubresource.mipLevel = dstMipmap;
    vkResolve.dstSubresource.baseArrayLayer = dstLayer;
    vkResolve.dstSubresource.layerCount = kOneLayer;
    vkResolve.extent.width = std::max(kSmallestExtent, srcTexInfo->vkCreateInfo.extent.width >> srcMipmap);
    vkResolve.extent.height = std::max(kSmallestExtent, srcTexInfo->vkCreateInfo.extent.height >> srcMipmap);
    vkResolve.extent.depth = std::max(kSmallestExtent, srcTexInfo->vkCreateInfo.extent.depth >> srcMipmap);

    if (srcTexInfo->transient) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT srcTexture must not be used in "
                        "CommandResolveTexture. Use a resolve store action pass instead.");
    }
    if (dstTexInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT dstTexture must not be used in CommandResolveTexture.");
    }

    vkCmdResolveImage(commandBuffer->vkCommandBuffer, srcTexInfo->vkViewCreateInfo.image,
                      RdToVkLayout(srcTextureLayout), dstTexInfo->vkViewCreateInfo.image,
                      RdToVkLayout(dstTextureLayout), kOneRegion, &vkResolve);
}

void VulkanDriver::CommandClearColorTexture(DriverCommandBufferId commandBufferId, DriverTextureId texture,
                                            TextureLayout textureLayout, const ClearColor &color,
                                            const TextureSubresourceRange &subresources) {
    VkClearColorValue vkColor = {};
    static_assert(sizeof(ClearColor) == sizeof(VkClearColorValue::float32));
    std::memcpy(&vkColor.float32, &color, sizeof(VkClearColorValue::float32));

    VkImageSubresourceRange vkSubresources = {};
    TextureSubresourceRangeToVk(subresources, &vkSubresources);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used in "
                        "CommandClearColorTexture. Use a clear store action pass instead.");
    }
    vkCmdClearColorImage(commandBuffer->vkCommandBuffer, texInfo->vkViewCreateInfo.image, RdToVkLayout(textureLayout),
                         &vkColor, kOneSubresourceRange, &vkSubresources);
}

void VulkanDriver::CommandClearDepthStencilTexture(DriverCommandBufferId commandBufferId, DriverTextureId texture,
                                                   TextureLayout textureLayout, float depth, std::uint8_t stencil,
                                                   const TextureSubresourceRange &subresources) {
    VkClearDepthStencilValue vkDepthStencil = {};
    vkDepthStencil.depth = depth;
    vkDepthStencil.stencil = stencil;

    VkImageSubresourceRange vkSubresources = {};
    TextureSubresourceRangeToVk(subresources, &vkSubresources);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used in "
                        "CommandClearDepthStencilTexture. Use a clear store action pass instead.");
    }
    vkCmdClearDepthStencilImage(commandBuffer->vkCommandBuffer, texInfo->vkViewCreateInfo.image,
                                RdToVkLayout(textureLayout), &vkDepthStencil, kOneSubresourceRange, &vkSubresources);
}

void VulkanDriver::CommandCopyBufferToTexture(DriverCommandBufferId commandBufferId, DriverBufferId srcBuffer,
                                              DriverTextureId dstTexture, TextureLayout dstTextureLayout,
                                              std::span<const BufferTextureCopyRegion> regions) {
    const TextureInfo *texInfo = As<const TextureInfo>(dstTexture.id);

    if (texInfo->isSubsampled) {
        // Subsampled images can't be copied into, only used as attachments to a framebuffer.
        return;
    }

    const std::vector<VkBufferImageCopy> vkCopyRegions = BufferTextureCopyRegionsToVk(texInfo->rdFormat, regions);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(srcBuffer.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT dstTexture must not be used in CommandCopyBufferToTexture.");
    }
    vkCmdCopyBufferToImage(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, texInfo->vkViewCreateInfo.image,
                           RdToVkLayout(dstTextureLayout), static_cast<std::uint32_t>(regions.size()),
                           PtrOrNull(vkCopyRegions));
}

void VulkanDriver::CommandCopyTextureToBuffer(DriverCommandBufferId commandBufferId, DriverTextureId srcTexture,
                                              TextureLayout srcTextureLayout, DriverBufferId dstBuffer,
                                              std::span<const BufferTextureCopyRegion> regions) {
    const TextureInfo *texInfo = As<const TextureInfo>(srcTexture.id);

    const std::vector<VkBufferImageCopy> vkCopyRegions = BufferTextureCopyRegionsToVk(texInfo->rdFormat, regions);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(dstBuffer.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT srcTexture must not be used in CommandCopyTextureToBuffer.");
    }
    vkCmdCopyImageToBuffer(commandBuffer->vkCommandBuffer, texInfo->vkViewCreateInfo.image,
                           RdToVkLayout(srcTextureLayout), bufInfo->vkBuffer,
                           static_cast<std::uint32_t>(regions.size()), PtrOrNull(vkCopyRegions));
}
/******************/
/**** PIPELINE ****/
/******************/

void VulkanDriver::PipelineFree(DriverPipelineId pipeline) {
    vkDestroyPipeline(m_VkDevice, HandleOf<VkPipeline>(pipeline.id),
                      VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE));
}

// ----- BINDING -----

void VulkanDriver::CommandBindPushConstants(DriverCommandBufferId commandBufferId, DriverShaderId shader,
                                            std::uint32_t dstFirstIndex, std::span<const std::uint32_t> data) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    vkCmdPushConstants(commandBuffer->vkCommandBuffer, shaderInfo->vkPipelineLayout, shaderInfo->vkPushConstantStages,
                       static_cast<std::uint32_t>(dstFirstIndex * sizeof(std::uint32_t)),
                       static_cast<std::uint32_t>(data.size() * sizeof(std::uint32_t)), data.data());
}

// ----- CACHE -----

namespace {
// Godot's hash_murmur3_buffer (core/templates/hashfuncs.cpp) with its HASH_MURMUR3_SEED: MurmurHash3, 32-bit. All
// MurmurHash versions are public domain software, and the author disclaims all copyright to their code.
constexpr std::uint32_t kMurmur3Seed = 0x7F07C65;
constexpr std::uint32_t kMurmur3C1 = 0xcc9e2d51;
constexpr std::uint32_t kMurmur3C2 = 0x1b873593;
constexpr std::uint32_t kMurmur3BlockMix = 0xe6546b64;
constexpr std::uint32_t kMurmur3Multiplier = 5;
constexpr int kMurmur3BlockRotation = 15;
constexpr int kMurmur3HashRotation = 13;
constexpr std::uint32_t kMurmur3Fmix1 = 0x85ebca6b;
constexpr std::uint32_t kMurmur3Fmix2 = 0xc2b2ae35;
constexpr int kMurmur3FmixShift1 = 16;
constexpr int kMurmur3FmixShift2 = 13;
constexpr std::uint32_t kMurmur3TailMask = 3;
constexpr std::uint32_t kBitsPerWord = 32;
constexpr int kByteShift1 = 8;
constexpr int kByteShift2 = 16;

constexpr std::uint32_t HashRotl32(std::uint32_t x, int r) { return (x << r) | (x >> (kBitsPerWord - r)); }

constexpr std::uint32_t HashFmix32(std::uint32_t h) {
    h ^= h >> kMurmur3FmixShift1;
    h *= kMurmur3Fmix1;
    h ^= h >> kMurmur3FmixShift2;
    h *= kMurmur3Fmix2;
    h ^= h >> kMurmur3FmixShift1;
    return h;
}

std::uint32_t HashMurmur3Buffer(const void *key, int length, std::uint32_t seed = kMurmur3Seed) {
    const auto *data = static_cast<const std::uint8_t *>(key);
    const int nblocks = length / static_cast<int>(sizeof(std::uint32_t));

    std::uint32_t h1 = seed;

    for (int i = 0; i < nblocks; i++) {
        std::uint32_t k1 = 0;
        // Use memcpy to avoid UB with strict-aliasing.
        std::memcpy(&k1, data + i * sizeof(std::uint32_t), sizeof(std::uint32_t));

        k1 *= kMurmur3C1;
        k1 = HashRotl32(k1, kMurmur3BlockRotation);
        k1 *= kMurmur3C2;

        h1 ^= k1;
        h1 = HashRotl32(h1, kMurmur3HashRotation);
        h1 = h1 * kMurmur3Multiplier + kMurmur3BlockMix;
    }

    const std::uint8_t *tail = data + nblocks * sizeof(std::uint32_t);

    std::uint32_t k1 = 0;

    switch (static_cast<std::uint32_t>(length) & kMurmur3TailMask) {
    case 3:
        k1 ^= static_cast<std::uint32_t>(tail[2]) << kByteShift2;
        [[fallthrough]];
    case 2:
        k1 ^= static_cast<std::uint32_t>(tail[1]) << kByteShift1;
        [[fallthrough]];
    case 1:
        k1 ^= tail[0];
        k1 *= kMurmur3C1;
        k1 = HashRotl32(k1, kMurmur3BlockRotation);
        k1 *= kMurmur3C2;
        h1 ^= k1;
        break;
    default:
        break;
    }

    // Finalize with additional bit mixing.
    h1 ^= static_cast<std::uint32_t>(length);
    return HashFmix32(h1);
}
} // namespace

int VulkanDriver::s_CachingInstanceCount = 0;

bool VulkanDriver::PipelineCacheCreate(const std::vector<std::uint8_t> &data) {
    if (s_CachingInstanceCount) {
        RUNIC_LOG_WARNING("RUNIC: vulkan: There's already a VulkanDriver instance doing PSO caching. Only one can at "
                          "the same time. This one won't.");
        return false;
    }
    s_CachingInstanceCount++;

    m_PipelinesCache.currentSize = 0;
    m_PipelinesCache.buffer.resize(sizeof(PipelineCacheHeader));

    // Parse.
    {
        if (data.empty()) {
            // No pre-existing cache, just create it.
        } else if (data.size() <= sizeof(PipelineCacheHeader)) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: Invalid/corrupt Vulkan pipelines cache. Existing shader pipeline cache "
                            "will be ignored, which may result in stuttering during gameplay.");
        } else {
            const auto *loadedHeader = reinterpret_cast<const PipelineCacheHeader *>(data.data());
            if (loadedHeader->magic != kPipelineCacheMagicBase + VK_PIPELINE_CACHE_HEADER_VERSION_ONE) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan: Invalid Vulkan pipelines cache magic number. Existing shader "
                                "pipeline cache will be ignored, which may result in stuttering during gameplay.");
            } else {
                const std::uint8_t *loadedBufferStart = data.data() + sizeof(PipelineCacheHeader);
                const auto loadedBufferSize = static_cast<std::uint32_t>(data.size() - sizeof(PipelineCacheHeader));
                const auto *currentHeader =
                    reinterpret_cast<const PipelineCacheHeader *>(m_PipelinesCache.buffer.data());
                if (loadedHeader->dataHash !=
                        HashMurmur3Buffer(loadedBufferStart, static_cast<int>(loadedBufferSize)) ||
                    loadedHeader->dataSize != loadedBufferSize || loadedHeader->vendorId != currentHeader->vendorId ||
                    loadedHeader->deviceId != currentHeader->deviceId ||
                    loadedHeader->driverVersion != currentHeader->driverVersion ||
                    std::memcmp(loadedHeader->uuid, currentHeader->uuid, VK_UUID_SIZE) != 0 ||
                    loadedHeader->driverAbi != currentHeader->driverAbi) {
                    RUNIC_LOG_DEBUG("RUNIC: vulkan: Invalid Vulkan pipelines cache header. This may be due to an "
                                    "engine change, GPU change or graphics driver version change. Existing shader "
                                    "pipeline cache will be ignored, which may result in stuttering during gameplay.");
                } else {
                    m_PipelinesCache.currentSize = loadedBufferSize;
                    m_PipelinesCache.buffer = data;
                }
            }
        }
    }

    // Create.
    {
        VkPipelineCacheCreateInfo cacheInfo = {};
        cacheInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
        cacheInfo.initialDataSize = m_PipelinesCache.buffer.size() - sizeof(PipelineCacheHeader);
        cacheInfo.pInitialData = m_PipelinesCache.buffer.data() + sizeof(PipelineCacheHeader);

        const VkResult err = vkCreatePipelineCache(m_VkDevice, &cacheInfo,
                                                   VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_CACHE),
                                                   &m_PipelinesCache.vkCache);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_WARNING("RUNIC: vulkan: vkCreatePipelinecache failed with error {}.", Raw(err));
            return false;
        }
    }

    return true;
}

void VulkanDriver::PipelineCacheFree() {
    RUNIC_ASSERT(m_PipelinesCache.vkCache);

    vkDestroyPipelineCache(m_VkDevice, m_PipelinesCache.vkCache,
                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_CACHE));
    m_PipelinesCache.vkCache = VK_NULL_HANDLE;

    RUNIC_ASSERT(s_CachingInstanceCount > 0);
    s_CachingInstanceCount--;
}

std::size_t VulkanDriver::PipelineCacheQuerySize() {
    RUNIC_ASSERT(m_PipelinesCache.vkCache);

    // FIXME:
    // We're letting the cache grow unboundedly. We may want to set at limit and see if implementations use LRU or the
    // like. If we do, we won't be able to assume any longer that the cache is dirty if, and only if, it has grown.
    const VkResult err =
        vkGetPipelineCacheData(m_VkDevice, m_PipelinesCache.vkCache, &m_PipelinesCache.currentSize, nullptr);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't get Vulkan pipeline cache data (VkResult error {})", Raw(err));
        return 0;
    }

    return m_PipelinesCache.currentSize;
}

std::vector<std::uint8_t> VulkanDriver::PipelineCacheSerialize() {
    RUNIC_ASSERT(m_PipelinesCache.vkCache);

    m_PipelinesCache.buffer.resize(m_PipelinesCache.currentSize + sizeof(PipelineCacheHeader));

    const VkResult err = vkGetPipelineCacheData(m_VkDevice, m_PipelinesCache.vkCache, &m_PipelinesCache.currentSize,
                                                m_PipelinesCache.buffer.data() + sizeof(PipelineCacheHeader));
    // Incomplete is OK because the cache may have grown since the size was queried (unless when exiting).
    if (err != VK_SUCCESS && err != VK_INCOMPLETE) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't get Vulkan pipeline cache data (VkResult error {})", Raw(err));
        return {};
    }

    // The real buffer size may now be bigger than the updated currentSize.
    // We take into account the new size but keep the buffer resized in a worst-case fashion.

    auto *header = reinterpret_cast<PipelineCacheHeader *>(m_PipelinesCache.buffer.data());
    header->dataSize = static_cast<std::uint32_t>(m_PipelinesCache.currentSize);
    header->dataHash = HashMurmur3Buffer(m_PipelinesCache.buffer.data() + sizeof(PipelineCacheHeader),
                                         static_cast<int>(m_PipelinesCache.currentSize));

    return m_PipelinesCache.buffer;
}

/*******************/
/**** RENDERING ****/
/*******************/

// ----- SUBPASS -----

// AttachmentLoadOp == VkAttachmentLoadOp.
static_assert(Raw(AttachmentLoadOp::Load) == VK_ATTACHMENT_LOAD_OP_LOAD);
static_assert(Raw(AttachmentLoadOp::Clear) == VK_ATTACHMENT_LOAD_OP_CLEAR);
static_assert(Raw(AttachmentLoadOp::DontCare) == VK_ATTACHMENT_LOAD_OP_DONT_CARE);

// AttachmentStoreOp == VkAttachmentStoreOp.
static_assert(Raw(AttachmentStoreOp::Store) == VK_ATTACHMENT_STORE_OP_STORE);
static_assert(Raw(AttachmentStoreOp::DontCare) == VK_ATTACHMENT_STORE_OP_DONT_CARE);

// Assuming Vulkan and the driver's are backed by uint32_t in:
// - VkSubpassDescription2::pPreserveAttachments and Subpass::preserveAttachments.
// - VkRenderPassCreateInfo2KHR::pCorrelatedViewMasks and the view correlation mask.

namespace {
constexpr std::uint32_t kSingleView = 1;
constexpr std::uint32_t kNoViewMask = 0;
constexpr std::uint32_t kNoCorrelatedViewMasks = 0;
constexpr std::uint32_t kOneCorrelatedViewMask = 1;
constexpr float kViewportMinDepth = 0.0f;
constexpr float kViewportMaxDepth = 1.0f;
constexpr std::uint32_t kFirstViewport = 0;
constexpr std::uint32_t kFirstScissor = 0;
constexpr std::uint32_t kFirstBinding = 0;
constexpr std::uint32_t kClearBaseLayer = 0;
constexpr std::uint32_t kOneImageBarrier = 1;
constexpr std::uint32_t kDynamicOffsetMask = 0xFu;
constexpr std::uint64_t kVertexFrameMask = 0x3; // Assuming max 4 frames.
constexpr std::uint32_t kVertexFrameShift = 2;

void AttachmentReferenceToVk(const AttachmentReference &attachmentReference,
                             VkAttachmentReference2KHR *vkAttachmentReference) {
    *vkAttachmentReference = {};
    vkAttachmentReference->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
    vkAttachmentReference->attachment = attachmentReference.attachment;
    vkAttachmentReference->layout = RdToVkLayout(attachmentReference.layout);
    vkAttachmentReference->aspectMask = static_cast<VkImageAspectFlags>(Raw(attachmentReference.aspect));
}

std::vector<VkAttachmentReference2KHR> AttachmentReferencesToVk(std::span<const AttachmentReference> references) {
    std::vector<VkAttachmentReference2KHR> vkReferences(references.size());
    for (std::uint32_t j = 0; j < references.size(); j++) {
        AttachmentReferenceToVk(references[j], &vkReferences[j]);
    }
    return vkReferences;
}

VkSubpassContents SubpassContents(CommandBufferType commandBufferType) {
    return commandBufferType == CommandBufferType::Primary ? VK_SUBPASS_CONTENTS_INLINE
                                                           : VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS;
}
} // namespace

DriverRenderPassId VulkanDriver::RenderPassCreate(std::span<const Attachment> attachments,
                                                  std::span<const Subpass> subpasses,
                                                  std::span<const SubpassDependency> subpassDependencies,
                                                  std::uint32_t viewCount,
                                                  AttachmentReference fragmentDensityMapAttachment) {
    // These are only used if we use multiview but we need to define them in scope.
    const std::uint32_t viewMask = (1u << viewCount) - 1;
    const std::uint32_t correlationMask = (1u << viewCount) - 1;

    std::vector<VkAttachmentDescription2KHR> vkAttachments(attachments.size());
    for (std::uint32_t i = 0; i < attachments.size(); i++) {
        vkAttachments[i] = {};
        vkAttachments[i].sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2_KHR;
        vkAttachments[i].format = RdToVkFormat(attachments[i].format);
        vkAttachments[i].samples = EnsureSupportedSampleCount(attachments[i].samples);
        vkAttachments[i].loadOp = static_cast<VkAttachmentLoadOp>(attachments[i].loadOp);
        vkAttachments[i].storeOp = static_cast<VkAttachmentStoreOp>(attachments[i].storeOp);
        vkAttachments[i].stencilLoadOp = static_cast<VkAttachmentLoadOp>(attachments[i].stencilLoadOp);
        vkAttachments[i].stencilStoreOp = static_cast<VkAttachmentStoreOp>(attachments[i].stencilStoreOp);
        vkAttachments[i].initialLayout = RdToVkLayout(attachments[i].initialLayout);
        vkAttachments[i].finalLayout = RdToVkLayout(attachments[i].finalLayout);
    }

    // Godot's ALLOCA storage: every array and struct the subpasses point at lives until the pass is made.
    std::vector<std::vector<VkAttachmentReference2KHR>> referenceStorage;
    std::vector<std::unique_ptr<VkAttachmentReference2KHR>> singleReferenceStorage;
    std::vector<std::unique_ptr<VkFragmentShadingRateAttachmentInfoKHR>> fsrInfoStorage;
    std::vector<std::unique_ptr<VkSubpassDescriptionDepthStencilResolveKHR>> depthResolveInfoStorage;
    auto references = [&](std::span<const AttachmentReference> refs) {
        referenceStorage.push_back(AttachmentReferencesToVk(refs));
        return PtrOrNull(referenceStorage.back());
    };
    auto singleReference = [&]() {
        singleReferenceStorage.push_back(std::make_unique<VkAttachmentReference2KHR>());
        return singleReferenceStorage.back().get();
    };

    std::vector<VkSubpassDescription2KHR> vkSubpasses(subpasses.size());
    for (std::uint32_t i = 0; i < subpasses.size(); i++) {
        const VkAttachmentReference2KHR *vkSubpassInputAttachments = references(subpasses[i].inputReferences);
        const VkAttachmentReference2KHR *vkSubpassColorAttachments = references(subpasses[i].colorReferences);
        const VkAttachmentReference2KHR *vkSubpassResolveAttachments = references(subpasses[i].resolveReferences);

        VkAttachmentReference2KHR *vkSubpassDepthStencilAttachment = nullptr;
        if (subpasses[i].depthStencilReference.attachment != AttachmentReference::kUnused) {
            vkSubpassDepthStencilAttachment = singleReference();
            AttachmentReferenceToVk(subpasses[i].depthStencilReference, vkSubpassDepthStencilAttachment);
        }

        vkSubpasses[i] = {};
        vkSubpasses[i].sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2_KHR;
        vkSubpasses[i].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        vkSubpasses[i].viewMask = viewCount == kSingleView ? kNoViewMask : viewMask;
        vkSubpasses[i].inputAttachmentCount = static_cast<std::uint32_t>(subpasses[i].inputReferences.size());
        vkSubpasses[i].pInputAttachments = vkSubpassInputAttachments;
        vkSubpasses[i].colorAttachmentCount = static_cast<std::uint32_t>(subpasses[i].colorReferences.size());
        vkSubpasses[i].pColorAttachments = vkSubpassColorAttachments;
        vkSubpasses[i].pResolveAttachments = vkSubpassResolveAttachments;
        vkSubpasses[i].pDepthStencilAttachment = vkSubpassDepthStencilAttachment;
        vkSubpasses[i].preserveAttachmentCount = static_cast<std::uint32_t>(subpasses[i].preserveAttachments.size());
        vkSubpasses[i].pPreserveAttachments = PtrOrNull(subpasses[i].preserveAttachments);

        // Fragment shading rate.
        if (m_FsrCapabilities.attachmentSupported &&
            subpasses[i].fragmentShadingRateReference.attachment != AttachmentReference::kUnused) {
            VkAttachmentReference2KHR *vkSubpassFsrAttachment = singleReference();
            vkSubpassFsrAttachment->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
            vkSubpassFsrAttachment->attachment = subpasses[i].fragmentShadingRateReference.attachment;
            vkSubpassFsrAttachment->layout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;

            auto &vkFsrInfo = fsrInfoStorage.emplace_back(std::make_unique<VkFragmentShadingRateAttachmentInfoKHR>());
            vkFsrInfo->sType = VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR;
            vkFsrInfo->pNext = vkSubpasses[i].pNext;
            vkFsrInfo->pFragmentShadingRateAttachment = vkSubpassFsrAttachment;
            vkFsrInfo->shadingRateAttachmentTexelSize.width =
                static_cast<std::uint32_t>(subpasses[i].fragmentShadingRateTexelSize.x);
            vkFsrInfo->shadingRateAttachmentTexelSize.height =
                static_cast<std::uint32_t>(subpasses[i].fragmentShadingRateTexelSize.y);

            vkSubpasses[i].pNext = vkFsrInfo.get();
        }

        // Depth resolve.
        if (m_FramebufferDepthResolve &&
            subpasses[i].depthResolveReference.attachment != AttachmentReference::kUnused) {
            VkAttachmentReference2KHR *vkSubpassDepthResolveAttachment = singleReference();
            vkSubpassDepthResolveAttachment->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
            vkSubpassDepthResolveAttachment->attachment = subpasses[i].depthResolveReference.attachment;
            vkSubpassDepthResolveAttachment->layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

            auto &vkDepthResolveInfo =
                depthResolveInfoStorage.emplace_back(std::make_unique<VkSubpassDescriptionDepthStencilResolveKHR>());
            vkDepthResolveInfo->sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE;
            vkDepthResolveInfo->pNext = vkSubpasses[i].pNext;
            vkDepthResolveInfo->depthResolveMode = VK_RESOLVE_MODE_MAX_BIT_KHR;
            vkDepthResolveInfo->stencilResolveMode = VK_RESOLVE_MODE_NONE_KHR; // we don't resolve our stencil (for now)
            vkDepthResolveInfo->pDepthStencilResolveAttachment = vkSubpassDepthResolveAttachment;

            vkSubpasses[i].pNext = vkDepthResolveInfo.get();
        }
    }

    std::vector<VkSubpassDependency2KHR> vkSubpassDependencies(subpassDependencies.size());
    for (std::uint32_t i = 0; i < subpassDependencies.size(); i++) {
        vkSubpassDependencies[i] = {};
        vkSubpassDependencies[i].sType = VK_STRUCTURE_TYPE_SUBPASS_DEPENDENCY_2;
        vkSubpassDependencies[i].srcSubpass = subpassDependencies[i].srcSubpass;
        vkSubpassDependencies[i].dstSubpass = subpassDependencies[i].dstSubpass;
        vkSubpassDependencies[i].srcStageMask = RdToVkPipelineStages(subpassDependencies[i].srcStages);
        vkSubpassDependencies[i].dstStageMask = RdToVkPipelineStages(subpassDependencies[i].dstStages);
        vkSubpassDependencies[i].srcAccessMask = RdToVkAccessFlags(subpassDependencies[i].srcAccess);
        vkSubpassDependencies[i].dstAccessMask = RdToVkAccessFlags(subpassDependencies[i].dstAccess);
    }

    VkRenderPassCreateInfo2KHR createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2_KHR;
    createInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    createInfo.pAttachments = PtrOrNull(vkAttachments);
    createInfo.subpassCount = static_cast<std::uint32_t>(subpasses.size());
    createInfo.pSubpasses = PtrOrNull(vkSubpasses);
    createInfo.dependencyCount = static_cast<std::uint32_t>(subpassDependencies.size());
    createInfo.pDependencies = PtrOrNull(vkSubpassDependencies);
    createInfo.correlatedViewMaskCount = viewCount == kSingleView ? kNoCorrelatedViewMasks : kOneCorrelatedViewMask;
    createInfo.pCorrelatedViewMasks = viewCount == kSingleView ? nullptr : &correlationMask;

    // Multiview.
    std::vector<std::uint32_t> vkViewMasks;
    VkRenderPassMultiviewCreateInfo multiviewCreateInfo = {};
    if (viewCount > kSingleView && m_DeviceFunctions.CreateRenderPass2KHR == nullptr) {
        // This is only required when not using vkCreateRenderPass2.
        // We add it if vkCreateRenderPass2KHR is not supported,
        // resulting this in being passed to our vkCreateRenderPass fallback.

        vkViewMasks.assign(subpasses.size(), viewMask);

        multiviewCreateInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
        multiviewCreateInfo.subpassCount = static_cast<std::uint32_t>(subpasses.size());
        multiviewCreateInfo.pViewMasks = PtrOrNull(vkViewMasks);
        multiviewCreateInfo.correlationMaskCount = kOneCorrelatedViewMask;
        multiviewCreateInfo.pCorrelationMasks = &correlationMask;

        createInfo.pNext = &multiviewCreateInfo;
    }

    // Fragment density map.
    const bool usesFragmentDensityMap = m_FdmCapabilities.attachmentSupported &&
                                        fragmentDensityMapAttachment.attachment != AttachmentReference::kUnused;
    VkRenderPassFragmentDensityMapCreateInfoEXT vkFdmInfo = {};
    if (usesFragmentDensityMap) {
        vkFdmInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT;
        vkFdmInfo.fragmentDensityMapAttachment.attachment = fragmentDensityMapAttachment.attachment;
        vkFdmInfo.fragmentDensityMapAttachment.layout = RdToVkLayout(fragmentDensityMapAttachment.layout);
        vkFdmInfo.pNext = createInfo.pNext;
        createInfo.pNext = &vkFdmInfo;
    }

    VkRenderPass vkRenderPass = VK_NULL_HANDLE;
    const VkResult res = CreateRenderPass(
        m_VkDevice, &createInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_RENDER_PASS), &vkRenderPass);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan render pass (VkResult error {})", Raw(res));
        return DriverRenderPassId();
    }

    RenderPassInfo *renderPass = VersatileResource::Allocate<RenderPassInfo>(m_ResourcesAllocator);
    renderPass->vkRenderPass = vkRenderPass;
    renderPass->usesFragmentDensityMap = usesFragmentDensityMap;
    return DriverRenderPassId{IdOf(renderPass)};
}

void VulkanDriver::RenderPassFree(DriverRenderPassId renderPassId) {
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);
    vkDestroyRenderPass(m_VkDevice, renderPass->vkRenderPass,
                        VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_RENDER_PASS));
    VersatileResource::Free(m_ResourcesAllocator, renderPass);
}

// ----- COMMANDS -----

static_assert(sizeof(RenderPassClearValue) == sizeof(VkClearValue) &&
              offsetof(RenderPassClearValue, color) == offsetof(VkClearValue, color) &&
              offsetof(RenderPassClearValue, depthStencil) == offsetof(VkClearValue, depthStencil));

void VulkanDriver::CommandBeginRenderPass(DriverCommandBufferId commandBufferId, DriverRenderPassId renderPassId,
                                          DriverFramebufferId framebufferId, CommandBufferType commandBufferType,
                                          const Math::Rect2i &rect, std::span<const RenderPassClearValue> clearValues) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);

    if (framebuffer->swapChainAcquired) {
        // Insert a barrier to wait for the acquisition of the framebuffer before the render pass begins.
        VkImageMemoryBarrier imageBarrier = {};
        imageBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        imageBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        imageBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        imageBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        imageBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        imageBarrier.image = framebuffer->swapChainImage;
        imageBarrier.subresourceRange = framebuffer->swapChainImageSubresourceRange;
        vkCmdPipelineBarrier(commandBuffer->vkCommandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, kNoDependencyFlags, kNoBarriers, nullptr,
                             kNoBarriers, nullptr, kOneImageBarrier, &imageBarrier);
        framebuffer->swapChainAcquired = false;
    }

    VkRenderPassBeginInfo renderPassBegin = {};
    renderPassBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    renderPassBegin.renderPass = renderPass->vkRenderPass;
    renderPassBegin.framebuffer = framebuffer->vkFramebuffer;

    renderPassBegin.renderArea.offset.x = rect.position.x;
    renderPassBegin.renderArea.offset.y = rect.position.y;
    renderPassBegin.renderArea.extent.width = static_cast<std::uint32_t>(rect.size.x);
    renderPassBegin.renderArea.extent.height = static_cast<std::uint32_t>(rect.size.y);

    renderPassBegin.clearValueCount = static_cast<std::uint32_t>(clearValues.size());
    renderPassBegin.pClearValues = reinterpret_cast<const VkClearValue *>(clearValues.data());

    vkCmdBeginRenderPass(commandBuffer->vkCommandBuffer, &renderPassBegin, SubpassContents(commandBufferType));

    commandBuffer->activeFramebuffer = framebuffer;
    commandBuffer->activeRenderPass = renderPass;

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCmdBeginRenderPass Pass 0x{:X} Framebuffer 0x{:X}", renderPassId.id,
                       framebufferId.id);
    }
}

void VulkanDriver::CommandEndRenderPass(DriverCommandBufferId commandBufferId) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    RUNIC_ASSERT_MSG(commandBuffer->activeFramebuffer != nullptr, "A framebuffer must be active.");
    RUNIC_ASSERT_MSG(commandBuffer->activeRenderPass != nullptr, "A render pass must be active.");

    if (m_DeviceFunctions.EndRenderPass2KHR != nullptr && m_FdmCapabilities.offsetSupported &&
        commandBuffer->activeRenderPass->usesFragmentDensityMap) {
        std::vector<VkOffset2D> fragmentDensityOffsets;
        if (VulkanHooks::GetSingleton() != nullptr) {
            VulkanHooks::GetSingleton()->GetFragmentDensityOffsets(fragmentDensityOffsets,
                                                                   m_FdmCapabilities.offsetGranularity);
        }
        if (!fragmentDensityOffsets.empty()) {
            VkSubpassFragmentDensityMapOffsetEndInfoQCOM offsetInfo = {};
            offsetInfo.sType = VK_STRUCTURE_TYPE_SUBPASS_FRAGMENT_DENSITY_MAP_OFFSET_END_INFO_QCOM;
            offsetInfo.pFragmentDensityOffsets = fragmentDensityOffsets.data();
            offsetInfo.fragmentDensityOffsetCount = static_cast<std::uint32_t>(fragmentDensityOffsets.size());

            VkSubpassEndInfo subpassEndInfo = {};
            subpassEndInfo.sType = VK_STRUCTURE_TYPE_SUBPASS_END_INFO;
            subpassEndInfo.pNext = &offsetInfo;

            m_DeviceFunctions.EndRenderPass2KHR(commandBuffer->vkCommandBuffer, &subpassEndInfo);
        } else {
            vkCmdEndRenderPass(commandBuffer->vkCommandBuffer);
        }
    } else {
        vkCmdEndRenderPass(commandBuffer->vkCommandBuffer);
    }

    commandBuffer->activeRenderPass = nullptr;
    commandBuffer->activeFramebuffer = nullptr;

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCmdEndRenderPass");
    }
}

void VulkanDriver::CommandNextRenderSubpass(DriverCommandBufferId commandBufferId,
                                            CommandBufferType commandBufferType) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdNextSubpass(commandBuffer->vkCommandBuffer, SubpassContents(commandBufferType));
}

void VulkanDriver::CommandRenderSetViewport(DriverCommandBufferId commandBufferId,
                                            std::span<const Math::Rect2i> viewports) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    std::vector<VkViewport> vkViewports(viewports.size());
    for (std::uint32_t i = 0; i < viewports.size(); i++) {
        vkViewports[i] = {};
        vkViewports[i].x = static_cast<float>(viewports[i].position.x);
        vkViewports[i].y = static_cast<float>(viewports[i].position.y);
        vkViewports[i].width = static_cast<float>(viewports[i].size.x);
        vkViewports[i].height = static_cast<float>(viewports[i].size.y);
        vkViewports[i].minDepth = kViewportMinDepth;
        vkViewports[i].maxDepth = kViewportMaxDepth;
    }
    vkCmdSetViewport(commandBuffer->vkCommandBuffer, kFirstViewport, static_cast<std::uint32_t>(viewports.size()),
                     PtrOrNull(vkViewports));
}

void VulkanDriver::CommandRenderSetScissor(DriverCommandBufferId commandBufferId,
                                           std::span<const Math::Rect2i> scissors) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdSetScissor(commandBuffer->vkCommandBuffer, kFirstScissor, static_cast<std::uint32_t>(scissors.size()),
                    reinterpret_cast<const VkRect2D *>(scissors.data()));
}

void VulkanDriver::CommandRenderClearAttachments(DriverCommandBufferId commandBufferId,
                                                 std::span<const AttachmentClear> attachmentClears,
                                                 std::span<const Math::Rect2i> rects) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);

    std::vector<VkClearAttachment> vkClears(attachmentClears.size());
    for (std::uint32_t i = 0; i < attachmentClears.size(); i++) {
        vkClears[i] = {};
        std::memcpy(&vkClears[i].clearValue, &attachmentClears[i].value, sizeof(VkClearValue));
        vkClears[i].colorAttachment = attachmentClears[i].colorAttachment;
        vkClears[i].aspectMask = static_cast<VkImageAspectFlags>(Raw(attachmentClears[i].aspect));
    }

    std::vector<VkClearRect> vkRects(rects.size());
    for (std::uint32_t i = 0; i < rects.size(); i++) {
        vkRects[i] = {};
        vkRects[i].rect.offset.x = rects[i].position.x;
        vkRects[i].rect.offset.y = rects[i].position.y;
        vkRects[i].rect.extent.width = static_cast<std::uint32_t>(rects[i].size.x);
        vkRects[i].rect.extent.height = static_cast<std::uint32_t>(rects[i].size.y);
        vkRects[i].baseArrayLayer = kClearBaseLayer;
        vkRects[i].layerCount = kOneLayer;
    }

    vkCmdClearAttachments(commandBuffer->vkCommandBuffer, static_cast<std::uint32_t>(attachmentClears.size()),
                          PtrOrNull(vkClears), static_cast<std::uint32_t>(rects.size()), PtrOrNull(vkRects));
}

void VulkanDriver::CommandBindRenderPipeline(DriverCommandBufferId commandBufferId, DriverPipelineId pipeline) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdBindPipeline(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      HandleOf<VkPipeline>(pipeline.id));
}

void VulkanDriver::CommandBindRenderUniformSets(DriverCommandBufferId commandBufferId,
                                                std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                                std::uint32_t firstSetIndex, std::uint32_t setCount,
                                                std::uint32_t dynamicOffsetsMask) {
    if (setCount == 0) {
        return;
    }

    thread_local std::vector<VkDescriptorSet> tSets;
    tSets.clear();
    tSets.resize(setCount);

    std::array<std::uint32_t, kMaxDynamicBuffers> dynamicOffsets = {};
    std::uint32_t shift = 0u;
    std::uint32_t currDynamicOffset = 0u;

    for (std::uint32_t i = 0; i < setCount; i++) {
        const UniformSetInfo *usi = As<const UniformSetInfo>(uniformSets[i].id);

        tSets[i] = usi->vkDescriptorSet;

        // At this point this assert should already have been validated.
        RUNIC_ASSERT(currDynamicOffset + usi->dynamicBuffers.size() <= kMaxDynamicBuffers);

        const auto dynamicOffsetCount = static_cast<std::uint32_t>(usi->dynamicBuffers.size());
        for (std::uint32_t j = 0u; j < dynamicOffsetCount; ++j) {
            const std::uint32_t frameIdx = (dynamicOffsetsMask >> shift) & kDynamicOffsetMask;
            shift += kDynamicOffsetShift;
            dynamicOffsets[currDynamicOffset++] = static_cast<std::uint32_t>(frameIdx * usi->dynamicBuffers[j]->size);
        }
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    vkCmdBindDescriptorSets(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            shaderInfo->vkPipelineLayout, firstSetIndex, setCount, tSets.data(), currDynamicOffset,
                            dynamicOffsets.data());
}

void VulkanDriver::CommandRenderDraw(DriverCommandBufferId commandBufferId, std::uint32_t vertexCount,
                                     std::uint32_t instanceCount, std::uint32_t baseVertex,
                                     std::uint32_t firstInstance) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdDraw(commandBuffer->vkCommandBuffer, vertexCount, instanceCount, baseVertex, firstInstance);
}

void VulkanDriver::CommandRenderDrawIndexed(DriverCommandBufferId commandBufferId, std::uint32_t indexCount,
                                            std::uint32_t instanceCount, std::uint32_t firstIndex,
                                            std::int32_t vertexOffset, std::uint32_t firstInstance) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdDrawIndexed(commandBuffer->vkCommandBuffer, indexCount, instanceCount, firstIndex, vertexOffset,
                     firstInstance);
}

void VulkanDriver::CommandRenderDrawIndexedIndirect(DriverCommandBufferId commandBufferId,
                                                    DriverBufferId indirectBuffer, std::uint64_t offset,
                                                    std::uint32_t drawCount, std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(indirectBuffer.id);
    vkCmdDrawIndexedIndirect(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset, drawCount, stride);
}

void VulkanDriver::CommandRenderDrawIndexedIndirectCount(DriverCommandBufferId commandBufferId,
                                                         DriverBufferId indirectBuffer, std::uint64_t offset,
                                                         DriverBufferId countBuffer, std::uint64_t countBufferOffset,
                                                         std::uint32_t maxDrawCount, std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *indirectBufInfo = As<const BufferInfo>(indirectBuffer.id);
    const BufferInfo *countBufInfo = As<const BufferInfo>(countBuffer.id);
    vkCmdDrawIndexedIndirectCount(commandBuffer->vkCommandBuffer, indirectBufInfo->vkBuffer, offset,
                                  countBufInfo->vkBuffer, countBufferOffset, maxDrawCount, stride);
}

void VulkanDriver::CommandRenderDrawIndirect(DriverCommandBufferId commandBufferId, DriverBufferId indirectBuffer,
                                             std::uint64_t offset, std::uint32_t drawCount, std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(indirectBuffer.id);
    vkCmdDrawIndirect(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset, drawCount, stride);
}

void VulkanDriver::CommandRenderDrawIndirectCount(DriverCommandBufferId commandBufferId, DriverBufferId indirectBuffer,
                                                  std::uint64_t offset, DriverBufferId countBuffer,
                                                  std::uint64_t countBufferOffset, std::uint32_t maxDrawCount,
                                                  std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *indirectBufInfo = As<const BufferInfo>(indirectBuffer.id);
    const BufferInfo *countBufInfo = As<const BufferInfo>(countBuffer.id);
    vkCmdDrawIndirectCount(commandBuffer->vkCommandBuffer, indirectBufInfo->vkBuffer, offset, countBufInfo->vkBuffer,
                           countBufferOffset, maxDrawCount, stride);
}

void VulkanDriver::CommandRenderBindVertexBuffers(DriverCommandBufferId commandBufferId, std::uint32_t bindingCount,
                                                  const DriverBufferId *buffers, const std::uint64_t *offsets,
                                                  std::uint64_t dynamicOffsets) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    std::vector<VkBuffer> vkBuffers(bindingCount);
    std::vector<VkDeviceSize> vkOffsets(bindingCount);
    for (std::uint32_t i = 0; i < bindingCount; i++) {
        const BufferInfo *bufInfo = As<const BufferInfo>(buffers[i].id);
        std::uint64_t offset = offsets[i];
        if (bufInfo->IsDynamic()) {
            const std::uint64_t frameIdx = dynamicOffsets & kVertexFrameMask;
            dynamicOffsets >>= kVertexFrameShift;
            offset += frameIdx * bufInfo->size;
        }
        vkBuffers[i] = bufInfo->vkBuffer;
        vkOffsets[i] = offset;
    }
    vkCmdBindVertexBuffers(commandBuffer->vkCommandBuffer, kFirstBinding, bindingCount, PtrOrNull(vkBuffers),
                           PtrOrNull(vkOffsets));
}

void VulkanDriver::CommandRenderBindIndexBuffer(DriverCommandBufferId commandBufferId, DriverBufferId buffer,
                                                IndexFormat format, std::uint64_t offset) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    vkCmdBindIndexBuffer(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset,
                         format == IndexFormat::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
}

void VulkanDriver::CommandRenderSetBlendConstants(DriverCommandBufferId commandBufferId, const ClearColor &constants) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const float blendConstants[] = {constants.r, constants.g, constants.b, constants.a};
    vkCmdSetBlendConstants(commandBuffer->vkCommandBuffer, blendConstants);
}

void VulkanDriver::CommandRenderSetLineWidth(DriverCommandBufferId commandBufferId, float width) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdSetLineWidth(commandBuffer->vkCommandBuffer, width);
}
// ----- PIPELINE -----

namespace {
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

// CullMode == VkCullModeFlagBits.
static_assert(Raw(CullMode::None) == VK_CULL_MODE_NONE);
static_assert(Raw(CullMode::Front) == VK_CULL_MODE_FRONT_BIT);
static_assert(Raw(CullMode::Back) == VK_CULL_MODE_BACK_BIT);

// StencilOp == VkStencilOp.
static_assert(Raw(StencilOp::Keep) == VK_STENCIL_OP_KEEP);
static_assert(Raw(StencilOp::Zero) == VK_STENCIL_OP_ZERO);
static_assert(Raw(StencilOp::Replace) == VK_STENCIL_OP_REPLACE);
static_assert(Raw(StencilOp::IncrementAndClamp) == VK_STENCIL_OP_INCREMENT_AND_CLAMP);
static_assert(Raw(StencilOp::DecrementAndClamp) == VK_STENCIL_OP_DECREMENT_AND_CLAMP);
static_assert(Raw(StencilOp::Invert) == VK_STENCIL_OP_INVERT);
static_assert(Raw(StencilOp::IncrementAndWrap) == VK_STENCIL_OP_INCREMENT_AND_WRAP);
static_assert(Raw(StencilOp::DecrementAndWrap) == VK_STENCIL_OP_DECREMENT_AND_WRAP);

// LogicOp == VkLogicOp.
static_assert(Raw(LogicOp::Clear) == VK_LOGIC_OP_CLEAR);
static_assert(Raw(LogicOp::And) == VK_LOGIC_OP_AND);
static_assert(Raw(LogicOp::AndReverse) == VK_LOGIC_OP_AND_REVERSE);
static_assert(Raw(LogicOp::Copy) == VK_LOGIC_OP_COPY);
static_assert(Raw(LogicOp::AndInverted) == VK_LOGIC_OP_AND_INVERTED);
static_assert(Raw(LogicOp::NoOp) == VK_LOGIC_OP_NO_OP);
static_assert(Raw(LogicOp::Xor) == VK_LOGIC_OP_XOR);
static_assert(Raw(LogicOp::Or) == VK_LOGIC_OP_OR);
static_assert(Raw(LogicOp::Nor) == VK_LOGIC_OP_NOR);
static_assert(Raw(LogicOp::Equivalent) == VK_LOGIC_OP_EQUIVALENT);
static_assert(Raw(LogicOp::Invert) == VK_LOGIC_OP_INVERT);
static_assert(Raw(LogicOp::OrReverse) == VK_LOGIC_OP_OR_REVERSE);
static_assert(Raw(LogicOp::CopyInverted) == VK_LOGIC_OP_COPY_INVERTED);
static_assert(Raw(LogicOp::OrInverted) == VK_LOGIC_OP_OR_INVERTED);
static_assert(Raw(LogicOp::Nand) == VK_LOGIC_OP_NAND);
static_assert(Raw(LogicOp::Set) == VK_LOGIC_OP_SET);

// BlendFactor == VkBlendFactor.
static_assert(Raw(BlendFactor::Zero) == VK_BLEND_FACTOR_ZERO);
static_assert(Raw(BlendFactor::One) == VK_BLEND_FACTOR_ONE);
static_assert(Raw(BlendFactor::SrcColor) == VK_BLEND_FACTOR_SRC_COLOR);
static_assert(Raw(BlendFactor::OneMinusSrcColor) == VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR);
static_assert(Raw(BlendFactor::DstColor) == VK_BLEND_FACTOR_DST_COLOR);
static_assert(Raw(BlendFactor::OneMinusDstColor) == VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR);
static_assert(Raw(BlendFactor::SrcAlpha) == VK_BLEND_FACTOR_SRC_ALPHA);
static_assert(Raw(BlendFactor::OneMinusSrcAlpha) == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
static_assert(Raw(BlendFactor::DstAlpha) == VK_BLEND_FACTOR_DST_ALPHA);
static_assert(Raw(BlendFactor::OneMinusDstAlpha) == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA);
static_assert(Raw(BlendFactor::ConstantColor) == VK_BLEND_FACTOR_CONSTANT_COLOR);
static_assert(Raw(BlendFactor::OneMinusConstantColor) == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR);
static_assert(Raw(BlendFactor::ConstantAlpha) == VK_BLEND_FACTOR_CONSTANT_ALPHA);
static_assert(Raw(BlendFactor::OneMinusConstantAlpha) == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA);
static_assert(Raw(BlendFactor::SrcAlphaSaturate) == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE);
static_assert(Raw(BlendFactor::Src1Color) == VK_BLEND_FACTOR_SRC1_COLOR);
static_assert(Raw(BlendFactor::OneMinusSrc1Color) == VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR);
static_assert(Raw(BlendFactor::Src1Alpha) == VK_BLEND_FACTOR_SRC1_ALPHA);
static_assert(Raw(BlendFactor::OneMinusSrc1Alpha) == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA);

// BlendOp == VkBlendOp.
static_assert(Raw(BlendOp::Add) == VK_BLEND_OP_ADD);
static_assert(Raw(BlendOp::Subtract) == VK_BLEND_OP_SUBTRACT);
static_assert(Raw(BlendOp::ReverseSubtract) == VK_BLEND_OP_REVERSE_SUBTRACT);
static_assert(Raw(BlendOp::Min) == VK_BLEND_OP_MIN);
static_assert(Raw(BlendOp::Max) == VK_BLEND_OP_MAX);

static_assert(sizeof(std::uint32_t) == sizeof(VkSampleMask));

constexpr std::uint32_t kOneViewport = 1; // If VR extensions are supported at some point, this will have to be
                                          // customizable in the framebuffer format.
constexpr std::uint32_t kOneScissor = 1;
constexpr std::uint32_t kMinPatchControlPoints = 1;
constexpr std::uint32_t kMaxDynStateCount = 9;
constexpr VkExtent2D kFsrFragmentSize = {4, 4};
constexpr std::size_t kFsrPipelineCombiner = 0;
constexpr std::size_t kFsrAttachmentCombiner = 1;
constexpr std::uint32_t kOnePipeline = 1;
constexpr std::size_t kOneSpecValue = 1;
constexpr std::uint64_t kNoStatisticsTime = 0; // a start time when statistics are off
constexpr std::uint64_t kNoStatisticsSize = 0; // re-spirv made no module for the stage
constexpr std::size_t kBlendConstantR = 0;
constexpr std::size_t kBlendConstantG = 1;
constexpr std::size_t kBlendConstantB = 2;
constexpr std::size_t kBlendConstantA = 3;

} // namespace

DriverPipelineId VulkanDriver::RenderPipelineCreate(
    DriverShaderId shader, DriverVertexFormatId vertexFormat, PrimitiveTopology renderPrimitive,
    PipelineRasterizationState rasterizationState, PipelineMultisampleState multisampleState,
    PipelineDepthStencilState depthStencilState, PipelineColorBlendState blendState,
    std::span<const std::int32_t> colorAttachments, PipelineDynamicState dynamicState, DriverRenderPassId renderPassId,
    std::uint32_t renderSubpass, std::span<const PipelineSpecializationConstant> specializationConstants) {
    // Vertex.
    const VkPipelineVertexInputStateCreateInfo *vertexInputStateCreateInfo = nullptr;
    VkPipelineVertexInputStateCreateInfo nullVertexInputState = {};
    if (vertexFormat.id) {
        const VertexFormatInfo *vfInfo = As<const VertexFormatInfo>(vertexFormat.id);
        vertexInputStateCreateInfo = &vfInfo->vkCreateInfo;
    } else {
        nullVertexInputState.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInputStateCreateInfo = &nullVertexInputState;
    }

    // Input assembly.
    VkPipelineInputAssemblyStateCreateInfo inputAssemblyCreateInfo = {};
    inputAssemblyCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssemblyCreateInfo.topology = kRdToVkPrimitive[Raw(renderPrimitive)];
    inputAssemblyCreateInfo.primitiveRestartEnable =
        (renderPrimitive == PrimitiveTopology::TriangleStripWithRestartIndex);

    // Tessellation.
    VkPipelineTessellationStateCreateInfo tessellationCreateInfo = {};
    tessellationCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
    if (m_PhysicalDeviceProperties.limits.maxTessellationPatchSize > 0 &&
        (rasterizationState.patchControlPoints < kMinPatchControlPoints ||
         rasterizationState.patchControlPoints > m_PhysicalDeviceProperties.limits.maxTessellationPatchSize)) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: Invalid Vulkan tessellation patch control point count: {}. It must be between 1 and {}.",
            rasterizationState.patchControlPoints, m_PhysicalDeviceProperties.limits.maxTessellationPatchSize);
        return DriverPipelineId();
    }
    tessellationCreateInfo.patchControlPoints = rasterizationState.patchControlPoints;

    // Viewport.
    VkPipelineViewportStateCreateInfo viewportStateCreateInfo = {};
    viewportStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportStateCreateInfo.viewportCount = kOneViewport;
    viewportStateCreateInfo.scissorCount = kOneScissor;

    // Rasterization.
    VkPipelineRasterizationStateCreateInfo rasterizationStateCreateInfo = {};
    rasterizationStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizationStateCreateInfo.depthClampEnable = rasterizationState.enableDepthClamp;
    rasterizationStateCreateInfo.rasterizerDiscardEnable = rasterizationState.discardPrimitives;
    rasterizationStateCreateInfo.polygonMode =
        rasterizationState.wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rasterizationStateCreateInfo.cullMode = static_cast<VkCullModeFlags>(rasterizationState.cullMode);
    rasterizationStateCreateInfo.frontFace =
        (rasterizationState.frontFace == FrontFace::Clockwise ? VK_FRONT_FACE_CLOCKWISE
                                                              : VK_FRONT_FACE_COUNTER_CLOCKWISE);
    rasterizationStateCreateInfo.depthBiasEnable = rasterizationState.depthBiasEnabled;
    rasterizationStateCreateInfo.depthBiasConstantFactor = rasterizationState.depthBiasConstantFactor;
    rasterizationStateCreateInfo.depthBiasClamp = rasterizationState.depthBiasClamp;
    rasterizationStateCreateInfo.depthBiasSlopeFactor = rasterizationState.depthBiasSlopeFactor;
    rasterizationStateCreateInfo.lineWidth = rasterizationState.lineWidth;

    // Multisample.
    VkPipelineMultisampleStateCreateInfo multisampleStateCreateInfo = {};
    multisampleStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampleStateCreateInfo.rasterizationSamples = EnsureSupportedSampleCount(multisampleState.sampleCount);
    multisampleStateCreateInfo.sampleShadingEnable = multisampleState.enableSampleShading;
    multisampleStateCreateInfo.minSampleShading = multisampleState.minSampleShading;
    if (!multisampleState.sampleMask.empty()) {
        multisampleStateCreateInfo.pSampleMask = multisampleState.sampleMask.data();
    } else {
        multisampleStateCreateInfo.pSampleMask = nullptr;
    }
    multisampleStateCreateInfo.alphaToCoverageEnable = multisampleState.enableAlphaToCoverage;
    multisampleStateCreateInfo.alphaToOneEnable = multisampleState.enableAlphaToOne;

    // Depth stencil.

    VkPipelineDepthStencilStateCreateInfo depthStencilStateCreateInfo = {};
    depthStencilStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencilStateCreateInfo.depthTestEnable = depthStencilState.enableDepthTest;
    depthStencilStateCreateInfo.depthWriteEnable = depthStencilState.enableDepthWrite;
    depthStencilStateCreateInfo.depthCompareOp = static_cast<VkCompareOp>(depthStencilState.depthCompareOperator);
    depthStencilStateCreateInfo.depthBoundsTestEnable = depthStencilState.enableDepthRange;
    depthStencilStateCreateInfo.stencilTestEnable = depthStencilState.enableStencil;

    depthStencilStateCreateInfo.front.failOp = static_cast<VkStencilOp>(depthStencilState.frontOp.fail);
    depthStencilStateCreateInfo.front.passOp = static_cast<VkStencilOp>(depthStencilState.frontOp.pass);
    depthStencilStateCreateInfo.front.depthFailOp = static_cast<VkStencilOp>(depthStencilState.frontOp.depthFail);
    depthStencilStateCreateInfo.front.compareOp = static_cast<VkCompareOp>(depthStencilState.frontOp.compare);
    depthStencilStateCreateInfo.front.compareMask = depthStencilState.frontOp.compareMask;
    depthStencilStateCreateInfo.front.writeMask = depthStencilState.frontOp.writeMask;
    depthStencilStateCreateInfo.front.reference = depthStencilState.frontOp.reference;

    depthStencilStateCreateInfo.back.failOp = static_cast<VkStencilOp>(depthStencilState.backOp.fail);
    depthStencilStateCreateInfo.back.passOp = static_cast<VkStencilOp>(depthStencilState.backOp.pass);
    depthStencilStateCreateInfo.back.depthFailOp = static_cast<VkStencilOp>(depthStencilState.backOp.depthFail);
    depthStencilStateCreateInfo.back.compareOp = static_cast<VkCompareOp>(depthStencilState.backOp.compare);
    depthStencilStateCreateInfo.back.compareMask = depthStencilState.backOp.compareMask;
    depthStencilStateCreateInfo.back.writeMask = depthStencilState.backOp.writeMask;
    depthStencilStateCreateInfo.back.reference = depthStencilState.backOp.reference;

    depthStencilStateCreateInfo.minDepthBounds = depthStencilState.depthRangeMin;
    depthStencilStateCreateInfo.maxDepthBounds = depthStencilState.depthRangeMax;

    // Blend state.

    VkPipelineColorBlendStateCreateInfo colorBlendStateCreateInfo = {};
    colorBlendStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlendStateCreateInfo.logicOpEnable = blendState.enableLogicOp;
    colorBlendStateCreateInfo.logicOp = static_cast<VkLogicOp>(blendState.logicOp);

    std::vector<VkPipelineColorBlendAttachmentState> vkAttachmentStates(colorAttachments.size());
    {
        for (std::uint32_t i = 0; i < colorAttachments.size(); i++) {
            vkAttachmentStates[i] = {};
            if (colorAttachments[i] != kAttachmentUnused) {
                const PipelineColorBlendState::Attachment &attachment = blendState.attachments[i];
                vkAttachmentStates[i].blendEnable = attachment.enableBlend;

                vkAttachmentStates[i].srcColorBlendFactor = static_cast<VkBlendFactor>(attachment.srcColorBlendFactor);
                vkAttachmentStates[i].dstColorBlendFactor = static_cast<VkBlendFactor>(attachment.dstColorBlendFactor);
                vkAttachmentStates[i].colorBlendOp = static_cast<VkBlendOp>(attachment.colorBlendOp);

                vkAttachmentStates[i].srcAlphaBlendFactor = static_cast<VkBlendFactor>(attachment.srcAlphaBlendFactor);
                vkAttachmentStates[i].dstAlphaBlendFactor = static_cast<VkBlendFactor>(attachment.dstAlphaBlendFactor);
                vkAttachmentStates[i].alphaBlendOp = static_cast<VkBlendOp>(attachment.alphaBlendOp);

                if (attachment.writeR) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_R_BIT;
                }
                if (attachment.writeG) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_G_BIT;
                }
                if (attachment.writeB) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_B_BIT;
                }
                if (attachment.writeA) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
                }
            }
        }
    }
    colorBlendStateCreateInfo.attachmentCount = static_cast<std::uint32_t>(colorAttachments.size());
    colorBlendStateCreateInfo.pAttachments = PtrOrNull(vkAttachmentStates);

    colorBlendStateCreateInfo.blendConstants[kBlendConstantR] = blendState.blendConstant.r;
    colorBlendStateCreateInfo.blendConstants[kBlendConstantG] = blendState.blendConstant.g;
    colorBlendStateCreateInfo.blendConstants[kBlendConstantB] = blendState.blendConstant.b;
    colorBlendStateCreateInfo.blendConstants[kBlendConstantA] = blendState.blendConstant.a;

    // Dynamic state.

    VkPipelineDynamicStateCreateInfo dynamicStateCreateInfo = {};
    dynamicStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;

    std::array<VkDynamicState, kMaxDynStateCount> vkDynamicStates = {};
    std::uint32_t vkDynamicStatesCount = 0;

    vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_VIEWPORT; // Viewport and scissor are always dynamic.
    vkDynamicStatesCount++;
    vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_SCISSOR;
    vkDynamicStatesCount++;
    if (HasAll(dynamicState, PipelineDynamicState::LineWidth)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_LINE_WIDTH;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::DepthBias)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_DEPTH_BIAS;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::BlendConstants)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_BLEND_CONSTANTS;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::DepthBounds)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_DEPTH_BOUNDS;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::StencilCompareMask)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::StencilWriteMask)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_STENCIL_WRITE_MASK;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::StencilReference)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_STENCIL_REFERENCE;
        vkDynamicStatesCount++;
    }
    RUNIC_ASSERT(vkDynamicStatesCount <= kMaxDynStateCount);

    dynamicStateCreateInfo.dynamicStateCount = vkDynamicStatesCount;
    dynamicStateCreateInfo.pDynamicStates = vkDynamicStates.data();

    void *graphicsPipelineNextptr = nullptr;

    VkPipelineFragmentShadingRateStateCreateInfoKHR fsrCreateInfo = {};
    if (m_FsrCapabilities.attachmentSupported) {
        // Fragment shading rate.
        // If FSR is used, this defines how the different FSR types are combined.
        // combinerOps[0] decides how we use the output of pipeline and primitive (drawcall) FSR.
        // combinerOps[1] decides how we use the output of combinerOps[0] and our attachment FSR.

        fsrCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
        fsrCreateInfo.fragmentSize = kFsrFragmentSize;
        // We don't use pipeline/primitive FSR so this really doesn't matter.
        fsrCreateInfo.combinerOps[kFsrPipelineCombiner] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
        // Always use the outcome of attachment FSR if enabled.
        fsrCreateInfo.combinerOps[kFsrAttachmentCombiner] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR;

        graphicsPipelineNextptr = &fsrCreateInfo;
    }

    // Finally, pipeline create info.

    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);

    VkGraphicsPipelineCreateInfo pipelineCreateInfo = {};

    pipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineCreateInfo.pNext = graphicsPipelineNextptr;
    pipelineCreateInfo.stageCount = static_cast<std::uint32_t>(shaderInfo->vkStagesCreateInfo.size());

    if (pipelineCreateInfo.stageCount == 0) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: Can't create Vulkan pipeline without shader module. Make sure shader modules "
                        "are destroyed only after all associated pipelines are created.");
        return DriverPipelineId();
    }
    std::vector<VkPipelineShaderStageCreateInfo> vkPipelineStages(shaderInfo->vkStagesCreateInfo.size());

    thread_local std::vector<std::uint8_t> tRespvOptimizedData;
    thread_local std::vector<respv::SpecConstant> tRespvSpecConstants;
    thread_local std::vector<VkShaderModule> tRespvShaderModules;
    thread_local std::vector<VkSpecializationMapEntry> tSpecializationEntries;

    thread_local std::vector<std::uint64_t> tRespvRunTime;
    thread_local std::vector<std::uint64_t> tRespvSize;
    if (kRecordPipelineStatistics) {
        const std::size_t stageCount = shaderInfo->vkStagesCreateInfo.size();
        tRespvRunTime.clear();
        tRespvSize.clear();
        tRespvRunTime.resize(stageCount);
        tRespvSize.resize(stageCount);
    }

    tRespvShaderModules.clear();
    tSpecializationEntries.clear();

    // Godot's ALLOCA_SINGLE(VkSpecializationInfo), one per stage.
    std::vector<VkSpecializationInfo> specializationInfos(shaderInfo->vkStagesCreateInfo.size());

    for (std::uint32_t i = 0; i < shaderInfo->vkStagesCreateInfo.size(); i++) {
        vkPipelineStages[i] = shaderInfo->vkStagesCreateInfo[i];

        if (!specializationConstants.empty()) {
            bool usePipelineSpecConstants = true;
            if ((i < shaderInfo->respvStageShaders.size()) && !shaderInfo->respvStageShaders[i].empty()) {
                std::uint64_t respvStartTime = kNoStatisticsTime;
                if (kRecordPipelineStatistics) {
                    respvStartTime = TicksUsec();
                }
                // Attempt to optimize the shader using re-spirv before relying on the driver.
                tRespvSpecConstants.resize(specializationConstants.size());
                for (std::uint32_t j = 0; j < specializationConstants.size(); j++) {
                    tRespvSpecConstants[j].specId = specializationConstants[j].constantId;
                    tRespvSpecConstants[j].values.resize(kOneSpecValue);
                    tRespvSpecConstants[j].values[0] = specializationConstants[j].intValue;
                }

                respv::Options respvOptions;
                if (kRespvDontRemoveDeadCode) {
                    respvOptions.removeDeadCode = false;
                }
                if (respv::Optimizer::run(shaderInfo->respvStageShaders[i], tRespvSpecConstants.data(),
                                          tRespvSpecConstants.size(), tRespvOptimizedData, respvOptions)) {
                    if (kRespvVerbose) {
                        std::string specConstants;
                        for (std::uint32_t j = 0; j < specializationConstants.size(); j++) {
                            specConstants += std::format("{}: {}", specializationConstants[j].constantId,
                                                         specializationConstants[j].intValue);
                            if (j < specializationConstants.size() - 1) {
                                specConstants += ", ";
                            }
                        }

                        RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv transformed the shader from {} bytes to {} bytes "
                                       "with constants {} ({}).",
                                       shaderInfo->respvStageShaders[i].inlinedSpirvWords.size() *
                                           sizeof(std::uint32_t),
                                       tRespvOptimizedData.size(), specConstants, shader.id);
                    }

                    // Create the shader module with the optimized output.
                    VkShaderModule shaderModule = VK_NULL_HANDLE;
                    VkShaderModuleCreateInfo shaderModuleCreateInfo = {};
                    shaderModuleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
                    shaderModuleCreateInfo.pCode = reinterpret_cast<const std::uint32_t *>(tRespvOptimizedData.data());
                    shaderModuleCreateInfo.codeSize = tRespvOptimizedData.size();

                    VkResult err = VK_SUCCESS;
                    {
                        PowervrRogueShaderCrashWorkaroundLock lock(m_PowervrRogueShaderCrashWorkaroundMutex.get());
                        err = vkCreateShaderModule(m_VkDevice, &shaderModuleCreateInfo,
                                                   VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE),
                                                   &shaderModule);
                    }

                    if (err == VK_SUCCESS) {
                        // Replace the module used in the creation info.
                        vkPipelineStages[i].module = shaderModule;
                        tRespvShaderModules.push_back(shaderModule);
                        usePipelineSpecConstants = false;
                    }

                    if (kRecordPipelineStatistics) {
                        tRespvRunTime[i] = TicksUsec() - respvStartTime;
                        tRespvSize[i] = tRespvOptimizedData.size();
                    }
                } else if (kRespvVerbose) {
                    RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv failed to optimize the shader.");
                }
            }

            if (usePipelineSpecConstants) {
                // Use specialization constants through the driver.
                if (tSpecializationEntries.empty()) {
                    tSpecializationEntries.resize(specializationConstants.size());
                    for (std::uint32_t j = 0; j < specializationConstants.size(); j++) {
                        tSpecializationEntries[j] = {};
                        tSpecializationEntries[j].constantID = specializationConstants[j].constantId;
                        tSpecializationEntries[j].offset = static_cast<std::uint32_t>(
                            reinterpret_cast<const char *>(&specializationConstants[j].intValue) -
                            reinterpret_cast<const char *>(specializationConstants.data()));
                        tSpecializationEntries[j].size = sizeof(std::uint32_t);
                    }
                }

                VkSpecializationInfo *specializationInfo = &specializationInfos[i];
                *specializationInfo = {};
                specializationInfo->dataSize = specializationConstants.size() * sizeof(PipelineSpecializationConstant);
                specializationInfo->pData = specializationConstants.data();
                specializationInfo->mapEntryCount = static_cast<std::uint32_t>(tSpecializationEntries.size());
                specializationInfo->pMapEntries = tSpecializationEntries.data();

                vkPipelineStages[i].pSpecializationInfo = specializationInfo;
            }
        }
    }

    const RenderPassInfo *renderPass = As<const RenderPassInfo>(renderPassId.id);
    pipelineCreateInfo.pStages = vkPipelineStages.data();
    pipelineCreateInfo.pVertexInputState = vertexInputStateCreateInfo;
    pipelineCreateInfo.pInputAssemblyState = &inputAssemblyCreateInfo;
    pipelineCreateInfo.pTessellationState = &tessellationCreateInfo;
    pipelineCreateInfo.pViewportState = &viewportStateCreateInfo;
    pipelineCreateInfo.pRasterizationState = &rasterizationStateCreateInfo;
    pipelineCreateInfo.pMultisampleState = &multisampleStateCreateInfo;
    pipelineCreateInfo.pDepthStencilState = &depthStencilStateCreateInfo;
    pipelineCreateInfo.pColorBlendState = &colorBlendStateCreateInfo;
    pipelineCreateInfo.pDynamicState = &dynamicStateCreateInfo;
    pipelineCreateInfo.layout = shaderInfo->vkPipelineLayout;
    pipelineCreateInfo.renderPass = renderPass->vkRenderPass;
    pipelineCreateInfo.subpass = renderSubpass;

    std::uint64_t pipelineStartTime = kNoStatisticsTime;
    if (kRecordPipelineStatistics) {
        pipelineStartTime = TicksUsec();
    }

    VkPipeline vkPipeline = VK_NULL_HANDLE;

    VkResult err = VK_SUCCESS;
    {
        PowervrRogueShaderCrashWorkaroundLock lock(m_PowervrRogueShaderCrashWorkaroundMutex.get());
        err = vkCreateGraphicsPipelines(m_VkDevice, m_PipelinesCache.vkCache, kOnePipeline, &pipelineCreateInfo,
                                        VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE), &vkPipeline);
    }

    // Don't print error for VK_ERROR_UNKNOWN on Adreno 660.
    if (err == VK_ERROR_UNKNOWN && m_DriverWorkarounds.dontPrintOnRenderPipelineCreationFailure) [[unlikely]] {
        return DriverPipelineId();
    }

    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan graphics pipelines (VkResult error {})", Raw(err));
        return DriverPipelineId();
    }

    if (kRecordPipelineStatistics) {
        std::lock_guard lock(m_PipelineStatistics.fileAccessMutex);
        std::uint64_t pipelineCreationTime = TicksUsec() - pipelineStartTime;
        for (std::uint32_t i = 0; i < shaderInfo->vkStagesCreateInfo.size(); i++) {
            const std::vector<std::uint8_t> &stageBytes = shaderInfo->spirvStageBytes[i];
            std::vector<std::string> csvArray = {
                shaderInfo->name,
                std::to_string(HashMurmur3Buffer(stageBytes.data(), static_cast<int>(stageBytes.size()))),
                std::to_string(i),
                std::to_string(static_cast<int>(tRespvSize[i] > kNoStatisticsSize)),
                std::to_string(shaderInfo->originalStageSize[i]),
                std::to_string(tRespvSize[i] > kNoStatisticsSize ? tRespvSize[i] : stageBytes.size()),
                std::to_string(tRespvRunTime[i] + pipelineCreationTime)};

            StoreCsvLine(m_PipelineStatistics.fileAccess, csvArray);
        }

        m_PipelineStatistics.fileAccess.flush();
    }

    // Destroy any modules created temporarily by re-spirv. As in Godot, the two returns above skip this: a Godot bug
    // ported as it is (RunicDocs › Active development problems).
    for (VkShaderModule vkModule : tRespvShaderModules) {
        vkDestroyShaderModule(m_VkDevice, vkModule,
                              VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE));
    }

    return DriverPipelineId{HandleId(vkPipeline)};
}

/********************/
/**** RAYTRACING ****/
/********************/

// AccelerationStructureFlags == VkBuildAccelerationStructureFlagBitsKHR.
static_assert(Raw(AccelerationStructureFlags::AllowUpdate) == VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR);
static_assert(Raw(AccelerationStructureFlags::AllowCompaction) ==
              VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR);
static_assert(Raw(AccelerationStructureFlags::PreferFastTrace) ==
              VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
static_assert(Raw(AccelerationStructureFlags::PreferFastBuild) ==
              VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR);
static_assert(Raw(AccelerationStructureFlags::LowMemory) == VK_BUILD_ACCELERATION_STRUCTURE_LOW_MEMORY_BIT_KHR);

// AccelerationStructureGeometryFlags == VkGeometryFlagsKHR.
static_assert(Raw(AccelerationStructureGeometryFlags::Opaque) == VK_GEOMETRY_OPAQUE_BIT_KHR);
static_assert(Raw(AccelerationStructureGeometryFlags::NoDuplicateAnyHitInvocation) ==
              VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR);

namespace {
constexpr std::uint32_t kVerticesPerTriangle = 3;
constexpr std::uint32_t kEmptyMaxVertex = 0; // a geometry with no vertices
constexpr std::uint32_t kOneBuildInfo = 1;
constexpr std::uint32_t kOneInstanceGeometry = 1;
constexpr std::uint32_t kOneShaderGroupHandle = 1;
constexpr std::uint32_t kOneDescriptorSet = 1;
constexpr std::uint32_t kNoDynamicOffsets = 0;
constexpr std::uint32_t kOneRaytracingPipeline = 1;
} // namespace

DriverAccelerationStructureId VulkanDriver::BlasCreate(std::span<const AccelerationStructureGeometry> geometries,
                                                       AccelerationStructureFlags flags) {
    if (!kVulkanRaytracingEnabled) {
        return DriverAccelerationStructureId();
    }

    AccelerationStructureInfo *accelInfo = VersatileResource::Allocate<AccelerationStructureInfo>(m_ResourcesAllocator);

    accelInfo->geometries.resize(geometries.size());
    accelInfo->rangeInfos.resize(geometries.size());

    thread_local std::vector<std::uint32_t> tMaxPrimitiveCounts;
    tMaxPrimitiveCounts.resize(geometries.size());

    for (std::uint32_t i = 0; i < geometries.size(); i++) {
        const AccelerationStructureGeometry &geometry = geometries[i];

        VkAccelerationStructureGeometryKHR &vkGeometry = accelInfo->geometries[i];
        vkGeometry = {};
        vkGeometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        vkGeometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        vkGeometry.flags = Raw(geometry.flags);

        vkGeometry.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        vkGeometry.geometry.triangles.vertexFormat = RdToVkFormat(geometry.vertexFormat);
        vkGeometry.geometry.triangles.vertexData.deviceAddress =
            BufferGetDeviceAddress(geometry.vertexBuffer) + geometry.vertexOffset;
        vkGeometry.geometry.triangles.vertexStride = geometry.vertexStride;
        // Number of vertices in vertexData minus one, aka max vertex index.
        vkGeometry.geometry.triangles.maxVertex = (geometry.vertexCount ? (geometry.vertexCount - 1) : kEmptyMaxVertex);

        // Info for building BLAS.
        std::uint32_t primitiveCount;
        if (geometry.indexBuffer != DriverBufferId()) {
            vkGeometry.geometry.triangles.indexType =
                (geometry.indexFormat == IndexFormat::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
            vkGeometry.geometry.triangles.indexData.deviceAddress =
                BufferGetDeviceAddress(geometry.indexBuffer) + geometry.indexOffset;
            primitiveCount = geometry.indexCount / kVerticesPerTriangle;
        } else {
            vkGeometry.geometry.triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
            primitiveCount = geometry.vertexCount / kVerticesPerTriangle;
        }

        VkAccelerationStructureBuildRangeInfoKHR &vkRangeInfo = accelInfo->rangeInfos[i];
        vkRangeInfo = {};
        vkRangeInfo.primitiveCount = primitiveCount;

        tMaxPrimitiveCounts[i] = primitiveCount;
    }

    accelInfo->buildInfo = {};
    accelInfo->buildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    accelInfo->buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    accelInfo->buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    accelInfo->buildInfo.pGeometries = accelInfo->geometries.data();
    accelInfo->buildInfo.geometryCount = static_cast<std::uint32_t>(geometries.size());
    accelInfo->buildInfo.flags = Raw(flags);

    VkAccelerationStructureBuildSizesInfoKHR sizeInfo = {};
    sizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;

    m_DeviceFunctions.GetAccelerationStructureBuildSizesKHR(m_VkDevice, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                            &accelInfo->buildInfo, tMaxPrimitiveCounts.data(),
                                                            &sizeInfo);
    AccelerationStructureCreateInternal(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sizeInfo, accelInfo);

    return DriverAccelerationStructureId{IdOf(accelInfo)};
}

namespace {
inline void StoreTransformTransposed3x4(const Math::Basis &basis, const Math::Vec3 &origin, VkTransformMatrixKHR &mtx) {
    mtx.matrix[0][0] = basis.rows[0][0];
    mtx.matrix[0][1] = basis.rows[0][1];
    mtx.matrix[0][2] = basis.rows[0][2];
    mtx.matrix[0][3] = origin.x;
    mtx.matrix[1][0] = basis.rows[1][0];
    mtx.matrix[1][1] = basis.rows[1][1];
    mtx.matrix[1][2] = basis.rows[1][2];
    mtx.matrix[1][3] = origin.y;
    mtx.matrix[2][0] = basis.rows[2][0];
    mtx.matrix[2][1] = basis.rows[2][1];
    mtx.matrix[2][2] = basis.rows[2][2];
    mtx.matrix[2][3] = origin.z;
}
} // namespace

DriverAccelerationStructureId VulkanDriver::TlasCreate(std::uint32_t maxInstanceCount,
                                                       AccelerationStructureFlags flags) {
    if (!kVulkanRaytracingEnabled) {
        return DriverAccelerationStructureId();
    }

    AccelerationStructureInfo *accelInfo = VersatileResource::Allocate<AccelerationStructureInfo>(m_ResourcesAllocator);

    accelInfo->geometries.resize(kOneInstanceGeometry);
    accelInfo->geometries[0].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    accelInfo->geometries[0].geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    accelInfo->geometries[0].geometry.instances.sType =
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;

    accelInfo->buildInfo = {};
    accelInfo->buildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    accelInfo->buildInfo.flags = Raw(flags);
    accelInfo->buildInfo.geometryCount = kOneInstanceGeometry;
    accelInfo->buildInfo.pGeometries = &accelInfo->geometries[0];
    accelInfo->buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    accelInfo->buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;

    VkAccelerationStructureBuildSizesInfoKHR sizeInfo = {};
    sizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    m_DeviceFunctions.GetAccelerationStructureBuildSizesKHR(m_VkDevice, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                            &accelInfo->buildInfo, &maxInstanceCount, &sizeInfo);

    accelInfo->rangeInfos.resize(kOneInstanceGeometry);

    AccelerationStructureCreateInternal(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, sizeInfo, accelInfo);
    return DriverAccelerationStructureId{IdOf(accelInfo)};
}

void VulkanDriver::AccelerationStructureInstanceWrite(std::uint8_t *driverInstance,
                                                      const AccelerationStructureInstance &instance) {
    if (!kVulkanRaytracingEnabled) {
        return;
    }

    VkAccelerationStructureInstanceKHR vkInstance = {};
    StoreTransformTransposed3x4(instance.basis, instance.origin, vkInstance.transform);
    vkInstance.instanceCustomIndex = instance.id;
    vkInstance.mask = instance.mask;
    vkInstance.instanceShaderBindingTableRecordOffset = instance.hitSbtOffset;
    vkInstance.flags = Raw(instance.flags);

    if (instance.blas.id) {
        const AccelerationStructureInfo *blasInfo = As<const AccelerationStructureInfo>(instance.blas.id);
        vkInstance.accelerationStructureReference = BufferGetDeviceAddress(blasInfo->buffer);
    } else {
        vkInstance.accelerationStructureReference = 0;
    }

    // Due to VkAccelerationStructureInstanceKHR containing bit fields, the compiler may generate
    // reads from a potentially write-combined memory pointer, which is prohibitively slow.
    // To solve this, we fill the instance data on the stack, and copy it all at once.
    std::memcpy(driverInstance, &vkInstance, sizeof(VkAccelerationStructureInstanceKHR));
}

namespace {
VkDeviceAddress AlignUpAddress(VkDeviceAddress address, VkDeviceAddress alignment) {
    return (address + (alignment - 1)) & ~(alignment - 1);
}
} // namespace

void VulkanDriver::AccelerationStructureCreateInternal(VkAccelerationStructureTypeKHR type,
                                                       VkAccelerationStructureBuildSizesInfoKHR sizeInfo,
                                                       AccelerationStructureInfo *accelInfo) {
    if (!kVulkanRaytracingEnabled) {
        return;
    }

    DriverBufferId buffer = BufferCreate(sizeInfo.accelerationStructureSize,
                                         DriverBufferUsage::AccelerationStructureStorage | DriverBufferUsage::Storage |
                                             DriverBufferUsage::DeviceAddress,
                                         MemoryAllocationType::Gpu, kNotDrawnYet);
    accelInfo->buffer = buffer;

    // Scratch address must be a multiple of minAccelerationStructureScratchOffsetAlignment.
    accelInfo->scratchAlignment = m_AccelerationStructureCapabilities.minAccelerationStructureScratchOffsetAlignment;
    accelInfo->scratchSize = static_cast<std::uint32_t>(sizeInfo.buildScratchSize + accelInfo->scratchAlignment);

    VkAccelerationStructureCreateInfoKHR accelCreateInfo = {};
    accelCreateInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    accelCreateInfo.type = type;
    accelCreateInfo.size = sizeInfo.accelerationStructureSize;
    accelCreateInfo.buffer = As<const BufferInfo>(buffer.id)->vkBuffer;
    VkResult err = m_DeviceFunctions.CreateAccelerationStructureKHR(m_VkDevice, &accelCreateInfo, nullptr,
                                                                    &accelInfo->vkAccelerationStructure);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan raytracing acceleration structure (VkResult error {}).",
                        Raw(err));
        return;
    }
    accelInfo->buildInfo.dstAccelerationStructure = accelInfo->vkAccelerationStructure;
}

void VulkanDriver::AccelerationStructureFree(DriverAccelerationStructureId accelerationStructure) {
    if (!kVulkanRaytracingEnabled) {
        return;
    }

    AccelerationStructureInfo *accelInfo = As<AccelerationStructureInfo>(accelerationStructure.id);
    if (accelInfo == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: Vulkan raytracing acceleration structure input parameter is not valid.");
        return;
    }
    if (accelInfo->buffer.id) {
        BufferFree(accelInfo->buffer);
    }
    if (accelInfo->vkAccelerationStructure) {
        m_DeviceFunctions.DestroyAccelerationStructureKHR(m_VkDevice, accelInfo->vkAccelerationStructure, nullptr);
    }
    VersatileResource::Free(m_ResourcesAllocator, accelInfo);
}

std::uint32_t
VulkanDriver::AccelerationStructureGetScratchSizeBytes(DriverAccelerationStructureId accelerationStructure) {
    AccelerationStructureInfo *accelInfo = As<AccelerationStructureInfo>(accelerationStructure.id);
    if (accelInfo == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: Vulkan raytracing acceleration structure input parameter is not valid.");
        return 0;
    }
    return accelInfo->scratchSize;
}

VkStridedDeviceAddressRegionKHR VulkanDriver::SbtToVkStridedDeviceAddressRegion(const ShaderBindingTable &sbt) {
    VkStridedDeviceAddressRegionKHR vkStridedDeviceAddressRegion = {};
    if (sbt.buffer.id) {
        vkStridedDeviceAddressRegion.deviceAddress = BufferGetDeviceAddress(sbt.buffer) + sbt.offset;
        vkStridedDeviceAddressRegion.stride = sbt.stride;
        vkStridedDeviceAddressRegion.size = sbt.size;

        RUNIC_ASSERT_MSG(
            (vkStridedDeviceAddressRegion.deviceAddress & (m_RaytracingCapabilities.shaderGroupBaseAlignment - 1)) == 0,
            "Shader binding table address must be aligned to API_TRAIT_SHADER_GROUP_BASE_ALIGNMENT.");
        RUNIC_ASSERT_MSG(
            (vkStridedDeviceAddressRegion.stride & (m_RaytracingCapabilities.shaderGroupHandleAlignment - 1)) == 0,
            "Shader binding table stride must be aligned to API_TRAIT_SHADER_GROUP_HANDLE_ALIGNMENT.");
    }
    return vkStridedDeviceAddressRegion;
}

// ----- COMMANDS -----

void VulkanDriver::CommandBuildBlas(DriverCommandBufferId commandBufferId,
                                    DriverAccelerationStructureId accelerationStructure, DriverBufferId scratchBuffer) {
    if (!kVulkanRaytracingEnabled) {
        return;
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    AccelerationStructureInfo *accelInfo = As<AccelerationStructureInfo>(accelerationStructure.id);

    VkAccelerationStructureBuildGeometryInfoKHR *buildInfo = &accelInfo->buildInfo;
    VkDeviceAddress scratchAddress = BufferGetDeviceAddress(scratchBuffer);
    buildInfo->scratchData.deviceAddress = AlignUpAddress(scratchAddress, accelInfo->scratchAlignment);

    const VkAccelerationStructureBuildRangeInfoKHR *rangeInfos = accelInfo->rangeInfos.data();

    m_DeviceFunctions.CmdBuildAccelerationStructuresKHR(commandBuffer->vkCommandBuffer, kOneBuildInfo, buildInfo,
                                                        &rangeInfos);
}

void VulkanDriver::CommandBuildTlas(DriverCommandBufferId commandBufferId,
                                    DriverAccelerationStructureId accelerationStructure, DriverBufferId scratchBuffer,
                                    DriverBufferId instanceBuffer, std::uint32_t instanceOffset,
                                    std::uint32_t instanceCount) {
    if (!kVulkanRaytracingEnabled) {
        return;
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    AccelerationStructureInfo *accelInfo = As<AccelerationStructureInfo>(accelerationStructure.id);

    accelInfo->geometries[0].geometry.instances.data.deviceAddress =
        BufferGetDeviceAddress(instanceBuffer) + instanceOffset;
    accelInfo->rangeInfos[0].primitiveCount = instanceCount;

    VkAccelerationStructureBuildGeometryInfoKHR *buildInfo = &accelInfo->buildInfo;
    VkDeviceAddress scratchAddress = BufferGetDeviceAddress(scratchBuffer);
    buildInfo->scratchData.deviceAddress = AlignUpAddress(scratchAddress, accelInfo->scratchAlignment);

    const VkAccelerationStructureBuildRangeInfoKHR *rangeInfos = accelInfo->rangeInfos.data();

    m_DeviceFunctions.CmdBuildAccelerationStructuresKHR(commandBuffer->vkCommandBuffer, kOneBuildInfo, buildInfo,
                                                        &rangeInfos);
}

void VulkanDriver::CommandBindRaytracingPipeline(DriverCommandBufferId commandBufferId,
                                                 DriverRaytracingPipelineId pipeline) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdBindPipeline(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR,
                      HandleOf<VkPipeline>(pipeline.id));
}

void VulkanDriver::CommandBindRaytracingUniformSet(DriverCommandBufferId commandBufferId, DriverUniformSetId uniformSet,
                                                   DriverShaderId shader, std::uint32_t setIndex) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    const UniformSetInfo *usi = As<const UniformSetInfo>(uniformSet.id);
    vkCmdBindDescriptorSets(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR,
                            shaderInfo->vkPipelineLayout, setIndex, kOneDescriptorSet, &usi->vkDescriptorSet,
                            kNoDynamicOffsets, nullptr);
}

void VulkanDriver::CommandTraceRays(DriverCommandBufferId commandBufferId, const ShaderBindingTable &raygenSbt,
                                    const ShaderBindingTable &missSbt, const ShaderBindingTable &hitSbt,
                                    std::uint32_t width, std::uint32_t height, std::uint32_t depth) {
    if (!kVulkanRaytracingEnabled) {
        return;
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    VkStridedDeviceAddressRegionKHR vkRaygenSbt = SbtToVkStridedDeviceAddressRegion(raygenSbt);
    VkStridedDeviceAddressRegionKHR vkMissSbt = SbtToVkStridedDeviceAddressRegion(missSbt);
    VkStridedDeviceAddressRegionKHR vkHitSbt = SbtToVkStridedDeviceAddressRegion(hitSbt);
    VkStridedDeviceAddressRegionKHR vkCallableSbt = {};
    m_DeviceFunctions.CmdTraceRaysKHR(commandBuffer->vkCommandBuffer, &vkRaygenSbt, &vkMissSbt, &vkHitSbt,
                                      &vkCallableSbt, width, height, depth);
}

// --- PIPELINE ---

DriverRaytracingPipelineId VulkanDriver::RaytracingPipelineCreate(std::span<const PipelineShader> shaders,
                                                                  std::span<const std::uint32_t> raygenShaderIndices,
                                                                  std::span<const std::uint32_t> missShaderIndices,
                                                                  std::span<const HitGroup> hitGroups,
                                                                  std::uint32_t maxTraceRecursionDepth,
                                                                  DriverShaderId layoutDefiningShader) {
    if (!kVulkanRaytracingEnabled) {
        return DriverRaytracingPipelineId();
    }

    // Godot's ALLOCA storage: the stages, and each stage's specialization, live until the pipeline is made.
    std::vector<VkPipelineShaderStageCreateInfo> stages(shaders.size());
    std::vector<std::vector<VkSpecializationMapEntry>> specializationMapEntries(shaders.size());
    std::vector<VkSpecializationInfo> specializationInfos(shaders.size());

    for (std::uint32_t i = 0; i < shaders.size(); i++) {
        const PipelineShader &shader = shaders[i];
        const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.shader.id);
        bool foundShaderStage = false;

        for (std::uint32_t j = 0; j < shaderInfo->vkStagesCreateInfo.size(); j++) {
            const VkPipelineShaderStageCreateInfo &createInfo = shaderInfo->vkStagesCreateInfo[j];
            if (createInfo.stage & kRdStageToVkShaderStageBits[Raw(shader.shaderStage)]) {
                stages[i] = createInfo;

                if (!shader.specializationConstants.empty()) {
                    std::vector<VkSpecializationMapEntry> &entries = specializationMapEntries[i];
                    entries.resize(shader.specializationConstants.size());
                    for (std::uint32_t k = 0; k < shader.specializationConstants.size(); k++) {
                        entries[k] = {};
                        entries[k].constantID = shader.specializationConstants[k].constantId;
                        entries[k].offset = static_cast<std::uint32_t>(
                            reinterpret_cast<const char *>(&shader.specializationConstants[k].intValue) -
                            reinterpret_cast<const char *>(shader.specializationConstants.data()));
                        entries[k].size = sizeof(std::uint32_t);
                    }

                    VkSpecializationInfo *specializationInfo = &specializationInfos[i];
                    specializationInfo->dataSize =
                        shader.specializationConstants.size() * sizeof(PipelineSpecializationConstant);
                    specializationInfo->pData = shader.specializationConstants.data();
                    specializationInfo->mapEntryCount =
                        static_cast<std::uint32_t>(shader.specializationConstants.size());
                    specializationInfo->pMapEntries = entries.data();

                    stages[i].pSpecializationInfo = specializationInfo;
                }

                foundShaderStage = true;
                break;
            }
        }

        if (!foundShaderStage) {
            RUNIC_LOG_ERROR(
                "RUNIC: vulkan: Shader \"{}\" doesn't have a stage compatible with the specified raytracing "
                "PipelineShaderStage.",
                shaderInfo->name);
            return DriverRaytracingPipelineId();
        }
    }

    std::uint32_t shaderGroupCount =
        static_cast<std::uint32_t>(raygenShaderIndices.size() + missShaderIndices.size() + hitGroups.size());
    std::vector<VkRayTracingShaderGroupCreateInfoKHR> shaderGroups(shaderGroupCount);

    for (std::uint32_t i = 0; i < raygenShaderIndices.size(); i++) {
        VkRayTracingShaderGroupCreateInfoKHR &vkShaderGroup = shaderGroups[i];
        vkShaderGroup = {};
        vkShaderGroup.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        vkShaderGroup.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        vkShaderGroup.generalShader = raygenShaderIndices[i];
        vkShaderGroup.closestHitShader = VK_SHADER_UNUSED_KHR;
        vkShaderGroup.anyHitShader = VK_SHADER_UNUSED_KHR;
        vkShaderGroup.intersectionShader = VK_SHADER_UNUSED_KHR;
    }

    for (std::uint32_t i = 0; i < missShaderIndices.size(); i++) {
        VkRayTracingShaderGroupCreateInfoKHR &vkShaderGroup = shaderGroups[raygenShaderIndices.size() + i];
        vkShaderGroup = {};
        vkShaderGroup.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        vkShaderGroup.type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
        vkShaderGroup.generalShader = missShaderIndices[i];
        vkShaderGroup.closestHitShader = VK_SHADER_UNUSED_KHR;
        vkShaderGroup.anyHitShader = VK_SHADER_UNUSED_KHR;
        vkShaderGroup.intersectionShader = VK_SHADER_UNUSED_KHR;
    }

    for (std::uint32_t i = 0; i < hitGroups.size(); i++) {
        const HitGroup &hitGroup = hitGroups[i];

        VkRayTracingShaderGroupCreateInfoKHR &vkShaderGroup =
            shaderGroups[raygenShaderIndices.size() + missShaderIndices.size() + i];
        vkShaderGroup = {};
        vkShaderGroup.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR;
        vkShaderGroup.type = hitGroup.intersectionShaderIndex != kNoShaderIndex
                                 ? VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR
                                 : VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR;
        vkShaderGroup.generalShader = VK_SHADER_UNUSED_KHR;
        vkShaderGroup.closestHitShader = hitGroup.closestHitShaderIndex;
        vkShaderGroup.anyHitShader = hitGroup.anyHitShaderIndex;
        vkShaderGroup.intersectionShader = hitGroup.intersectionShaderIndex;
    }

    const ShaderInfo *layoutDefiningShaderInfo = As<const ShaderInfo>(layoutDefiningShader.id);

    VkRayTracingPipelineCreateInfoKHR pipelineCreateInfo = {};
    pipelineCreateInfo.sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR;
    pipelineCreateInfo.layout = layoutDefiningShaderInfo->vkPipelineLayout;
    pipelineCreateInfo.stageCount = static_cast<std::uint32_t>(shaders.size());
    pipelineCreateInfo.pStages = stages.data();
    pipelineCreateInfo.groupCount = shaderGroupCount;
    pipelineCreateInfo.pGroups = shaderGroups.data();
    pipelineCreateInfo.maxPipelineRayRecursionDepth = maxTraceRecursionDepth;

    VkPipeline vkPipeline = VK_NULL_HANDLE;
    VkResult err = m_DeviceFunctions.CreateRaytracingPipelinesKHR(m_VkDevice, VK_NULL_HANDLE, m_PipelinesCache.vkCache,
                                                                  kOneRaytracingPipeline, &pipelineCreateInfo, nullptr,
                                                                  &vkPipeline);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan raytracing pipelines (VkResult error {}).", Raw(err));
        return DriverRaytracingPipelineId();
    }

    return DriverRaytracingPipelineId{HandleId(vkPipeline)};
}

void VulkanDriver::RaytracingPipelineFree(DriverRaytracingPipelineId pipeline) {
    if (!kVulkanRaytracingEnabled) {
        return;
    }

    vkDestroyPipeline(m_VkDevice, HandleOf<VkPipeline>(pipeline.id), nullptr);
}

bool VulkanDriver::RaytracingPipelineGetShaderGroupHandles(DriverRaytracingPipelineId pipeline,
                                                           std::uint32_t groupIndexOffset,
                                                           std::span<const std::uint32_t> groupIndices,
                                                           std::uint8_t *data, std::uint32_t dataStrideBytes) {
    if (!kVulkanRaytracingEnabled) {
        return false;
    }

    if (dataStrideBytes < m_RaytracingCapabilities.shaderGroupHandleSize) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: Data stride ({}) must be greater than or equal to the size of the shader group "
                        "handles ({}).",
                        dataStrideBytes, m_RaytracingCapabilities.shaderGroupHandleSize);
        return false;
    }

    for (std::uint32_t i = 0; i < groupIndices.size(); i++) {
        VkResult err = m_DeviceFunctions.GetRayTracingShaderGroupHandlesKHR(
            m_VkDevice, HandleOf<VkPipeline>(pipeline.id), groupIndexOffset + groupIndices[i], kOneShaderGroupHandle,
            m_RaytracingCapabilities.shaderGroupHandleSize, data);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't get Vulkan raytracing shader group handles (VkResult error {}).",
                            Raw(err));
            return false;
        }
        data += dataStrideBytes;
    }
    return true;
}

/*****************/
/**** COMPUTE ****/
/*****************/

// ----- COMMANDS -----

void VulkanDriver::CommandBindComputePipeline(DriverCommandBufferId commandBufferId, DriverPipelineId pipeline) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdBindPipeline(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                      HandleOf<VkPipeline>(pipeline.id));
}

void VulkanDriver::CommandBindComputeUniformSets(DriverCommandBufferId commandBufferId,
                                                 std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                                 std::uint32_t firstSetIndex, std::uint32_t setCount,
                                                 std::uint32_t dynamicOffsetsMask) {
    if (setCount == 0) {
        return;
    }

    thread_local std::vector<VkDescriptorSet> tSets;
    tSets.clear();
    tSets.resize(setCount);

    std::array<std::uint32_t, kMaxDynamicBuffers> dynamicOffsets = {};
    std::uint32_t shift = 0u;
    std::uint32_t currDynamicOffset = 0u;

    for (std::uint32_t i = 0; i < setCount; i++) {
        const UniformSetInfo *usi = As<const UniformSetInfo>(uniformSets[i].id);

        tSets[i] = usi->vkDescriptorSet;

        // At this point this assert should already have been validated.
        RUNIC_ASSERT(currDynamicOffset + usi->dynamicBuffers.size() <= kMaxDynamicBuffers);

        const auto dynamicOffsetCount = static_cast<std::uint32_t>(usi->dynamicBuffers.size());
        for (std::uint32_t j = 0u; j < dynamicOffsetCount; ++j) {
            const std::uint32_t frameIdx = (dynamicOffsetsMask >> shift) & kDynamicOffsetMask;
            shift += kDynamicOffsetShift;
            dynamicOffsets[currDynamicOffset++] = static_cast<std::uint32_t>(frameIdx * usi->dynamicBuffers[j]->size);
        }
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    vkCmdBindDescriptorSets(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                            shaderInfo->vkPipelineLayout, firstSetIndex, setCount, tSets.data(), currDynamicOffset,
                            dynamicOffsets.data());
}

void VulkanDriver::CommandComputeDispatch(DriverCommandBufferId commandBufferId, std::uint32_t xGroups,
                                          std::uint32_t yGroups, std::uint32_t zGroups) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdDispatch(commandBuffer->vkCommandBuffer, xGroups, yGroups, zGroups);
}

void VulkanDriver::CommandComputeDispatchIndirect(DriverCommandBufferId commandBufferId, DriverBufferId indirectBuffer,
                                                  std::uint64_t offset) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(indirectBuffer.id);
    vkCmdDispatchIndirect(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset);
}

// ----- PIPELINE -----

DriverPipelineId
VulkanDriver::ComputePipelineCreate(DriverShaderId shader,
                                    std::span<const PipelineSpecializationConstant> specializationConstants) {
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);

    VkComputePipelineCreateInfo pipelineCreateInfo = {};
    pipelineCreateInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineCreateInfo.stage = shaderInfo->vkStagesCreateInfo[0];
    pipelineCreateInfo.layout = shaderInfo->vkPipelineLayout;

    // Godot's ALLOCA storage: the specialization lives until the pipeline is made.
    std::vector<VkSpecializationMapEntry> specializationMapEntries;
    VkSpecializationInfo specializationInfo = {};
    if (!specializationConstants.empty()) {
        specializationMapEntries.resize(specializationConstants.size());
        for (std::uint32_t i = 0; i < specializationConstants.size(); i++) {
            specializationMapEntries[i] = {};
            specializationMapEntries[i].constantID = specializationConstants[i].constantId;
            specializationMapEntries[i].offset =
                static_cast<std::uint32_t>(reinterpret_cast<const char *>(&specializationConstants[i].intValue) -
                                           reinterpret_cast<const char *>(specializationConstants.data()));
            specializationMapEntries[i].size = sizeof(std::uint32_t);
        }

        specializationInfo.dataSize = specializationConstants.size() * sizeof(PipelineSpecializationConstant);
        specializationInfo.pData = specializationConstants.data();
        specializationInfo.mapEntryCount = static_cast<std::uint32_t>(specializationConstants.size());
        specializationInfo.pMapEntries = specializationMapEntries.data();

        pipelineCreateInfo.stage.pSpecializationInfo = &specializationInfo;
    }

    VkPipeline vkPipeline = VK_NULL_HANDLE;

    VkResult err = VK_SUCCESS;
    {
        PowervrRogueShaderCrashWorkaroundLock lock(m_PowervrRogueShaderCrashWorkaroundMutex.get());
        err = vkCreateComputePipelines(m_VkDevice, m_PipelinesCache.vkCache, kOnePipeline, &pipelineCreateInfo,
                                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE), &vkPipeline);
    }

    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan compute pipelines (VkResult error {}).", Raw(err));
        return DriverPipelineId();
    }

    return DriverPipelineId{HandleId(vkPipeline)};
}

/*****************/
/**** QUERIES ****/
/*****************/

namespace {
constexpr std::uint32_t kFirstQuery = 0;
constexpr std::uint64_t kLow32Mask = 0xffffffffull;
constexpr std::uint32_t kHalfWordBits = 32;
constexpr std::uint32_t kWordBits = 64;
// The fixed point the timestamp period is multiplied in.
constexpr std::uint64_t kTimestampShiftBits = 16;
} // namespace

// ----- TIMESTAMP -----

DriverQueryPoolId VulkanDriver::TimestampQueryPoolCreate(std::uint32_t queryCount) {
    VkQueryPoolCreateInfo queryPoolCreateInfo = {};
    queryPoolCreateInfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    queryPoolCreateInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryPoolCreateInfo.queryCount = queryCount;

    VkQueryPool vkQueryPool = VK_NULL_HANDLE;
    vkCreateQueryPool(m_VkDevice, &queryPoolCreateInfo,
                      VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_QUERY_POOL), &vkQueryPool);
    return DriverQueryPoolId{HandleId(vkQueryPool)};
}

void VulkanDriver::TimestampQueryPoolFree(DriverQueryPoolId poolId) {
    vkDestroyQueryPool(m_VkDevice, HandleOf<VkQueryPool>(poolId.id),
                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_QUERY_POOL));
}

void VulkanDriver::TimestampQueryPoolGetResults(DriverQueryPoolId poolId, std::uint32_t queryCount,
                                                std::uint64_t *results) {
    vkGetQueryPoolResults(m_VkDevice, HandleOf<VkQueryPool>(poolId.id), kFirstQuery, queryCount,
                          sizeof(std::uint64_t) * queryCount, results, sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
}

std::uint64_t VulkanDriver::TimestampQueryResultToTime(std::uint64_t result) {
    // This sucks because timestampPeriod multiplier is a float, while the timestamp is 64 bits nanosecs.
    // So, in cases like nvidia which give you enormous numbers and 1 as multiplier, multiplying is next to impossible.
    // Need to do 128 bits fixed point multiplication to get the right value.

    auto mult64to128 = [](std::uint64_t u, std::uint64_t v, std::uint64_t &h, std::uint64_t &l) {
        std::uint64_t u1 = (u & kLow32Mask);
        std::uint64_t v1 = (v & kLow32Mask);
        std::uint64_t t = (u1 * v1);
        std::uint64_t w3 = (t & kLow32Mask);
        std::uint64_t k = (t >> kHalfWordBits);

        u >>= kHalfWordBits;
        t = (u * v1) + k;
        k = (t & kLow32Mask);
        std::uint64_t w1 = (t >> kHalfWordBits);

        v >>= kHalfWordBits;
        t = (u1 * v) + k;
        k = (t >> kHalfWordBits);

        h = (u * v) + w1 + k;
        l = (t << kHalfWordBits) + w3;
    };

    std::uint64_t shiftBits = kTimestampShiftBits;
    std::uint64_t h = 0, l = 0;
    mult64to128(result,
                static_cast<std::uint64_t>(static_cast<double>(m_PhysicalDeviceProperties.limits.timestampPeriod) *
                                           static_cast<double>(1 << shiftBits)),
                h, l);
    l >>= shiftBits;
    l |= h << (kWordBits - shiftBits);

    return l;
}

void VulkanDriver::CommandTimestampQueryPoolReset(DriverCommandBufferId commandBufferId, DriverQueryPoolId poolId,
                                                  std::uint32_t queryCount) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdResetQueryPool(commandBuffer->vkCommandBuffer, HandleOf<VkQueryPool>(poolId.id), kFirstQuery, queryCount);
}

void VulkanDriver::CommandTimestampWrite(DriverCommandBufferId commandBufferId, DriverQueryPoolId poolId,
                                         std::uint32_t index) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdWriteTimestamp(commandBuffer->vkCommandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                        HandleOf<VkQueryPool>(poolId.id), index);
}

/****************/
/**** LABELS ****/
/****************/

void VulkanDriver::CommandBeginLabel(DriverCommandBufferId commandBufferId, const char *labelName,
                                     const ClearColor &color) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (!functions.CmdBeginDebugUtilsLabelEXT) {
        if (functions.CmdDebugMarkerBeginEXT) {
            // Debug marker extensions.
            VkDebugMarkerMarkerInfoEXT marker;
            marker.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
            marker.pNext = nullptr;
            marker.pMarkerName = labelName;
            marker.color[0] = color[0];
            marker.color[1] = color[1];
            marker.color[2] = color[2];
            marker.color[3] = color[3];
            functions.CmdDebugMarkerBeginEXT(commandBuffer->vkCommandBuffer, &marker);
        }
        return;
    }
    VkDebugUtilsLabelEXT label;
    label.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
    label.pNext = nullptr;
    label.pLabelName = labelName;
    label.color[0] = color[0];
    label.color[1] = color[1];
    label.color[2] = color[2];
    label.color[3] = color[3];
    functions.CmdBeginDebugUtilsLabelEXT(commandBuffer->vkCommandBuffer, &label);
}

void VulkanDriver::CommandEndLabel(DriverCommandBufferId commandBufferId) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (!functions.CmdEndDebugUtilsLabelEXT) {
        if (functions.CmdDebugMarkerEndEXT) {
            // Debug marker extensions.
            functions.CmdDebugMarkerEndEXT(commandBuffer->vkCommandBuffer);
        }
        return;
    }
    functions.CmdEndDebugUtilsLabelEXT(commandBuffer->vkCommandBuffer);
}

/****************/
/**** DEBUG *****/
/****************/

namespace {
constexpr std::uint32_t kOneMemoryBarrier = 1u;
constexpr std::uint32_t kBreadcrumbIdWord = 0; // each entry is the breadcrumb's ID, then its data
constexpr std::uint32_t kBreadcrumbStartOffset = 0u;
constexpr VkDeviceSize kBreadcrumbBufferStart = 0; // where the flush and invalidate start
// A breadcrumb's data: its marker (the pass) in the high 16 bits, the caller's data in the low 16 bits.
constexpr std::uint32_t kBreadcrumbUserDataBits = 16;
constexpr std::uint32_t kBreadcrumbUserDataMask = (1u << kBreadcrumbUserDataBits) - 1u;
constexpr std::uint32_t kNoUserData = 0;
// How many breadcrumbs a lost device prints, from the last one back. Note: The value is arbitrary.
constexpr std::size_t kBreadcrumbEntriesToPrint = 8u;
constexpr VkAccessFlags kEveryAccess =
    VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
    VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_INPUT_ATTACHMENT_READ_BIT | VK_ACCESS_SHADER_READ_BIT |
    VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
    VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT | VK_ACCESS_HOST_WRITE_BIT;
// VkDeviceFaultAddressTypeEXT's names, in its order.
constexpr std::array<const char *, 7> kAddressTypeNames = {
    "NONE",
    "READ_INVALID",
    "WRITE_INVALID",
    "EXECUTE_INVALID",
    "INSTRUCTION_POINTER_UNKNOWN",
    "INSTRUCTION_POINTER_INVALID",
    "INSTRUCTION_POINTER_FAULT",
};
} // namespace

void VulkanDriver::CommandInsertBreadcrumb(DriverCommandBufferId commandBufferId, std::uint32_t data) {
    if (data == Raw(BreadcrumbMarker::None)) {
        return;
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    if (m_ContextDriver->AccurateBreadcrumbsEnabled()) {
        // Force a full barrier so commands are not executed in parallel.
        // This will mean that the last breadcrumb to see was actually the
        // last (group of) command to be executed (hence, the one causing the crash).
        VkMemoryBarrier memoryBarrier;
        memoryBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        memoryBarrier.pNext = nullptr;
        memoryBarrier.srcAccessMask = kEveryAccess;
        memoryBarrier.dstAccessMask = kEveryAccess;

        vkCmdPipelineBarrier(commandBuffer->vkCommandBuffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, kNoDependencyFlags, kOneMemoryBarrier, &memoryBarrier,
                             kNoBarriers, nullptr, kNoBarriers, nullptr);
    }

    // We write to a circular buffer. If you're getting barrier sync errors here,
    // increase the value of kBreadcrumbBufferEntries.
    vkCmdFillBuffer(commandBuffer->vkCommandBuffer, As<BufferInfo>(m_BreadcrumbBuffer.id)->vkBuffer, m_BreadcrumbOffset,
                    sizeof(std::uint32_t), m_BreadcrumbId++);
    vkCmdFillBuffer(commandBuffer->vkCommandBuffer, As<BufferInfo>(m_BreadcrumbBuffer.id)->vkBuffer,
                    m_BreadcrumbOffset + sizeof(std::uint32_t), sizeof(std::uint32_t), data);
    m_BreadcrumbOffset += sizeof(std::uint32_t) * kBreadcrumbWordsPerEntry;
    if (m_BreadcrumbOffset >= kBreadcrumbBufferEntries * sizeof(std::uint32_t) * kBreadcrumbWordsPerEntry) {
        m_BreadcrumbOffset = kBreadcrumbStartOffset;
    }
}

void VulkanDriver::OnDeviceLost() const {
    if (m_DeviceFunctions.GetDeviceFaultInfoEXT == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: VK_EXT_device_fault not available.");
        return;
    }

    VkDeviceFaultCountsEXT faultCounts = {};
    faultCounts.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT;
    VkResult vkres = m_DeviceFunctions.GetDeviceFaultInfoEXT(m_VkDevice, &faultCounts, nullptr);

    if (vkres != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: vkGetDeviceFaultInfoEXT returned {} when getting fault count, skipping "
                        "VK_EXT_device_fault report...",
                        Raw(vkres));
        return;
    }

    std::string errMsg;
    // Godot's memalloc: arrays the size the counts asked for.
    std::vector<VkDeviceFaultVendorInfoEXT> vendorInfos(faultCounts.vendorInfoCount);
    std::vector<VkDeviceFaultAddressInfoEXT> addressInfos(faultCounts.addressInfoCount);
    VkDeviceFaultInfoEXT faultInfo = {};
    faultInfo.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT;
    faultInfo.pVendorInfos = faultCounts.vendorInfoCount ? vendorInfos.data() : nullptr;
    faultInfo.pAddressInfos = faultCounts.addressInfoCount ? addressInfos.data() : nullptr;
    faultCounts.vendorBinarySize = 0;
    vkres = m_DeviceFunctions.GetDeviceFaultInfoEXT(m_VkDevice, &faultCounts, &faultInfo);
    if (vkres != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: vkGetDeviceFaultInfoEXT returned {} when getting fault info, skipping "
                        "VK_EXT_device_fault report...",
                        Raw(vkres));
    } else {
        errMsg += "** Report from VK_EXT_device_fault **";
        errMsg += std::format("\nDescription: {}", faultInfo.description);
        errMsg += "\nVendor infos:";
        for (std::uint32_t vd = 0; vd < faultCounts.vendorInfoCount; ++vd) {
            const VkDeviceFaultVendorInfoEXT *vendorInfo = &faultInfo.pVendorInfos[vd];
            errMsg += std::format("\nInfo {}", vd);
            errMsg += std::format("\n   Description: {}", vendorInfo->description);
            errMsg += std::format("\n   Fault code : {}", vendorInfo->vendorFaultCode);
            errMsg += std::format("\n   Fault data : {}", vendorInfo->vendorFaultData);
        }

        errMsg += "\nAddresses info:";
        for (std::uint32_t ad = 0; ad < faultCounts.addressInfoCount; ++ad) {
            const VkDeviceFaultAddressInfoEXT *addrInfo = &faultInfo.pAddressInfos[ad];
            // From https://registry.khronos.org/vulkan/specs/1.3-extensions/man/html/VkDeviceFaultAddressInfoEXT.html
            const VkDeviceAddress lower = (addrInfo->reportedAddress & ~(addrInfo->addressPrecision - 1));
            const VkDeviceAddress upper = (addrInfo->reportedAddress | (addrInfo->addressPrecision - 1));
            errMsg += std::format("\nInfo {}", ad);
            errMsg += std::format("\n   Type            : {}", kAddressTypeNames[addrInfo->addressType]);
            errMsg += std::format("\n   Reported address: {}", addrInfo->reportedAddress);
            errMsg += std::format("\n   Lower address   : {}", lower);
            errMsg += std::format("\n   Upper address   : {}", upper);
            errMsg += std::format("\n   Precision       : {}", addrInfo->addressPrecision);
        }
    }

    RUNIC_LOG_ERROR("RUNIC: vulkan: {}", errMsg);

    RUNIC_LOG_ERROR("RUNIC: vulkan: {}", m_ContextDriver->GetDriverAndDeviceMemoryReport());
}

void VulkanDriver::PrintLostDeviceInfo() {
    {
        std::string errorMsg = "Printing last known breadcrumbs in reverse order (last executed first).";
        if (!m_ContextDriver->AccurateBreadcrumbsEnabled()) {
            errorMsg +=
                "\nSome of them might be inaccurate. Try running with --accurate-breadcrumbs for precise information.";
        }
        RUNIC_LOG_ERROR("RUNIC: vulkan: {}", errorMsg);
    }

    std::uint8_t *breadcrumbPtr = nullptr;
    VkResult mapResult = VK_SUCCESS;

    const VkDeviceSize breadcrumbBytes = kBreadcrumbBufferEntries * sizeof(std::uint32_t) * kBreadcrumbWordsPerEntry;
    vmaFlushAllocation(m_Allocator, As<BufferInfo>(m_BreadcrumbBuffer.id)->allocation.handle, kBreadcrumbBufferStart,
                       breadcrumbBytes);
    vmaInvalidateAllocation(m_Allocator, As<BufferInfo>(m_BreadcrumbBuffer.id)->allocation.handle,
                            kBreadcrumbBufferStart, breadcrumbBytes);
    {
        void *ptr = nullptr;
        mapResult = vmaMapMemory(m_Allocator, As<BufferInfo>(m_BreadcrumbBuffer.id)->allocation.handle, &ptr);
        breadcrumbPtr = reinterpret_cast<std::uint8_t *>(ptr);
    }

    if (breadcrumbPtr && mapResult == VK_SUCCESS) {
        std::uint32_t lastBreadcrumbOffset = 0;
        {
            RUNIC_LOG_ERROR("RUNIC: vulkan: Searching last breadcrumb. We've sent up to ID: {}", m_BreadcrumbId - 1u);

            // Scan the whole buffer to find the offset with the highest ID.
            // That means that was the last one to be written.
            //
            // We use "breadcrumbId - id" to account for wraparound.
            // e.g. breadcrumbId = 2 and id = 4294967294; then 2 - 4294967294 = 4.
            // The one with the smallest difference is the closest to breadcrumbId, which means it's
            // the last written command.
            std::uint32_t biggestId = 0u;
            std::uint32_t smallestIdDiff = std::numeric_limits<std::uint32_t>::max();
            const std::uint32_t *breadcrumbPtr32 = reinterpret_cast<const std::uint32_t *>(breadcrumbPtr);
            for (std::size_t i = 0u; i < kBreadcrumbBufferEntries; ++i) {
                const std::uint32_t id = breadcrumbPtr32[i * kBreadcrumbWordsPerEntry + kBreadcrumbIdWord];
                const std::uint32_t idDiff = m_BreadcrumbId - id;
                if (idDiff < smallestIdDiff) {
                    biggestId = static_cast<std::uint32_t>(i);
                    smallestIdDiff = idDiff;
                }
            }

            RUNIC_LOG_ERROR("RUNIC: vulkan: Last breadcrumb ID found: {}",
                            breadcrumbPtr32[biggestId * kBreadcrumbWordsPerEntry + kBreadcrumbIdWord]);

            lastBreadcrumbOffset = biggestId * sizeof(std::uint32_t) * kBreadcrumbWordsPerEntry;
        }

        for (std::size_t i = 0u; i < kBreadcrumbEntriesToPrint; ++i) {
            const std::uint32_t lastBreadcrumb =
                *reinterpret_cast<std::uint32_t *>(breadcrumbPtr + lastBreadcrumbOffset + sizeof(std::uint32_t));
            const std::uint32_t phase = lastBreadcrumb & ~kBreadcrumbUserDataMask;
            const std::uint32_t userData = lastBreadcrumb & kBreadcrumbUserDataMask;
            std::string errorMsg = "Last known breadcrumb: ";

            switch (static_cast<BreadcrumbMarker>(phase)) {
            case BreadcrumbMarker::AlphaPass:
                errorMsg += "ALPHA_PASS";
                break;
            case BreadcrumbMarker::BlitPass:
                errorMsg += "BLIT_PASS";
                break;
            case BreadcrumbMarker::DebugPass:
                errorMsg += "DEBUG_PASS";
                break;
            case BreadcrumbMarker::LightmapperPass:
                errorMsg += "LIGHTMAPPER_PASS";
                break;
            case BreadcrumbMarker::OpaquePass:
                errorMsg += "OPAQUE_PASS";
                break;
            case BreadcrumbMarker::PostProcessingPass:
                errorMsg += "POST_PROCESSING_PASS";
                break;
            case BreadcrumbMarker::ReflectionProbes:
                errorMsg += "REFLECTION_PROBES";
                break;
            case BreadcrumbMarker::ShadowPassCube:
                errorMsg += "SHADOW_PASS_CUBE";
                break;
            case BreadcrumbMarker::ShadowPassDirectional:
                errorMsg += "SHADOW_PASS_DIRECTIONAL";
                break;
            case BreadcrumbMarker::SkyPass:
                errorMsg += "SKY_PASS";
                break;
            case BreadcrumbMarker::TransparentPass:
                errorMsg += "TRANSPARENT_PASS";
                break;
            case BreadcrumbMarker::UiPass:
                errorMsg += "UI_PASS";
                break;
            default:
                errorMsg += std::format("UNKNOWN_BREADCRUMB({})", phase);
                break;
            }

            if (userData != kNoUserData) {
                errorMsg += std::format(" | User data: {}", userData);
            }

            RUNIC_LOG_ERROR("RUNIC: vulkan: {}", errorMsg);

            if (lastBreadcrumbOffset == kBreadcrumbStartOffset) {
                // Decrement lastBreadcrumbOffset, wrapping underflow.
                lastBreadcrumbOffset = kBreadcrumbBufferEntries * sizeof(std::uint32_t) * kBreadcrumbWordsPerEntry;
            }
            lastBreadcrumbOffset -= sizeof(std::uint32_t) * kBreadcrumbWordsPerEntry;
        }

        vmaUnmapMemory(m_Allocator, As<BufferInfo>(m_BreadcrumbBuffer.id)->allocation.handle);
        breadcrumbPtr = nullptr;
    } else {
        RUNIC_LOG_ERROR("RUNIC: vulkan: Couldn't map breadcrumb buffer. VkResult = {}", Raw(mapResult));
    }
    OnDeviceLost();
}

std::string VulkanDriver::GetVulkanResult(VkResult err) {
    if (err == VK_ERROR_OUT_OF_HOST_MEMORY) {
        return "VK_ERROR_OUT_OF_HOST_MEMORY";
    } else if (err == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
        return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    } else if (err == VK_ERROR_DEVICE_LOST) {
        return "VK_ERROR_DEVICE_LOST";
    } else if (err == VK_ERROR_SURFACE_LOST_KHR) {
        return "VK_ERROR_SURFACE_LOST_KHR";
    } else if (err == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT) {
        return "VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT";
    }
    return std::to_string(Raw(err));
}

/********************/
/**** SUBMISSION ****/
/********************/

void VulkanDriver::BeginSegment(std::uint32_t /*frameIndex*/, std::uint32_t /*framesDrawn*/) {
    // Per-frame segments are not required in Vulkan.
}

void VulkanDriver::EndSegment() {
    // Per-frame segments are not required in Vulkan.
}

/**************/
/**** MISC ****/
/**************/

namespace {
constexpr std::string_view kViewNameSuffix = " View";
constexpr std::string_view kPipelineLayoutNameSuffix = " Pipeline Layout";
constexpr std::uint64_t kNoNativeHandle = 0;
// What LimitGet answers for a limit it doesn't know: large, and still safe to multiply.
constexpr std::uint64_t kSafeUnbounded = (static_cast<std::uint64_t>(1) << 30);
constexpr std::size_t kAxisX = 0;
constexpr std::size_t kAxisY = 1;
constexpr std::size_t kAxisZ = 2;
// A varying's components (a vec4): the limits count components, Godot's limit counts varyings.
constexpr std::uint32_t kComponentsPerVarying = 4;
constexpr std::uint64_t kMinTextureTransferAlignment = 16;
// MoltenVK has previously had issues with 32-bit atomics on images; Runic builds no Apple platform.
constexpr bool kImageAtomic32BitSupported = true;
#if defined(_WIN32)
// When using a Vulkan swapchain on Windows, some configurations involving integrated GPU hardware do not function
// correctly with HDR output.
constexpr bool kHdrOutputAllowedOnPlatform = false;
#else
constexpr bool kHdrOutputAllowedOnPlatform = true;
#endif
constexpr std::string_view kApiName = "Vulkan";
} // namespace

void VulkanDriver::SetObjectName(ObjectType type, std::uint64_t driverId, std::string_view name) {
    switch (type) {
    case ObjectType::Texture: {
        const TextureInfo *texInfo = As<const TextureInfo>(driverId);
        if (texInfo->allocation.handle) {
            SetObjectNameInternal(VK_OBJECT_TYPE_IMAGE, HandleId(texInfo->vkViewCreateInfo.image), name);
        }
        SetObjectNameInternal(VK_OBJECT_TYPE_IMAGE_VIEW, HandleId(texInfo->vkView),
                              std::string(name) + std::string(kViewNameSuffix));
    } break;
    case ObjectType::Sampler: {
        SetObjectNameInternal(VK_OBJECT_TYPE_SAMPLER, driverId, name);
    } break;
    case ObjectType::Buffer: {
        const BufferInfo *bufInfo = As<const BufferInfo>(driverId);
        SetObjectNameInternal(VK_OBJECT_TYPE_BUFFER, HandleId(bufInfo->vkBuffer), name);
        if (bufInfo->vkView) {
            SetObjectNameInternal(VK_OBJECT_TYPE_BUFFER_VIEW, HandleId(bufInfo->vkView),
                                  std::string(name) + std::string(kViewNameSuffix));
        }
    } break;
    case ObjectType::Shader: {
        const ShaderInfo *shaderInfo = As<const ShaderInfo>(driverId);
        for (std::uint32_t i = 0; i < shaderInfo->vkDescriptorSetLayouts.size(); i++) {
            SetObjectNameInternal(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, HandleId(shaderInfo->vkDescriptorSetLayouts[i]),
                                  name);
        }
        SetObjectNameInternal(VK_OBJECT_TYPE_PIPELINE_LAYOUT, HandleId(shaderInfo->vkPipelineLayout),
                              std::string(name) + std::string(kPipelineLayoutNameSuffix));
    } break;
    case ObjectType::UniformSet: {
        const UniformSetInfo *usi = As<const UniformSetInfo>(driverId);
        SetObjectNameInternal(VK_OBJECT_TYPE_DESCRIPTOR_SET, HandleId(usi->vkDescriptorSet), name);
    } break;
    case ObjectType::Pipeline: {
        SetObjectNameInternal(VK_OBJECT_TYPE_PIPELINE, driverId, name);
    } break;
    case ObjectType::AccelerationStructure: {
        const AccelerationStructureInfo *asi = As<const AccelerationStructureInfo>(driverId);
        SetObjectNameInternal(VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR, HandleId(asi->vkAccelerationStructure), name);
    } break;
    case ObjectType::RaytracingPipeline: {
        SetObjectNameInternal(VK_OBJECT_TYPE_PIPELINE, driverId, name);
    } break;
    default: {
        RUNIC_ASSERT(false);
    }
    }
}

std::uint64_t VulkanDriver::GetResourceNativeHandle(DriverResource type, std::uint64_t driverId) {
    switch (type) {
    case DriverResource::LogicalDevice: {
        return HandleId(m_VkDevice);
    }
    case DriverResource::PhysicalDevice: {
        return HandleId(m_PhysicalDevice);
    }
    case DriverResource::TopmostObject: {
        return HandleId(m_ContextDriver->InstanceGet());
    }
    case DriverResource::CommandQueue: {
        const CommandQueue *queueInfo = As<const CommandQueue>(driverId);
        return HandleId(m_QueueFamilies[queueInfo->queueFamily][queueInfo->queueIndex].queue);
    }
    case DriverResource::QueueFamily: {
        return static_cast<std::uint32_t>(driverId) - kFamilyIdOffset;
    }
    case DriverResource::Texture: {
        const TextureInfo *texInfo = As<const TextureInfo>(driverId);
        return HandleId(texInfo->vkViewCreateInfo.image);
    }
    case DriverResource::TextureView: {
        const TextureInfo *texInfo = As<const TextureInfo>(driverId);
        return HandleId(texInfo->vkView);
    }
    case DriverResource::TextureDataFormat: {
        const TextureInfo *texInfo = As<const TextureInfo>(driverId);
        return static_cast<std::uint64_t>(texInfo->vkViewCreateInfo.format);
    }
    case DriverResource::Sampler:
    case DriverResource::UniformSet:
    case DriverResource::Buffer:
    case DriverResource::ComputePipeline:
    case DriverResource::RenderPipeline: {
        return driverId;
    }
    default: {
        return kNoNativeHandle;
    }
    }
}

std::uint64_t VulkanDriver::GetTotalMemoryUsed() {
    const VkPhysicalDeviceMemoryProperties *memoryProperties = nullptr;
    vmaGetMemoryProperties(m_Allocator, &memoryProperties);

    // Godot's ALLOCA_ARRAY.
    std::vector<VmaBudget> budgets(memoryProperties->memoryHeapCount);
    vmaGetHeapBudgets(m_Allocator, budgets.data());

    std::uint64_t totalMemoryUsed = 0;
    for (std::uint32_t i = 0; i < memoryProperties->memoryHeapCount; i++) {
        totalMemoryUsed += budgets[i].statistics.allocationBytes;
    }

    return totalMemoryUsed;
}

namespace {
// Godot's vmaCalculateLazilyAllocatedBytes, which Godot adds to its copy of VMA
// (thirdparty/vulkan/patches/0003-VMA-add-vmaCalculateLazilyAllocatedBytes.patch); third-party code is never edited,
// so the same sum is made here through VMA's public API: the bytes allocated in every lazily allocated memory type.
std::uint64_t CalculateLazilyAllocatedBytes(VmaAllocator allocator) {
    VmaTotalStatistics stats;
    vmaCalculateStatistics(allocator, &stats);
    const VkPhysicalDeviceMemoryProperties *memoryProperties = nullptr;
    vmaGetMemoryProperties(allocator, &memoryProperties);
    std::uint64_t totalLazilyAllocatedBytes = 0;
    for (std::uint32_t heapIndex = 0; heapIndex < memoryProperties->memoryHeapCount; ++heapIndex) {
        for (std::uint32_t typeIndex = 0; typeIndex < memoryProperties->memoryTypeCount; ++typeIndex) {
            if (memoryProperties->memoryTypes[typeIndex].heapIndex == heapIndex) {
                VkMemoryPropertyFlags flags = memoryProperties->memoryTypes[typeIndex].propertyFlags;
                if (flags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) {
                    totalLazilyAllocatedBytes += stats.memoryType[typeIndex].statistics.allocationBytes;
                }
            }
        }
    }
    return totalLazilyAllocatedBytes;
}
} // namespace

std::uint64_t VulkanDriver::GetLazilyMemoryUsed() { return CalculateLazilyAllocatedBytes(m_Allocator); }

std::uint64_t VulkanDriver::LimitGet(Limit limit) {
    const VkPhysicalDeviceLimits &limits = m_PhysicalDeviceProperties.limits;
    std::uint64_t safeUnbounded = kSafeUnbounded;
    switch (limit) {
    case Limit::MaxBoundUniformSets:
        return limits.maxBoundDescriptorSets;
    case Limit::MaxFramebufferColorAttachments:
        return limits.maxColorAttachments;
    case Limit::MaxTexturesPerUniformSet:
        return limits.maxDescriptorSetSampledImages;
    case Limit::MaxSamplersPerUniformSet:
        return limits.maxDescriptorSetSamplers;
    case Limit::MaxStorageBuffersPerUniformSet:
        return limits.maxDescriptorSetStorageBuffers;
    case Limit::MaxStorageImagesPerUniformSet:
        return limits.maxDescriptorSetStorageImages;
    case Limit::MaxUniformBuffersPerUniformSet:
        return limits.maxDescriptorSetUniformBuffers;
    case Limit::MaxDrawIndexedIndex:
        return limits.maxDrawIndexedIndexValue;
    case Limit::MaxFramebufferHeight:
        return limits.maxFramebufferHeight;
    case Limit::MaxFramebufferWidth:
        return limits.maxFramebufferWidth;
    case Limit::MaxTextureArrayLayers:
        return limits.maxImageArrayLayers;
    case Limit::MaxTextureSize1D:
        return limits.maxImageDimension1D;
    case Limit::MaxTextureSize2D:
        return limits.maxImageDimension2D;
    case Limit::MaxTextureSize3D:
        return limits.maxImageDimension3D;
    case Limit::MaxTextureSizeCube:
        return limits.maxImageDimensionCube;
    case Limit::MaxTexturesPerShaderStage:
        return limits.maxPerStageDescriptorSampledImages;
    case Limit::MaxSamplersPerShaderStage:
        return limits.maxPerStageDescriptorSamplers;
    case Limit::MaxStorageBuffersPerShaderStage:
        return limits.maxPerStageDescriptorStorageBuffers;
    case Limit::MaxStorageImagesPerShaderStage:
        return limits.maxPerStageDescriptorStorageImages;
    case Limit::MaxUniformBuffersPerShaderStage:
        return limits.maxPerStageDescriptorUniformBuffers;
    case Limit::MaxPushConstantSize:
        return limits.maxPushConstantsSize;
    case Limit::MaxUniformBufferSize:
        return limits.maxUniformBufferRange;
    case Limit::MaxVertexInputAttributeOffset:
        return limits.maxVertexInputAttributeOffset;
    case Limit::MaxVertexInputAttributes:
        return limits.maxVertexInputAttributes;
    case Limit::MaxVertexInputBindings:
        return limits.maxVertexInputBindings;
    case Limit::MaxVertexInputBindingStride:
        return limits.maxVertexInputBindingStride;
    case Limit::MinUniformBufferOffsetAlignment:
        return limits.minUniformBufferOffsetAlignment;
    case Limit::MaxComputeWorkgroupCountX:
        return limits.maxComputeWorkGroupCount[kAxisX];
    case Limit::MaxComputeWorkgroupCountY:
        return limits.maxComputeWorkGroupCount[kAxisY];
    case Limit::MaxComputeWorkgroupCountZ:
        return limits.maxComputeWorkGroupCount[kAxisZ];
    case Limit::MaxComputeWorkgroupInvocations:
        return limits.maxComputeWorkGroupInvocations;
    case Limit::MaxComputeWorkgroupSizeX:
        return limits.maxComputeWorkGroupSize[kAxisX];
    case Limit::MaxComputeWorkgroupSizeY:
        return limits.maxComputeWorkGroupSize[kAxisY];
    case Limit::MaxComputeWorkgroupSizeZ:
        return limits.maxComputeWorkGroupSize[kAxisZ];
    case Limit::MaxComputeSharedMemorySize:
        return limits.maxComputeSharedMemorySize;
    case Limit::MaxViewportDimensionsX:
        return limits.maxViewportDimensions[kAxisX];
    case Limit::MaxViewportDimensionsY:
        return limits.maxViewportDimensions[kAxisY];
    case Limit::SubgroupSize:
        return m_SubgroupCapabilities.size;
    case Limit::SubgroupMinSize:
        return m_SubgroupCapabilities.minSize;
    case Limit::SubgroupMaxSize:
        return m_SubgroupCapabilities.maxSize;
    case Limit::SubgroupInShaders:
        return m_SubgroupCapabilities.SupportedStagesFlagsRd();
    case Limit::SubgroupOperations:
        return m_SubgroupCapabilities.SupportedOperationsFlagsRd();
    case Limit::MaxShaderVaryings:
        // The Vulkan spec states that built in varyings like gl_FragCoord should count against this, but in
        // practice, that doesn't seem to be the case. The validation layers don't even complain.
        return std::min(limits.maxVertexOutputComponents / kComponentsPerVarying,
                        limits.maxFragmentInputComponents / kComponentsPerVarying);
    default: {
        // Godot warns here only in dev builds.
        RUNIC_LOG_DEBUG("RUNIC: vulkan: Returning maximum value for unknown limit {}.", Raw(limit));
        return safeUnbounded;
    }
    }
}

std::uint64_t VulkanDriver::ApiTraitGet(ApiTrait trait) {
    switch (trait) {
    case ApiTrait::TextureTransferAlignment:
        return std::max(kMinTextureTransferAlignment,
                        static_cast<std::uint64_t>(m_PhysicalDeviceProperties.limits.optimalBufferCopyOffsetAlignment));
    case ApiTrait::ShaderChangeInvalidation:
        return static_cast<std::uint64_t>(ShaderChangeInvalidation::IncompatibleSetsPlusCascade);
    case ApiTrait::AccelerationStructureInstanceSize:
        return sizeof(VkAccelerationStructureInstanceKHR);
    case ApiTrait::ShaderGroupHandleSize:
        return m_RaytracingCapabilities.shaderGroupHandleSize;
    case ApiTrait::ShaderGroupHandleAlignment:
        return m_RaytracingCapabilities.shaderGroupHandleAlignment;
    case ApiTrait::ShaderGroupBaseAlignment:
        return m_RaytracingCapabilities.shaderGroupBaseAlignment;
    default:
        return DeviceDriver::ApiTraitGet(trait);
    }
}

bool VulkanDriver::HasFeature(Feature feature) {
    switch (feature) {
    case Feature::HalfFloat:
        return m_ShaderCapabilities.shaderFloat16IsSupported && m_PhysicalDeviceFeatures.shaderInt16 &&
               m_StorageBufferCapabilities.storageBuffer16BitAccessIsSupported;
    case Feature::FragmentShaderWithOnlySideEffects:
        return true;
    case Feature::BufferDeviceAddress:
        return m_BufferDeviceAddressSupport;
    case Feature::ImageAtomic32Bit:
        return kImageAtomic32BitSupported;
    case Feature::VulkanMemoryModel:
        return m_VulkanMemoryModelSupport && m_VulkanMemoryModelDeviceScopeSupport;
    case Feature::FramebufferDepthResolve:
        return m_FramebufferDepthResolve;
    case Feature::PointSize:
        return true;
    case Feature::RayQuery:
        return m_AccelerationStructureCapabilities.accelerationStructureSupport && m_RayQuerySupport;
    case Feature::RaytracingPipeline:
        return m_AccelerationStructureCapabilities.accelerationStructureSupport &&
               m_RaytracingCapabilities.raytracingPipelineSupport;
    case Feature::HdrOutput:
        return kHdrOutputAllowedOnPlatform && m_ContextDriver->IsColorspaceSupported();
    case Feature::GpuMappableBuffer:
        return m_DeviceLocalHostVisibleHostCoherentMemorySupport;
    default:
        return false;
    }
}

const MultiviewCapabilities &VulkanDriver::GetMultiviewCapabilities() { return m_MultiviewCapabilities; }

const FragmentShadingRateCapabilities &VulkanDriver::GetFragmentShadingRateCapabilities() { return m_FsrCapabilities; }

const FragmentDensityMapCapabilities &VulkanDriver::GetFragmentDensityMapCapabilities() { return m_FdmCapabilities; }

std::string VulkanDriver::GetApiName() const { return std::string(kApiName); }

std::string VulkanDriver::GetApiVersion() const {
    std::uint32_t apiVersion = m_PhysicalDeviceProperties.apiVersion;
    return std::format("{}.{}.{}", VK_API_VERSION_MAJOR(apiVersion), VK_API_VERSION_MINOR(apiVersion),
                       VK_API_VERSION_PATCH(apiVersion));
}

std::string VulkanDriver::GetPipelineCacheUuid() const { return m_PipelineCacheId; }

const DriverCapabilities &VulkanDriver::GetCapabilities() const { return m_DeviceCapabilities; }

const ShaderContainerFormat &VulkanDriver::GetShaderContainerFormat() const { return m_ShaderContainerFormat; }

bool VulkanDriver::IsCompositeAlphaSupported(DriverCommandQueueId queue) const {
    auto it = m_HasCompAlpha.find(queue.id);
    if (it != m_HasCompAlpha.end()) {
        return it->second;
    }
    return false;
}

DriverWorkarounds VulkanDriver::GetDriverWorkarounds() const { return m_DriverWorkarounds; }

/******************/

VulkanDriver::VulkanDriver(VulkanContext *contextDriver) {
    RUNIC_ASSERT(contextDriver != nullptr);

    m_ContextDriver = contextDriver;
    m_MaxDescriptorSetsPerPool = kMaxDescriptorsPerPool;
}

VulkanDriver::~VulkanDriver() {
    if (m_BreadcrumbBuffer != DriverBufferId()) {
        BufferFree(m_BreadcrumbBuffer);
    }

    m_PowervrRogueShaderCrashWorkaroundMutex.reset();

    for (auto &[memTypeIndex, pool] : m_SmallAllocsPools) {
        vmaDestroyPool(m_Allocator, pool);
    }
    m_SmallAllocsPools.clear();
    vmaDestroyAllocator(m_Allocator);
    {
        std::lock_guard lock(s_MemoryAllocationCountsMutex);
        s_MemoryAllocationCounts.erase(m_VkDevice);
    }

    // Destroy linearly allocated descriptor pools.
    for (auto &[linearPoolId, poolMap] : m_LinearDescriptorSetPools) {
        for (auto &[key, pools] : poolMap) {
            for (auto &[descriptorPool, useCount] : pools) {
                vkDestroyDescriptorPool(m_VkDevice, descriptorPool,
                                        VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_POOL));
            }
        }
    }

    if (m_VkDevice != VK_NULL_HANDLE) {
        vkDestroyDevice(m_VkDevice, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DEVICE));
    }
}

} // namespace Runic::Renderer::Detail
