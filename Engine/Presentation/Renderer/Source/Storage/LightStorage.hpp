#pragma once
/**************************************************************************/
/*  light_storage.h                                                       */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/light_storage.h; rewritten in Runic types.
// Godot's light storage (RendererRD::LightStorage), in parts: its static format functions come with REN-6 checkpoint 1,
// step 6, part 3, where the forward renderer's pipeline compilation names the framebuffer formats of the passes that
// draw into the light storage's textures (the reflection probes, the shadow cubemaps and the shadow atlas, D128); the
// lights, their instances, the reflection probes, the lightmaps and the atlases come with REN-6 checkpoint 3, which
// ports the rest of the file. Godot reads the device and the scene renderer through their singletons; here the device
// is an argument, as the render scene buffers' format functions take it, and the scene renderer's preferred color
// format is too (no singletons, D89). Contract: ARCHITECTURE.md.

#include "RenderDevice.hpp"

#include <cstdint>

namespace Runic::Renderer::Detail {

class RenderingDevice;

class LightStorage {
  public:
    /* REFLECTION PROBE */

    // get_reflection_probe_color_format: the scene renderer's preferred color format.
    static DataFormat GetReflectionProbeColorFormat(DataFormat renderBuffersPreferredColorFormat);
    static std::uint32_t GetReflectionProbeColorUsageBits(bool storage);
    static DataFormat GetReflectionProbeDepthFormat(RenderingDevice &device);
    static std::uint32_t GetReflectionProbeDepthUsageBits();

    /* SHADOW ATLAS API */

    static DataFormat GetShadowAtlasDepthFormat(bool use16Bits);
    static std::uint32_t GetShadowAtlasDepthUsageBits();

    /* SHADOW CUBEMAPS */

    static DataFormat GetCubemapDepthFormat(RenderingDevice &device);
    static std::uint32_t GetCubemapDepthUsageBits();
};

} // namespace Runic::Renderer::Detail
