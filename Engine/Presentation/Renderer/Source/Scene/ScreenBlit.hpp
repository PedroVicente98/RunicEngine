/**************************************************************************/
/*  renderer_compositor_rd.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/renderer_compositor_rd.cpp; rewritten in Runic types.
// RendererCompositorRD's blit_render_targets_to_screen for one render target (REN-4): the built-in blit shader
// (BLIT_MODE_NORMAL) draws the target's texture over a screen's draw list, with one pipeline per screen format and one
// uniform set per target texture. The caller opens and ends the list (Godot's opens and ends it here), so a program may
// draw an overlay in the same list. Stage A's screens are SDR: the target's sRGB values pass through.

#pragma once

#include "RenderDevice.hpp"

#include <cstdint>
#include <unordered_map>

namespace Runic::Renderer::Detail {

class ScreenBlit {
  public:
    explicit ScreenBlit(RenderDevice &device);
    ~ScreenBlit();
    ScreenBlit(const ScreenBlit &) = delete;
    ScreenBlit &operator=(const ScreenBlit &) = delete;

    // The shader, the index buffer and array, and the sampler (RendererCompositorRD's constructor).
    Core::Result<void> Initialize();

    // Draws texture over the whole of screen in list, an open screen draw list.
    void Blit(DrawListId list, WindowId screen, TextureId texture);

    // Drops the uniform set made for a texture that is going away.
    void Forget(TextureId texture);

  private:
    RenderDevice &m_Device;
    ShaderId m_Shader;
    BufferId m_IndexBuffer;
    IndexArrayId m_Array;
    SamplerId m_Sampler;
    std::unordered_map<FramebufferFormatId, RenderPipelineId> m_PipelinesByFormat; // Godot's pipelines_by_format
    std::unordered_map<TextureId, UniformSetId> m_RenderTargetDescriptors;         // Godot's, by texture
};

} // namespace Runic::Renderer::Detail
