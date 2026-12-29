#pragma once

/**************************************************************************/
/*  render_scene_buffers_rd.h                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h; rewritten in Runic types.

// Godot's RenderSceneBuffersRD: a viewport's render buffers. Its file comes whole with REN-6 checkpoint 1, step 5,
// part 7; part 4 brings forward its MSAA helpers, which the texture storage's render targets call. Godot's static
// functions read the device's singleton: here they are given the device. Contract: ARCHITECTURE.md.

#include "Assert.hpp"
#include "Device/RenderingDevice.hpp"
#include "RenderingServerEnums.hpp"

#include <cstdint>

namespace Runic::Renderer::Detail {

class RenderSceneBuffersRd {
  public:
    static TextureSamples MsaaToSamples(RSE::ViewportMSAA msaa) {
        switch (msaa) {
        case RSE::VIEWPORT_MSAA_DISABLED:
            return TextureSamples::Samples1;
        case RSE::VIEWPORT_MSAA_2X:
            return TextureSamples::Samples2;
        case RSE::VIEWPORT_MSAA_4X:
            return TextureSamples::Samples4;
        case RSE::VIEWPORT_MSAA_8X:
            return TextureSamples::Samples8;
        default:
            RUNIC_ASSERT(false && "Unknown MSAA option.");
            return TextureSamples::Samples1;
        }
    }

    static RSE::ViewportMSAA SamplesToMsaa(TextureSamples samples) {
        switch (samples) {
        case TextureSamples::Samples1:
            return RSE::VIEWPORT_MSAA_DISABLED;
        case TextureSamples::Samples2:
            return RSE::VIEWPORT_MSAA_2X;
        case TextureSamples::Samples4:
            return RSE::VIEWPORT_MSAA_4X;
        case TextureSamples::Samples8:
            return RSE::VIEWPORT_MSAA_8X;
        default:
            RUNIC_ASSERT(false && "Unknown sample count.");
            return RSE::VIEWPORT_MSAA_DISABLED;
        }
    }

    static RSE::ViewportMSAA GetNearestSupportedMsaa(RenderingDevice &device, RSE::ViewportMSAA msaa, DataFormat format,
                                                     std::uint32_t usageBits);
};

} // namespace Runic::Renderer::Detail
