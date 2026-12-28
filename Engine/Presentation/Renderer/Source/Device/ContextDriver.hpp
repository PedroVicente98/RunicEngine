#pragma once
/**************************************************************************/
/*  rendering_context_driver.h                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_context_driver.h; rewritten in Runic types.

// The context under the render device (Godot's RenderingContextDriver): the graphics API's instance, the devices it
// lists and the surfaces it presents to, with each window's surface. The Vulkan context
// (Source/Drivers/Vulkan/VulkanContext.hpp) implements it.

#include "Device/DeviceDriver.hpp"
#include "RenderDevice.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

namespace Runic::Renderer::Detail {

class DeviceDriver;

// A window, as the display names it (Godot's DisplayServerEnums::WindowID).
using WindowId = std::int32_t;

// How a surface presents (Godot's DisplayServerEnums::VSyncMode, in its order).
enum class VSyncMode : std::uint8_t { Disabled, Enabled, Adaptive, Mailbox };

class ContextDriver {
  private:
    std::unordered_map<WindowId, SurfaceId> m_WindowSurfaceMap;

  public:
    SurfaceId SurfaceGetFromWindow(WindowId window) const;
    // The window's surface comes from the platform (platformData: the Vulkan surface a window made).
    Core::Result<void> WindowCreate(WindowId window, const void *platformData);
    void WindowSetSize(WindowId window, std::uint32_t width, std::uint32_t height);
    void WindowSetVsyncMode(WindowId window, VSyncMode vsyncMode);
    VSyncMode WindowGetVsyncMode(WindowId window) const;
    void WindowSetHdrOutputEnabled(WindowId window, bool enabled);
    bool WindowGetHdrOutputEnabled(WindowId window) const;
    void WindowSetHdrOutputReferenceLuminance(WindowId window, float referenceLuminance);
    float WindowGetHdrOutputReferenceLuminance(WindowId window) const;
    void WindowSetHdrOutputMaxLuminance(WindowId window, float maxLuminance);
    float WindowGetHdrOutputMaxLuminance(WindowId window) const;
    void WindowSetHdrOutputLinearLuminanceScale(WindowId window, float linearLuminanceScale);
    float WindowGetHdrOutputLinearLuminanceScale(WindowId window) const;
    float WindowGetOutputMaxLinearValue(WindowId window) const;
    void WindowDestroy(WindowId window);

    // A device's vendor, as the API reports it (Godot's Vendor: not an enum, since drivers report any value).
    struct Vendor {
        static constexpr std::uint32_t kUnknown = 0x0;
        static constexpr std::uint32_t kAmd = 0x1002;
        static constexpr std::uint32_t kImgtec = 0x1010;
        static constexpr std::uint32_t kApple = 0x106B;
        static constexpr std::uint32_t kNvidia = 0x10DE;
        static constexpr std::uint32_t kArm = 0x13B5;
        static constexpr std::uint32_t kMicrosoft = 0x1414;
        static constexpr std::uint32_t kQualcomm = 0x5143;
        static constexpr std::uint32_t kIntel = 0x8086;
    };

    // Godot's Device: one GPU the context lists. Its type is RenderDevice.hpp's DeviceKind (Godot's DeviceType).
    struct Device {
        std::string name = "Unknown";
        std::uint32_t vendor = Vendor::kUnknown;
        DeviceKind type = DeviceKind::Other;
    };

    virtual ~ContextDriver();
    virtual Core::Result<void> Initialize() = 0;
    virtual const Device &DeviceGet(std::uint32_t deviceIndex) const = 0;
    virtual std::uint32_t DeviceGetCount() const = 0;
    virtual bool DeviceSupportsPresent(std::uint32_t deviceIndex, SurfaceId surface) const = 0;
    virtual std::unique_ptr<DeviceDriver> DriverCreate() = 0;
    virtual SurfaceId SurfaceCreate(const void *platformData) = 0;
    virtual void SurfaceSetSize(SurfaceId surface, std::uint32_t width, std::uint32_t height) = 0;
    virtual void SurfaceSetVsyncMode(SurfaceId surface, VSyncMode vsyncMode) = 0;
    virtual VSyncMode SurfaceGetVsyncMode(SurfaceId surface) const = 0;
    virtual void SurfaceSetHdrOutputEnabled(SurfaceId surface, bool enabled) = 0;
    virtual bool SurfaceGetHdrOutputEnabled(SurfaceId surface) const = 0;
    virtual void SurfaceSetHdrOutputReferenceLuminance(SurfaceId surface, float referenceLuminance) = 0;
    virtual float SurfaceGetHdrOutputReferenceLuminance(SurfaceId surface) const = 0;
    virtual void SurfaceSetHdrOutputMaxLuminance(SurfaceId surface, float maxLuminance) = 0;
    virtual float SurfaceGetHdrOutputMaxLuminance(SurfaceId surface) const = 0;
    virtual void SurfaceSetHdrOutputLinearLuminanceScale(SurfaceId surface, float linearLuminanceScale) = 0;
    virtual float SurfaceGetHdrOutputLinearLuminanceScale(SurfaceId surface) const = 0;
    virtual float SurfaceGetHdrOutputMaxValue(SurfaceId surface) const = 0;
    virtual std::uint32_t SurfaceGetWidth(SurfaceId surface) const = 0;
    virtual std::uint32_t SurfaceGetHeight(SurfaceId surface) const = 0;
    virtual void SurfaceSetNeedsResize(SurfaceId surface, bool needsResize) = 0;
    virtual bool SurfaceGetNeedsResize(SurfaceId surface) const = 0;
    virtual void SurfaceDestroy(SurfaceId surface) = 0;
    virtual bool IsDebugUtilsEnabled() const = 0;

    // Godot's memory report: the driver's (host) and the device's memory, total and by object type, when the
    // context tracks them (Godot's VK_TRACK_*_MEMORY); 0 otherwise.
    std::string GetDriverAndDeviceMemoryReport() const;
    virtual const char *GetTrackedObjectName(std::uint32_t typeIndex) const;
    virtual std::uint64_t GetTrackedObjectTypeCount() const;
    virtual std::uint64_t GetDriverTotalMemory() const;
    virtual std::uint64_t GetDriverAllocationCount() const;
    virtual std::uint64_t GetDriverMemoryByObjectType(std::uint32_t type) const;
    virtual std::uint64_t GetDriverAllocsByObjectType(std::uint32_t type) const;
    virtual std::uint64_t GetDeviceTotalMemory() const;
    virtual std::uint64_t GetDeviceAllocationCount() const;
    virtual std::uint64_t GetDeviceMemoryByObjectType(std::uint32_t type) const;
    virtual std::uint64_t GetDeviceAllocsByObjectType(std::uint32_t type) const;
};

} // namespace Runic::Renderer::Detail
