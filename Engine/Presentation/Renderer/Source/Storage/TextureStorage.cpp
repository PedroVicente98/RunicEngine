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

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

namespace {

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kDefaultDepthName = "default depth";
constexpr const char *kTexture2DName = "texture 2D";
constexpr const char *kTexture2DSRGBName = "texture 2D (sRGB)";
constexpr const char *kRenderTargetColorName = "render target color";
constexpr const char *kRenderTargetName = "render target";

constexpr std::uint32_t kDefaultTextureSize = 4; // Godot's default textures are 4 x 4 (x 4 for 3D)
constexpr std::size_t kRgba = 4;
constexpr std::uint8_t kFull = 255;
constexpr std::uint8_t kHalfValue = 128;
constexpr std::uint8_t kNone = 0;

struct DefaultColor {
    TextureStorage::DefaultTexture texture;
    TextureType type;
    std::uint8_t r, g, b, a;
    const char *name;
};

// TextureStorage's constructor: the colors of the defaults (the depth default is apart).
constexpr DefaultColor kDefaultColors[] = {
    {TextureStorage::DEFAULT_WHITE, TextureType::Texture2D, kFull, kFull, kFull, kFull, "default white"},
    {TextureStorage::DEFAULT_BLACK, TextureType::Texture2D, kNone, kNone, kNone, kFull, "default black"},
    {TextureStorage::DEFAULT_TRANSPARENT, TextureType::Texture2D, kNone, kNone, kNone, kNone, "default transparent"},
    {TextureStorage::DEFAULT_NORMAL, TextureType::Texture2D, kHalfValue, kHalfValue, kFull, kFull, "default normal"},
    {TextureStorage::DEFAULT_ANISO, TextureType::Texture2D, kFull, kHalfValue, kFull, kFull, "default anisotropy"},
    {TextureStorage::DEFAULT_2D_ARRAY_WHITE, TextureType::Texture2DArray, kFull, kFull, kFull, kFull,
     "default 2D array white"},
    {TextureStorage::DEFAULT_2D_ARRAY_BLACK, TextureType::Texture2DArray, kNone, kNone, kNone, kFull,
     "default 2D array black"},
    {TextureStorage::DEFAULT_3D_WHITE, TextureType::Texture3D, kFull, kFull, kFull, kFull, "default 3D white"},
};

std::span<const std::byte> AsBytes(const std::vector<std::uint8_t> &data) { return std::as_bytes(std::span(data)); }

} // namespace

TextureStorage::TextureStorage(RenderDevice &device) : m_Device(device) {}

TextureStorage::~TextureStorage() {
    m_RenderTargets.Drain([&](RenderTarget &target) {
        m_Device.Free(target.framebuffer);
        m_Device.Free(target.color);
    });
    m_Textures.Drain([&](Texture &texture) {
        m_Device.Free(texture.srgb);
        m_Device.Free(texture.texture);
    });
    for (TextureId texture : m_Defaults) {
        m_Device.Free(texture);
    }
}

bool TextureStorage::Initialize() {
    for (const DefaultColor &color : kDefaultColors) {
        TextureSpec spec;
        spec.format = DataFormat::R8G8B8A8Unorm;
        spec.size = {kDefaultTextureSize, kDefaultTextureSize};
        spec.usage = TextureUsage::Sampling | TextureUsage::CanUpdate;
        spec.type = color.type;
        spec.depth = color.type == TextureType::Texture3D ? kDefaultTextureSize : 1;
        spec.name = color.name;
        std::vector<std::uint8_t> texels;
        for (std::uint32_t i = 0; i < spec.size.width * spec.size.height * spec.depth; i++) {
            texels.insert(texels.end(), {color.r, color.g, color.b, color.a});
        }
        spec.initialData = {AsBytes(texels)};
        m_Defaults[color.texture] = m_Device.CreateTexture(spec);
        if (!m_Defaults[color.texture]) {
            return false;
        }
    }
    // DEFAULT_RD_TEXTURE_DEPTH: a 16-bit depth texture of zeros (what an unused shadow atlas reads).
    TextureSpec depth;
    depth.format = DataFormat::D16Unorm;
    depth.size = {kDefaultTextureSize, kDefaultTextureSize};
    depth.usage = TextureUsage::Sampling | TextureUsage::DepthStencilAttachment | TextureUsage::CanUpdate;
    depth.name = kDefaultDepthName;
    const std::vector<std::uint8_t> zeros(kDefaultTextureSize * kDefaultTextureSize * FormatPixelSize(depth.format),
                                          kNone);
    depth.initialData = {AsBytes(zeros)};
    m_Defaults[DEFAULT_DEPTH] = m_Device.CreateTexture(depth);
    return static_cast<bool>(m_Defaults[DEFAULT_DEPTH]);
}

// texture_2d_create for an RGBA8 image: the texture, and its sRGB view (texture_get_rd_texture's srgb
// argument; Godot makes the view when the texture is first sampled as sRGB).
Texture2DId TextureStorage::CreateTexture2D(const ImageData &image) {
    if (image.size.width == 0 || image.size.height == 0 ||
        image.pixels.size() != std::size_t(image.size.width) * image.size.height * kRgba) {
        return {};
    }
    TextureSpec spec;
    spec.format = DataFormat::R8G8B8A8Unorm;
    spec.size = image.size;
    spec.usage = TextureUsage::Sampling | TextureUsage::CanUpdate | TextureUsage::CanCopyFrom;
    spec.viewFormats = {DataFormat::R8G8B8A8Unorm, DataFormat::R8G8B8A8Srgb};
    spec.name = kTexture2DName;
    spec.initialData = {image.pixels};
    Texture texture;
    texture.size = image.size;
    texture.texture = m_Device.CreateTexture(spec);
    if (!texture.texture) {
        return {};
    }
    TextureViewSpec srgb;
    srgb.format = DataFormat::R8G8B8A8Srgb;
    srgb.name = kTexture2DSRGBName;
    texture.srgb = m_Device.CreateTextureView(texture.texture, srgb);
    if (!texture.srgb) {
        m_Device.Free(texture.texture);
        return {};
    }
    return Texture2DId{m_Textures.Insert(texture)};
}

void TextureStorage::Free(Texture2DId id) {
    if (std::optional<Texture> texture = m_Textures.Remove(id.value)) {
        m_Device.Free(texture->srgb);
        m_Device.Free(texture->texture);
    }
}

// render_target_create and _update_render_target: the color texture the scene's tonemapper writes
// (sampled by whatever shows it, read back by a test) and its framebuffer.
RenderTargetId TextureStorage::CreateRenderTarget(Extent size) {
    if (size.width == 0 || size.height == 0) {
        return {};
    }
    RenderTarget target;
    target.size = size;
    TextureSpec spec;
    spec.format = DataFormat::R8G8B8A8Unorm;
    spec.size = size;
    spec.usage =
        TextureUsage::Sampling | TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom | TextureUsage::CanUpdate;
    spec.name = kRenderTargetColorName;
    target.color = m_Device.CreateTexture(spec);
    if (!target.color) {
        return {};
    }
    target.framebuffer = m_Device.CreateFramebuffer({{target.color}, kRenderTargetName});
    if (!target.framebuffer) {
        m_Device.Free(target.color);
        return {};
    }
    return RenderTargetId{m_RenderTargets.Insert(target)};
}

void TextureStorage::Free(RenderTargetId id) {
    if (std::optional<RenderTarget> target = m_RenderTargets.Remove(id.value)) {
        m_Device.Free(target->framebuffer);
        m_Device.Free(target->color);
    }
}

} // namespace Runic::Renderer::Detail
