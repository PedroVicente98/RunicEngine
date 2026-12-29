/**************************************************************************/
/*  render_scene_buffers_rd.cpp                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.cpp; rewritten in Runic types.

// Godot's RenderSceneBuffersRD, as far as part 4 brings it: the nearest MSAA mode a device supports. The rest of the
// file comes with part 7 (RenderSceneBuffersRd.hpp).

#include "Storage/RenderSceneBuffersRd.hpp"

#include "Log.hpp"

namespace Runic::Renderer::Detail {

RSE::ViewportMSAA RenderSceneBuffersRd::GetNearestSupportedMsaa(RenderingDevice &device, RSE::ViewportMSAA msaa,
                                                                DataFormat format, std::uint32_t usageBits) {
    if (msaa == RSE::VIEWPORT_MSAA_DISABLED) {
        return msaa;
    }

    TextureFormat tf;
    tf.format = format;
    tf.usageBits = usageBits;
    tf.samples = MsaaToSamples(msaa);
    TextureSamples samples = device.TextureGetNearestSupportedSamples(tf);
    // Godot's print_verbose, which prints when the verbose output is on: the debug level here.
    if (samples != tf.samples) {
        RUNIC_LOG_DEBUG("RUNIC: render scene buffers: MSAA {}x is not supported by the current hardware. Falling back "
                        "to {}x.",
                        1 << int(tf.samples), 1 << int(samples));
    }
    return SamplesToMsaa(samples);
}

} // namespace Runic::Renderer::Detail
