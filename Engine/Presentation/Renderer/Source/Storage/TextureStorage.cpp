/**************************************************************************/
/*  texture_storage.cpp                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/texture_storage.cpp; rewritten in Runic types.

#include "Storage/TextureStorage.hpp"

#include "Device/ErrorChecks.hpp"
#include "HalfFloat.hpp"
#include "ImageCodecs/ImageDecompressors.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <string>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "texture storage";

// Godot's default textures: 4 x 4 pixels of RGBA8 (4 x 4 x 4 in 3D), a cubemap's six faces one layer each.
constexpr std::uint32_t kDefaultTextureSide = 4;
constexpr int kDefaultTexturePixels = kDefaultTextureSide * kDefaultTextureSide;
constexpr int kDefault3dTexturePixels = kDefaultTexturePixels * kDefaultTextureSide;
constexpr int kRgba8PixelSize = 4;
constexpr int kCubemapLayers = 6;
// An RGBA8 pixel's channels, and the values Godot writes in them.
constexpr int kRed = 0;
constexpr int kGreen = 1;
constexpr int kBlue = 2;
constexpr int kAlpha = 3;
constexpr std::uint8_t kChannelFull = 255;
constexpr std::uint8_t kChannelHalf = 128;
constexpr std::uint8_t kChannelNone = 0;
// The depth defaults: Math::make_half_float(1.0f) in each 16-bit texel.
constexpr int kDepthTexelSize = 2;
constexpr float kDepthFar = 1.0f;
// Godot's default multimesh buffer: 16 RGBA8 texels.
constexpr std::uint32_t kMultimeshBufferTexels = 16;
// A texture one level deep, one slice thick (Godot's 1s in its texture formats).
constexpr int kOneMipmap = 1;
constexpr int kFlatDepth = 1;
// Godot's texture placeholders: a 4 x 4 checkerboard, four layers deep in 3D.
constexpr int kPlaceholderSize = 4;
constexpr int kPlaceholder3dDepth = 4;
constexpr bool kNoMipmaps = false;
// Its squares: magenta and opaque black.
constexpr Math::Vec4 kPlaceholderMagenta{1.0f, 0.0f, 1.0f, 1.0f};
constexpr Math::Vec4 kPlaceholderBlack{0.0f, 0.0f, 0.0f, 1.0f};
// Godot's limits on a drawable texture's side.
constexpr int kDrawableMinSide = 1;
constexpr int kDrawableMaxSide = 16384;
// The RGB10_A2 expansion of texture_2d_get: 10-bit and 2-bit channels into four half floats.
constexpr std::uint32_t kTenBitMask = 0x3FF;
constexpr std::uint32_t kTwoBitMask = 0x3;
constexpr int kGreenShift = 10;
constexpr int kBlueShift = 20;
constexpr int kAlphaShift = 30;
constexpr float kTenBitMax = 1023.0;
constexpr float kTwoBitMax = 3.0;
constexpr int kRgb10A2PixelSize = 4;
constexpr int kHalfChannels = 4;
constexpr int kHalfExpansion = 2;
// Godot's `false &&`: the RGB8 device formats are never used, an RGB8 image becomes RGBA8.
constexpr bool kUseRgb8Formats = false;

// The usage _validate_texture_format asks the device about.
constexpr TextureUsage kSampledUpdatable = TextureUsage::Sampling | TextureUsage::CanUpdate;

// Godot's Image::get_data: the image's pixels, every level.
std::vector<std::uint8_t> GetData(const Core::Image &image) { return {image.Pixels().begin(), image.Pixels().end()}; }

// Godot's Vector::erase: the first element equal to the value, if any.
void VectorErase(std::vector<Core::Rid> &vector, Core::Rid value) {
    if (auto found = std::find(vector.begin(), vector.end(), value); found != vector.end()) {
        vector.erase(found);
    }
}

// Godot's Image::convert prints its error; Core's returns it.
void ConvertImage(Core::Image &image, Core::ImageFormat format) {
    if (Core::Result<void> converted = image.Convert(format); !converted) {
        RUNIC_ERR_PRINT(converted.GetError().message);
    }
}

// The decompressors Godot's bcdec, etcpak and astcenc modules hook into Image (ImageDecompressors.hpp).
const Core::ImageCodecs &Decompressors() {
    static const Core::ImageCodecs kDecompressors = ImageDecompressors();
    return kDecompressors;
}

Core::Image DuplicateAndConvert(const Core::Image &sourceImage, Core::ImageFormat format) {
    Core::Image image = sourceImage;
    ConvertImage(image, format);
    return image;
}

Core::Image DuplicateDecompressAndConvert(const Core::Image &sourceImage, Core::ImageFormat format) {
    Core::Image image = sourceImage;
    (void)image.Decompress(Decompressors()); // Godot's decompress reports nothing when no codec takes the format
    ConvertImage(image, format);
    return image;
}

// Godot's `Texture %s has no data.` with the texture's path.
std::string NoDataMessage(const std::string &path) {
    const std::string pathStr = path.empty() ? "with no path" : std::format("with path '{}'", path);
    return std::format("Texture {} has no data.", pathStr);
}

// Godot's Image::create_from_data, which gives an empty image (and prints why) when the data does not fit.
Core::Image CreateFromData(int width, int height, bool useMipmaps, Core::ImageFormat format,
                           std::vector<std::uint8_t> data) {
    Core::Result<Core::Image> image =
        Core::Image::FromData(std::uint32_t(width), std::uint32_t(height), useMipmaps, format, std::move(data));
    if (!image) {
        RUNIC_ERR_PRINT(image.GetError().message);
        return Core::Image();
    }
    return std::move(image).Value();
}

} // namespace

///////////////////////////////////////////////////////////////////////////
// TextureStorage::CanvasTexture

void TextureStorage::CanvasTexture::ClearCache() {
    infoCache[0] = CanvasTextureCache();
    infoCache[1] = CanvasTextureCache();
    if (invalidatedCallback != nullptr) {
        invalidatedCallback(false, invalidatedCallbackUserdata);
    }
}

TextureStorage::CanvasTexture::~CanvasTexture() {
    if (invalidatedCallback != nullptr) {
        invalidatedCallback(true, invalidatedCallbackUserdata);
    }
}

///////////////////////////////////////////////////////////////////////////
// TextureStorage::Texture

void TextureStorage::Texture::Cleanup(RenderingDevice &device) {
    if (device.TextureIsValid(rdTextureSrgb)) {
        // erase this first, as it's a dependency of the one below
        device.FreeRid(rdTextureSrgb);
    }
    if (device.TextureIsValid(rdTexture)) {
        device.FreeRid(rdTexture);
    }
    delete canvasTexture;
}

///////////////////////////////////////////////////////////////////////////
// TextureStorage

TextureStorage::TextureStorage(RenderingDevice &device) : m_Device(device) {
    { // create default textures

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture2D;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            // Opaque white.
            pv[i * kRgba8PixelSize + kRed] = kChannelFull;
            pv[i * kRgba8PixelSize + kGreen] = kChannelFull;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_WHITE] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }

        for (int i = 0; i < kDefaultTexturePixels; i++) {
            // Opaque black.
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_BLACK] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }

        for (int i = 0; i < kDefaultTexturePixels; i++) {
            // Transparent black.
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelNone;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_TRANSPARENT] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }

        for (int i = 0; i < kDefaultTexturePixels; i++) {
            // Opaque normal map "flat" color.
            pv[i * kRgba8PixelSize + kRed] = kChannelHalf;
            pv[i * kRgba8PixelSize + kGreen] = kChannelHalf;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_NORMAL] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }

        for (int i = 0; i < kDefaultTexturePixels; i++) {
            // Opaque flowmap "flat" color.
            pv[i * kRgba8PixelSize + kRed] = kChannelFull;
            pv[i * kRgba8PixelSize + kGreen] = kChannelHalf;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_ANISO] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }

        {
            TextureFormat tf;
            tf.format = DataFormat::D16Unorm;
            tf.width = kDefaultTextureSide;
            tf.height = kDefaultTextureSide;
            tf.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate |
                                            TextureUsage::DepthStencilAttachment);
            tf.textureType = Renderer::TextureType::Texture2D;

            std::vector<std::uint8_t> sv;
            sv.resize(kDefaultTexturePixels * kDepthTexelSize);
            for (int i = 0; i < kDefaultTexturePixels; i++) {
                const std::uint16_t texel = Core::MakeHalfFloat(kDepthFar);
                std::memcpy(sv.data() + i * kDepthTexelSize, &texel, kDepthTexelSize);
            }

            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_DEPTH] = m_Device.TextureCreate(tf, TextureView());
            (void)m_Device.TextureUpdate(m_DefaultRdTextures[DEFAULT_RD_TEXTURE_DEPTH], kFirstLayer, sv);
        }

        std::fill(pv.begin(), pv.begin() + kDefaultTexturePixels * kRgba8PixelSize, kChannelNone);
        m_DefaultRdTextures[DEFAULT_RD_TEXTURE_MULTIMESH_BUFFER] =
            TextureId(m_Device.TextureBufferCreate(kMultimeshBufferTexels, DataFormat::R8G8B8A8Unorm, pv).GetRid());

        // Can be skipped, is still 0 from the previous call.
        // memset(pv.ptrw(), 0, 16 * 4);
        {
            tformat.format = DataFormat::R8G8B8A8Uint;
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_2D_UINT] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default black cubemap array

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kCubemapLayers;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::TextureCubeArray;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            for (int i = 0; i < kCubemapLayers; i++) {
                vpv.push_back(pv);
            }
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_BLACK] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default white cubemap array

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kCubemapLayers;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::TextureCubeArray;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelFull;
            pv[i * kRgba8PixelSize + kGreen] = kChannelFull;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            for (int i = 0; i < kCubemapLayers; i++) {
                vpv.push_back(pv);
            }
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_WHITE] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default transparent cubemap array

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kCubemapLayers;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::TextureCubeArray;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelNone;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            for (int i = 0; i < kCubemapLayers; i++) {
                vpv.push_back(pv);
            }
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_TRANSPARENT] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default black cubemap

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kCubemapLayers;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::TextureCube;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            for (int i = 0; i < kCubemapLayers; i++) {
                vpv.push_back(pv);
            }
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_CUBEMAP_BLACK] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default white cubemap

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kCubemapLayers;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::TextureCube;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelFull;
            pv[i * kRgba8PixelSize + kGreen] = kChannelFull;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            for (int i = 0; i < kCubemapLayers; i++) {
                vpv.push_back(pv);
            }
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_CUBEMAP_WHITE] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default transparent cubemap

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kCubemapLayers;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::TextureCube;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelNone;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            for (int i = 0; i < kCubemapLayers; i++) {
                vpv.push_back(pv);
            }
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_CUBEMAP_TRANSPARENT] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default 3D

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.depth = kDefaultTextureSide;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture3D;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefault3dTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefault3dTexturePixels; i++) {
            // opaque black
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_3D_BLACK] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
        for (int i = 0; i < kDefault3dTexturePixels; i++) {
            // transparent black
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelNone;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_3D_TRANSPARENT] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
        for (int i = 0; i < kDefault3dTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelFull;
            pv[i * kRgba8PixelSize + kGreen] = kChannelFull;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_3D_WHITE] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // Creates a default 2D texture array filled with a white color.

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kOneLayer;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture2DArray;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelFull;
            pv[i * kRgba8PixelSize + kGreen] = kChannelFull;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // Creates a default 2D texture array filled with a black color.

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kOneLayer;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture2DArray;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // Creates a default 2D texture array filled with a transparent color.

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kOneLayer;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture2DArray;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelNone;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_2D_ARRAY_TRANSPARENT] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default array normal

        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kOneLayer;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture2DArray;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelHalf;
            pv[i * kRgba8PixelSize + kGreen] = kChannelHalf;
            pv[i * kRgba8PixelSize + kBlue] = kChannelFull;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_2D_ARRAY_NORMAL] =
                m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    { // create default array depth

        TextureFormat tformat;
        tformat.format = DataFormat::D16Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.arrayLayers = kOneLayer;
        tformat.usageBits =
            TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate | TextureUsage::DepthStencilAttachment);
        tformat.textureType = Renderer::TextureType::Texture2DArray;

        std::vector<std::uint8_t> sv;
        sv.resize(kDefaultTexturePixels * kDepthTexelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            const std::uint16_t texel = Core::MakeHalfFloat(kDepthFar);
            std::memcpy(sv.data() + i * kDepthTexelSize, &texel, kDepthTexelSize);
        }

        {
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_2D_ARRAY_DEPTH] = m_Device.TextureCreate(tformat, TextureView());
            (void)m_Device.TextureUpdate(m_DefaultRdTextures[DEFAULT_RD_TEXTURE_2D_ARRAY_DEPTH], kFirstLayer, sv);
        }
    }

    { // default atlas texture
        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture2D;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DecalAtlas.texture = m_Device.TextureCreate(tformat, TextureView(), vpv);
            m_DecalAtlas.textureSrgb = m_DecalAtlas.texture;
        }
    }

    { // default area light atlas texture
        TextureFormat tformat;
        tformat.format = DataFormat::R8G8B8A8Unorm;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        tformat.textureType = Renderer::TextureType::Texture2D;

        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * kRgba8PixelSize);
        for (int i = 0; i < kDefaultTexturePixels; i++) {
            pv[i * kRgba8PixelSize + kRed] = kChannelNone;
            pv[i * kRgba8PixelSize + kGreen] = kChannelNone;
            pv[i * kRgba8PixelSize + kBlue] = kChannelNone;
            pv[i * kRgba8PixelSize + kAlpha] = kChannelFull;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_AreaLightAtlas.texture = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    {
        // Create default VRS texture.
        bool vrsSupported = m_Device.HasFeature(Feature::AttachmentVrs);
        TextureFormat tformat;
        tformat.format = vrsSupported ? m_Device.VrsGetFormat() : DataFormat::R8Uint;
        tformat.width = kDefaultTextureSide;
        tformat.height = kDefaultTextureSide;
        tformat.usageBits =
            TextureUsageBits(TextureUsage::ColorAttachment | TextureUsage::Sampling | TextureUsage::Storage |
                             TextureUsage::CanUpdate | (vrsSupported ? TextureUsage::VrsAttachment : TextureUsage{}));
        tformat.textureType = Renderer::TextureType::Texture2D;

        std::uint32_t pixelSize = FormatPixelSize(tformat.format);
        std::vector<std::uint8_t> pv;
        pv.resize(kDefaultTexturePixels * pixelSize);
        for (std::size_t i = 0; i < pv.size(); i++) {
            pv[i] = kChannelNone;
        }

        {
            std::vector<std::vector<std::uint8_t>> vpv;
            vpv.push_back(pv);
            m_DefaultRdTextures[DEFAULT_RD_TEXTURE_VRS] = m_Device.TextureCreate(tformat, TextureView(), vpv);
        }
    }

    // Godot's render target SDF shader (rt_sdf) is made here; it comes with the render targets (step 5, part 4).

    // Initialize texture placeholder data for the `texture_*_placeholder_initialize()` methods.

    texture2dPlaceholder =
        Core::Image::Create(kPlaceholderSize, kPlaceholderSize, kNoMipmaps, Core::ImageFormat::Rgba8).Value();
    // Draw a magenta/black checkerboard pattern.
    for (int i = 0; i < kPlaceholderSize * kPlaceholderSize; i++) {
        const int x = i % kPlaceholderSize;
        const int y = i / kPlaceholderSize;
        texture2dPlaceholder.SetPixel(std::uint32_t(x), std::uint32_t(y),
                                      (x + y) % 2 == 0 ? kPlaceholderMagenta : kPlaceholderBlack);
    }

    texture2dArrayPlaceholder.push_back(texture2dPlaceholder);

    for (int i = 0; i < kCubemapLayers; i++) {
        cubemapPlaceholder.push_back(texture2dPlaceholder);
    }

    Core::Image texture2dPlaceholderRotated = texture2dPlaceholder;
    texture2dPlaceholderRotated.Rotate90(Core::ClockDirection::Clockwise);
    for (int i = 0; i < kPlaceholder3dDepth; i++) {
        // Alternate checkerboard pattern on odd layers (by using a copy that is rotated 90 degrees).
        texture3dPlaceholder.push_back(i % 2 == 0 ? texture2dPlaceholder : texture2dPlaceholderRotated);
    }
}

TextureStorage::~TextureStorage() {
    // Godot frees the render target SDF shader here (part 4) and the decal data (free_decal_data, checkpoint 6).

    if (m_DecalAtlas.textures.size()) {
        RUNIC_ERR_PRINT("Decal Atlas: " + std::to_string(m_DecalAtlas.textures.size()) +
                        " textures were not removed from the atlas.");
    }

    if (m_DecalAtlas.texture.IsValid()) {
        m_Device.FreeRid(m_DecalAtlas.texture);
    }

    if (m_AreaLightAtlas.textures.size()) {
        RUNIC_ERR_PRINT("Area Light Atlas: " + std::to_string(m_AreaLightAtlas.textures.size()) +
                        " textures were not removed from the atlas.");
    }

    if (m_AreaLightAtlas.texture.IsValid()) {
        m_Device.FreeRid(m_AreaLightAtlas.texture);
    }

    // Phase A's render targets, until part 4 brings Godot's.
    m_RenderTargets.Drain([&](RenderTarget &target) {
        m_Device.FreeRid(target.framebuffer);
        m_Device.FreeRid(target.color);
    });

    // def textures
    for (int i = 0; i < DEFAULT_RD_TEXTURE_MAX; i++) {
        if (m_DefaultRdTextures[i].IsValid()) {
            m_Device.FreeRid(m_DefaultRdTextures[i]);
        }
    }
}

bool TextureStorage::Free(Core::Rid rid) {
    if (OwnsTexture(rid)) {
        TextureFree(rid);
        return true;
    } else if (OwnsCanvasTexture(rid)) {
        CanvasTextureFree(rid);
        return true;
    }
    // Godot's decals and decal instances (checkpoint 6) and render targets (part 4) are freed here too.

    return false;
}

/* Canvas Texture API */

Core::Rid TextureStorage::CanvasTextureAllocate() { return m_CanvasTextureOwner.AllocateRid(); }

void TextureStorage::CanvasTextureInitialize(Core::Rid rid) { m_CanvasTextureOwner.InitializeRid(rid); }

void TextureStorage::CanvasTextureFree(Core::Rid rid) { m_CanvasTextureOwner.Free(rid); }

void TextureStorage::CanvasTextureSetChannel(Core::Rid canvasTexture, RSE::CanvasTextureChannel channel,
                                             Core::Rid texture) {
    CanvasTexture *ct = m_CanvasTextureOwner.GetOrNull(canvasTexture);
    RUNIC_ERR_FAIL_NULL(ct);

    switch (channel) {
    case RSE::CANVAS_TEXTURE_CHANNEL_DIFFUSE: {
        ct->diffuse = texture;
    } break;
    case RSE::CANVAS_TEXTURE_CHANNEL_NORMAL: {
        ct->normalMap = texture;
    } break;
    case RSE::CANVAS_TEXTURE_CHANNEL_SPECULAR: {
        ct->specular = texture;
    } break;
    }
    ct->ClearCache();
}

void TextureStorage::CanvasTextureSetShadingParameters(Core::Rid canvasTexture, const Math::Vec4 &specularColor,
                                                       float shininess) {
    CanvasTexture *ct = m_CanvasTextureOwner.GetOrNull(canvasTexture);
    RUNIC_ERR_FAIL_NULL(ct);

    ct->specularColor.r = specularColor.r;
    ct->specularColor.g = specularColor.g;
    ct->specularColor.b = specularColor.b;
    ct->specularColor.a = shininess;
}

void TextureStorage::CanvasTextureSetTextureFilter(Core::Rid canvasTexture, RSE::CanvasItemTextureFilter filter) {
    CanvasTexture *ct = m_CanvasTextureOwner.GetOrNull(canvasTexture);
    RUNIC_ERR_FAIL_NULL(ct);

    ct->textureFilter = filter;
}

void TextureStorage::CanvasTextureSetTextureRepeat(Core::Rid canvasTexture, RSE::CanvasItemTextureRepeat repeat) {
    CanvasTexture *ct = m_CanvasTextureOwner.GetOrNull(canvasTexture);
    RUNIC_ERR_FAIL_NULL(ct);

    ct->textureRepeat = repeat;
}

// Godot's canvas_texture_get_info picks the sampler from the material storage: it comes with it (part 5).

void TextureStorage::CanvasTextureSetInvalidationCallback(Core::Rid canvasTexture, InvalidationCallback callback,
                                                          void *userdata) {
    CanvasTexture *ct = m_CanvasTextureOwner.GetOrNull(canvasTexture);
    if (!ct) {
        return;
    }

    ct->invalidatedCallback = callback;
    ct->invalidatedCallbackUserdata = userdata;
}

/* Texture API */

Core::Rid TextureStorage::TextureAllocate() { return m_TextureOwner.AllocateRid(); }

void TextureStorage::TextureFree(Core::Rid texture) {
    Texture *t = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(t);
    RUNIC_ERR_FAIL_COND(t->isRenderTarget);

    t->Cleanup(m_Device);

    if (t->isProxy && t->proxyTo.IsValid()) {
        Texture *proxyTo = m_TextureOwner.GetOrNull(t->proxyTo);
        if (proxyTo) {
            VectorErase(proxyTo->proxies, texture);
        }
    }

    DecalAtlasRemoveTexture(texture);
    AreaLightAtlasRemoveTexture(texture);

    for (std::size_t i = 0; i < t->proxies.size(); i++) {
        Texture *p = m_TextureOwner.GetOrNull(t->proxies[i]);
        RUNIC_ERR_CONTINUE(!p);
        p->proxyTo = Core::Rid();
        p->rdTexture = TextureId();
        p->rdTextureSrgb = TextureId();
    }

    m_TextureOwner.Free(texture);
}

void TextureStorage::Texture2dInitialize(Core::Rid textureRid, const Core::Image &image) {
    RUNIC_ERR_FAIL_COND(image.IsEmpty()); // Godot's null Ref<Image> (D96)

    TextureToRDFormat retFormat;
    Core::Image converted;
    const Core::Image &validated = ValidateTextureFormat(image, retFormat, converted);

    Texture texture;

    texture.type = TextureStorage::TYPE_2D;

    texture.width = int(image.Width());
    texture.height = int(image.Height());
    texture.layers = kOneLayer;
    texture.mipmaps = int(image.MipmapCount()) + 1;
    texture.depth = kFlatDepth;
    texture.format = image.Format();
    texture.validatedFormat = validated.Format();

    texture.rdType = Renderer::TextureType::Texture2D;
    texture.rdFormat = retFormat.format;
    texture.rdFormatSrgb = retFormat.formatSrgb;

    TextureFormat rdFormat;
    TextureView rdView;
    { // attempt register
        rdFormat.format = texture.rdFormat;
        rdFormat.width = std::uint32_t(texture.width);
        rdFormat.height = std::uint32_t(texture.height);
        rdFormat.depth = kFlatDepth;
        rdFormat.arrayLayers = kOneLayer;
        rdFormat.mipmaps = std::uint32_t(texture.mipmaps);
        rdFormat.textureType = texture.rdType;
        rdFormat.samples = TextureSamples::Samples1;
        rdFormat.usageBits =
            TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate | TextureUsage::CanCopyFrom);
        if (texture.rdFormatSrgb != DataFormat::Undefined) {
            rdFormat.shareableFormats.push_back(texture.rdFormat);
            rdFormat.shareableFormats.push_back(texture.rdFormatSrgb);
        }
    }
    {
        rdView.swizzleR = retFormat.swizzleR;
        rdView.swizzleG = retFormat.swizzleG;
        rdView.swizzleB = retFormat.swizzleB;
        rdView.swizzleA = retFormat.swizzleA;
    }
    std::vector<std::uint8_t> data = GetData(validated); // use image data
    std::vector<std::vector<std::uint8_t>> dataSlices;
    dataSlices.push_back(std::move(data));
    texture.rdTexture = m_Device.TextureCreate(rdFormat, rdView, dataSlices);
    RUNIC_ERR_FAIL_COND(texture.rdTexture.IsNull());
    if (texture.rdFormatSrgb != DataFormat::Undefined) {
        rdView.format = texture.rdFormatSrgb;
        texture.rdTextureSrgb = m_Device.TextureCreateShared(rdView, texture.rdTexture);
        if (texture.rdTextureSrgb.IsNull()) {
            m_Device.FreeRid(texture.rdTexture);
            RUNIC_ERR_FAIL_COND(texture.rdTextureSrgb.IsNull());
        }
    }

    // used for 2D, overridable
    texture.width2d = texture.width;
    texture.height2d = texture.height;
    texture.isRenderTarget = false;
    texture.rdView = rdView;
    texture.isProxy = false;

    m_TextureOwner.InitializeRid(textureRid, texture);
}

void TextureStorage::Texture2dLayeredInitialize(Core::Rid textureRid, std::span<const Core::Image> layers,
                                                RSE::TextureLayeredType layeredType) {
    RUNIC_ERR_FAIL_COND(layers.empty());

    RUNIC_ERR_FAIL_COND(layeredType == RSE::TEXTURE_LAYERED_CUBEMAP && layers.size() != std::size_t(kCubemapLayers));
    RUNIC_ERR_FAIL_COND(layeredType == RSE::TEXTURE_LAYERED_CUBEMAP_ARRAY &&
                        (layers.size() < std::size_t(kCubemapLayers) || (layers.size() % kCubemapLayers) != 0));

    TextureToRDFormat retFormat;
    // Godot's Vector<Ref<Image>> images: each layer, or the converted copy ValidateTextureFormat made of it (D96).
    std::vector<Core::Image> converted(layers.size());
    std::vector<const Core::Image *> images;
    {
        int validWidth = 0;
        int validHeight = 0;
        bool validMipmaps = false;
        Core::ImageFormat validFormat = kImageFormatMax;

        for (std::size_t i = 0; i < layers.size(); i++) {
            RUNIC_ERR_FAIL_COND(layers[i].IsEmpty());

            if (i == 0) {
                validWidth = int(layers[i].Width());
                validHeight = int(layers[i].Height());
                validFormat = layers[i].Format();
                validMipmaps = layers[i].HasMipmaps();
            } else {
                RUNIC_ERR_FAIL_COND(int(layers[i].Width()) != validWidth);
                RUNIC_ERR_FAIL_COND(int(layers[i].Height()) != validHeight);
                RUNIC_ERR_FAIL_COND(layers[i].Format() != validFormat);
                RUNIC_ERR_FAIL_COND(layers[i].HasMipmaps() != validMipmaps);
            }

            images.push_back(&ValidateTextureFormat(layers[i], retFormat, converted[i]));
        }
    }

    Texture texture;

    texture.type = TextureStorage::TYPE_LAYERED;
    texture.layeredType = layeredType;

    texture.width = int(layers[0].Width());
    texture.height = int(layers[0].Height());
    texture.layers = int(layers.size());
    texture.mipmaps = int(layers[0].MipmapCount()) + 1;
    texture.depth = kFlatDepth;
    texture.format = layers[0].Format();
    texture.validatedFormat = images[0]->Format();

    switch (layeredType) {
    case RSE::TEXTURE_LAYERED_2D_ARRAY: {
        texture.rdType = Renderer::TextureType::Texture2DArray;
    } break;
    case RSE::TEXTURE_LAYERED_CUBEMAP: {
        texture.rdType = Renderer::TextureType::TextureCube;
    } break;
    case RSE::TEXTURE_LAYERED_CUBEMAP_ARRAY: {
        texture.rdType = Renderer::TextureType::TextureCubeArray;
    } break;
    default:
        RUNIC_ERR_FAIL(); // Shouldn't happen, silence warnings.
    }

    texture.rdFormat = retFormat.format;
    texture.rdFormatSrgb = retFormat.formatSrgb;

    TextureFormat rdFormat;
    TextureView rdView;
    { // attempt register
        rdFormat.format = texture.rdFormat;
        rdFormat.width = std::uint32_t(texture.width);
        rdFormat.height = std::uint32_t(texture.height);
        rdFormat.depth = kFlatDepth;
        rdFormat.arrayLayers = std::uint32_t(texture.layers);
        rdFormat.mipmaps = std::uint32_t(texture.mipmaps);
        rdFormat.textureType = texture.rdType;
        rdFormat.samples = TextureSamples::Samples1;
        rdFormat.usageBits =
            TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate | TextureUsage::CanCopyFrom);
        if (texture.rdFormatSrgb != DataFormat::Undefined) {
            rdFormat.shareableFormats.push_back(texture.rdFormat);
            rdFormat.shareableFormats.push_back(texture.rdFormatSrgb);
        }
    }
    {
        rdView.swizzleR = retFormat.swizzleR;
        rdView.swizzleG = retFormat.swizzleG;
        rdView.swizzleB = retFormat.swizzleB;
        rdView.swizzleA = retFormat.swizzleA;
    }
    std::vector<std::vector<std::uint8_t>> dataSlices;
    for (std::size_t i = 0; i < images.size(); i++) {
        std::vector<std::uint8_t> data = GetData(*images[i]); // use image data
        dataSlices.push_back(std::move(data));
    }
    texture.rdTexture = m_Device.TextureCreate(rdFormat, rdView, dataSlices);
    RUNIC_ERR_FAIL_COND(texture.rdTexture.IsNull());
    if (texture.rdFormatSrgb != DataFormat::Undefined) {
        rdView.format = texture.rdFormatSrgb;
        texture.rdTextureSrgb = m_Device.TextureCreateShared(rdView, texture.rdTexture);
        if (texture.rdTextureSrgb.IsNull()) {
            m_Device.FreeRid(texture.rdTexture);
            RUNIC_ERR_FAIL_COND(texture.rdTextureSrgb.IsNull());
        }
    }

    // used for 2D, overridable
    texture.width2d = texture.width;
    texture.height2d = texture.height;
    texture.isRenderTarget = false;
    texture.rdView = rdView;
    texture.isProxy = false;

    m_TextureOwner.InitializeRid(textureRid, texture);
}

void TextureStorage::Texture3dInitialize(Core::Rid textureRid, Core::ImageFormat format, int width, int height,
                                         int depth, bool mipmaps, std::span<const Core::Image> data) {
    RUNIC_ERR_FAIL_COND(data.empty());

    Core::Image3DValidateError verr = Core::Image::Validate3dImage(format, std::uint32_t(width), std::uint32_t(height),
                                                                   std::uint32_t(depth), mipmaps, data);
    if (verr != Core::Image3DValidateError::Ok) {
        RUNIC_ERR_FAIL_MSG(Core::Image::Get3dImageValidationErrorText(verr));
    }

    TextureToRDFormat retFormat;
    Core::ImageFormat validatedFormat = kImageFormatMax;
    std::vector<std::uint8_t> allData;
    std::uint32_t mipmapCount = kOneMipmap;
    std::vector<Texture::BufferSlice3D> slices;
    {
        // Godot's Vector<Ref<Image>> images: each image, or the converted copy ValidateTextureFormat made (D96).
        std::vector<Core::Image> converted(data.size());
        std::vector<const Core::Image *> images;
        std::uint32_t allDataSize = 0;
        images.resize(data.size());
        for (std::size_t i = 0; i < data.size(); i++) {
            TextureToRDFormat f;
            images[i] = &ValidateTextureFormat(data[i], f, converted[i]);
            if (i == 0) {
                retFormat = f;
                validatedFormat = images[0]->Format();
            }

            allDataSize += std::uint32_t(images[i]->Pixels().size());
        }

        allData.resize(allDataSize); // consolidate all data here
        std::uint32_t offset = 0;
        for (std::size_t i = 0; i < data.size(); i++) {
            std::uint32_t s = std::uint32_t(images[i]->Pixels().size());

            std::memcpy(allData.data() + offset, images[i]->Pixels().data(), s);
            {
                Texture::BufferSlice3D slice;
                slice.size.x = int(images[i]->Width());
                slice.size.y = int(images[i]->Height());
                slice.offset = offset;
                slice.bufferSize = s;
                slices.push_back(slice);
            }
            offset += s;
            // (Godot also makes an unused Size2i of the image's size here.)
        }

        // Calculate the mipmap count again.
        if (mipmaps) {
            int mmw = width;
            int mmh = height;
            int mmd = depth;

            while (mmw > 1 || mmh > 1 || mmd > 1) {
                mipmapCount++;

                mmw = std::max(1, mmw >> 1);
                mmh = std::max(1, mmh >> 1);
                mmd = std::max(1, mmd >> 1);
            }
        }
    }

    Texture texture;

    texture.type = TextureStorage::TYPE_3D;
    texture.width = width;
    texture.height = height;
    texture.depth = depth;
    texture.mipmaps = int(mipmapCount);
    texture.format = data[0].Format();
    texture.validatedFormat = validatedFormat;

    texture.bufferSize3d = std::uint32_t(allData.size());
    texture.bufferSlices3d = slices;

    texture.rdType = Renderer::TextureType::Texture3D;
    texture.rdFormat = retFormat.format;
    texture.rdFormatSrgb = retFormat.formatSrgb;

    TextureFormat rdFormat;
    TextureView rdView;
    { // attempt register
        rdFormat.format = texture.rdFormat;
        rdFormat.width = std::uint32_t(texture.width);
        rdFormat.height = std::uint32_t(texture.height);
        rdFormat.depth = std::uint32_t(texture.depth);
        rdFormat.arrayLayers = kOneLayer;
        rdFormat.mipmaps = std::uint32_t(texture.mipmaps);
        rdFormat.textureType = texture.rdType;
        rdFormat.samples = TextureSamples::Samples1;
        rdFormat.usageBits =
            TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate | TextureUsage::CanCopyFrom);
        if (texture.rdFormatSrgb != DataFormat::Undefined) {
            rdFormat.shareableFormats.push_back(texture.rdFormat);
            rdFormat.shareableFormats.push_back(texture.rdFormatSrgb);
        }
    }
    {
        rdView.swizzleR = retFormat.swizzleR;
        rdView.swizzleG = retFormat.swizzleG;
        rdView.swizzleB = retFormat.swizzleB;
        rdView.swizzleA = retFormat.swizzleA;
    }
    std::vector<std::vector<std::uint8_t>> dataSlices;
    dataSlices.push_back(allData); // one slice

    texture.rdTexture = m_Device.TextureCreate(rdFormat, rdView, dataSlices);
    RUNIC_ERR_FAIL_COND(texture.rdTexture.IsNull());
    if (texture.rdFormatSrgb != DataFormat::Undefined) {
        rdView.format = texture.rdFormatSrgb;
        texture.rdTextureSrgb = m_Device.TextureCreateShared(rdView, texture.rdTexture);
        if (texture.rdTextureSrgb.IsNull()) {
            m_Device.FreeRid(texture.rdTexture);
            RUNIC_ERR_FAIL_COND(texture.rdTextureSrgb.IsNull());
        }
    }

    // used for 2D, overridable
    texture.width2d = texture.width;
    texture.height2d = texture.height;
    texture.isRenderTarget = false;
    texture.rdView = rdView;
    texture.isProxy = false;

    m_TextureOwner.InitializeRid(textureRid, texture);
}

void TextureStorage::TextureExternalInitialize(Core::Rid, int, int, std::uint64_t) {}

void TextureStorage::TextureProxyInitialize(Core::Rid texture, Core::Rid base) {
    Texture *tex = m_TextureOwner.GetOrNull(base);
    RUNIC_ERR_FAIL_NULL(tex);
    Texture proxyTex = *tex;

    proxyTex.rdView.format = tex->rdFormat;
    proxyTex.rdTexture = m_Device.TextureCreateShared(proxyTex.rdView, tex->rdTexture);
    if (proxyTex.rdTextureSrgb.IsValid()) {
        proxyTex.rdView.format = tex->rdFormatSrgb;
        proxyTex.rdTextureSrgb = m_Device.TextureCreateShared(proxyTex.rdView, tex->rdTexture);
    }
    proxyTex.proxyTo = base;
    proxyTex.isRenderTarget = false;
    proxyTex.isProxy = true;
    proxyTex.proxies.clear();

    m_TextureOwner.InitializeRid(texture, proxyTex);

    tex->proxies.push_back(texture);
}

void TextureStorage::TextureDrawableInitialize(Core::Rid textureRid, int width, int height,
                                               RSE::TextureDrawableFormat format, const Math::Vec4 &color,
                                               bool withMipmaps) {
    // Near identical to  Texture_2D_initialize, Generates an empty white image based on parameters

    // GUARDRAIL: Bad Widths/Heights
    RUNIC_ERR_FAIL_COND_MSG(width < kDrawableMinSide || height < kDrawableMinSide,
                            "Drawable Texture Width or Height cannot be less than 1.");
    RUNIC_ERR_FAIL_COND_MSG(width >= kDrawableMaxSide || height >= kDrawableMaxSide,
                            "Drawable Texture Width or Height cannot be greater than 16383.");

    Core::ImageFormat imageFormat;
    switch (format) {
    case RSE::TEXTURE_DRAWABLE_FORMAT_RGBA8:
        imageFormat = Core::ImageFormat::Rgba8;
        break;
    case RSE::TEXTURE_DRAWABLE_FORMAT_RGBA8_SRGB:
        imageFormat = Core::ImageFormat::Rgba8;
        break;
    case RSE::TEXTURE_DRAWABLE_FORMAT_RGBAH:
        imageFormat = Core::ImageFormat::Rgbah;
        break;
    case RSE::TEXTURE_DRAWABLE_FORMAT_RGBAF:
        imageFormat = Core::ImageFormat::Rgbaf;
        break;
    default:
        imageFormat = Core::ImageFormat::Rgba8;
    }

    Core::Image image =
        Core::Image::Create(std::uint32_t(width), std::uint32_t(height), withMipmaps, imageFormat).Value();
    image.Fill(color);
    TextureToRDFormat retFormat;

    Core::Image converted;
    // Godot reads only the format from the validated image: it uploads the image itself and keeps its format as the
    // validated one, which every drawable format is (each is sampled as is).
    [[maybe_unused]] const Core::Image &validImage = ValidateTextureFormat(image, retFormat, converted);
    Texture texture;

    texture.type = TextureStorage::TYPE_2D;

    texture.width = width;
    texture.height = height;
    texture.layers = kOneLayer;
    texture.mipmaps = int(image.MipmapCount()) + 1;
    texture.depth = kFlatDepth;
    texture.format = image.Format();
    texture.validatedFormat = image.Format();
    texture.drawableType = format;

    texture.rdType = Renderer::TextureType::Texture2D;
    texture.rdFormat = retFormat.format;
    texture.rdFormatSrgb = retFormat.formatSrgb;

    TextureFormat rdFormat;
    TextureView rdView;
    { // attempt register
        rdFormat.format = texture.rdFormat;
        rdFormat.width = std::uint32_t(texture.width);
        rdFormat.height = std::uint32_t(texture.height);
        rdFormat.depth = kFlatDepth;
        rdFormat.arrayLayers = kOneLayer;
        rdFormat.mipmaps = std::uint32_t(texture.mipmaps);
        rdFormat.textureType = texture.rdType;
        rdFormat.samples = TextureSamples::Samples1;
        // The Color Attachment Usage bit here is what differentiates a DrawableTexture from a regular Texture2D
        rdFormat.usageBits =
            TextureUsageBits(TextureUsage::Sampling | TextureUsage::ColorAttachment | TextureUsage::CanUpdate |
                             TextureUsage::CanCopyFrom | TextureUsage::Storage);
        if (texture.rdFormatSrgb != DataFormat::Undefined) {
            rdFormat.shareableFormats.push_back(texture.rdFormat);
            rdFormat.shareableFormats.push_back(texture.rdFormatSrgb);
        }
    }
    {
        rdView.swizzleR = retFormat.swizzleR;
        rdView.swizzleG = retFormat.swizzleG;
        rdView.swizzleB = retFormat.swizzleB;
        rdView.swizzleA = retFormat.swizzleA;
    }

    std::vector<std::uint8_t> data = GetData(image); // use image data
    std::vector<std::vector<std::uint8_t>> dataSlices;
    dataSlices.push_back(std::move(data));
    texture.rdTexture = m_Device.TextureCreate(rdFormat, rdView, dataSlices);
    RUNIC_ERR_FAIL_COND(texture.rdTexture.IsNull());
    if (texture.rdFormatSrgb != DataFormat::Undefined) {
        rdView.format = texture.rdFormatSrgb;
        texture.rdTextureSrgb = m_Device.TextureCreateShared(rdView, texture.rdTexture);
        if (texture.rdTextureSrgb.IsNull()) {
            m_Device.FreeRid(texture.rdTexture);
            RUNIC_ERR_FAIL_COND(texture.rdTextureSrgb.IsNull());
        }
    }

    // Used for Drawable Textures.
    for (int i = 0; i < texture.mipmaps; i++) {
        texture.cachedRdSlices.push_back(
            m_Device.TextureCreateSharedFromSlice(TextureView(), texture.rdTexture, kFirstLayer, std::uint32_t(i)));
    }

    // used for 2D, overridable
    texture.width2d = texture.width;
    texture.height2d = texture.height;
    texture.isRenderTarget = false;
    texture.rdView = rdView;
    texture.isProxy = false;

    m_TextureOwner.InitializeRid(textureRid, texture);
}

// Note: We make some big assumptions about format and usage. If developers need more control,
// they should use RD::texture_create_from_extension() instead.
Core::Rid TextureStorage::TextureCreateFromNativeHandle(RSE::TextureType type, Core::ImageFormat format,
                                                        std::uint64_t nativeHandle, int width, int height, int depth,
                                                        int layers, RSE::TextureLayeredType layeredType) {
    Renderer::TextureType rdType;
    switch (type) {
    case RSE::TEXTURE_TYPE_2D:
        rdType = Renderer::TextureType::Texture2D;
        break;

    case RSE::TEXTURE_TYPE_3D:
        rdType = Renderer::TextureType::Texture3D;
        break;

    case RSE::TEXTURE_TYPE_LAYERED:
        if (layeredType == RSE::TEXTURE_LAYERED_2D_ARRAY) {
            rdType = Renderer::TextureType::Texture2DArray;
        } else if (layeredType == RSE::TEXTURE_LAYERED_CUBEMAP) {
            rdType = Renderer::TextureType::TextureCube;
        } else if (layeredType == RSE::TEXTURE_LAYERED_CUBEMAP_ARRAY) {
            rdType = Renderer::TextureType::TextureCubeArray;
        } else {
            // Arbitrary fallback.
            rdType = Renderer::TextureType::Texture2DArray;
        }
        break;

    default:
        // Arbitrary fallback.
        rdType = Renderer::TextureType::Texture2D;
    }

    // Only a rough conversion - see note above.
    // (Godot maps RGBAF to the three-channel R32G32B32_SFLOAT, kept as Godot has it: a Godot bug, recorded.)
    DataFormat rdFormat;
    switch (format) {
    case Core::ImageFormat::L8:
    case Core::ImageFormat::R8:
        rdFormat = DataFormat::R8Unorm;
        break;

    case Core::ImageFormat::La8:
    case Core::ImageFormat::Rg8:
        rdFormat = DataFormat::R8G8Unorm;
        break;

    case Core::ImageFormat::Rgb8:
        rdFormat = DataFormat::R8G8B8Unorm;
        break;

    case Core::ImageFormat::Rgba8:
        rdFormat = DataFormat::R8G8B8A8Unorm;
        break;

    case Core::ImageFormat::Rgba4444:
        rdFormat = DataFormat::B4G4R4A4UnormPack16;
        break;

    case Core::ImageFormat::Rgb565:
        rdFormat = DataFormat::B5G6R5UnormPack16;
        break;

    case Core::ImageFormat::Rf:
        rdFormat = DataFormat::R32Sfloat;
        break;

    case Core::ImageFormat::Rgf:
        rdFormat = DataFormat::R32G32Sfloat;
        break;

    case Core::ImageFormat::Rgbf:
        rdFormat = DataFormat::R32G32B32Sfloat;
        break;

    case Core::ImageFormat::Rgbaf:
        rdFormat = DataFormat::R32G32B32Sfloat;
        break;

    case Core::ImageFormat::Rh:
        rdFormat = DataFormat::R16Sfloat;
        break;

    case Core::ImageFormat::Rgh:
        rdFormat = DataFormat::R16G16Sfloat;
        break;

    case Core::ImageFormat::Rgbh:
        rdFormat = DataFormat::R16G16B16Sfloat;
        break;

    case Core::ImageFormat::Rgbah:
        rdFormat = DataFormat::R16G16B16A16Sfloat;
        break;

    case Core::ImageFormat::Rgbe9995:
        rdFormat = DataFormat::E5B9G9R9UfloatPack32;
        break;

    case Core::ImageFormat::Dxt1:
        rdFormat = DataFormat::Bc1RgbUnormBlock;
        break;

    case Core::ImageFormat::Dxt3:
        rdFormat = DataFormat::Bc2UnormBlock;
        break;

    case Core::ImageFormat::Dxt5:
        rdFormat = DataFormat::Bc3UnormBlock;
        break;

    case Core::ImageFormat::RgtcR:
        rdFormat = DataFormat::Bc4UnormBlock;
        break;

    case Core::ImageFormat::RgtcRg:
        rdFormat = DataFormat::Bc5UnormBlock;
        break;

    case Core::ImageFormat::BptcRgba:
        rdFormat = DataFormat::Bc7UnormBlock;
        break;

    case Core::ImageFormat::BptcRgbf:
        rdFormat = DataFormat::Bc6hSfloatBlock;
        break;

    case Core::ImageFormat::BptcRgbfu:
        rdFormat = DataFormat::Bc6hUfloatBlock;
        break;

    case Core::ImageFormat::Etc:
        rdFormat = DataFormat::Etc2R8G8B8UnormBlock;
        break;

    case Core::ImageFormat::Etc2R11:
        rdFormat = DataFormat::EacR11UnormBlock;
        break;

    case Core::ImageFormat::Etc2R11s:
        rdFormat = DataFormat::EacR11SnormBlock;
        break;

    case Core::ImageFormat::Etc2Rg11:
        rdFormat = DataFormat::EacR11G11UnormBlock;
        break;

    case Core::ImageFormat::Etc2Rg11s:
        rdFormat = DataFormat::EacR11G11SnormBlock;
        break;

    case Core::ImageFormat::Etc2Rgb8:
        rdFormat = DataFormat::Etc2R8G8B8UnormBlock;
        break;

    case Core::ImageFormat::Etc2Rgba8:
        rdFormat = DataFormat::Etc2R8G8B8A8UnormBlock;
        break;

    case Core::ImageFormat::Etc2Rgb8a1:
        rdFormat = DataFormat::Etc2R8G8B8A1UnormBlock;
        break;

    case Core::ImageFormat::Etc2RaAsRg:
        rdFormat = DataFormat::Etc2R8G8B8A8UnormBlock;
        break;

    case Core::ImageFormat::Dxt5RaAsRg:
        rdFormat = DataFormat::Bc3UnormBlock;
        break;

    case Core::ImageFormat::Astc4x4:
        rdFormat = DataFormat::Astc4x4UnormBlock;
        break;

    case Core::ImageFormat::Astc4x4Hdr:
        rdFormat = DataFormat::Astc4x4SfloatBlock;
        break;

    case Core::ImageFormat::Astc6x6:
        rdFormat = DataFormat::Astc6x6UnormBlock;
        break;

    case Core::ImageFormat::Astc6x6Hdr:
        rdFormat = DataFormat::Astc6x6SfloatBlock;
        break;

    case Core::ImageFormat::Astc8x8:
        rdFormat = DataFormat::Astc8x8UnormBlock;
        break;

    case Core::ImageFormat::Astc8x8Hdr:
        rdFormat = DataFormat::Astc8x8SfloatBlock;
        break;

    default:
        // Arbitrary fallback.
        rdFormat = DataFormat::R8G8B8A8Unorm;
    }

    // Assumed to be a color attachment - see note above.
    TextureUsage usageFlags = TextureUsage::Sampling | TextureUsage::ColorAttachment;

    TextureId rdTexture = m_Device.TextureCreateFromExtension(rdType, rdFormat, TextureSamples::Samples1, usageFlags,
                                                              nativeHandle, std::uint64_t(width), std::uint64_t(height),
                                                              std::uint64_t(depth), std::uint64_t(layers), kOneMipmap);

    Core::Rid texture = TextureAllocate();
    TextureRdInitialize(texture, rdTexture, layeredType);

    return texture;
}

void TextureStorage::Texture2dUpdateInternal(Core::Rid texture, const Core::Image &image, int layer,
                                             [[maybe_unused]] bool immediate) {
    RUNIC_ERR_FAIL_COND(image.IsEmpty()); // Godot's p_image.is_null() || p_image->is_empty() (D96)

    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);
    RUNIC_ERR_FAIL_COND(tex->isRenderTarget);
    RUNIC_ERR_FAIL_COND(int(image.Width()) != tex->width || int(image.Height()) != tex->height);
    RUNIC_ERR_FAIL_COND(image.Format() != tex->format);

    if (tex->type == TextureStorage::TYPE_LAYERED) {
        RUNIC_ERR_FAIL_INDEX(layer, tex->layers);
    }

#if RUNIC_DEVELOPMENT_BUILD
    tex->imageCache2d.reset();
#endif
    TextureToRDFormat f;
    Core::Image converted;
    const Core::Image &validated = ValidateTextureFormat(image, f, converted);

    (void)m_Device.TextureUpdate(tex->rdTexture, std::uint32_t(layer), GetData(validated));
}

void TextureStorage::Texture2dUpdate(Core::Rid texture, const Core::Image &image, int layer) {
    Texture2dUpdateInternal(texture, image, layer, false);
}

void TextureStorage::Texture3dUpdate(Core::Rid texture, std::span<const Core::Image> data) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);
    RUNIC_ERR_FAIL_COND(tex->type != TextureStorage::TYPE_3D);

    Core::Image3DValidateError verr =
        Core::Image::Validate3dImage(tex->format, std::uint32_t(tex->width), std::uint32_t(tex->height),
                                     std::uint32_t(tex->depth), tex->mipmaps > kOneMipmap, data);
    if (verr != Core::Image3DValidateError::Ok) {
        RUNIC_ERR_FAIL_MSG(Core::Image::Get3dImageValidationErrorText(verr));
    }

    std::vector<std::uint8_t> allData;
    {
        // Godot's Vector<Ref<Image>> images: each image, or a converted duplicate.
        std::vector<Core::Image> converted(data.size());
        std::vector<const Core::Image *> images;
        std::uint32_t allDataSize = 0;
        images.resize(data.size());
        for (std::size_t i = 0; i < data.size(); i++) {
            const Core::Image *image = &data[i];
            if (image->Format() != tex->validatedFormat) {
                converted[i] = *image;
                ConvertImage(converted[i], tex->validatedFormat);
                image = &converted[i];
            }
            allDataSize += std::uint32_t(image->Pixels().size());
            images[i] = image;
        }

        allData.resize(allDataSize); // consolidate all data here
        std::uint32_t offset = 0;

        for (std::size_t i = 0; i < data.size(); i++) {
            std::uint32_t s = std::uint32_t(images[i]->Pixels().size());
            std::memcpy(allData.data() + offset, images[i]->Pixels().data(), s);
            offset += s;
        }
    }

    (void)m_Device.TextureUpdate(tex->rdTexture, kFirstLayer, allData);
}

void TextureStorage::TextureExternalUpdate(Core::Rid, int, int, std::uint64_t) {}

void TextureStorage::TextureProxyUpdate(Core::Rid texture, Core::Rid proxyTo) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);
    RUNIC_ERR_FAIL_COND(!tex->isProxy);
    Texture *proxyToTex = m_TextureOwner.GetOrNull(proxyTo);
    RUNIC_ERR_FAIL_NULL(proxyToTex);
    RUNIC_ERR_FAIL_COND(proxyToTex->isProxy);

    if (tex->proxyTo.IsValid()) {
        // unlink proxy
        if (m_Device.TextureIsValid(tex->rdTexture)) {
            m_Device.FreeRid(tex->rdTexture);
            tex->rdTexture = TextureId();
        }
        if (m_Device.TextureIsValid(tex->rdTextureSrgb)) {
            m_Device.FreeRid(tex->rdTextureSrgb);
            tex->rdTextureSrgb = TextureId();
        }
        Texture *prevTex = m_TextureOwner.GetOrNull(tex->proxyTo);
        RUNIC_ERR_FAIL_NULL(prevTex);
        VectorErase(prevTex->proxies, texture);
    }

    // Copy canvas_texture so it doesn't leak.
    CanvasTexture *canvasTexture = tex->canvasTexture;

    *tex = *proxyToTex;

    tex->proxyTo = proxyTo;
    tex->isRenderTarget = false;
    tex->isProxy = true;
    tex->proxies.clear();
    proxyToTex->proxies.push_back(texture);
    tex->canvasTexture = canvasTexture;

    tex->rdView.format = tex->rdFormat;
    tex->rdTexture = m_Device.TextureCreateShared(tex->rdView, proxyToTex->rdTexture);
    if (tex->rdTextureSrgb.IsValid()) {
        tex->rdView.format = tex->rdFormatSrgb;
        tex->rdTextureSrgb = m_Device.TextureCreateShared(tex->rdView, proxyToTex->rdTexture);
    }
}

// Godot's texture_drawable_blit_rect needs the texture blit shader and material, which come with the material storage
// (part 5).

// these two APIs can be used together or in combination with the others.
void TextureStorage::Texture2dPlaceholderInitialize(Core::Rid texture) {
    Texture2dInitialize(texture, texture2dPlaceholder);
}

void TextureStorage::Texture2dLayeredPlaceholderInitialize(Core::Rid texture, RSE::TextureLayeredType layeredType) {
    if (layeredType == RSE::TEXTURE_LAYERED_2D_ARRAY) {
        Texture2dLayeredInitialize(texture, texture2dArrayPlaceholder, layeredType);
    } else {
        Texture2dLayeredInitialize(texture, cubemapPlaceholder, layeredType);
    }
}

void TextureStorage::Texture3dPlaceholderInitialize(Core::Rid texture) {
    Texture3dInitialize(texture, Core::ImageFormat::Rgba8, kPlaceholderSize, kPlaceholderSize, kPlaceholder3dDepth,
                        kNoMipmaps, texture3dPlaceholder);
}

Core::Image TextureStorage::Texture2dGet(Core::Rid texture) const {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL_V(tex, Core::Image());

#if RUNIC_DEVELOPMENT_BUILD
    if (tex->imageCache2d.has_value() && !tex->isRenderTarget) {
        return *tex->imageCache2d;
    }
#endif
    std::vector<std::uint8_t> data = m_Device.TextureGetData(tex->rdTexture, kFirstLayer);
    RUNIC_ERR_FAIL_COND_V(data.empty(), Core::Image());
    Core::Image image;

    // Expand RGB10_A2 into RGBAH.
    if (tex->rdFormat == DataFormat::A2B10G10R10UnormPack32) {
        std::vector<std::uint8_t> newData;
        newData.resize(data.size() * kHalfExpansion);

        std::uint32_t numPixels = std::uint32_t(data.size() / kRgb10A2PixelSize);

        for (std::uint32_t ofs = 0; ofs < numPixels; ofs++) {
            std::uint32_t px;
            std::memcpy(&px, data.data() + ofs * kRgb10A2PixelSize, sizeof(px));
            std::uint32_t r = (px & kTenBitMask);
            std::uint32_t g = ((px >> kGreenShift) & kTenBitMask);
            std::uint32_t b = ((px >> kBlueShift) & kTenBitMask);
            std::uint32_t a = ((px >> kAlphaShift) & kTwoBitMask);

            const std::uint16_t halves[kHalfChannels] = {
                Core::MakeHalfFloat(float(r) / kTenBitMax), Core::MakeHalfFloat(float(g) / kTenBitMax),
                Core::MakeHalfFloat(float(b) / kTenBitMax), Core::MakeHalfFloat(float(a) / kTwoBitMax)};
            std::memcpy(newData.data() + ofs * sizeof(halves), halves, sizeof(halves));
        }
        image = CreateFromData(tex->width, tex->height, tex->mipmaps > kOneMipmap, tex->validatedFormat,
                               std::move(newData));
    } else {
        image =
            CreateFromData(tex->width, tex->height, tex->mipmaps > kOneMipmap, tex->validatedFormat, std::move(data));
    }

    if (image.IsEmpty()) {
        RUNIC_ERR_FAIL_V_MSG(Core::Image(), NoDataMessage(tex->path));
    }

    if (tex->format != tex->validatedFormat) {
        ConvertImage(image, tex->format);
    }

#if RUNIC_DEVELOPMENT_BUILD
    if (m_EditorHint && !tex->isRenderTarget) {
        tex->imageCache2d = image;
    }
#endif

    return image;
}

Core::Image TextureStorage::Texture2dLayerGet(Core::Rid texture, int layer) const {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL_V(tex, Core::Image());

    std::vector<std::uint8_t> data = m_Device.TextureGetData(tex->rdTexture, std::uint32_t(layer));
    RUNIC_ERR_FAIL_COND_V(data.empty(), Core::Image());
    Core::Image image =
        CreateFromData(tex->width, tex->height, tex->mipmaps > kOneMipmap, tex->validatedFormat, std::move(data));
    if (image.IsEmpty()) {
        RUNIC_ERR_FAIL_V_MSG(Core::Image(), NoDataMessage(tex->path));
    }
    if (tex->format != tex->validatedFormat) {
        ConvertImage(image, tex->format);
    }

    return image;
}

std::vector<Core::Image> TextureStorage::Texture3dGet(Core::Rid texture) const {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL_V(tex, std::vector<Core::Image>());
    RUNIC_ERR_FAIL_COND_V(tex->type != TextureStorage::TYPE_3D, std::vector<Core::Image>());

    std::vector<std::uint8_t> allData = m_Device.TextureGetData(tex->rdTexture, kFirstLayer);

    RUNIC_ERR_FAIL_COND_V(allData.size() != std::size_t(tex->bufferSize3d), std::vector<Core::Image>());

    std::vector<Core::Image> ret;

    for (std::size_t i = 0; i < tex->bufferSlices3d.size(); i++) {
        const Texture::BufferSlice3D &bs = tex->bufferSlices3d[i];
        RUNIC_ERR_FAIL_COND_V(bs.offset >= std::uint32_t(allData.size()), std::vector<Core::Image>());
        RUNIC_ERR_FAIL_COND_V(bs.offset + bs.bufferSize > std::uint32_t(allData.size()), std::vector<Core::Image>());
        std::vector<std::uint8_t> subRegion(allData.begin() + bs.offset, allData.begin() + bs.offset + bs.bufferSize);

        Core::Image img = CreateFromData(bs.size.x, bs.size.y, kNoMipmaps, tex->validatedFormat, std::move(subRegion));
        RUNIC_ERR_FAIL_COND_V(img.IsEmpty(), std::vector<Core::Image>());
        if (img.IsEmpty()) { // (Godot checks twice; the first check returns.)
            RUNIC_ERR_FAIL_V_MSG(std::vector<Core::Image>(), NoDataMessage(tex->path));
        }
        if (tex->format != tex->validatedFormat) {
            ConvertImage(img, tex->format);
        }

        ret.push_back(std::move(img));
    }

    return ret;
}

// Godot's texture_drawable_generate_mipmaps needs the copy effects (checkpoint 5) and
// texture_drawable_get_default_material the texture blit material (part 5): they come with them.

void TextureStorage::TextureReplace(Core::Rid texture, Core::Rid byTexture) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);
    RUNIC_ERR_FAIL_COND(tex->proxyTo.IsValid()); // can't replace proxy
    Texture *byTex = m_TextureOwner.GetOrNull(byTexture);
    RUNIC_ERR_FAIL_NULL(byTex);
    RUNIC_ERR_FAIL_COND(byTex->proxyTo.IsValid()); // can't replace proxy

    if (tex == byTex) {
        return;
    }

    if (tex->rdTextureSrgb.IsValid()) {
        m_Device.FreeRid(tex->rdTextureSrgb);
    }
    m_Device.FreeRid(tex->rdTexture);

    if (tex->canvasTexture) {
        delete tex->canvasTexture;
        tex->canvasTexture = nullptr;
    }

    std::vector<Core::Rid> proxiesToUpdate = tex->proxies;
    std::vector<Core::Rid> proxiesToRedirect = byTex->proxies;

    Core::Rid streamingState = tex->streamingState;

    *tex = *byTex;

    tex->streamingState = streamingState; // restore streaming state

    tex->proxies = proxiesToUpdate; // restore proxies, so they can be updated

    if (tex->canvasTexture) {
        tex->canvasTexture->diffuse = texture; // update
    }

    for (std::size_t i = 0; i < proxiesToUpdate.size(); i++) {
        TextureProxyUpdate(proxiesToUpdate[i], texture);
    }
    for (std::size_t i = 0; i < proxiesToRedirect.size(); i++) {
        TextureProxyUpdate(proxiesToRedirect[i], texture);
    }
    // delete last, so proxies can be updated
    m_TextureOwner.Free(byTexture);

    DecalAtlasMarkDirtyOnTexture(texture);
    AreaLightAtlasMarkDirtyOnTexture(texture);
}

void TextureStorage::TextureReplaceCompatible(Core::Rid texture, Core::Rid byTexture) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);
    RUNIC_ERR_FAIL_COND(tex->proxyTo.IsValid()); // can't replace proxy
    Texture *byTex = m_TextureOwner.GetOrNull(byTexture);
    RUNIC_ERR_FAIL_NULL(byTex);
    RUNIC_ERR_FAIL_COND(byTex->proxyTo.IsValid()); // can't replace proxy

    if (tex == byTex) {
        return;
    }

    TextureId oldRdTexture = tex->rdTexture;
    TextureId oldRdTextureSrgb = tex->rdTextureSrgb;
    TextureId newRdTexture = byTex->rdTexture;
    TextureId newRdTextureSrgb = byTex->rdTextureSrgb;

    if (tex->canvasTexture) {
        delete tex->canvasTexture;
        tex->canvasTexture = nullptr;
    }

    std::vector<Core::Rid> proxiesToUpdate = tex->proxies;
    std::vector<Core::Rid> proxiesToRedirect = byTex->proxies;

    *tex = *byTex;

    tex->proxies = proxiesToUpdate; // restore proxies, so they can be updated

    if (tex->canvasTexture) {
        tex->canvasTexture->diffuse = texture; // update
    }

    for (std::size_t i = 0; i < proxiesToUpdate.size(); i++) {
        TextureProxyUpdate(proxiesToUpdate[i], texture);
    }
    for (std::size_t i = 0; i < proxiesToRedirect.size(); i++) {
        TextureProxyUpdate(proxiesToRedirect[i], texture);
    }

    // Replace RD-level textures: patches uniform sets and defers old resources.
    if (oldRdTextureSrgb.IsValid() && oldRdTextureSrgb != newRdTextureSrgb) {
        if (newRdTextureSrgb.IsValid()) {
            m_Device.TextureReplaceRid(oldRdTextureSrgb, newRdTextureSrgb);
        } else {
            m_Device.FreeRid(oldRdTextureSrgb);
        }
    }
    if (oldRdTexture != newRdTexture) {
        m_Device.TextureReplaceRid(oldRdTexture, newRdTexture);
    }

    // delete last, so proxies can be updated
    m_TextureOwner.Free(byTexture);

    DecalAtlasMarkDirtyOnTexture(texture);
}

void TextureStorage::TextureSetSizeOverride(Core::Rid texture, int width, int height) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);
    RUNIC_ERR_FAIL_COND(tex->type != TextureStorage::TYPE_2D);

    tex->width2d = width;
    tex->height2d = height;
}

void TextureStorage::TextureSetPath(Core::Rid texture, const std::string &path) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);

    tex->path = path;
}

std::string TextureStorage::TextureGetPath(Core::Rid texture) const {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL_V(tex, std::string());

    return tex->path;
}

Core::ImageFormat TextureStorage::TextureGetFormat(Core::Rid texture) const {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL_V(tex, kImageFormatMax);

    return tex->format;
}

void TextureStorage::TextureSetDetect3dCallback(Core::Rid texture, TextureDetectCallback callback, void *userdata) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);

    tex->detect3dCallbackUd = userdata;
    tex->detect3dCallback = callback;
}

void TextureStorage::TextureSetDetectNormalCallback(Core::Rid texture, TextureDetectCallback callback, void *userdata) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);

    tex->detectNormalCallbackUd = userdata;
    tex->detectNormalCallback = callback;
}

void TextureStorage::TextureSetDetectRoughnessCallback(Core::Rid texture, TextureDetectRoughnessCallback callback,
                                                       void *userdata) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL(tex);

    tex->detectRoughnessCallbackUd = userdata;
    tex->detectRoughnessCallback = callback;
}

void TextureStorage::TextureDebugUsage(std::vector<TextureInfo> *info) {
    for (const Core::Rid &rid : m_TextureOwner.GetOwnedList()) {
        Texture *t = m_TextureOwner.GetOrNull(rid);
        if (!t) {
            continue;
        }
        TextureInfo tinfo; // Godot leaves its texture RID unset (a Godot bug, recorded)
        tinfo.path = t->path;
        tinfo.format = t->format;
        tinfo.width = std::uint32_t(t->width);
        tinfo.height = std::uint32_t(t->height);
        tinfo.bytes = std::int64_t(
            Core::ImageDataSize(std::uint32_t(t->width), std::uint32_t(t->height), t->format, t->mipmaps > kOneMipmap));
        tinfo.type = static_cast<RSE::TextureType>(t->type);

        switch (t->type) {
        case TextureType::TYPE_3D:
            tinfo.depth = std::uint32_t(t->depth);
            tinfo.bytes *= t->depth;
            break;

        case TextureType::TYPE_LAYERED:
            tinfo.depth = std::uint32_t(t->layers);
            tinfo.bytes *= t->layers;
            break;

        default:
            tinfo.depth = 0;
            break;
        }

        info->push_back(tinfo);
    }
}

void TextureStorage::TextureSetForceRedrawIfVisible(Core::Rid, bool) {}

Math::Vec2 TextureStorage::TextureSizeWithProxy(Core::Rid proxy) { return Math::Vec2(Texture2dGetSize(proxy)); }

void TextureStorage::TextureRdInitialize(Core::Rid textureRid, const TextureId &rdTexture,
                                         const RSE::TextureLayeredType layerType) {
    RUNIC_ERR_FAIL_COND(!m_Device.TextureIsValid(rdTexture));

    // TODO : investigate if we can support this, will need to be able to obtain the order and obtain the slice info
    RUNIC_ERR_FAIL_COND_MSG(m_Device.TextureIsShared(rdTexture),
                            "Please create the texture object using the original texture");

    TextureFormat tf = m_Device.TextureGetFormat(rdTexture);
    RUNIC_ERR_FAIL_COND(!(tf.usageBits & TextureUsageBits(TextureUsage::Sampling)));

    TextureFromRDFormat imfmt;
    TextureFormatFromRd(tf.format, imfmt);
    RUNIC_ERR_FAIL_COND(imfmt.imageFormat == kImageFormatMax);

    Texture texture;

    switch (tf.textureType) {
    case Renderer::TextureType::Texture2D: {
        RUNIC_ERR_FAIL_COND(tf.arrayLayers != std::uint32_t(kOneLayer));
        texture.type = TextureStorage::TYPE_2D;
    } break;
    case Renderer::TextureType::Texture2DArray:
    case Renderer::TextureType::TextureCube:
    case Renderer::TextureType::TextureCubeArray: {
        // RenderingDevice doesn't distinguish between Array textures and Cube textures
        // this condition covers TextureArrays, TextureCube, and TextureCubeArray.
        RUNIC_ERR_FAIL_COND(tf.arrayLayers == std::uint32_t(kOneLayer));
        texture.type = TextureStorage::TYPE_LAYERED;
        texture.layeredType = layerType;
    } break;
    case Renderer::TextureType::Texture3D: {
        RUNIC_ERR_FAIL_COND(tf.arrayLayers != std::uint32_t(kOneLayer));
        texture.type = TextureStorage::TYPE_3D;
    } break;
    default: {
        RUNIC_ERR_FAIL_MSG("This RD texture can't be used as a render texture");
    } break;
    }

    texture.width = int(tf.width);
    texture.height = int(tf.height);
    texture.depth = int(tf.depth);
    texture.layers = int(tf.arrayLayers);
    texture.mipmaps = int(tf.mipmaps);
    texture.format = imfmt.imageFormat;
    texture.validatedFormat = texture.format; // ??

    TextureView rdView;
    rdView.format = imfmt.rdFormat == tf.format ? DataFormat::Undefined : imfmt.rdFormat;
    rdView.swizzleR = imfmt.swizzleR;
    rdView.swizzleG = imfmt.swizzleG;
    rdView.swizzleB = imfmt.swizzleB;
    rdView.swizzleA = imfmt.swizzleA;

    texture.rdType = tf.textureType;
    texture.rdFormat = imfmt.rdFormat;
    texture.rdFormatSrgb = imfmt.rdFormatSrgb;
    texture.rdView = rdView;

    if (imfmt.rdFormatSrgb != DataFormat::Undefined) {
        // Allow creating a shared sRGB texture even if users didn't explicitly add them.
        m_Device.TextureEnsureShareableFormat(rdTexture, texture.rdFormat);
        m_Device.TextureEnsureShareableFormat(rdTexture, texture.rdFormatSrgb);
    }

    // We create a shared texture here even if our view matches, so we don't obtain ownership.
    texture.rdTexture = m_Device.TextureCreateShared(rdView, rdTexture);
    if (imfmt.rdFormatSrgb != DataFormat::Undefined) {
        // The texture supports sRGB override, create it for 3D usage.
        rdView.format = imfmt.rdFormatSrgb == tf.format ? DataFormat::Undefined : imfmt.rdFormatSrgb;
        texture.rdFormatSrgb = imfmt.rdFormatSrgb;
        texture.rdTextureSrgb = m_Device.TextureCreateShared(rdView, rdTexture);
    }

    // TODO figure out what to do with slices

    texture.width2d = texture.width;
    texture.height2d = texture.height;
    texture.isRenderTarget = false;
    texture.isProxy = false;

    m_TextureOwner.InitializeRid(textureRid, texture);
}

TextureId TextureStorage::TextureGetRdTexture(Core::Rid texture, bool srgb) const {
    if (texture.IsNull()) {
        return TextureId();
    }

    Texture *tex = m_TextureOwner.GetOrNull(texture);
    if (!tex) {
        return TextureId();
    }

    return (srgb && tex->rdTextureSrgb.IsValid()) ? tex->rdTextureSrgb : tex->rdTexture;
}

std::uint64_t TextureStorage::TextureGetNativeHandle(Core::Rid texture, bool srgb) const {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL_V(tex, 0);

    if (srgb && tex->rdTextureSrgb.IsValid()) {
        return m_Device.GetDriverResource(DriverResource::Texture, tex->rdTextureSrgb);
    } else {
        return m_Device.GetDriverResource(DriverResource::Texture, tex->rdTexture);
    }
}

const Core::Image &TextureStorage::ValidateTextureFormat(const Core::Image &image, TextureToRDFormat &rFormat,
                                                         Core::Image &converted) {
    const Core::ImageFormat originalFormat = image.Format();

    // Assume we have a supported format.  If the format is not supported it will be converted
    // to a supported format for only those cases.
    const Core::Image *validated = &image;

    switch (originalFormat) {
    case Core::ImageFormat::L8: {
        rFormat.format = DataFormat::R8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::R;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // luminance
    case Core::ImageFormat::La8: {
        rFormat.format = DataFormat::R8G8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::R;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::G;
    } break; // luminance-alpha
    case Core::ImageFormat::R8: {
        rFormat.format = DataFormat::R8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rg8: {
        rFormat.format = DataFormat::R8G8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgb8: {
        // this format is not mandatory for specification, check if supported first
        if (kUseRgb8Formats && m_Device.TextureIsFormatSupportedForUsage(DataFormat::R8G8B8Unorm, kSampledUpdatable) &&
            m_Device.TextureIsFormatSupportedForUsage(DataFormat::R8G8B8Srgb, kSampledUpdatable)) {
            rFormat.format = DataFormat::R8G8B8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8Srgb;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case Core::ImageFormat::Rgba8: {
        rFormat.format = DataFormat::R8G8B8A8Unorm;
        rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case Core::ImageFormat::Rgba4444: {
        rFormat.format = DataFormat::B4G4R4A4UnormPack16;
        rFormat.swizzleR = TextureSwizzle::B; // needs swizzle
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case Core::ImageFormat::Rgb565: {
        rFormat.format = DataFormat::B5G6R5UnormPack16;
        rFormat.swizzleR = TextureSwizzle::B;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case Core::ImageFormat::Rf: {
        rFormat.format = DataFormat::R32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // float
    case Core::ImageFormat::Rgf: {
        rFormat.format = DataFormat::R32G32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgbf: {
        // this format is not mandatory for specification, check if supported first
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R32G32B32Sfloat, kSampledUpdatable)) {
            rFormat.format = DataFormat::R32G32B32Sfloat;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R32G32B32A32Sfloat;
            converted = DuplicateAndConvert(image, Core::ImageFormat::Rgbaf);
            validated = &converted;
        }

        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgbaf: {
        rFormat.format = DataFormat::R32G32B32A32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break;
    case Core::ImageFormat::Rh: {
        rFormat.format = DataFormat::R16Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break; // half float
    case Core::ImageFormat::Rgh: {
        rFormat.format = DataFormat::R16G16Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case Core::ImageFormat::Rgbh: {
        // this format is not mandatory for specification, check if supported first
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R16G16B16Sfloat, kSampledUpdatable)) {
            rFormat.format = DataFormat::R16G16B16Sfloat;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R16G16B16A16Sfloat;
            converted = DuplicateAndConvert(image, Core::ImageFormat::Rgbah);
            validated = &converted;
        }

        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgbah: {
        rFormat.format = DataFormat::R16G16B16A16Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break;
    case Core::ImageFormat::Rgbe9995: {
        rFormat.format = DataFormat::E5B9G9R9UfloatPack32;
        // TODO: Need to make a function in Image to swap bits for this.
        rFormat.swizzleR = TextureSwizzle::Identity;
        rFormat.swizzleG = TextureSwizzle::Identity;
        rFormat.swizzleB = TextureSwizzle::Identity;
        rFormat.swizzleA = TextureSwizzle::Identity;
    } break;
    case Core::ImageFormat::Dxt1: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc1RgbUnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc1RgbUnormBlock;
            rFormat.formatSrgb = DataFormat::Bc1RgbSrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;

    } break; // s3tc bc1
    case Core::ImageFormat::Dxt3: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc2UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc2UnormBlock;
            rFormat.formatSrgb = DataFormat::Bc2SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // bc2
    case Core::ImageFormat::Dxt5: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc3UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc3UnormBlock;
            rFormat.formatSrgb = DataFormat::Bc3SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break; // bc3
    case Core::ImageFormat::RgtcR: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc4UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc4UnormBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8Unorm;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::R8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case Core::ImageFormat::RgtcRg: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc5UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc5UnormBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8Unorm;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rg8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case Core::ImageFormat::BptcRgba: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc7UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc7UnormBlock;
            rFormat.formatSrgb = DataFormat::Bc7SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // btpc bc7
    case Core::ImageFormat::BptcRgbf: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc6hSfloatBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc6hSfloatBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R16G16B16A16Sfloat;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgbah);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // float bc6h
    case Core::ImageFormat::BptcRgbfu: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc6hUfloatBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc6hUfloatBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R16G16B16A16Sfloat;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgbah);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // unsigned float bc6hu
    case Core::ImageFormat::Etc2R11: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::EacR11UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::EacR11UnormBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8Unorm;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::R8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break; // etc2
    case Core::ImageFormat::Etc2R11s: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::EacR11SnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::EacR11SnormBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8Snorm;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::R8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // signed: {} break; NOT srgb.
    case Core::ImageFormat::Etc2Rg11: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::EacR11G11UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::EacR11G11UnormBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8Unorm;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rg8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Etc2Rg11s: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::EacR11G11SnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::EacR11G11SnormBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8Snorm;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rg8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Etc:
    case Core::ImageFormat::Etc2Rgb8: {
        // ETC2 is backwards compatible with ETC1, and all modern platforms support it
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Etc2R8G8B8UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Etc2R8G8B8UnormBlock;
            rFormat.formatSrgb = DataFormat::Etc2R8G8B8SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case Core::ImageFormat::Etc2Rgba8: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Etc2R8G8B8A8UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Etc2R8G8B8A8UnormBlock;
            rFormat.formatSrgb = DataFormat::Etc2R8G8B8A8SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case Core::ImageFormat::Etc2Rgb8a1: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Etc2R8G8B8A1UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Etc2R8G8B8A1UnormBlock;
            rFormat.formatSrgb = DataFormat::Etc2R8G8B8A1SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case Core::ImageFormat::Etc2RaAsRg: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Etc2R8G8B8A8UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Etc2R8G8B8A8UnormBlock;
            rFormat.formatSrgb = DataFormat::Etc2R8G8B8A8SrgbBlock;
            rFormat.swizzleG = TextureSwizzle::A;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            rFormat.swizzleG = TextureSwizzle::G;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Dxt5RaAsRg: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc3UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Bc3UnormBlock;
            rFormat.formatSrgb = DataFormat::Bc3SrgbBlock;
            rFormat.swizzleG = TextureSwizzle::A;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            rFormat.swizzleG = TextureSwizzle::G;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Astc4x4: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc4x4UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Astc4x4UnormBlock;
            rFormat.formatSrgb = DataFormat::Astc4x4SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // astc 4x4
    case Core::ImageFormat::Astc4x4Hdr: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc4x4SfloatBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Astc4x4SfloatBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R16G16B16A16Sfloat;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgbah);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // astc 4x4 HDR
    case Core::ImageFormat::Astc6x6: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc6x6UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Astc6x6UnormBlock;
            rFormat.formatSrgb = DataFormat::Astc6x6SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // astc 6x6
    case Core::ImageFormat::Astc6x6Hdr: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc6x6SfloatBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Astc6x6SfloatBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R16G16B16A16Sfloat;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgbah);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // astc 8x8 HDR
    case Core::ImageFormat::Astc8x8: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc8x8UnormBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Astc8x8UnormBlock;
            rFormat.formatSrgb = DataFormat::Astc8x8SrgbBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R8G8B8A8Unorm;
            rFormat.formatSrgb = DataFormat::R8G8B8A8Srgb;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgba8);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // astc 8x8
    case Core::ImageFormat::Astc8x8Hdr: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc8x8SfloatBlock, kSampledUpdatable)) {
            rFormat.format = DataFormat::Astc8x8SfloatBlock;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R16G16B16A16Sfloat;
            converted = DuplicateDecompressAndConvert(image, Core::ImageFormat::Rgbah);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // astc 8x8 HDR
    case Core::ImageFormat::R16: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R16Unorm, kSampledUpdatable)) {
            rFormat.format = DataFormat::R16Unorm;
        } else {
            // Not supported, reconvert.
            rFormat.format = DataFormat::R32Sfloat;
            converted = DuplicateAndConvert(image, Core::ImageFormat::Rf);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // unorm16
    case Core::ImageFormat::Rg16: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R16G16Unorm, kSampledUpdatable)) {
            rFormat.format = DataFormat::R16G16Unorm;
        } else {
            // Not supported, reconvert.
            rFormat.format = DataFormat::R32G32Sfloat;
            converted = DuplicateAndConvert(image, Core::ImageFormat::Rgf);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgb16: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R16G16B16Unorm, kSampledUpdatable)) {
            rFormat.format = DataFormat::R16G16B16Unorm;
        } else {
            // Not supported, reconvert.
            if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R16G16B16A16Unorm, kSampledUpdatable)) {
                rFormat.format = DataFormat::R16G16B16A16Unorm;
                converted = DuplicateAndConvert(image, Core::ImageFormat::Rgba16);
                validated = &converted;
            } else {
                rFormat.format = DataFormat::R32G32B32A32Sfloat;
                converted = DuplicateAndConvert(image, Core::ImageFormat::Rgbaf);
                validated = &converted;
            }
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgba16: {
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R16G16B16A16Unorm, kSampledUpdatable)) {
            rFormat.format = DataFormat::R16G16B16A16Unorm;
        } else {
            // Not supported, reconvert.
            rFormat.format = DataFormat::R32G32B32A32Sfloat;
            converted = DuplicateAndConvert(image, Core::ImageFormat::Rgbaf);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case Core::ImageFormat::R16i: {
        rFormat.format = DataFormat::R16Uint;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // uint16
    case Core::ImageFormat::Rg16i: {
        rFormat.format = DataFormat::R16G16Uint;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgb16i: {
        // this format is not mandatory for specification, check if supported first
        if (m_Device.TextureIsFormatSupportedForUsage(DataFormat::R16G16B16Uint, kSampledUpdatable)) {
            rFormat.format = DataFormat::R16G16B16Uint;
        } else {
            // not supported, reconvert
            rFormat.format = DataFormat::R16G16B16A16Uint;
            converted = DuplicateAndConvert(image, Core::ImageFormat::Rgba16i);
            validated = &converted;
        }
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case Core::ImageFormat::Rgba16i: {
        rFormat.format = DataFormat::R16G16B16A16Uint;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;

    default: {
    }
    }

    // RGB formats are usually not supported, do not print warnings about them.
    const bool isRgbFormat = originalFormat == Core::ImageFormat::Rgb8 || originalFormat == Core::ImageFormat::Rgbh ||
                             originalFormat == Core::ImageFormat::Rgbf || originalFormat == Core::ImageFormat::Rgb16 ||
                             originalFormat == Core::ImageFormat::Rgb16i;

    if (!isRgbFormat && originalFormat != validated->Format()) {
        RUNIC_WARN_PRINT(std::format("Image format {} not supported by hardware, converting to {}.",
                                     Core::ImageFormatName(originalFormat),
                                     Core::ImageFormatName(validated->Format())));
    }

    return *validated;
}

void TextureStorage::TextureFormatFromRd(DataFormat rdFormat, TextureFromRDFormat &rFormat) {
    switch (rdFormat) {
    case DataFormat::R8Unorm: {
        rFormat.imageFormat = Core::ImageFormat::L8;
        rFormat.rdFormat = DataFormat::R8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::R;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // luminance
    case DataFormat::R8G8Unorm: {
        rFormat.imageFormat = Core::ImageFormat::La8;
        rFormat.rdFormat = DataFormat::R8G8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::R;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::G;
    } break; // luminance-alpha
    /* already maps to L8/LA8
    case DataFormat::R8Unorm: {
        rFormat.imageFormat = Core::ImageFormat::R8;
        rFormat.rdFormat = DataFormat::R8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R8G8Unorm: {
        rFormat.imageFormat = Core::ImageFormat::Rg8;
        rFormat.rdFormat = DataFormat::R8G8Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    */
    case DataFormat::R8G8B8Unorm:
    case DataFormat::R8G8B8Srgb: {
        rFormat.imageFormat = Core::ImageFormat::Rgb8;
        rFormat.rdFormat = DataFormat::R8G8B8Unorm;
        rFormat.rdFormatSrgb = DataFormat::R8G8B8Srgb;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case DataFormat::R8G8B8A8Unorm:
    case DataFormat::R8G8B8A8Srgb: {
        rFormat.imageFormat = Core::ImageFormat::Rgba8;
        rFormat.rdFormat = DataFormat::R8G8B8A8Unorm;
        rFormat.rdFormatSrgb = DataFormat::R8G8B8A8Srgb;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::B8G8R8A8Unorm:
    case DataFormat::B8G8R8A8Srgb: {
        rFormat.imageFormat = Core::ImageFormat::Rgba8;
        rFormat.rdFormat = DataFormat::B8G8R8A8Unorm;
        rFormat.rdFormatSrgb = DataFormat::B8G8R8A8Srgb;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::B4G4R4A4UnormPack16: {
        rFormat.imageFormat = Core::ImageFormat::Rgba4444;
        rFormat.rdFormat = DataFormat::B4G4R4A4UnormPack16;
        rFormat.swizzleR = TextureSwizzle::B; // needs swizzle
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::B5G6R5UnormPack16: {
        rFormat.imageFormat = Core::ImageFormat::Rgb565;
        rFormat.rdFormat = DataFormat::B5G6R5UnormPack16;
        rFormat.swizzleR = TextureSwizzle::B;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::R;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::R32Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rf;
        rFormat.rdFormat = DataFormat::R32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // float
    case DataFormat::R32G32Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rgf;
        rFormat.rdFormat = DataFormat::R32G32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R32G32B32Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rgbf;
        rFormat.rdFormat = DataFormat::R32G32B32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R32G32B32A32Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rgbaf;
        rFormat.rdFormat = DataFormat::R32G32B32A32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break;
    case DataFormat::R16Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rh;
        rFormat.rdFormat = DataFormat::R16Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break; // half float
    case DataFormat::R16G16Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rgh;
        rFormat.rdFormat = DataFormat::R16G16Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case DataFormat::R16G16B16Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rgbh;
        rFormat.rdFormat = DataFormat::R16G16B16Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R16G16B16A16Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rgbah;
        rFormat.rdFormat = DataFormat::R16G16B16A16Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break;
    case DataFormat::E5B9G9R9UfloatPack32: {
        rFormat.imageFormat = Core::ImageFormat::Rgbe9995;
        rFormat.rdFormat = DataFormat::E5B9G9R9UfloatPack32;
        // TODO: Need to make a function in Image to swap bits for this.
        rFormat.swizzleR = TextureSwizzle::Identity;
        rFormat.swizzleG = TextureSwizzle::Identity;
        rFormat.swizzleB = TextureSwizzle::Identity;
        rFormat.swizzleA = TextureSwizzle::Identity;
    } break;
    case DataFormat::Bc1RgbUnormBlock:
    case DataFormat::Bc1RgbSrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Dxt1;
        rFormat.rdFormat = DataFormat::Bc1RgbUnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Bc1RgbSrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;

    } break; // s3tc bc1
    case DataFormat::Bc2UnormBlock:
    case DataFormat::Bc2SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Dxt3;
        rFormat.rdFormat = DataFormat::Bc2UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Bc2SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // bc2
    case DataFormat::Bc3UnormBlock:
    case DataFormat::Bc3SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Dxt5;
        rFormat.rdFormat = DataFormat::Bc3UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Bc3SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break; // bc3
    case DataFormat::Bc4UnormBlock: {
        rFormat.imageFormat = Core::ImageFormat::RgtcR;
        rFormat.rdFormat = DataFormat::Bc4UnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case DataFormat::Bc5UnormBlock: {
        rFormat.imageFormat = Core::ImageFormat::RgtcRg;
        rFormat.rdFormat = DataFormat::Bc5UnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case DataFormat::Bc7UnormBlock:
    case DataFormat::Bc7SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::BptcRgba;
        rFormat.rdFormat = DataFormat::Bc7UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Bc7SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break; // btpc bc7
    case DataFormat::Bc6hSfloatBlock: {
        rFormat.imageFormat = Core::ImageFormat::BptcRgbf;
        rFormat.rdFormat = DataFormat::Bc6hSfloatBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // float bc6h
    case DataFormat::Bc6hUfloatBlock: {
        rFormat.imageFormat = Core::ImageFormat::BptcRgbfu;
        rFormat.rdFormat = DataFormat::Bc6hUfloatBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // unsigned float bc6hu
    case DataFormat::EacR11UnormBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2R11;
        rFormat.rdFormat = DataFormat::EacR11UnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;

    } break; // etc2
    case DataFormat::EacR11SnormBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2R11s;
        rFormat.rdFormat = DataFormat::EacR11SnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // signed: {} break; NOT srgb.
    case DataFormat::EacR11G11UnormBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2Rg11;
        rFormat.rdFormat = DataFormat::EacR11G11UnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::EacR11G11SnormBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2Rg11s;
        rFormat.rdFormat = DataFormat::EacR11G11SnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::Etc2R8G8B8UnormBlock:
    case DataFormat::Etc2R8G8B8SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2Rgb8;
        rFormat.rdFormat = DataFormat::Etc2R8G8B8UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Etc2R8G8B8SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;

    } break;
    case DataFormat::Etc2R8G8B8A8UnormBlock:
    case DataFormat::Etc2R8G8B8A8SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2Rgba8;
        rFormat.rdFormat = DataFormat::Etc2R8G8B8A8UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Etc2R8G8B8A8SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::Etc2R8G8B8A1UnormBlock:
    case DataFormat::Etc2R8G8B8A1SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2Rgb8a1;
        rFormat.rdFormat = DataFormat::Etc2R8G8B8A1UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Etc2R8G8B8A1SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    /* already maps to FORMAT_ETC2_RGBA8
    case DataFormat::Etc2R8G8B8A8UnormBlock:
    case DataFormat::Etc2R8G8B8A8SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Etc2RaAsRg;
        rFormat.rdFormat = DataFormat::Etc2R8G8B8A8UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Etc2R8G8B8A8SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::A;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;*/
    /* already maps to FORMAT_DXT5
    case DataFormat::Bc3UnormBlock:
    case DataFormat::Bc3SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Dxt5RaAsRg;
        rFormat.rdFormat = DataFormat::Bc3UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Bc3SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::A;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    */
    case DataFormat::Astc4x4UnormBlock: {
        // Q: Do we do as we do below, just create the sRGB variant?
        rFormat.imageFormat = Core::ImageFormat::Astc4x4;
        rFormat.rdFormat = DataFormat::Astc4x4UnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::Astc4x4SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Astc4x4;
        rFormat.rdFormat = DataFormat::Astc4x4UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Astc4x4SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;

    } break;
    case DataFormat::Astc4x4SfloatBlock: {
        rFormat.imageFormat = Core::ImageFormat::Astc4x4Hdr;
        rFormat.rdFormat = DataFormat::Astc4x4SfloatBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break; // astc 4x4
    case DataFormat::Astc6x6UnormBlock: {
        rFormat.imageFormat = Core::ImageFormat::Astc6x6;
        rFormat.rdFormat = DataFormat::Astc6x6UnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::Astc6x6SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Astc6x6;
        rFormat.rdFormat = DataFormat::Astc6x6UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Astc6x6SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::Astc6x6SfloatBlock: {
        rFormat.imageFormat = Core::ImageFormat::Astc6x6Hdr;
        rFormat.rdFormat = DataFormat::Astc6x6SfloatBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break; // astc 8x8
    case DataFormat::Astc8x8UnormBlock: {
        // Q: Do we do as we do below, just create the sRGB variant?
        rFormat.imageFormat = Core::ImageFormat::Astc8x8;
        rFormat.rdFormat = DataFormat::Astc8x8UnormBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::Astc8x8SrgbBlock: {
        rFormat.imageFormat = Core::ImageFormat::Astc8x8;
        rFormat.rdFormat = DataFormat::Astc8x8UnormBlock;
        rFormat.rdFormatSrgb = DataFormat::Astc8x8SrgbBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::Astc8x8SfloatBlock: {
        rFormat.imageFormat = Core::ImageFormat::Astc8x8Hdr;
        rFormat.rdFormat = DataFormat::Astc8x8SfloatBlock;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break; // astc 8x8
    case DataFormat::D16Unorm: {
        rFormat.imageFormat = Core::ImageFormat::R16;
        rFormat.rdFormat = DataFormat::D16Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::D32Sfloat: {
        rFormat.imageFormat = Core::ImageFormat::Rf;
        rFormat.rdFormat = DataFormat::D32Sfloat;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R16Unorm: {
        rFormat.imageFormat = Core::ImageFormat::R16;
        rFormat.rdFormat = DataFormat::R16Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // unorm16
    case DataFormat::R16G16Unorm: {
        rFormat.imageFormat = Core::ImageFormat::Rg16;
        rFormat.rdFormat = DataFormat::R16G16Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R16G16B16Unorm: {
        rFormat.imageFormat = Core::ImageFormat::Rgb16;
        rFormat.rdFormat = DataFormat::R16G16B16Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R16G16B16A16Unorm: {
        rFormat.imageFormat = Core::ImageFormat::Rgba16;
        rFormat.rdFormat = DataFormat::R16G16B16A16Unorm;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;
    case DataFormat::R16Uint: {
        rFormat.imageFormat = Core::ImageFormat::R16i;
        rFormat.rdFormat = DataFormat::R16Uint;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::Zero;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break; // uint16
    case DataFormat::R16G16Uint: {
        rFormat.imageFormat = Core::ImageFormat::Rg16i;
        rFormat.rdFormat = DataFormat::R16G16Uint;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::Zero;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R16G16B16Uint: {
        rFormat.imageFormat = Core::ImageFormat::Rgb16i;
        rFormat.rdFormat = DataFormat::R16G16B16Uint;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::One;
    } break;
    case DataFormat::R16G16B16A16Uint: {
        rFormat.imageFormat = Core::ImageFormat::Rgba16i;
        rFormat.rdFormat = DataFormat::R16G16B16A16Uint;
        rFormat.swizzleR = TextureSwizzle::R;
        rFormat.swizzleG = TextureSwizzle::G;
        rFormat.swizzleB = TextureSwizzle::B;
        rFormat.swizzleA = TextureSwizzle::A;
    } break;

    default: {
        RUNIC_ERR_FAIL_MSG("Unsupported image format");
    }
    }
}

/* AREA LIGHT ATLAS API */

TextureId TextureStorage::AreaLightAtlasGetTexture() const { return m_AreaLightAtlas.texture; }

void TextureStorage::AreaLightAtlasMarkDirtyOnTexture(Core::Rid texture) {
    if (m_AreaLightAtlas.textures.contains(texture)) {
        // belongs to area light atlas..

        m_AreaLightAtlas.dirty = true; // mark it dirty since it was most likely modified
    }
}

void TextureStorage::AreaLightAtlasRemoveTexture(Core::Rid texture) {
    if (m_AreaLightAtlas.textures.contains(texture)) {
        m_AreaLightAtlas.textures.erase(texture);
    }
}

// Godot's update_area_light_atlas packs and copies the textures with the copy effects: it comes with the lights
// (checkpoint 3).

void TextureStorage::TextureAddToAreaLightAtlas(Core::Rid texture) {
    if (!m_AreaLightAtlas.textures.contains(texture)) {
        AreaLightAtlas::Texture t;
        t.users = 1;
        m_AreaLightAtlas.textures[texture] = t;
        m_AreaLightAtlas.dirty = true;
    } else {
        AreaLightAtlas::Texture *t = &m_AreaLightAtlas.textures.at(texture);
        t->users++;
    }
}

void TextureStorage::TextureRemoveFromAreaLightAtlas(Core::Rid texture) {
    auto found = m_AreaLightAtlas.textures.find(texture);
    AreaLightAtlas::Texture *t = found != m_AreaLightAtlas.textures.end() ? &found->second : nullptr;
    RUNIC_ERR_FAIL_NULL(t);
    t->users--;
    if (t->users == 0) {
        m_AreaLightAtlas.textures.erase(texture);
    }
}

/* DECAL API */

TextureId TextureStorage::DecalAtlasGetTexture() const { return m_DecalAtlas.texture; }

TextureId TextureStorage::DecalAtlasGetTextureSrgb() const { return m_DecalAtlas.textureSrgb; }

void TextureStorage::DecalAtlasMarkDirtyOnTexture(Core::Rid texture) {
    if (m_DecalAtlas.textures.contains(texture)) {
        // belongs to decal atlas..

        m_DecalAtlas.dirty = true; // mark it dirty since it was most likely modified
    }
}

void TextureStorage::DecalAtlasMarkDrawOnTexture(Core::Rid texture) {
    if (m_DecalAtlas.dirty) {
        return; // Don't mess with it while it's dirty anyway.
    }

    if (m_DecalAtlas.textures.contains(texture)) {
        // Belongs to `decal_atlas`.
        DecalAtlas::Texture *t = &m_DecalAtlas.textures.at(texture);
        t->drawn = true;

        m_DecalAtlas.drawDirty = true;
    }
}

void TextureStorage::DecalAtlasRemoveTexture(Core::Rid texture) {
    if (m_DecalAtlas.textures.contains(texture)) {
        m_DecalAtlas.textures.erase(texture);
        // there is not much a point of making it dirty, just let it be.
    }
}

// Godot's decal_atlas_redraw_textures and update_decal_atlas draw with the copy effects, and the decals themselves come
// with checkpoint 6.

void TextureStorage::TextureAddToDecalAtlas(Core::Rid texture, bool panoramaToDp) {
    if (!m_DecalAtlas.textures.contains(texture)) {
        DecalAtlas::Texture t;
        t.users = 1;
        t.panoramaToDpUsers = panoramaToDp ? 1 : 0;
        m_DecalAtlas.textures[texture] = t;
        m_DecalAtlas.dirty = true;
    } else {
        DecalAtlas::Texture *t = &m_DecalAtlas.textures.at(texture);
        t->users++;
        if (panoramaToDp) {
            t->panoramaToDpUsers++;
        }
    }
}

void TextureStorage::TextureRemoveFromDecalAtlas(Core::Rid texture, bool panoramaToDp) {
    auto found = m_DecalAtlas.textures.find(texture);
    DecalAtlas::Texture *t = found != m_DecalAtlas.textures.end() ? &found->second : nullptr;
    RUNIC_ERR_FAIL_NULL(t);
    t->users--;
    if (panoramaToDp) {
        RUNIC_ERR_FAIL_COND(t->panoramaToDpUsers == 0);
        t->panoramaToDpUsers--;
    }
    if (t->users == 0) {
        m_DecalAtlas.textures.erase(texture);
        // do not mark it dirty, there is no need to since it remains working
    }
}

void TextureStorage::Texture2dAttachStreamingState(Core::Rid texture, Core::Rid streamingState) {
    Texture *tex = m_TextureOwner.GetOrNull(texture);
    RUNIC_ERR_FAIL_NULL_MSG(tex, "Invalid texture RID.");
    tex->streamingState = streamingState;
}

// ---- Phase A ---------------------------------------------------------------------------------------------------
// Phase A's render targets, until part 4 brings Godot's render_target_create and _update_render_target: the color
// texture the scene's tonemapper writes (sampled by whatever shows it, read back by a test) and its framebuffer.

namespace {
// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kRenderTargetColorName = "render target color";
constexpr const char *kRenderTargetName = "render target";
} // namespace

RenderTargetId TextureStorage::CreateRenderTarget(Extent size) {
    if (size.width == 0 || size.height == 0) {
        return {};
    }
    RenderTarget target;
    target.size = size;
    TextureFormat format;
    format.format = DataFormat::R8G8B8A8Unorm;
    format.width = size.width;
    format.height = size.height;
    format.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::ColorAttachment |
                                        TextureUsage::CanCopyFrom | TextureUsage::CanUpdate);
    target.color = m_Device.TextureCreate(format, TextureView());
    if (!target.color) {
        return {};
    }
    m_Device.SetResourceName(target.color, kRenderTargetColorName);
    target.framebuffer = m_Device.FramebufferCreate({target.color});
    if (!target.framebuffer) {
        m_Device.FreeRid(target.color);
        return {};
    }
    m_Device.SetResourceName(target.framebuffer, kRenderTargetName);
    return RenderTargetId{m_RenderTargets.Insert(target)};
}

void TextureStorage::Free(RenderTargetId id) {
    if (std::optional<RenderTarget> target = m_RenderTargets.Remove(id.value)) {
        m_Device.FreeRid(target->framebuffer);
        m_Device.FreeRid(target->color);
    }
}

} // namespace Runic::Renderer::Detail
