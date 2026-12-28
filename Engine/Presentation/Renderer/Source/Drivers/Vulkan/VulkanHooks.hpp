#pragma once
/**************************************************************************/
/*  vulkan_hooks.h                                                        */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/vulkan_hooks.h, drivers/vulkan/vulkan_hooks.cpp; rewritten in Runic types.

// Hooks an outside runtime (an XR runtime, in Godot) installs to make the Vulkan instance and device itself and to
// pick the GPU. The first hook made is the one the context and the driver call; none is installed by default.

#include "Math.hpp"

#include <volk.h>

#include <vector>

namespace Runic::Renderer::Detail {

class VulkanHooks {
  private:
    static VulkanHooks *s_Singleton;

  public:
    VulkanHooks();
    virtual ~VulkanHooks();
    VulkanHooks(const VulkanHooks &) = delete;
    VulkanHooks &operator=(const VulkanHooks &) = delete;
    virtual bool CreateVulkanInstance(const VkInstanceCreateInfo *vulkanCreateInfo, VkInstance *instance) = 0;
    virtual bool GetPhysicalDevice(VkPhysicalDevice *device) = 0;
    virtual bool CreateVulkanDevice(const VkDeviceCreateInfo *deviceCreateInfo, VkDevice *device) = 0;
    virtual void SetDirectQueueFamilyAndIndex(std::uint32_t queueFamilyIndex, std::uint32_t queueIndex) = 0;
    virtual bool UseFragmentDensityOffsets() = 0;
    virtual void GetFragmentDensityOffsets(std::vector<VkOffset2D> &offsets, const Math::IVec2 &granularity) = 0;
    virtual bool UseSubsampledImages() = 0;
    static VulkanHooks *GetSingleton() { return s_Singleton; }
};

} // namespace Runic::Renderer::Detail
