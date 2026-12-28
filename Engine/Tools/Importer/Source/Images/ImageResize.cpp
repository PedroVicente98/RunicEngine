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
// IMP-3: Godot's Image::resize and resize_to_po2 with their scalers (nearest, bilinear, cubic, Lanczos, and trilinear
// across two mipmap levels), which 4.8's compressors call to bring an image up to whole blocks.

#include "Image.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "ImageDetail.hpp"

namespace Runic::Importer {

namespace {

// Godot's ImageScaleType: whether a 16-bit component is a half float or an integer.
enum class ScaleType : std::uint8_t { Int, Float };

template <class T> T LoadAt(const std::uint8_t *base, std::size_t index) {
    T value;
    std::memcpy(&value, base + index * sizeof(T), sizeof(T));
    return value;
}
template <class T> void StoreAt(std::uint8_t *base, std::size_t index, T value) {
    std::memcpy(base + index * sizeof(T), &value, sizeof(T));
}

// Godot's Math::fast_ftoi: round to the nearest integer, ties to even.
int FastFtoi(float value) { return int(std::rint(value)); }

constexpr int kByteTop = 255;
constexpr int kShortTop = 65535;

double BicubicInterpKernel(double x) {
    x = std::abs(x);
    double bc = 0;
    if (x <= 1) {
        bc = (1.5 * x - 2.5) * x * x + 1;
    } else if (x < 2) {
        bc = ((-0.5 * x + 2.5) * x - 4) * x + 2;
    }
    return bc;
}

template <int CC, class T, ScaleType Type>
void ScaleCubic(const std::uint8_t *src, std::uint8_t *dst, std::uint32_t srcWidth, std::uint32_t srcHeight,
                std::uint32_t dstWidth, std::uint32_t dstHeight) {
    const int width = int(srcWidth);
    const int height = int(srcHeight);
    const double xfac = double(width) / dstWidth;
    const double yfac = double(height) / dstHeight;
    const int ymax = height - 1;
    const int xmax = width - 1;
    for (std::uint32_t y = 0; y < dstHeight; ++y) {
        const double oy = double(y + 0.5) * yfac - 0.5;
        const int oy1 = int(oy);
        const double dy = oy - double(oy1);
        for (std::uint32_t x = 0; x < dstWidth; ++x) {
            const double ox = double(x + 0.5) * xfac - 0.5;
            const int ox1 = int(ox);
            const double dx = ox - double(ox1);
            const std::size_t out = (std::size_t(y) * dstWidth + x) * CC;
            double color[CC] = {};
            for (int n = -1; n < 3; ++n) {
                [[maybe_unused]] const double k1 = BicubicInterpKernel(dy - double(n));
                const int oy2 = std::clamp(oy1 + n, 0, std::max(ymax, 0));
                for (int m = -1; m < 3; ++m) {
                    [[maybe_unused]] const double k2 = k1 * BicubicInterpKernel(double(m) - dx);
                    const int ox2 = std::clamp(ox1 + m, 0, std::max(xmax, 0));
                    const std::size_t p = (std::size_t(oy2) * srcWidth + ox2) * CC;
                    for (int i = 0; i < CC; ++i) {
                        if constexpr (sizeof(T) == 2 && Type == ScaleType::Float) {
                            // Godot assigns rather than accumulates for half floats; kept as it is.
                            color[i] = Detail::HalfToFloat(LoadAt<T>(src, p + i));
                        } else {
                            color[i] += LoadAt<T>(src, p + i) * k2;
                        }
                    }
                }
            }
            for (int i = 0; i < CC; ++i) {
                if constexpr (sizeof(T) == 1) {
                    StoreAt<T>(dst, out + i, T(std::clamp(FastFtoi(float(color[i])), 0, kByteTop)));
                } else if constexpr (sizeof(T) == 2) {
                    if constexpr (Type == ScaleType::Float) {
                        StoreAt<T>(dst, out + i, Detail::FloatToHalf(float(color[i])));
                    } else {
                        StoreAt<T>(dst, out + i, T(std::clamp(FastFtoi(float(color[i])), 0, kShortTop)));
                    }
                } else {
                    StoreAt<T>(dst, out + i, T(color[i]));
                }
            }
        }
    }
}

template <int CC, class T, ScaleType Type>
void ScaleBilinear(const std::uint8_t *src, std::uint8_t *dst, std::uint32_t srcWidth, std::uint32_t srcHeight,
                   std::uint32_t dstWidth, std::uint32_t dstHeight) {
    constexpr std::uint32_t kFracBits = 8;
    constexpr std::uint32_t kFracLen = (1 << kFracBits);
    constexpr std::uint32_t kFracHalf = (kFracLen >> 1);
    constexpr std::uint32_t kFracMask = kFracLen - 1;
    for (std::uint32_t i = 0; i < dstHeight; ++i) {
        // Add 0.5 in order to interpolate based on pixel center.
        const std::uint32_t srcYofsUpFp = std::uint32_t((i + 0.5) * srcHeight * kFracLen / dstHeight);
        // The nearest source pixel centre above, truncated to its row.
        const std::uint32_t srcYofsUp = srcYofsUpFp >= kFracHalf ? (srcYofsUpFp - kFracHalf) >> kFracBits : 0;
        std::uint32_t srcYofsDown = (srcYofsUpFp + kFracHalf) >> kFracBits;
        if (srcYofsDown >= srcHeight) {
            srcYofsDown = srcHeight - 1;
        }
        // The distance to the pixel centre of srcYofsUp.
        std::uint32_t srcYofsFrac = srcYofsUpFp & kFracMask;
        srcYofsFrac = srcYofsFrac >= kFracHalf ? srcYofsFrac - kFracHalf : srcYofsFrac + kFracHalf;
        const std::uint32_t yOfsUp = srcYofsUp * srcWidth * CC;
        const std::uint32_t yOfsDown = srcYofsDown * srcWidth * CC;
        for (std::uint32_t j = 0; j < dstWidth; ++j) {
            const std::uint32_t srcXofsLeftFp = std::uint32_t((j + 0.5) * srcWidth * kFracLen / dstWidth);
            std::uint32_t srcXofsLeft = srcXofsLeftFp >= kFracHalf ? (srcXofsLeftFp - kFracHalf) >> kFracBits : 0;
            std::uint32_t srcXofsRight = (srcXofsLeftFp + kFracHalf) >> kFracBits;
            if (srcXofsRight >= srcWidth) {
                srcXofsRight = srcWidth - 1;
            }
            std::uint32_t srcXofsFrac = srcXofsLeftFp & kFracMask;
            srcXofsFrac = srcXofsFrac >= kFracHalf ? srcXofsFrac - kFracHalf : srcXofsFrac + kFracHalf;
            srcXofsLeft *= CC;
            srcXofsRight *= CC;
            for (std::uint32_t l = 0; l < CC; ++l) {
                const std::size_t out = std::size_t(i) * dstWidth * CC + j * CC + l;
                if constexpr (sizeof(T) == 1) {
                    const std::uint32_t p00 = std::uint32_t(src[yOfsUp + srcXofsLeft + l]) << kFracBits;
                    const std::uint32_t p10 = std::uint32_t(src[yOfsUp + srcXofsRight + l]) << kFracBits;
                    const std::uint32_t p01 = std::uint32_t(src[yOfsDown + srcXofsLeft + l]) << kFracBits;
                    const std::uint32_t p11 = std::uint32_t(src[yOfsDown + srcXofsRight + l]) << kFracBits;
                    const std::uint32_t interpUp = p00 + (((p10 - p00) * srcXofsFrac) >> kFracBits);
                    const std::uint32_t interpDown = p01 + (((p11 - p01) * srcXofsFrac) >> kFracBits);
                    std::uint32_t interp = interpUp + (((interpDown - interpUp) * srcYofsFrac) >> kFracBits);
                    interp >>= kFracBits;
                    dst[out] = std::uint8_t(interp);
                } else {
                    const float xofsFrac = float(srcXofsFrac) / (1 << kFracBits);
                    const float yofsFrac = float(srcYofsFrac) / (1 << kFracBits);
                    const auto read = [&](std::size_t at) {
                        if constexpr (sizeof(T) == 2 && Type == ScaleType::Float) {
                            return Detail::HalfToFloat(LoadAt<T>(src, at));
                        } else {
                            return float(LoadAt<T>(src, at));
                        }
                    };
                    const float p00 = read(yOfsUp + srcXofsLeft + l);
                    const float p10 = read(yOfsUp + srcXofsRight + l);
                    const float p01 = read(yOfsDown + srcXofsLeft + l);
                    const float p11 = read(yOfsDown + srcXofsRight + l);
                    const float interpUp = p00 + (p10 - p00) * xofsFrac;
                    const float interpDown = p01 + (p11 - p01) * xofsFrac;
                    const float interp = interpUp + ((interpDown - interpUp) * yofsFrac);
                    if constexpr (sizeof(T) == 2 && Type == ScaleType::Float) {
                        StoreAt<T>(dst, out, Detail::FloatToHalf(interp));
                    } else if constexpr (sizeof(T) == 2) {
                        StoreAt<T>(dst, out, std::uint16_t(interp));
                    } else {
                        StoreAt<T>(dst, out, interp);
                    }
                }
            }
        }
    }
}

template <int CC, class T>
void ScaleNearest(const std::uint8_t *src, std::uint8_t *dst, std::uint32_t srcWidth, std::uint32_t srcHeight,
                  std::uint32_t dstWidth, std::uint32_t dstHeight) {
    for (std::uint32_t i = 0; i < dstHeight; ++i) {
        const std::uint32_t srcYofs = std::uint32_t((i + 0.5) * srcHeight / dstHeight);
        const std::uint32_t yOfs = srcYofs * srcWidth * CC;
        for (std::uint32_t j = 0; j < dstWidth; ++j) {
            std::uint32_t srcXofs = std::uint32_t((j + 0.5) * srcWidth / dstWidth);
            srcXofs *= CC;
            for (std::uint32_t l = 0; l < CC; ++l) {
                StoreAt<T>(dst, std::size_t(i) * dstWidth * CC + j * CC + l, LoadAt<T>(src, yOfs + srcXofs + l));
            }
        }
    }
}

// Godot's LANCZOS_TYPE: the kernel's half width, in pixels.
constexpr int kLanczosType = 3;

// Godot's Math::sincn.
float Sincn(float x) {
    const float px = std::numbers::pi_v<float> * x;
    return px == 0 ? 1 : std::sin(px) / px;
}

float Lanczos(float x) { return std::abs(x) >= kLanczosType ? 0 : Sincn(x) * Sincn(x / kLanczosType); }

template <int CC, class T, ScaleType Type>
void ScaleLanczos(const std::uint8_t *src, std::uint8_t *dst, std::uint32_t srcWidthIn, std::uint32_t srcHeightIn,
                  std::uint32_t dstWidthIn, std::uint32_t dstHeightIn) {
    const std::int32_t srcWidth = std::int32_t(srcWidthIn);
    const std::int32_t srcHeight = std::int32_t(srcHeightIn);
    const std::int32_t dstHeight = std::int32_t(dstHeightIn);
    const std::int32_t dstWidth = std::int32_t(dstWidthIn);
    // The first pass goes to a buffer.
    std::vector<float> buffer(std::size_t(srcHeight) * dstWidth * CC);
    { // First pass (horizontal).
        const float xScale = float(srcWidth) / float(dstWidth);
        const float scaleFactor = std::max(xScale, 1.0f); // a larger kernel only when downscaling
        const std::int32_t halfKernel = std::int32_t(kLanczosType * scaleFactor);
        std::vector<float> kernel(std::size_t(halfKernel) * 2);
        for (std::int32_t bufferX = 0; bufferX < dstWidth; ++bufferX) {
            // The corresponding point on the source image, offset by 0.5 so it uses the pixel's centre.
            const float srcX = (float(bufferX) + 0.5f) * xScale;
            const std::int32_t startX = std::max(0, std::int32_t(srcX) - halfKernel + 1);
            const std::int32_t endX = std::min(srcWidth - 1, std::int32_t(srcX) + halfKernel);
            // The kernel all the pixels of the column use.
            for (std::int32_t targetX = startX; targetX <= endX; ++targetX) {
                kernel[targetX - startX] = Lanczos((float(targetX) + 0.5f - srcX) / scaleFactor);
            }
            for (std::int32_t bufferY = 0; bufferY < srcHeight; ++bufferY) {
                float pixel[CC] = {0};
                float weight = 0;
                for (std::int32_t targetX = startX; targetX <= endX; ++targetX) {
                    const float lanczosVal = kernel[targetX - startX];
                    weight += lanczosVal;
                    const std::size_t at = (std::size_t(bufferY) * srcWidth + targetX) * CC;
                    for (std::uint32_t i = 0; i < CC; ++i) {
                        if constexpr (sizeof(T) == 2 && Type == ScaleType::Float) {
                            pixel[i] += Detail::HalfToFloat(LoadAt<T>(src, at + i)) * lanczosVal;
                        } else {
                            pixel[i] += float(LoadAt<T>(src, at + i)) * lanczosVal;
                        }
                    }
                }
                float *dstData = buffer.data() + (std::size_t(bufferY) * dstWidth + bufferX) * CC;
                for (std::uint32_t i = 0; i < CC; ++i) {
                    dstData[i] = pixel[i] / weight; // normalize the sum of all the samples
                }
            }
        }
    }
    { // Second pass (vertical, and the result).
        const float yScale = float(srcHeight) / float(dstHeight);
        const float scaleFactor = std::max(yScale, 1.0f);
        const std::int32_t halfKernel = std::int32_t(kLanczosType * scaleFactor);
        std::vector<float> kernel(std::size_t(halfKernel) * 2);
        for (std::int32_t dstY = 0; dstY < dstHeight; ++dstY) {
            const float bufferY = (float(dstY) + 0.5f) * yScale;
            const std::int32_t startY = std::max(0, std::int32_t(bufferY) - halfKernel + 1);
            const std::int32_t endY = std::min(srcHeight - 1, std::int32_t(bufferY) + halfKernel);
            for (std::int32_t targetY = startY; targetY <= endY; ++targetY) {
                kernel[targetY - startY] = Lanczos((float(targetY) + 0.5f - bufferY) / scaleFactor);
            }
            for (std::int32_t dstX = 0; dstX < dstWidth; ++dstX) {
                float pixel[CC] = {0};
                float weight = 0;
                for (std::int32_t targetY = startY; targetY <= endY; ++targetY) {
                    const float lanczosVal = kernel[targetY - startY];
                    weight += lanczosVal;
                    const float *bufferData = buffer.data() + (std::size_t(targetY) * dstWidth + dstX) * CC;
                    for (std::uint32_t i = 0; i < CC; ++i) {
                        pixel[i] += bufferData[i] * lanczosVal;
                    }
                }
                const std::size_t out = (std::size_t(dstY) * dstWidth + dstX) * CC;
                for (std::uint32_t i = 0; i < CC; ++i) {
                    pixel[i] /= weight;
                    if constexpr (sizeof(T) == 1) {
                        StoreAt<T>(dst, out + i, T(std::clamp(FastFtoi(pixel[i]), 0, kByteTop)));
                    } else if constexpr (sizeof(T) == 2) {
                        if constexpr (Type == ScaleType::Float) {
                            StoreAt<T>(dst, out + i, Detail::FloatToHalf(pixel[i]));
                        } else {
                            StoreAt<T>(dst, out + i, T(std::clamp(FastFtoi(pixel[i]), 0, kShortTop)));
                        }
                    } else {
                        StoreAt<T>(dst, out + i, pixel[i]);
                    }
                }
            }
        }
    }
}

void Overlay(const std::uint8_t *src, std::uint8_t *dst, float alpha, std::uint32_t width, std::uint32_t height,
             std::uint32_t pixelSize) {
    // Godot's _overlay: byte by byte, whatever the format.
    constexpr float kFullWeight = 256.0f;
    constexpr std::uint16_t kFull = 256;
    constexpr std::uint32_t kWeightShift = 8;
    const std::uint16_t weight = std::min(std::uint16_t(alpha * kFullWeight), kFull);
    for (std::size_t i = 0; i < std::size_t(width) * height * pixelSize; ++i) {
        dst[i] = std::uint8_t((dst[i] * (kFull - weight) + src[i] * weight) >> kWeightShift);
    }
}

// Godot's switches in resize: the scaler for the format's family and its channel count. Scale takes the channel
// count, the component type and whether 16-bit components are half floats.
template <class Scale> void ByFormat(ImageFormat format, Scale scale) {
    using F = ImageFormat;
    const std::uint32_t size = FormatPixelSize(format);
    const auto byChannels = [&]<class T, ScaleType Type>() {
        switch (size / sizeof(T)) {
        case 1:
            scale.template operator()<1, T, Type>();
            break;
        case 2:
            scale.template operator()<2, T, Type>();
            break;
        case 3:
            scale.template operator()<3, T, Type>();
            break;
        case 4:
            scale.template operator()<4, T, Type>();
            break;
        default:
            break;
        }
    };
    if (format >= F::L8 && format <= F::Rgba8) {
        byChannels.template operator()<std::uint8_t, ScaleType::Int>();
    } else if (format >= F::Rf && format <= F::Rgbaf) {
        byChannels.template operator()<float, ScaleType::Float>();
    } else if (format >= F::Rh && format <= F::Rgbah) {
        byChannels.template operator()<std::uint16_t, ScaleType::Float>();
    } else if (format >= F::R16 && format <= F::Rgba16i) {
        byChannels.template operator()<std::uint16_t, ScaleType::Int>();
    }
}

bool IsPowerOfTwo(std::uint32_t x) { return x != 0 && (x & (x - 1)) == 0; }

// Godot's Math::next_power_of_2: 0 stays 0.
std::uint32_t NextPowerOfTwo(std::uint32_t x) {
    if (x == 0) {
        return 0;
    }
    --x;
    x |= x >> 1;
    x |= x >> 2;
    x |= x >> 4;
    x |= x >> 8;
    x |= x >> 16;
    return ++x;
}

} // namespace

bool Image::IsSizePo2() const noexcept { return IsPowerOfTwo(m_Width) && IsPowerOfTwo(m_Height); }

Core::Result<void> Image::ResizeToPo2(bool square, Interpolation interpolation) {
    if (IsFormatCompressed(m_Format)) {
        return Core::Fail("image: cannot resize a compressed image (" + std::string(ImageFormatName(m_Format)) + ")");
    }
    std::uint32_t w = NextPowerOfTwo(m_Width);
    std::uint32_t h = NextPowerOfTwo(m_Height);
    if (square) {
        w = h = std::max(w, h);
    }
    if (w == m_Width && h == m_Height) {
        if (!square || w == h) {
            return {}; // nothing to do
        }
    }
    return Resize(w, h, interpolation);
}

Core::Result<void> Image::Resize(std::uint32_t width, std::uint32_t height, Interpolation interpolation) {
    if (m_Pixels.empty()) {
        return Core::Fail("image: cannot resize an empty image");
    }
    if (IsFormatCompressed(m_Format)) {
        return Core::Fail("image: cannot resize a compressed image (" + std::string(ImageFormatName(m_Format)) + ")");
    }
    if (width == 0 || height == 0 || width > kMaxSide || height > kMaxSide) {
        return Core::Fail("image: cannot resize to " + std::to_string(width) + "x" + std::to_string(height) +
                          ": outside 1.." + std::to_string(kMaxSide) + " a side");
    }
    if (width == m_Width && height == m_Height) {
        return {};
    }

    // Convert the image to the formats that may be resized.
    const ImageFormat originalFormat = m_Format;
    if (originalFormat == ImageFormat::Rgb565 || originalFormat == ImageFormat::Rgba4444) {
        (void)Convert(ImageFormat::Rgba8);
    } else if (originalFormat == ImageFormat::Rgbe9995) {
        (void)Convert(ImageFormat::Rgbh);
    }

    constexpr bool kNoMipmaps = false;
    Image dst = Create(width, height, kNoMipmaps, m_Format).Value();

    // Mipmap-aware scaling: trilinear reads the two levels nearest the new size and blends them.
    bool mipmapAware = interpolation == Interpolation::Trilinear;
    Image dst2;
    std::uint32_t mip1 = 0;
    std::uint32_t mip2 = 0;
    float mip1Weight = 0;
    if (mipmapAware) {
        const float avgScale = (float(width) / m_Width + float(height) / m_Height) * 0.5f;
        if (avgScale >= 1.0f) {
            mipmapAware = false;
        } else {
            const float level = std::log(1.0f / avgScale) / std::log(2.0f);
            mip1 = std::uint32_t(std::clamp(int(std::floor(level)), 0, int(MipmapCount())));
            mip2 = std::uint32_t(std::clamp(int(std::ceil(level)), 0, int(MipmapCount())));
            mip1Weight = 1.0f - (level - float(mip1));
        }
    }
    const bool interpolateMipmaps = mipmapAware && mip1 != mip2;
    if (interpolateMipmaps) {
        dst2 = Create(width, height, kNoMipmaps, m_Format).Value();
    }
    const bool hadMipmaps = m_Mipmaps;
    if (interpolateMipmaps && !hadMipmaps) {
        (void)GenerateMipmaps();
    }

    const std::uint8_t *read = m_Pixels.data();
    std::uint8_t *write = dst.m_Pixels.data();
    const std::uint32_t srcWidth = m_Width;
    const std::uint32_t srcHeight = m_Height;
    switch (interpolation) {
    case Interpolation::Nearest:
        ByFormat(m_Format, [&]<int CC, class T, ScaleType>() {
            ScaleNearest<CC, T>(read, write, srcWidth, srcHeight, width, height);
        });
        break;
    case Interpolation::Bilinear:
    case Interpolation::Trilinear: {
        constexpr int kPasses = 2;
        for (int i = 0; i < kPasses; ++i) {
            std::uint32_t levelWidth = 0;
            std::uint32_t levelHeight = 0;
            const std::uint8_t *levelRead = nullptr;
            if (!mipmapAware) {
                if (i != 0) {
                    break; // no need for a second pass
                }
                levelWidth = srcWidth;
                levelHeight = srcHeight;
                levelRead = read;
            } else if (i == 0) {
                // Read from the first level to interpolate (when both are the same, nothing is interpolated, but
                // the right level is sampled).
                const MipmapLevel level = Level(mip1);
                levelWidth = level.width;
                levelHeight = level.height;
                levelRead = m_Pixels.data() + level.offset;
            } else if (!interpolateMipmaps) {
                break; // no second image to make
            } else {
                // Read from the second level, and write to the second image.
                const MipmapLevel level = Level(mip2);
                levelWidth = level.width;
                levelHeight = level.height;
                levelRead = m_Pixels.data() + level.offset;
                write = dst2.m_Pixels.data();
            }
            ByFormat(m_Format, [&]<int CC, class T, ScaleType Type>() {
                ScaleBilinear<CC, T, Type>(levelRead, write, levelWidth, levelHeight, width, height);
            });
        }
        if (interpolateMipmaps) {
            // Read again from the first scaled level, to overlay it on the second.
            Overlay(dst.m_Pixels.data(), write, mip1Weight, width, height, FormatPixelSize(m_Format));
        }
        break;
    }
    case Interpolation::Cubic:
        ByFormat(m_Format, [&]<int CC, class T, ScaleType Type>() {
            ScaleCubic<CC, T, Type>(read, write, srcWidth, srcHeight, width, height);
        });
        break;
    case Interpolation::Lanczos:
        ByFormat(m_Format, [&]<int CC, class T, ScaleType Type>() {
            ScaleLanczos<CC, T, Type>(read, write, srcWidth, srcHeight, width, height);
        });
        break;
    }

    if (interpolateMipmaps) {
        dst = std::move(dst2);
    }
    if (hadMipmaps) {
        (void)dst.GenerateMipmaps();
    }
    *this = std::move(dst);

    // Convert the image back to its original format.
    if (originalFormat != m_Format) {
        (void)Convert(originalFormat);
    }
    return {};
}

} // namespace Runic::Importer
