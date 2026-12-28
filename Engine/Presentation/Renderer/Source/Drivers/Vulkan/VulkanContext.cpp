/**************************************************************************/
/*  rendering_context_driver_vulkan.cpp                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_context_driver_vulkan.cpp; rewritten in Runic types.

#include "Drivers/Vulkan/VulkanContext.hpp"

#include "Assert.hpp"
#include "Drivers/Vulkan/VulkanDriver.hpp"
#include "Drivers/Vulkan/VulkanHooks.hpp"
#include "Log.hpp"

#include <vulkan/vk_enum_string_helper.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <format>
#include <initializer_list>
#include <mutex>
#include <new>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

using Tracked = VulkanContext::VkTrackedObjectType;
constexpr std::uint32_t kTrackedTypes = VulkanContext::kVkTrackedObjectTypeCount;
constexpr std::uint32_t kTrackedScopes = VulkanContext::kVkTrackedSystemAllocationScopeCount;

// Whether the host allocation callbacks track (Godot's Engine::is_extra_gpu_memory_tracking_enabled).
std::atomic<bool> g_ExtraGpuMemoryTracking{false};

// ---- driver memory tracking ----
// Total driver memory and allocation amount.
std::atomic<std::size_t> g_DriverMemoryTotalMemory{0};
std::atomic<std::size_t> g_DriverMemoryTotalAllocCount{0};
// Amount of driver memory for every object type.
std::atomic<std::size_t> g_DriverMemoryTracker[kTrackedTypes][kTrackedScopes];
// Amount of allocations for every object type.
std::atomic<std::uint32_t> g_DriverMemoryAllocationCount[kTrackedTypes][kTrackedScopes];

// ---- device memory report ----
// Total device memory and allocation amount (the table under its lock: Runic's, the callback may come from any thread).
std::mutex g_MemoryReportLock;
std::unordered_map<std::uint64_t, std::size_t> g_MemoryReportTable;
// Total memory and allocation amount.
std::atomic<std::uint64_t> g_MemoryReportTotalMemory{0};
std::atomic<std::uint64_t> g_MemoryReportTotalAllocCount{0};
// Amount of device memory for every object type.
std::atomic<std::size_t> g_MemoryReportMemUsage[kTrackedTypes];
// Amount of device memory allocations for every object type.
std::atomic<std::size_t> g_MemoryReportAllocationCount[kTrackedTypes];

constexpr const char *kTrackedObjectTypeNames[kTrackedTypes] = {"UNKNOWN",
                                                                "INSTANCE",
                                                                "PHYSICAL_DEVICE",
                                                                "DEVICE",
                                                                "QUEUE",
                                                                "SEMAPHORE",
                                                                "COMMAND_BUFFER",
                                                                "FENCE",
                                                                "DEVICE_MEMORY",
                                                                "BUFFER",
                                                                "IMAGE",
                                                                "EVENT",
                                                                "QUERY_POOL",
                                                                "BUFFER_VIEW",
                                                                "IMAGE_VIEW",
                                                                "SHADER_MODULE",
                                                                "PIPELINE_CACHE",
                                                                "PIPELINE_LAYOUT",
                                                                "RENDER_PASS",
                                                                "PIPELINE",
                                                                "DESCRIPTOR_SET_LAYOUT",
                                                                "SAMPLER",
                                                                "DESCRIPTOR_POOL",
                                                                "DESCRIPTOR_SET",
                                                                "FRAMEBUFFER",
                                                                "COMMAND_POOL",
                                                                "DESCRIPTOR_UPDATE_TEMPLATE_KHR",
                                                                "SURFACE_KHR",
                                                                "SWAPCHAIN_KHR",
                                                                "DEBUG_UTILS_MESSENGER_EXT",
                                                                "DEBUG_REPORT_CALLBACK_EXT",
                                                                "ACCELERATION_STRUCTURE",
                                                                "VMA_BUFFER_OR_IMAGE"};

Tracked VkObjectToTrackedObject(VkObjectType type) {
    if (type > VK_OBJECT_TYPE_COMMAND_POOL &&
        type != static_cast<VkObjectType>(VulkanContext::kVkTrackedObjectTypeVma)) {
        switch (type) {
        case VK_OBJECT_TYPE_DESCRIPTOR_UPDATE_TEMPLATE:
            return VulkanContext::kVkTrackedObjectDescriptorUpdateTemplateKhr;
        case VK_OBJECT_TYPE_SURFACE_KHR:
            return VulkanContext::kVkTrackedObjectTypeSurface;
        case VK_OBJECT_TYPE_SWAPCHAIN_KHR:
            return VulkanContext::kVkTrackedObjectTypeSwapchain;
        case VK_OBJECT_TYPE_DEBUG_UTILS_MESSENGER_EXT:
            return VulkanContext::kVkTrackedObjectTypeDebugUtilsMessengerExt;
        case VK_OBJECT_TYPE_DEBUG_REPORT_CALLBACK_EXT:
            return VulkanContext::kVkTrackedObjectTypeDebugReportCallbackExt;
        case VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR:
        case VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_NV:
            return VulkanContext::kVkTrackedObjectTypeAccelerationStructure;
        default:
            RUNIC_LOG_ERROR("RUNIC: vulkan: Unknown VkObjectType enum value {}. Please add it to VkTrackedObjectType, "
                            "switch statement in VkObjectToTrackedObject and GetTrackedObjectName.",
                            static_cast<std::uint32_t>(type));
            return static_cast<Tracked>(VK_OBJECT_TYPE_UNKNOWN);
        }
    }

    return static_cast<Tracked>(type);
}

// The header in front of each tracked allocation.
struct TrackedMemHeader {
    std::size_t size;
    VkSystemAllocationScope allocationScope;
    Tracked type;
};
constexpr std::size_t kTrackingDataSize = 32;

void *AllocAligned(std::size_t size, std::size_t alignment) {
    return ::operator new(size, std::align_val_t(alignment), std::nothrow);
}
void FreeAligned(void *memory, std::size_t alignment) { ::operator delete(memory, std::align_val_t(alignment)); }

VKAPI_ATTR void *VKAPI_CALL TrackedAllocation(void *userData, std::size_t size, std::size_t alignment,
                                              VkSystemAllocationScope allocationScope) {
    const Tracked type = static_cast<Tracked>(*static_cast<std::uint32_t *>(userData));

    g_DriverMemoryTotalMemory += size;
    g_DriverMemoryTotalAllocCount++;
    g_DriverMemoryTracker[type][allocationScope] += size;
    g_DriverMemoryAllocationCount[type][allocationScope]++;

    alignment = std::max(alignment, kTrackingDataSize);

    auto *ret = static_cast<std::uint8_t *>(AllocAligned(size + alignment, alignment));
    if (ret == nullptr) {
        return nullptr;
    }

    // Track allocation.
    auto *header = reinterpret_cast<TrackedMemHeader *>(ret);
    header->size = size;
    header->allocationScope = allocationScope;
    header->type = type;
    std::memcpy(ret + alignment - sizeof(std::size_t), &alignment, sizeof(std::size_t));

    // Return first available chunk of memory.
    return ret + alignment;
}

VKAPI_ATTR void *VKAPI_CALL TrackedReallocation(void *userData, void *original, std::size_t size, std::size_t alignment,
                                                VkSystemAllocationScope allocationScope) {
    if (original == nullptr) {
        return TrackedAllocation(userData, size, alignment, allocationScope);
    }

    auto *mem = static_cast<std::uint8_t *>(original);
    // Retrieve alignment.
    std::memcpy(&alignment, mem - sizeof(std::size_t), sizeof(std::size_t));
    // Retrieve allocation data.
    auto *header = reinterpret_cast<TrackedMemHeader *>(mem - alignment);

    // Update allocation size.
    g_DriverMemoryTotalMemory -= header->size;
    g_DriverMemoryTotalMemory += size;
    g_DriverMemoryTracker[header->type][header->allocationScope] -= header->size;
    g_DriverMemoryTracker[header->type][header->allocationScope] += size;

    // Godot's Memory::realloc_aligned_static: a new block, the old contents copied, the old block freed.
    auto *ret = static_cast<std::uint8_t *>(AllocAligned(size + alignment, alignment));
    if (ret == nullptr) {
        return nullptr;
    }
    std::memcpy(ret, header, std::min(size, header->size) + alignment);
    FreeAligned(header, alignment);
    // Update tracker.
    header = reinterpret_cast<TrackedMemHeader *>(ret);
    header->size = size;
    return ret + alignment;
}

VKAPI_ATTR void VKAPI_CALL TrackedFree(void *, void *memory) {
    if (!memory) {
        return;
    }

    auto *mem = static_cast<std::uint8_t *>(memory);
    std::size_t alignment = 0;
    std::memcpy(&alignment, mem - sizeof(std::size_t), sizeof(std::size_t));
    auto *header = reinterpret_cast<TrackedMemHeader *>(mem - alignment);

    g_DriverMemoryTotalAllocCount--;
    g_DriverMemoryTotalMemory -= header->size;
    g_DriverMemoryTracker[header->type][header->allocationScope] -= header->size;
    g_DriverMemoryAllocationCount[header->type][header->allocationScope]--;

    FreeAligned(header, alignment);
}

// Internal allocations are not tracked: the programmer can neither control nor optimize them.
VKAPI_ATTR void VKAPI_CALL InternalAllocation(void *, std::size_t, VkInternalAllocationType, VkSystemAllocationScope) {}
VKAPI_ATTR void VKAPI_CALL InternalFree(void *, std::size_t, VkInternalAllocationType, VkSystemAllocationScope) {}

// The Vulkan versions Godot asks for: the application's API version is 1.2 unless the instance only has 1.0.
constexpr std::uint32_t kApplicationApiVersion = VK_API_VERSION_1_2;

// Runic: the validation layer's synchronization checks (VK_EXT_layer_settings), which check the render graph's
// barriers.
constexpr const char *kValidationLayerName = "VK_LAYER_KHRONOS_validation";
constexpr const char *kSyncValidationSetting = "validate_sync";
constexpr std::uint32_t kOneSetting = 1; // one layer setting, holding one value
constexpr VkBool32 kSettingOn = VK_TRUE;

// The engine's name and version, in the application info (Godot's GODOT_VERSION_NAME and version).
constexpr const char *kEngineName = "RunicEngine";
constexpr std::uint32_t kEngineVersion = VK_MAKE_VERSION(0, 1, 0);

constexpr int kLabelColorComponents = 4;
constexpr int kLastLabelColorComponent = kLabelColorComponents - 1;

bool Contains(const char *text, const char *part) { return text != nullptr && std::strstr(text, part) != nullptr; }

// Runic: messages about the Engine's use of Vulkan, not about the loader or the driver (ValidationReport counts them).
bool IsAboutTheApplication(VkDebugUtilsMessageTypeFlagsEXT types) {
    return (types &
            (VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT)) != 0;
}

std::vector<VkExtensionProperties> LayerExtensions(const char *layer) {
    std::uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(layer, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateInstanceExtensionProperties(layer, &count, extensions.data());
    return extensions;
}

} // namespace

const char *VulkanContext::GetTrackedObjectName(std::uint32_t typeIndex) const {
    return kTrackedObjectTypeNames[typeIndex];
}

std::uint64_t VulkanContext::GetTrackedObjectTypeCount() const { return kVkTrackedObjectTypeCount; }

std::uint64_t VulkanContext::GetDeviceTotalMemory() const { return g_MemoryReportTotalMemory.load(); }

std::uint64_t VulkanContext::GetDeviceAllocationCount() const { return g_MemoryReportTotalAllocCount.load(); }

std::uint64_t VulkanContext::GetDeviceMemoryByObjectType(std::uint32_t type) const {
    return g_MemoryReportMemUsage[type].load();
}

std::uint64_t VulkanContext::GetDeviceAllocsByObjectType(std::uint32_t type) const {
    return g_MemoryReportAllocationCount[type].load();
}

std::uint64_t VulkanContext::GetDriverTotalMemory() const { return g_DriverMemoryTotalMemory.load(); }

std::uint64_t VulkanContext::GetDriverAllocationCount() const { return g_DriverMemoryTotalAllocCount.load(); }

std::uint64_t VulkanContext::GetDriverMemoryByObjectType(std::uint32_t type) const {
    std::uint64_t ret = 0;
    for (std::uint32_t i = 0; i < kTrackedScopes; i++) {
        ret += g_DriverMemoryTracker[type][i].load();
    }

    return ret;
}

std::uint64_t VulkanContext::GetDriverAllocsByObjectType(std::uint32_t type) const {
    std::uint64_t ret = 0;
    for (std::uint32_t i = 0; i < kTrackedScopes; i++) {
        ret += g_DriverMemoryAllocationCount[type][i].load();
    }

    return ret;
}

void VulkanContext::MemoryReportCallback(const VkDeviceMemoryReportCallbackDataEXT *callbackData, void *) {
    if (!callbackData) {
        return;
    }
    const Tracked objType = VkObjectToTrackedObject(callbackData->objectType);
    const std::uint64_t objId = callbackData->memoryObjectId;
    const auto size = static_cast<std::size_t>(callbackData->size);

    std::lock_guard lock(g_MemoryReportLock);
    if (callbackData->type == VK_DEVICE_MEMORY_REPORT_EVENT_TYPE_ALLOCATE_EXT) {
        auto found = g_MemoryReportTable.find(objId);
        if (found != g_MemoryReportTable.end()) {
            // Realloc, update size.
            g_MemoryReportTotalMemory -= found->second;
            g_MemoryReportMemUsage[objType] -= found->second;

            g_MemoryReportTotalMemory += size;
            g_MemoryReportMemUsage[objType] += size;

            found->second = size;
        } else {
            g_MemoryReportTable[objId] = size;

            g_MemoryReportTotalAllocCount++;
            g_MemoryReportAllocationCount[objType]++;
            g_MemoryReportMemUsage[objType] += size;
            g_MemoryReportTotalMemory += size;
        }
    } else if (callbackData->type == VK_DEVICE_MEMORY_REPORT_EVENT_TYPE_FREE_EXT) {
        auto found = g_MemoryReportTable.find(objId);
        if (found != g_MemoryReportTable.end()) {
            g_MemoryReportTotalAllocCount--;
            g_MemoryReportAllocationCount[objType]--;
            g_MemoryReportMemUsage[objType] -= size;
            g_MemoryReportTotalMemory -= size;

            g_MemoryReportTable.erase(found);
        }
    }
}

VkAllocationCallbacks *VulkanContext::GetAllocationCallbacks(VkObjectType type) {
    if (!g_ExtraGpuMemoryTracking.load()) {
        return nullptr;
    }

    // A callback per object type, built the first time.
    static VkAllocationCallbacks objectCallbacks[kTrackedTypes] = {};
    static std::uint32_t objectUserData[kTrackedTypes] = {};
    static std::once_flag built;
    std::call_once(built, [] {
        for (std::uint32_t c = 0; c < kTrackedTypes; ++c) {
            objectCallbacks[c].pfnAllocation = &TrackedAllocation;
            objectCallbacks[c].pfnReallocation = &TrackedReallocation;
            objectCallbacks[c].pfnFree = &TrackedFree;
            objectCallbacks[c].pfnInternalAllocation = &InternalAllocation;
            objectCallbacks[c].pfnInternalFree = &InternalFree;
            objectUserData[c] = c;
            objectCallbacks[c].pUserData = &objectUserData[c];

            for (std::uint32_t i = 0; i < kTrackedScopes; i++) {
                g_DriverMemoryTracker[c][i] = 0;
                g_DriverMemoryAllocationCount[c][i] = 0;
            }
        }
    });

    const std::uint32_t typeIndex = VkObjectToTrackedObject(type);
    return &objectCallbacks[typeIndex];
}

VulkanContext::VulkanContext(VulkanContextSpec spec) : m_Spec(std::move(spec)) {
    g_ExtraGpuMemoryTracking = m_Spec.extraGpuMemoryTracking;
}

VulkanContext::~VulkanContext() {
    if (m_DebugMessenger != VK_NULL_HANDLE && m_Functions.DestroyDebugUtilsMessengerEXT != nullptr) {
        m_Functions.DestroyDebugUtilsMessengerEXT(m_Instance, m_DebugMessenger,
                                                  GetAllocationCallbacks(VK_OBJECT_TYPE_DEBUG_UTILS_MESSENGER_EXT));
    }

    if (m_DebugReport != VK_NULL_HANDLE && m_Functions.DestroyDebugReportCallbackEXT != nullptr) {
        m_Functions.DestroyDebugReportCallbackEXT(m_Instance, m_DebugReport,
                                                  GetAllocationCallbacks(VK_OBJECT_TYPE_DEBUG_REPORT_CALLBACK_EXT));
    }

    if (m_Instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_Instance, GetAllocationCallbacks(VK_OBJECT_TYPE_INSTANCE));
    }
}

Core::Result<void> VulkanContext::InitializeVulkanVersion() {
    // vkEnumerateInstanceVersion is not in Vulkan 1.0
    // (https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VkApplicationInfo.html#_description).
    auto func =
        reinterpret_cast<PFN_vkEnumerateInstanceVersion>(vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
    if (func != nullptr) {
        std::uint32_t apiVersion = 0;
        const VkResult res = func(&apiVersion);
        if (res == VK_SUCCESS) {
            m_InstanceApiVersion = apiVersion;
        } else {
            // Only a memory allocation error, per the documentation: deep trouble anyway.
            return Core::Fail("vkEnumerateInstanceVersion failed");
        }
    } else {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkEnumerateInstanceVersion not available, assuming Vulkan 1.0.");
        m_InstanceApiVersion = VK_API_VERSION_1_0;
    }

    return {};
}

void VulkanContext::RegisterRequestedInstanceExtension(const std::string &extensionName, bool required) {
    if (m_RequestedInstanceExtensions.contains(extensionName)) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: the instance extension {} is requested twice", extensionName);
        return;
    }
    m_RequestedInstanceExtensions[extensionName] = required;
}

Core::Result<void> VulkanContext::InitializeInstanceExtensions() {
    m_EnabledInstanceExtensionNames.clear();

    // The surface extension and the platform's surface extensions are required (Runic: when a window asks for them).
    const std::vector<const char *> &platformSurfaceExtensions = GetPlatformSurfaceExtensions();
    if (!platformSurfaceExtensions.empty()) {
        RegisterRequestedInstanceExtension(VK_KHR_SURFACE_EXTENSION_NAME, true);
        for (const char *extension : platformSurfaceExtensions) {
            if (!m_RequestedInstanceExtensions.contains(extension)) {
                RegisterRequestedInstanceExtension(extension, true);
            }
        }
    }

    if (UseValidationLayers()) {
        RegisterRequestedInstanceExtension(VK_EXT_DEBUG_REPORT_EXTENSION_NAME, false);
    }

    // The properties2 features, to query more device capabilities.
    RegisterRequestedInstanceExtension(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME, false);

    // Color spaces other than sRGB (Runic: with surfaces only, since the extension needs VK_KHR_surface).
    if (!platformSurfaceExtensions.empty()) {
        RegisterRequestedInstanceExtension(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME, false);
    }

    // Godot enables debug utils only in verbose mode or DEV_ENABLED, since third-party layers and drivers spam end
    // users with messages. Runic always asks for it: object names and labels for tools, and the messenger that
    // counts what the validation layer reports.
    RegisterRequestedInstanceExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME, false);

    // Load instance extensions that are available.
    std::uint32_t instanceExtensionCount = 0;
    VkResult err = vkEnumerateInstanceExtensionProperties(nullptr, &instanceExtensionCount, nullptr);
    if (err != VK_SUCCESS && err != VK_INCOMPLETE) {
        return Core::Fail("vkEnumerateInstanceExtensionProperties failed");
    }
    if (instanceExtensionCount == 0) {
        return Core::Fail("No instance extensions were found.");
    }

    std::vector<VkExtensionProperties> instanceExtensions(instanceExtensionCount);
    err = vkEnumerateInstanceExtensionProperties(nullptr, &instanceExtensionCount, instanceExtensions.data());
    if (err != VK_SUCCESS && err != VK_INCOMPLETE) {
        return Core::Fail("vkEnumerateInstanceExtensionProperties failed");
    }

    for (std::uint32_t i = 0; i < instanceExtensionCount; i++) {
        RUNIC_LOG_TRACE("RUNIC: vulkan: Found instance extension {}.", instanceExtensions[i].extensionName);
    }

    // Enable all extensions that are supported and requested.
    for (std::uint32_t i = 0; i < instanceExtensionCount; i++) {
        const std::string extensionName(instanceExtensions[i].extensionName);
        if (m_RequestedInstanceExtensions.contains(extensionName)) {
            m_EnabledInstanceExtensionNames.insert(extensionName);
        }
    }

    // Now check our requested extensions.
    for (const auto &[name, required] : m_RequestedInstanceExtensions) {
        if (!m_EnabledInstanceExtensionNames.contains(name)) {
            if (required) {
                return Core::Fail(std::format("Required Vulkan instance extension {} not found.", name));
            } else {
                RUNIC_LOG_DEBUG("RUNIC: vulkan: Optional Vulkan instance extension {} not found.", name);
            }
        }
    }

    return {};
}

Core::Result<void> VulkanContext::FindValidationLayers(std::vector<const char *> &layerNames) const {
    layerNames.clear();

    std::uint32_t instanceLayerCount = 0;
    VkResult err = vkEnumerateInstanceLayerProperties(&instanceLayerCount, nullptr);
    if (err != VK_SUCCESS) {
        return Core::Fail("vkEnumerateInstanceLayerProperties failed");
    }
    if (instanceLayerCount > 0) {
        std::vector<VkLayerProperties> layerProperties(instanceLayerCount);
        err = vkEnumerateInstanceLayerProperties(&instanceLayerCount, layerProperties.data());
        if (err != VK_SUCCESS) {
            return Core::Fail("vkEnumerateInstanceLayerProperties failed");
        }

        // Preferred set of validation layers.
        const std::initializer_list<const char *> preferred = {kValidationLayerName};

        // Alternative (deprecated, removed in SDK 1.1.126.0) set of validation layers.
        const std::initializer_list<const char *> lunarg = {"VK_LAYER_LUNARG_standard_validation"};

        // Alternative (deprecated, removed in SDK 1.1.121.1) set of validation layers.
        const std::initializer_list<const char *> google = {
            "VK_LAYER_GOOGLE_threading", "VK_LAYER_LUNARG_parameter_validation", "VK_LAYER_LUNARG_object_tracker",
            "VK_LAYER_LUNARG_core_validation", "VK_LAYER_GOOGLE_unique_objects"};

        // Verify all the layers of the list are present.
        for (const std::initializer_list<const char *> &list : {preferred, lunarg, google}) {
            bool layersFound = false;
            for (const char *layerName : list) {
                layersFound = false;

                for (const VkLayerProperties &properties : layerProperties) {
                    if (!std::strcmp(properties.layerName, layerName)) {
                        layersFound = true;
                        break;
                    }
                }

                if (!layersFound) {
                    break;
                }
            }

            if (layersFound) {
                layerNames.reserve(list.size());
                for (const char *layerName : list) {
                    layerNames.push_back(layerName);
                }

                break;
            }
        }
    }

    return {};
}

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanContext::DebugMessengerCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity, VkDebugUtilsMessageTypeFlagsEXT messageType,
    const VkDebugUtilsMessengerCallbackDataEXT *callbackData, void *userData) {
    const char *message = callbackData->pMessage != nullptr ? callbackData->pMessage : "";
    // Ignored: the AMD allocator mixes up memory types on IGP processors.
    if (Contains(message, "Mapping an image with layout") &&
        Contains(message, "can result in undefined behavior if this memory is used by the device")) {
        return VK_FALSE;
    }
    // Ignored: the validator is wrong here.
    if (Contains(message, "Invalid SPIR-V binary version 1.3")) {
        return VK_FALSE;
    }
    // Ignored: the validator is wrong here.
    if (Contains(message, "Shader requires flag")) {
        return VK_FALSE;
    }

    // Ignored: the validator is wrong here.
    if (Contains(message, "SPIR-V module not valid: Pointer operand") && Contains(message, "must be a memory object")) {
        return VK_FALSE;
    }

    // Incompatible drivers (-9), arguably the loader's business; noise on Linux when Mesa Dozen is installed.
    if (Contains(message, "Received return code -9 from call to vkCreateInstance in ICD") &&
        Contains(message, "Skipping this driver")) {
        return VK_FALSE;
    }

    if (Contains(callbackData->pMessageIdName, "UNASSIGNED-CoreValidation-DrawState-ClearCmdBeforeDraw")) {
        return VK_FALSE;
    }

    std::string typeString;
    switch (messageType) {
    case (VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT):
        typeString = "GENERAL";
        break;
    case (VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT):
        typeString = "VALIDATION";
        break;
    case (VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT):
        typeString = "PERFORMANCE";
        break;
    case (VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT):
        typeString = "VALIDATION|PERFORMANCE";
        break;
    }

    std::string objectsString;
    if (callbackData->objectCount > 0) {
        objectsString = std::format("\n\tObjects - {}", callbackData->objectCount);
        for (std::uint32_t object = 0; object < callbackData->objectCount; ++object) {
            const VkDebugUtilsObjectNameInfoEXT &info = callbackData->pObjects[object];
            if (info.sType != VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT) {
                continue;
            }
            objectsString +=
                std::format("\n\t\tObject[{}] - {}, Handle {}", object, string_VkObjectType(info.objectType),
                            static_cast<std::int64_t>(info.objectHandle));

            if (info.pObjectName != nullptr && std::strlen(info.pObjectName) > 0) {
                objectsString += std::format(", Name \"{}\"", info.pObjectName);
            }
        }
    }

    std::string labelsString;
    if (callbackData->cmdBufLabelCount > 0) {
        labelsString = std::format("\n\tCommand Buffer Labels - {}", callbackData->cmdBufLabelCount);
        for (std::uint32_t cmdBufLabel = 0; cmdBufLabel < callbackData->cmdBufLabelCount; ++cmdBufLabel) {
            const VkDebugUtilsLabelEXT &label = callbackData->pCmdBufLabels[cmdBufLabel];
            labelsString += std::format("\n\t\tLabel[{}] - {}{{ ", cmdBufLabel, label.pLabelName);

            for (int colorIdx = 0; colorIdx < kLabelColorComponents; ++colorIdx) {
                labelsString += std::format("{}", label.color[colorIdx]);
                if (colorIdx < kLastLabelColorComponent) {
                    labelsString += ", ";
                }
            }

            labelsString += " }";
        }
    }

    const std::string errorMessage = std::format(
        "{} - Message Id Number: {} | Message Id Name: {}\n\t{}{}{}", typeString, callbackData->messageIdNumber,
        callbackData->pMessageIdName != nullptr ? callbackData->pMessageIdName : "", message, objectsString,
        labelsString);

    auto *context = static_cast<VulkanContext *>(userData);
    // Runic: what is about the Engine's use of Vulkan is counted (a test fails on it).
    const bool counted = context != nullptr && IsAboutTheApplication(messageType) &&
                         (messageSeverity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ||
                          messageSeverity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT);
    if (counted) {
        ValidationReport &report = context->m_Report;
        (messageSeverity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? report.errors : report.warnings)++;
        if (report.firstMessage.empty()) {
            report.firstMessage = message;
        }
    }

    // Vulkan's severity to the log's levels. Which severities come depends on the messenger's create info, which
    // does not enable every one.
    switch (messageSeverity) {
    case VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT:
        RUNIC_LOG_DEBUG("RUNIC: vulkan: {}", errorMessage);
        break;
    case VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT:
        RUNIC_LOG_INFO("RUNIC: vulkan: {}", errorMessage);
        break;
    case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT:
        RUNIC_LOG_WARNING("RUNIC: vulkan: {}", errorMessage);
        break;
    case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT:
        RUNIC_LOG_ERROR("RUNIC: vulkan: {}", errorMessage);
        if (context != nullptr && context->m_Spec.abortOnGpuErrors) {
            RUNIC_LOG_FATAL("RUNIC: vulkan: Crashing, because abort on GPU errors is enabled.");
            std::abort();
        }
        break;
    case VK_DEBUG_UTILS_MESSAGE_SEVERITY_FLAG_BITS_MAX_ENUM_EXT:
        break; // Never comes; only for the compilers.
    }

    // The call that triggered the message goes on (VK_FALSE), as the specification asks.
    return VK_FALSE;
}

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanContext::DebugReportCallback(VkDebugReportFlagsEXT flags,
                                                                  VkDebugReportObjectTypeEXT, std::uint64_t object,
                                                                  std::size_t, std::int32_t, const char *,
                                                                  const char *message, void *) {
    const std::string debugMessage =
        std::format("Vulkan Debug Report: object - {}\n{}", static_cast<std::int64_t>(object), message);

    switch (flags) {
    case VK_DEBUG_REPORT_DEBUG_BIT_EXT:
    case VK_DEBUG_REPORT_INFORMATION_BIT_EXT:
        RUNIC_LOG_INFO("RUNIC: vulkan: {}", debugMessage);
        break;
    case VK_DEBUG_REPORT_WARNING_BIT_EXT:
    case VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT:
        RUNIC_LOG_WARNING("RUNIC: vulkan: {}", debugMessage);
        break;
    case VK_DEBUG_REPORT_ERROR_BIT_EXT:
        RUNIC_LOG_ERROR("RUNIC: vulkan: {}", debugMessage);
        break;
    }

    return VK_FALSE;
}

Core::Result<void> VulkanContext::InitializeInstance() {
    std::vector<const char *> enabledExtensionNames;
    enabledExtensionNames.reserve(m_EnabledInstanceExtensionNames.size());
    for (const std::string &extensionName : m_EnabledInstanceExtensionNames) {
        enabledExtensionNames.push_back(extensionName.c_str());
    }

    // The application version is the Vulkan version the Engine is written against, even on an older instance (the
    // devices may have a newer Vulkan); on Vulkan 1.0 it must be 1.0. Only the validation layers read it.
    const std::uint32_t applicationApiVersion =
        m_InstanceApiVersion == VK_API_VERSION_1_0 ? VK_API_VERSION_1_0 : kApplicationApiVersion;

    VkApplicationInfo appInfo = VulkanStruct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    appInfo.pApplicationName = m_Spec.applicationName.c_str();
    appInfo.pEngineName = kEngineName;
    appInfo.engineVersion = kEngineVersion;
    appInfo.apiVersion = applicationApiVersion;

    std::vector<const char *> enabledLayerNames;
    if (UseValidationLayers()) {
        if (auto found = FindValidationLayers(enabledLayerNames); !found) {
            return found.GetError();
        }
        // Runic: validation may be required; without it, a note in the log.
        if (enabledLayerNames.empty()) {
            if (m_Spec.validation == Validation::Required) {
                return Core::Fail(std::format("the validation layer {} is not installed", kValidationLayerName));
            }
            RUNIC_LOG_INFO("RUNIC: renderer: {} is not installed; running without validation", kValidationLayerName);
        }
    }
    m_ValidationEnabled = !enabledLayerNames.empty();

    // Runic: the validation layer's synchronization checks, through VK_EXT_layer_settings when it offers them.
    const bool layerSettings =
        m_ValidationEnabled && std::ranges::any_of(LayerExtensions(kValidationLayerName), [](const auto &e) {
            return std::strcmp(e.extensionName, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME) == 0;
        });
    if (layerSettings) {
        enabledExtensionNames.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
    }

    VkInstanceCreateInfo instanceInfo = VulkanStruct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    instanceInfo.pApplicationInfo = &appInfo;
    instanceInfo.enabledExtensionCount = static_cast<std::uint32_t>(enabledExtensionNames.size());
    instanceInfo.ppEnabledExtensionNames = enabledExtensionNames.data();
    instanceInfo.enabledLayerCount = static_cast<std::uint32_t>(enabledLayerNames.size());
    instanceInfo.ppEnabledLayerNames = enabledLayerNames.data();

    // A temporary callback during vkCreateInstance; once the instance exists, its own function registers the final
    // callback.
    VkDebugUtilsMessengerCreateInfoEXT debugMessengerCreateInfo =
        VulkanStruct<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
    VkDebugReportCallbackCreateInfoEXT debugReportCallbackCreateInfo =
        VulkanStruct<VkDebugReportCallbackCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_REPORT_CALLBACK_CREATE_INFO_EXT);
    const bool hasDebugUtilsExtension = m_EnabledInstanceExtensionNames.contains(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    const bool hasDebugReportExtension = m_EnabledInstanceExtensionNames.contains(VK_EXT_DEBUG_REPORT_EXTENSION_NAME);
    const void *debugChain = nullptr;
    if (hasDebugUtilsExtension) {
        debugMessengerCreateInfo.messageSeverity =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debugMessengerCreateInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                               VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                               VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debugMessengerCreateInfo.pfnUserCallback = &VulkanContext::DebugMessengerCallback;
        debugMessengerCreateInfo.pUserData = this;
        debugChain = &debugMessengerCreateInfo;
    } else if (hasDebugReportExtension) {
        debugReportCallbackCreateInfo.flags = VK_DEBUG_REPORT_INFORMATION_BIT_EXT | VK_DEBUG_REPORT_WARNING_BIT_EXT |
                                              VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT |
                                              VK_DEBUG_REPORT_ERROR_BIT_EXT | VK_DEBUG_REPORT_DEBUG_BIT_EXT;
        debugReportCallbackCreateInfo.pfnCallback = &VulkanContext::DebugReportCallback;
        debugReportCallbackCreateInfo.pUserData = this;
        debugChain = &debugReportCallbackCreateInfo;
    }

    VkLayerSettingEXT syncSetting{kValidationLayerName, kSyncValidationSetting, VK_LAYER_SETTING_TYPE_BOOL32_EXT,
                                  kOneSetting, &kSettingOn};
    VkLayerSettingsCreateInfoEXT settings =
        VulkanStruct<VkLayerSettingsCreateInfoEXT>(VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT);
    settings.settingCount = kOneSetting;
    settings.pSettings = &syncSetting;
    if (layerSettings) {
        settings.pNext = debugChain;
        instanceInfo.pNext = &settings;
    } else {
        instanceInfo.pNext = debugChain;
    }

    if (auto created = CreateVulkanInstance(&instanceInfo, &m_Instance); !created) {
        return created.GetError();
    }

    volkLoadInstance(m_Instance);

    // Physical device.
    if (m_EnabledInstanceExtensionNames.contains(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
        m_Functions.GetPhysicalDeviceFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
            vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceFeatures2"));
        m_Functions.GetPhysicalDeviceProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
            vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceProperties2"));

        // In Vulkan 1.0, the functions may have only their extension names.
        if (m_Functions.GetPhysicalDeviceFeatures2 == nullptr) {
            m_Functions.GetPhysicalDeviceFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
                vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceFeatures2KHR"));
        }

        if (m_Functions.GetPhysicalDeviceProperties2 == nullptr) {
            m_Functions.GetPhysicalDeviceProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
                vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceProperties2KHR"));
        }
    }

    // Device.
    m_Functions.GetDeviceProcAddr =
        reinterpret_cast<PFN_vkGetDeviceProcAddr>(vkGetInstanceProcAddr(m_Instance, "vkGetDeviceProcAddr"));

    // Surfaces.
    m_Functions.GetPhysicalDeviceSurfaceSupportKHR = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceSupportKHR>(
        vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceSurfaceSupportKHR"));
    m_Functions.GetPhysicalDeviceSurfaceFormatsKHR = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(
        vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceSurfaceFormatsKHR"));
    m_Functions.GetPhysicalDeviceSurfaceCapabilitiesKHR =
        reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(
            vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR"));
    m_Functions.GetPhysicalDeviceSurfacePresentModesKHR =
        reinterpret_cast<PFN_vkGetPhysicalDeviceSurfacePresentModesKHR>(
            vkGetInstanceProcAddr(m_Instance, "vkGetPhysicalDeviceSurfacePresentModesKHR"));

    // Debug utils and report.
    if (hasDebugUtilsExtension) {
        // VK_EXT_debug_utils' functions always (debug labels and names use them).
        m_Functions.CreateDebugUtilsMessengerEXT = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_Instance, "vkCreateDebugUtilsMessengerEXT"));
        m_Functions.DestroyDebugUtilsMessengerEXT = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_Instance, "vkDestroyDebugUtilsMessengerEXT"));
        m_Functions.CmdBeginDebugUtilsLabelEXT = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
            vkGetInstanceProcAddr(m_Instance, "vkCmdBeginDebugUtilsLabelEXT"));
        m_Functions.CmdEndDebugUtilsLabelEXT = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
            vkGetInstanceProcAddr(m_Instance, "vkCmdEndDebugUtilsLabelEXT"));
        m_Functions.SetDebugUtilsObjectNameEXT = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
            vkGetInstanceProcAddr(m_Instance, "vkSetDebugUtilsObjectNameEXT"));

        if (!m_Functions.DebugUtilFunctionsAvailable()) {
            return Core::Fail("GetProcAddr: Failed to init VK_EXT_debug_utils\nGetProcAddr: Failure");
        }

        const VkResult res = m_Functions.CreateDebugUtilsMessengerEXT(
            m_Instance, &debugMessengerCreateInfo, GetAllocationCallbacks(VK_OBJECT_TYPE_DEBUG_UTILS_MESSENGER_EXT),
            &m_DebugMessenger);
        switch (res) {
        case VK_SUCCESS:
            break;
        case VK_ERROR_OUT_OF_HOST_MEMORY:
            return Core::Fail("CreateDebugUtilsMessengerEXT: out of host memory\nCreateDebugUtilsMessengerEXT Failure");
        default:
            return Core::Fail("CreateDebugUtilsMessengerEXT: unknown failure\nCreateDebugUtilsMessengerEXT Failure");
        }
    } else if (hasDebugReportExtension) {
        m_Functions.CreateDebugReportCallbackEXT = reinterpret_cast<PFN_vkCreateDebugReportCallbackEXT>(
            vkGetInstanceProcAddr(m_Instance, "vkCreateDebugReportCallbackEXT"));
        m_Functions.DebugReportMessageEXT =
            reinterpret_cast<PFN_vkDebugReportMessageEXT>(vkGetInstanceProcAddr(m_Instance, "vkDebugReportMessageEXT"));
        m_Functions.DestroyDebugReportCallbackEXT = reinterpret_cast<PFN_vkDestroyDebugReportCallbackEXT>(
            vkGetInstanceProcAddr(m_Instance, "vkDestroyDebugReportCallbackEXT"));

        if (!m_Functions.DebugReportFunctionsAvailable()) {
            return Core::Fail("GetProcAddr: Failed to init VK_EXT_debug_report\nGetProcAddr: Failure");
        }

        const VkResult res = m_Functions.CreateDebugReportCallbackEXT(
            m_Instance, &debugReportCallbackCreateInfo,
            GetAllocationCallbacks(VK_OBJECT_TYPE_DEBUG_REPORT_CALLBACK_EXT), &m_DebugReport);
        switch (res) {
        case VK_SUCCESS:
            break;
        case VK_ERROR_OUT_OF_HOST_MEMORY:
            return Core::Fail("CreateDebugReportCallbackEXT: out of host memory\nCreateDebugReportCallbackEXT Failure");
        default:
            return Core::Fail("CreateDebugReportCallbackEXT: unknown failure\nCreateDebugReportCallbackEXT Failure");
        }
    }

    return {};
}

Core::Result<void> VulkanContext::InitializeDevices() {
    if (VulkanHooks::GetSingleton() != nullptr) {
        VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
        const bool deviceRetrieved = VulkanHooks::GetSingleton()->GetPhysicalDevice(&physicalDevice);
        if (!deviceRetrieved) {
            return Core::Fail("the Vulkan hook gave no physical device");
        }

        // With a hook, the device it gives is the only device.
        m_DriverDevices.resize(1);
        m_PhysicalDevices.resize(1);
        m_DeviceQueueFamilies.resize(1);
        m_PhysicalDevices[0] = physicalDevice;

    } else {
        std::uint32_t physicalDeviceCount = 0;
        VkResult err = vkEnumeratePhysicalDevices(m_Instance, &physicalDeviceCount, nullptr);
        if (err != VK_SUCCESS) {
            return Core::Fail("vkEnumeratePhysicalDevices failed");
        }
        if (physicalDeviceCount == 0) {
            return Core::Fail("vkEnumeratePhysicalDevices reported zero accessible devices.\n\nDo you have a "
                              "compatible Vulkan installable client driver (ICD) installed?\n"
                              "vkEnumeratePhysicalDevices Failure.");
        }

        m_DriverDevices.resize(physicalDeviceCount);
        m_PhysicalDevices.resize(physicalDeviceCount);
        m_DeviceQueueFamilies.resize(physicalDeviceCount);
        err = vkEnumeratePhysicalDevices(m_Instance, &physicalDeviceCount, m_PhysicalDevices.data());
        if (err != VK_SUCCESS) {
            return Core::Fail("vkEnumeratePhysicalDevices failed");
        }
    }

    // The driver devices, from the physical devices' properties.
    for (std::uint32_t i = 0; i < m_PhysicalDevices.size(); i++) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(m_PhysicalDevices[i], &props);

        Device &driverDevice = m_DriverDevices[i];
        driverDevice.name = props.deviceName;
        driverDevice.vendor = props.vendorID;
        driverDevice.type = DeviceKind(props.deviceType);

        std::uint32_t queueFamilyPropertiesCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(m_PhysicalDevices[i], &queueFamilyPropertiesCount, nullptr);

        if (queueFamilyPropertiesCount > 0) {
            m_DeviceQueueFamilies[i].properties.resize(queueFamilyPropertiesCount);
            vkGetPhysicalDeviceQueueFamilyProperties(m_PhysicalDevices[i], &queueFamilyPropertiesCount,
                                                     m_DeviceQueueFamilies[i].properties.data());
        }
    }

    return {};
}

bool VulkanContext::UseValidationLayers() const { return m_Spec.validation != Validation::Off; }

Core::Result<void> VulkanContext::CreateVulkanInstance(const VkInstanceCreateInfo *createInfo, VkInstance *instance) {
    if (VulkanHooks::GetSingleton() != nullptr) {
        if (VulkanHooks::GetSingleton()->CreateVulkanInstance(createInfo, instance)) {
            return {};
        }
        return Core::Fail("the Vulkan hook could not create the instance");
    } else {
        const VkResult err = vkCreateInstance(createInfo, GetAllocationCallbacks(VK_OBJECT_TYPE_INSTANCE), instance);
        if (err == VK_ERROR_INCOMPATIBLE_DRIVER) {
            return Core::Fail("Cannot find a compatible Vulkan installable client driver (ICD).\n\n"
                              "vkCreateInstance Failure");
        }
        if (err == VK_ERROR_EXTENSION_NOT_PRESENT) {
            return Core::Fail("Cannot find a specified extension library.\n"
                              "Make sure your layers path is set appropriately.\n"
                              "vkCreateInstance Failure");
        }
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("vkCreateInstance failed (VkResult {}).\n\n"
                                          "Do you have a compatible Vulkan installable client driver (ICD) installed?\n"
                                          "vkCreateInstance Failure",
                                          static_cast<int>(err)));
        }
    }

    return {};
}

Core::Result<void> VulkanContext::Initialize() {
    if (volkInitialize() != VK_SUCCESS) {
        return Core::Fail("no Vulkan loader (libvulkan) on this system");
    }

    if (auto done = InitializeVulkanVersion(); !done) {
        return done;
    }
    if (auto done = InitializeInstanceExtensions(); !done) {
        return done;
    }
    if (auto done = InitializeInstance(); !done) {
        return done;
    }
    if (auto done = InitializeDevices(); !done) {
        return done;
    }

    return {};
}

const ContextDriver::Device &VulkanContext::DeviceGet(std::uint32_t deviceIndex) const {
    RUNIC_ASSERT(deviceIndex < m_DriverDevices.size());
    return m_DriverDevices[deviceIndex];
}

std::uint32_t VulkanContext::DeviceGetCount() const { return static_cast<std::uint32_t>(m_DriverDevices.size()); }

bool VulkanContext::DeviceSupportsPresent(std::uint32_t deviceIndex, SurfaceId surface) const {
    RUNIC_ASSERT(deviceIndex < m_PhysicalDevices.size());

    // A queue of the device that draws and presents to the window's surface.
    const VkPhysicalDevice physicalDevice = m_PhysicalDevices[deviceIndex];
    const DeviceQueueFamilies &queueFamilies = m_DeviceQueueFamilies[deviceIndex];
    for (std::uint32_t i = 0; i < queueFamilies.properties.size(); i++) {
        if ((queueFamilies.properties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
            QueueFamilySupportsPresent(physicalDevice, i, surface)) {
            return true;
        }
    }

    return false;
}

std::unique_ptr<DeviceDriver> VulkanContext::DriverCreate() { return std::make_unique<VulkanDriver>(this); }

SurfaceId VulkanContext::SurfaceCreate(const void *platformData) {
    // Godot's platform subclasses make the surface from their window; here the window made it (Source/Boundary/).
    if (platformData == nullptr) {
        return SurfaceId();
    }
    auto *surface = new Surface();
    surface->vkSurface = *static_cast<const VkSurfaceKHR *>(platformData);
    return SurfaceId{reinterpret_cast<std::uint64_t>(surface)};
}

namespace {
VulkanContext::Surface *SurfaceOf(SurfaceId surface) { return reinterpret_cast<VulkanContext::Surface *>(surface.id); }
} // namespace

void VulkanContext::SurfaceSetSize(SurfaceId surface, std::uint32_t width, std::uint32_t height) {
    Surface *entry = SurfaceOf(surface);
    entry->width = width;
    entry->height = height;
    entry->needsResize = true;
}

void VulkanContext::SurfaceSetVsyncMode(SurfaceId surface, VSyncMode vsyncMode) {
    Surface *entry = SurfaceOf(surface);
    entry->vsyncMode = vsyncMode;
    entry->needsResize = true;
}

VSyncMode VulkanContext::SurfaceGetVsyncMode(SurfaceId surface) const { return SurfaceOf(surface)->vsyncMode; }

void VulkanContext::SurfaceSetHdrOutputEnabled(SurfaceId surface, bool enabled) {
    Surface *entry = SurfaceOf(surface);
    entry->hdrOutput = enabled;
    entry->needsResize = true;
}

bool VulkanContext::SurfaceGetHdrOutputEnabled(SurfaceId surface) const { return SurfaceOf(surface)->hdrOutput; }

void VulkanContext::SurfaceSetHdrOutputReferenceLuminance(SurfaceId surface, float referenceLuminance) {
    SurfaceOf(surface)->hdrReferenceLuminance = referenceLuminance;
}

float VulkanContext::SurfaceGetHdrOutputReferenceLuminance(SurfaceId surface) const {
    return SurfaceOf(surface)->hdrReferenceLuminance;
}

void VulkanContext::SurfaceSetHdrOutputMaxLuminance(SurfaceId surface, float maxLuminance) {
    SurfaceOf(surface)->hdrMaxLuminance = maxLuminance;
}

float VulkanContext::SurfaceGetHdrOutputMaxLuminance(SurfaceId surface) const {
    return SurfaceOf(surface)->hdrMaxLuminance;
}

void VulkanContext::SurfaceSetHdrOutputLinearLuminanceScale(SurfaceId surface, float linearLuminanceScale) {
    SurfaceOf(surface)->hdrLinearLuminanceScale = linearLuminanceScale;
}

float VulkanContext::SurfaceGetHdrOutputLinearLuminanceScale(SurfaceId surface) const {
    return SurfaceOf(surface)->hdrLinearLuminanceScale;
}

float VulkanContext::SurfaceGetHdrOutputMaxValue(SurfaceId surface) const {
    constexpr float kMinimum = 1.0f;
    const Surface *entry = SurfaceOf(surface);
    return std::max(entry->hdrMaxLuminance / std::max(entry->hdrReferenceLuminance, kMinimum), kMinimum);
}

std::uint32_t VulkanContext::SurfaceGetWidth(SurfaceId surface) const { return SurfaceOf(surface)->width; }

std::uint32_t VulkanContext::SurfaceGetHeight(SurfaceId surface) const { return SurfaceOf(surface)->height; }

void VulkanContext::SurfaceSetNeedsResize(SurfaceId surface, bool needsResize) {
    SurfaceOf(surface)->needsResize = needsResize;
}

bool VulkanContext::SurfaceGetNeedsResize(SurfaceId surface) const { return SurfaceOf(surface)->needsResize; }

void VulkanContext::SurfaceDestroy(SurfaceId surface) {
    Surface *entry = SurfaceOf(surface);
    vkDestroySurfaceKHR(m_Instance, entry->vkSurface, GetAllocationCallbacks(VK_OBJECT_TYPE_SURFACE_KHR));
    delete entry;
}

bool VulkanContext::IsDebugUtilsEnabled() const {
    return m_EnabledInstanceExtensionNames.contains(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
}

bool VulkanContext::IsColorspaceSupported() const {
    return m_EnabledInstanceExtensionNames.contains(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
}

VkInstance VulkanContext::InstanceGet() const { return m_Instance; }

VkPhysicalDevice VulkanContext::PhysicalDeviceGet(std::uint32_t deviceIndex) const {
    RUNIC_ASSERT(deviceIndex < m_PhysicalDevices.size());
    return m_PhysicalDevices[deviceIndex];
}

std::uint32_t VulkanContext::QueueFamilyGetCount(std::uint32_t deviceIndex) const {
    RUNIC_ASSERT(deviceIndex < m_PhysicalDevices.size());
    return static_cast<std::uint32_t>(m_DeviceQueueFamilies[deviceIndex].properties.size());
}

VkQueueFamilyProperties VulkanContext::QueueFamilyGet(std::uint32_t deviceIndex, std::uint32_t queueFamilyIndex) const {
    RUNIC_ASSERT(deviceIndex < m_PhysicalDevices.size());
    RUNIC_ASSERT(queueFamilyIndex < QueueFamilyGetCount(deviceIndex));
    return m_DeviceQueueFamilies[deviceIndex].properties[queueFamilyIndex];
}

bool VulkanContext::QueueFamilySupportsPresent(VkPhysicalDevice physicalDevice, std::uint32_t queueFamilyIndex,
                                               SurfaceId surface) const {
    RUNIC_ASSERT(physicalDevice != VK_NULL_HANDLE);
    RUNIC_ASSERT(static_cast<bool>(surface));
    const Surface *entry = SurfaceOf(surface);
    VkBool32 presentSupported = VK_FALSE;
    const VkResult err =
        vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, queueFamilyIndex, entry->vkSurface, &presentSupported);
    return err == VK_SUCCESS && presentSupported;
}

const VulkanContext::Functions &VulkanContext::FunctionsGet() const { return m_Functions; }

} // namespace Runic::Renderer::Detail
