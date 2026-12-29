/**************************************************************************/
/*  image_decompress_etcpak.cpp                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/etcpak/image_decompress_etcpak.cpp, image_decompress_etcpak.h; rewritten in Runic types.
// REN-6 checkpoint 1, step 5 (D92): Godot's etcpak decompressor, whole: every level decompressed with Godot's etcpak
// block decoders (thirdparty/etcpak/DecodeRGB, pinned with D94), a level that is not whole blocks through a block-sized
// buffer. Every ETC and EAC format comes out RGBA8.

#include "ImageCodecs/ImageDecompressors.hpp"

#include <chrono>
#include <cstring>
#include <vector>

#include "Device/ErrorChecks.hpp"
#include "Log.hpp"
#include "Time.hpp"

#include <DecodeRGB.hpp>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "etcpak";

// Godot's EtcpakFormat.
enum EtcpakFormat {
    Etcpak_R,
    Etcpak_RG,
    Etcpak_RGB,
    Etcpak_RGBA,
};

#define ETCPAK_R_BLOCK_SIZE 8
#define ETCPAK_RG_BLOCK_SIZE 16
#define ETCPAK_RGB_BLOCK_SIZE 8
#define ETCPAK_RGBA_BLOCK_SIZE 16

// A block's side in pixels; the bytes of an RGBA8 pixel, which every decoder writes.
constexpr int kBlockSide = 4;
constexpr int kRgba8Pixel = 4;
// The decoders' pitch for a block-sized buffer: one block wide.
constexpr std::size_t kBlockBufferWidth = 4;

template <void (*decompress_func)(const void *, void *, size_t), int block_size, int pixel_size>
inline void SafeDecompressMipmap(int width, int height, const std::uint8_t *src, std::uint8_t *dst) {
    // A stack-allocated output buffer large enough to contain an entire uncompressed block.
    std::uint8_t tempBuf[kBlockSide * kBlockSide * pixel_size];

    // The amount of misaligned pixels on each axis.
    const int widthDiff = width - (width & ~0x03);
    const int heightDiff = height - (height & ~0x03);

    // The amount of uncompressed blocks on each axis.
    const int widthBlocks = (width & ~0x03) / 4;
    const int heightBlocks = (height & ~0x03) / 4;

    // The pitch of the image in bytes.
    const int imagePitch = width * pixel_size;
    // The pitch of a block in bytes.
    const int blockPitch = 4 * pixel_size;
    // The pitch of the last block in bytes.
    const int oddPitch = widthDiff * pixel_size;

    std::size_t srcPos = 0;
    std::size_t dstPos = 0;

    // Decompress the blocks, starting from the top.
    for (int y = 0; y < heightBlocks; y += 1) {
        // Decompress the blocks, starting from the left.
        for (int x = 0; x < widthBlocks; x += 1) {
            decompress_func(&src[srcPos], &dst[dstPos], width);
            srcPos += block_size;
            dstPos += blockPitch;
        }

        // Decompress the block on the right.
        if (widthDiff > 0) {
            decompress_func(&src[srcPos], tempBuf, kBlockBufferWidth);

            // Copy the data from the temporary buffer to the output.
            for (int i = 0; i < 4; i++) {
                std::memcpy(&dst[dstPos + i * imagePitch], &tempBuf[i * blockPitch], oddPitch);
            }

            srcPos += block_size;
            dstPos += oddPitch;
        }

        // Skip to the next row of blocks, the current one has already been filled.
        dstPos += 3 * imagePitch;
    }

    // Decompress the blocks at the bottom of the image.
    if (heightDiff > 0) {
        // Decompress the blocks at the bottom.
        for (int x = 0; x < widthBlocks; x += 1) {
            decompress_func(&src[srcPos], tempBuf, kBlockBufferWidth);

            // Copy the data from the temporary buffer to the output.
            for (int i = 0; i < heightDiff; i++) {
                std::memcpy(&dst[dstPos + i * imagePitch], &tempBuf[i * blockPitch], blockPitch);
            }

            srcPos += block_size;
            dstPos += blockPitch;
        }

        // Decompress the block in the lower-right corner.
        if (widthDiff > 0) {
            decompress_func(&src[srcPos], tempBuf, kBlockBufferWidth);

            // Copy the data from the temporary buffer to the output.
            for (int i = 0; i < heightDiff; i++) {
                std::memcpy(&dst[dstPos + i * imagePitch], &tempBuf[i * blockPitch], oddPitch);
            }

            srcPos += block_size;
            dstPos += oddPitch;
        }
    }
}

template <void (*decompress_func)(const void *, void *, size_t), int block_size, int pixel_size>
inline void DecompressMipmap(int width, int height, const std::uint8_t *src, std::uint8_t *dst) {
    std::size_t srcPos = 0;
    std::size_t dstPos = 0;

    // The size of a single block in bytes.
    const int blockPitch = 4 * pixel_size;

    for (int y = 0; y < height; y += 4) {
        for (int x = 0; x < width; x += 4) {
            decompress_func(&src[srcPos], &dst[dstPos], width);
            srcPos += block_size;
            dstPos += blockPitch;
        }

        // Skip to the next row of blocks, the current one has already been filled.
        dstPos += 3 * width * pixel_size;
    }
}

void DecompressImage(EtcpakFormat format, const void *src, void *dst, const std::uint64_t width,
                     const std::uint64_t height) {
    const std::uint8_t *srcBlocks = reinterpret_cast<const std::uint8_t *>(src);
    std::uint8_t *decBlocks = reinterpret_cast<std::uint8_t *>(dst);

    const std::uint64_t alignedWidth = (width + 3) & ~0x03;
    const std::uint64_t alignedHeight = (height + 3) & ~0x03;

    if (width != alignedWidth || height != alignedHeight) {
        switch (format) {
        case Etcpak_R: {
            SafeDecompressMipmap<DecodeRBlock, ETCPAK_R_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks, decBlocks);
        } break;
        case Etcpak_RG: {
            SafeDecompressMipmap<DecodeRGBlock, ETCPAK_RG_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks, decBlocks);
        } break;
        case Etcpak_RGB: {
            SafeDecompressMipmap<DecodeRGBBlock, ETCPAK_RGB_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks,
                                                                                     decBlocks);
        } break;
        case Etcpak_RGBA: {
            SafeDecompressMipmap<DecodeRGBABlock, ETCPAK_RGBA_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks,
                                                                                       decBlocks);
        } break;
        }
    } else {
        switch (format) {
        case Etcpak_R: {
            DecompressMipmap<DecodeRBlock, ETCPAK_R_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks, decBlocks);
        } break;
        case Etcpak_RG: {
            DecompressMipmap<DecodeRGBlock, ETCPAK_RG_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks, decBlocks);
        } break;
        case Etcpak_RGB: {
            DecompressMipmap<DecodeRGBBlock, ETCPAK_RGB_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks, decBlocks);
        } break;
        case Etcpak_RGBA: {
            DecompressMipmap<DecodeRGBABlock, ETCPAK_RGBA_BLOCK_SIZE, kRgba8Pixel>(width, height, srcBlocks, decBlocks);
        } break;
        }
    }
}

std::int64_t TicksMsec() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Core::MonotonicNow().time_since_epoch()).count();
}

} // namespace

void DecompressEtc(Core::Image &image) {
    const std::int64_t startTime = TicksMsec();

    const std::uint32_t width = image.Width();
    const std::uint32_t height = image.Height();

    const Core::ImageFormat sourceFormat = image.Format();
    const Core::ImageFormat targetFormat = Core::ImageFormat::Rgba8;

    EtcpakFormat etcpakFormat = Etcpak_R;

    switch (sourceFormat) {
    case Core::ImageFormat::Etc:
    case Core::ImageFormat::Etc2Rgb8:
        etcpakFormat = Etcpak_RGB;
        break;

    case Core::ImageFormat::Etc2Rgba8:
    case Core::ImageFormat::Etc2RaAsRg:
        etcpakFormat = Etcpak_RGBA;
        break;

    case Core::ImageFormat::Etc2R11:
        etcpakFormat = Etcpak_R;
        break;

    case Core::ImageFormat::Etc2Rg11:
        etcpakFormat = Etcpak_RG;
        break;

    default:
        // Godot's message names the image's resource path, which a Runic image does not keep.
        RUNIC_ERR_FAIL_MSG("etcpak: Can't decompress image with an unknown format: " +
                           std::string(Core::ImageFormatName(sourceFormat)) + ".");
        break;
    }

    const std::uint32_t mmCount = image.HasMipmaps() ? Core::RequiredMipmaps(width, height, targetFormat) : 0;
    const std::size_t targetSize = Core::ImageDataSize(width, height, targetFormat, image.HasMipmaps());

    // Decompressed data.
    std::vector<std::uint8_t> data(targetSize);
    std::uint8_t *wb = data.data();

    // Source data.
    const std::uint8_t *rb = image.Pixels().data();

    // Decompress mipmaps.
    for (std::uint32_t i = 0; i <= mmCount; i++) {
        std::uint32_t mipmapW = 0;
        std::uint32_t mipmapH = 0;
        const std::size_t srcOfs = Core::Image::GetImageMipmapOffset(width, height, sourceFormat, i);
        const std::size_t dstOfs =
            Core::Image::GetImageMipmapOffsetAndDimensions(width, height, targetFormat, i, mipmapW, mipmapH);
        DecompressImage(etcpakFormat, rb + srcOfs, wb + dstOfs, mipmapW, mipmapH);
    }

    image.SetData(image.Width(), image.Height(), image.HasMipmaps(), targetFormat, std::move(data));

    // Swap channels if the format is using a channel swizzle.
    if (sourceFormat == Core::ImageFormat::Etc2RaAsRg) {
        image.ConvertRaRgba8ToRg();
    }

    RUNIC_LOG_DEBUG("RUNIC: etcpak: Decompression of {}x{} {} image with {} mipmaps took {} ms.", image.Width(),
                    image.Height(), Core::ImageFormatName(sourceFormat), image.MipmapCount(), TicksMsec() - startTime);
}

} // namespace Runic::Renderer::Detail
