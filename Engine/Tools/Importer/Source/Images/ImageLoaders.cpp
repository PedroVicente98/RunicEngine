/**************************************************************************/
/*  png_driver_common.cpp                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/png/png_driver_common.cpp; rewritten in Runic
// types. Runic: also derived from modules/jpg/image_loader_libjpeg_turbo.cpp. IMP-1: images from their files — libpng's
// simplified API as Godot's png_to_image calls it, and libjpeg-turbo's TurboJPEG 3 API as Godot's
// jpeg_turbo_load_image_from_buffer calls it.

#include "ImageLoaders.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <png.h>
#include <turbojpeg.h>

namespace Runic::Importer {

using Core::Image;
using Core::ImageFormat;

namespace {

constexpr int kJpegBitsPerSample = 8;
constexpr int kTightRows = 0; // TurboJPEG: rows packed without padding

constexpr bool kNoMipmaps = false;

// Godot's check_error: a failure is an error; a warning alone is not.
bool PngFailed(const png_image &image) { return (PNG_IMAGE_FAILED(image) & PNG_IMAGE_ERROR) != 0; }

std::string Lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

// TurboJPEG's handle, freed when it goes.
struct TurboJpeg {
    tjhandle handle = tj3Init(TJINIT_DECOMPRESS);
    ~TurboJpeg() {
        if (handle != nullptr) {
            tj3Destroy(handle);
        }
    }
};

} // namespace

Core::Result<Image> LoadPng(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) {
        return Core::Fail("png: no bytes");
    }
    png_image png;
    std::memset(&png, 0, sizeof(png));
    png.version = PNG_IMAGE_VERSION;
    const int begun = png_image_begin_read_from_memory(&png, bytes.data(), bytes.size());
    if (!begun || PngFailed(png)) {
        const std::string message = png.message;
        png_image_free(&png);
        return Core::Fail("png: " + message);
    }
    // Godot: RGBA order, 8-bit components, a palette expanded.
    png.format &= ~(PNG_FORMAT_FLAG_BGR | PNG_FORMAT_FLAG_AFIRST | PNG_FORMAT_FLAG_LINEAR | PNG_FORMAT_FLAG_COLORMAP);
    ImageFormat format = ImageFormat::Rgba8;
    switch (png.format) {
    case PNG_FORMAT_GRAY:
        format = ImageFormat::L8;
        break;
    case PNG_FORMAT_GA:
        format = ImageFormat::La8;
        break;
    case PNG_FORMAT_RGB:
        format = ImageFormat::Rgb8;
        break;
    case PNG_FORMAT_RGBA:
        format = ImageFormat::Rgba8;
        break;
    default:
        png_image_free(&png);
        return Core::Fail("png: unsupported format " + std::to_string(png.format));
    }
    // Godot: 16-bit files without sRGB or gAMA chunks are taken as sRGB.
    png.flags |= PNG_IMAGE_FLAG_16BIT_sRGB;
    const png_uint_32 stride = PNG_IMAGE_ROW_STRIDE(png);
    std::vector<std::uint8_t> pixels(PNG_IMAGE_BUFFER_SIZE(png, stride));
    const int finished = png_image_finish_read(&png, nullptr, pixels.data(), png_int_32(stride), nullptr);
    if (!finished || PngFailed(png)) {
        const std::string message = png.message;
        png_image_free(&png);
        return Core::Fail("png: " + message);
    }
    return Image::FromData(png.width, png.height, kNoMipmaps, format, std::move(pixels));
}

Core::Result<Image> LoadJpeg(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) {
        return Core::Fail("jpeg: no bytes");
    }
    TurboJpeg tj;
    if (tj.handle == nullptr) {
        return Core::Fail("jpeg: TurboJPEG did not start");
    }
    if (tj3DecompressHeader(tj.handle, bytes.data(), bytes.size()) < 0) {
        return Core::Fail(std::string("jpeg: ") + tj3GetErrorStr(tj.handle));
    }
    const int width = tj3Get(tj.handle, TJPARAM_JPEGWIDTH);
    const int height = tj3Get(tj.handle, TJPARAM_JPEGHEIGHT);
    const int colorspace = tj3Get(tj.handle, TJPARAM_COLORSPACE);
    if (std::uint64_t(std::max(width, 0)) * std::uint64_t(std::max(height, 0)) > Image::kMaxPixels) {
        return Core::Fail("jpeg: too many pixels for an image; the most is " + std::to_string(Image::kMaxPixels));
    }
    if (tj3Get(tj.handle, TJPARAM_PRECISION) > kJpegBitsPerSample) {
        return Core::Fail("jpeg: more than 8 bits a sample is not supported");
    }
    if (width <= 0 || height <= 0) {
        return Core::Fail("jpeg: no size");
    }
    TJPF pixelFormat = TJPF_RGB;
    ImageFormat format = ImageFormat::Rgb8;
    if (colorspace == TJCS_GRAY) {
        pixelFormat = TJPF_GRAY;
        format = ImageFormat::L8;
    } else if (colorspace == TJCS_CMYK || colorspace == TJCS_YCCK) {
        return Core::Fail("jpeg: CMYK and YCCK are not supported");
    }
    std::vector<std::uint8_t> pixels(std::size_t(width) * height * tjPixelSize[pixelFormat]);
    if (tj3Decompress8(tj.handle, bytes.data(), bytes.size(), pixels.data(), kTightRows, pixelFormat) < 0 &&
        tj3GetErrorCode(tj.handle) == TJERR_FATAL) {
        return Core::Fail(std::string("jpeg: ") + tj3GetErrorStr(tj.handle));
    }
    return Image::FromData(std::uint32_t(width), std::uint32_t(height), kNoMipmaps, format, std::move(pixels));
}

Core::Result<Image> LoadImageFile(const std::filesystem::path &file) {
    const std::string extension = Lowercase(file.extension().string());
    const bool png = extension == ".png";
    const bool jpeg = extension == ".jpg" || extension == ".jpeg";
    if (!png && !jpeg) {
        return Core::Fail(file.string() + ": not an image the Importer reads (.png, .jpg, .jpeg)");
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return Core::Fail(file.string() + ": cannot be read");
    }
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto image = png ? LoadPng(bytes) : LoadJpeg(bytes);
    if (!image) {
        return Core::Fail(file.string() + ": " + image.GetError().message);
    }
    return image;
}

} // namespace Runic::Importer
