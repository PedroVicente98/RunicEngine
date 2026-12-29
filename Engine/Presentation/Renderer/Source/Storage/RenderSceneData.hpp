#pragma once

/**************************************************************************/
/*  render_scene_data.h                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/render_scene_data.h; rewritten in Runic types.

// Godot's RenderSceneData: the interface of a frame's scene data (the camera, its views and the uniform buffer the
// scene shader and the effects read), which the renderer's RenderSceneDataRd implements. Godot's Object is a plain
// class; a Transform3D and a Projection are Math::Mat4s (Scene/SceneMath.hpp); the _bind_methods of
// render_scene_data.cpp are ClassDB's bindings for scripts, not taken. Contract: ARCHITECTURE.md.

#include "Math.hpp"
#include "RenderDevice.hpp"

#include <cstdint>

namespace Runic::Renderer::Detail {

class RenderSceneData {
  public:
    RenderSceneData() = default;
    virtual ~RenderSceneData() = default;

    virtual Math::Mat4 GetCamTransform() const = 0;
    virtual Math::Mat4 GetCamProjection() const = 0;

    virtual std::uint32_t GetViewCount() const = 0;
    virtual Math::Vec3 GetViewEyeOffset(std::uint32_t view) const = 0;
    virtual Math::Mat4 GetViewProjection(std::uint32_t view) const = 0;

    virtual BufferId GetUniformBuffer() const = 0;

  protected:
    RenderSceneData(const RenderSceneData &) = default;
    RenderSceneData &operator=(const RenderSceneData &) = default;
};

} // namespace Runic::Renderer::Detail
