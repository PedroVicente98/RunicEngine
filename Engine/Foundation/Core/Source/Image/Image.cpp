/**************************************************************************/
/*  image.cpp                                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/io/image.cpp; rewritten in Runic types.
// IMP-1: Godot's Image, the part an import needs — the format table, the levels, conversion, mipmaps, detection and
// the texture import's fixes; IMP-3 brought it to 4.8 (ASTC 6x6, the alpha-test coverage of mipmaps, the sRGB curve on
// half floats, nearest rounding of the packed formats). Resizing is in ImageResize.cpp, compression in
// ImageCompress.cpp.

#include "Image.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#include "HalfFloat.hpp"
#include "ImageDetail.hpp"
#include "Log.hpp"

namespace Runic::Core {

namespace {

// Godot's format_names, in its order.
constexpr std::array<std::string_view, kImageFormatCount> kFormatNames = {
    "Lum8",      "LumAlpha8",      "Red8",        "RedGreen",      "RGB8",
    "RGBA8",     "RGBA4444",       "RGBA5551",    "RFloat",        "RGFloat",
    "RGBFloat",  "RGBAFloat",      "RHalf",       "RGHalf",        "RGBHalf",
    "RGBAHalf",  "RGBE9995",       "DXT1 RGB8",   "DXT3 RGBA8",    "DXT5 RGBA8",
    "RGTC Red8", "RGTC RedGreen8", "BPTC_RGBA",   "BPTC_RGBF",     "BPTC_RGBFU",
    "ETC",       "ETC2_R11",       "ETC2_R11S",   "ETC2_RG11",     "ETC2_RG11S",
    "ETC2_RGB8", "ETC2_RGBA8",     "ETC2_RGB8A1", "ETC2_RA_AS_RG", "FORMAT_DXT5_RA_AS_RG",
    "ASTC_4x4",  "ASTC_4x4_HDR",   "ASTC_8x8",    "ASTC_8x8_HDR",  "R16",
    "RG16",      "RGB16",          "RGBA16",      "R16Int",        "RG16Int",
    "RGB16Int",  "RGBA16Int",      "ASTC_6x6",    "ASTC_6x6_HDR",
};

// Godot's get_format_pixel_size, in its order: compressed formats count 1 and are shifted by
// get_format_pixels_shifted.
constexpr std::array<std::uint8_t, kImageFormatCount> kPixelSizes = {
    1, 2, 1, 2, 3, 4, 2, 2, 4, 8, 12, 16, 2, 4, 6, 8, 4, // L8 .. RGBE9995
    1, 1, 1, 1, 1, 1, 1, 1,                              // DXT1 .. BPTC_RGBFU
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,                        // ETC .. DXT5_RA_AS_RG
    1, 1, 1, 1,                                          // ASTC
    2, 4, 6, 8, 2, 4, 6, 8,                              // R16 .. RGBA16I
    1, 1,                                                // ASTC 6x6
};

// Godot's DETECT_ALPHA thresholds: below the first a pixel is cut out, from it to the second blended.
constexpr std::uint8_t kAlphaCutBelow = 2;
constexpr std::uint8_t kAlphaOpaqueFrom = 254;
// detect_used_channels: a channel above this is used; an alpha below the second is not opaque.
constexpr float kChannelUsedAbove = 0.001f;
constexpr float kAlphaOpaqueAbove = 0.999f;
// fix_alpha_edges: how far a transparent pixel looks for an opaque one, and what counts as transparent.
constexpr int kAlphaEdgeRadius = 4;
constexpr int kAlphaEdgeThreshold = 20;
// convert's REC.709 luminance, in 16-bit fixed point.
constexpr std::uint32_t kLumaRed = 13938u;
constexpr std::uint32_t kLumaGreen = 46869u;
constexpr std::uint32_t kLumaBlue = 4729u;
constexpr std::uint32_t kLumaRounding = 32768u;
constexpr std::uint32_t kLumaShift = 16u;

constexpr float kByteMax = 255.0f;
constexpr float kShortMax = 65535.0f;
constexpr float kOpaque = 1.0f;

// Godot's srgb2lin and lin2srgb tables.
constexpr std::uint8_t kSrgbToLinear[256] = {
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   1,   1,   1,   1,   1,   1,   1,   1,   1,
    2,   2,   2,   2,   2,   2,   2,   3,   3,   3,   3,   3,   4,   4,   4,   4,   4,   5,   5,   5,   5,   6,
    6,   6,   6,   7,   7,   7,   8,   8,   8,   9,   9,   9,   10,  10,  10,  11,  11,  11,  12,  12,  13,  13,
    13,  14,  14,  15,  15,  16,  16,  16,  17,  17,  18,  18,  19,  19,  20,  20,  21,  22,  22,  23,  23,  24,
    24,  25,  26,  26,  27,  27,  28,  29,  29,  30,  31,  31,  32,  33,  33,  34,  35,  36,  36,  37,  38,  38,
    39,  40,  41,  42,  42,  43,  44,  45,  46,  47,  47,  48,  49,  50,  51,  52,  53,  54,  55,  55,  56,  57,
    58,  59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  70,  71,  72,  73,  74,  75,  76,  77,  78,  80,  81,
    82,  83,  84,  85,  87,  88,  89,  90,  92,  93,  94,  95,  97,  98,  99,  101, 102, 103, 105, 106, 107, 109,
    110, 112, 113, 114, 116, 117, 119, 120, 122, 123, 125, 126, 128, 129, 131, 132, 134, 135, 137, 139, 140, 142,
    144, 145, 147, 148, 150, 152, 153, 155, 157, 159, 160, 162, 164, 166, 167, 169, 171, 173, 175, 176, 178, 180,
    182, 184, 186, 188, 190, 192, 193, 195, 197, 199, 201, 203, 205, 207, 209, 211, 213, 215, 218, 220, 222, 224,
    226, 228, 230, 232, 235, 237, 239, 241, 243, 245, 248, 250, 252, 255};
constexpr std::uint8_t kLinearToSrgb[256] = {
    0,   12,  21,  28,  33,  38,  42,  46,  49,  52,  55,  58,  61,  63,  66,  68,  70,  73,  75,  77,  79,  81,
    82,  84,  86,  88,  89,  91,  93,  94,  96,  97,  99,  100, 102, 103, 104, 106, 107, 109, 110, 111, 112, 114,
    115, 116, 117, 118, 120, 121, 122, 123, 124, 125, 126, 127, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138,
    139, 140, 141, 142, 142, 143, 144, 145, 146, 147, 148, 149, 150, 151, 151, 152, 153, 154, 155, 156, 157, 157,
    158, 159, 160, 161, 161, 162, 163, 164, 165, 165, 166, 167, 168, 168, 169, 170, 171, 171, 172, 173, 174, 174,
    175, 176, 176, 177, 178, 179, 179, 180, 181, 181, 182, 183, 183, 184, 185, 185, 186, 187, 187, 188, 189, 189,
    190, 191, 191, 192, 193, 193, 194, 194, 195, 196, 196, 197, 197, 198, 199, 199, 200, 201, 201, 202, 202, 203,
    204, 204, 205, 205, 206, 206, 207, 208, 208, 209, 209, 210, 210, 211, 212, 212, 213, 213, 214, 214, 215, 215,
    216, 217, 217, 218, 218, 219, 219, 220, 220, 221, 221, 222, 222, 223, 223, 224, 224, 225, 226, 226, 227, 227,
    228, 228, 229, 229, 230, 230, 231, 231, 232, 232, 233, 233, 234, 234, 235, 235, 236, 236, 237, 237, 237, 238,
    238, 239, 239, 240, 240, 241, 241, 242, 242, 243, 243, 244, 244, 245, 245, 245, 246, 246, 247, 247, 248, 248,
    249, 249, 250, 250, 251, 251, 251, 252, 252, 253, 253, 254, 254, 255};

std::size_t Index(ImageFormat format) { return static_cast<std::size_t>(format); }

// Godot's get_format_min_pixel_size: a compressed format's levels never go below its block.
std::uint32_t MinimumSide(ImageFormat format) { return FormatBlockSize(format); }

// One level's bytes, its side rounded up to whole blocks (the loop of Godot's _get_dst_image_size).
std::size_t LevelBytes(std::uint32_t width, std::uint32_t height, ImageFormat format) {
    const std::uint32_t block = FormatBlockSize(format);
    const std::size_t blockWidth = width % block != 0 ? width + (block - width % block) : width;
    const std::size_t blockHeight = height % block != 0 ? height + (block - height % block) : height;
    return FormatPixelsShifted(format, blockWidth * blockHeight * FormatPixelSize(format));
}

// Godot's Vector3::normalize: a zero vector stays zero.
Math::Vec3 NormalizeOrZero(Math::Vec3 v) {
    const float length = Math::Length(v);
    return length == 0.0f ? v : v / length;
}

// RGBE9995: three 9-bit mantissas sharing a 5-bit exponent (Godot's Color::from_rgbe9995 and to_rgbe9995).
Math::Vec4 FromRgbe9995(std::uint32_t rgbe) {
    constexpr int kMantissaBits = 9;
    constexpr int kExponentBias = 15;
    const float exponent = float(int(rgbe >> 27) - kExponentBias - kMantissaBits);
    const float scale = std::exp2(exponent);
    return {float(rgbe & 0x1ffu) * scale, float((rgbe >> 9) & 0x1ffu) * scale, float((rgbe >> 18) & 0x1ffu) * scale,
            kOpaque};
}

std::uint32_t ToRgbe9995(Math::Vec4 color) {
    constexpr int kMantissaBits = 9;
    constexpr int kExponentBias = 15;
    constexpr int kMaxExponent = 31;
    constexpr float kSharedMax = float(0x1ff) / float(1 << kMantissaBits) * float(1 << (kMaxExponent - kExponentBias));
    const float r = std::clamp(color.x, 0.0f, kSharedMax);
    const float g = std::clamp(color.y, 0.0f, kSharedMax);
    const float b = std::clamp(color.z, 0.0f, kSharedMax);
    const float largest = std::max({r, g, b});
    int exponent =
        std::max(-kExponentBias - 1, int(std::floor(std::log2(std::max(largest, 1e-30f))))) + 1 + kExponentBias;
    float scale = std::exp2(float(exponent - kExponentBias - kMantissaBits));
    if (int(std::floor(largest / scale + 0.5f)) == (1 << kMantissaBits)) {
        scale *= 2.0f;
        ++exponent;
    }
    const auto mantissa = [&](float v) { return std::uint32_t(std::floor(v / scale + 0.5f)); };
    return mantissa(r) | (mantissa(g) << 9) | (mantissa(b) << 18) | (std::uint32_t(exponent) << 27);
}

Math::Vec4 FromRgba4444(std::uint16_t c) {
    return {float((c >> 12) & 0xf) / 15.0f, float((c >> 8) & 0xf) / 15.0f, float((c >> 4) & 0xf) / 15.0f,
            float(c & 0xf) / 15.0f};
}
// Godot's _quantize_unorm_fast: to the nearest step of 0..top.
std::uint16_t QuantizeUnorm(float v, float top) { return std::uint16_t(std::clamp(v * top + 0.5f, 0.0f, top)); }
constexpr float kFourBitMax = 15.0f;
constexpr float kFiveBitMax = 31.0f;
constexpr float kSixBitMax = 63.0f;
std::uint16_t ToRgba4444(Math::Vec4 c) {
    return std::uint16_t(QuantizeUnorm(c.x, kFourBitMax) << 12 | QuantizeUnorm(c.y, kFourBitMax) << 8 |
                         QuantizeUnorm(c.z, kFourBitMax) << 4 | QuantizeUnorm(c.w, kFourBitMax));
}
Math::Vec4 FromRgb565(std::uint16_t c) {
    return {float((c >> 11) & 0x1f) / 31.0f, float((c >> 5) & 0x3f) / 63.0f, float(c & 0x1f) / 31.0f, kOpaque};
}
std::uint16_t ToRgb565(Math::Vec4 c) {
    return std::uint16_t(QuantizeUnorm(c.x, kFiveBitMax) << 11 | QuantizeUnorm(c.y, kSixBitMax) << 5 |
                         QuantizeUnorm(c.z, kFiveBitMax));
}

// Unaligned reads and writes of the wider components.
template <class T> T Load(const std::uint8_t *base, std::size_t index) {
    T value;
    std::memcpy(&value, base + index * sizeof(T), sizeof(T));
    return value;
}
template <class T> void Store(std::uint8_t *base, std::size_t index, T value) {
    std::memcpy(base + index * sizeof(T), &value, sizeof(T));
}

std::uint8_t ToByte(float v) { return std::uint8_t(std::clamp(double(v) * 255.0, 0.0, 255.0)); }
std::uint16_t ToShort(float v) { return std::uint16_t(std::clamp(double(v) * 65535.0, 0.0, 65535.0)); }
std::uint16_t ToShortInteger(float v) { return std::uint16_t(std::clamp(double(v), 0.0, 65535.0)); }
// Godot's Color::get_v: the largest channel.
float Value(Math::Vec4 c) { return std::max({c.x, c.y, c.z}); }

// Godot's _convert: byte formats into byte formats, channels added or dropped, grey by REC.709 luminance.
template <std::uint32_t ReadBytes, bool ReadAlpha, std::uint32_t WriteBytes, bool WriteAlpha, bool ReadGray,
          bool WriteGray>
void ConvertBytes(std::uint32_t width, std::uint32_t height, const std::uint8_t *src, std::uint8_t *dst) {
    constexpr std::uint32_t kMaxBytes = std::max(ReadBytes, WriteBytes);
    for (std::size_t i = 0; i < std::size_t(width) * height; ++i) {
        const std::uint8_t *read = &src[i * (ReadBytes + (ReadAlpha ? 1 : 0))];
        std::uint8_t *write = &dst[i * (WriteBytes + (WriteAlpha ? 1 : 0))];
        std::uint8_t rgba[4] = {0, 0, 0, 255};
        if constexpr (ReadGray) {
            rgba[0] = rgba[1] = rgba[2] = read[0];
        } else {
            for (std::uint32_t c = 0; c < kMaxBytes; ++c) {
                rgba[c] = c < ReadBytes ? read[c] : 0;
            }
        }
        if constexpr (ReadAlpha || WriteAlpha) {
            rgba[3] = ReadAlpha ? read[ReadBytes] : 255;
        }
        if constexpr (WriteGray) {
            write[0] = std::uint8_t((kLumaRed * rgba[0] + kLumaGreen * rgba[1] + kLumaBlue * rgba[2] + kLumaRounding) >>
                                    kLumaShift);
        } else {
            for (std::uint32_t c = 0; c < WriteBytes; ++c) {
                write[c] = rgba[c];
            }
        }
        if constexpr (WriteAlpha) {
            write[WriteBytes] = rgba[3];
        }
    }
}

// Godot's _are_formats_compatible: the byte formats, the halves and the floats convert among themselves fast.
bool FastConvertible(ImageFormat a, ImageFormat b) {
    const auto within = [](ImageFormat f, ImageFormat lo, ImageFormat hi) { return f >= lo && f <= hi; };
    return (a <= ImageFormat::Rgba8 && b <= ImageFormat::Rgba8) ||
           (within(a, ImageFormat::Rh, ImageFormat::Rgbah) && within(b, ImageFormat::Rh, ImageFormat::Rgbah)) ||
           (within(a, ImageFormat::Rf, ImageFormat::Rgbaf) && within(b, ImageFormat::Rf, ImageFormat::Rgbaf));
}

// Godot's convert switch for the byte formats; false for a pair it does not list (they go pixel by pixel).
bool ConvertByteLevel(ImageFormat from, ImageFormat to, std::uint32_t w, std::uint32_t h, const std::uint8_t *src,
                      std::uint8_t *dst) {
    using F = ImageFormat;
    const auto pair = [](F a, F b) { return std::uint32_t(a) | std::uint32_t(b) << 8; };
    switch (pair(from, to)) {
    case pair(F::L8, F::La8):
        ConvertBytes<1, false, 1, true, true, true>(w, h, src, dst);
        return true;
    case pair(F::L8, F::R8):
        ConvertBytes<1, false, 1, false, true, false>(w, h, src, dst);
        return true;
    case pair(F::L8, F::Rg8):
        ConvertBytes<1, false, 2, false, true, false>(w, h, src, dst);
        return true;
    case pair(F::L8, F::Rgb8):
        ConvertBytes<1, false, 3, false, true, false>(w, h, src, dst);
        return true;
    case pair(F::L8, F::Rgba8):
        ConvertBytes<1, false, 3, true, true, false>(w, h, src, dst);
        return true;
    case pair(F::La8, F::L8):
        ConvertBytes<1, true, 1, false, true, true>(w, h, src, dst);
        return true;
    case pair(F::La8, F::R8):
        ConvertBytes<1, true, 1, false, true, false>(w, h, src, dst);
        return true;
    case pair(F::La8, F::Rg8):
        ConvertBytes<1, true, 2, false, true, false>(w, h, src, dst);
        return true;
    case pair(F::La8, F::Rgb8):
        ConvertBytes<1, true, 3, false, true, false>(w, h, src, dst);
        return true;
    case pair(F::La8, F::Rgba8):
        ConvertBytes<1, true, 3, true, true, false>(w, h, src, dst);
        return true;
    case pair(F::R8, F::L8):
        ConvertBytes<1, false, 1, false, false, true>(w, h, src, dst);
        return true;
    case pair(F::R8, F::La8):
        ConvertBytes<1, false, 1, true, false, true>(w, h, src, dst);
        return true;
    case pair(F::R8, F::Rg8):
        ConvertBytes<1, false, 2, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::R8, F::Rgb8):
        ConvertBytes<1, false, 3, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::R8, F::Rgba8):
        ConvertBytes<1, false, 3, true, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rg8, F::L8):
        ConvertBytes<2, false, 1, false, false, true>(w, h, src, dst);
        return true;
    case pair(F::Rg8, F::La8):
        ConvertBytes<2, false, 1, true, false, true>(w, h, src, dst);
        return true;
    case pair(F::Rg8, F::R8):
        ConvertBytes<2, false, 1, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rg8, F::Rgb8):
        ConvertBytes<2, false, 3, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rg8, F::Rgba8):
        ConvertBytes<2, false, 3, true, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rgb8, F::L8):
        ConvertBytes<3, false, 1, false, false, true>(w, h, src, dst);
        return true;
    case pair(F::Rgb8, F::La8):
        ConvertBytes<3, false, 1, true, false, true>(w, h, src, dst);
        return true;
    case pair(F::Rgb8, F::R8):
        ConvertBytes<3, false, 1, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rgb8, F::Rg8):
        ConvertBytes<3, false, 2, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rgb8, F::Rgba8):
        ConvertBytes<3, false, 3, true, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rgba8, F::L8):
        ConvertBytes<3, true, 1, false, false, true>(w, h, src, dst);
        return true;
    case pair(F::Rgba8, F::La8):
        ConvertBytes<3, true, 1, true, false, true>(w, h, src, dst);
        return true;
    case pair(F::Rgba8, F::R8):
        ConvertBytes<3, true, 1, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rgba8, F::Rg8):
        ConvertBytes<3, true, 2, false, false, false>(w, h, src, dst);
        return true;
    case pair(F::Rgba8, F::Rgb8):
        ConvertBytes<3, true, 3, false, false, false>(w, h, src, dst);
        return true;
    default:
        return false;
    }
}

// Godot's _generate_po2_mipmap: each pixel of the next level averages a 2x2 square of this one.
template <class Component, int Channels, bool Renormalize, class Average, class Renorm>
void HalveLevel(const std::uint8_t *srcBytes, std::uint8_t *dstBytes, std::uint32_t width, std::uint32_t height,
                Average average, Renorm renormalize) {
    const std::uint32_t dstWidth = std::max(width >> 1, 1u);
    const std::uint32_t dstHeight = std::max(height >> 1, 1u);
    const std::size_t rightStep = width == 1 ? 0 : Channels;
    const std::size_t downStep = height == 1 ? 0 : std::size_t(width) * Channels;
    for (std::uint32_t y = 0; y < dstHeight; ++y) {
        std::size_t up = y * 2 * downStep;
        std::size_t down = up + downStep;
        std::size_t dst = std::size_t(y) * dstWidth * Channels;
        for (std::uint32_t x = 0; x < dstWidth; ++x) {
            Component out[Channels];
            for (int c = 0; c < Channels; ++c) {
                out[c] = average(Load<Component>(srcBytes, up + c), Load<Component>(srcBytes, up + c + rightStep),
                                 Load<Component>(srcBytes, down + c), Load<Component>(srcBytes, down + c + rightStep));
            }
            if constexpr (Renormalize) {
                renormalize(out);
            }
            for (int c = 0; c < Channels; ++c) {
                Store<Component>(dstBytes, dst + c, out[c]);
            }
            dst += Channels;
            up += rightStep * 2;
            down += rightStep * 2;
        }
    }
}

std::uint8_t AverageByte(std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d) {
    return std::uint8_t((a + b + c + d + 2) >> 2);
}
std::uint16_t AverageShort(std::uint16_t a, std::uint16_t b, std::uint16_t c, std::uint16_t d) {
    return std::uint16_t((a + b + c + d + 2) >> 2);
}
float AverageFloat(float a, float b, float c, float d) { return (a + b + c + d) * 0.25f; }
std::uint16_t AverageHalf(std::uint16_t a, std::uint16_t b, std::uint16_t c, std::uint16_t d) {
    return MakeHalfFloat((HalfToFloat(a) + HalfToFloat(b) + HalfToFloat(c) + HalfToFloat(d)) * 0.25f);
}
std::uint16_t AverageRgba4444(std::uint16_t a, std::uint16_t b, std::uint16_t c, std::uint16_t d) {
    return ToRgba4444((FromRgba4444(a) + FromRgba4444(b) + FromRgba4444(c) + FromRgba4444(d)) * 0.25f);
}
std::uint16_t AverageRgb565(std::uint16_t a, std::uint16_t b, std::uint16_t c, std::uint16_t d) {
    return ToRgb565((FromRgb565(a) + FromRgb565(b) + FromRgb565(c) + FromRgb565(d)) * 0.25f);
}
std::uint32_t AverageRgbe9995(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    return ToRgbe9995((FromRgbe9995(a) + FromRgbe9995(b) + FromRgbe9995(c) + FromRgbe9995(d)) * 0.25f);
}

// Godot's renormalize_*: a normal map's averaged vector back to unit length.
template <class Component> Math::Vec3 Unpack(const Component *rgb, float top) {
    return Math::Vec3(float(rgb[0]) / top, float(rgb[1]) / top, float(rgb[2]) / top);
}
Math::Vec3 Renormalized(Math::Vec3 n) {
    return (NormalizeOrZero(n * 2.0f - Math::Vec3(1.0f)) + Math::Vec3(1.0f)) * 0.5f;
}
void RenormalizeBytes(std::uint8_t *rgb) {
    const Math::Vec3 n = Renormalized(Unpack(rgb, kByteMax)) * kByteMax;
    for (int c = 0; c < 3; ++c) {
        rgb[c] = std::uint8_t(std::clamp(int(std::round(n[c])), 0, 255));
    }
}
void RenormalizeShorts(std::uint16_t *rgb) {
    const Math::Vec3 n = Renormalized(Unpack(rgb, kShortMax)) * kShortMax;
    for (int c = 0; c < 3; ++c) {
        rgb[c] = std::uint16_t(std::clamp(int(std::round(n[c])), 0, 65535));
    }
}
void RenormalizeFloats(float *rgb) {
    const Math::Vec3 n = Renormalized(Math::Vec3(rgb[0], rgb[1], rgb[2]));
    for (int c = 0; c < 3; ++c) {
        rgb[c] = n[c];
    }
}
void RenormalizeHalves(std::uint16_t *rgb) {
    const Math::Vec3 n = Renormalized(Math::Vec3(HalfToFloat(rgb[0]), HalfToFloat(rgb[1]), HalfToFloat(rgb[2])));
    for (int c = 0; c < 3; ++c) {
        rgb[c] = MakeHalfFloat(n[c]);
    }
}
template <class T> void NoRenormalize(T *) {}

// Godot's _generate_mipmap_from_format.
void HalveLevelOf(ImageFormat format, const std::uint8_t *src, std::uint8_t *dst, std::uint32_t w, std::uint32_t h,
                  bool renormalize) {
    using F = ImageFormat;
    using U8 = std::uint8_t;
    using U16 = std::uint16_t;
    using U32 = std::uint32_t;
    const auto byChannels = [&]<class C, int N>(auto average, auto renorm) {
        if (renormalize && N >= 3) {
            HalveLevel<C, N, true>(src, dst, w, h, average, renorm);
        } else {
            HalveLevel<C, N, false>(src, dst, w, h, average, renorm);
        }
    };
    switch (format) {
    case F::L8:
    case F::R8:
        byChannels.operator()<U8, 1>(AverageByte, RenormalizeBytes);
        break;
    case F::La8:
    case F::Rg8:
        byChannels.operator()<U8, 2>(AverageByte, RenormalizeBytes);
        break;
    case F::Rgb8:
        byChannels.operator()<U8, 3>(AverageByte, RenormalizeBytes);
        break;
    case F::Rgba8:
        byChannels.operator()<U8, 4>(AverageByte, RenormalizeBytes);
        break;
    case F::Rgba4444:
        HalveLevel<U16, 1, false>(src, dst, w, h, AverageRgba4444, NoRenormalize<U16>);
        break;
    case F::Rgb565:
        HalveLevel<U16, 1, false>(src, dst, w, h, AverageRgb565, NoRenormalize<U16>);
        break;
    case F::Rf:
        byChannels.operator()<float, 1>(AverageFloat, RenormalizeFloats);
        break;
    case F::Rgf:
        byChannels.operator()<float, 2>(AverageFloat, RenormalizeFloats);
        break;
    case F::Rgbf:
        byChannels.operator()<float, 3>(AverageFloat, RenormalizeFloats);
        break;
    case F::Rgbaf:
        byChannels.operator()<float, 4>(AverageFloat, RenormalizeFloats);
        break;
    case F::Rh:
        byChannels.operator()<U16, 1>(AverageHalf, RenormalizeHalves);
        break;
    case F::Rgh:
        byChannels.operator()<U16, 2>(AverageHalf, RenormalizeHalves);
        break;
    case F::Rgbh:
        byChannels.operator()<U16, 3>(AverageHalf, RenormalizeHalves);
        break;
    case F::Rgbah:
        byChannels.operator()<U16, 4>(AverageHalf, RenormalizeHalves);
        break;
    case F::Rgbe9995:
        HalveLevel<U32, 1, false>(src, dst, w, h, AverageRgbe9995, NoRenormalize<U32>);
        break;
    case F::R16:
    case F::R16i:
        byChannels.operator()<U16, 1>(AverageShort, RenormalizeShorts);
        break;
    case F::Rg16:
    case F::Rg16i:
        byChannels.operator()<U16, 2>(AverageShort, RenormalizeShorts);
        break;
    case F::Rgb16:
    case F::Rgb16i:
        byChannels.operator()<U16, 3>(AverageShort, RenormalizeShorts);
        break;
    case F::Rgba16:
    case F::Rgba16i:
        byChannels.operator()<U16, 4>(AverageShort, RenormalizeShorts);
        break;
    default:
        break;
    }
}

// Godot's _srgb2lin_hf and _lin2srgb_hf: the sRGB curve on one half float.
std::uint16_t SrgbToLinearHalf(std::uint16_t s) {
    constexpr float kLinearBelow = 0.04045f;
    constexpr float kLinearSlope = 12.92f;
    constexpr float kOffset = 0.055f;
    constexpr float kScale = 1.055f;
    constexpr float kGamma = 2.4f;
    float sf = HalfToFloat(s);
    if (sf < kLinearBelow) {
        sf /= kLinearSlope;
    } else {
        sf = std::pow((sf + kOffset) / kScale, kGamma);
    }
    return MakeHalfFloat(sf);
}
std::uint16_t LinearToSrgbHalf(std::uint16_t l) {
    constexpr float kLinearBelow = 0.0031308f;
    constexpr float kLinearSlope = 12.92f;
    constexpr float kOffset = 0.055f;
    constexpr float kScale = 1.055f;
    constexpr float kGamma = 2.4f;
    float lf = HalfToFloat(l);
    if (lf < kLinearBelow) {
        lf *= kLinearSlope;
    } else {
        lf = kScale * std::pow(lf, 1.0f / kGamma) - kOffset;
    }
    return MakeHalfFloat(lf);
}
// The colour channels of every pixel of a half-float image, alpha left as it is.
void ForEachHalfColor(std::vector<std::uint8_t> &pixels, std::size_t stride, std::uint16_t (*curve)(std::uint16_t)) {
    constexpr std::size_t kColorChannels = 3;
    for (std::size_t i = 0; i + stride <= pixels.size(); i += stride) {
        for (std::size_t c = 0; c < kColorChannels; ++c) {
            const std::size_t at = i / sizeof(std::uint16_t) + c;
            Store<std::uint16_t>(pixels.data(), at, curve(Load<std::uint16_t>(pixels.data(), at)));
        }
    }
}

} // namespace

std::string_view ImageFormatName(ImageFormat format) noexcept {
    return Index(format) < kImageFormatCount ? kFormatNames[Index(format)] : std::string_view{};
}

std::uint32_t FormatPixelSize(ImageFormat format) noexcept {
    return Index(format) < kImageFormatCount ? kPixelSizes[Index(format)] : 0;
}

std::uint32_t FormatBlockSize(ImageFormat format) noexcept {
    using F = ImageFormat;
    switch (format) {
    case F::Astc6x6:
    case F::Astc6x6Hdr:
        return Detail::kMediumBlockSide;
    case F::Astc8x8:
    case F::Astc8x8Hdr:
        return Detail::kLargeBlockSide;
    default:
        return IsFormatCompressed(format) ? Detail::kBlockSide : 1;
    }
}

std::uint64_t FormatPixelsShifted(ImageFormat format, std::uint64_t pixels) noexcept {
    using F = ImageFormat;
    // ASTC 8x8 packs 64 pixels in 16 bytes; 6x6, 36 in 16; the 8-byte 4x4 blocks, 16 in 8.
    constexpr std::uint64_t kAstc8x8Shift = 2;
    constexpr std::uint64_t kAstc6x6Numerator = 4;
    constexpr std::uint64_t kAstc6x6Denominator = 9;
    constexpr std::uint64_t kHalfByteShift = 1;
    switch (format) {
    case F::Astc8x8:
    case F::Astc8x8Hdr:
        return pixels >> kAstc8x8Shift;
    case F::Astc6x6:
    case F::Astc6x6Hdr:
        return (pixels * kAstc6x6Numerator) / kAstc6x6Denominator;
    case F::Dxt1:
    case F::RgtcR:
    case F::Etc:
    case F::Etc2R11:
    case F::Etc2R11s:
    case F::Etc2Rgb8:
    case F::Etc2Rgb8a1:
        return pixels >> kHalfByteShift;
    default:
        return pixels;
    }
}

bool IsFormatCompressed(ImageFormat format) noexcept {
    return (format >= ImageFormat::Dxt1 && format <= ImageFormat::Astc8x8Hdr) ||
           (format >= ImageFormat::Astc6x6 && format <= ImageFormat::Astc6x6Hdr);
}

std::uint32_t RequiredMipmaps(std::uint32_t width, std::uint32_t height, ImageFormat) noexcept {
    // Godot's _get_dst_image_size with p_mipmaps -1: halve, at least 1, until both sides are 1.
    std::uint32_t levels = 0;
    while (width > 1 || height > 1) {
        width = std::max(1u, width >> 1);
        height = std::max(1u, height >> 1);
        ++levels;
    }
    return levels;
}

std::size_t ImageDataSize(std::uint32_t width, std::uint32_t height, ImageFormat format, bool mipmaps) noexcept {
    std::size_t size = LevelBytes(width, height, format);
    if (mipmaps) {
        while (width > 1 || height > 1) {
            width = std::max(1u, width >> 1);
            height = std::max(1u, height >> 1);
            size += LevelBytes(width, height, format);
        }
    }
    return size;
}

MipmapLevel Detail::LevelOf(std::uint32_t width, std::uint32_t height, ImageFormat format, std::uint32_t level) {
    // Godot's _get_mipmap_offset_and_size: levels shrink down to the format's smallest side.
    const std::uint32_t minimum = MinimumSide(format);
    MipmapLevel result;
    for (std::uint32_t i = 0; i < level; ++i) {
        result.offset += LevelBytes(width, height, format);
        width = std::max(minimum, width >> 1);
        height = std::max(minimum, height >> 1);
    }
    result.width = width;
    result.height = height;
    result.size = LevelBytes(width, height, format);
    return result;
}

Core::Result<Image> Image::Create(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format) {
    if (Index(format) >= kImageFormatCount) {
        return Core::Fail("image: no format " + std::to_string(Index(format)));
    }
    return FromData(width, height, mipmaps, format,
                    std::vector<std::uint8_t>(ImageDataSize(width, height, format, mipmaps)));
}

Core::Result<Image> Image::FromData(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format,
                                    std::vector<std::uint8_t> pixels) {
    if (width == 0 || height == 0 || width > kMaxSide || height > kMaxSide) {
        return Core::Fail("image: " + std::to_string(width) + "x" + std::to_string(height) + " is outside 1.." +
                          std::to_string(kMaxSide) + " a side");
    }
    if (Index(format) >= kImageFormatCount) {
        return Core::Fail("image: no format " + std::to_string(Index(format)));
    }
    const std::size_t expected = ImageDataSize(width, height, format, mipmaps);
    if (pixels.size() != expected) {
        return Core::Fail("image: " + std::to_string(width) + "x" + std::to_string(height) + " " +
                          std::string(ImageFormatName(format)) + (mipmaps ? " with mipmaps" : "") + " needs " +
                          std::to_string(expected) + " bytes, not " + std::to_string(pixels.size()));
    }
    Image image;
    image.SetData(width, height, mipmaps, format, std::move(pixels));
    return image;
}

std::uint32_t Image::MipmapCount() const noexcept {
    return m_Mipmaps ? RequiredMipmaps(m_Width, m_Height, m_Format) : 0;
}

MipmapLevel Image::Level(std::uint32_t level) const noexcept {
    return Detail::LevelOf(m_Width, m_Height, m_Format, level);
}

void Image::SetData(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format,
                    std::vector<std::uint8_t> pixels) {
    m_Width = width;
    m_Height = height;
    m_Mipmaps = mipmaps;
    m_Format = format;
    m_Pixels = std::move(pixels);
}

Math::Vec4 Image::ColorAt(const std::uint8_t *base, std::size_t offset) const {
    // Godot's _get_color_at_ofs.
    using F = ImageFormat;
    const std::uint8_t *p = base;
    const auto byte = [&](std::size_t i) { return float(p[i]) / kByteMax; };
    const auto f32 = [&](std::size_t i) { return Load<float>(p, i); };
    const auto half = [&](std::size_t i) { return HalfToFloat(Load<std::uint16_t>(p, i)); };
    const auto u16 = [&](std::size_t i) { return float(Load<std::uint16_t>(p, i)) / kShortMax; };
    const auto i16 = [&](std::size_t i) { return float(Load<std::uint16_t>(p, i)); };
    const std::size_t o = offset;
    switch (m_Format) {
    case F::L8:
        return {byte(o), byte(o), byte(o), kOpaque};
    case F::La8:
        return {byte(o * 2), byte(o * 2), byte(o * 2), byte(o * 2 + 1)};
    case F::R8:
        return {byte(o), 0.0f, 0.0f, kOpaque};
    case F::Rg8:
        return {byte(o * 2), byte(o * 2 + 1), 0.0f, kOpaque};
    case F::Rgb8:
        return {byte(o * 3), byte(o * 3 + 1), byte(o * 3 + 2), kOpaque};
    case F::Rgba8:
        return {byte(o * 4), byte(o * 4 + 1), byte(o * 4 + 2), byte(o * 4 + 3)};
    case F::Rgba4444:
        return FromRgba4444(Load<std::uint16_t>(p, o));
    case F::Rgb565:
        return FromRgb565(Load<std::uint16_t>(p, o));
    case F::Rf:
        return {f32(o), 0.0f, 0.0f, kOpaque};
    case F::Rgf:
        return {f32(o * 2), f32(o * 2 + 1), 0.0f, kOpaque};
    case F::Rgbf:
        return {f32(o * 3), f32(o * 3 + 1), f32(o * 3 + 2), kOpaque};
    case F::Rgbaf:
        return {f32(o * 4), f32(o * 4 + 1), f32(o * 4 + 2), f32(o * 4 + 3)};
    case F::Rh:
        return {half(o), 0.0f, 0.0f, kOpaque};
    case F::Rgh:
        return {half(o * 2), half(o * 2 + 1), 0.0f, kOpaque};
    case F::Rgbh:
        return {half(o * 3), half(o * 3 + 1), half(o * 3 + 2), kOpaque};
    case F::Rgbah:
        return {half(o * 4), half(o * 4 + 1), half(o * 4 + 2), half(o * 4 + 3)};
    case F::Rgbe9995:
        return FromRgbe9995(Load<std::uint32_t>(p, o));
    case F::R16:
        return {u16(o), 0.0f, 0.0f, kOpaque};
    case F::Rg16:
        return {u16(o * 2), u16(o * 2 + 1), 0.0f, kOpaque};
    case F::Rgb16:
        return {u16(o * 3), u16(o * 3 + 1), u16(o * 3 + 2), kOpaque};
    case F::Rgba16:
        return {u16(o * 4), u16(o * 4 + 1), u16(o * 4 + 2), u16(o * 4 + 3)};
    case F::R16i:
        return {i16(o), 0.0f, 0.0f, kOpaque};
    case F::Rg16i:
        return {i16(o * 2), i16(o * 2 + 1), 0.0f, kOpaque};
    case F::Rgb16i:
        return {i16(o * 3), i16(o * 3 + 1), i16(o * 3 + 2), kOpaque};
    case F::Rgba16i:
        return {i16(o * 4), i16(o * 4 + 1), i16(o * 4 + 2), i16(o * 4 + 3)};
    default:
        return {}; // compressed: no pixel to read
    }
}

void Image::SetColorAt(std::uint8_t *base, std::size_t offset, Math::Vec4 c) {
    // Godot's _set_color_at_ofs.
    using F = ImageFormat;
    std::uint8_t *p = base;
    const std::size_t o = offset;
    const auto bytes = [&](std::size_t channels, std::initializer_list<float> values) {
        std::size_t i = o * channels;
        for (const float v : values) {
            p[i++] = ToByte(v);
        }
    };
    const auto floats = [&](std::size_t channels, std::initializer_list<float> values) {
        std::size_t i = o * channels;
        for (const float v : values) {
            Store<float>(p, i++, v);
        }
    };
    const auto halves = [&](std::size_t channels, std::initializer_list<float> values) {
        std::size_t i = o * channels;
        for (const float v : values) {
            Store<std::uint16_t>(p, i++, MakeHalfFloat(v));
        }
    };
    const auto shorts = [&](std::size_t channels, std::initializer_list<float> values, bool integer) {
        std::size_t i = o * channels;
        for (const float v : values) {
            Store<std::uint16_t>(p, i++, integer ? ToShortInteger(v) : ToShort(v));
        }
    };
    constexpr bool kNormalized = false;
    constexpr bool kInteger = true;
    switch (m_Format) {
    case F::L8:
        bytes(1, {Value(c)});
        break;
    case F::La8:
        bytes(2, {Value(c), c.w});
        break;
    case F::R8:
        bytes(1, {c.x});
        break;
    case F::Rg8:
        bytes(2, {c.x, c.y});
        break;
    case F::Rgb8:
        bytes(3, {c.x, c.y, c.z});
        break;
    case F::Rgba8:
        bytes(4, {c.x, c.y, c.z, c.w});
        break;
    case F::Rgba4444:
        Store<std::uint16_t>(p, o, ToRgba4444(c));
        break;
    case F::Rgb565:
        Store<std::uint16_t>(p, o, ToRgb565(c));
        break;
    case F::Rf:
        floats(1, {c.x});
        break;
    case F::Rgf:
        floats(2, {c.x, c.y});
        break;
    case F::Rgbf:
        floats(3, {c.x, c.y, c.z});
        break;
    case F::Rgbaf:
        floats(4, {c.x, c.y, c.z, c.w});
        break;
    case F::Rh:
        halves(1, {c.x});
        break;
    case F::Rgh:
        halves(2, {c.x, c.y});
        break;
    case F::Rgbh:
        halves(3, {c.x, c.y, c.z});
        break;
    case F::Rgbah:
        halves(4, {c.x, c.y, c.z, c.w});
        break;
    case F::Rgbe9995:
        Store<std::uint32_t>(p, o, ToRgbe9995(c));
        break;
    case F::R16:
        shorts(1, {c.x}, kNormalized);
        break;
    case F::Rg16:
        shorts(2, {c.x, c.y}, kNormalized);
        break;
    case F::Rgb16:
        shorts(3, {c.x, c.y, c.z}, kNormalized);
        break;
    case F::Rgba16:
        shorts(4, {c.x, c.y, c.z, c.w}, kNormalized);
        break;
    case F::R16i:
        shorts(1, {c.x}, kInteger);
        break;
    case F::Rg16i:
        shorts(2, {c.x, c.y}, kInteger);
        break;
    case F::Rgb16i:
        shorts(3, {c.x, c.y, c.z}, kInteger);
        break;
    case F::Rgba16i:
        shorts(4, {c.x, c.y, c.z, c.w}, kInteger);
        break;
    default:
        break; // compressed: no pixel to write
    }
}

Math::Vec4 Image::PixelAt(std::uint32_t x, std::uint32_t y) const {
    if (x >= m_Width || y >= m_Height || IsFormatCompressed(m_Format)) {
        return {};
    }
    return ColorAt(std::size_t(y) * m_Width + x);
}

void Image::SetPixel(std::uint32_t x, std::uint32_t y, Math::Vec4 color) {
    if (x >= m_Width || y >= m_Height || IsFormatCompressed(m_Format)) {
        return;
    }
    SetColorAt(std::size_t(y) * m_Width + x, color);
}

Core::Result<void> Image::Convert(ImageFormat format) {
    if (Index(format) >= kImageFormatCount) {
        return Core::Fail("image: no format " + std::to_string(Index(format)));
    }
    if (IsFormatCompressed(m_Format) || IsFormatCompressed(format)) {
        return Core::Fail("image: cannot convert " + std::string(ImageFormatName(m_Format)) + " to " +
                          std::string(ImageFormatName(format)) + ": compressed formats are compressed, not converted");
    }
    if (m_Pixels.empty() || format == m_Format) {
        return {};
    }
    Image converted = Create(m_Width, m_Height, m_Mipmaps, format).Value();
    for (std::uint32_t level = 0; level <= MipmapCount(); ++level) {
        const MipmapLevel from = Level(level);
        const MipmapLevel to = converted.Level(level);
        const bool fast = FastConvertible(m_Format, format) &&
                          ConvertByteLevel(m_Format, format, from.width, from.height, m_Pixels.data() + from.offset,
                                           converted.m_Pixels.data() + to.offset);
        if (fast) {
            continue;
        }
        // Godot: pixel by pixel through a colour, the slower way, for the other pairs. Each level is copied into an
        // image of its own, so ColorAt and SetColorAt index from its start.
        Image source;
        source.m_Format = m_Format;
        source.m_Pixels.assign(m_Pixels.begin() + std::ptrdiff_t(from.offset),
                               m_Pixels.begin() + std::ptrdiff_t(from.offset + from.size));
        Image target;
        target.m_Format = format;
        target.m_Pixels.resize(to.size);
        for (std::size_t i = 0; i < std::size_t(from.width) * from.height; ++i) {
            target.SetColorAt(i, source.ColorAt(i));
        }
        std::copy(target.m_Pixels.begin(), target.m_Pixels.end(),
                  converted.m_Pixels.begin() + std::ptrdiff_t(to.offset));
    }
    *this = std::move(converted);
    return {};
}

float Image::AlphaTestCoverage(const std::uint8_t *dst, std::uint32_t width, std::uint32_t height, float alphaRef,
                               float alphaScale) const {
    // Godot's _alpha_test_coverage: each cell between four pixels, sampled 4x4 times bilinearly. Godot indexes the
    // cells by the cell row's width (cellWidth), not the image's; kept as it is.
    const std::uint32_t rightStep = (width == 1) ? 0 : 1;
    const std::uint32_t downStep = (height == 1) ? 0 : width;
    float coverage = 0.0f;
    constexpr std::uint32_t kSamplesASide = 4;
    // Guard against textures that are only 1px in either dimension.
    const std::uint32_t cellWidth = std::max(1u, width - 1);
    const std::uint32_t cellHeight = std::max(1u, height - 1);
    const auto alphaOf = [&](std::size_t i) { return std::clamp(ColorAt(dst, i).w * alphaScale, 0.0f, 1.0f); };
    for (std::uint32_t y = 0; y < cellHeight; ++y) {
        for (std::uint32_t x = 0; x < cellWidth; ++x) {
            const std::size_t i = std::size_t(y) * cellWidth + x;
            const float alpha00 = alphaOf(i);
            const float alpha10 = alphaOf(i + rightStep);
            const float alpha01 = alphaOf(i + downStep);
            const float alpha11 = alphaOf(i + rightStep + downStep);
            float texelCoverage = 0.0f;
            for (std::uint32_t sy = 0; sy < kSamplesASide; ++sy) {
                const float fy = (float(sy) + 0.5f) / float(kSamplesASide);
                for (std::uint32_t sx = 0; sx < kSamplesASide; ++sx) {
                    const float fx = (float(sx) + 0.5f) / float(kSamplesASide);
                    const float alpha = alpha00 * (1 - fx) * (1 - fy) + alpha10 * fx * (1 - fy) +
                                        alpha01 * (1 - fx) * fy + alpha11 * fx * fy;
                    if (alpha > alphaRef) {
                        texelCoverage += 1.0f;
                    }
                }
            }
            coverage += texelCoverage / float(kSamplesASide * kSamplesASide);
        }
    }
    return coverage / float(cellWidth * cellHeight);
}

void Image::ScaleAlphaToCoverage(std::uint8_t *dst, std::uint32_t width, std::uint32_t height, float desiredCoverage,
                                 float alphaRef) {
    // Godot's _scale_alpha_to_coverage: a binary search of the alpha scale, 10 steps at most.
    constexpr float kMinAlphaScale = 0.0f;
    constexpr float kMaxAlphaScale = 4.0f;
    constexpr float kNoScale = 1.0f;
    constexpr float kWorstError = 999999.9f;
    constexpr int kSearchSteps = 10;
    constexpr float kNoBias = 0.0f;
    float minAlphaScale = kMinAlphaScale;
    float maxAlphaScale = kMaxAlphaScale;
    float alphaScale = kNoScale;
    float bestAlphaScale = kNoScale;
    float bestError = kWorstError;
    for (int i = 0; i < kSearchSteps; ++i) {
        const float currentCoverage = AlphaTestCoverage(dst, width, height, alphaRef, alphaScale);
        const float error = std::abs(currentCoverage - desiredCoverage);
        if (error < bestError) {
            bestError = error;
            bestAlphaScale = alphaScale;
        }
        if (currentCoverage < desiredCoverage) {
            minAlphaScale = alphaScale;
        } else if (currentCoverage > desiredCoverage) {
            maxAlphaScale = alphaScale;
        } else {
            break;
        }
        alphaScale = (minAlphaScale + maxAlphaScale) * 0.5f;
    }
    ScaleMipmapAlphaBias(dst, width, height, bestAlphaScale, kNoBias);
}

void Image::ScaleMipmapAlphaBias(std::uint8_t *dst, std::uint32_t width, std::uint32_t height, float scale,
                                 float bias) {
    // Godot's _scale_mipmap_alpha_bias.
    for (std::size_t i = 0; i < std::size_t(width) * height; ++i) {
        Math::Vec4 c = ColorAt(dst, i);
        c.w = std::clamp(c.w * scale + bias, 0.0f, 1.0f);
        SetColorAt(dst, i, c);
    }
}

Core::Result<void> Image::GenerateMipmaps(bool renormalize, bool preserveAlphaTestCoverage, float alphaTestThreshold) {
    if (IsFormatCompressed(m_Format)) {
        return Core::Fail("image: cannot make mipmaps of a compressed image (" +
                          std::string(ImageFormatName(m_Format)) + ")");
    }
    if (m_Pixels.empty()) {
        return Core::Fail("image: cannot make mipmaps of an empty image");
    }
    m_Pixels.resize(ImageDataSize(m_Width, m_Height, m_Format, true));
    const std::uint32_t levels = RequiredMipmaps(m_Width, m_Height, m_Format);
    constexpr float kUnscaledAlpha = 1.0f;
    float desiredCoverage = 0.0f;
    if (preserveAlphaTestCoverage) {
        desiredCoverage = AlphaTestCoverage(m_Pixels.data(), m_Width, m_Height, alphaTestThreshold, kUnscaledAlpha);
    }
    MipmapLevel previous = Level(0);
    for (std::uint32_t i = 1; i <= levels; ++i) {
        const MipmapLevel next = Detail::LevelOf(m_Width, m_Height, m_Format, i);
        HalveLevelOf(m_Format, m_Pixels.data() + previous.offset, m_Pixels.data() + next.offset, previous.width,
                     previous.height, renormalize);
        if (preserveAlphaTestCoverage) {
            ScaleAlphaToCoverage(m_Pixels.data() + next.offset, next.width, next.height, desiredCoverage,
                                 alphaTestThreshold);
        }
        previous = next;
    }
    m_Mipmaps = true;
    return {};
}

void Image::ClearMipmaps() {
    if (!m_Mipmaps) {
        return;
    }
    m_Pixels.resize(ImageDataSize(m_Width, m_Height, m_Format, false));
    m_Mipmaps = false;
}

void Image::Normalize() {
    const bool hadMipmaps = m_Mipmaps;
    ClearMipmaps();
    for (std::uint32_t y = 0; y < m_Height; ++y) {
        for (std::uint32_t x = 0; x < m_Width; ++x) {
            Math::Vec4 c = PixelAt(x, y);
            const Math::Vec3 n = NormalizeOrZero(Math::Vec3(c) * 2.0f - Math::Vec3(1.0f)) * 0.5f + Math::Vec3(0.5f);
            c = Math::Vec4(n, c.w);
            SetPixel(x, y, c);
        }
    }
    if (hadMipmaps) {
        constexpr bool kRenormalize = true;
        (void)GenerateMipmaps(kRenormalize);
    }
}

Image::Alpha Image::DetectAlpha() const {
    // Godot's detect_alpha: the first level only.
    if (m_Pixels.empty()) {
        return Alpha::None;
    }
    if (m_Format == ImageFormat::Dxt3 || m_Format == ImageFormat::Dxt5) {
        return Alpha::Blend;
    }
    std::size_t stride = 0;
    if (m_Format == ImageFormat::La8) {
        stride = 2;
    } else if (m_Format == ImageFormat::Rgba8) {
        stride = 4;
    } else {
        return Alpha::None;
    }
    const std::size_t length = std::size_t(m_Width) * m_Height;
    bool bit = false;
    for (std::size_t i = 0; i < length; ++i) {
        const std::uint8_t alpha = m_Pixels[i * stride + stride - 1];
        if (alpha < kAlphaCutBelow) {
            bit = true;
        } else if (alpha < kAlphaOpaqueFrom) {
            return Alpha::Blend;
        }
    }
    return bit ? Alpha::Bit : Alpha::None;
}

UsedChannels Image::DetectUsedChannels(CompressSource source) const {
    // Godot's detect_used_channels.
    using F = ImageFormat;
    if (m_Pixels.empty() || IsFormatCompressed(m_Format)) {
        return UsedChannels::Rgba;
    }
    if (source == CompressSource::Normal) {
        return UsedChannels::Rg; // a normal map uses only its x and y
    }
    if (m_Format == F::L8) {
        return UsedChannels::L;
    }
    if (m_Format == F::R8 || m_Format == F::Rh || m_Format == F::Rf || m_Format == F::R16 || m_Format == F::R16i) {
        return UsedChannels::R;
    }
    const bool supportsAlpha = m_Format == F::Rgba8 || m_Format == F::Rgba4444 || m_Format == F::Rgbah ||
                               m_Format == F::Rgbaf || m_Format == F::Rgba16 || m_Format == F::Rgba16i;
    bool r = false, g = false, b = false, a = false, colour = false;
    const std::size_t total = std::size_t(m_Width) * m_Height;
    for (std::size_t i = 0; i < total; ++i) {
        const Math::Vec4 c = ColorAt(i);
        r = r || c.x > kChannelUsedAbove;
        g = g || c.y > kChannelUsedAbove;
        b = b || c.z > kChannelUsedAbove;
        a = a || c.w < kAlphaOpaqueAbove;
        colour = colour || c.x != c.z || c.x != c.y || c.z != c.y;
        if (r && g && b && colour && (!supportsAlpha || a)) {
            break;
        }
    }
    UsedChannels used = UsedChannels::R;
    if (!colour) {
        used = a ? UsedChannels::La : UsedChannels::L;
    } else if (a) {
        used = UsedChannels::Rgba;
    } else if (b) {
        used = UsedChannels::Rgb;
    } else if (g) {
        used = UsedChannels::Rg;
    }
    if (source == CompressSource::Srgb && (used == UsedChannels::R || used == UsedChannels::Rg)) {
        used = UsedChannels::Rgb; // R and RG have no sRGB format
    }
    return used;
}

void Image::SrgbToLinear() {
    if (m_Pixels.empty()) {
        return;
    }
    if (m_Format == ImageFormat::Rgbah || m_Format == ImageFormat::Rgbh) {
        // Godot's _srgb2lin_hft4 and _srgb2lin_hft3, which it spreads over its worker pool by rows.
        ForEachHalfColor(m_Pixels, FormatPixelSize(m_Format), SrgbToLinearHalf);
        return;
    }
    if (m_Format != ImageFormat::Rgb8 && m_Format != ImageFormat::Rgba8) {
        return;
    }
    const std::size_t stride = FormatPixelSize(m_Format);
    for (std::size_t i = 0; i + stride <= m_Pixels.size(); i += stride) {
        for (std::size_t c = 0; c < 3; ++c) {
            m_Pixels[i + c] = kSrgbToLinear[m_Pixels[i + c]];
        }
    }
}

void Image::LinearToSrgb() {
    if (m_Pixels.empty()) {
        return;
    }
    if (m_Format == ImageFormat::Rgbah || m_Format == ImageFormat::Rgbh) {
        // Godot's _lin2srgb_hft4 and _lin2srgb_hft3.
        ForEachHalfColor(m_Pixels, FormatPixelSize(m_Format), LinearToSrgbHalf);
        return;
    }
    if (m_Format != ImageFormat::Rgb8 && m_Format != ImageFormat::Rgba8) {
        return;
    }
    const std::size_t stride = FormatPixelSize(m_Format);
    for (std::size_t i = 0; i + stride <= m_Pixels.size(); i += stride) {
        for (std::size_t c = 0; c < 3; ++c) {
            m_Pixels[i + c] = kLinearToSrgb[m_Pixels[i + c]];
        }
    }
}

void Image::PremultiplyAlpha() {
    if (m_Format != ImageFormat::Rgba8) {
        return; // nothing to premultiply
    }
    for (std::size_t i = 0; i < std::size_t(m_Width) * m_Height; ++i) {
        std::uint8_t *p = &m_Pixels[i * 4];
        for (int c = 0; c < 3; ++c) {
            p[c] = std::uint8_t((std::uint16_t(p[c]) * std::uint16_t(p[3]) + 255u) >> 8);
        }
    }
}

void Image::FixAlphaEdges() {
    if (m_Format != ImageFormat::Rgba8 || m_Pixels.empty()) {
        return;
    }
    const std::vector<std::uint8_t> source = m_Pixels;
    const int width = int(m_Width);
    const int height = int(m_Height);
    constexpr int kNoneFound = 0x7fffffff;
    for (int i = 0; i < height; ++i) {
        for (int j = 0; j < width; ++j) {
            const std::uint8_t *read = &source[std::size_t(i * width + j) * 4];
            if (read[3] >= kAlphaEdgeThreshold) {
                continue;
            }
            int closest = kNoneFound;
            std::uint8_t colour[3] = {0, 0, 0};
            for (int k = std::max(0, i - kAlphaEdgeRadius); k <= std::min(height - 1, i + kAlphaEdgeRadius); ++k) {
                for (int l = std::max(0, j - kAlphaEdgeRadius); l <= std::min(width - 1, j + kAlphaEdgeRadius); ++l) {
                    const int dy = i - k;
                    const int dx = j - l;
                    const int distance = dy * dy + dx * dx;
                    if (distance >= closest) {
                        continue;
                    }
                    const std::uint8_t *other = &source[std::size_t(k * width + l) * 4];
                    if (other[3] < kAlphaEdgeThreshold) {
                        continue;
                    }
                    closest = distance;
                    std::copy(other, other + 3, colour);
                }
            }
            if (closest != kNoneFound) {
                std::copy(colour, colour + 3, &m_Pixels[std::size_t(i * width + j) * 4]);
            }
        }
    }
}

void Image::NormalMapToXy() {
    // Godot's normal_map_to_xy: x into alpha, y into the colour, then grey and alpha.
    if (!Convert(ImageFormat::Rgba8).HasValue()) {
        return;
    }
    for (std::size_t i = 0; i + 4 <= m_Pixels.size(); i += 4) {
        m_Pixels[i + 3] = m_Pixels[i + 0];
        m_Pixels[i + 0] = m_Pixels[i + 1];
        m_Pixels[i + 2] = m_Pixels[i + 1];
    }
    (void)Convert(ImageFormat::La8);
}

Core::Result<void> Image::Compress(const ImageCodecs &codecs, CompressMode mode, CompressSource source,
                                   CompressProfile profile) {
    if (m_Pixels.empty() || IsFormatCompressed(m_Format)) {
        return CompressFromChannels(codecs, mode, UsedChannels::Rgba, profile); // fails with the reason
    }
    return CompressFromChannels(codecs, mode, DetectUsedChannels(source), profile);
}

Core::Result<void> Image::CompressFromChannels(const ImageCodecs &codecs, CompressMode mode, UsedChannels channels,
                                               CompressProfile profile) {
    if (m_Pixels.empty()) {
        return Core::Fail("image: cannot compress an empty image");
    }
    if (IsFormatCompressed(m_Format)) {
        return Core::Fail("image: already compressed (" + std::string(ImageFormatName(m_Format)) + ")");
    }
    // Godot's GPU path (compress_with_gpu: betsy on a RenderingDevice) is not taken: the CPU compressors stand for it.
    const auto unavailable = [](std::string_view codec) {
        return Core::Fail("image: no " + std::string(codec) + " compressor in this build");
    };
    switch (mode) {
    case CompressMode::S3tc:
        if (!codecs.compressBc) {
            return unavailable("S3TC");
        }
        return codecs.compressBc(*this, channels);
    case CompressMode::Etc:
        if (!codecs.compressEtc1) {
            return unavailable("ETC");
        }
        return codecs.compressEtc1(*this);
    case CompressMode::Etc2:
        if (!codecs.compressEtc2) {
            return unavailable("ETC2");
        }
        return codecs.compressEtc2(*this, channels);
    case CompressMode::Bptc:
        if (!codecs.compressBptc) {
            return unavailable("BPTC");
        }
        return codecs.compressBptc(*this, channels);
    case CompressMode::Astc:
        if (!codecs.compressAstc) {
            return unavailable("ASTC");
        }
        return codecs.compressAstc(*this, channels, profile);
    }
    return Core::Fail("image: no compress mode " + std::to_string(int(mode)));
}

Core::Result<void> Image::Decompress(const ImageCodecs &codecs) {
    const ImageFormat format = m_Format;
    if (((format >= ImageFormat::Dxt1 && format <= ImageFormat::RgtcRg) || format == ImageFormat::Dxt5RaAsRg) &&
        codecs.decompressBc) {
        codecs.decompressBc(*this);
    } else if (format >= ImageFormat::BptcRgba && format <= ImageFormat::BptcRgbfu && codecs.decompressBptc) {
        codecs.decompressBptc(*this);
    } else if (format == ImageFormat::Etc && codecs.decompressEtc1) {
        codecs.decompressEtc1(*this);
    } else if (format >= ImageFormat::Etc2R11 && format <= ImageFormat::Etc2RaAsRg && codecs.decompressEtc2) {
        codecs.decompressEtc2(*this);
    } else if (((format >= ImageFormat::Astc4x4 && format <= ImageFormat::Astc8x8Hdr) ||
                (format >= ImageFormat::Astc6x6 && format <= ImageFormat::Astc6x6Hdr)) &&
               codecs.decompressAstc) {
        codecs.decompressAstc(*this);
    } else {
        return Core::Fail("image: no decompressor for " + std::string(ImageFormatName(format))); // ERR_UNAVAILABLE
    }
    return {};
}

namespace {

// Godot's ERR_FAIL_* text, for the functions that return nothing.
void PrintImageError(const char *function, std::string_view error) {
    RUNIC_LOG_ERROR("RUNIC: image: {} (at {})", error, function);
}

// Godot's _repeat_pixel_over_subsequent_memory: the first pixel copied over the next ones, doubling the copy each time.
void RepeatPixelOverSubsequentMemory(std::uint8_t *pixel, std::size_t pixelSize, std::size_t count) {
    std::size_t offset = 1;
    for (std::size_t stride = 1; offset + stride <= count; stride *= 2) {
        std::memcpy(pixel + offset * pixelSize, pixel, stride * pixelSize);
        offset += stride;
    }
    if (offset < count) {
        std::memcpy(pixel + offset * pixelSize, pixel, (count - offset) * pixelSize);
    }
}

} // namespace

void Image::Fill(Math::Vec4 color) {
    if (m_Pixels.empty()) {
        return;
    }
    if (IsFormatCompressed(m_Format)) {
        PrintImageError("Fill", "Cannot fill in compressed image formats.");
        return;
    }

    std::uint8_t *dstDataPtr = m_Pixels.data();
    const std::size_t pixelSize = FormatPixelSize(m_Format);
    const std::size_t pixelCount = m_Pixels.size() / pixelSize;

    // Put first pixel with the format-aware API.
    SetColorAt(dstDataPtr, 0, color);

    RepeatPixelOverSubsequentMemory(dstDataPtr, pixelSize, pixelCount);
}

void Image::ConvertRaRgba8ToRg() {
    if (m_Format != ImageFormat::Rgba8) {
        PrintImageError("ConvertRaRgba8ToRg", "Condition \"format != FORMAT_RGBA8\" is true.");
        return;
    }
    if (m_Pixels.empty()) {
        PrintImageError("ConvertRaRgba8ToRg", "Condition \"data.is_empty()\" is true.");
        return;
    }

    constexpr std::uint8_t kNoBlue = 0;
    constexpr std::uint8_t kOpaque = 255;
    const std::size_t s = m_Pixels.size();
    std::uint8_t *w = m_Pixels.data();
    for (std::size_t i = 0; i < s; i += 4) {
        w[i + 1] = w[i + 3];
        w[i + 2] = kNoBlue;
        w[i + 3] = kOpaque;
    }
}

void Image::Rotate90(ClockDirection direction) {
    if (IsFormatCompressed(m_Format)) {
        PrintImageError("Rotate90", "Cannot rotate in compressed image formats.");
        return;
    }
    if (m_Width <= 0) {
        PrintImageError("Rotate90", "The Image width specified (" + std::to_string(m_Width) +
                                        " pixels) must be greater than 0 pixels.");
        return;
    }
    if (m_Height <= 0) {
        PrintImageError("Rotate90", "The Image height specified (" + std::to_string(m_Height) +
                                        " pixels) must be greater than 0 pixels.");
        return;
    }

    bool usedMipmaps = HasMipmaps();
    if (usedMipmaps) {
        ClearMipmaps();
    }

    // In-place 90 degrees rotation by following the permutation cycles.
    {
        // Explanation by example (clockwise):
        //
        //  abc      da
        //  def  ->  eb
        //           fc
        //
        // In memory:
        //  012345    012345
        //  abcdef -> daebfc
        //
        // Permutation cycles:
        //  (0  --a-->  1  --b-->  3  --d-->  0)
        //  (2  --c-->  5  --f-->  4  --e-->  2)
        //
        // Applying cycles (backwards):
        //  0->s  s=a (store)
        //  3->0  abcdef -> dbcdef
        //  1->3  dbcdef -> dbcbef
        //  s->1  dbcbef -> dacbef
        //
        //  2->s  s=c
        //  4->2  dacbef -> daebef
        //  5->4  daebef -> daebff
        //  s->5  daebff -> daebfc

        const int w = int(m_Width);
        const int h = int(m_Height);
        const int size = w * h;

        std::uint8_t *dataPtr = m_Pixels.data();
        std::uint32_t pixelSize = FormatPixelSize(m_Format);

        // Godot's single_pixel_buffer: the largest pixel (RGBAF) is 16 bytes.
        constexpr std::size_t kLargestPixelSize = 16;
        std::uint8_t singlePixelBuffer[kLargestPixelSize];

        // Godot's PREV_INDEX_IN_CYCLE macro.
        const auto prevIndexInCycle = [&](int index) {
            return direction == ClockDirection::Clockwise ? ((h - 1 - (index % h)) * w + (index / h))
                                                          : ((index % h) * w + (w - 1 - (index / h)));
        };

        if (w == h) { // Square case, 4-length cycles only (plus irrelevant thus skipped 1-length cycle in the middle
                      // for odd-sized squares).
            // Godot's cycle: the pixel and the three that take its place in turn.
            constexpr int kCycleMoves = 3;
            for (int y = 0; y < h / 2; y++) {
                for (int x = 0; x < (w + 1) / 2; x++) {
                    int current = y * w + x;
                    std::memcpy(singlePixelBuffer, dataPtr + current * pixelSize, pixelSize);
                    for (int i = 0; i < kCycleMoves; i++) {
                        int prev = prevIndexInCycle(current);
                        std::memcpy(dataPtr + current * pixelSize, dataPtr + prev * pixelSize, pixelSize);
                        current = prev;
                    }
                    std::memcpy(dataPtr + current * pixelSize, singlePixelBuffer, pixelSize);
                }
            }
        } else { // Rectangular case (w != h), kinda unpredictable cycles.
            int permutedPixelsCount = 0;

            for (int i = 0; i < size; i++) {
                int prev = prevIndexInCycle(i);
                if (prev == i) {
                    // 1-length cycle, pixel remains at the same index.
                    permutedPixelsCount++;
                    continue;
                }

                // Check whether we already processed this cycle.
                // We iterate over it and if we'll find an index smaller than `i` then we already
                // processed this cycle because we always start at the smallest index in the cycle.
                // TODO: Improve this naive approach, can be done better.
                while (prev > i) {
                    prev = prevIndexInCycle(prev);
                }
                if (prev < i) {
                    continue;
                }

                // Save the in-cycle pixel with the smallest index (`i`).
                std::memcpy(singlePixelBuffer, dataPtr + i * pixelSize, pixelSize);

                // Overwrite pixels one by one by the preceding pixel in the cycle.
                int current = i;
                prev = prevIndexInCycle(current);
                while (prev != i) {
                    std::memcpy(dataPtr + current * pixelSize, dataPtr + prev * pixelSize, pixelSize);
                    permutedPixelsCount++;

                    current = prev;
                    prev = prevIndexInCycle(current);
                };

                // Overwrite the remaining pixel in the cycle by the saved pixel with the smallest index.
                std::memcpy(dataPtr + current * pixelSize, singlePixelBuffer, pixelSize);
                permutedPixelsCount++;

                if (permutedPixelsCount == size) {
                    break;
                }
            }

            m_Width = std::uint32_t(h);
            m_Height = std::uint32_t(w);
        }
    }

    if (usedMipmaps) {
        (void)GenerateMipmaps();
    }
}

Image3DValidateError Image::Validate3dImage(ImageFormat format, std::uint32_t width, std::uint32_t height,
                                            std::uint32_t depth, bool mipmaps, std::span<const Image> images) {
    std::uint32_t w = width;
    std::uint32_t h = height;
    std::uint32_t d = depth;

    std::size_t arrOfs = 0;
    // We use the format block size to ensure block-compressed images can be used as mipmaps.
    // This is a hacky solution that should be handled better in the future.
    const std::uint32_t block = FormatBlockSize(format);

    while (true) {
        for (std::uint32_t i = 0; i < d; i++) {
            const std::size_t idx = i + arrOfs;
            if (idx >= images.size()) {
                return Image3DValidateError::MissingImages;
            }
            if (images[idx].IsEmpty()) {
                return Image3DValidateError::ImageEmpty;
            }
            if (images[idx].Format() != format) {
                return Image3DValidateError::ImageFormatMismatch;
            }
            if (std::max(images[idx].Width(), block) != std::max(w, block) ||
                std::max(images[idx].Height(), block) != std::max(h, block)) {
                return Image3DValidateError::ImageSizeMismatch;
            }
            if (images[idx].HasMipmaps()) {
                return Image3DValidateError::ImageHasMipmaps;
            }
        }

        arrOfs += d;

        if (!mipmaps) {
            break;
        }

        if (w == 1 && h == 1 && d == 1) {
            break;
        }

        w = std::max(1u, w >> 1);
        h = std::max(1u, h >> 1);
        d = std::max(1u, d >> 1);
    }

    if (arrOfs != images.size()) {
        return Image3DValidateError::ExtraImages;
    }

    return Image3DValidateError::Ok;
}

std::string_view Image::Get3dImageValidationErrorText(Image3DValidateError error) {
    switch (error) {
    case Image3DValidateError::Ok:
        return "Ok";
    case Image3DValidateError::ImageEmpty:
        return "Empty Image found";
    case Image3DValidateError::MissingImages:
        return "Missing Images";
    case Image3DValidateError::ExtraImages:
        return "Too many Images";
    case Image3DValidateError::ImageSizeMismatch:
        return "Image size mismatch";
    case Image3DValidateError::ImageFormatMismatch:
        return "Image format mismatch";
    case Image3DValidateError::ImageHasMipmaps:
        return "Image has included mipmaps";
    }
    return {};
}

namespace {

// Godot's _get_dst_image_size for a target mipmap: the bytes of the levels before it (mipmap 0 is the first level
// below the image), each stored in whole blocks, the levels shrinking down to 1x1; the target's size when asked.
std::size_t DstImageSize(std::uint32_t width, std::uint32_t height, ImageFormat format, std::uint32_t mipmaps,
                         std::uint32_t *outMmWidth, std::uint32_t *outMmHeight) {
    std::size_t size = 0;
    std::uint32_t w = width;
    std::uint32_t h = height;
    std::uint32_t mm = 0;
    const std::uint32_t pixsize = FormatPixelSize(format);
    const std::uint32_t block = FormatBlockSize(format);
    // Technically, you can still compress up to 1 px no matter the format.
    constexpr std::uint32_t kMinSide = 1;

    while (true) {
        const std::uint64_t bw = w % block != 0 ? w + (block - w % block) : w;
        const std::uint64_t bh = h % block != 0 ? h + (block - h % block) : h;
        std::uint64_t s = bw * bh;
        s *= pixsize;
        s = FormatPixelsShifted(format, s);
        size += s;

        w = std::max(kMinSide, w >> 1);
        h = std::max(kMinSide, h >> 1);

        if (mm == mipmaps) {
            break;
        }
        mm++;
    }

    if (outMmWidth) {
        *outMmWidth = w;
    }
    if (outMmHeight) {
        *outMmHeight = h;
    }
    return size;
}

} // namespace

std::size_t Image::GetImageMipmapOffset(std::uint32_t width, std::uint32_t height, ImageFormat format,
                                        std::uint32_t mipmap) {
    if (mipmap == 0) {
        return 0;
    }
    return DstImageSize(width, height, format, mipmap - 1, nullptr, nullptr);
}

std::size_t Image::GetImageMipmapOffsetAndDimensions(std::uint32_t width, std::uint32_t height, ImageFormat format,
                                                     std::uint32_t mipmap, std::uint32_t &outWidth,
                                                     std::uint32_t &outHeight) {
    if (mipmap == 0) {
        outWidth = width;
        outHeight = height;
        return 0;
    }
    return DstImageSize(width, height, format, mipmap - 1, &outWidth, &outHeight);
}

} // namespace Runic::Core
