/*****************/
/**** GENERIC ****/
/*****************/

void VulkanDriver::RegisterRequestedDeviceExtension(const std::string &extensionName, bool required) {
    if (DeviceExtensionRequested(extensionName)) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: device extension {} requested twice", extensionName);
        return;
    }
    m_RequestedDeviceExtensions.emplace_back(extensionName, required);
}

bool VulkanDriver::DeviceExtensionRequested(const std::string &extensionName) const {
    return std::any_of(m_RequestedDeviceExtensions.begin(), m_RequestedDeviceExtensions.end(),
                       [&](const auto &requested) { return requested.first == extensionName; });
}

bool VulkanDriver::DeviceExtensionEnabled(const char *extensionName) const {
    return m_EnabledDeviceExtensionNames.contains(extensionName);
}

namespace {
constexpr bool kRequired = true;
constexpr bool kOptional = false;
} // namespace

Core::Result<void> VulkanDriver::InitializeDeviceExtensions() {
    m_EnabledDeviceExtensionNames.clear();

    RegisterRequestedDeviceExtension(VK_KHR_SWAPCHAIN_EXTENSION_NAME, kRequired);
    RegisterRequestedDeviceExtension(VK_KHR_MULTIVIEW_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_FRAGMENT_DENSITY_MAP_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_STORAGE_BUFFER_STORAGE_CLASS_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_16BIT_STORAGE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_MAINTENANCE_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_ASTC_DECODE_MODE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_EXT_TEXTURE_COMPRESSION_ASTC_HDR_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_NV_RAY_TRACING_VALIDATION_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_RAY_QUERY_EXTENSION_NAME, kOptional);
    RegisterRequestedDeviceExtension(VK_KHR_SPIRV_1_4_EXTENSION_NAME, kOptional);

    // We don't actually use this extension, but some runtime components on some platforms
    // can and will fill the validation layers with useless info otherwise if not enabled.
    RegisterRequestedDeviceExtension(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, kOptional);

    if (m_ContextDriver->GenerateSpirvDebugInfoEnabled()) {
        RegisterRequestedDeviceExtension(VK_KHR_SHADER_NON_SEMANTIC_INFO_EXTENSION_NAME, kRequired);
    }

    if (m_ContextDriver->ExtraGpuMemoryTrackingEnabled()) {
        RegisterRequestedDeviceExtension(VK_EXT_DEVICE_MEMORY_REPORT_EXTENSION_NAME, kOptional);
    }
    RegisterRequestedDeviceExtension(VK_EXT_DEVICE_FAULT_EXTENSION_NAME, kOptional);

    {
        // Debug marker extensions.
        // Should be last element in the array.
        // Godot asks for them in dev builds or with --verbose; Runic always does.
        constexpr bool kWantDebugMarkers = true;
        if (kWantDebugMarkers) {
            RegisterRequestedDeviceExtension(VK_EXT_DEBUG_MARKER_EXTENSION_NAME, kOptional);
        }
    }

    RegisterRequestedDeviceExtension(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME, kOptional);

    std::uint32_t deviceExtensionCount = 0;
    VkResult err = vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &deviceExtensionCount, nullptr);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan device extension count (VkResult error {}).", Raw(err)));
    }
    if (deviceExtensionCount == 0) {
        return Core::Fail("Couldn't find any Vulkan device extensions. Do you have a compatible Vulkan installable "
                          "client driver (ICD) installed?");
    }

    std::vector<VkExtensionProperties> deviceExtensions(deviceExtensionCount);
    err =
        vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &deviceExtensionCount, deviceExtensions.data());
    if (err != VK_SUCCESS) {
        return Core::Fail(
            std::format("Couldn't get Vulkan device extension properties (VkResult error {}).", Raw(err)));
    }

    for (std::uint32_t i = 0; i < deviceExtensionCount; i++) {
        RUNIC_LOG_TRACE("RUNIC: vulkan: found device extension {}", deviceExtensions[i].extensionName);
    }

    // Enable all extensions that are supported and requested.
    for (std::uint32_t i = 0; i < deviceExtensionCount; i++) {
        const std::string extensionName(deviceExtensions[i].extensionName);
        if (DeviceExtensionRequested(extensionName)) {
            m_EnabledDeviceExtensionNames.insert(extensionName);
        }
    }

    // Now check our requested extensions.
    for (const auto &[extensionName, required] : m_RequestedDeviceExtensions) {
        if (!m_EnabledDeviceExtensionNames.contains(extensionName)) {
            if (required) {
                return Core::Fail("Required Vulkan device extension " + extensionName + " not found.");
            }
            RUNIC_LOG_DEBUG("RUNIC: vulkan: optional device extension {} not found", extensionName);
        }
    }

    return {};
}

namespace {
// Adreno device IDs: the 5xx family is [0x5000000, 0x6000000), the 6xx family starts at 0x6000000.
constexpr std::uint32_t kAdreno5xxFirstDeviceId = 0x5000000;
constexpr std::uint32_t kAdreno6xxFirstDeviceId = 0x6000000;
constexpr std::uint32_t kAdreno660DeviceId = 0x6060001;
constexpr std::uint32_t kAdrenoComputeAfterDrawFixedDriver = VK_MAKE_VERSION(512, 503, 0);
constexpr std::uint32_t kAdrenoResetDescriptorPoolBrokenDriverBegin = VK_MAKE_VERSION(512u, 597u, 0u);
constexpr std::uint32_t kAdrenoResetDescriptorPoolFixedDriverBegin = VK_MAKE_VERSION(512u, 671u, 0u);
constexpr const char *kTurnipDeviceName = "Turnip";
constexpr const char *kAdrenoUbershaderCrashCompiler = "Compiler Version: EV031.32.02.";
constexpr const char *kPowervrRogueDeviceName = "Rogue";
constexpr const char *kPowervrBxm8256DeviceName = "BXM-8-256";
} // namespace

void VulkanDriver::CheckDriverWorkarounds(const VkPhysicalDeviceProperties &deviceProperties,
                                          const VkPhysicalDeviceDriverPropertiesKHR *driverProperties) {
    // Workaround a driver bug on Adreno 5XX GPUs that causes a crash when
    // there are empty descriptor set layouts placed between non-empty ones.
    m_Adreno5xxEmptyDescriptorSetLayoutWorkaround = deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
                                                    deviceProperties.deviceID >= kAdreno5xxFirstDeviceId &&
                                                    deviceProperties.deviceID < kAdreno6xxFirstDeviceId;

    // Workaround for the Adreno 6XX family of devices.
    //
    // There's a known issue with the Vulkan driver in this family of devices where it'll crash if a dynamic state for
    // drawing is used in a command buffer before a dispatch call is issued. As both dynamic scissor and viewport are
    // basic requirements for the engine to not bake this state into the PSO, the only known way to fix this issue is
    // to reset the command buffer entirely.
    //
    // As the render graph has no built in limitations of whether it'll issue compute work before anything needs to
    // draw on the frame, and there's no guarantee that compute work will never be dependent on rasterization in the
    // future, this workaround will end recording on the current command buffer any time a compute list is encountered
    // after a draw list was executed. A new command buffer will be created afterwards and the appropriate
    // synchronization primitives will be inserted.
    //
    // Executing this workaround has the added cost of synchronization between all the command buffers that are
    // created as well as all the individual submissions. This performance hit is accepted for the sake of being able
    // to support these devices without limiting the design of the renderer.
    //
    // This bug was fixed in driver version 512.503.0, so we only enabled it on devices older than this.
    //
    m_DriverWorkarounds.avoidComputeAfterDraw = deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
                                                deviceProperties.deviceID >= kAdreno6xxFirstDeviceId && // Adreno 6xx
                                                deviceProperties.driverVersion < kAdrenoComputeAfterDrawFixedDriver &&
                                                std::strstr(deviceProperties.deviceName, kTurnipDeviceName) == nullptr;

    // Don't print pipeline compilation errors on Adreno 660, as they are expected to happen on this device with
    // ubershaders. Unhandled error cases will still pop up elsewhere in RD. (eg. when attempting to bind an invalid
    // pipeline.)
    m_DriverWorkarounds.dontPrintOnRenderPipelineCreationFailure =
        deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
        deviceProperties.deviceID == kAdreno660DeviceId && // Adreno 660
        std::strstr(deviceProperties.deviceName, kTurnipDeviceName) == nullptr;

    // Workaround a driver bug on Adreno 730 GPUs that keeps leaking memory on each call to vkResetDescriptorPool.
    // Which eventually run out of memory. In such case we should not be using linear allocated pools
    // Bug introduced in driver 512.597.0 and fixed in 512.671.0.
    // Confirmed by Qualcomm.
    if (m_LinearDescriptorPoolsEnabled) {
        m_LinearDescriptorPoolsEnabled =
            deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
            (deviceProperties.driverVersion < kAdrenoResetDescriptorPoolBrokenDriverBegin ||
             deviceProperties.driverVersion > kAdrenoResetDescriptorPoolFixedDriverBegin);
    }

    if (driverProperties != nullptr) {
        // Workaround for Adreno drivers where ubershaders with a lot of constant literals crash the compiler.
        m_DriverWorkarounds.disableUbershaders =
            deviceProperties.vendorID == ContextDriver::Vendor::kQualcomm &&
            std::strstr(driverProperties->driverInfo, kAdrenoUbershaderCrashCompiler) != nullptr;
    }

    // Workaround for a bug in NVIDIA drivers where submitting a render pass with no bound pipeline and an attachment
    // using the "Don't Care" store operation causes a crash.
    m_DriverWorkarounds.avoidStoreOpDontCareInDrawListWithNoBoundPipeline =
        (deviceProperties.vendorID == ContextDriver::Vendor::kNvidia);

    // Workaround for shader compilers ("libufwriter.so") in PowerVR Rogue GPUs (and some B-Series BXM-8-256) where
    // creating shader modules or pipelines concurrently causes a crash.
    if (deviceProperties.vendorID == ContextDriver::Vendor::kImgtec &&
        (std::strstr(deviceProperties.deviceName, kPowervrRogueDeviceName) != nullptr ||
         std::strstr(deviceProperties.deviceName, kPowervrBxm8256DeviceName) != nullptr)) {
        // Non-null mutex pointer enables the workaround.
        m_PowervrRogueShaderCrashWorkaroundMutex = std::make_unique<std::mutex>();
    }
}

void VulkanDriver::GetDeviceProperties() {
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();

    if (functions.GetPhysicalDeviceProperties2 != nullptr &&
        DeviceExtensionEnabled(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME)) {
        VkPhysicalDeviceProperties2KHR deviceProps = {};
        deviceProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2_KHR;

        VkPhysicalDeviceDriverPropertiesKHR driverProps = {};
        driverProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES_KHR;
        deviceProps.pNext = &driverProps;

        functions.GetPhysicalDeviceProperties2(m_PhysicalDevice, &deviceProps);
        m_PhysicalDeviceProperties = deviceProps.properties;

        CheckDriverWorkarounds(m_PhysicalDeviceProperties, &driverProps);

    } else {
        vkGetPhysicalDeviceProperties(m_PhysicalDevice, &m_PhysicalDeviceProperties);

        CheckDriverWorkarounds(m_PhysicalDeviceProperties, nullptr);
    }
}

Core::Result<void> VulkanDriver::CheckDeviceFeatures() {
    vkGetPhysicalDeviceFeatures(m_PhysicalDevice, &m_PhysicalDeviceFeatures);

    // Check for required features.
    if (!m_PhysicalDeviceFeatures.imageCubeArray || !m_PhysicalDeviceFeatures.independentBlend) {
        std::string errorString = std::format("Your GPU ({}) does not support the following features which are "
                                              "required to use Vulkan-based renderers in Godot:\n\n",
                                              m_ContextDevice.name);
        if (!m_PhysicalDeviceFeatures.imageCubeArray) {
            errorString += "- No support for image cube arrays.\n";
        }
        if (!m_PhysicalDeviceFeatures.independentBlend) {
            errorString += "- No support for independentBlend.\n";
        }
        errorString +=
            "\nThis is usually a hardware limitation, so updating graphics drivers won't help in most cases.";

        // Godot shows this in an alert; Runic returns it to the caller, which reports it.
        return Core::Fail(std::move(errorString));
    }

    // Opt-in to the features we actually need/use. These can be changed in the future.
    // We do this for multiple reasons:
    //
    //	1. Certain features (like sparse* stuff) cause unnecessary internal driver allocations.
    //	2. Others like shaderStorageImageMultisample are a huge red flag
    //	   (MSAA + Storage is rarely needed).
    //	3. Most features when turned off aren't actually off (we just promise the driver not to use them)
    //	   and it is validation what will complain. This allows us to target a minimum baseline.
    //
    // TODO: Allow the user to override these settings (i.e. turn off more stuff) using profiles
    // so they can target a broad range of HW. For example Mali HW does not have
    // shaderClipDistance/shaderCullDistance; thus validation would complain if such feature is used;
    // allowing them to fix the problem without even owning Mali HW to test on.
    //
    // The excluded features are:
    // - robustBufferAccess (can hamper performance on some hardware)
    // - occlusionQueryPrecise
    // - pipelineStatisticsQuery
    // - shaderStorageImageMultisample (unsupported by Intel Arc, prevents from using MSAA storage accidentally)
    // - shaderResourceResidency
    // - sparseBinding (we don't use sparse features and enabling them cause extra internal allocations inside the
    //   Vulkan driver we don't need)
    // - sparseResidencyBuffer
    // - sparseResidencyImage2D
    // - sparseResidencyImage3D
    // - sparseResidency2Samples
    // - sparseResidency4Samples
    // - sparseResidency8Samples
    // - sparseResidency16Samples
    // - sparseResidencyAliased
    // - inheritedQueries

    const auto enableIf = [this](VkBool32 VkPhysicalDeviceFeatures::*feature) {
        if (m_PhysicalDeviceFeatures.*feature) {
            m_RequestedDeviceFeatures.*feature = m_PhysicalDeviceFeatures.*feature;
        }
    };

    m_RequestedDeviceFeatures = {};
    enableIf(&VkPhysicalDeviceFeatures::fullDrawIndexUint32);
    enableIf(&VkPhysicalDeviceFeatures::imageCubeArray);
    enableIf(&VkPhysicalDeviceFeatures::independentBlend);
    enableIf(&VkPhysicalDeviceFeatures::geometryShader);
    enableIf(&VkPhysicalDeviceFeatures::tessellationShader);
    enableIf(&VkPhysicalDeviceFeatures::sampleRateShading);
    enableIf(&VkPhysicalDeviceFeatures::dualSrcBlend);
    enableIf(&VkPhysicalDeviceFeatures::logicOp);
    enableIf(&VkPhysicalDeviceFeatures::multiDrawIndirect);
    enableIf(&VkPhysicalDeviceFeatures::drawIndirectFirstInstance);
    enableIf(&VkPhysicalDeviceFeatures::depthClamp);
    enableIf(&VkPhysicalDeviceFeatures::depthBiasClamp);
    enableIf(&VkPhysicalDeviceFeatures::fillModeNonSolid);
    enableIf(&VkPhysicalDeviceFeatures::depthBounds);
    enableIf(&VkPhysicalDeviceFeatures::wideLines);
    enableIf(&VkPhysicalDeviceFeatures::largePoints);
    enableIf(&VkPhysicalDeviceFeatures::alphaToOne);
    enableIf(&VkPhysicalDeviceFeatures::multiViewport);
    enableIf(&VkPhysicalDeviceFeatures::samplerAnisotropy);
    enableIf(&VkPhysicalDeviceFeatures::textureCompressionETC2);
    enableIf(&VkPhysicalDeviceFeatures::textureCompressionASTC_LDR);
    enableIf(&VkPhysicalDeviceFeatures::textureCompressionBC);
    enableIf(&VkPhysicalDeviceFeatures::vertexPipelineStoresAndAtomics);
    enableIf(&VkPhysicalDeviceFeatures::fragmentStoresAndAtomics);
    enableIf(&VkPhysicalDeviceFeatures::shaderTessellationAndGeometryPointSize);
    enableIf(&VkPhysicalDeviceFeatures::shaderImageGatherExtended);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageExtendedFormats);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageReadWithoutFormat);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageWriteWithoutFormat);
    enableIf(&VkPhysicalDeviceFeatures::shaderUniformBufferArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderSampledImageArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageBufferArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderStorageImageArrayDynamicIndexing);
    enableIf(&VkPhysicalDeviceFeatures::shaderClipDistance);
    enableIf(&VkPhysicalDeviceFeatures::shaderCullDistance);
    enableIf(&VkPhysicalDeviceFeatures::shaderFloat64);
    enableIf(&VkPhysicalDeviceFeatures::shaderInt64);
    enableIf(&VkPhysicalDeviceFeatures::shaderInt16);
    enableIf(&VkPhysicalDeviceFeatures::shaderResourceMinLod);
    enableIf(&VkPhysicalDeviceFeatures::variableMultisampleRate);

    return {};
}

namespace {
std::uint32_t AlignUp(std::uint32_t size, std::uint32_t alignment) {
    return (size + (alignment - 1)) & ~(alignment - 1);
}

// Chains a Vulkan structure in front of the others (Godot's x.pNext = next; next = &x).
template <class T> void ChainFront(T &structure, VkStructureType type, void *&next) {
    structure.sType = type;
    structure.pNext = next;
    next = &structure;
}
} // namespace

Core::Result<void> VulkanDriver::CheckDeviceCapabilities() {
    // Fill device family and version.
    m_DeviceCapabilities.deviceFamily = DeviceFamily::Vulkan;
    m_DeviceCapabilities.versionMajor = VK_API_VERSION_MAJOR(m_PhysicalDeviceProperties.apiVersion);
    m_DeviceCapabilities.versionMinor = VK_API_VERSION_MINOR(m_PhysicalDeviceProperties.apiVersion);

    // Cache extension availability we query often.
    m_FramebufferDepthResolve = DeviceExtensionEnabled(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);

    bool useFdmOffsets = false;
    if (VulkanHooks::GetSingleton() != nullptr) {
        useFdmOffsets = VulkanHooks::GetSingleton()->UseFragmentDensityOffsets();
    }

    // References:
    // https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VK_KHR_multiview.html
    // https://www.khronos.org/blog/vulkan-subgroup-tutorial
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (functions.GetPhysicalDeviceFeatures2 != nullptr) {
        // We must check that the corresponding extension is present before assuming a feature as enabled.
        // See also: https://github.com/godotengine/godot/issues/65409

        void *nextFeatures = nullptr;
        VkPhysicalDeviceVulkan12Features deviceFeaturesVk12 = {};
        VkPhysicalDeviceShaderFloat16Int8FeaturesKHR shaderFeatures = {};
        VkPhysicalDeviceBufferDeviceAddressFeaturesKHR bufferDeviceAddressFeatures = {};
        VkPhysicalDeviceVulkanMemoryModelFeaturesKHR vulkanMemoryModelFeatures = {};
        VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsrFeatures = {};
        VkPhysicalDeviceFragmentDensityMapFeaturesEXT fdmFeatures = {};
        VkPhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM fdmoFeaturesQcom = {};
        VkPhysicalDevice16BitStorageFeaturesKHR storageFeature = {};
        VkPhysicalDeviceMultiviewFeatures multiviewFeatures = {};
        VkPhysicalDevicePipelineCreationCacheControlFeatures pipelineCacheControlFeatures = {};
        VkPhysicalDeviceVulkanMemoryModelFeatures memoryModelFeatures = {};
        VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationStructureFeatures = {};
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR raytracingPipelineFeatures = {};
        VkPhysicalDeviceSynchronization2FeaturesKHR sync2Features = {};
        VkPhysicalDeviceRayTracingValidationFeaturesNV raytracingValidationFeatures = {};
        VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures = {};

        const bool use12Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_2;
        if (use12Features) {
            ChainFront(deviceFeaturesVk12, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, nextFeatures);
        } else {
            if (DeviceExtensionEnabled(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
                ChainFront(shaderFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR,
                           nextFeatures);
            }
            if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
                ChainFront(bufferDeviceAddressFeatures,
                           VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_KHR, nextFeatures);
            }
            if (DeviceExtensionEnabled(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME)) {
                ChainFront(vulkanMemoryModelFeatures,
                           VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES_KHR, nextFeatures);
            }
        }

        if (DeviceExtensionEnabled(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
            ChainFront(fsrFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME)) {
            ChainFront(fdmFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT, nextFeatures);
        }

        if (useFdmOffsets && DeviceExtensionEnabled(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME)) {
            ChainFront(fdmoFeaturesQcom, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_FEATURES_QCOM,
                       nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_16BIT_STORAGE_EXTENSION_NAME)) {
            ChainFront(storageFeature, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES_KHR, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_MULTIVIEW_EXTENSION_NAME)) {
            ChainFront(multiviewFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) {
            ChainFront(pipelineCacheControlFeatures,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
            ChainFront(memoryModelFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES,
                       nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)) {
            ChainFront(accelerationStructureFeatures,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME)) {
            ChainFront(raytracingPipelineFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR,
                       nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_NV_RAY_TRACING_VALIDATION_EXTENSION_NAME)) {
            ChainFront(raytracingValidationFeatures,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME)) {
            ChainFront(sync2Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES, nextFeatures);
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_QUERY_EXTENSION_NAME)) {
            ChainFront(rayQueryFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, nextFeatures);
        }

        VkPhysicalDeviceFeatures2 deviceFeatures2 = {};
        deviceFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        deviceFeatures2.pNext = nextFeatures;
        functions.GetPhysicalDeviceFeatures2(m_PhysicalDevice, &deviceFeatures2);

        if (use12Features) {
            if (DeviceExtensionEnabled(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
                m_ShaderCapabilities.shaderFloat16IsSupported = deviceFeaturesVk12.shaderFloat16;
                m_ShaderCapabilities.shaderInt8IsSupported = deviceFeaturesVk12.shaderInt8;
            }
            if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
                m_BufferDeviceAddressSupport = deviceFeaturesVk12.bufferDeviceAddress;
            }
            if (DeviceExtensionEnabled(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME)) {
                m_VulkanMemoryModelSupport = deviceFeaturesVk12.vulkanMemoryModel;
                m_VulkanMemoryModelDeviceScopeSupport = deviceFeaturesVk12.vulkanMemoryModelDeviceScope;
            }
        } else {
            if (DeviceExtensionEnabled(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME)) {
                m_ShaderCapabilities.shaderFloat16IsSupported = shaderFeatures.shaderFloat16;
                m_ShaderCapabilities.shaderInt8IsSupported = shaderFeatures.shaderInt8;
            }
            if (DeviceExtensionEnabled(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
                m_BufferDeviceAddressSupport = bufferDeviceAddressFeatures.bufferDeviceAddress;
            }
            if (DeviceExtensionEnabled(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME)) {
                m_VulkanMemoryModelSupport = vulkanMemoryModelFeatures.vulkanMemoryModel;
                m_VulkanMemoryModelDeviceScopeSupport = vulkanMemoryModelFeatures.vulkanMemoryModelDeviceScope;
            }
        }

        if (DeviceExtensionEnabled(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME)) {
            m_FsrCapabilities.pipelineSupported = fsrFeatures.pipelineFragmentShadingRate;
            m_FsrCapabilities.primitiveSupported = fsrFeatures.primitiveFragmentShadingRate;
            m_FsrCapabilities.attachmentSupported = fsrFeatures.attachmentFragmentShadingRate;
        }

        if (DeviceExtensionEnabled(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME)) {
            m_FdmCapabilities.attachmentSupported = fdmFeatures.fragmentDensityMap;
            m_FdmCapabilities.dynamicAttachmentSupported = fdmFeatures.fragmentDensityMapDynamic;
            m_FdmCapabilities.nonSubsampledImagesSupported = fdmFeatures.fragmentDensityMapNonSubsampledImages;
        }

        if (DeviceExtensionEnabled(VK_QCOM_FRAGMENT_DENSITY_MAP_OFFSET_EXTENSION_NAME)) {
            m_FdmCapabilities.offsetSupported = fdmoFeaturesQcom.fragmentDensityMapOffset;
        }

        // Multiple VRS techniques can't co-exist during the existence of one device, so we must
        // choose one at creation time and only report one of them as available.
        ChooseVrsCapabilities();

        if (DeviceExtensionEnabled(VK_KHR_MULTIVIEW_EXTENSION_NAME)) {
            m_MultiviewCapabilities.isSupported = multiviewFeatures.multiview;
            m_MultiviewCapabilities.geometryShaderIsSupported = multiviewFeatures.multiviewGeometryShader;
            m_MultiviewCapabilities.tessellationShaderIsSupported = multiviewFeatures.multiviewTessellationShader;
        }

        if (DeviceExtensionEnabled(VK_KHR_16BIT_STORAGE_EXTENSION_NAME)) {
            m_StorageBufferCapabilities.storageBuffer16BitAccessIsSupported = storageFeature.storageBuffer16BitAccess;
            m_StorageBufferCapabilities.uniformAndStorageBuffer16BitAccessIsSupported =
                storageFeature.uniformAndStorageBuffer16BitAccess;
            m_StorageBufferCapabilities.storagePushConstant16IsSupported = storageFeature.storagePushConstant16;
            m_StorageBufferCapabilities.storageInputOutput16 = storageFeature.storageInputOutput16;
        }

        if (DeviceExtensionEnabled(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) {
            m_PipelineCacheControlSupport = pipelineCacheControlFeatures.pipelineCreationCacheControl;
        }

        if (DeviceExtensionEnabled(VK_EXT_DEVICE_FAULT_EXTENSION_NAME)) {
            m_DeviceFaultSupport = true;
        }
        if (DeviceExtensionEnabled(VK_EXT_DEVICE_MEMORY_REPORT_EXTENSION_NAME)) {
            m_DeviceMemoryReportSupport = true;
        }

        if (DeviceExtensionEnabled(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)) {
            m_AccelerationStructureCapabilities.accelerationStructureSupport =
                accelerationStructureFeatures.accelerationStructure;
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME)) {
            m_RaytracingCapabilities.raytracingPipelineSupport = raytracingPipelineFeatures.rayTracingPipeline;
            m_RaytracingCapabilities.validation = raytracingValidationFeatures.rayTracingValidation;
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_QUERY_EXTENSION_NAME)) {
            m_RayQuerySupport = rayQueryFeatures.rayQuery;
        }
    }

    if (functions.GetPhysicalDeviceProperties2 != nullptr) {
        void *nextProperties = nullptr;
        VkPhysicalDeviceFragmentShadingRatePropertiesKHR fsrProperties = {};
        VkPhysicalDeviceFragmentDensityMapPropertiesEXT fdmProperties = {};
        VkPhysicalDeviceFragmentDensityMapOffsetPropertiesQCOM fdmoProperties = {};
        VkPhysicalDeviceMultiviewProperties multiviewProperties = {};
        VkPhysicalDeviceSubgroupProperties subgroupProperties = {};
        VkPhysicalDeviceSubgroupSizeControlProperties subgroupSizeControlProperties = {};
        VkPhysicalDeviceAccelerationStructurePropertiesKHR accelerationStructureProperties = {};
        VkPhysicalDeviceRayTracingPipelinePropertiesKHR raytracingProperties = {};
        VkPhysicalDeviceProperties2 physicalDeviceProperties2 = {};

        const bool use11Properties = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_1;
        if (use11Properties) {
            ChainFront(subgroupProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, nextProperties);

            m_SubgroupCapabilities.sizeControlIsSupported =
                DeviceExtensionEnabled(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME);
            if (m_SubgroupCapabilities.sizeControlIsSupported) {
                ChainFront(subgroupSizeControlProperties,
                           VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES, nextProperties);
            }
        }

        if (m_MultiviewCapabilities.isSupported) {
            ChainFront(multiviewProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES, nextProperties);
        }

        if (m_FsrCapabilities.attachmentSupported) {
            ChainFront(fsrProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR,
                       nextProperties);
        }

        if (m_FdmCapabilities.attachmentSupported) {
            ChainFront(fdmProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_PROPERTIES_EXT,
                       nextProperties);
        }

        if (m_FdmCapabilities.offsetSupported) {
            ChainFront(fdmoProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_PROPERTIES_QCOM,
                       nextProperties);
        }

        if (m_AccelerationStructureCapabilities.accelerationStructureSupport) {
            ChainFront(accelerationStructureProperties,
                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR, nextProperties);
        }

        if (m_RaytracingCapabilities.raytracingPipelineSupport) {
            ChainFront(raytracingProperties, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR,
                       nextProperties);
        }

        physicalDeviceProperties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        physicalDeviceProperties2.pNext = nextProperties;
        functions.GetPhysicalDeviceProperties2(m_PhysicalDevice, &physicalDeviceProperties2);

        m_SubgroupCapabilities.size = subgroupProperties.subgroupSize;
        m_SubgroupCapabilities.minSize = subgroupProperties.subgroupSize;
        m_SubgroupCapabilities.maxSize = subgroupProperties.subgroupSize;
        m_SubgroupCapabilities.supportedStages = subgroupProperties.supportedStages;
        m_SubgroupCapabilities.supportedOperations = subgroupProperties.supportedOperations;

        // Note: quadOperationsInAllStages will be true if:
        // - supportedStages has VK_SHADER_STAGE_ALL_GRAPHICS + VK_SHADER_STAGE_COMPUTE_BIT.
        // - supportedOperations has VK_SUBGROUP_FEATURE_QUAD_BIT.
        m_SubgroupCapabilities.quadOperationsInAllStages = subgroupProperties.quadOperationsInAllStages;

        if (m_SubgroupCapabilities.sizeControlIsSupported &&
            (subgroupSizeControlProperties.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT)) {
            m_SubgroupCapabilities.minSize = subgroupSizeControlProperties.minSubgroupSize;
            m_SubgroupCapabilities.maxSize = subgroupSizeControlProperties.maxSubgroupSize;
        }

        if (m_FsrCapabilities.pipelineSupported || m_FsrCapabilities.primitiveSupported ||
            m_FsrCapabilities.attachmentSupported) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Shading Rate supported:");
            if (m_FsrCapabilities.pipelineSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   Pipeline fragment shading rate");
            }
            if (m_FsrCapabilities.primitiveSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   Primitive fragment shading rate");
            }
            if (m_FsrCapabilities.attachmentSupported) {
                // TODO: Expose these somehow to the end user.
                m_FsrCapabilities.minTexelSize.x =
                    static_cast<int>(fsrProperties.minFragmentShadingRateAttachmentTexelSize.width);
                m_FsrCapabilities.minTexelSize.y =
                    static_cast<int>(fsrProperties.minFragmentShadingRateAttachmentTexelSize.height);
                m_FsrCapabilities.maxTexelSize.x =
                    static_cast<int>(fsrProperties.maxFragmentShadingRateAttachmentTexelSize.width);
                m_FsrCapabilities.maxTexelSize.y =
                    static_cast<int>(fsrProperties.maxFragmentShadingRateAttachmentTexelSize.height);
                m_FsrCapabilities.maxFragmentSize.x =
                    static_cast<int>(fsrProperties.maxFragmentSize.width); // either 4 or 8
                m_FsrCapabilities.maxFragmentSize.y =
                    static_cast<int>(fsrProperties.maxFragmentSize.height); // generally the same as width

                RUNIC_LOG_DEBUG("RUNIC: vulkan:   Attachment fragment shading rate, min texel size: ({}, {}), max "
                                "texel size: ({}, {}), max fragment size: ({}, {})",
                                m_FsrCapabilities.minTexelSize.x, m_FsrCapabilities.minTexelSize.y,
                                m_FsrCapabilities.maxTexelSize.x, m_FsrCapabilities.maxTexelSize.y,
                                m_FsrCapabilities.maxFragmentSize.x, m_FsrCapabilities.maxFragmentSize.y);
            }

        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Variable Rate Shading not supported");
        }

        if (m_FdmCapabilities.attachmentSupported || m_FdmCapabilities.dynamicAttachmentSupported ||
            m_FdmCapabilities.nonSubsampledImagesSupported) {
            m_FdmCapabilities.minTexelSize.x = static_cast<int>(fdmProperties.minFragmentDensityTexelSize.width);
            m_FdmCapabilities.minTexelSize.y = static_cast<int>(fdmProperties.minFragmentDensityTexelSize.height);
            m_FdmCapabilities.maxTexelSize.x = static_cast<int>(fdmProperties.maxFragmentDensityTexelSize.width);
            m_FdmCapabilities.maxTexelSize.y = static_cast<int>(fdmProperties.maxFragmentDensityTexelSize.height);
            m_FdmCapabilities.invocationsSupported = fdmProperties.fragmentDensityInvocations;

            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map supported, min texel size: ({}, {}), max "
                            "texel size: ({}, {})",
                            m_FdmCapabilities.minTexelSize.x, m_FdmCapabilities.minTexelSize.y,
                            m_FdmCapabilities.maxTexelSize.x, m_FdmCapabilities.maxTexelSize.y);

            if (m_FdmCapabilities.dynamicAttachmentSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   - dynamic fragment density map supported");
            }

            if (m_FdmCapabilities.nonSubsampledImagesSupported) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan:   - non-subsampled images supported");
            }
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map not supported");
        }

        if (m_FdmCapabilities.offsetSupported) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map Offset supported");

            m_FdmCapabilities.offsetGranularity.x =
                static_cast<int>(fdmoProperties.fragmentDensityOffsetGranularity.width);
            m_FdmCapabilities.offsetGranularity.y =
                static_cast<int>(fdmoProperties.fragmentDensityOffsetGranularity.height);

            RUNIC_LOG_DEBUG("RUNIC: vulkan:   Offset granularity: ({}, {})", m_FdmCapabilities.offsetGranularity.x,
                            m_FdmCapabilities.offsetGranularity.y);
        } else if (useFdmOffsets) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Fragment Density Map Offset not supported");
        }

        if (m_MultiviewCapabilities.isSupported) {
            m_MultiviewCapabilities.maxViewCount = multiviewProperties.maxMultiviewViewCount;
            m_MultiviewCapabilities.maxInstanceCount = multiviewProperties.maxMultiviewInstanceIndex;

            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan multiview supported:");
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   max view count: {}", m_MultiviewCapabilities.maxViewCount);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   max instances: {}", m_MultiviewCapabilities.maxInstanceCount);
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan multiview not supported");
        }

        RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan subgroup:");
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   size: {}", m_SubgroupCapabilities.size);
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   min size: {}", m_SubgroupCapabilities.minSize);
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   max size: {}", m_SubgroupCapabilities.maxSize);
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   stages: {}", m_SubgroupCapabilities.SupportedStagesDesc());
        RUNIC_LOG_DEBUG("RUNIC: vulkan:   supported ops: {}", m_SubgroupCapabilities.SupportedOperationsDesc());
        if (m_SubgroupCapabilities.quadOperationsInAllStages) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   quad operations in all stages");
        }

        if (m_AccelerationStructureCapabilities.accelerationStructureSupport) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Acceleration Structure supported");
            m_AccelerationStructureCapabilities.minAccelerationStructureScratchOffsetAlignment =
                accelerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   min acceleration structure scratch offset alignment: {}",
                            m_AccelerationStructureCapabilities.minAccelerationStructureScratchOffsetAlignment);
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Acceleration Structure not supported");
        }

        if (m_RaytracingCapabilities.raytracingPipelineSupport) {
            m_RaytracingCapabilities.shaderGroupHandleSize = raytracingProperties.shaderGroupHandleSize;
            m_RaytracingCapabilities.shaderGroupHandleAlignment = raytracingProperties.shaderGroupHandleAlignment;
            m_RaytracingCapabilities.shaderGroupHandleSizeAligned = AlignUp(
                m_RaytracingCapabilities.shaderGroupHandleSize, m_RaytracingCapabilities.shaderGroupHandleAlignment);
            m_RaytracingCapabilities.shaderGroupBaseAlignment = raytracingProperties.shaderGroupBaseAlignment;

            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Raytracing supported");
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group handle size: {}",
                            m_RaytracingCapabilities.shaderGroupHandleSize);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group handle alignment: {}",
                            m_RaytracingCapabilities.shaderGroupHandleAlignment);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group handle size aligned: {}",
                            m_RaytracingCapabilities.shaderGroupHandleSizeAligned);
            RUNIC_LOG_DEBUG("RUNIC: vulkan:   shader group base alignment: {}",
                            m_RaytracingCapabilities.shaderGroupBaseAlignment);
        } else {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: - Vulkan Raytracing not supported");
        }
    }

    return {};
}

void VulkanDriver::ChooseVrsCapabilities() {
    const bool preferFdmOnQualcomm = m_PhysicalDeviceProperties.vendorID == ContextDriver::Vendor::kQualcomm;
    if (m_FdmCapabilities.attachmentSupported && (!m_FsrCapabilities.attachmentSupported || preferFdmOnQualcomm)) {
        // If available, we prefer using fragment density maps on Qualcomm as they adjust tile distribution when using
        // this technique. Performance as a result is higher than when using fragment shading rate.
        m_FsrCapabilities = FragmentShadingRateCapabilities();
    } else if (m_FsrCapabilities.attachmentSupported) {
        // Disable any possibility of fragment density maps being used.
        m_FdmCapabilities = FragmentDensityMapCapabilities();
    } else {
        // Do not report or enable any VRS capabilities if attachment is not supported.
        m_FsrCapabilities = FragmentShadingRateCapabilities();
        m_FdmCapabilities = FragmentDensityMapCapabilities();
    }
}

Core::Result<void> VulkanDriver::AddQueueCreateInfo(std::vector<VkDeviceQueueCreateInfo> &queueCreateInfo) {
    const auto queueFamilyCount = static_cast<std::uint32_t>(m_QueueFamilyProperties.size());
    m_QueueFamilies.resize(queueFamilyCount);

    const VkQueueFlags queueFlagsMask = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
    constexpr std::uint32_t kMaxQueueCountPerFamily = 1;
    static const float kQueuePriorities[kMaxQueueCountPerFamily] = {};
    for (std::uint32_t i = 0; i < queueFamilyCount; i++) {
        if ((m_QueueFamilyProperties[i].queueFlags & queueFlagsMask) == 0) {
            // We ignore creating queues in families that don't support any of the operations we require.
            continue;
        }

        VkDeviceQueueCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        createInfo.queueFamilyIndex = i;
        createInfo.queueCount = std::min(m_QueueFamilyProperties[i].queueCount, kMaxQueueCountPerFamily);
        createInfo.pQueuePriorities = kQueuePriorities;
        queueCreateInfo.push_back(createInfo);

        // Prepare the vectors where the queues will be filled out.
        m_QueueFamilies[i] = std::vector<Queue>(createInfo.queueCount);
    }

    return {};
}

Core::Result<void> VulkanDriver::InitializeDevice(const std::vector<VkDeviceQueueCreateInfo> &queueCreateInfo) {
    std::vector<const char *> enabledExtensionNames;
    enabledExtensionNames.reserve(m_EnabledDeviceExtensionNames.size());
    for (const std::string &extensionName : m_EnabledDeviceExtensionNames) {
        enabledExtensionNames.push_back(extensionName.c_str());
    }

    void *createInfoNext = nullptr;
    VkPhysicalDeviceShaderFloat16Int8FeaturesKHR shaderFeatures = {};
    shaderFeatures.shaderFloat16 = m_ShaderCapabilities.shaderFloat16IsSupported;
    shaderFeatures.shaderInt8 = m_ShaderCapabilities.shaderInt8IsSupported;
    ChainFront(shaderFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR, createInfoNext);

    VkPhysicalDeviceBufferDeviceAddressFeaturesKHR bufferDeviceAddressFeatures = {};
    if (m_BufferDeviceAddressSupport) {
        bufferDeviceAddressFeatures.bufferDeviceAddress = m_BufferDeviceAddressSupport;
        ChainFront(bufferDeviceAddressFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceVulkanMemoryModelFeaturesKHR vulkanMemoryModelFeatures = {};
    if (m_VulkanMemoryModelSupport && m_VulkanMemoryModelDeviceScopeSupport) {
        vulkanMemoryModelFeatures.vulkanMemoryModel = m_VulkanMemoryModelSupport;
        vulkanMemoryModelFeatures.vulkanMemoryModelDeviceScope = m_VulkanMemoryModelDeviceScopeSupport;
        ChainFront(vulkanMemoryModelFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceFragmentShadingRateFeaturesKHR fsrFeatures = {};
    if (m_FsrCapabilities.pipelineSupported || m_FsrCapabilities.primitiveSupported ||
        m_FsrCapabilities.attachmentSupported) {
        fsrFeatures.pipelineFragmentShadingRate = m_FsrCapabilities.pipelineSupported;
        fsrFeatures.primitiveFragmentShadingRate = m_FsrCapabilities.primitiveSupported;
        fsrFeatures.attachmentFragmentShadingRate = m_FsrCapabilities.attachmentSupported;
        ChainFront(fsrFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR, createInfoNext);
    }

    VkPhysicalDeviceFragmentDensityMapFeaturesEXT fdmFeatures = {};
    if (m_FdmCapabilities.attachmentSupported || m_FdmCapabilities.dynamicAttachmentSupported ||
        m_FdmCapabilities.nonSubsampledImagesSupported) {
        fdmFeatures.fragmentDensityMap = m_FdmCapabilities.attachmentSupported;
        fdmFeatures.fragmentDensityMapDynamic = m_FdmCapabilities.dynamicAttachmentSupported;
        fdmFeatures.fragmentDensityMapNonSubsampledImages = m_FdmCapabilities.nonSubsampledImagesSupported;
        ChainFront(fdmFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT, createInfoNext);
    }

    VkPhysicalDeviceFragmentDensityMapOffsetFeaturesQCOM fdmOffsetFeatures = {};
    if (m_FdmCapabilities.offsetSupported) {
        fdmOffsetFeatures.fragmentDensityMapOffset = VK_TRUE;
        ChainFront(fdmOffsetFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_FEATURES_QCOM,
                   createInfoNext);
    }

    VkPhysicalDevicePipelineCreationCacheControlFeatures pipelineCacheControlFeatures = {};
    if (m_PipelineCacheControlSupport) {
        pipelineCacheControlFeatures.pipelineCreationCacheControl = m_PipelineCacheControlSupport;
        ChainFront(pipelineCacheControlFeatures,
                   VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES, createInfoNext);
    }

    VkPhysicalDeviceFaultFeaturesEXT deviceFaultFeatures = {};
    if (m_DeviceFaultSupport) {
        ChainFront(deviceFaultFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT, createInfoNext);
    }

    VkDeviceDeviceMemoryReportCreateInfoEXT memoryReportInfo = {};
    if (m_DeviceMemoryReportSupport) {
        memoryReportInfo.pfnUserCallback = VulkanContext::MemoryReportCallback;
        memoryReportInfo.flags = 0;
        memoryReportInfo.pUserData = this;
        ChainFront(memoryReportInfo, VK_STRUCTURE_TYPE_DEVICE_DEVICE_MEMORY_REPORT_CREATE_INFO_EXT, createInfoNext);
    }

    VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationStructureFeatures = {};
    if (m_AccelerationStructureCapabilities.accelerationStructureSupport) {
        accelerationStructureFeatures.accelerationStructure =
            m_AccelerationStructureCapabilities.accelerationStructureSupport;
        ChainFront(accelerationStructureFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceRayTracingPipelineFeaturesKHR raytracingPipelineFeatures = {};
    if (m_RaytracingCapabilities.raytracingPipelineSupport) {
        raytracingPipelineFeatures.rayTracingPipeline = m_RaytracingCapabilities.raytracingPipelineSupport;
        ChainFront(raytracingPipelineFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR,
                   createInfoNext);
    }

    VkPhysicalDeviceRayTracingValidationFeaturesNV raytracingValidationFeatures = {};
    if (m_RaytracingCapabilities.validation) {
        raytracingValidationFeatures.rayTracingValidation = m_RaytracingCapabilities.validation;
        ChainFront(raytracingValidationFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_VALIDATION_FEATURES_NV,
                   createInfoNext);
    }

    VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures = {};
    if (m_RayQuerySupport) {
        rayQueryFeatures.rayQuery = m_RayQuerySupport;
        ChainFront(rayQueryFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, createInfoNext);
    }

    VkPhysicalDeviceVulkan11Features vulkan11Features = {};
    VkPhysicalDevice16BitStorageFeaturesKHR storageFeatures = {};
    VkPhysicalDeviceMultiviewFeatures multiviewFeatures = {};
    const bool enable12Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_2;
    if (enable12Features) {
        // In Vulkan 1.2 and newer we use a newer struct to enable various features.
        vulkan11Features.storageBuffer16BitAccess = m_StorageBufferCapabilities.storageBuffer16BitAccessIsSupported;
        vulkan11Features.uniformAndStorageBuffer16BitAccess =
            m_StorageBufferCapabilities.uniformAndStorageBuffer16BitAccessIsSupported;
        vulkan11Features.storagePushConstant16 = m_StorageBufferCapabilities.storagePushConstant16IsSupported;
        vulkan11Features.storageInputOutput16 = m_StorageBufferCapabilities.storageInputOutput16;
        vulkan11Features.multiview = m_MultiviewCapabilities.isSupported;
        vulkan11Features.multiviewGeometryShader = m_MultiviewCapabilities.geometryShaderIsSupported;
        vulkan11Features.multiviewTessellationShader = m_MultiviewCapabilities.tessellationShaderIsSupported;
        vulkan11Features.variablePointersStorageBuffer = VK_FALSE;
        vulkan11Features.variablePointers = VK_FALSE;
        vulkan11Features.protectedMemory = VK_FALSE;
        vulkan11Features.samplerYcbcrConversion = VK_FALSE;
        vulkan11Features.shaderDrawParameters = VK_FALSE;
        ChainFront(vulkan11Features, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, createInfoNext);
    } else {
        // On Vulkan 1.0 and 1.1 we use our older structs to initialize these features.
        storageFeatures.storageBuffer16BitAccess = m_StorageBufferCapabilities.storageBuffer16BitAccessIsSupported;
        storageFeatures.uniformAndStorageBuffer16BitAccess =
            m_StorageBufferCapabilities.uniformAndStorageBuffer16BitAccessIsSupported;
        storageFeatures.storagePushConstant16 = m_StorageBufferCapabilities.storagePushConstant16IsSupported;
        storageFeatures.storageInputOutput16 = m_StorageBufferCapabilities.storageInputOutput16;
        ChainFront(storageFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES_KHR, createInfoNext);

        const bool enable11Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_1;
        if (enable11Features) {
            multiviewFeatures.multiview = m_MultiviewCapabilities.isSupported;
            multiviewFeatures.multiviewGeometryShader = m_MultiviewCapabilities.geometryShaderIsSupported;
            multiviewFeatures.multiviewTessellationShader = m_MultiviewCapabilities.tessellationShaderIsSupported;
            ChainFront(multiviewFeatures, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, createInfoNext);
        }
    }

    VkDeviceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = createInfoNext;
    createInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueCreateInfo.size());
    createInfo.pQueueCreateInfos = queueCreateInfo.data();
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(enabledExtensionNames.size());
    createInfo.ppEnabledExtensionNames = enabledExtensionNames.data();
    createInfo.pEnabledFeatures = &m_RequestedDeviceFeatures;

    if (VulkanHooks::GetSingleton() != nullptr) {
        const bool deviceCreated = VulkanHooks::GetSingleton()->CreateVulkanDevice(&createInfo, &m_VkDevice);
        if (!deviceCreated) {
            return Core::Fail("Couldn't create a Vulkan device through the VulkanHooks singleton.");
        }
    } else {
        const VkResult err = vkCreateDevice(m_PhysicalDevice, &createInfo,
                                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DEVICE), &m_VkDevice);
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't create Vulkan device (VkResult error {}).", Raw(err)));
        }
    }

    for (std::uint32_t i = 0; i < m_QueueFamilies.size(); i++) {
        for (std::uint32_t j = 0; j < m_QueueFamilies[i].size(); j++) {
            vkGetDeviceQueue(m_VkDevice, i, j, &m_QueueFamilies[i][j].queue);
        }
    }

    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (functions.GetDeviceProcAddr != nullptr) {
        const auto load = [&](auto &function, const char *name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(
                functions.GetDeviceProcAddr(m_VkDevice, name));
        };
        load(m_DeviceFunctions.CreateSwapchainKHR, "vkCreateSwapchainKHR");
        load(m_DeviceFunctions.DestroySwapchainKHR, "vkDestroySwapchainKHR");
        load(m_DeviceFunctions.GetSwapchainImagesKHR, "vkGetSwapchainImagesKHR");
        load(m_DeviceFunctions.AcquireNextImageKHR, "vkAcquireNextImageKHR");
        load(m_DeviceFunctions.QueuePresentKHR, "vkQueuePresentKHR");

        if (DeviceExtensionEnabled(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CreateRenderPass2KHR, "vkCreateRenderPass2KHR");
            load(m_DeviceFunctions.EndRenderPass2KHR, "vkCmdEndRenderPass2KHR");
        }

        // Debug marker extensions.
        if (DeviceExtensionEnabled(VK_EXT_DEBUG_MARKER_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CmdDebugMarkerBeginEXT, "vkCmdDebugMarkerBeginEXT");
            load(m_DeviceFunctions.CmdDebugMarkerEndEXT, "vkCmdDebugMarkerEndEXT");
            load(m_DeviceFunctions.CmdDebugMarkerInsertEXT, "vkCmdDebugMarkerInsertEXT");
            load(m_DeviceFunctions.DebugMarkerSetObjectNameEXT, "vkDebugMarkerSetObjectNameEXT");
        }

        // Debug device fault extension.
        if (m_DeviceFaultSupport) {
            load(m_DeviceFunctions.GetDeviceFaultInfoEXT, "vkGetDeviceFaultInfoEXT");
        }

        // Device raytracing extensions.
        if (DeviceExtensionEnabled(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CreateAccelerationStructureKHR, "vkCreateAccelerationStructureKHR");
            load(m_DeviceFunctions.DestroyAccelerationStructureKHR, "vkDestroyAccelerationStructureKHR");
            load(m_DeviceFunctions.GetAccelerationStructureBuildSizesKHR, "vkGetAccelerationStructureBuildSizesKHR");
            load(m_DeviceFunctions.CmdBuildAccelerationStructuresKHR, "vkCmdBuildAccelerationStructuresKHR");
        }

        if (DeviceExtensionEnabled(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME)) {
            load(m_DeviceFunctions.CreateRaytracingPipelinesKHR, "vkCreateRayTracingPipelinesKHR");
            load(m_DeviceFunctions.GetRayTracingShaderGroupHandlesKHR, "vkGetRayTracingShaderGroupHandlesKHR");
            load(m_DeviceFunctions.CmdTraceRaysKHR, "vkCmdTraceRaysKHR");
        }
    }

    return {};
}

namespace {
// Above 256 MiB is a good indicator for ReBAR or cache-coherent UMA support.
constexpr VkDeviceSize kReBarHeapMinSize = 256ull * 1024 * 1024;
} // namespace

Core::Result<void> VulkanDriver::InitializeAllocator() {
    VmaAllocatorCreateInfo allocatorInfo = {};
    allocatorInfo.physicalDevice = m_PhysicalDevice;
    allocatorInfo.device = m_VkDevice;
    allocatorInfo.instance = m_ContextDriver->InstanceGet();
    const bool use13Features = m_PhysicalDeviceProperties.apiVersion >= VK_API_VERSION_1_3;
    if (use13Features) {
        allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_KHR_MAINTENANCE5_BIT;
    }
    if (m_BufferDeviceAddressSupport) {
        allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    }
    // Godot (GH-125146) also sets VMA_ALLOCATOR_CREATE_IGNORE_MAX_MEMORY_ALLOCATION_COUNT_BIT on integrated AMD GPUs,
    // a flag of its own patch to VMA; Runic's pinned VMA has no such flag (phase-b Open items: the owner chooses).
    // The allocator calls the global Vulkan functions volk loaded (VMA_STATIC_VULKAN_FUNCTIONS, as in Godot's volk
    // build), so it asks for no function table.
    const VkResult err = vmaCreateAllocator(&allocatorInfo, &m_Allocator);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't create Vulkan memory allocator (VkResult error {}).", Raw(err)));
    }

    // Check for device local, host visible and host coherent memory support.
    const VkPhysicalDeviceMemoryProperties *memoryProperties = nullptr;
    vmaGetMemoryProperties(m_Allocator, &memoryProperties);

    const VkMemoryPropertyFlags deviceLocalHostVisibleHostCoherentFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    for (std::uint32_t i = 0; i < memoryProperties->memoryTypeCount; i++) {
        const VkMemoryType &memoryType = memoryProperties->memoryTypes[i];

        if ((memoryType.propertyFlags & deviceLocalHostVisibleHostCoherentFlags) ==
            deviceLocalHostVisibleHostCoherentFlags) {
            if (memoryProperties->memoryHeaps[memoryType.heapIndex].size > kReBarHeapMinSize) {
                m_DeviceLocalHostVisibleHostCoherentMemorySupport = true;
                break;
            }
        }
    }

    return {};
}

namespace {
// Godot's pipeline cache magic number: 868 plus the Vulkan cache header version.
constexpr std::uint32_t kPipelineCacheMagicBase = 868;
constexpr std::uint8_t kDriverAbi = sizeof(void *); // 32- and 64-bit builds keep separate caches
constexpr const char *kHexDigits = "0123456789abcdef";
constexpr unsigned kNibbleBits = 4;
constexpr std::uint8_t kNibbleMask = 0xF;

// Godot's String::hex_encode_buffer.
std::string HexEncodeBuffer(const std::uint8_t *buffer, std::size_t length) {
    std::string text;
    text.reserve(length * 2);
    for (std::size_t i = 0; i < length; i++) {
        text += kHexDigits[buffer[i] >> kNibbleBits];
        text += kHexDigits[buffer[i] & kNibbleMask];
    }
    return text;
}
} // namespace

Core::Result<void> VulkanDriver::InitializePipelineCache() {
    m_PipelinesCache.buffer.resize(sizeof(PipelineCacheHeader));
    PipelineCacheHeader header = {};
    header.magic = kPipelineCacheMagicBase + VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
    header.deviceId = m_PhysicalDeviceProperties.deviceID;
    header.vendorId = m_PhysicalDeviceProperties.vendorID;
    header.driverVersion = m_PhysicalDeviceProperties.driverVersion;
    std::memcpy(header.uuid, m_PhysicalDeviceProperties.pipelineCacheUUID, VK_UUID_SIZE);
    header.driverAbi = kDriverAbi;
    std::memcpy(m_PipelinesCache.buffer.data(), &header, sizeof(header));

    m_PipelineCacheId = HexEncodeBuffer(m_PhysicalDeviceProperties.pipelineCacheUUID, VK_UUID_SIZE);
    m_PipelineCacheId += "-driver-" + std::to_string(m_PhysicalDeviceProperties.driverVersion);

    return {};
}

namespace {
void ConvertSubpassAttachments(const VkAttachmentReference2 *attachmentReferences2,
                               std::uint32_t attachmentReferencesCount,
                               std::vector<VkAttachmentReference> &attachmentReferences) {
    attachmentReferences.resize(attachmentReferencesCount);
    for (std::uint32_t i = 0; i < attachmentReferencesCount; i++) {
        // Ignore sType, pNext and aspectMask (which is currently unused).
        attachmentReferences[i].attachment = attachmentReferences2[i].attachment;
        attachmentReferences[i].layout = attachmentReferences2[i].layout;
    }
}

// Godot's TightLocalVector::ptr(): null for an empty vector.
template <class T> const T *PtrOrNull(const std::vector<T> &values) { return values.empty() ? nullptr : values.data(); }
} // namespace

VkResult VulkanDriver::CreateRenderPass(VkDevice device, const VkRenderPassCreateInfo2 *createInfo,
                                        const VkAllocationCallbacks *allocator, VkRenderPass *renderPass) {
    if (m_DeviceFunctions.CreateRenderPass2KHR != nullptr) {
        return m_DeviceFunctions.CreateRenderPass2KHR(device, createInfo, allocator, renderPass);
    }
    // Compatibility fallback with regular create render pass but by converting the inputs from the newer version to
    // the older one.
    std::vector<VkAttachmentDescription> attachments(createInfo->attachmentCount);
    for (std::uint32_t i = 0; i < createInfo->attachmentCount; i++) {
        // Ignores sType and pNext from the attachment.
        const VkAttachmentDescription2 &src = createInfo->pAttachments[i];
        VkAttachmentDescription &dst = attachments[i];
        dst.flags = src.flags;
        dst.format = src.format;
        dst.samples = src.samples;
        dst.loadOp = src.loadOp;
        dst.storeOp = src.storeOp;
        dst.stencilLoadOp = src.stencilLoadOp;
        dst.stencilStoreOp = src.stencilStoreOp;
        dst.initialLayout = src.initialLayout;
        dst.finalLayout = src.finalLayout;
    }

    constexpr std::uint32_t kAttachmentVectorsPerSubpass = 4;
    constexpr std::uint32_t kInputAttachments = 0;
    constexpr std::uint32_t kColorAttachments = 1;
    constexpr std::uint32_t kResolveAttachments = 2;
    constexpr std::uint32_t kDepthAttachment = 3;
    constexpr std::uint32_t kOneDepthAttachment = 1;
    std::vector<std::vector<VkAttachmentReference>> subpassesAttachments(createInfo->subpassCount *
                                                                         kAttachmentVectorsPerSubpass);
    std::vector<VkSubpassDescription> subpasses(createInfo->subpassCount);

    for (std::uint32_t i = 0; i < createInfo->subpassCount; i++) {
        const std::uint32_t vectorBaseIndex = i * kAttachmentVectorsPerSubpass;
        const std::uint32_t inputAttachmentsIndex = vectorBaseIndex + kInputAttachments;
        const std::uint32_t colorAttachmentsIndex = vectorBaseIndex + kColorAttachments;
        const std::uint32_t resolveAttachmentsIndex = vectorBaseIndex + kResolveAttachments;
        const std::uint32_t depthAttachmentIndex = vectorBaseIndex + kDepthAttachment;
        const VkSubpassDescription2 &srcSubpass = createInfo->pSubpasses[i];
        ConvertSubpassAttachments(srcSubpass.pInputAttachments, srcSubpass.inputAttachmentCount,
                                  subpassesAttachments[inputAttachmentsIndex]);
        ConvertSubpassAttachments(srcSubpass.pColorAttachments, srcSubpass.colorAttachmentCount,
                                  subpassesAttachments[colorAttachmentsIndex]);
        ConvertSubpassAttachments(srcSubpass.pResolveAttachments,
                                  (srcSubpass.pResolveAttachments != nullptr) ? srcSubpass.colorAttachmentCount : 0,
                                  subpassesAttachments[resolveAttachmentsIndex]);
        ConvertSubpassAttachments(srcSubpass.pDepthStencilAttachment,
                                  (srcSubpass.pDepthStencilAttachment != nullptr) ? kOneDepthAttachment : 0,
                                  subpassesAttachments[depthAttachmentIndex]);

        // Ignores sType and pNext from the subpass.
        VkSubpassDescription &dstSubpass = subpasses[i];
        dstSubpass.flags = srcSubpass.flags;
        dstSubpass.pipelineBindPoint = srcSubpass.pipelineBindPoint;
        dstSubpass.inputAttachmentCount = srcSubpass.inputAttachmentCount;
        dstSubpass.pInputAttachments = PtrOrNull(subpassesAttachments[inputAttachmentsIndex]);
        dstSubpass.colorAttachmentCount = srcSubpass.colorAttachmentCount;
        dstSubpass.pColorAttachments = PtrOrNull(subpassesAttachments[colorAttachmentsIndex]);
        dstSubpass.pResolveAttachments = PtrOrNull(subpassesAttachments[resolveAttachmentsIndex]);
        dstSubpass.pDepthStencilAttachment = PtrOrNull(subpassesAttachments[depthAttachmentIndex]);
        dstSubpass.preserveAttachmentCount = srcSubpass.preserveAttachmentCount;
        dstSubpass.pPreserveAttachments = srcSubpass.pPreserveAttachments;
    }

    std::vector<VkSubpassDependency> dependencies(createInfo->dependencyCount);

    for (std::uint32_t i = 0; i < createInfo->dependencyCount; i++) {
        // Ignores sType and pNext from the dependency, and viewMask which is currently unused.
        const VkSubpassDependency2 &srcDependency = createInfo->pDependencies[i];
        VkSubpassDependency &dstDependency = dependencies[i];
        dstDependency.srcSubpass = srcDependency.srcSubpass;
        dstDependency.dstSubpass = srcDependency.dstSubpass;
        dstDependency.srcStageMask = srcDependency.srcStageMask;
        dstDependency.dstStageMask = srcDependency.dstStageMask;
        dstDependency.srcAccessMask = srcDependency.srcAccessMask;
        dstDependency.dstAccessMask = srcDependency.dstAccessMask;
        dstDependency.dependencyFlags = srcDependency.dependencyFlags;
    }

    VkRenderPassCreateInfo vkCreateInfo = {};
    vkCreateInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    vkCreateInfo.pNext = createInfo->pNext;
    vkCreateInfo.flags = createInfo->flags;
    vkCreateInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    vkCreateInfo.pAttachments = PtrOrNull(attachments);
    vkCreateInfo.subpassCount = static_cast<std::uint32_t>(subpasses.size());
    vkCreateInfo.pSubpasses = PtrOrNull(subpasses);
    vkCreateInfo.dependencyCount = static_cast<std::uint32_t>(dependencies.size());
    vkCreateInfo.pDependencies = PtrOrNull(dependencies);
    return vkCreateRenderPass(m_VkDevice, &vkCreateInfo, allocator, renderPass);
}

bool VulkanDriver::ReleaseImageSemaphore(CommandQueue *commandQueue, std::uint32_t semaphoreIndex,
                                         bool releaseOnSwapChain) {
    SwapChain *swapChain = commandQueue->imageSemaphoresSwapChains[semaphoreIndex];
    if (swapChain != nullptr) {
        // Clear the swap chain from the command queue's vector.
        commandQueue->imageSemaphoresSwapChains[semaphoreIndex] = nullptr;

        if (releaseOnSwapChain) {
            // Remove the acquired semaphore from the swap chain's vectors.
            for (std::uint32_t i = 0; i < swapChain->commandQueuesAcquired.size(); i++) {
                if (swapChain->commandQueuesAcquired[i] == commandQueue &&
                    swapChain->commandQueuesAcquiredSemaphores[i] == semaphoreIndex) {
                    swapChain->commandQueuesAcquired.erase(swapChain->commandQueuesAcquired.begin() + i);
                    swapChain->commandQueuesAcquiredSemaphores.erase(
                        swapChain->commandQueuesAcquiredSemaphores.begin() + i);
                    break;
                }
            }
        }

        return true;
    }

    return false;
}

bool VulkanDriver::RecreateImageSemaphore(CommandQueue *commandQueue, std::uint32_t semaphoreIndex,
                                          bool releaseOnSwapChain) {
    ReleaseImageSemaphore(commandQueue, semaphoreIndex, releaseOnSwapChain);

    VkSemaphore semaphore = VK_NULL_HANDLE;
    VkSemaphoreCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    const VkResult err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &semaphore);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan semaphore (VkResult error {})", Raw(err));
        return false;
    }

    // Indicate the semaphore is free again and destroy the previous one before storing the new one.
    vkDestroySemaphore(m_VkDevice, commandQueue->imageSemaphores[semaphoreIndex],
                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));

    commandQueue->imageSemaphores[semaphoreIndex] = semaphore;
    commandQueue->freeImageSemaphores.push_back(semaphoreIndex);

    return true;
}

// Debug marker extensions.
VkDebugReportObjectTypeEXT VulkanDriver::ConvertToDebugReportObjectType(VkObjectType objectType) {
    switch (objectType) {
    case VK_OBJECT_TYPE_UNKNOWN:
        return VK_DEBUG_REPORT_OBJECT_TYPE_UNKNOWN_EXT;
    case VK_OBJECT_TYPE_INSTANCE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_INSTANCE_EXT;
    case VK_OBJECT_TYPE_PHYSICAL_DEVICE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PHYSICAL_DEVICE_EXT;
    case VK_OBJECT_TYPE_DEVICE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DEVICE_EXT;
    case VK_OBJECT_TYPE_QUEUE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_QUEUE_EXT;
    case VK_OBJECT_TYPE_SEMAPHORE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SEMAPHORE_EXT;
    case VK_OBJECT_TYPE_COMMAND_BUFFER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_COMMAND_BUFFER_EXT;
    case VK_OBJECT_TYPE_FENCE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_FENCE_EXT;
    case VK_OBJECT_TYPE_DEVICE_MEMORY:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DEVICE_MEMORY_EXT;
    case VK_OBJECT_TYPE_BUFFER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_BUFFER_EXT;
    case VK_OBJECT_TYPE_IMAGE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_IMAGE_EXT;
    case VK_OBJECT_TYPE_EVENT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_EVENT_EXT;
    case VK_OBJECT_TYPE_QUERY_POOL:
        return VK_DEBUG_REPORT_OBJECT_TYPE_QUERY_POOL_EXT;
    case VK_OBJECT_TYPE_BUFFER_VIEW:
        return VK_DEBUG_REPORT_OBJECT_TYPE_BUFFER_VIEW_EXT;
    case VK_OBJECT_TYPE_IMAGE_VIEW:
        return VK_DEBUG_REPORT_OBJECT_TYPE_IMAGE_VIEW_EXT;
    case VK_OBJECT_TYPE_SHADER_MODULE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SHADER_MODULE_EXT;
    case VK_OBJECT_TYPE_PIPELINE_CACHE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PIPELINE_CACHE_EXT;
    case VK_OBJECT_TYPE_PIPELINE_LAYOUT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PIPELINE_LAYOUT_EXT;
    case VK_OBJECT_TYPE_RENDER_PASS:
        return VK_DEBUG_REPORT_OBJECT_TYPE_RENDER_PASS_EXT;
    case VK_OBJECT_TYPE_PIPELINE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_PIPELINE_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT_EXT;
    case VK_OBJECT_TYPE_SAMPLER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SAMPLER_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_POOL:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_POOL_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_SET:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_SET_EXT;
    case VK_OBJECT_TYPE_FRAMEBUFFER:
        return VK_DEBUG_REPORT_OBJECT_TYPE_FRAMEBUFFER_EXT;
    case VK_OBJECT_TYPE_COMMAND_POOL:
        return VK_DEBUG_REPORT_OBJECT_TYPE_COMMAND_POOL_EXT;
    case VK_OBJECT_TYPE_SAMPLER_YCBCR_CONVERSION:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SAMPLER_YCBCR_CONVERSION_EXT;
    case VK_OBJECT_TYPE_DESCRIPTOR_UPDATE_TEMPLATE:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_EXT;
    case VK_OBJECT_TYPE_SURFACE_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SURFACE_KHR_EXT;
    case VK_OBJECT_TYPE_SWAPCHAIN_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_SWAPCHAIN_KHR_EXT;
    case VK_OBJECT_TYPE_DISPLAY_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DISPLAY_KHR_EXT;
    case VK_OBJECT_TYPE_DISPLAY_MODE_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DISPLAY_MODE_KHR_EXT;
    case VK_OBJECT_TYPE_DEBUG_REPORT_CALLBACK_EXT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_DEBUG_REPORT_CALLBACK_EXT_EXT;
    case VK_OBJECT_TYPE_CU_MODULE_NVX:
        return VK_DEBUG_REPORT_OBJECT_TYPE_CU_MODULE_NVX_EXT;
    case VK_OBJECT_TYPE_CU_FUNCTION_NVX:
        return VK_DEBUG_REPORT_OBJECT_TYPE_CU_FUNCTION_NVX_EXT;
    case VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR:
        return VK_DEBUG_REPORT_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR_EXT;
    case VK_OBJECT_TYPE_VALIDATION_CACHE_EXT:
        return VK_DEBUG_REPORT_OBJECT_TYPE_VALIDATION_CACHE_EXT_EXT;
    case VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_NV:
        return VK_DEBUG_REPORT_OBJECT_TYPE_ACCELERATION_STRUCTURE_NV_EXT;
    default:
        break;
    }

    return VK_DEBUG_REPORT_OBJECT_TYPE_UNKNOWN_EXT;
}

void VulkanDriver::SetObjectNameInternal(VkObjectType objectType, std::uint64_t objectHandle,
                                         std::string_view objectName) {
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    const std::string objData(objectName);
    if (functions.SetDebugUtilsObjectNameEXT != nullptr) {
        VkDebugUtilsObjectNameInfoEXT nameInfo;
        nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
        nameInfo.pNext = nullptr;
        nameInfo.objectType = objectType;
        nameInfo.objectHandle = objectHandle;
        nameInfo.pObjectName = objData.c_str();
        functions.SetDebugUtilsObjectNameEXT(m_VkDevice, &nameInfo);
    } else if (functions.DebugMarkerSetObjectNameEXT != nullptr) {
        // Debug marker extensions.
        VkDebugMarkerObjectNameInfoEXT nameInfo;
        nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_MARKER_OBJECT_NAME_INFO_EXT;
        nameInfo.pNext = nullptr;
        nameInfo.objectType = ConvertToDebugReportObjectType(objectType);
        nameInfo.object = objectHandle;
        nameInfo.pObjectName = objData.c_str();
        functions.DebugMarkerSetObjectNameEXT(m_VkDevice, &nameInfo);
    }
}

namespace {
constexpr std::uint32_t kBreadcrumbWordsPerEntry = 2u;
constexpr std::uint64_t kNotDrawnYet = UINT64_MAX;
} // namespace

Core::Result<void> VulkanDriver::Initialize(std::uint32_t deviceIndex, std::uint32_t frameCount) {
    m_ContextDevice = m_ContextDriver->DeviceGet(deviceIndex);
    m_PhysicalDevice = m_ContextDriver->PhysicalDeviceGet(deviceIndex);
    m_FrameCount = frameCount;

    // Copy the queue family properties the context already retrieved.
    const std::uint32_t queueFamilyCount = m_ContextDriver->QueueFamilyGetCount(deviceIndex);
    m_QueueFamilyProperties.resize(queueFamilyCount);
    for (std::uint32_t i = 0; i < queueFamilyCount; i++) {
        m_QueueFamilyProperties[i] = m_ContextDriver->QueueFamilyGet(deviceIndex, i);
    }

    const auto failWith = [](const char *what, const Core::Error &error) {
        return Core::Fail(std::string("Couldn't initialize Vulkan ") + what +
                          ". This may be caused by an incompatible or outdated graphics driver. " + error.message);
    };

    if (auto result = InitializeDeviceExtensions(); !result) {
        return failWith("device extensions", result.GetError());
    }

    GetDeviceProperties();

    if (auto result = CheckDeviceFeatures(); !result) {
        return failWith("device features", result.GetError());
    }

    if (auto result = CheckDeviceCapabilities(); !result) {
        return failWith("device capabilities", result.GetError());
    }

    std::vector<VkDeviceQueueCreateInfo> queueCreateInfo;
    if (auto result = AddQueueCreateInfo(queueCreateInfo); !result) {
        return failWith("device queue", result.GetError());
    }

    if (auto result = InitializeDevice(queueCreateInfo); !result) {
        return failWith("device", result.GetError());
    }

    if (auto result = InitializeAllocator(); !result) {
        return failWith("memory allocator", result.GetError());
    }

    if (auto result = InitializePipelineCache(); !result) {
        return failWith("pipeline cache", result.GetError());
    }

    m_MaxDescriptorSetsPerPool = kMaxDescriptorsPerPool;

    m_BreadcrumbBuffer = BufferCreate(kBreadcrumbWordsPerEntry * sizeof(std::uint32_t) * kBreadcrumbBufferEntries,
                                      DriverBufferUsage::TransferTo, MemoryAllocationType::Cpu, kNotDrawnYet);

    m_ShaderContainerFormat.SetDebugInfoEnabled(m_ContextDriver->GenerateSpirvDebugInfoEnabled());

    return {};
}

/****************/
/**** MEMORY ****/
/****************/

namespace {
constexpr std::uint32_t kSmallAllocationMaxSize = 4096;
constexpr float kSmallAllocsPoolPriority = 0.5f;
} // namespace

VmaPool VulkanDriver::FindOrCreateSmallAllocsPool(std::uint32_t memTypeIndex) {
    if (const auto found = m_SmallAllocsPools.find(memTypeIndex); found != m_SmallAllocsPools.end()) {
        return found->second;
    }

    RUNIC_LOG_DEBUG("RUNIC: vulkan: creating VMA small objects pool for memory type index {}", memTypeIndex);

    VmaPoolCreateInfo pci = {};
    pci.memoryTypeIndex = memTypeIndex;
    pci.flags = 0;
    pci.blockSize = 0;
    pci.minBlockCount = 0;
    pci.maxBlockCount = SIZE_MAX;
    pci.priority = kSmallAllocsPoolPriority;
    pci.minAllocationAlignment = 0;
    pci.pMemoryAllocateNext = nullptr;
    VmaPool pool = VK_NULL_HANDLE;
    const VkResult res = vmaCreatePool(m_Allocator, &pci, &pool);
    m_SmallAllocsPools[memTypeIndex] = pool; // Don't try to create it again if failed the first time.
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan memory allocator pool (VkResult error {})", Raw(res));
    }

    return pool;
}
