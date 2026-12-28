/*****************/
/**** TEXTURE ****/
/*****************/

namespace {
constexpr std::array<VkImageType, kTextureTypeCount> kRdTexTypeToVkImgType = {
    VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_3D, VK_IMAGE_TYPE_2D,
    VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_2D,
};

constexpr std::array<VkSampleCountFlagBits, kTextureSamplesCount> kRdToVkSampleCount = {
    VK_SAMPLE_COUNT_1_BIT,  VK_SAMPLE_COUNT_2_BIT,  VK_SAMPLE_COUNT_4_BIT,  VK_SAMPLE_COUNT_8_BIT,
    VK_SAMPLE_COUNT_16_BIT, VK_SAMPLE_COUNT_32_BIT, VK_SAMPLE_COUNT_64_BIT,
};

constexpr VkSampleCountFlagBits RdToVkSampleCount(TextureSamples samples) {
    return kRdToVkSampleCount[static_cast<std::size_t>(samples)];
}

// TextureType == VkImageViewType.
static_assert(Raw(TextureType::Texture1D) == VK_IMAGE_VIEW_TYPE_1D);
static_assert(Raw(TextureType::Texture2D) == VK_IMAGE_VIEW_TYPE_2D);
static_assert(Raw(TextureType::Texture3D) == VK_IMAGE_VIEW_TYPE_3D);
static_assert(Raw(TextureType::TextureCube) == VK_IMAGE_VIEW_TYPE_CUBE);
static_assert(Raw(TextureType::Texture1DArray) == VK_IMAGE_VIEW_TYPE_1D_ARRAY);
static_assert(Raw(TextureType::Texture2DArray) == VK_IMAGE_VIEW_TYPE_2D_ARRAY);
static_assert(Raw(TextureType::TextureCubeArray) == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY);

// TextureSwizzle == VkComponentSwizzle.
static_assert(Raw(TextureSwizzle::Identity) == VK_COMPONENT_SWIZZLE_IDENTITY);
static_assert(Raw(TextureSwizzle::Zero) == VK_COMPONENT_SWIZZLE_ZERO);
static_assert(Raw(TextureSwizzle::One) == VK_COMPONENT_SWIZZLE_ONE);
static_assert(Raw(TextureSwizzle::R) == VK_COMPONENT_SWIZZLE_R);
static_assert(Raw(TextureSwizzle::G) == VK_COMPONENT_SWIZZLE_G);
static_assert(Raw(TextureSwizzle::B) == VK_COMPONENT_SWIZZLE_B);
static_assert(Raw(TextureSwizzle::A) == VK_COMPONENT_SWIZZLE_A);

// TextureAspectBits == VkImageAspectFlagBits.
static_assert(Raw(TextureAspectBits::Color) == VK_IMAGE_ASPECT_COLOR_BIT);
static_assert(Raw(TextureAspectBits::Depth) == VK_IMAGE_ASPECT_DEPTH_BIT);
static_assert(Raw(TextureAspectBits::Stencil) == VK_IMAGE_ASPECT_STENCIL_BIT);

constexpr std::uint32_t Usage(TextureUsage usage) { return Raw(usage); }

// The usage bits of the attachments a fragment density map applies to.
constexpr std::uint32_t kSubsampledAttachmentUsages =
    Usage(TextureUsage::ColorAttachment) | Usage(TextureUsage::DepthStencilAttachment) |
    Usage(TextureUsage::InputAttachment) | Usage(TextureUsage::DepthResolveAttachment);

VkComponentMapping ToVkComponents(const TextureView &view) {
    VkComponentMapping components = {};
    components.r = static_cast<VkComponentSwizzle>(view.swizzleR);
    components.g = static_cast<VkComponentSwizzle>(view.swizzleG);
    components.b = static_cast<VkComponentSwizzle>(view.swizzleB);
    components.a = static_cast<VkComponentSwizzle>(view.swizzleA);
    return components;
}

constexpr std::uint32_t kFirstMipmap = 0;
constexpr std::uint32_t kOneMipmap = 1;
// Godot's get_shift_from_power_of_2.
std::uint32_t ShiftFromPowerOf2(std::uint32_t value) { return static_cast<std::uint32_t>(std::countr_zero(value)); }
} // namespace

VkSampleCountFlagBits VulkanDriver::EnsureSupportedSampleCount(TextureSamples requestedSampleCount) {
    const VkSampleCountFlags sampleCountFlags = (m_PhysicalDeviceProperties.limits.framebufferColorSampleCounts &
                                                 m_PhysicalDeviceProperties.limits.framebufferDepthSampleCounts);

    if ((sampleCountFlags & RdToVkSampleCount(requestedSampleCount))) {
        // The requested sample count is supported.
        return RdToVkSampleCount(requestedSampleCount);
    }
    // Find the closest lower supported sample count.
    VkSampleCountFlagBits sampleCount = RdToVkSampleCount(requestedSampleCount);
    while (sampleCount > VK_SAMPLE_COUNT_1_BIT) {
        if (sampleCountFlags & sampleCount) {
            return sampleCount;
        }
        sampleCount = static_cast<VkSampleCountFlagBits>(sampleCount >> 1);
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

TextureSamples VulkanDriver::TextureGetNearestSupportedSamples(const TextureFormat &format) {
    return static_cast<TextureSamples>(
        ShiftFromPowerOf2(static_cast<std::uint32_t>(EnsureSupportedSampleCount(format.samples))));
}

DriverTextureId VulkanDriver::TextureCreate(const TextureFormat &format, const TextureView &view) {
    VkImageCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;

    std::vector<VkFormat> vkAllowedFormats;
    VkImageFormatListCreateInfoKHR formatListCreateInfo = {};
    if (!format.shareableFormats.empty()) {
        createInfo.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;

        if (DeviceExtensionEnabled(VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME)) {
            vkAllowedFormats.resize(format.shareableFormats.size());
            for (std::size_t i = 0; i < format.shareableFormats.size(); i++) {
                vkAllowedFormats[i] = RdToVkFormat(format.shareableFormats[i]);
            }

            formatListCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR;
            formatListCreateInfo.viewFormatCount = static_cast<std::uint32_t>(format.shareableFormats.size());
            formatListCreateInfo.pViewFormats = vkAllowedFormats.data();

            createInfo.pNext = &formatListCreateInfo;
        }
    }

    if (format.textureType == TextureType::TextureCube || format.textureType == TextureType::TextureCubeArray) {
        createInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
    /*if (format.textureType == TextureType::Texture2D || format.textureType == TextureType::Texture2DArray) {
        createInfo.flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
    }*/

    const bool useSubsampledImages =
        VulkanHooks::GetSingleton() != nullptr && VulkanHooks::GetSingleton()->UseSubsampledImages();
    if (m_FdmCapabilities.attachmentSupported && useSubsampledImages && format.isSubsampled &&
        (format.usageBits & kSubsampledAttachmentUsages)) {
        createInfo.flags |= VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT;
    }

    if (m_FdmCapabilities.offsetSupported &&
        (format.usageBits & (kSubsampledAttachmentUsages | Usage(TextureUsage::VrsAttachment)))) {
        createInfo.flags |= VK_IMAGE_CREATE_FRAGMENT_DENSITY_MAP_OFFSET_BIT_QCOM;
    }

    createInfo.imageType = kRdTexTypeToVkImgType[static_cast<std::size_t>(format.textureType)];

    createInfo.format = RdToVkFormat(format.format);

    createInfo.extent.width = format.width;
    createInfo.extent.height = format.height;
    createInfo.extent.depth = format.depth;

    createInfo.mipLevels = format.mipmaps;
    createInfo.arrayLayers = format.arrayLayers;

    if (TextureGetNearestSupportedSamples(format) != format.samples) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: unsupported sample count");
        return DriverTextureId();
    }
    createInfo.samples = RdToVkSampleCount(format.samples);
    createInfo.tiling =
        (format.usageBits & Usage(TextureUsage::CpuRead)) ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;

    // Usage.
    if ((format.usageBits & Usage(TextureUsage::Sampling))) {
        createInfo.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::Storage))) {
        createInfo.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::ColorAttachment))) {
        createInfo.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    if ((format.usageBits &
         (Usage(TextureUsage::DepthStencilAttachment) | Usage(TextureUsage::DepthResolveAttachment)))) {
        createInfo.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::InputAttachment))) {
        createInfo.usage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::VrsAttachment)) &&
        (format.usageBits & kTextureUsageVrsFragmentShadingRateBit)) {
        createInfo.usage |= VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
    }
    if ((format.usageBits & Usage(TextureUsage::VrsAttachment)) &&
        (format.usageBits & kTextureUsageVrsFragmentDensityMapBit)) {
        createInfo.usage |= VK_IMAGE_USAGE_FRAGMENT_DENSITY_MAP_BIT_EXT;
    }
    if ((format.usageBits & Usage(TextureUsage::CanUpdate))) {
        createInfo.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::CanCopyFrom))) {
        createInfo.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if ((format.usageBits & Usage(TextureUsage::CanCopyTo))) {
        createInfo.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    // Allocate memory.

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    const std::uint32_t imageSize = ImageFormatRequiredSize(format.format, format.width, format.height, format.depth,
                                                            format.mipmaps, &width, &height);

    VmaAllocationCreateInfo allocCreateInfo = {};
    allocCreateInfo.flags =
        (format.usageBits & Usage(TextureUsage::CpuRead)) ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : 0;

    if (format.usageBits & Usage(TextureUsage::Transient)) {
        std::uint32_t memoryTypeIndex = 0;
        VmaAllocationCreateInfo lazyMemoryRequirements = allocCreateInfo;
        lazyMemoryRequirements.usage = VMA_MEMORY_USAGE_GPU_LAZILY_ALLOCATED;
        const VkResult result =
            vmaFindMemoryTypeIndex(m_Allocator, UINT32_MAX, &lazyMemoryRequirements, &memoryTypeIndex);
        if (VK_SUCCESS == result) {
            allocCreateInfo = lazyMemoryRequirements;
            createInfo.usage |= VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
            // VUID-VkImageCreateInfo-usage-00963 :
            // If usage includes VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
            // then bits other than VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            // and VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT must not be set.
            createInfo.usage &= (VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT);
        } else {
            allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        }
    } else if (format.usageBits & Usage(TextureUsage::CpuRead)) {
        allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    } else {
        allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    }

    if (imageSize <= kSmallAllocationMaxSize) {
        std::uint32_t memTypeIndex = 0;
        vmaFindMemoryTypeIndexForImageInfo(m_Allocator, &createInfo, &allocCreateInfo, &memTypeIndex);
        allocCreateInfo.pool = FindOrCreateSmallAllocsPool(memTypeIndex);
    }

    // Create.

    VkImage vkImage = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo allocInfo = {};
    const bool extraGpuMemoryTracking = m_ContextDriver->ExtraGpuMemoryTrackingEnabled();

    if (!extraGpuMemoryTracking) {
        allocCreateInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        const VkResult err =
            vmaCreateImage(m_Allocator, &createInfo, &allocCreateInfo, &vkImage, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image in memory for use with extra GPU memory "
                            "tracking (VkResult error {})",
                            Raw(err));
            return DriverTextureId();
        }
    } else {
        VkResult err = vkCreateImage(m_VkDevice, &createInfo,
                                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE), &vkImage);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image (VkResult error {})", Raw(err));
            return DriverTextureId();
        }
        err = vmaAllocateMemoryForImage(m_Allocator, vkImage, &allocCreateInfo, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate memory for Vulkan image (VkResult error {})", Raw(err));
            return DriverTextureId();
        }
        err = vmaBindImageMemory2(m_Allocator, allocation, 0, vkImage, nullptr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't bind memory to Vulkan image (VkResult error {})", Raw(err));
            return DriverTextureId();
        }
    }

    // Create view.

    VkImageViewCreateInfo imageViewCreateInfo = {};
    imageViewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    imageViewCreateInfo.image = vkImage;
    imageViewCreateInfo.viewType = static_cast<VkImageViewType>(format.textureType);
    imageViewCreateInfo.format = RdToVkFormat(view.format);
    imageViewCreateInfo.components = ToVkComponents(view);
    imageViewCreateInfo.subresourceRange.levelCount = createInfo.mipLevels;
    imageViewCreateInfo.subresourceRange.layerCount = createInfo.arrayLayers;
    if ((format.usageBits &
         (Usage(TextureUsage::DepthStencilAttachment) | Usage(TextureUsage::DepthResolveAttachment)))) {
        imageViewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    } else {
        imageViewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    }

    VkImageViewASTCDecodeModeEXT decodeMode;
    if (DeviceExtensionEnabled(VK_EXT_ASTC_DECODE_MODE_EXTENSION_NAME)) {
        if (imageViewCreateInfo.format >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK &&
            imageViewCreateInfo.format <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK) {
            decodeMode.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_ASTC_DECODE_MODE_EXT;
            decodeMode.pNext = nullptr;
            decodeMode.decodeMode = VK_FORMAT_R8G8B8A8_UNORM;
            imageViewCreateInfo.pNext = &decodeMode;
        }
    }

    VkImageView vkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &vkImageView);
    if (err != VK_SUCCESS) {
        if (!extraGpuMemoryTracking) {
            vmaDestroyImage(m_Allocator, vkImage, allocation);
        } else {
            vkDestroyImage(m_VkDevice, vkImage, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE));
            vmaFreeMemory(m_Allocator, allocation);
        }

        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image view (VkResult error {})", Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    auto *texInfo = new TextureInfo();
    texInfo->vkImage = vkImage;
    texInfo->vkView = vkImageView;
    texInfo->rdFormat = format.format;
    texInfo->vkCreateInfo = createInfo;
    texInfo->vkCreateInfo.pNext = nullptr; // the format list lived on this call's stack
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->vkViewCreateInfo.pNext = nullptr;
    texInfo->allocation.handle = allocation;
    texInfo->isSubsampled = (createInfo.flags & VK_IMAGE_CREATE_SUBSAMPLED_BIT_EXT) != 0;
    texInfo->transient = (format.usageBits & Usage(TextureUsage::Transient)) != 0;
    vmaGetAllocationInfo(m_Allocator, texInfo->allocation.handle, &texInfo->allocation.info);

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateImageView: 0x{:X} for 0x{:X}", HandleId(vkImageView), HandleId(vkImage));
    }

    return DriverTextureId{IdOf(texInfo)};
}

DriverTextureId VulkanDriver::TextureCreateFromExtension(std::uint64_t nativeTexture, TextureType type,
                                                         DataFormat format, std::uint32_t arrayLayers,
                                                         bool depthStencil, std::uint32_t mipmaps) {
    VkImage vkImage = HandleOf<VkImage>(nativeTexture);

    // We only need to create a view into the already existing natively-provided texture.

    VkImageViewCreateInfo imageViewCreateInfo = {};
    imageViewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    imageViewCreateInfo.image = vkImage;
    imageViewCreateInfo.viewType = static_cast<VkImageViewType>(type);
    imageViewCreateInfo.format = RdToVkFormat(format);
    imageViewCreateInfo.components.r = VK_COMPONENT_SWIZZLE_R;
    imageViewCreateInfo.components.g = VK_COMPONENT_SWIZZLE_G;
    imageViewCreateInfo.components.b = VK_COMPONENT_SWIZZLE_B;
    imageViewCreateInfo.components.a = VK_COMPONENT_SWIZZLE_A;
    imageViewCreateInfo.subresourceRange.baseMipLevel = kFirstMipmap;
    imageViewCreateInfo.subresourceRange.levelCount = mipmaps;
    imageViewCreateInfo.subresourceRange.layerCount = arrayLayers;
    imageViewCreateInfo.subresourceRange.aspectMask =
        depthStencil ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;

    VkImageView vkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &vkImageView);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image view for extension texture (VkResult error {})",
                        Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    auto *texInfo = new TextureInfo();
    texInfo->vkView = vkImageView;
    texInfo->rdFormat = format;
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->createdFromExtension = true;
    return DriverTextureId{IdOf(texInfo)};
}

DriverTextureId VulkanDriver::TextureCreateShared(DriverTextureId originalTexture, const TextureView &view) {
    const TextureInfo *ownerTexInfo = As<const TextureInfo>(originalTexture.id);
    if (!ownerTexInfo->allocation.handle && !ownerTexInfo->createdFromExtension) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: a shared texture needs an owner with memory or from an extension");
        return DriverTextureId();
    }
    VkImageViewCreateInfo imageViewCreateInfo = ownerTexInfo->vkViewCreateInfo;
    imageViewCreateInfo.format = RdToVkFormat(view.format);
    imageViewCreateInfo.components = ToVkComponents(view);

    VkImageViewUsageCreateInfo usageInfo = {};
    if (DeviceExtensionEnabled(VK_KHR_MAINTENANCE_2_EXTENSION_NAME)) {
        // May need to make VK_KHR_maintenance2 mandatory and thus has Vulkan 1.1 be our minimum supported version
        // if we require setting this information. Vulkan 1.0 may simply not care.
        if (imageViewCreateInfo.format != ownerTexInfo->vkViewCreateInfo.format) {
            usageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO;
            usageInfo.usage = ownerTexInfo->vkCreateInfo.usage;

            // Certain features may not be available for the format of the view.
            {
                VkFormatProperties properties = {};
                vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, RdToVkFormat(view.format), &properties);
                const VkFormatFeatureFlags &supportedFlags = ownerTexInfo->vkCreateInfo.tiling == VK_IMAGE_TILING_LINEAR
                                                                 ? properties.linearTilingFeatures
                                                                 : properties.optimalTilingFeatures;
                if ((usageInfo.usage & VK_IMAGE_USAGE_STORAGE_BIT) &&
                    !(supportedFlags & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
                    usageInfo.usage &= ~static_cast<std::uint32_t>(VK_IMAGE_USAGE_STORAGE_BIT);
                }
                if ((usageInfo.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &&
                    !(supportedFlags & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) {
                    usageInfo.usage &= ~static_cast<std::uint32_t>(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
                }
            }

            imageViewCreateInfo.pNext = &usageInfo;
        }
    }

    VkImageView newVkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &newVkImageView);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan image view for shared texture (VkResult error {})",
                        Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    auto *texInfo = new TextureInfo(*ownerTexInfo);
    texInfo->vkView = newVkImageView;
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->vkViewCreateInfo.pNext = nullptr; // the usage info lived on this call's stack
    texInfo->allocation = {};

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateImageView: 0x{:X} for 0x{:X}", HandleId(newVkImageView),
                       HandleId(ownerTexInfo->vkViewCreateInfo.image));
    }

    return DriverTextureId{IdOf(texInfo)};
}

DriverTextureId VulkanDriver::TextureCreateSharedFromSlice(DriverTextureId originalTexture, const TextureView &view,
                                                           TextureSliceType sliceType, std::uint32_t layer,
                                                           std::uint32_t layers, std::uint32_t mipmap,
                                                           std::uint32_t mipmaps) {
    const TextureInfo *ownerTexInfo = As<const TextureInfo>(originalTexture.id);
    if (!ownerTexInfo->allocation.handle && !ownerTexInfo->createdFromExtension) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: a shared texture needs an owner with memory or from an extension");
        return DriverTextureId();
    }

    VkImageViewCreateInfo imageViewCreateInfo = ownerTexInfo->vkViewCreateInfo;
    switch (sliceType) {
    case TextureSliceType::Slice2D: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    } break;
    case TextureSliceType::Slice3D: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
    } break;
    case TextureSliceType::SliceCubemap: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    } break;
    case TextureSliceType::Slice2DArray: {
        imageViewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    } break;
    default: {
        return DriverTextureId();
    }
    }
    imageViewCreateInfo.format = RdToVkFormat(view.format);
    imageViewCreateInfo.components = ToVkComponents(view);
    imageViewCreateInfo.subresourceRange.baseMipLevel = mipmap;
    imageViewCreateInfo.subresourceRange.levelCount = mipmaps;
    imageViewCreateInfo.subresourceRange.baseArrayLayer = layer;
    imageViewCreateInfo.subresourceRange.layerCount = layers;

    VkImageView newVkImageView = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateImageView(m_VkDevice, &imageViewCreateInfo,
                          VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &newVkImageView);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: couldn't create Vulkan image view for shared texture from slice (VkResult error {})",
            Raw(err));
        return DriverTextureId();
    }

    // Bookkeep.

    auto *texInfo = new TextureInfo(*ownerTexInfo);
    texInfo->vkView = newVkImageView;
    texInfo->vkViewCreateInfo = imageViewCreateInfo;
    texInfo->allocation = {};

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateImageView: 0x{:X} for 0x{:X} ({} {} {} {})", HandleId(newVkImageView),
                       HandleId(ownerTexInfo->vkViewCreateInfo.image), mipmap, mipmaps, layer, layers);
    }

    return DriverTextureId{IdOf(texInfo)};
}

void VulkanDriver::TextureFree(DriverTextureId texture) {
    TextureInfo *texInfo = As<TextureInfo>(texture.id);
    vkDestroyImageView(m_VkDevice, texInfo->vkView, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW));
    if (texInfo->allocation.handle) {
        if (!m_ContextDriver->ExtraGpuMemoryTrackingEnabled()) {
            vmaDestroyImage(m_Allocator, texInfo->vkViewCreateInfo.image, texInfo->allocation.handle);
        } else {
            vkDestroyImage(m_VkDevice, texInfo->vkImage, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER));
            vmaFreeMemory(m_Allocator, texInfo->allocation.handle);
        }
    }
    delete texInfo;
}

std::uint64_t VulkanDriver::TextureGetAllocationSize(DriverTextureId texture) {
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);
    return texInfo->allocation.info.size;
}

void VulkanDriver::TextureGetCopyableLayout(DriverTextureId texture, const TextureSubresource &subresource,
                                            TextureCopyableLayout *layout) {
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);

    const std::uint32_t w = std::max(1u, texInfo->vkCreateInfo.extent.width >> subresource.mipmap);
    const std::uint32_t h = std::max(1u, texInfo->vkCreateInfo.extent.height >> subresource.mipmap);
    const std::uint32_t d = std::max(1u, texInfo->vkCreateInfo.extent.depth >> subresource.mipmap);

    std::uint32_t bw = 0;
    std::uint32_t bh = 0;
    FormatBlockDimensions(texInfo->rdFormat, bw, bh);

    std::uint32_t sbw = 0;
    std::uint32_t sbh = 0;
    *layout = {};
    layout->size = ImageFormatRequiredSize(texInfo->rdFormat, w, h, d, kOneMipmap, &sbw, &sbh);
    layout->rowPitch = layout->size / ((sbh / bh) * d);
}

std::vector<std::uint8_t> VulkanDriver::TextureGetData(DriverTextureId texture, std::uint32_t layer) {
    const TextureInfo *tex = As<const TextureInfo>(texture.id);

    const DataFormat texFormat = tex->rdFormat;
    const std::uint32_t texWidth = tex->vkCreateInfo.extent.width;
    const std::uint32_t texHeight = tex->vkCreateInfo.extent.height;
    const std::uint32_t texDepth = tex->vkCreateInfo.extent.depth;
    const std::uint32_t texMipmaps = tex->vkCreateInfo.mipLevels;

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 0;
    std::uint32_t tightMipSize =
        ImageFormatRequiredSize(texFormat, texWidth, texHeight, texDepth, texMipmaps, &width, &height, &depth);

    std::vector<std::uint8_t> imageData(tightMipSize);

    std::uint32_t blockw = 0;
    std::uint32_t blockh = 0;
    FormatBlockDimensions(texFormat, blockw, blockh);
    const std::uint32_t blockSize = FormatBlockByteSize(texFormat);
    const std::uint32_t pixelSize = FormatPixelSize(texFormat);

    void *dataPtr = nullptr;
    const VkResult err = vmaMapMemory(m_Allocator, tex->allocation.handle, &dataPtr);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't map Vulkan memory for texture (VkResult error {})", Raw(err));
        return {};
    }

    {
        std::uint8_t *w = imageData.data();

        std::uint32_t mipmapOffset = 0;
        for (std::uint32_t mmI = 0; mmI < texMipmaps; mmI++) {
            const std::uint32_t imageTotal =
                ImageFormatRequiredSize(texFormat, texWidth, texHeight, texDepth, mmI + 1, &width, &height, &depth);

            std::uint8_t *writePtrMipmap = w + mipmapOffset;
            tightMipSize = imageTotal - mipmapOffset;

            VkImageSubresource vkSubres = {};
            vkSubres.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            vkSubres.arrayLayer = layer;
            vkSubres.mipLevel = mmI;

            VkSubresourceLayout vkLayout = {};
            vkGetImageSubresourceLayout(m_VkDevice, tex->vkViewCreateInfo.image, &vkSubres, &vkLayout);

            for (std::uint32_t z = 0; z < depth; z++) {
                std::uint8_t *writePtr = writePtrMipmap + z * tightMipSize / depth;
                const std::uint8_t *sliceReadPtr =
                    static_cast<const std::uint8_t *>(dataPtr) + vkLayout.offset + z * vkLayout.depthPitch;

                if (blockSize > 1) {
                    // Compressed.
                    const std::uint32_t lineWidth = (blockSize * (width / blockw));
                    for (std::uint32_t y = 0; y < height / blockh; y++) {
                        const std::uint8_t *rptr = sliceReadPtr + y * vkLayout.rowPitch;
                        std::uint8_t *wptr = writePtr + y * lineWidth;

                        std::memcpy(wptr, rptr, lineWidth);
                    }
                } else {
                    // Uncompressed.
                    for (std::uint32_t y = 0; y < height; y++) {
                        const std::uint8_t *rptr = sliceReadPtr + y * vkLayout.rowPitch;
                        std::uint8_t *wptr = writePtr + y * pixelSize * width;
                        std::memcpy(wptr, rptr, static_cast<std::uint64_t>(pixelSize) * width);
                    }
                }
            }

            mipmapOffset = imageTotal;
        }
    }

    vmaUnmapMemory(m_Allocator, tex->allocation.handle);

    return imageData;
}

TextureUsage VulkanDriver::TextureGetUsagesSupportedByFormat(DataFormat format, bool cpuReadable) {
    if (format >= DataFormat::Astc4x4SfloatBlock && format <= DataFormat::Astc12x12SfloatBlock &&
        !DeviceExtensionEnabled(VK_EXT_TEXTURE_COMPRESSION_ASTC_HDR_EXTENSION_NAME)) {
        // Formats that were introduced later with extensions must not reach vkGetPhysicalDeviceFormatProperties if
        // the extension isn't available. This means it's not supported.
        return TextureUsage::None;
    }
    VkFormatProperties properties = {};
    vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, RdToVkFormat(format), &properties);

    const VkFormatFeatureFlags &flags =
        cpuReadable ? properties.linearTilingFeatures : properties.optimalTilingFeatures;

    // Everything supported by default makes an all-or-nothing check easier for the caller.
    auto supported = static_cast<TextureUsage>(std::numeric_limits<std::uint32_t>::max());

    if (!(flags & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        supported = ClearFlag(supported, TextureUsage::Sampling);
    }
    if (!(flags & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) {
        supported = ClearFlag(supported, TextureUsage::ColorAttachment);
    }
    if (!(flags & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        supported = ClearFlag(supported, TextureUsage::DepthStencilAttachment);
        supported = ClearFlag(supported, TextureUsage::DepthResolveAttachment);
    }
    if (!(flags & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) {
        supported = ClearFlag(supported, TextureUsage::Storage);
    }
    if (!(flags & VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT)) {
        supported = ClearFlag(supported, TextureUsage::StorageAtomic);
    }
    if (format != DataFormat::R8Uint && format != DataFormat::R8G8Unorm) {
        supported = ClearFlag(supported, TextureUsage::VrsAttachment);
    }

    return supported;
}

bool VulkanDriver::TextureCanMakeSharedWithFormat(DriverTextureId, DataFormat, bool &rawReinterpretation) {
    rawReinterpretation = false;
    return true;
}

/*****************/
/**** SAMPLER ****/
/*****************/

// SamplerRepeat == VkSamplerAddressMode.
static_assert(Raw(SamplerRepeat::Repeat) == VK_SAMPLER_ADDRESS_MODE_REPEAT);
static_assert(Raw(SamplerRepeat::MirroredRepeat) == VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
static_assert(Raw(SamplerRepeat::ClampToEdge) == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
static_assert(Raw(SamplerRepeat::ClampToBorder) == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER);
static_assert(Raw(SamplerRepeat::MirrorClampToEdge) == VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE);

// SamplerBorderColor == VkBorderColor.
static_assert(Raw(SamplerBorderColor::FloatTransparentBlack) == VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK);
static_assert(Raw(SamplerBorderColor::IntTransparentBlack) == VK_BORDER_COLOR_INT_TRANSPARENT_BLACK);
static_assert(Raw(SamplerBorderColor::FloatOpaqueBlack) == VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK);
static_assert(Raw(SamplerBorderColor::IntOpaqueBlack) == VK_BORDER_COLOR_INT_OPAQUE_BLACK);
static_assert(Raw(SamplerBorderColor::FloatOpaqueWhite) == VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE);
static_assert(Raw(SamplerBorderColor::IntOpaqueWhite) == VK_BORDER_COLOR_INT_OPAQUE_WHITE);

DriverSamplerId VulkanDriver::SamplerCreate(const SamplerSpec &state) {
    VkSamplerCreateInfo samplerCreateInfo = {};
    samplerCreateInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerCreateInfo.pNext = nullptr;
    samplerCreateInfo.flags = 0;
    samplerCreateInfo.magFilter = state.magFilter == SamplerFilter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    samplerCreateInfo.minFilter = state.minFilter == SamplerFilter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    samplerCreateInfo.mipmapMode =
        state.mipFilter == SamplerFilter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerCreateInfo.addressModeU = static_cast<VkSamplerAddressMode>(state.repeatU);
    samplerCreateInfo.addressModeV = static_cast<VkSamplerAddressMode>(state.repeatV);
    samplerCreateInfo.addressModeW = static_cast<VkSamplerAddressMode>(state.repeatW);
    samplerCreateInfo.mipLodBias = state.lodBias;
    samplerCreateInfo.anisotropyEnable = state.useAnisotropy && (m_PhysicalDeviceFeatures.samplerAnisotropy == VK_TRUE);
    samplerCreateInfo.maxAnisotropy = state.anisotropyMax;
    samplerCreateInfo.compareEnable = state.enableCompare;
    samplerCreateInfo.compareOp = static_cast<VkCompareOp>(state.compareOp);
    samplerCreateInfo.minLod = state.minLod;
    samplerCreateInfo.maxLod = state.maxLod;
    samplerCreateInfo.borderColor = static_cast<VkBorderColor>(state.borderColor);
    samplerCreateInfo.unnormalizedCoordinates = state.unnormalizedUvw;

    VkSampler vkSampler = VK_NULL_HANDLE;
    const VkResult res = vkCreateSampler(m_VkDevice, &samplerCreateInfo,
                                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SAMPLER), &vkSampler);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan sampler (VkResult error {})", Raw(res));
        return DriverSamplerId();
    }

    return DriverSamplerId{HandleId(vkSampler)};
}

void VulkanDriver::SamplerFree(DriverSamplerId sampler) {
    vkDestroySampler(m_VkDevice, HandleOf<VkSampler>(sampler.id),
                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SAMPLER));
}

bool VulkanDriver::SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter filter) {
    switch (filter) {
    case SamplerFilter::Nearest: {
        return true;
    }
    case SamplerFilter::Linear: {
        VkFormatProperties properties = {};
        vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, RdToVkFormat(format), &properties);
        return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
    }
    }
    return false;
}

/**********************/
/**** VERTEX ARRAY ****/
/**********************/

DriverVertexFormatId VulkanDriver::VertexFormatCreate(std::span<const DriverVertexAttribute> vertexAttribs,
                                                      const VertexAttributeBindingsMap &vertexBindings) {
    // Pre-bookkeep.
    auto *vfInfo = new VertexFormatInfo();

    vfInfo->vkBindings.reserve(vertexBindings.size());
    for (const auto &[bindingIndex, binding] : vertexBindings) {
        VkVertexInputBindingDescription vkBinding = {};
        vkBinding.binding = bindingIndex;
        vkBinding.stride = binding.stride;
        vkBinding.inputRate = binding.frequency == VertexFrequency::Instance ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                             : VK_VERTEX_INPUT_RATE_VERTEX;
        vfInfo->vkBindings.push_back(vkBinding);
    }
    vfInfo->vkAttributes.resize(vertexAttribs.size());
    for (std::uint32_t i = 0; i < vertexAttribs.size(); i++) {
        vfInfo->vkAttributes[i] = {};
        vfInfo->vkAttributes[i].binding = vertexAttribs[i].binding;
        vfInfo->vkAttributes[i].location = vertexAttribs[i].location;
        vfInfo->vkAttributes[i].format = RdToVkFormat(vertexAttribs[i].format);
        vfInfo->vkAttributes[i].offset = vertexAttribs[i].offset;
    }

    vfInfo->vkCreateInfo = {};
    vfInfo->vkCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vfInfo->vkCreateInfo.vertexBindingDescriptionCount = static_cast<std::uint32_t>(vfInfo->vkBindings.size());
    vfInfo->vkCreateInfo.pVertexBindingDescriptions = PtrOrNull(vfInfo->vkBindings);
    vfInfo->vkCreateInfo.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(vfInfo->vkAttributes.size());
    vfInfo->vkCreateInfo.pVertexAttributeDescriptions = PtrOrNull(vfInfo->vkAttributes);

    return DriverVertexFormatId{IdOf(vfInfo)};
}

void VulkanDriver::VertexFormatFree(DriverVertexFormatId vertexFormat) {
    VertexFormatInfo *vfInfo = As<VertexFormatInfo>(vertexFormat.id);
    delete vfInfo;
}
