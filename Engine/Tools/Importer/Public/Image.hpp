#pragma once
/**************************************************************************/
/*  image.h                                                               */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), core/io/image.h; rewritten in Runic types.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "Math.hpp"
#include "Result.hpp"

// An image as the Importer handles it (IMP-1): Godot's Image, the part an import needs. Its pixel formats, in Godot's
// order; the size of every mipmap level and where it starts; conversion between the uncompressed formats; mipmaps
// (sRGB-aware, renormalized for normal maps); what the alpha and the channels hold; the fixes Godot's texture import
// applies (sRGB to linear, alpha edges, normal maps to two channels); and compression to the GPU formats through the
// compressors Godot calls (etcpak, ConvectionKernels, astc-encoder), chosen from the channels in use.
//
// The pixels are the image's own bytes: every level, the largest first, packed as the format says. A colour is RGBA in
// floats (Math::Vec4: x red, y green, z blue, w alpha).
namespace Runic::Importer {

// Godot's Image::Format, in its order.
enum class ImageFormat : std::uint8_t {
    L8,
    La8,
    R8,
    Rg8,
    Rgb8,
    Rgba8,
    Rgba4444,
    Rgb565,
    Rf,
    Rgf,
    Rgbf,
    Rgbaf,
    Rh,
    Rgh,
    Rgbh,
    Rgbah,
    Rgbe9995,
    Dxt1,
    Dxt3,
    Dxt5,
    RgtcR,
    RgtcRg,
    BptcRgba,
    BptcRgbf,
    BptcRgbfu,
    Etc,
    Etc2R11,
    Etc2R11s,
    Etc2Rg11,
    Etc2Rg11s,
    Etc2Rgb8,
    Etc2Rgba8,
    Etc2Rgb8a1,
    Etc2RaAsRg,
    Dxt5RaAsRg,
    Astc4x4,
    Astc4x4Hdr,
    Astc8x8,
    Astc8x8Hdr,
    R16,
    Rg16,
    Rgb16,
    Rgba16,
    R16i,
    Rg16i,
    Rgb16i,
    Rgba16i,
};
inline constexpr std::size_t kImageFormatCount = 47;

// Which channels hold something (Godot's UsedChannels): L is grey, LA grey with alpha.
enum class UsedChannels : std::uint8_t { L, La, R, Rg, Rgb, Rgba };

// The GPU format family a compression writes (Godot's CompressMode).
enum class CompressMode : std::uint8_t {
    S3tc, // DXT1, DXT5, RGTC: desktop
    Etc,  // ETC1
    Etc2, // ETC2 and EAC: mobile
    Bptc, // BC7 and BC6H: desktop, high quality
    Astc, // mobile, high quality
};

// What the pixels are (Godot's CompressSource): colour in sRGB, a normal map, or anything else.
enum class CompressSource : std::uint8_t { Generic, Srgb, Normal };

// ASTC's block size (Godot's ASTCFormat).
enum class AstcFormat : std::uint8_t { Block4x4, Block8x8 };

// Godot's format names (for messages and the cache's text): "RGBA8", "DXT5 RGBA8", "BPTC_RGBA".
std::string_view ImageFormatName(ImageFormat format) noexcept;

// Bytes per pixel of an uncompressed format; of a compressed one, of the block's pixels (Godot's
// get_format_pixel_size).
std::uint32_t FormatPixelSize(ImageFormat format) noexcept;
// The side of a compressed format's block in pixels (4 or 8); 1 when uncompressed.
std::uint32_t FormatBlockSize(ImageFormat format) noexcept;
bool IsFormatCompressed(ImageFormat format) noexcept;
// The number of levels below the first down to 1x1 (Godot's get_image_required_mipmaps).
std::uint32_t RequiredMipmaps(std::uint32_t width, std::uint32_t height, ImageFormat format) noexcept;
// The bytes of an image of that size, with or without its mipmaps (Godot's get_image_data_size).
std::size_t ImageDataSize(std::uint32_t width, std::uint32_t height, ImageFormat format, bool mipmaps) noexcept;

// One level: where it starts in the pixels, its bytes and its size.
struct MipmapLevel {
    std::size_t offset = 0;
    std::size_t size = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

class Image {
  public:
    // Up to 16384 pixels a side (Godot's MAX_WIDTH and MAX_HEIGHT).
    static constexpr std::uint32_t kMaxSide = 16384;

    Image() = default;
    // An image of that size and format, its pixels zero; mipmaps: every level down to 1x1.
    static Core::Result<Image> Create(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format);
    // An image over its pixels, which must be exactly ImageDataSize bytes.
    static Core::Result<Image> FromData(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format,
                                        std::vector<std::uint8_t> pixels);

    std::uint32_t Width() const noexcept { return m_Width; }
    std::uint32_t Height() const noexcept { return m_Height; }
    ImageFormat Format() const noexcept { return m_Format; }
    bool HasMipmaps() const noexcept { return m_Mipmaps; }
    // Levels below the first; 0 without mipmaps.
    std::uint32_t MipmapCount() const noexcept;
    bool IsEmpty() const noexcept { return m_Pixels.empty(); }
    std::span<const std::uint8_t> Pixels() const noexcept { return m_Pixels; }
    // Level 0 is the image itself.
    MipmapLevel Level(std::uint32_t level) const noexcept;

    // Another uncompressed format; nothing when the image is compressed (Godot's convert).
    Core::Result<void> Convert(ImageFormat format);
    // Every level down to 1x1 from the first, by averaging 2x2 (in linear light for sRGB colour when asked; a normal
    // map's levels renormalized). Fails for a compressed image (Godot's generate_mipmaps).
    Core::Result<void> GenerateMipmaps(bool renormalize = false);
    void ClearMipmaps();
    // A normal map's vectors back to unit length (Godot's normalize).
    void Normalize();

    // Whether the alpha is all opaque, only 0 or 255 (a bit), or blended (Godot's detect_alpha).
    enum class Alpha : std::uint8_t { None, Bit, Blend };
    Alpha DetectAlpha() const;
    // Which channels hold something (Godot's detect_used_channels); source Srgb reads grey as L.
    UsedChannels DetectUsedChannels(CompressSource source = CompressSource::Generic) const;

    // Godot's import fixes, in place on an uncompressed 8-bit image.
    void SrgbToLinear();
    void LinearToSrgb();
    void PremultiplyAlpha();
    // Transparent pixels take the colour of their nearest opaque neighbour, so filtering does not darken edges.
    void FixAlphaEdges();
    // A normal map's X and Y into red and green (Godot's normal_map_to_xy, for RGTC and EAC two-channel formats).
    void NormalMapToXy();

    // Compresses every level into a GPU format chosen from the mode and the channels (Godot's compress_from_channels).
    // Fails for an image already compressed, too small, or a mode the build lacks.
    Core::Result<void> Compress(CompressMode mode, CompressSource source = CompressSource::Generic,
                                AstcFormat astc = AstcFormat::Block4x4);
    Core::Result<void> CompressFromChannels(CompressMode mode, UsedChannels channels,
                                            AstcFormat astc = AstcFormat::Block4x4);

    // One pixel of the first level of an uncompressed image (Godot's get_pixel and set_pixel).
    Math::Vec4 PixelAt(std::uint32_t x, std::uint32_t y) const;
    void SetPixel(std::uint32_t x, std::uint32_t y, Math::Vec4 color);

    // Replaces the pixels and format at once: the compressors' result (they keep the size and the mipmaps).
    void SetData(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format,
                 std::vector<std::uint8_t> pixels);

  private:
    Math::Vec4 ColorAt(std::size_t offset) const;
    void SetColorAt(std::size_t offset, Math::Vec4 color);

    std::uint32_t m_Width = 0;
    std::uint32_t m_Height = 0;
    bool m_Mipmaps = false;
    ImageFormat m_Format = ImageFormat::L8;
    std::vector<std::uint8_t> m_Pixels;
};

} // namespace Runic::Importer
