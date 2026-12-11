#pragma once
/**************************************************************************/
/*  rendering_context_driver_vulkan.h                                     */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), drivers/vulkan/rendering_context_driver_vulkan.h; rewritten in Runic types.

// The Vulkan context: the loader (through volk), the instance with its layers and extensions, the
// debug messenger that counts what the validation layer reports, the list of GPUs and the surfaces
// the device presents to. One context per render device.

#include "Device/DeviceDriver.hpp"
#include "RenderDevice.hpp"

#include <volk.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

// A Vulkan structure with its type set and every other member zero (VkFooInfo{sType} leaves the
// rest to aggregate defaults, which -Wmissing-field-initializers reports).
template <class T> T VulkanStruct(VkStructureType type) {
    T value{};
    value.sType = type;
    return value;
}

struct VulkanContextSpec {
    std::string applicationName;
    Validation validation = Validation::Off;
    std::vector<const char *> surfaceExtensions; // from the window (Source/Boundary/), may be empty
};

struct VulkanGpu {
    VkPhysicalDevice handle = VK_NULL_HANDLE;
    std::string name;
    DeviceKind kind = DeviceKind::Other;
    std::uint32_t apiVersion = 0;
};

class VulkanContext {
  public:
    static Core::Result<std::unique_ptr<VulkanContext>> Create(const VulkanContextSpec &spec);
    ~VulkanContext();
    VulkanContext(const VulkanContext &) = delete;
    VulkanContext &operator=(const VulkanContext &) = delete;

    VkInstance Instance() const { return m_Instance; }
    bool ValidationEnabled() const { return m_ValidationEnabled; }
    bool DebugUtilsEnabled() const { return m_DebugUtilsEnabled; }
    // True when the instance has a window's surface extensions (devices then enable swapchains).
    bool SurfacesEnabled() const { return m_SurfacesEnabled; }
    const std::vector<VulkanGpu> &Gpus() const { return m_Gpus; }
    ValidationReport Report() const { return m_Report; }

    // Surfaces: the device adopts the surface the window made and destroys it with the instance's
    // function. The size is the window's drawable size, kept by the device at each PrepareScreen.
    SurfaceId SurfaceAdopt(VkSurfaceKHR surface, Extent size);
    VkSurfaceKHR SurfaceHandle(SurfaceId surface) const;
    Extent SurfaceSize(SurfaceId surface) const;
    void SurfaceSetSize(SurfaceId surface, Extent size);
    bool SurfaceNeedsResize(SurfaceId surface) const;
    void SurfaceSetNeedsResize(SurfaceId surface, bool needsResize);
    void SurfaceDestroy(SurfaceId surface);

  private:
    VulkanContext() = default;
    Core::Result<void> Initialize(const VulkanContextSpec &spec);
    static VKAPI_ATTR VkBool32 VKAPI_CALL DebugMessengerCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
        const VkDebugUtilsMessengerCallbackDataEXT *data, void *user);

    struct Surface {
        VkSurfaceKHR handle = VK_NULL_HANDLE;
        Extent size;
        bool needsResize = false;
    };

    VkInstance m_Instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_Messenger = VK_NULL_HANDLE;
    bool m_ValidationEnabled = false;
    bool m_DebugUtilsEnabled = false;
    bool m_SurfacesEnabled = false;
    std::vector<VulkanGpu> m_Gpus;
    ValidationReport m_Report;
};

} // namespace Runic::Renderer::Detail
