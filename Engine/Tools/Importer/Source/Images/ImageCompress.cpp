/**************************************************************************/
/*  image_compress_etcpak.cpp                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/etcpak/image_compress_etcpak.cpp; rewritten in
// Runic types. Runic: also derived from modules/cvtt/image_compress_cvtt.cpp and
// modules/astcenc/image_compress_astcenc.cpp. IMP-1: Godot's calls into the GPU-format compressors, on the CPU: etcpak
// (BC1, BC3, BC4, BC5, ETC1, ETC2, EAC), ConvectionKernels (BC7, BC6H) and astc-encoder (ASTC 4x4, 6x6 and 8x8 by the
// profile, IMP-3); as of 4.8 each resizes a first level that is not whole blocks up to them (nearest). Godot runs
// ConvectionKernels' rows on its worker pool; here they run one after another (the Importer's jobs run in parallel
// instead). Godot's modules set Image's compress hooks when the editor starts; here ImageCompressors() gives them as
// Core's codec table (REN-6 checkpoint 1, step 5, D93).

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <ConvectionKernels.h>
#include <ProcessDxtc.hpp>
#include <ProcessRGB.hpp>
#include <astcenc.h>

#include "Image.hpp"
#include "ImageCompressors.hpp"

namespace Runic::Importer {

namespace {

using Core::CompressProfile;
using Core::Image;
using Core::ImageDataSize;
using Core::ImageFormat;
using Core::ImageFormatName;
using Core::Interpolation;
using Core::MipmapLevel;
using Core::RequiredMipmaps;
using Core::UsedChannels;

// A compressed format's block side; ASTC 6x6's and 8x8's.
constexpr std::uint32_t kBlockSide = 4;
constexpr std::uint32_t kMediumBlockSide = 6;
constexpr std::uint32_t kLargeBlockSide = 8;

constexpr std::size_t kRgbaBytes = 4;
constexpr std::size_t kBlockPixels = kBlockSide * kBlockSide;
// A compressed level's offset must be a multiple of this (etcpak writes through a uint64_t pointer).
constexpr std::size_t kBlockAlignment = 8;
// ConvectionKernels: BC7 at Godot's quality (5), 16 bytes a block; BC6H reads RGB halves with a 1.0 alpha.
constexpr int kBc7Quality = 5;
constexpr std::size_t kBptcBlockBytes = 16;
constexpr std::size_t kRgbHalfBytes = 6;
constexpr std::uint16_t kHalfOne = 0x3c00;
// astc-encoder: Godot's quality and one thread a context.
const float kAstcQuality = ASTCENC_PRE_MEDIUM;
constexpr unsigned int kAstcThreads = 1;
constexpr unsigned int kAstcThreadIndex = 0;
constexpr unsigned int kAstcDepth = 1;
constexpr unsigned int kAstcFlags = 0;
constexpr std::size_t kAstcBlockBytes = 16;
// etcpak's ETC2 heuristics, on as Godot calls them.
constexpr bool kEtcHeuristics = true;

// Godot's EtcpakType, the ones its import uses.
enum class EtcpakType : std::uint8_t { Etc1, Etc2, Etc2Alpha, Etc2R, Etc2Rg, Dxt1, Dxt5, RgtcR, RgtcRg };

ImageFormat TargetOf(EtcpakType type) {
    switch (type) {
    case EtcpakType::Etc1:
        return ImageFormat::Etc;
    case EtcpakType::Etc2:
        return ImageFormat::Etc2Rgb8;
    case EtcpakType::Etc2Alpha:
        return ImageFormat::Etc2Rgba8;
    case EtcpakType::Etc2R:
        return ImageFormat::Etc2R11;
    case EtcpakType::Etc2Rg:
        return ImageFormat::Etc2Rg11;
    case EtcpakType::Dxt1:
        return ImageFormat::Dxt1;
    case EtcpakType::Dxt5:
        return ImageFormat::Dxt5;
    case EtcpakType::RgtcR:
        return ImageFormat::RgtcR;
    case EtcpakType::RgtcRg:
        return ImageFormat::RgtcRg;
    }
    return ImageFormat::Dxt5;
}

// The level of the source, padded to whole blocks by smearing its last column and row (Godot's padding).
template <class Pixel>
std::vector<Pixel> PaddedLevel(const std::uint8_t *source, std::uint32_t width, std::uint32_t height,
                               std::uint32_t paddedWidth, std::uint32_t paddedHeight, std::size_t pixelBytes) {
    std::vector<Pixel> padded(std::size_t(paddedWidth) * paddedHeight * (pixelBytes / sizeof(Pixel)));
    auto *out = reinterpret_cast<std::uint8_t *>(padded.data());
    std::uint32_t y = 0;
    for (; y < height; ++y) {
        std::uint32_t x = 0;
        for (; x < width; ++x) {
            std::memcpy(out + (std::size_t(paddedWidth) * y + x) * pixelBytes,
                        source + (std::size_t(width) * y + x) * pixelBytes, pixelBytes);
        }
        for (; x < paddedWidth; ++x) { // smear in x
            std::memcpy(out + (std::size_t(paddedWidth) * y + x) * pixelBytes,
                        out + (std::size_t(paddedWidth) * y + x - 1) * pixelBytes, pixelBytes);
        }
    }
    for (; y < paddedHeight; ++y) { // then in y
        std::memcpy(out + std::size_t(paddedWidth) * y * pixelBytes,
                    out + std::size_t(paddedWidth) * (y - 1) * pixelBytes, std::size_t(paddedWidth) * pixelBytes);
    }
    return padded;
}

// Godot's rounding of the first level up to whole 4x4 blocks.
std::uint32_t BlockAligned(std::uint32_t side) { return (side + 3) & ~3u; }
// Up to whole blocks of any side (the ASTC sizes).
std::uint32_t BlockAligned(std::uint32_t side, std::uint32_t block) {
    return (side % block) != 0 ? side + (block - (side % block)) : side;
}

bool IsHdr(ImageFormat format) { return format >= ImageFormat::Rf && format <= ImageFormat::Rgbe9995; }

// Godot's detect_signed: any negative component of a float or half image.
bool DetectSigned(const Image &image) {
    for (std::uint32_t y = 0; y < image.Height(); ++y) {
        for (std::uint32_t x = 0; x < image.Width(); ++x) {
            const Math::Vec4 c = image.PixelAt(x, y);
            if (c.x < 0.0f || c.y < 0.0f || c.z < 0.0f) {
                return true;
            }
        }
    }
    return false;
}

std::string Prefix(std::string_view compressor) { return "image: " + std::string(compressor) + ": "; }

// Where a level of the target starts and its size (Godot's Image::get_image_mipmap_offset_and_dimensions).
MipmapLevel TargetLevel(std::uint32_t width, std::uint32_t height, ImageFormat target, std::uint32_t level) {
    MipmapLevel result;
    result.offset = Image::GetImageMipmapOffsetAndDimensions(width, height, target, level, result.width, result.height);
    return result;
}

EtcpakType DxtTypeFor(UsedChannels channels) {
    switch (channels) {
    case UsedChannels::L:
        return EtcpakType::Dxt1;
    case UsedChannels::La:
        return EtcpakType::Dxt5;
    case UsedChannels::R:
        return EtcpakType::RgtcR;
    case UsedChannels::Rg:
        return EtcpakType::RgtcRg;
    case UsedChannels::Rgb:
        return EtcpakType::Dxt1;
    case UsedChannels::Rgba:
        return EtcpakType::Dxt5;
    }
    return EtcpakType::Dxt5;
}

EtcpakType EtcTypeFor(UsedChannels channels) {
    switch (channels) {
    case UsedChannels::L:
        return EtcpakType::Etc2;
    case UsedChannels::La:
        return EtcpakType::Etc2Alpha;
    case UsedChannels::R:
        return EtcpakType::Etc2R;
    case UsedChannels::Rg:
        return EtcpakType::Etc2Rg;
    case UsedChannels::Rgb:
        return EtcpakType::Etc2;
    case UsedChannels::Rgba:
        return EtcpakType::Etc2Alpha;
    }
    return EtcpakType::Etc2Alpha;
}

Core::Result<void> CompressEtcpak(Image &image, EtcpakType type) {
    if (auto converted = image.Convert(ImageFormat::Rgba8); !converted) {
        return converted;
    }
    const ImageFormat target = TargetOf(type);
    const bool mipmaps = image.HasMipmaps();
    // The first level must be whole blocks (D3D11.3; Godot's comment quotes it); the levels below may not be, and are
    // padded by smearing.
    const std::uint32_t width = BlockAligned(image.Width());
    const std::uint32_t height = BlockAligned(image.Height());
    if (image.Width() != width || image.Height() != height) {
        // Align the image to 4x4 texels.
        if (auto resized = image.Resize(width, height, Interpolation::Nearest); !resized) {
            return resized;
        }
    }
    std::vector<std::uint8_t> source(image.Pixels().begin(), image.Pixels().end());
    // etcpak reads BGRA for its ETC and EAC encoders (Godot's convert_rgba8_to_bgra8).
    if (type < EtcpakType::Dxt1) {
        for (std::size_t i = 0; i + kRgbaBytes <= source.size(); i += kRgbaBytes) {
            std::swap(source[i], source[i + 2]);
        }
    }
    std::vector<std::uint8_t> out(ImageDataSize(width, height, target, mipmaps));
    const std::uint32_t levels = mipmaps ? RequiredMipmaps(width, height, target) : 0;
    for (std::uint32_t i = 0; i <= levels; ++i) {
        const MipmapLevel dst = TargetLevel(width, height, target, i);
        if (dst.offset % kBlockAlignment != 0) {
            return Core::Fail(Prefix("etcpak") + "level " + std::to_string(i) + " starts off a block");
        }
        const std::uint32_t blockWidth = (dst.width + 3) & ~3u;
        const std::uint32_t blockHeight = (dst.height + 3) & ~3u;
        const std::uint32_t blocks = blockWidth * blockHeight / kBlockPixels;
        const MipmapLevel src = image.Level(i);
        std::vector<std::uint32_t> padded = PaddedLevel<std::uint32_t>(source.data() + src.offset, src.width,
                                                                       src.height, blockWidth, blockHeight, kRgbaBytes);
        auto *write = reinterpret_cast<std::uint64_t *>(out.data() + dst.offset);
        const std::uint32_t *read = padded.data();
        switch (type) {
        case EtcpakType::Etc1:
            CompressEtc1Rgb(read, write, blocks, blockWidth);
            break;
        case EtcpakType::Etc2:
            CompressEtc2Rgb(read, write, blocks, blockWidth, kEtcHeuristics);
            break;
        case EtcpakType::Etc2Alpha:
            CompressEtc2Rgba(read, write, blocks, blockWidth, kEtcHeuristics);
            break;
        case EtcpakType::Etc2R:
            CompressEacR(read, write, blocks, blockWidth);
            break;
        case EtcpakType::Etc2Rg:
            CompressEacRg(read, write, blocks, blockWidth);
            break;
        case EtcpakType::Dxt1:
            CompressBc1(read, write, blocks, blockWidth);
            break;
        case EtcpakType::Dxt5:
            CompressBc3(read, write, blocks, blockWidth);
            break;
        case EtcpakType::RgtcR:
            CompressBc4(read, write, blocks, blockWidth);
            break;
        case EtcpakType::RgtcRg:
            CompressBc5(read, write, blocks, blockWidth);
            break;
        }
    }
    image.SetData(width, height, mipmaps, target, std::move(out));
    return {};
}

Core::Result<void> CompressCvtt(Image &image, UsedChannels channels) {
    const std::uint32_t width = BlockAligned(image.Width());
    const std::uint32_t height = BlockAligned(image.Height());
    if (image.Width() != width || image.Height() != height) {
        // Align the image to 4x4 texels.
        if (auto resized = image.Resize(width, height, Interpolation::Nearest); !resized) {
            return resized;
        }
    }
    const bool ldr = image.Format() <= ImageFormat::Rgba8;
    const bool hdr = IsHdr(image.Format());
    if (!ldr && !hdr) {
        return Core::Fail(Prefix("ConvectionKernels") + "no BPTC from " + std::string(ImageFormatName(image.Format())));
    }
    cvtt::Options options;
    options.flags = cvtt::Flags::Default | cvtt::Flags::BC7_RespectPunchThrough;
    if (channels == UsedChannels::Rg) {
        options.flags |= cvtt::Flags::Uniform; // Godot: likely a normal map
    }
    ImageFormat target = ImageFormat::BptcRgba;
    bool isSigned = false;
    if (hdr) {
        if (auto converted = image.Convert(ImageFormat::Rgbh); !converted) {
            return converted;
        }
        isSigned = DetectSigned(image);
        target = isSigned ? ImageFormat::BptcRgbf : ImageFormat::BptcRgbfu;
    } else if (auto converted = image.Convert(ImageFormat::Rgba8); !converted) {
        return converted;
    }
    const std::size_t pixelBytes = hdr ? kRgbHalfBytes : kRgbaBytes;
    cvtt::BC7EncodingPlan plan;
    cvtt::Kernels::ConfigureBC7EncodingPlanFromQuality(plan, kBc7Quality);

    const bool mipmaps = image.HasMipmaps();
    std::vector<std::uint8_t> out(ImageDataSize(width, height, target, mipmaps));
    const std::uint32_t levels = mipmaps ? RequiredMipmaps(width, height, target) : 0;
    for (std::uint32_t i = 0; i <= levels; ++i) {
        const MipmapLevel dst = TargetLevel(width, height, target, i);
        const MipmapLevel src = image.Level(i);
        const std::uint32_t w = std::max(dst.width, 1u);
        const std::uint32_t h = std::max(dst.height, 1u);
        // Godot pads the level to its target size by smearing; cvtt then reads past the edge by clamping.
        const std::vector<std::uint8_t> level =
            PaddedLevel<std::uint8_t>(image.Pixels().data() + src.offset, src.width, src.height, std::max(w, src.width),
                                      std::max(h, src.height), pixelBytes);
        const std::uint32_t levelWidth = std::max(w, src.width);
        const std::uint32_t levelHeight = std::max(h, src.height);
        std::uint8_t *write = out.data() + dst.offset;
        for (std::uint32_t yStart = 0; yStart < levelHeight; yStart += kBlockSide) {
            for (std::uint32_t xStart = 0; xStart < levelWidth; xStart += kBlockSide * cvtt::NumParallelBlocks) {
                cvtt::PixelBlockU8 ldrBlocks[cvtt::NumParallelBlocks];
                cvtt::PixelBlockF16 hdrBlocks[cvtt::NumParallelBlocks];
                for (std::uint32_t y = yStart; y < yStart + kBlockSide; ++y) {
                    const std::uint32_t row = std::min(y, levelHeight - 1);
                    for (std::uint32_t x = xStart; x < xStart + kBlockSide * cvtt::NumParallelBlocks; ++x) {
                        const std::uint32_t column = std::min(x, levelWidth - 1);
                        const std::uint8_t *pixel =
                            level.data() + (std::size_t(row) * levelWidth + column) * pixelBytes;
                        const std::size_t block = (x - xStart) / kBlockSide;
                        const std::size_t element = (x - xStart) % kBlockSide + (y - yStart) * kBlockSide;
                        if (hdr) {
                            std::memcpy(hdrBlocks[block].m_pixels[element], pixel, pixelBytes);
                            hdrBlocks[block].m_pixels[element][3] = static_cast<int16_t>(kHalfOne);
                        } else {
                            std::memcpy(ldrBlocks[block].m_pixels[element], pixel, pixelBytes);
                        }
                    }
                }
                std::uint8_t blocks[kBptcBlockBytes * cvtt::NumParallelBlocks];
                if (!hdr) {
                    cvtt::Kernels::EncodeBC7(blocks, ldrBlocks, options, plan);
                } else if (isSigned) {
                    cvtt::Kernels::EncodeBC6HS(blocks, hdrBlocks, options);
                } else {
                    cvtt::Kernels::EncodeBC6HU(blocks, hdrBlocks, options);
                }
                const std::size_t real =
                    std::min<std::size_t>((levelWidth - xStart + 3) / kBlockSide, cvtt::NumParallelBlocks);
                std::memcpy(write, blocks, kBptcBlockBytes * real);
                write += kBptcBlockBytes * real;
            }
        }
    }
    image.SetData(width, height, mipmaps, target, std::move(out));
    return {};
}

// Godot's _pick_profile_from_channels: the fewer channels, the larger the block.
CompressProfile ProfileFromChannels(UsedChannels channels) {
    switch (channels) {
    case UsedChannels::L:
    case UsedChannels::R:
        return CompressProfile::MaxCompression;
    case UsedChannels::La:
    case UsedChannels::Rg:
        return CompressProfile::Compressed;
    case UsedChannels::Rgb:
    case UsedChannels::Rgba:
        return CompressProfile::MaxQuality;
    }
    return CompressProfile::MaxQuality;
}

Core::Result<void> CompressAstc(Image &image, UsedChannels channels, CompressProfile profile) {
    const ImageFormat source = image.Format();
    const bool hdr = IsHdr(source);
    const ImageFormat working = source >= ImageFormat::Rh && source <= ImageFormat::Rgbah ? ImageFormat::Rgbah
                                : hdr                                                     ? ImageFormat::Rgbaf
                                                                                          : ImageFormat::Rgba8;
    if (auto converted = image.Convert(working); !converted) {
        return converted;
    }
    if (profile == CompressProfile::Automatic) {
        // The automatic profile picks one of the others from the channels in use.
        profile = ProfileFromChannels(channels);
    }
    ImageFormat target = ImageFormat::Astc4x4;
    unsigned int block = kBlockSide;
    switch (profile) {
    case CompressProfile::Automatic:
    case CompressProfile::MaxQuality:
        target = hdr ? ImageFormat::Astc4x4Hdr : ImageFormat::Astc4x4;
        block = kBlockSide;
        break;
    case CompressProfile::Compressed:
        target = hdr ? ImageFormat::Astc6x6Hdr : ImageFormat::Astc6x6;
        block = kMediumBlockSide;
        break;
    case CompressProfile::MaxCompression:
        target = hdr ? ImageFormat::Astc8x8Hdr : ImageFormat::Astc8x8;
        block = kLargeBlockSide;
        break;
    }
    const std::uint32_t alignedWidth = BlockAligned(image.Width(), block);
    const std::uint32_t alignedHeight = BlockAligned(image.Height(), block);
    if (image.Width() != alignedWidth || image.Height() != alignedHeight) {
        // Align the image to the block size.
        if (auto resized = image.Resize(alignedWidth, alignedHeight, Interpolation::Nearest); !resized) {
            return resized;
        }
    }
    const astcenc_profile encoderProfile = hdr ? ASTCENC_PRF_HDR : ASTCENC_PRF_LDR;
    astcenc_config config{};
    astcenc_error status =
        astcenc_config_init(encoderProfile, block, block, kAstcDepth, kAstcQuality, kAstcFlags, &config);
    if (status != ASTCENC_SUCCESS) {
        return Core::Fail(Prefix("astc-encoder") + astcenc_get_error_string(status));
    }
    astcenc_context *context = nullptr;
    constexpr astcenc_context *kNoParentContext = nullptr; // astc-encoder 5: a context shares no other's tables
    status = astcenc_context_alloc(&config, kAstcThreads, &context, kNoParentContext);
    if (status != ASTCENC_SUCCESS) {
        return Core::Fail(Prefix("astc-encoder") + astcenc_get_error_string(status));
    }
    const bool mipmaps = image.HasMipmaps();
    const std::uint32_t width = image.Width();
    const std::uint32_t height = image.Height();
    std::vector<std::uint8_t> out(ImageDataSize(width, height, target, mipmaps));
    const std::uint32_t levels = mipmaps ? RequiredMipmaps(width, height, target) : 0;
    const astcenc_swizzle swizzle = {ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    Core::Result<void> result;
    for (std::uint32_t i = 0; i <= levels; ++i) {
        const MipmapLevel src = image.Level(i);
        const MipmapLevel dst = TargetLevel(width, height, target, i);
        if (dst.offset % kBlockAlignment != 0) {
            result = Core::Fail(Prefix("astc-encoder") + "level " + std::to_string(i) + " starts off a block");
            break;
        }
        void *data = const_cast<std::uint8_t *>(image.Pixels().data() + src.offset);
        astcenc_image level{};
        level.dim_x = src.width;
        level.dim_y = src.height;
        level.dim_z = kAstcDepth;
        level.data_type = working == ImageFormat::Rgba8   ? ASTCENC_TYPE_U8
                          : working == ImageFormat::Rgbah ? ASTCENC_TYPE_F16
                                                          : ASTCENC_TYPE_F32;
        level.data = &data;
        const std::size_t blocks = std::size_t((src.width + block - 1) / block) * ((src.height + block - 1) / block);
        status = astcenc_compress_image(context, &level, &swizzle, out.data() + dst.offset, blocks * kAstcBlockBytes,
                                        kAstcThreadIndex);
        if (status != ASTCENC_SUCCESS) {
            result = Core::Fail(Prefix("astc-encoder") + astcenc_get_error_string(status));
            break;
        }
        astcenc_compress_reset(context);
    }
    astcenc_context_free(context);
    if (result) {
        image.SetData(width, height, mipmaps, target, std::move(out));
    }
    return result;
}

} // namespace

// Godot's _compress_bc, _compress_etc1 and _compress_etc2 (modules/etcpak), image_compress_cvtt (modules/cvtt) and
// _compress_astc (modules/astcenc), the hooks their modules set.
Core::ImageCodecs ImageCompressors() {
    Core::ImageCodecs codecs;
    codecs.compressBc = [](Image &image, UsedChannels channels) { return CompressEtcpak(image, DxtTypeFor(channels)); };
    codecs.compressEtc1 = [](Image &image) { return CompressEtcpak(image, EtcpakType::Etc1); };
    codecs.compressEtc2 = [](Image &image, UsedChannels channels) {
        return CompressEtcpak(image, EtcTypeFor(channels));
    };
    codecs.compressBptc = CompressCvtt;
    codecs.compressAstc = CompressAstc;
    return codecs;
}

} // namespace Runic::Importer
