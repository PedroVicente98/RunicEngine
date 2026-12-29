/**************************************************************************/
/*  render_scene_data_rd.cpp                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_scene_data_rd.cpp; rewritten in Runic types.

// Godot's RenderSceneDataRD: the camera and the views with the depth correction and the TAA jitter, and the uniform
// buffer; update_ubo comes with the scene renderer in step 6 (D117). Contract: RenderSceneDataRd.hpp.

#include "Storage/RenderSceneDataRd.hpp"

#include "Device/ErrorChecks.hpp"
#include "Device/RenderingDevice.hpp"
#include "Scene/SceneMath.hpp"

#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "render scene data";

} // namespace

Math::Mat4 RenderSceneDataRd::GetCamTransform() const { return camTransform; }

Math::Mat4 RenderSceneDataRd::GetCamProjection() const {
    Math::Mat4 correction = DepthCorrection(flipY);
    AddJitterOffset(correction, taaJitter);

    return correction * camProjection;
}

std::uint32_t RenderSceneDataRd::GetViewCount() const { return viewCount; }

Math::Vec3 RenderSceneDataRd::GetViewEyeOffset(std::uint32_t view) const {
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(view, viewCount, Math::Vec3(0.0f));

    return viewEyeOffset[view];
}

Math::Mat4 RenderSceneDataRd::GetViewProjection(std::uint32_t view) const {
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(view, viewCount, Math::Mat4(1.0f));

    Math::Mat4 correction = DepthCorrection(flipY);
    AddJitterOffset(correction, taaJitter);

    return correction * viewProjection[view];
}

BufferId RenderSceneDataRd::CreateUniformBuffer(RenderingDevice &device) {
    return device.UniformBufferCreate(sizeof(UboData));
}

// Godot's update_ubo comes here with the scene renderer, step 6 (D117).

BufferId RenderSceneDataRd::GetUniformBuffer() const { return m_UniformBuffer; }

} // namespace Runic::Renderer::Detail
