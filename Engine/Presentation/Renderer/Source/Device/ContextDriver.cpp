/**************************************************************************/
/*  rendering_context_driver.cpp                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_context_driver.cpp; rewritten in Runic types.

#include "Device/ContextDriver.hpp"

#include <format>

namespace Runic::Renderer::Detail {

namespace {
constexpr float kSdrMaxLinearValue = 1.0f; // SDR
constexpr float kNoLuminance = 0.0f;
constexpr double kBytesPerMegabyte = 1024.0 * 1024.0;
constexpr const char *kTrackingUnsupported = "Tracking Unsupported by API";
constexpr std::uint64_t kNothingTracked = 0;
} // namespace

ContextDriver::~ContextDriver() = default;

SurfaceId ContextDriver::SurfaceGetFromWindow(WindowId window) const {
    const auto it = m_WindowSurfaceMap.find(window);
    if (it != m_WindowSurfaceMap.end()) {
        return it->second;
    } else {
        return SurfaceId();
    }
}

Core::Result<void> ContextDriver::WindowCreate(WindowId window, const void *platformData) {
    const SurfaceId surface = SurfaceCreate(platformData);
    if (surface) {
        m_WindowSurfaceMap[window] = surface;
        return {};
    } else {
        return Core::Fail(std::format("could not create the surface of window {}", window));
    }
}

void ContextDriver::WindowSetSize(WindowId window, std::uint32_t width, std::uint32_t height) {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        SurfaceSetSize(surface, width, height);
    }
}

void ContextDriver::WindowSetVsyncMode(WindowId window, VSyncMode vsyncMode) {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        SurfaceSetVsyncMode(surface, vsyncMode);
    }
}

VSyncMode ContextDriver::WindowGetVsyncMode(WindowId window) const {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        return SurfaceGetVsyncMode(surface);
    } else {
        return VSyncMode::Disabled;
    }
}

void ContextDriver::WindowSetHdrOutputEnabled(WindowId window, bool enabled) {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        SurfaceSetHdrOutputEnabled(surface, enabled);
    }
}

bool ContextDriver::WindowGetHdrOutputEnabled(WindowId window) const {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        return SurfaceGetHdrOutputEnabled(surface);
    } else {
        return false;
    }
}

void ContextDriver::WindowSetHdrOutputReferenceLuminance(WindowId window, float referenceLuminance) {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        SurfaceSetHdrOutputReferenceLuminance(surface, referenceLuminance);
    }
}

float ContextDriver::WindowGetHdrOutputReferenceLuminance(WindowId window) const {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        return SurfaceGetHdrOutputReferenceLuminance(surface);
    } else {
        return kNoLuminance;
    }
}

void ContextDriver::WindowSetHdrOutputMaxLuminance(WindowId window, float maxLuminance) {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        SurfaceSetHdrOutputMaxLuminance(surface, maxLuminance);
    }
}

float ContextDriver::WindowGetHdrOutputMaxLuminance(WindowId window) const {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        return SurfaceGetHdrOutputMaxLuminance(surface);
    } else {
        return kNoLuminance;
    }
}

void ContextDriver::WindowSetHdrOutputLinearLuminanceScale(WindowId window, float linearLuminanceScale) {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        SurfaceSetHdrOutputLinearLuminanceScale(surface, linearLuminanceScale);
    }
}

float ContextDriver::WindowGetHdrOutputLinearLuminanceScale(WindowId window) const {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        return SurfaceGetHdrOutputLinearLuminanceScale(surface);
    } else {
        return kNoLuminance;
    }
}

float ContextDriver::WindowGetOutputMaxLinearValue(WindowId window) const {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        if (SurfaceGetHdrOutputEnabled(surface)) {
            return SurfaceGetHdrOutputMaxValue(surface);
        }
    }
    return kSdrMaxLinearValue;
}

void ContextDriver::WindowDestroy(WindowId window) {
    const SurfaceId surface = SurfaceGetFromWindow(window);
    if (surface) {
        SurfaceDestroy(surface);
    }
    m_WindowSurfaceMap.erase(window);
}

std::string ContextDriver::GetDriverAndDeviceMemoryReport() const {
    std::string report;
    const auto numTrackedObjTypes = static_cast<std::uint32_t>(GetTrackedObjectTypeCount());

    report += "=== Driver Memory Report ===";
    report += "\nLaunch with extra GPU memory tracking and a development build for this functionality to work.";
    report += "\nDevice memory may be unavailable if the API does not support it"
              "(e.g. VK_EXT_device_memory_report is unsupported).";
    report += "\n";
    report += "\nTotal Driver Memory:";
    report += std::format("{}", double(GetDriverTotalMemory()) / kBytesPerMegabyte);
    report += " MB";
    report += "\nTotal Driver Num Allocations: ";
    report += std::format("{}", GetDriverAllocationCount());
    report += "\nTotal Device Memory:";
    report += std::format("{}", double(GetDeviceTotalMemory()) / kBytesPerMegabyte);
    report += " MB";
    report += "\nTotal Device Num Allocations: ";
    report += std::format("{}", GetDeviceAllocationCount());
    report += "\n\nMemory use by object type (CSV format):";
    report += "\n\nCategory; Driver memory in MB; Driver Allocation Count; "
              "Device memory in MB; Device Allocation Count";

    for (std::uint32_t i = 0u; i < numTrackedObjTypes; ++i) {
        report += "\n";
        report += GetTrackedObjectName(i);
        report += ";";
        report += std::format("{}", double(GetDriverMemoryByObjectType(i)) / kBytesPerMegabyte);
        report += ";";
        report += std::format("{}", GetDriverAllocsByObjectType(i));
        report += ";";
        report += std::format("{}", double(GetDeviceMemoryByObjectType(i)) / kBytesPerMegabyte);
        report += ";";
        report += std::format("{}", GetDeviceAllocsByObjectType(i));
    }

    return report;
}

const char *ContextDriver::GetTrackedObjectName(std::uint32_t) const { return kTrackingUnsupported; }

std::uint64_t ContextDriver::GetTrackedObjectTypeCount() const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDriverTotalMemory() const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDriverAllocationCount() const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDriverMemoryByObjectType(std::uint32_t) const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDriverAllocsByObjectType(std::uint32_t) const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDeviceTotalMemory() const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDeviceAllocationCount() const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDeviceMemoryByObjectType(std::uint32_t) const { return kNothingTracked; }

std::uint64_t ContextDriver::GetDeviceAllocsByObjectType(std::uint32_t) const { return kNothingTracked; }

} // namespace Runic::Renderer::Detail
