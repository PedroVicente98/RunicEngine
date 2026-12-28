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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_context_driver_vulkan.h and drivers/vulkan/godot_vulkan.h; rewritten in Runic types.

// The Vulkan context (Godot's RenderingContextDriverVulkan): the loader through volk (godot_vulkan.h's USE_VOLK), the
// instance with its layers and extensions, the debug messenger or report, the GPUs and their queue families, the
// surfaces, and the driver and device memory tracking. Runic's additions: the window's surface extensions come in the
// spec (Godot's platform subclasses name one), validation may be required, the validation layer's synchronization
// checks are turned on when it offers the setting, and what it reports is counted (ValidationReport).

#include "Device/ContextDriver.hpp"
#include "RenderDevice.hpp"

#include <volk.h>

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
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
    // Godot's --extra-gpu-memory-tracking: the driver's host allocations and the device's memory are counted.
    bool extraGpuMemoryTracking = false;
    // Godot's --gpu-abort: an error the validation layer reports stops the process.
    bool abortOnGpuErrors = false;
    // Godot's --generate-spirv-debug-info: shaders keep their debug information (and are not optimized).
    bool generateSpirvDebugInfo = false;
    // Godot's --accurate-breadcrumbs: a full barrier before each breadcrumb, so that the last one found after a lost
    // device is the command that lost it.
    bool accurateBreadcrumbs = false;
};

class VulkanContext : public ContextDriver {
  public:
    struct Functions {
        // Physical device.
        PFN_vkGetPhysicalDeviceFeatures2 GetPhysicalDeviceFeatures2 = nullptr;
        PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2 = nullptr;

        // Device.
        PFN_vkGetDeviceProcAddr GetDeviceProcAddr = nullptr;

        // Surfaces.
        PFN_vkGetPhysicalDeviceSurfaceSupportKHR GetPhysicalDeviceSurfaceSupportKHR = nullptr;
        PFN_vkGetPhysicalDeviceSurfaceFormatsKHR GetPhysicalDeviceSurfaceFormatsKHR = nullptr;
        PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR GetPhysicalDeviceSurfaceCapabilitiesKHR = nullptr;
        PFN_vkGetPhysicalDeviceSurfacePresentModesKHR GetPhysicalDeviceSurfacePresentModesKHR = nullptr;

        // Debug utils.
        PFN_vkCreateDebugUtilsMessengerEXT CreateDebugUtilsMessengerEXT = nullptr;
        PFN_vkDestroyDebugUtilsMessengerEXT DestroyDebugUtilsMessengerEXT = nullptr;
        PFN_vkCmdBeginDebugUtilsLabelEXT CmdBeginDebugUtilsLabelEXT = nullptr;
        PFN_vkCmdEndDebugUtilsLabelEXT CmdEndDebugUtilsLabelEXT = nullptr;
        PFN_vkSetDebugUtilsObjectNameEXT SetDebugUtilsObjectNameEXT = nullptr;

        bool DebugUtilFunctionsAvailable() const {
            return CreateDebugUtilsMessengerEXT != nullptr && DestroyDebugUtilsMessengerEXT != nullptr &&
                   CmdBeginDebugUtilsLabelEXT != nullptr && CmdEndDebugUtilsLabelEXT != nullptr &&
                   SetDebugUtilsObjectNameEXT != nullptr;
        }

        // Debug report.
        PFN_vkCreateDebugReportCallbackEXT CreateDebugReportCallbackEXT = nullptr;
        PFN_vkDebugReportMessageEXT DebugReportMessageEXT = nullptr;
        PFN_vkDestroyDebugReportCallbackEXT DestroyDebugReportCallbackEXT = nullptr;

        // Debug marker extensions.
        PFN_vkCmdDebugMarkerBeginEXT CmdDebugMarkerBeginEXT = nullptr;
        PFN_vkCmdDebugMarkerEndEXT CmdDebugMarkerEndEXT = nullptr;
        PFN_vkCmdDebugMarkerInsertEXT CmdDebugMarkerInsertEXT = nullptr;
        PFN_vkDebugMarkerSetObjectNameEXT DebugMarkerSetObjectNameEXT = nullptr;

        bool DebugReportFunctionsAvailable() const {
            return CreateDebugReportCallbackEXT != nullptr && DebugReportMessageEXT != nullptr &&
                   DestroyDebugReportCallbackEXT != nullptr;
        }
    };

  private:
    struct DeviceQueueFamilies {
        std::vector<VkQueueFamilyProperties> properties;
    };

    VulkanContextSpec m_Spec;
    VkInstance m_Instance = VK_NULL_HANDLE;
    std::uint32_t m_InstanceApiVersion = VK_API_VERSION_1_0;
    std::unordered_map<std::string, bool> m_RequestedInstanceExtensions;
    std::set<std::string> m_EnabledInstanceExtensionNames;
    std::vector<Device> m_DriverDevices;
    std::vector<VkPhysicalDevice> m_PhysicalDevices;
    std::vector<DeviceQueueFamilies> m_DeviceQueueFamilies;
    VkDebugUtilsMessengerEXT m_DebugMessenger = VK_NULL_HANDLE;
    VkDebugReportCallbackEXT m_DebugReport = VK_NULL_HANDLE;
    Functions m_Functions;
    bool m_ValidationEnabled = false; // Runic: the validation layer was found and enabled
    ValidationReport m_Report;        // Runic: what the validation layer reported

    Core::Result<void> InitializeVulkanVersion();
    void RegisterRequestedInstanceExtension(const std::string &extensionName, bool required);
    Core::Result<void> InitializeInstanceExtensions();
    Core::Result<void> InitializeInstance();
    Core::Result<void> InitializeDevices();

    // Static callbacks.
    static VKAPI_ATTR VkBool32 VKAPI_CALL DebugMessengerCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity, VkDebugUtilsMessageTypeFlagsEXT messageType,
        const VkDebugUtilsMessengerCallbackDataEXT *callbackData, void *userData);
    static VKAPI_ATTR VkBool32 VKAPI_CALL DebugReportCallback(VkDebugReportFlagsEXT flags,
                                                              VkDebugReportObjectTypeEXT objectType,
                                                              std::uint64_t object, std::size_t location,
                                                              std::int32_t messageCode, const char *layerPrefix,
                                                              const char *message, void *userData);

  protected:
    Core::Result<void> FindValidationLayers(std::vector<const char *> &layerNames) const;

    // Godot's _get_platform_surface_extension: here, the window's extensions from the spec.
    virtual const std::vector<const char *> &GetPlatformSurfaceExtensions() const { return m_Spec.surfaceExtensions; }
    virtual bool UseValidationLayers() const;
    virtual Core::Result<void> CreateVulkanInstance(const VkInstanceCreateInfo *createInfo, VkInstance *instance);

  public:
    Core::Result<void> Initialize() override;
    const Device &DeviceGet(std::uint32_t deviceIndex) const override;
    std::uint32_t DeviceGetCount() const override;
    bool DeviceSupportsPresent(std::uint32_t deviceIndex, SurfaceId surface) const override;
    std::unique_ptr<DeviceDriver> DriverCreate() override;
    // platformData: a pointer to the VkSurfaceKHR the window made, which the context then owns.
    SurfaceId SurfaceCreate(const void *platformData) override;
    void SurfaceSetSize(SurfaceId surface, std::uint32_t width, std::uint32_t height) override;
    void SurfaceSetVsyncMode(SurfaceId surface, VSyncMode vsyncMode) override;
    VSyncMode SurfaceGetVsyncMode(SurfaceId surface) const override;
    void SurfaceSetHdrOutputEnabled(SurfaceId surface, bool enabled) override;
    bool SurfaceGetHdrOutputEnabled(SurfaceId surface) const override;
    void SurfaceSetHdrOutputReferenceLuminance(SurfaceId surface, float referenceLuminance) override;
    float SurfaceGetHdrOutputReferenceLuminance(SurfaceId surface) const override;
    void SurfaceSetHdrOutputMaxLuminance(SurfaceId surface, float maxLuminance) override;
    float SurfaceGetHdrOutputMaxLuminance(SurfaceId surface) const override;
    void SurfaceSetHdrOutputLinearLuminanceScale(SurfaceId surface, float linearLuminanceScale) override;
    float SurfaceGetHdrOutputLinearLuminanceScale(SurfaceId surface) const override;
    float SurfaceGetHdrOutputMaxValue(SurfaceId surface) const override;
    std::uint32_t SurfaceGetWidth(SurfaceId surface) const override;
    std::uint32_t SurfaceGetHeight(SurfaceId surface) const override;
    void SurfaceSetNeedsResize(SurfaceId surface, bool needsResize) override;
    bool SurfaceGetNeedsResize(SurfaceId surface) const override;
    void SurfaceDestroy(SurfaceId surface) override;
    bool IsDebugUtilsEnabled() const override;
    virtual bool IsColorspaceExternallyManaged() const { return false; }
    bool IsColorspaceSupported() const;

    // Runic: the validation layer is on; what it reported since the context was made.
    bool ValidationEnabled() const { return m_ValidationEnabled; }
    ValidationReport Report() const { return m_Report; }
    // Runic: the instance has the window's surface extensions (devices then enable swap chains).
    bool SurfacesEnabled() const { return !m_Spec.surfaceExtensions.empty(); }
    bool ExtraGpuMemoryTrackingEnabled() const { return m_Spec.extraGpuMemoryTracking; }
    bool GenerateSpirvDebugInfoEnabled() const { return m_Spec.generateSpirvDebugInfo; }
    bool AccurateBreadcrumbsEnabled() const { return m_Spec.accurateBreadcrumbs; }

    // Vulkan-only methods.
    // BT.2408 recommends 203 nits for HDR reference white, rounded to 200 as a more pleasant player-facing value.
    static constexpr float kDefaultHdrReferenceLuminance = 200.0f;
    static constexpr float kDefaultHdrMaxLuminance = 1000.0f;
    static constexpr float kDefaultHdrLinearLuminanceScale = 100.0f;
    struct Surface {
        VkSurfaceKHR vkSurface = VK_NULL_HANDLE;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        VSyncMode vsyncMode = VSyncMode::Enabled;
        bool needsResize = false;
        bool hdrOutput = false;
        float hdrReferenceLuminance = kDefaultHdrReferenceLuminance;
        float hdrMaxLuminance = kDefaultHdrMaxLuminance;
        float hdrLinearLuminanceScale = kDefaultHdrLinearLuminanceScale;
    };

    VkInstance InstanceGet() const;
    VkPhysicalDevice PhysicalDeviceGet(std::uint32_t deviceIndex) const;
    std::uint32_t QueueFamilyGetCount(std::uint32_t deviceIndex) const;
    VkQueueFamilyProperties QueueFamilyGet(std::uint32_t deviceIndex, std::uint32_t queueFamilyIndex) const;
    bool QueueFamilySupportsPresent(VkPhysicalDevice physicalDevice, std::uint32_t queueFamilyIndex,
                                    SurfaceId surface) const;
    const Functions &FunctionsGet() const;

    // The host allocation callbacks of an object type: nullptr unless extra GPU memory tracking is on.
    static VkAllocationCallbacks *GetAllocationCallbacks(VkObjectType type);

    // The object types the memory tracking counts: Vulkan's core types up to the command pool, then these.
    enum VkTrackedObjectType : std::uint32_t {
        kVkTrackedObjectDescriptorUpdateTemplateKhr = VK_OBJECT_TYPE_COMMAND_POOL + 1,
        kVkTrackedObjectTypeSurface,
        kVkTrackedObjectTypeSwapchain,
        kVkTrackedObjectTypeDebugUtilsMessengerExt,
        kVkTrackedObjectTypeDebugReportCallbackExt,
        kVkTrackedObjectTypeAccelerationStructure,
        kVkTrackedObjectTypeVma,
        kVkTrackedObjectTypeCount
    };

    enum VkTrackedSystemAllocationScope : std::uint32_t {
        kVkTrackedSystemAllocationScopeCount = VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE + 1
    };

    const char *GetTrackedObjectName(std::uint32_t typeIndex) const override;
    std::uint64_t GetTrackedObjectTypeCount() const override;
    std::uint64_t GetDriverTotalMemory() const override;
    std::uint64_t GetDriverAllocationCount() const override;
    std::uint64_t GetDriverMemoryByObjectType(std::uint32_t type) const override;
    std::uint64_t GetDriverAllocsByObjectType(std::uint32_t type) const override;
    std::uint64_t GetDeviceTotalMemory() const override;
    std::uint64_t GetDeviceAllocationCount() const override;
    std::uint64_t GetDeviceMemoryByObjectType(std::uint32_t type) const override;
    std::uint64_t GetDeviceAllocsByObjectType(std::uint32_t type) const override;
    static VKAPI_ATTR void VKAPI_CALL MemoryReportCallback(const VkDeviceMemoryReportCallbackDataEXT *callbackData,
                                                           void *userData);

    explicit VulkanContext(VulkanContextSpec spec);
    ~VulkanContext() override;
    VulkanContext(const VulkanContext &) = delete;
    VulkanContext &operator=(const VulkanContext &) = delete;
};

} // namespace Runic::Renderer::Detail
