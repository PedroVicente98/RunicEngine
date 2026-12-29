/**************************************************************************/
/*  image_compress_astcenc.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), modules/astcenc/image_compress_astcenc.cpp (_decompress_astc), image_compress_astcenc.h; rewritten in Runic types.
// REN-6 checkpoint 1, step 5 (D92): Godot's ASTC decompressor (_decompress_astc), whole: every level through
// astc-encoder in decompress-only mode, LDR formats to RGBA8 and HDR ones to RGBAH. Its compressor is the Importer's.

#include "ImageCodecs/ImageDecompressors.hpp"

#include <chrono>
#include <vector>

#include "Device/ErrorChecks.hpp"
#include "Log.hpp"
#include "Time.hpp"

#include <astcenc.h>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "astcenc";

// The block sides of ASTC 4x4, 6x6 and 8x8; one slice deep.
constexpr unsigned int kSmallBlockSide = 4;
constexpr unsigned int kMediumBlockSide = 6;
constexpr unsigned int kLargeBlockSide = 8;
constexpr unsigned int kBlockDepth = 1;
constexpr unsigned int kImageDepth = 1;
// astc-encoder: Godot's quality, one thread, and the only thread's index.
const float kQuality = ASTCENC_PRE_MEDIUM;
constexpr unsigned int kThreadCount = 1;
constexpr unsigned int kThreadIndex = 0;
// astc-encoder 5.7's context_alloc also takes a context to share tables with (5.3, Godot's, has none): none here.
constexpr const astcenc_context *kNoParentContext = nullptr;

std::int64_t TicksMsec() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Core::MonotonicNow().time_since_epoch()).count();
}

} // namespace

void DecompressAstc(Core::Image &image) {
    const std::int64_t startTime = TicksMsec();

    // Determine decompression parameters from image format.
    const Core::ImageFormat srcFormat = image.Format();

    bool isHdr = false;
    unsigned int blockX = 0;
    unsigned int blockY = 0;

    switch (srcFormat) {
    case Core::ImageFormat::Astc4x4: {
        blockX = kSmallBlockSide;
        blockY = kSmallBlockSide;
        isHdr = false;
    } break;
    case Core::ImageFormat::Astc4x4Hdr: {
        blockX = kSmallBlockSide;
        blockY = kSmallBlockSide;
        isHdr = true;
    } break;
    case Core::ImageFormat::Astc6x6: {
        blockX = kMediumBlockSide;
        blockY = kMediumBlockSide;
        isHdr = false;
    } break;
    case Core::ImageFormat::Astc6x6Hdr: {
        blockX = kMediumBlockSide;
        blockY = kMediumBlockSide;
        isHdr = true;
    } break;
    case Core::ImageFormat::Astc8x8: {
        blockX = kLargeBlockSide;
        blockY = kLargeBlockSide;
        isHdr = false;
    } break;
    case Core::ImageFormat::Astc8x8Hdr: {
        blockX = kLargeBlockSide;
        blockY = kLargeBlockSide;
        isHdr = true;
    } break;
    default: {
        RUNIC_ERR_FAIL_MSG("astcenc: Cannot decompress Image with a non-ASTC format: " +
                           std::string(Core::ImageFormatName(srcFormat)) + ".");
    } break;
    }

    // Initialize astcenc.
    const astcenc_profile profile = isHdr ? ASTCENC_PRF_HDR : ASTCENC_PRF_LDR;

    astcenc_config config;
    const float quality = kQuality;
    const std::uint32_t flags = ASTCENC_FLG_DECOMPRESS_ONLY;

    astcenc_error status = astcenc_config_init(profile, blockX, blockY, kBlockDepth, quality, flags, &config);
    RUNIC_ERR_FAIL_COND_MSG(status != ASTCENC_SUCCESS, "astcenc: Configuration initialization failed: " +
                                                           std::string(astcenc_get_error_string(status)) + ".");

    // Context allocation.
    astcenc_context *context = nullptr;
    const unsigned int threadCount = kThreadCount;

    status = astcenc_context_alloc(&config, threadCount, &context, kNoParentContext);
    RUNIC_ERR_FAIL_COND_MSG(status != ASTCENC_SUCCESS, "astcenc: Context allocation failed: " +
                                                           std::string(astcenc_get_error_string(status)) + ".");

    const Core::ImageFormat targetFormat = isHdr ? Core::ImageFormat::Rgbah : Core::ImageFormat::Rgba8;

    const bool hasMipmaps = image.HasMipmaps();
    const std::uint32_t width = image.Width();
    const std::uint32_t height = image.Height();

    const std::size_t destSize = Core::ImageDataSize(width, height, targetFormat, hasMipmaps);
    std::vector<std::uint8_t> destData(destSize);
    std::uint8_t *destWrite = destData.data();

    // Decompress image.
    const std::uint32_t mipCount = hasMipmaps ? Core::RequiredMipmaps(width, height, targetFormat) : 0;
    const std::uint8_t *srcData = image.Pixels().data();

    for (std::uint32_t i = 0; i < mipCount + 1; i++) {
        const std::size_t srcOfs = Core::Image::GetImageMipmapOffset(width, height, srcFormat, i);
        const std::uint8_t *mipData = &srcData[srcOfs];

        std::size_t srcSize;
        if (i == mipCount) {
            srcSize = image.Pixels().size() - srcOfs;
        } else {
            srcSize = Core::Image::GetImageMipmapOffset(width, height, srcFormat, i + 1) - srcOfs;
        }

        std::uint32_t dstMipW = 0;
        std::uint32_t dstMipH = 0;
        const std::size_t dstOfs =
            Core::Image::GetImageMipmapOffsetAndDimensions(width, height, targetFormat, i, dstMipW, dstMipH);
        std::uint8_t *destMipWrite = &destWrite[dstOfs];

        astcenc_image level;
        level.dim_x = dstMipW;
        level.dim_y = dstMipH;
        level.dim_z = kImageDepth;
        level.data_type = isHdr ? ASTCENC_TYPE_F16 : ASTCENC_TYPE_U8;
        level.data = reinterpret_cast<void **>(&destMipWrite);

        const astcenc_swizzle swizzle = {ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};

        status = astcenc_decompress_image(context, mipData, srcSize, &level, &swizzle, kThreadIndex);
        RUNIC_ERR_BREAK_MSG(status != ASTCENC_SUCCESS, "astcenc: ASTC decompression failed: " +
                                                           std::string(astcenc_get_error_string(status)) + ".");
        RUNIC_ERR_BREAK_MSG(level.dim_z > kImageDepth,
                            "astcenc: ASTC decompression failed because this is a 3D texture, which is not supported.");

        astcenc_compress_reset(context);
    }

    astcenc_context_free(context);

    // Replace original image with compressed one.
    image.SetData(width, height, hasMipmaps, targetFormat, std::move(destData));

    RUNIC_LOG_DEBUG("RUNIC: astcenc: Decompression took {} ms.", TicksMsec() - startTime);
}

} // namespace Runic::Renderer::Detail
