#pragma once

/**************************************************************************/
/*  render_buffer_custom_data_rd.h                                        */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_buffer_custom_data_rd.h; rewritten in Runic types.

// Godot's RenderBufferCustomDataRD: data a renderer or an effect keeps in a viewport's render buffers (the forward
// renderer's textures and framebuffers, the GI's, the volumetric fog's), configured again with the buffers and freed
// when they are cleaned up. Godot's RefCounted is a class the buffers hold by std::shared_ptr. Contract:
// ARCHITECTURE.md.

namespace Runic::Renderer::Detail {

class RenderSceneBuffersRd;

class RenderBufferCustomDataRd {
  public:
    RenderBufferCustomDataRd() = default;
    virtual ~RenderBufferCustomDataRd() = default;
    RenderBufferCustomDataRd(const RenderBufferCustomDataRd &) = delete;
    RenderBufferCustomDataRd &operator=(const RenderBufferCustomDataRd &) = delete;

    virtual void Configure(RenderSceneBuffersRd *renderBuffers) = 0;
    virtual void FreeData() = 0; // called on cleanup
};

} // namespace Runic::Renderer::Detail
