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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/io/image.h, core/math/math_defs.h; rewritten in Runic types.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Math.hpp"
#include "Result.hpp"

// Godot's Image (core/io/image), in Core where Godot keeps it: the Importer, the Cooker and the Renderer all read it
// (IMP-1, IMP-3; moved from Runic::Importer by REN-6 checkpoint 1, step 5, D91). Its pixel formats, in Godot's order;
// the size of every mipmap level and where it starts; conversion between the uncompressed formats; mipmaps
// (renormalized for normal maps, their alpha-test coverage kept when asked); resizing with Godot's filters; what the
// alpha and the channels hold; the fixes Godot's texture import applies (sRGB to linear, alpha edges, normal maps to
// two channels); filling; the 3D images' validation; compression to the GPU formats and decompression from them. Godot
// 4.8.
//
// Godot's codecs are modules that set Image's static hooks when the engine starts (its compressors in editor builds,
// its decompressors in every build). Here the caller gives them as a table (ImageCodecs, no globals): the Importer's
// compressors (etcpak, ConvectionKernels, astc-encoder) and the Renderer's decompressors (bcdec, etcpak, astc-encoder).
//
namespace Runic::Core {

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
    Astc6x6,
    Astc6x6Hdr,
};
inline constexpr std::size_t kImageFormatCount = 49;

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

// How hard a compression packs (Godot's CompressProfile; ASTC reads it: 4x4, 6x6 or 8x8 blocks). Automatic picks from
// the channels in use.
enum class CompressProfile : std::uint8_t { Automatic, MaxQuality, Compressed, MaxCompression };

// How a resize samples (Godot's Interpolation, in its order).
enum class Interpolation : std::uint8_t { Nearest, Bilinear, Cubic, Trilinear, Lanczos };

// Godot's ClockDirection (math_defs.h): which way rotate_90 turns.
enum class ClockDirection : std::uint8_t { Clockwise, Counterclockwise };

// Godot's format names (for messages and the cache's text): "RGBA8", "DXT5 RGBA8", "BPTC_RGBA".
std::string_view ImageFormatName(ImageFormat format) noexcept;

// Bytes per pixel of an uncompressed format; of a compressed one, of the block's pixels (Godot's
// get_format_pixel_size).
std::uint32_t FormatPixelSize(ImageFormat format) noexcept;
// The side of a compressed format's block in pixels (4, 6 or 8); 1 when uncompressed.
std::uint32_t FormatBlockSize(ImageFormat format) noexcept;
// The bytes of that many pixels' worth of FormatPixelSize: compressed formats pack below a byte a pixel (Godot's
// get_format_pixels_shifted).
std::uint64_t FormatPixelsShifted(ImageFormat format, std::uint64_t pixels) noexcept;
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

class Image;

// Godot's codec hooks (Image::_image_compress_*_func, _image_decompress_*), as a table the caller gives (D91). An unset
// entry is a codec the build lacks: Compress fails and Decompress does nothing for its formats, as Godot's do.
struct ImageCodecs {
    // Godot's _image_compress_bc_func (DXT1, DXT5, RGTC by the channels), _image_compress_bptc_func (BC7, BC6H),
    // _image_compress_etc1_func, _image_compress_etc2_func (ETC2 and EAC by the channels) and
    // _image_compress_astc_func (the block size by the profile).
    Core::Result<void> (*compressBc)(Image &image, UsedChannels channels) = nullptr;
    Core::Result<void> (*compressBptc)(Image &image, UsedChannels channels) = nullptr;
    Core::Result<void> (*compressEtc1)(Image &image) = nullptr;
    Core::Result<void> (*compressEtc2)(Image &image, UsedChannels channels) = nullptr;
    Core::Result<void> (*compressAstc)(Image &image, UsedChannels channels, CompressProfile profile) = nullptr;
    // Godot's _image_decompress_bc (DXT and RGTC), _image_decompress_bptc, _image_decompress_etc1,
    // _image_decompress_etc2 (ETC2 and EAC) and _image_decompress_astc.
    void (*decompressBc)(Image &image) = nullptr;
    void (*decompressBptc)(Image &image) = nullptr;
    void (*decompressEtc1)(Image &image) = nullptr;
    void (*decompressEtc2)(Image &image) = nullptr;
    void (*decompressAstc)(Image &image) = nullptr;
};

// Godot's Image3DValidateError: why the images of a 3D texture (its depth slices, then each mipmap's) do not fit it.
enum class Image3DValidateError : std::uint8_t {
    Ok,
    ImageEmpty,
    MissingImages,
    ExtraImages,
    ImageSizeMismatch,
    ImageFormatMismatch,
    ImageHasMipmaps,
};

class Image {
  public:
    // Up to 16384 pixels a side (Godot's MAX_WIDTH and MAX_HEIGHT).
    static constexpr std::uint32_t kMaxSide = 16384;
    // At most 16384 squared pixels in all (Godot's MAX_PIXELS).
    static constexpr std::uint64_t kMaxPixels = std::uint64_t(kMaxSide) * kMaxSide;
    // The alpha a mipmap's coverage is measured against, unless another is asked (Godot's default).
    static constexpr float kDefaultAlphaTestThreshold = 0.5f;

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
    // Every level down to 1x1 from the first, each pixel the average of 2x2 (a normal map's levels renormalized when
    // asked). With preserveAlphaTestCoverage, each level's alpha is scaled so as much of it passes alphaTestThreshold
    // as of the first level. Fails for a compressed image (Godot's generate_mipmaps).
    Core::Result<void> GenerateMipmaps(bool renormalize = false, bool preserveAlphaTestCoverage = false,
                                       float alphaTestThreshold = kDefaultAlphaTestThreshold);
    void ClearMipmaps();
    // A normal map's vectors back to unit length (Godot's normalize).
    void Normalize();

    // A new size, sampled as asked; the mipmaps are made again when there were any. Fails for a compressed image or a
    // size outside 1..kMaxSide (Godot's resize).
    Core::Result<void> Resize(std::uint32_t width, std::uint32_t height,
                              Interpolation interpolation = Interpolation::Bilinear);
    // Up to the next powers of two, square when asked (Godot's resize_to_po2).
    Core::Result<void> ResizeToPo2(bool square = false, Interpolation interpolation = Interpolation::Bilinear);
    bool IsSizePo2() const noexcept;

    // Whether the alpha is all opaque, only 0 or 255 (a bit), or blended (Godot's detect_alpha).
    enum class Alpha : std::uint8_t { None, Bit, Blend };
    Alpha DetectAlpha() const;
    // Which channels hold something (Godot's detect_used_channels); source Srgb reads grey as L.
    UsedChannels DetectUsedChannels(CompressSource source = CompressSource::Generic) const;

    // Godot's import fixes, in place on an uncompressed 8-bit image (the sRGB curve also on RGBH and RGBAH).
    void SrgbToLinear();
    void LinearToSrgb();
    void PremultiplyAlpha();
    // Transparent pixels take the colour of their nearest opaque neighbour, so filtering does not darken edges.
    void FixAlphaEdges();
    // A normal map's X and Y into red and green (Godot's normal_map_to_xy, for RGTC and EAC two-channel formats).
    void NormalMapToXy();

    // Compresses every level into a GPU format chosen from the mode and the channels (Godot's compress_from_channels),
    // through the codecs' compressor for the mode. Fails for an image already compressed, too small, or a mode the
    // codecs lack.
    Core::Result<void> Compress(const ImageCodecs &codecs, CompressMode mode,
                                CompressSource source = CompressSource::Generic,
                                CompressProfile profile = CompressProfile::Automatic);
    Core::Result<void> CompressFromChannels(const ImageCodecs &codecs, CompressMode mode, UsedChannels channels,
                                            CompressProfile profile = CompressProfile::Automatic);
    // Back to an uncompressed format through the codecs' decompressor for the image's format (Godot's decompress):
    // RGBA8 for DXT, BC7, ETC and ASTC LDR, R8 and RG8 for RGTC, RGBH for BC6H and ASTC HDR. Fails when the image is
    // not compressed or the codecs lack its decompressor.
    Core::Result<void> Decompress(const ImageCodecs &codecs);

    // Every pixel of every level the colour (Godot's fill); nothing on an empty image, refused on a compressed one.
    void Fill(Math::Vec4 color);
    // A quarter turn in place, each level made again when there were mipmaps (Godot's rotate_90); refused on a
    // compressed image.
    void Rotate90(ClockDirection direction);
    // A RGBA8 image whose red and alpha hold red and green (the DXT5 and ETC2 "RA as RG" formats decompressed) back
    // to red and green (Godot's convert_ra_rgba8_to_rg).
    void ConvertRaRgba8ToRg();

    // Whether the images make a 3D texture of that format and size: depth images, then each mipmap's, each without
    // mipmaps of its own (Godot's validate_3d_image), and the error's text (get_3d_image_validation_error_text).
    static Image3DValidateError Validate3dImage(ImageFormat format, std::uint32_t width, std::uint32_t height,
                                                std::uint32_t depth, bool mipmaps, std::span<const Image> images);
    static std::string_view Get3dImageValidationErrorText(Image3DValidateError error);

    // Where a mipmap starts in an image of that size and format, and its size (Godot's get_image_mipmap_offset and
    // get_image_mipmap_offset_and_dimensions: levels shrink down to 1x1, each stored in whole blocks).
    static std::size_t GetImageMipmapOffset(std::uint32_t width, std::uint32_t height, ImageFormat format,
                                            std::uint32_t mipmap);
    static std::size_t GetImageMipmapOffsetAndDimensions(std::uint32_t width, std::uint32_t height, ImageFormat format,
                                                         std::uint32_t mipmap, std::uint32_t &outWidth,
                                                         std::uint32_t &outHeight);

    // One pixel of the first level of an uncompressed image (Godot's get_pixel and set_pixel).
    Math::Vec4 PixelAt(std::uint32_t x, std::uint32_t y) const;
    void SetPixel(std::uint32_t x, std::uint32_t y, Math::Vec4 color);

    // Replaces the pixels and format at once: the compressors' result (they keep the size and the mipmaps).
    void SetData(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format,
                 std::vector<std::uint8_t> pixels);

  private:
    // Godot's _get_color_at_ofs and _set_color_at_ofs: the pixel at that index from base, in the image's format.
    Math::Vec4 ColorAt(const std::uint8_t *base, std::size_t offset) const;
    void SetColorAt(std::uint8_t *base, std::size_t offset, Math::Vec4 color);
    Math::Vec4 ColorAt(std::size_t offset) const { return ColorAt(m_Pixels.data(), offset); }
    void SetColorAt(std::size_t offset, Math::Vec4 color) { SetColorAt(m_Pixels.data(), offset, color); }

    // Godot's _alpha_test_coverage, _scale_alpha_to_coverage and _scale_mipmap_alpha_bias, on one level from dst.
    float AlphaTestCoverage(const std::uint8_t *dst, std::uint32_t width, std::uint32_t height, float alphaRef,
                            float alphaScale) const;
    void ScaleAlphaToCoverage(std::uint8_t *dst, std::uint32_t width, std::uint32_t height, float desiredCoverage,
                              float alphaRef);
    void ScaleMipmapAlphaBias(std::uint8_t *dst, std::uint32_t width, std::uint32_t height, float scale, float bias);

    std::uint32_t m_Width = 0;
    std::uint32_t m_Height = 0;
    bool m_Mipmaps = false;
    ImageFormat m_Format = ImageFormat::L8;
    std::vector<std::uint8_t> m_Pixels;
};

} // namespace Runic::Core
