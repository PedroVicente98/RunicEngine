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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), drivers/vulkan/rendering_context_driver_vulkan.cpp; rewritten in Runic types.

#include "Drivers/Vulkan/VulkanContext.hpp"

#include "Log.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::uint32_t kOneSetting = 1; // one layer setting, holding one value
constexpr const char *kValidationLayerName = "VK_LAYER_KHRONOS_validation";
constexpr const char *kEngineName = "RunicEngine";
constexpr std::uint32_t kEngineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
// Vulkan 1.2 at least: what every GPU the Engine supports offers (and lavapipe on CI).
constexpr std::uint32_t kRequiredApiVersion = VK_API_VERSION_1_2;
// The layer setting that turns on synchronization validation (VK_EXT_layer_settings).
constexpr const char *kSyncValidationSetting = "validate_sync";
constexpr VkBool32 kSettingOn = VK_TRUE;

DeviceKind KindOf(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return DeviceKind::Discrete;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return DeviceKind::Integrated;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return DeviceKind::Virtual;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return DeviceKind::Cpu;
    default: return DeviceKind::Other;
    }
}

bool HasLayer(const char *name) {
    std::uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> layers(count);
    vkEnumerateInstanceLayerProperties(&count, layers.data());
    return std::any_of(layers.begin(), layers.end(),
                       [name](const VkLayerProperties &layer) { return std::strcmp(layer.layerName, name) == 0; });
}

std::vector<VkExtensionProperties> InstanceExtensions(const char *layer) {
    std::uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(layer, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateInstanceExtensionProperties(layer, &count, extensions.data());
    return extensions;
}

bool Contains(const std::vector<VkExtensionProperties> &extensions, const char *name) {
    return std::any_of(extensions.begin(), extensions.end(),
                       [name](const VkExtensionProperties &e) { return std::strcmp(e.extensionName, name) == 0; });
}

// Messages the layer reports about the loader or the driver, not about the Engine's use of Vulkan.
bool IsAboutTheApplication(VkDebugUtilsMessageTypeFlagsEXT types) {
    return (types & (VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT)) != 0;
}

} // namespace

Core::Result<std::unique_ptr<VulkanContext>> VulkanContext::Create(const VulkanContextSpec &spec) {
    std::unique_ptr<VulkanContext> context(new VulkanContext());
    if (auto initialized = context->Initialize(spec); !initialized) {
        return initialized.GetError();
    }
    return context;
}

Core::Result<void> VulkanContext::Initialize(const VulkanContextSpec &spec) {
    if (volkInitialize() != VK_SUCCESS) {
        return Core::Fail("no Vulkan loader (libvulkan) on this system");
    }
    if (volkGetInstanceVersion() < kRequiredApiVersion) {
        return Core::Fail("the Vulkan loader is older than Vulkan 1.2");
    }

    // Layers: validation when asked for and installed.
    std::vector<const char *> layers;
    if (spec.validation != Validation::Off) {
        if (HasLayer(kValidationLayerName)) {
            layers.push_back(kValidationLayerName);
            m_ValidationEnabled = true;
        } else if (spec.validation == Validation::Required) {
            return Core::Fail(std::format("the validation layer {} is not installed", kValidationLayerName));
        } else {
            RUNIC_LOG_INFO("RUNIC: renderer: {} is not installed; running without validation", kValidationLayerName);
        }
    }

    // Extensions: the window's surface extensions, debug utils for names, labels and the messenger.
    const std::vector<VkExtensionProperties> available = InstanceExtensions(nullptr);
    std::vector<const char *> extensions;
    for (const char *extension : spec.surfaceExtensions) {
        if (!Contains(available, extension)) {
            return Core::Fail(std::format("the Vulkan loader lacks the instance extension {}", extension));
        }
        extensions.push_back(extension);
        m_SurfacesEnabled = true;
    }
    if (Contains(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        m_DebugUtilsEnabled = true;
    }
    bool layerSettings = false;
    if (m_ValidationEnabled && Contains(InstanceExtensions(kValidationLayerName), VK_EXT_LAYER_SETTINGS_EXTENSION_NAME)) {
        extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
        layerSettings = true;
    }

    VkApplicationInfo application = VulkanStruct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    application.pApplicationName = spec.applicationName.c_str();
    application.pEngineName = kEngineName;
    application.engineVersion = kEngineVersion;
    application.apiVersion = kRequiredApiVersion;

    VkInstanceCreateInfo createInfo = VulkanStruct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    createInfo.pApplicationInfo = &application;
    createInfo.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    createInfo.ppEnabledLayerNames = layers.data();
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    // Synchronization validation checks the render graph's barriers.
    VkLayerSettingEXT syncSetting{kValidationLayerName, kSyncValidationSetting, VK_LAYER_SETTING_TYPE_BOOL32_EXT, kOneSetting,
                                  &kSettingOn};
    VkLayerSettingsCreateInfoEXT settings = VulkanStruct<VkLayerSettingsCreateInfoEXT>(VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT);
    settings.settingCount = kOneSetting;
    settings.pSettings = &syncSetting;
    if (layerSettings) {
        createInfo.pNext = &settings;
    }

    // The messenger also reports instance creation and destruction.
    VkDebugUtilsMessengerCreateInfoEXT messengerInfo = VulkanStruct<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
    messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messengerInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    messengerInfo.pfnUserCallback = &VulkanContext::DebugMessengerCallback;
    messengerInfo.pUserData = this;

    const VkResult created = vkCreateInstance(&createInfo, nullptr, &m_Instance);
    if (created != VK_SUCCESS) {
        return Core::Fail(std::format("vkCreateInstance failed (VkResult {})", static_cast<int>(created)));
    }
    volkLoadInstanceOnly(m_Instance);

    if (m_DebugUtilsEnabled) {
        if (vkCreateDebugUtilsMessengerEXT(m_Instance, &messengerInfo, nullptr, &m_Messenger) != VK_SUCCESS) {
            RUNIC_LOG_WARNING("RUNIC: renderer: could not create the debug messenger");
        }
    }

    // The GPUs, in the order the loader lists them.
    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(m_Instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(m_Instance, &count, devices.data());
    for (VkPhysicalDevice device : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        m_Gpus.push_back({device, properties.deviceName, KindOf(properties.deviceType), properties.apiVersion});
    }
    return {};
}

VulkanContext::~VulkanContext() {
    if (m_Messenger != VK_NULL_HANDLE) {
        vkDestroyDebugUtilsMessengerEXT(m_Instance, m_Messenger, nullptr);
    }
    if (m_Instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_Instance, nullptr);
    }
}

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanContext::DebugMessengerCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                                    VkDebugUtilsMessageTypeFlagsEXT types,
                                                                    const VkDebugUtilsMessengerCallbackDataEXT *data,
                                                                    void *user) {
    auto *context = static_cast<VulkanContext *>(user);
    const std::string_view message = data->pMessage != nullptr ? data->pMessage : "";
    const bool error = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
    if (error) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: {}", message);
    } else {
        RUNIC_LOG_WARNING("RUNIC: vulkan: {}", message);
    }
    if (IsAboutTheApplication(types)) {
        ValidationReport &report = context->m_Report;
        (error ? report.errors : report.warnings)++;
        if (report.firstMessage.empty()) {
            report.firstMessage = message;
        }
    }
    // The call that triggered the message goes on (VK_FALSE), as the specification asks.
    return VK_FALSE;
}

// ---- surfaces --------------------------------------------------------------------------------------

SurfaceId VulkanContext::SurfaceAdopt(VkSurfaceKHR surface, Extent size) {
    auto *entry = new Surface{surface, size, false};
    return SurfaceId{reinterpret_cast<std::uint64_t>(entry)};
}

VkSurfaceKHR VulkanContext::SurfaceHandle(SurfaceId surface) const {
    return reinterpret_cast<const Surface *>(surface.id)->handle;
}

Extent VulkanContext::SurfaceSize(SurfaceId surface) const { return reinterpret_cast<const Surface *>(surface.id)->size; }

void VulkanContext::SurfaceSetSize(SurfaceId surface, Extent size) {
    auto *entry = reinterpret_cast<Surface *>(surface.id);
    if (entry->size != size) {
        entry->size = size;
        entry->needsResize = true;
    }
}

bool VulkanContext::SurfaceNeedsResize(SurfaceId surface) const {
    return reinterpret_cast<const Surface *>(surface.id)->needsResize;
}

void VulkanContext::SurfaceSetNeedsResize(SurfaceId surface, bool needsResize) {
    reinterpret_cast<Surface *>(surface.id)->needsResize = needsResize;
}

void VulkanContext::SurfaceDestroy(SurfaceId surface) {
    auto *entry = reinterpret_cast<Surface *>(surface.id);
    vkDestroySurfaceKHR(m_Instance, entry->handle, nullptr);
    delete entry;
}

} // namespace Runic::Renderer::Detail
