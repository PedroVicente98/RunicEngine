#pragma once
/**************************************************************************/
/*  render_data.h                                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/render_data.h; rewritten in Runic types.

// Godot's RenderData: what a compositor effect's callback is given of the frame being drawn (its buffers, its scene
// data, its environment and its camera attributes); the RD scene renderer's frame data implements it
// (RenderDataRd.hpp). Godot's Object and the script bindings of render_data.cpp are not ported: a callback is a C++
// function here (RendererCompositorStorage.hpp). Godot's Ref is a std::shared_ptr. Contract: ARCHITECTURE.md.

#include "Rid.hpp"
#include "Storage/RenderSceneBuffers.hpp"
#include "Storage/RenderSceneData.hpp"

#include <memory>

namespace Runic::Renderer::Detail {

class RenderData {
  public:
    virtual ~RenderData() = default;

    virtual std::shared_ptr<RenderSceneBuffers> GetRenderSceneBuffers() const = 0;
    virtual RenderSceneData *GetRenderSceneData() const = 0;

    virtual Core::Rid GetEnvironment() const = 0;
    virtual Core::Rid GetCameraAttributes() const = 0;
};

} // namespace Runic::Renderer::Detail
