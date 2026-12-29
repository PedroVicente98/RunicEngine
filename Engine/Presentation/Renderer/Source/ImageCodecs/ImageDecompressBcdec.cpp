/**************************************************************************/
/*  image_decompress_bcdec.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/bcdec/image_decompress_bcdec.cpp, image_decompress_bcdec.h; rewritten in Runic types.
// REN-6 checkpoint 1, step 5 (D92): Godot's bcdec module, whole: every level decompressed with bcdec, block by block,
// a level that is not whole blocks through a block-sized buffer; the hooks' table.

#include "ImageCodecs/ImageDecompressors.hpp"

#include <chrono>
#include <cstring>
#include <vector>

#include "Device/ErrorChecks.hpp"
#include "Log.hpp"
#include "Time.hpp"

#define BCDEC_IMPLEMENTATION
#include <bcdec.h>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "bcdec";

// Godot's Image::FORMAT_MAX: no format yet.
constexpr Core::ImageFormat kFormatMax = Core::ImageFormat(Core::kImageFormatCount);

// Godot's BCdecFormat.
enum BCdecFormat {
    BCdec_BC1,
    BCdec_BC2,
    BCdec_BC3,
    BCdec_BC4,
    BCdec_BC5,
    BCdec_BC6S,
    BCdec_BC6U,
    BCdec_BC7,
};

// bcdec's BC6H decoder with its signedness fixed, as the other decoders' signature.
constexpr bool kBc6hSigned = true;
constexpr bool kBc6hUnsigned = false;

inline void bcdec_bc6h_half_s(const void *compressedBlock, void *decompressedBlock, int destinationPitch) {
    bcdec_bc6h_half(compressedBlock, decompressedBlock, destinationPitch, kBc6hSigned);
}

inline void bcdec_bc6h_half_u(const void *compressedBlock, void *decompressedBlock, int destinationPitch) {
    bcdec_bc6h_half(compressedBlock, decompressedBlock, destinationPitch, kBc6hUnsigned);
}

// A block's side in pixels; the bytes of a pixel of each target (RGBA8, R8, RG8, RGBH) and of its components.
constexpr int kBlockSide = 4;
constexpr int kRgba8Pixel = 4;
constexpr int kR8Pixel = 1;
constexpr int kRg8Pixel = 2;
constexpr int kRgbhPixel = 6;
constexpr int kByteComponent = 1;
constexpr int kHalfComponent = 2;

template <void (*decompress_func)(const void *, void *, int), int block_size, int pixel_size, int component_size>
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
            decompress_func(&src[srcPos], &dst[dstPos], imagePitch / component_size);
            srcPos += block_size;
            dstPos += blockPitch;
        }

        // Decompress the block on the right.
        if (widthDiff > 0) {
            decompress_func(&src[srcPos], tempBuf, blockPitch / component_size);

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
            decompress_func(&src[srcPos], tempBuf, blockPitch / component_size);

            // Copy the data from the temporary buffer to the output.
            for (int i = 0; i < heightDiff; i++) {
                std::memcpy(&dst[dstPos + i * imagePitch], &tempBuf[i * blockPitch], blockPitch);
            }

            srcPos += block_size;
            dstPos += blockPitch;
        }

        // Decompress the block in the lower-right corner.
        if (widthDiff > 0) {
            decompress_func(&src[srcPos], tempBuf, blockPitch / component_size);

            // Copy the data from the temporary buffer to the output.
            for (int i = 0; i < heightDiff; i++) {
                std::memcpy(&dst[dstPos + i * imagePitch], &tempBuf[i * blockPitch], oddPitch);
            }

            srcPos += block_size;
            dstPos += oddPitch;
        }
    }
}

template <void (*decompress_func)(const void *, void *, int), int block_size, int pixel_size, int component_size>
inline void DecompressMipmap(int width, int height, const std::uint8_t *src, std::uint8_t *dst) {
    std::size_t srcPos = 0;
    std::size_t dstPos = 0;

    // The size of a single block in bytes.
    const int blockPitch = 4 * pixel_size;
    // The pitch of the image in bytes.
    const int imagePitch = width * pixel_size;

    for (int y = 0; y < height; y += 4) {
        for (int x = 0; x < width; x += 4) {
            decompress_func(&src[srcPos], &dst[dstPos], imagePitch / component_size);
            srcPos += block_size;
            dstPos += blockPitch;
        }

        // Skip to the next row of blocks, the current one has already been filled.
        dstPos += 3 * imagePitch;
    }
}

void DecompressImage(BCdecFormat format, const void *src, void *dst, const std::uint64_t width,
                     const std::uint64_t height) {
    const std::uint8_t *srcBlocks = reinterpret_cast<const std::uint8_t *>(src);
    std::uint8_t *decBlocks = reinterpret_cast<std::uint8_t *>(dst);

    const std::uint64_t alignedWidth = (width + 3) & ~0x03;
    const std::uint64_t alignedHeight = (height + 3) & ~0x03;

    if (width != alignedWidth || height != alignedHeight) {
        // Decompress the mipmap in a 'safe' way, which involves starting from the top left.
        // For each block row, decompress all of the 'full' blocks, then the misaligned one (on the x axis).
        // Then, decompress the final misaligned block row at the bottom.
        // Finally, decompress the misaligned block at the bottom right.
        switch (format) {
        case BCdec_BC1: {
            SafeDecompressMipmap<bcdec_bc1, BCDEC_BC1_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                               decBlocks);
        } break;
        case BCdec_BC2: {
            SafeDecompressMipmap<bcdec_bc2, BCDEC_BC2_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                               decBlocks);
        } break;
        case BCdec_BC3: {
            SafeDecompressMipmap<bcdec_bc3, BCDEC_BC3_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                               decBlocks);
        } break;
        case BCdec_BC4: {
            SafeDecompressMipmap<bcdec_bc4, BCDEC_BC4_BLOCK_SIZE, kR8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                            decBlocks);
        } break;
        case BCdec_BC5: {
            SafeDecompressMipmap<bcdec_bc5, BCDEC_BC5_BLOCK_SIZE, kRg8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                             decBlocks);
        } break;
        case BCdec_BC6U: {
            SafeDecompressMipmap<bcdec_bc6h_half_u, BCDEC_BC6H_BLOCK_SIZE, kRgbhPixel, kHalfComponent>(
                width, height, srcBlocks, decBlocks);
        } break;
        case BCdec_BC6S: {
            SafeDecompressMipmap<bcdec_bc6h_half_s, BCDEC_BC6H_BLOCK_SIZE, kRgbhPixel, kHalfComponent>(
                width, height, srcBlocks, decBlocks);
        } break;
        case BCdec_BC7: {
            SafeDecompressMipmap<bcdec_bc7, BCDEC_BC7_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                               decBlocks);
        } break;
        }
    } else {
        // Just decompress as usual, as fast as possible.
        switch (format) {
        case BCdec_BC1: {
            DecompressMipmap<bcdec_bc1, BCDEC_BC1_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                           decBlocks);
        } break;
        case BCdec_BC2: {
            DecompressMipmap<bcdec_bc2, BCDEC_BC2_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                           decBlocks);
        } break;
        case BCdec_BC3: {
            DecompressMipmap<bcdec_bc3, BCDEC_BC3_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                           decBlocks);
        } break;
        case BCdec_BC4: {
            DecompressMipmap<bcdec_bc4, BCDEC_BC4_BLOCK_SIZE, kR8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                        decBlocks);
        } break;
        case BCdec_BC5: {
            DecompressMipmap<bcdec_bc5, BCDEC_BC5_BLOCK_SIZE, kRg8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                         decBlocks);
        } break;
        case BCdec_BC6U: {
            DecompressMipmap<bcdec_bc6h_half_u, BCDEC_BC6H_BLOCK_SIZE, kRgbhPixel, kHalfComponent>(
                width, height, srcBlocks, decBlocks);
        } break;
        case BCdec_BC6S: {
            DecompressMipmap<bcdec_bc6h_half_s, BCDEC_BC6H_BLOCK_SIZE, kRgbhPixel, kHalfComponent>(
                width, height, srcBlocks, decBlocks);
        } break;
        case BCdec_BC7: {
            DecompressMipmap<bcdec_bc7, BCDEC_BC7_BLOCK_SIZE, kRgba8Pixel, kByteComponent>(width, height, srcBlocks,
                                                                                           decBlocks);
        } break;
        }
    }
}

std::int64_t TicksMsec() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Core::MonotonicNow().time_since_epoch()).count();
}

} // namespace

void ImageDecompressBcdec(Core::Image &image) {
    const std::int64_t startTime = TicksMsec();

    const std::uint32_t width = image.Width();
    const std::uint32_t height = image.Height();

    const Core::ImageFormat sourceFormat = image.Format();
    Core::ImageFormat targetFormat = kFormatMax;

    BCdecFormat bcdecFormat = BCdec_BC1;

    switch (sourceFormat) {
    case Core::ImageFormat::Dxt1:
        bcdecFormat = BCdec_BC1;
        targetFormat = Core::ImageFormat::Rgba8;
        break;

    case Core::ImageFormat::Dxt3:
        bcdecFormat = BCdec_BC2;
        targetFormat = Core::ImageFormat::Rgba8;
        break;

    case Core::ImageFormat::Dxt5:
    case Core::ImageFormat::Dxt5RaAsRg:
        bcdecFormat = BCdec_BC3;
        targetFormat = Core::ImageFormat::Rgba8;
        break;

    case Core::ImageFormat::RgtcR:
        bcdecFormat = BCdec_BC4;
        targetFormat = Core::ImageFormat::R8;
        break;

    case Core::ImageFormat::RgtcRg:
        bcdecFormat = BCdec_BC5;
        targetFormat = Core::ImageFormat::Rg8;
        break;

    case Core::ImageFormat::BptcRgbfu:
        bcdecFormat = BCdec_BC6U;
        targetFormat = Core::ImageFormat::Rgbh;
        break;

    case Core::ImageFormat::BptcRgbf:
        bcdecFormat = BCdec_BC6S;
        targetFormat = Core::ImageFormat::Rgbh;
        break;

    case Core::ImageFormat::BptcRgba:
        bcdecFormat = BCdec_BC7;
        targetFormat = Core::ImageFormat::Rgba8;
        break;

    default:
        RUNIC_ERR_FAIL_MSG(
            "bcdec: Can't decompress unknown format: " + std::string(Core::ImageFormatName(sourceFormat)) + ".");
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
        DecompressImage(bcdecFormat, rb + srcOfs, wb + dstOfs, mipmapW, mipmapH);
    }

    image.SetData(width, height, image.HasMipmaps(), targetFormat, std::move(data));

    // Swap channels if the format is using a channel swizzle.
    if (sourceFormat == Core::ImageFormat::Dxt5RaAsRg) {
        image.ConvertRaRgba8ToRg();
    }

    RUNIC_LOG_DEBUG("RUNIC: bcdec: Decompression of a {}x{} {} image with {} mipmaps took {} ms.", image.Width(),
                    image.Height(), Core::ImageFormatName(sourceFormat), image.MipmapCount(), TicksMsec() - startTime);
}

Core::ImageCodecs ImageDecompressors() {
    // Godot's register_types of bcdec, etcpak and astcenc: bcdec decodes BC and BPTC, etcpak ETC1 and ETC2 (its one
    // _decompress_etc for both), astcenc ASTC.
    Core::ImageCodecs codecs;
    codecs.decompressBc = ImageDecompressBcdec;
    codecs.decompressBptc = ImageDecompressBcdec;
    codecs.decompressEtc1 = DecompressEtc;
    codecs.decompressEtc2 = DecompressEtc;
    codecs.decompressAstc = DecompressAstc;
    return codecs;
}

} // namespace Runic::Renderer::Detail
