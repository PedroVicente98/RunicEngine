#pragma once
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/renderer_rd/storage_rd/texture_storage.cpp; rewritten in Runic types.
// Godot's TextureStorage for the scene renderer (REN-3): the default textures the scene shader's unused bindings and a
// material's unset textures take, 2D textures from 8-bit RGBA images (with the sRGB view a source_color uniform
// samples), and render targets (an RGBA8 color texture and its framebuffer, what the tonemapper writes). Stage A keeps
// the defaults the forward renderer binds; the cube, multimesh and integer defaults arrive with what uses them (REN-6).

#include "Device/HandlePool.hpp"
#include "RenderDevice.hpp"
#include "SceneTypes.hpp"

#include <array>
#include <cstdint>

namespace Runic::Renderer::Detail {

class TextureStorage {
  public:
    // Godot's DefaultRDTexture values the forward renderer binds.
    enum DefaultTexture : std::uint8_t {
        DEFAULT_WHITE,
        DEFAULT_BLACK,
        DEFAULT_TRANSPARENT,
        DEFAULT_NORMAL,
        DEFAULT_ANISO,
        DEFAULT_DEPTH,
        DEFAULT_2D_ARRAY_WHITE,
        DEFAULT_2D_ARRAY_BLACK,
        DEFAULT_3D_WHITE,
        DEFAULT_MAX
    };

    struct Texture {
        TextureId texture; // linear (UNORM) values
        TextureId srgb;    // the same texels read as sRGB
        Extent size;
    };

    struct RenderTarget {
        Extent size;
        TextureId color; // R8G8B8A8 UNORM, sRGB-encoded values
        FramebufferId framebuffer;
    };

    explicit TextureStorage(RenderDevice &device);
    ~TextureStorage();
    TextureStorage(const TextureStorage &) = delete;
    TextureStorage &operator=(const TextureStorage &) = delete;

    bool Initialize(); // the default textures; false when the device refused one
    TextureId Default(DefaultTexture texture) const { return m_Defaults[texture]; }

    Texture2DId CreateTexture2D(const ImageData &image);
    const Texture *GetTexture(Texture2DId id) const { return m_Textures.Get(id.value); }
    void Free(Texture2DId id);

    RenderTargetId CreateRenderTarget(Extent size);
    const RenderTarget *GetRenderTarget(RenderTargetId id) const { return m_RenderTargets.Get(id.value); }
    void Free(RenderTargetId id);

  private:
    RenderDevice &m_Device;
    std::array<TextureId, DEFAULT_MAX> m_Defaults{};
    HandlePool<Texture> m_Textures;
    HandlePool<RenderTarget> m_RenderTargets;
};

} // namespace Runic::Renderer::Detail
