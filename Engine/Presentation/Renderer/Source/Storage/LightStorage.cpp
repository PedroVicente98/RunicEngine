/**************************************************************************/
/*  light_storage.cpp                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/light_storage.cpp; rewritten in Runic types.
#include "Storage/LightStorage.hpp"

#include "Device/RenderingDevice.hpp"

namespace Runic::Renderer::Detail {

DataFormat LightStorage::GetReflectionProbeColorFormat(DataFormat renderBuffersPreferredColorFormat) {
    return renderBuffersPreferredColorFormat;
}

std::uint32_t LightStorage::GetReflectionProbeColorUsageBits(bool storage) {
    return TextureUsageBits(TextureUsage::ColorAttachment | TextureUsage::Sampling |
                            (storage ? TextureUsage::Storage : TextureUsage::None));
}

DataFormat LightStorage::GetReflectionProbeDepthFormat(RenderingDevice &device) {
    return device.TextureIsFormatSupportedForUsage(DataFormat::D32Sfloat, TextureUsage::DepthStencilAttachment)
               ? DataFormat::D32Sfloat
               : DataFormat::X8D24UnormPack32;
}

std::uint32_t LightStorage::GetReflectionProbeDepthUsageBits() {
    return TextureUsageBits(TextureUsage::DepthStencilAttachment | TextureUsage::Sampling);
}

DataFormat LightStorage::GetShadowAtlasDepthFormat(bool use16Bits) {
    return use16Bits ? DataFormat::D16Unorm : DataFormat::D32Sfloat;
}

std::uint32_t LightStorage::GetShadowAtlasDepthUsageBits() {
    return TextureUsageBits(TextureUsage::Sampling | TextureUsage::DepthStencilAttachment);
}

DataFormat LightStorage::GetCubemapDepthFormat(RenderingDevice &device) {
    return device.TextureIsFormatSupportedForUsage(DataFormat::D32Sfloat, TextureUsage::DepthStencilAttachment)
               ? DataFormat::D32Sfloat
               : DataFormat::X8D24UnormPack32;
}

std::uint32_t LightStorage::GetCubemapDepthUsageBits() {
    return TextureUsageBits(TextureUsage::DepthStencilAttachment | TextureUsage::Sampling);
}

} // namespace Runic::Renderer::Detail
