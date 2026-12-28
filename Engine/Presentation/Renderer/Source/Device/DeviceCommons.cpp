/**************************************************************************/
/*  rendering_device_commons.cpp                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device_commons.cpp;
// rewritten in Runic types.
// The format queries and name tables of the render device (RenderDeviceTypes.hpp), one to one.

#include "RenderDeviceTypes.hpp"

#include "Log.hpp"

#include <algorithm>
#include <array>

namespace Runic::Renderer {

namespace {

// Bytes of a pixel, a block or a vertex attribute, as Godot's tables give them.
constexpr std::uint32_t kNotAVertexFormat = 0;
constexpr std::uint32_t kOneByte = 1;
constexpr std::uint32_t kTwoBytes = 2;
constexpr std::uint32_t kThreeBytes = 3;
constexpr std::uint32_t kFourBytes = 4;
constexpr std::uint32_t kFiveBytes = 5; // Godot's value for D32_SFLOAT_S8_UINT, marked "// ?" there
constexpr std::uint32_t kSixBytes = 6;
constexpr std::uint32_t kEightBytes = 8;
constexpr std::uint32_t kTwelveBytes = 12;
constexpr std::uint32_t kSixteenBytes = 16;
constexpr std::uint32_t kTwentyFourBytes = 24;
constexpr std::uint32_t kThirtyTwoBytes = 32;

// A compressed format's block side, in pixels.
constexpr std::uint32_t kBlockOnePixel = 1;
constexpr std::uint32_t kBlockFourPixels = 4;
constexpr std::uint32_t kBlockSixPixels = 6;
constexpr std::uint32_t kBlockEightPixels = 8;

// How get_compressed_image_format_pixels_shifted scales: half a byte per unit (shift 1), a quarter
// (shift 2), and ASTC 6x6's 4/9.
constexpr std::uint32_t kHalfByteShift = 1;
constexpr std::uint32_t kQuarterByteShift = 2;
constexpr std::uint32_t kAstc6x6Numerator = 4;
constexpr std::uint32_t kAstc6x6Denominator = 9;

// The smallest mipmap side and depth (get_image_required_mipmaps and get_image_format_required_size).
constexpr std::uint32_t kSmallestMipmapSide = 1;

constexpr std::array<const char *, kDataFormatCount> kFormatNames = {
    "R4G4_Unorm_Pack8",
    "R4G4B4A4_Unorm_Pack16",
    "B4G4R4A4_Unorm_Pack16",
    "R5G6B5_Unorm_Pack16",
    "B5G6R5_Unorm_Pack16",
    "R5G5B5A1_Unorm_Pack16",
    "B5G5R5A1_Unorm_Pack16",
    "A1R5G5B5_Unorm_Pack16",
    "R8_Unorm",
    "R8_Snorm",
    "R8_Uscaled",
    "R8_Sscaled",
    "R8_Uint",
    "R8_Sint",
    "R8_Srgb",
    "R8G8_Unorm",
    "R8G8_Snorm",
    "R8G8_Uscaled",
    "R8G8_Sscaled",
    "R8G8_Uint",
    "R8G8_Sint",
    "R8G8_Srgb",
    "R8G8B8_Unorm",
    "R8G8B8_Snorm",
    "R8G8B8_Uscaled",
    "R8G8B8_Sscaled",
    "R8G8B8_Uint",
    "R8G8B8_Sint",
    "R8G8B8_Srgb",
    "B8G8R8_Unorm",
    "B8G8R8_Snorm",
    "B8G8R8_Uscaled",
    "B8G8R8_Sscaled",
    "B8G8R8_Uint",
    "B8G8R8_Sint",
    "B8G8R8_Srgb",
    "R8G8B8A8_Unorm",
    "R8G8B8A8_Snorm",
    "R8G8B8A8_Uscaled",
    "R8G8B8A8_Sscaled",
    "R8G8B8A8_Uint",
    "R8G8B8A8_Sint",
    "R8G8B8A8_Srgb",
    "B8G8R8A8_Unorm",
    "B8G8R8A8_Snorm",
    "B8G8R8A8_Uscaled",
    "B8G8R8A8_Sscaled",
    "B8G8R8A8_Uint",
    "B8G8R8A8_Sint",
    "B8G8R8A8_Srgb",
    "A8B8G8R8_Unorm_Pack32",
    "A8B8G8R8_Snorm_Pack32",
    "A8B8G8R8_Uscaled_Pack32",
    "A8B8G8R8_Sscaled_Pack32",
    "A8B8G8R8_Uint_Pack32",
    "A8B8G8R8_Sint_Pack32",
    "A8B8G8R8_Srgb_Pack32",
    "A2R10G10B10_Unorm_Pack32",
    "A2R10G10B10_Snorm_Pack32",
    "A2R10G10B10_Uscaled_Pack32",
    "A2R10G10B10_Sscaled_Pack32",
    "A2R10G10B10_Uint_Pack32",
    "A2R10G10B10_Sint_Pack32",
    "A2B10G10R10_Unorm_Pack32",
    "A2B10G10R10_Snorm_Pack32",
    "A2B10G10R10_Uscaled_Pack32",
    "A2B10G10R10_Sscaled_Pack32",
    "A2B10G10R10_Uint_Pack32",
    "A2B10G10R10_Sint_Pack32",
    "R16_Unorm",
    "R16_Snorm",
    "R16_Uscaled",
    "R16_Sscaled",
    "R16_Uint",
    "R16_Sint",
    "R16_Sfloat",
    "R16G16_Unorm",
    "R16G16_Snorm",
    "R16G16_Uscaled",
    "R16G16_Sscaled",
    "R16G16_Uint",
    "R16G16_Sint",
    "R16G16_Sfloat",
    "R16G16B16_Unorm",
    "R16G16B16_Snorm",
    "R16G16B16_Uscaled",
    "R16G16B16_Sscaled",
    "R16G16B16_Uint",
    "R16G16B16_Sint",
    "R16G16B16_Sfloat",
    "R16G16B16A16_Unorm",
    "R16G16B16A16_Snorm",
    "R16G16B16A16_Uscaled",
    "R16G16B16A16_Sscaled",
    "R16G16B16A16_Uint",
    "R16G16B16A16_Sint",
    "R16G16B16A16_Sfloat",
    "R32_Uint",
    "R32_Sint",
    "R32_Sfloat",
    "R32G32_Uint",
    "R32G32_Sint",
    "R32G32_Sfloat",
    "R32G32B32_Uint",
    "R32G32B32_Sint",
    "R32G32B32_Sfloat",
    "R32G32B32A32_Uint",
    "R32G32B32A32_Sint",
    "R32G32B32A32_Sfloat",
    "R64_Uint",
    "R64_Sint",
    "R64_Sfloat",
    "R64G64_Uint",
    "R64G64_Sint",
    "R64G64_Sfloat",
    "R64G64B64_Uint",
    "R64G64B64_Sint",
    "R64G64B64_Sfloat",
    "R64G64B64A64_Uint",
    "R64G64B64A64_Sint",
    "R64G64B64A64_Sfloat",
    "B10G11R11_Ufloat_Pack32",
    "E5B9G9R9_Ufloat_Pack32",
    "D16_Unorm",
    "X8_D24_Unorm_Pack32",
    "D32_Sfloat",
    "S8_Uint",
    "D16_Unorm_S8_Uint",
    "D24_Unorm_S8_Uint",
    "D32_Sfloat_S8_Uint",
    "Bc1_Rgb_Unorm_Block",
    "Bc1_Rgb_Srgb_Block",
    "Bc1_Rgba_Unorm_Block",
    "Bc1_Rgba_Srgb_Block",
    "Bc2_Unorm_Block",
    "Bc2_Srgb_Block",
    "Bc3_Unorm_Block",
    "Bc3_Srgb_Block",
    "Bc4_Unorm_Block",
    "Bc4_Snorm_Block",
    "Bc5_Unorm_Block",
    "Bc5_Snorm_Block",
    "Bc6H_Ufloat_Block",
    "Bc6H_Sfloat_Block",
    "Bc7_Unorm_Block",
    "Bc7_Srgb_Block",
    "Etc2_R8G8B8_Unorm_Block",
    "Etc2_R8G8B8_Srgb_Block",
    "Etc2_R8G8B8A1_Unorm_Block",
    "Etc2_R8G8B8A1_Srgb_Block",
    "Etc2_R8G8B8A8_Unorm_Block",
    "Etc2_R8G8B8A8_Srgb_Block",
    "Eac_R11_Unorm_Block",
    "Eac_R11_Snorm_Block",
    "Eac_R11G11_Unorm_Block",
    "Eac_R11G11_Snorm_Block",
    "Astc_4X4_Unorm_Block",
    "Astc_4X4_Srgb_Block",
    "Astc_5X4_Unorm_Block",
    "Astc_5X4_Srgb_Block",
    "Astc_5X5_Unorm_Block",
    "Astc_5X5_Srgb_Block",
    "Astc_6X5_Unorm_Block",
    "Astc_6X5_Srgb_Block",
    "Astc_6X6_Unorm_Block",
    "Astc_6X6_Srgb_Block",
    "Astc_8X5_Unorm_Block",
    "Astc_8X5_Srgb_Block",
    "Astc_8X6_Unorm_Block",
    "Astc_8X6_Srgb_Block",
    "Astc_8X8_Unorm_Block",
    "Astc_8X8_Srgb_Block",
    "Astc_10X5_Unorm_Block",
    "Astc_10X5_Srgb_Block",
    "Astc_10X6_Unorm_Block",
    "Astc_10X6_Srgb_Block",
    "Astc_10X8_Unorm_Block",
    "Astc_10X8_Srgb_Block",
    "Astc_10X10_Unorm_Block",
    "Astc_10X10_Srgb_Block",
    "Astc_12X10_Unorm_Block",
    "Astc_12X10_Srgb_Block",
    "Astc_12X12_Unorm_Block",
    "Astc_12X12_Srgb_Block",
    "G8B8G8R8_422_Unorm",
    "B8G8R8G8_422_Unorm",
    "G8_B8_R8_3Plane_420_Unorm",
    "G8_B8R8_2Plane_420_Unorm",
    "G8_B8_R8_3Plane_422_Unorm",
    "G8_B8R8_2Plane_422_Unorm",
    "G8_B8_R8_3Plane_444_Unorm",
    "R10X6_Unorm_Pack16",
    "R10X6G10X6_Unorm_2Pack16",
    "R10X6G10X6B10X6A10X6_Unorm_4Pack16",
    "G10X6B10X6G10X6R10X6_422_Unorm_4Pack16",
    "B10X6G10X6R10X6G10X6_422_Unorm_4Pack16",
    "G10X6_B10X6_R10X6_3Plane_420_Unorm_3Pack16",
    "G10X6_B10X6R10X6_2Plane_420_Unorm_3Pack16",
    "G10X6_B10X6_R10X6_3Plane_422_Unorm_3Pack16",
    "G10X6_B10X6R10X6_2Plane_422_Unorm_3Pack16",
    "G10X6_B10X6_R10X6_3Plane_444_Unorm_3Pack16",
    "R12X4_Unorm_Pack16",
    "R12X4G12X4_Unorm_2Pack16",
    "R12X4G12X4B12X4A12X4_Unorm_4Pack16",
    "G12X4B12X4G12X4R12X4_422_Unorm_4Pack16",
    "B12X4G12X4R12X4G12X4_422_Unorm_4Pack16",
    "G12X4_B12X4_R12X4_3Plane_420_Unorm_3Pack16",
    "G12X4_B12X4R12X4_2Plane_420_Unorm_3Pack16",
    "G12X4_B12X4_R12X4_3Plane_422_Unorm_3Pack16",
    "G12X4_B12X4R12X4_2Plane_422_Unorm_3Pack16",
    "G12X4_B12X4_R12X4_3Plane_444_Unorm_3Pack16",
    "G16B16G16R16_422_Unorm",
    "B16G16R16G16_422_Unorm",
    "G16_B16_R16_3Plane_420_Unorm",
    "G16_B16R16_2Plane_420_Unorm",
    "G16_B16_R16_3Plane_422_Unorm",
    "G16_B16R16_2Plane_422_Unorm",
    "G16_B16_R16_3Plane_444_Unorm",
    "Astc_4X4_Sfloat_Block",
    "Astc_5X4_Sfloat_Block",
    "Astc_5X5_Sfloat_Block",
    "Astc_6X5_Sfloat_Block",
    "Astc_6X6_Sfloat_Block",
    "Astc_8X5_Sfloat_Block",
    "Astc_8X6_Sfloat_Block",
    "Astc_8X8_Sfloat_Block",
    "Astc_10X5_Sfloat_Block",
    "Astc_10X6_Sfloat_Block",
    "Astc_10X8_Sfloat_Block",
    "Astc_10X10_Sfloat_Block",
    "Astc_12X10_Sfloat_Block",
    "Astc_12X12_Sfloat_Block",
};
constexpr const char *kUndefinedFormatName = "Undefined";

constexpr std::array<const char *, kTextureTypeCount> kTextureTypeNames = {
    "1D", "2D", "3D", "Cube", "1DArray", "2DArray", "CubeArray",
};

// Godot names the first five stages; its table leaves the ray tracing stages null, empty here.
constexpr const char *kUnnamedStage = "";
constexpr std::array<const char *, kShaderStageCount> kShaderStageNames = {
    "Vertex",      "Fragment",    "TesselationControl", "TesselationEvaluation", "Compute",
    kUnnamedStage, kUnnamedStage, kUnnamedStage,        kUnnamedStage,           kUnnamedStage,
};

constexpr std::array<std::uint32_t, kTextureSamplesCount> kTextureSamplesCounts = {1, 2, 4, 8, 16, 32, 64};

const std::array<Math::Vec4, kSamplerBorderColorCount> kSamplerBorderColorValues = {
    Math::Vec4(0.0f, 0.0f, 0.0f, 0.0f), Math::Vec4(0.0f, 0.0f, 0.0f, 0.0f), Math::Vec4(0.0f, 0.0f, 0.0f, 1.0f),
    Math::Vec4(0.0f, 0.0f, 0.0f, 1.0f), Math::Vec4(1.0f, 1.0f, 1.0f, 1.0f), Math::Vec4(1.0f, 1.0f, 1.0f, 1.0f),
};

void ReportUnhandledFormat(DataFormat format) {
    RUNIC_LOG_ERROR("RUNIC: renderer: format {} not handled, bug", FormatName(format));
}

} // namespace

const char *FormatName(DataFormat format) {
    const auto index = static_cast<std::size_t>(format);
    return index < kDataFormatCount ? kFormatNames[index] : kUndefinedFormatName;
}

const char *TextureTypeName(TextureType type) { return kTextureTypeNames[static_cast<std::size_t>(type)]; }

const char *ShaderStageName(ShaderStage stage) { return kShaderStageNames[static_cast<std::size_t>(stage)]; }

std::uint32_t TextureSamplesCount(TextureSamples samples) {
    return kTextureSamplesCounts[static_cast<std::size_t>(samples)];
}

Math::Vec4 SamplerBorderColorValue(SamplerBorderColor color) {
    return kSamplerBorderColorValues[static_cast<std::size_t>(color)];
}

std::uint32_t FormatPixelSize(DataFormat format) {
    switch (format) {
    case DataFormat::R4G4UnormPack8:
        return kOneByte;
    case DataFormat::R4G4B4A4UnormPack16:
    case DataFormat::B4G4R4A4UnormPack16:
    case DataFormat::R5G6B5UnormPack16:
    case DataFormat::B5G6R5UnormPack16:
    case DataFormat::R5G5B5A1UnormPack16:
    case DataFormat::B5G5R5A1UnormPack16:
    case DataFormat::A1R5G5B5UnormPack16:
        return kTwoBytes;
    case DataFormat::R8Unorm:
    case DataFormat::R8Snorm:
    case DataFormat::R8Uscaled:
    case DataFormat::R8Sscaled:
    case DataFormat::R8Uint:
    case DataFormat::R8Sint:
    case DataFormat::R8Srgb:
        return kOneByte;
    case DataFormat::R8G8Unorm:
    case DataFormat::R8G8Snorm:
    case DataFormat::R8G8Uscaled:
    case DataFormat::R8G8Sscaled:
    case DataFormat::R8G8Uint:
    case DataFormat::R8G8Sint:
    case DataFormat::R8G8Srgb:
        return kTwoBytes;
    case DataFormat::R8G8B8Unorm:
    case DataFormat::R8G8B8Snorm:
    case DataFormat::R8G8B8Uscaled:
    case DataFormat::R8G8B8Sscaled:
    case DataFormat::R8G8B8Uint:
    case DataFormat::R8G8B8Sint:
    case DataFormat::R8G8B8Srgb:
    case DataFormat::B8G8R8Unorm:
    case DataFormat::B8G8R8Snorm:
    case DataFormat::B8G8R8Uscaled:
    case DataFormat::B8G8R8Sscaled:
    case DataFormat::B8G8R8Uint:
    case DataFormat::B8G8R8Sint:
    case DataFormat::B8G8R8Srgb:
        return kThreeBytes;
    case DataFormat::R8G8B8A8Unorm:
    case DataFormat::R8G8B8A8Snorm:
    case DataFormat::R8G8B8A8Uscaled:
    case DataFormat::R8G8B8A8Sscaled:
    case DataFormat::R8G8B8A8Uint:
    case DataFormat::R8G8B8A8Sint:
    case DataFormat::R8G8B8A8Srgb:
    case DataFormat::B8G8R8A8Unorm:
    case DataFormat::B8G8R8A8Snorm:
    case DataFormat::B8G8R8A8Uscaled:
    case DataFormat::B8G8R8A8Sscaled:
    case DataFormat::B8G8R8A8Uint:
    case DataFormat::B8G8R8A8Sint:
    case DataFormat::B8G8R8A8Srgb:
        return kFourBytes;
    case DataFormat::A8B8G8R8UnormPack32:
    case DataFormat::A8B8G8R8SnormPack32:
    case DataFormat::A8B8G8R8UscaledPack32:
    case DataFormat::A8B8G8R8SscaledPack32:
    case DataFormat::A8B8G8R8UintPack32:
    case DataFormat::A8B8G8R8SintPack32:
    case DataFormat::A8B8G8R8SrgbPack32:
    case DataFormat::A2R10G10B10UnormPack32:
    case DataFormat::A2R10G10B10SnormPack32:
    case DataFormat::A2R10G10B10UscaledPack32:
    case DataFormat::A2R10G10B10SscaledPack32:
    case DataFormat::A2R10G10B10UintPack32:
    case DataFormat::A2R10G10B10SintPack32:
    case DataFormat::A2B10G10R10UnormPack32:
    case DataFormat::A2B10G10R10SnormPack32:
    case DataFormat::A2B10G10R10UscaledPack32:
    case DataFormat::A2B10G10R10SscaledPack32:
    case DataFormat::A2B10G10R10UintPack32:
    case DataFormat::A2B10G10R10SintPack32:
        return kFourBytes;
    case DataFormat::R16Unorm:
    case DataFormat::R16Snorm:
    case DataFormat::R16Uscaled:
    case DataFormat::R16Sscaled:
    case DataFormat::R16Uint:
    case DataFormat::R16Sint:
    case DataFormat::R16Sfloat:
        return kTwoBytes;
    case DataFormat::R16G16Unorm:
    case DataFormat::R16G16Snorm:
    case DataFormat::R16G16Uscaled:
    case DataFormat::R16G16Sscaled:
    case DataFormat::R16G16Uint:
    case DataFormat::R16G16Sint:
    case DataFormat::R16G16Sfloat:
        return kFourBytes;
    case DataFormat::R16G16B16Unorm:
    case DataFormat::R16G16B16Snorm:
    case DataFormat::R16G16B16Uscaled:
    case DataFormat::R16G16B16Sscaled:
    case DataFormat::R16G16B16Uint:
    case DataFormat::R16G16B16Sint:
    case DataFormat::R16G16B16Sfloat:
        return kSixBytes;
    case DataFormat::R16G16B16A16Unorm:
    case DataFormat::R16G16B16A16Snorm:
    case DataFormat::R16G16B16A16Uscaled:
    case DataFormat::R16G16B16A16Sscaled:
    case DataFormat::R16G16B16A16Uint:
    case DataFormat::R16G16B16A16Sint:
    case DataFormat::R16G16B16A16Sfloat:
        return kEightBytes;
    case DataFormat::R32Uint:
    case DataFormat::R32Sint:
    case DataFormat::R32Sfloat:
        return kFourBytes;
    case DataFormat::R32G32Uint:
    case DataFormat::R32G32Sint:
    case DataFormat::R32G32Sfloat:
        return kEightBytes;
    case DataFormat::R32G32B32Uint:
    case DataFormat::R32G32B32Sint:
    case DataFormat::R32G32B32Sfloat:
        return kTwelveBytes;
    case DataFormat::R32G32B32A32Uint:
    case DataFormat::R32G32B32A32Sint:
    case DataFormat::R32G32B32A32Sfloat:
        return kSixteenBytes;
    case DataFormat::R64Uint:
    case DataFormat::R64Sint:
    case DataFormat::R64Sfloat:
        return kEightBytes;
    case DataFormat::R64G64Uint:
    case DataFormat::R64G64Sint:
    case DataFormat::R64G64Sfloat:
        return kSixteenBytes;
    case DataFormat::R64G64B64Uint:
    case DataFormat::R64G64B64Sint:
    case DataFormat::R64G64B64Sfloat:
        return kTwentyFourBytes;
    case DataFormat::R64G64B64A64Uint:
    case DataFormat::R64G64B64A64Sint:
    case DataFormat::R64G64B64A64Sfloat:
        return kThirtyTwoBytes;
    case DataFormat::B10G11R11UfloatPack32:
    case DataFormat::E5B9G9R9UfloatPack32:
        return kFourBytes;
    case DataFormat::D16Unorm:
        return kTwoBytes;
    case DataFormat::X8D24UnormPack32:
        return kFourBytes;
    case DataFormat::D32Sfloat:
        return kFourBytes;
    case DataFormat::S8Uint:
        return kOneByte;
    case DataFormat::D16UnormS8Uint:
        return kFourBytes;
    case DataFormat::D24UnormS8Uint:
        return kFourBytes;
    case DataFormat::D32SfloatS8Uint:
        return kFiveBytes; // ?
    case DataFormat::Bc1RgbUnormBlock:
    case DataFormat::Bc1RgbSrgbBlock:
    case DataFormat::Bc1RgbaUnormBlock:
    case DataFormat::Bc1RgbaSrgbBlock:
    case DataFormat::Bc2UnormBlock:
    case DataFormat::Bc2SrgbBlock:
    case DataFormat::Bc3UnormBlock:
    case DataFormat::Bc3SrgbBlock:
    case DataFormat::Bc4UnormBlock:
    case DataFormat::Bc4SnormBlock:
    case DataFormat::Bc5UnormBlock:
    case DataFormat::Bc5SnormBlock:
    case DataFormat::Bc6hUfloatBlock:
    case DataFormat::Bc6hSfloatBlock:
    case DataFormat::Bc7UnormBlock:
    case DataFormat::Bc7SrgbBlock:
        return kOneByte;
    case DataFormat::Etc2R8G8B8UnormBlock:
    case DataFormat::Etc2R8G8B8SrgbBlock:
    case DataFormat::Etc2R8G8B8A1UnormBlock:
    case DataFormat::Etc2R8G8B8A1SrgbBlock:
    case DataFormat::Etc2R8G8B8A8UnormBlock:
    case DataFormat::Etc2R8G8B8A8SrgbBlock:
        return kOneByte;
    case DataFormat::EacR11UnormBlock:
    case DataFormat::EacR11SnormBlock:
    case DataFormat::EacR11G11UnormBlock:
    case DataFormat::EacR11G11SnormBlock:
        return kOneByte;
    case DataFormat::Astc4x4UnormBlock:
    case DataFormat::Astc4x4SrgbBlock:
    case DataFormat::Astc5x4UnormBlock:
    case DataFormat::Astc5x4SrgbBlock:
    case DataFormat::Astc5x5UnormBlock:
    case DataFormat::Astc5x5SrgbBlock:
    case DataFormat::Astc6x5UnormBlock:
    case DataFormat::Astc6x5SrgbBlock:
    case DataFormat::Astc6x6UnormBlock:
    case DataFormat::Astc6x6SrgbBlock:
    case DataFormat::Astc8x5UnormBlock:
    case DataFormat::Astc8x5SrgbBlock:
    case DataFormat::Astc8x6UnormBlock:
    case DataFormat::Astc8x6SrgbBlock:
    case DataFormat::Astc8x8UnormBlock:
    case DataFormat::Astc8x8SrgbBlock:
    case DataFormat::Astc10x5UnormBlock:
    case DataFormat::Astc10x5SrgbBlock:
    case DataFormat::Astc10x6UnormBlock:
    case DataFormat::Astc10x6SrgbBlock:
    case DataFormat::Astc10x8UnormBlock:
    case DataFormat::Astc10x8SrgbBlock:
    case DataFormat::Astc10x10UnormBlock:
    case DataFormat::Astc10x10SrgbBlock:
    case DataFormat::Astc12x10UnormBlock:
    case DataFormat::Astc12x10SrgbBlock:
    case DataFormat::Astc12x12UnormBlock:
    case DataFormat::Astc12x12SrgbBlock:
    case DataFormat::Astc4x4SfloatBlock:
    case DataFormat::Astc5x4SfloatBlock:
    case DataFormat::Astc5x5SfloatBlock:
    case DataFormat::Astc6x5SfloatBlock:
    case DataFormat::Astc6x6SfloatBlock:
    case DataFormat::Astc8x5SfloatBlock:
    case DataFormat::Astc8x6SfloatBlock:
    case DataFormat::Astc8x8SfloatBlock:
    case DataFormat::Astc10x5SfloatBlock:
    case DataFormat::Astc10x6SfloatBlock:
    case DataFormat::Astc10x8SfloatBlock:
    case DataFormat::Astc10x10SfloatBlock:
    case DataFormat::Astc12x10SfloatBlock:
    case DataFormat::Astc12x12SfloatBlock:
        return kOneByte;
    case DataFormat::G8B8G8R8422Unorm:
    case DataFormat::B8G8R8G8422Unorm:
        return kFourBytes;
    case DataFormat::G8B8R83Plane420Unorm:
    case DataFormat::G8B8R82Plane420Unorm:
    case DataFormat::G8B8R83Plane422Unorm:
    case DataFormat::G8B8R82Plane422Unorm:
    case DataFormat::G8B8R83Plane444Unorm:
        return kFourBytes;
    case DataFormat::R10X6UnormPack16:
    case DataFormat::R10X6G10X6Unorm2Pack16:
    case DataFormat::R10X6G10X6B10X6A10X6Unorm4Pack16:
    case DataFormat::G10X6B10X6G10X6R10X6422Unorm4Pack16:
    case DataFormat::B10X6G10X6R10X6G10X6422Unorm4Pack16:
    case DataFormat::G10X6B10X6R10X63Plane420Unorm3Pack16:
    case DataFormat::G10X6B10X6R10X62Plane420Unorm3Pack16:
    case DataFormat::G10X6B10X6R10X63Plane422Unorm3Pack16:
    case DataFormat::G10X6B10X6R10X62Plane422Unorm3Pack16:
    case DataFormat::G10X6B10X6R10X63Plane444Unorm3Pack16:
    case DataFormat::R12X4UnormPack16:
    case DataFormat::R12X4G12X4Unorm2Pack16:
    case DataFormat::R12X4G12X4B12X4A12X4Unorm4Pack16:
    case DataFormat::G12X4B12X4G12X4R12X4422Unorm4Pack16:
    case DataFormat::B12X4G12X4R12X4G12X4422Unorm4Pack16:
    case DataFormat::G12X4B12X4R12X43Plane420Unorm3Pack16:
    case DataFormat::G12X4B12X4R12X42Plane420Unorm3Pack16:
    case DataFormat::G12X4B12X4R12X43Plane422Unorm3Pack16:
    case DataFormat::G12X4B12X4R12X42Plane422Unorm3Pack16:
    case DataFormat::G12X4B12X4R12X43Plane444Unorm3Pack16:
        return kTwoBytes;
    case DataFormat::G16B16G16R16422Unorm:
    case DataFormat::B16G16R16G16422Unorm:
    case DataFormat::G16B16R163Plane420Unorm:
    case DataFormat::G16B16R162Plane420Unorm:
    case DataFormat::G16B16R163Plane422Unorm:
    case DataFormat::G16B16R162Plane422Unorm:
    case DataFormat::G16B16R163Plane444Unorm:
        return kEightBytes;
    default: {
        ReportUnhandledFormat(format);
    }
    }

    return kOneByte;

    return kOneByte;
}

// https://www.khronos.org/registry/DataFormat/specs/1.1/dataformat.1.1.pdf
void FormatBlockDimensions(DataFormat format, std::uint32_t &width, std::uint32_t &height) {
    switch (format) {
    case DataFormat::Bc1RgbUnormBlock:
    case DataFormat::Bc1RgbSrgbBlock:
    case DataFormat::Bc1RgbaUnormBlock:
    case DataFormat::Bc1RgbaSrgbBlock:
    case DataFormat::Bc2UnormBlock:
    case DataFormat::Bc2SrgbBlock:
    case DataFormat::Bc3UnormBlock:
    case DataFormat::Bc3SrgbBlock:
    case DataFormat::Bc4UnormBlock:
    case DataFormat::Bc4SnormBlock:
    case DataFormat::Bc5UnormBlock:
    case DataFormat::Bc5SnormBlock:
    case DataFormat::Bc6hUfloatBlock:
    case DataFormat::Bc6hSfloatBlock:
    case DataFormat::Bc7UnormBlock:
    case DataFormat::Bc7SrgbBlock:
    case DataFormat::Etc2R8G8B8UnormBlock:
    case DataFormat::Etc2R8G8B8SrgbBlock:
    case DataFormat::Etc2R8G8B8A1UnormBlock:
    case DataFormat::Etc2R8G8B8A1SrgbBlock:
    case DataFormat::Etc2R8G8B8A8UnormBlock:
    case DataFormat::Etc2R8G8B8A8SrgbBlock:
    case DataFormat::EacR11UnormBlock:
    case DataFormat::EacR11SnormBlock:
    case DataFormat::EacR11G11UnormBlock:
    case DataFormat::EacR11G11SnormBlock:
    case DataFormat::Astc4x4UnormBlock: // Again, not sure about astc.
    case DataFormat::Astc4x4SrgbBlock:
    case DataFormat::Astc4x4SfloatBlock: {
        width = kBlockFourPixels;
        height = kBlockFourPixels;
    } break;
    case DataFormat::Astc6x6UnormBlock:
    case DataFormat::Astc6x6SrgbBlock:
    case DataFormat::Astc6x6SfloatBlock: {
        width = kBlockSixPixels;
        height = kBlockSixPixels;
    } break;
    case DataFormat::Astc5x4UnormBlock: // Unsupported
    case DataFormat::Astc5x4SrgbBlock:
    case DataFormat::Astc5x4SfloatBlock:
    case DataFormat::Astc5x5UnormBlock:
    case DataFormat::Astc5x5SrgbBlock:
    case DataFormat::Astc5x5SfloatBlock:
    case DataFormat::Astc6x5UnormBlock:
    case DataFormat::Astc6x5SrgbBlock:
    case DataFormat::Astc6x5SfloatBlock:
    case DataFormat::Astc8x5UnormBlock:
    case DataFormat::Astc8x5SrgbBlock:
    case DataFormat::Astc8x5SfloatBlock:
    case DataFormat::Astc8x6UnormBlock:
    case DataFormat::Astc8x6SrgbBlock:
    case DataFormat::Astc8x6SfloatBlock: {
        width = kBlockFourPixels;
        height = kBlockFourPixels;
    } break;
    case DataFormat::Astc8x8UnormBlock:
    case DataFormat::Astc8x8SrgbBlock:
    case DataFormat::Astc8x8SfloatBlock: {
        width = kBlockEightPixels;
        height = kBlockEightPixels;
    } break;
    case DataFormat::Astc10x5UnormBlock: // Unsupported
    case DataFormat::Astc10x5SrgbBlock:
    case DataFormat::Astc10x5SfloatBlock:
    case DataFormat::Astc10x6UnormBlock:
    case DataFormat::Astc10x6SrgbBlock:
    case DataFormat::Astc10x6SfloatBlock:
    case DataFormat::Astc10x8UnormBlock:
    case DataFormat::Astc10x8SrgbBlock:
    case DataFormat::Astc10x8SfloatBlock:
    case DataFormat::Astc10x10UnormBlock:
    case DataFormat::Astc10x10SrgbBlock:
    case DataFormat::Astc10x10SfloatBlock:
    case DataFormat::Astc12x10UnormBlock:
    case DataFormat::Astc12x10SrgbBlock:
    case DataFormat::Astc12x10SfloatBlock:
    case DataFormat::Astc12x12UnormBlock:
    case DataFormat::Astc12x12SrgbBlock:
    case DataFormat::Astc12x12SfloatBlock:
        width = kBlockFourPixels;
        height = kBlockFourPixels;
        return;
    default: {
        width = kBlockOnePixel;
        height = kBlockOnePixel;
    }
    }
}

std::uint32_t FormatBlockByteSize(DataFormat format) {
    switch (format) {
    case DataFormat::Bc1RgbUnormBlock:
    case DataFormat::Bc1RgbSrgbBlock:
    case DataFormat::Bc1RgbaUnormBlock:
    case DataFormat::Bc1RgbaSrgbBlock:
        return kEightBytes;
    case DataFormat::Bc2UnormBlock:
    case DataFormat::Bc2SrgbBlock:
        return kSixteenBytes;
    case DataFormat::Bc3UnormBlock:
    case DataFormat::Bc3SrgbBlock:
        return kSixteenBytes;
    case DataFormat::Bc4UnormBlock:
    case DataFormat::Bc4SnormBlock:
        return kEightBytes;
    case DataFormat::Bc5UnormBlock:
    case DataFormat::Bc5SnormBlock:
        return kSixteenBytes;
    case DataFormat::Bc6hUfloatBlock:
    case DataFormat::Bc6hSfloatBlock:
        return kSixteenBytes;
    case DataFormat::Bc7UnormBlock:
    case DataFormat::Bc7SrgbBlock:
        return kSixteenBytes;
    case DataFormat::Etc2R8G8B8UnormBlock:
    case DataFormat::Etc2R8G8B8SrgbBlock:
        return kEightBytes;
    case DataFormat::Etc2R8G8B8A1UnormBlock:
    case DataFormat::Etc2R8G8B8A1SrgbBlock:
        return kEightBytes;
    case DataFormat::Etc2R8G8B8A8UnormBlock:
    case DataFormat::Etc2R8G8B8A8SrgbBlock:
        return kSixteenBytes;
    case DataFormat::EacR11UnormBlock:
    case DataFormat::EacR11SnormBlock:
        return kEightBytes;
    case DataFormat::EacR11G11UnormBlock:
    case DataFormat::EacR11G11SnormBlock:
        return kSixteenBytes;
    case DataFormat::Astc4x4UnormBlock: // Again, not sure about astc.
    case DataFormat::Astc4x4SrgbBlock:
    case DataFormat::Astc4x4SfloatBlock:
    case DataFormat::Astc5x4UnormBlock:
    case DataFormat::Astc5x4SrgbBlock:
    case DataFormat::Astc5x4SfloatBlock:
    case DataFormat::Astc5x5UnormBlock:
    case DataFormat::Astc5x5SrgbBlock:
    case DataFormat::Astc5x5SfloatBlock:
    case DataFormat::Astc6x5UnormBlock:
    case DataFormat::Astc6x5SrgbBlock:
    case DataFormat::Astc6x5SfloatBlock:
    case DataFormat::Astc6x6UnormBlock:
    case DataFormat::Astc6x6SrgbBlock:
    case DataFormat::Astc6x6SfloatBlock:
    case DataFormat::Astc8x5UnormBlock:
    case DataFormat::Astc8x5SrgbBlock:
    case DataFormat::Astc8x5SfloatBlock:
    case DataFormat::Astc8x6UnormBlock:
    case DataFormat::Astc8x6SrgbBlock:
    case DataFormat::Astc8x6SfloatBlock:
    case DataFormat::Astc8x8UnormBlock:
    case DataFormat::Astc8x8SrgbBlock:
    case DataFormat::Astc8x8SfloatBlock:
    case DataFormat::Astc10x5UnormBlock:
    case DataFormat::Astc10x5SrgbBlock:
    case DataFormat::Astc10x5SfloatBlock:
    case DataFormat::Astc10x6UnormBlock:
    case DataFormat::Astc10x6SrgbBlock:
    case DataFormat::Astc10x6SfloatBlock:
    case DataFormat::Astc10x8UnormBlock:
    case DataFormat::Astc10x8SrgbBlock:
    case DataFormat::Astc10x8SfloatBlock:
    case DataFormat::Astc10x10UnormBlock:
    case DataFormat::Astc10x10SrgbBlock:
    case DataFormat::Astc10x10SfloatBlock:
    case DataFormat::Astc12x10UnormBlock:
    case DataFormat::Astc12x10SrgbBlock:
    case DataFormat::Astc12x10SfloatBlock:
    case DataFormat::Astc12x12UnormBlock:
    case DataFormat::Astc12x12SrgbBlock:
    case DataFormat::Astc12x12SfloatBlock:
        return kSixteenBytes;
    default:
        break;
    }
    return kOneByte;
}

std::uint32_t FormatPixelsShifted(DataFormat format, std::uint32_t pixels) {
    switch (format) {
    case DataFormat::Bc1RgbUnormBlock: // These formats are half byte size, so rshift is 1.
    case DataFormat::Bc1RgbSrgbBlock:
    case DataFormat::Bc1RgbaUnormBlock:
    case DataFormat::Bc1RgbaSrgbBlock:
    case DataFormat::Bc4UnormBlock:
    case DataFormat::Bc4SnormBlock:
    case DataFormat::Etc2R8G8B8UnormBlock:
    case DataFormat::Etc2R8G8B8SrgbBlock:
    case DataFormat::Etc2R8G8B8A1UnormBlock:
    case DataFormat::Etc2R8G8B8A1SrgbBlock:
    case DataFormat::EacR11UnormBlock:
    case DataFormat::EacR11SnormBlock:
        return (pixels >> kHalfByteShift);
    case DataFormat::Astc6x6SrgbBlock:
    case DataFormat::Astc6x6UnormBlock:
    case DataFormat::Astc6x6SfloatBlock:
        return (pixels * kAstc6x6Numerator) / kAstc6x6Denominator;
    case DataFormat::Astc8x8SrgbBlock:
    case DataFormat::Astc8x8UnormBlock:
    case DataFormat::Astc8x8SfloatBlock:
        return (pixels >> kQuarterByteShift);
    default:
        return pixels;
    }
}

std::uint32_t ImageFormatRequiredSize(DataFormat format, std::uint32_t width, std::uint32_t height, std::uint32_t depth,
                                      std::uint32_t mipmaps, std::uint32_t *blockWidth, std::uint32_t *blockHeight,
                                      std::uint32_t *lastDepth) {
    if (mipmaps == 0) {
        RUNIC_LOG_ERROR("RUNIC: renderer: a texture size asked for no mipmap");
        return 0;
    }
    std::uint32_t w = width;
    std::uint32_t h = height;
    std::uint32_t d = depth;

    std::uint32_t size = 0;

    const std::uint32_t pixelSize = FormatPixelSize(format);
    std::uint32_t blockw = 0;
    std::uint32_t blockh = 0;
    FormatBlockDimensions(format, blockw, blockh);

    for (std::uint32_t i = 0; i < mipmaps; i++) {
        // Godot's STEPIFY: rounded up to whole blocks.
        const std::uint32_t bw = ((w + (blockw - 1)) / blockw) * blockw;
        const std::uint32_t bh = ((h + (blockh - 1)) / blockh) * blockh;

        std::uint32_t s = bw * bh;

        s *= pixelSize;
        s = FormatPixelsShifted(format, s);
        size += s * d;
        if (blockWidth) {
            *blockWidth = bw;
        }
        if (blockHeight) {
            *blockHeight = bh;
        }
        if (lastDepth) {
            *lastDepth = d;
        }
        w = std::max(blockw, w >> 1);
        h = std::max(blockh, h >> 1);
        d = std::max(kSmallestMipmapSide, d >> 1);
    }

    return size;
}

std::uint32_t ImageRequiredMipmaps(std::uint32_t width, std::uint32_t height, std::uint32_t depth) {
    // Formats and block size don't really matter here since they can all go down to 1px (even if block is larger).
    std::uint32_t w = width;
    std::uint32_t h = height;
    std::uint32_t d = depth;

    std::uint32_t mipmaps = 1;

    while (true) {
        if (w == kSmallestMipmapSide && h == kSmallestMipmapSide && d == kSmallestMipmapSide) {
            break;
        }

        w = std::max(kSmallestMipmapSide, w >> 1);
        h = std::max(kSmallestMipmapSide, h >> 1);
        d = std::max(kSmallestMipmapSide, d >> 1);

        mipmaps++;
    }

    return mipmaps;
}

bool FormatHasDepth(DataFormat format) {
    switch (format) {
    case DataFormat::D16Unorm:
    case DataFormat::X8D24UnormPack32:
    case DataFormat::D32Sfloat:
    case DataFormat::D16UnormS8Uint:
    case DataFormat::D24UnormS8Uint:
    case DataFormat::D32SfloatS8Uint:
        return true;
    default:
        break;
    }
    return false;
}

bool FormatHasStencil(DataFormat format) {
    switch (format) {
    case DataFormat::S8Uint:
    case DataFormat::D16UnormS8Uint:
    case DataFormat::D24UnormS8Uint:
    case DataFormat::D32SfloatS8Uint: {
        return true;
    }
    default:
        break;
    }
    return false;
}

std::uint32_t FormatPlaneCount(DataFormat format) {
    constexpr std::uint32_t kOnePlane = 1;
    constexpr std::uint32_t kDepthAndStencilPlanes = 2;
    std::uint32_t planes = kOnePlane;
    switch (format) {
    case DataFormat::D16UnormS8Uint:
    case DataFormat::D24UnormS8Uint:
    case DataFormat::D32SfloatS8Uint: {
        planes = kDepthAndStencilPlanes;
        break;
    }
    default:
        break;
    }
    return planes; // never more than kMaxImageFormatPlanes
}

std::uint32_t FormatVertexSize(DataFormat format) {
    switch (format) {
    case DataFormat::R8Unorm:
    case DataFormat::R8Snorm:
    case DataFormat::R8Uint:
    case DataFormat::R8Sint:
    case DataFormat::R8G8Unorm:
    case DataFormat::R8G8Snorm:
    case DataFormat::R8G8Uint:
    case DataFormat::R8G8Sint:
    case DataFormat::R8G8B8Unorm:
    case DataFormat::R8G8B8Snorm:
    case DataFormat::R8G8B8Uint:
    case DataFormat::R8G8B8Sint:
    case DataFormat::B8G8R8Unorm:
    case DataFormat::B8G8R8Snorm:
    case DataFormat::B8G8R8Uint:
    case DataFormat::B8G8R8Sint:
    case DataFormat::R8G8B8A8Unorm:
    case DataFormat::R8G8B8A8Snorm:
    case DataFormat::R8G8B8A8Uint:
    case DataFormat::R8G8B8A8Sint:
    case DataFormat::B8G8R8A8Unorm:
    case DataFormat::B8G8R8A8Snorm:
    case DataFormat::B8G8R8A8Uint:
    case DataFormat::B8G8R8A8Sint:
    case DataFormat::A2B10G10R10UnormPack32:
        return kFourBytes;
    case DataFormat::R16Unorm:
    case DataFormat::R16Snorm:
    case DataFormat::R16Uint:
    case DataFormat::R16Sint:
    case DataFormat::R16Sfloat:
        return kFourBytes;
    case DataFormat::R16G16Unorm:
    case DataFormat::R16G16Snorm:
    case DataFormat::R16G16Uint:
    case DataFormat::R16G16Sint:
    case DataFormat::R16G16Sfloat:
        return kFourBytes;
    case DataFormat::R16G16B16Unorm:
    case DataFormat::R16G16B16Snorm:
    case DataFormat::R16G16B16Uint:
    case DataFormat::R16G16B16Sint:
    case DataFormat::R16G16B16Sfloat:
        return kEightBytes;
    case DataFormat::R16G16B16A16Unorm:
    case DataFormat::R16G16B16A16Snorm:
    case DataFormat::R16G16B16A16Uint:
    case DataFormat::R16G16B16A16Sint:
    case DataFormat::R16G16B16A16Sfloat:
        return kEightBytes;
    case DataFormat::R32Uint:
    case DataFormat::R32Sint:
    case DataFormat::R32Sfloat:
        return kFourBytes;
    case DataFormat::R32G32Uint:
    case DataFormat::R32G32Sint:
    case DataFormat::R32G32Sfloat:
        return kEightBytes;
    case DataFormat::R32G32B32Uint:
    case DataFormat::R32G32B32Sint:
    case DataFormat::R32G32B32Sfloat:
        return kTwelveBytes;
    case DataFormat::R32G32B32A32Uint:
    case DataFormat::R32G32B32A32Sint:
    case DataFormat::R32G32B32A32Sfloat:
        return kSixteenBytes;
    case DataFormat::R64Uint:
    case DataFormat::R64Sint:
    case DataFormat::R64Sfloat:
        return kEightBytes;
    case DataFormat::R64G64Uint:
    case DataFormat::R64G64Sint:
    case DataFormat::R64G64Sfloat:
        return kSixteenBytes;
    case DataFormat::R64G64B64Uint:
    case DataFormat::R64G64B64Sint:
    case DataFormat::R64G64B64Sfloat:
        return kTwentyFourBytes;
    case DataFormat::R64G64B64A64Uint:
    case DataFormat::R64G64B64A64Sint:
    case DataFormat::R64G64B64A64Sfloat:
        return kThirtyTwoBytes;
    default:
        return kNotAVertexFormat;
    }
}

PipelineColorBlendState PipelineColorBlendState::CreateDisabled(std::uint32_t attachmentCount) {
    PipelineColorBlendState bs;
    for (std::uint32_t i = 0; i < attachmentCount; i++) {
        bs.attachments.push_back(Attachment());
    }
    return bs;
}

PipelineColorBlendState PipelineColorBlendState::CreateBlend(std::uint32_t attachmentCount) {
    PipelineColorBlendState bs;
    for (std::uint32_t i = 0; i < attachmentCount; i++) {
        Attachment ba;
        ba.enableBlend = true;
        ba.srcColorBlendFactor = BlendFactor::SrcAlpha;
        ba.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        ba.srcAlphaBlendFactor = BlendFactor::SrcAlpha;
        ba.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;

        bs.attachments.push_back(ba);
    }
    return bs;
}

} // namespace Runic::Renderer
