/*****************/
/**** BUFFERS ****/
/*****************/

// DriverBufferUsage == VkBufferUsageFlagBits.
static_assert(Raw(DriverBufferUsage::TransferFrom) == VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
static_assert(Raw(DriverBufferUsage::TransferTo) == VK_BUFFER_USAGE_TRANSFER_DST_BIT);
static_assert(Raw(DriverBufferUsage::Texel) == VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Uniform) == VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Storage) == VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Index) == VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Vertex) == VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::Indirect) == VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
static_assert(Raw(DriverBufferUsage::ShaderBindingTable) == VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR);
static_assert(Raw(DriverBufferUsage::DeviceAddress) == VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
static_assert(Raw(DriverBufferUsage::AccelerationStructureBuildInputReadOnly) ==
              VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR);
static_assert(Raw(DriverBufferUsage::AccelerationStructureStorage) ==
              VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);

namespace {
constexpr std::uint32_t kBufferBaseAlignment = 16u; // 16 bytes is reasonable.
// We can encode the frame index in 2 bits since m_FrameCount won't be > 4.
constexpr std::uint64_t kDynamicOffsetBitsPerBuffer = 2UL;
constexpr std::uint64_t kPreviousFrame = 1ul;

// Godot's STEPIFY: value rounded up to a multiple of step.
constexpr std::uint64_t Stepify(std::uint64_t value, std::uint64_t step) { return ((value + step - 1) / step) * step; }
} // namespace

DriverBufferId VulkanDriver::BufferCreate(std::uint64_t size, DriverBufferUsage usage,
                                          MemoryAllocationType allocationType, std::uint64_t framesDrawn) {
    std::uint32_t alignment = kBufferBaseAlignment;
    if (HasFlag(usage, DriverBufferUsage::Uniform)) {
        // Some GPUs (e.g. NVIDIA) have absurdly high alignments, like 256 bytes.
        alignment = std::max(
            alignment, static_cast<std::uint32_t>(m_PhysicalDeviceProperties.limits.minUniformBufferOffsetAlignment));
    }
    if (HasFlag(usage, DriverBufferUsage::Storage)) {
        // This shouldn't be a problem since it's often <= 16 bytes. But do it just in case.
        alignment = std::max(
            alignment, static_cast<std::uint32_t>(m_PhysicalDeviceProperties.limits.minStorageBufferOffsetAlignment));
    }
    // Align the size. This is specially important for DriverBufferUsage::DynamicPersistent buffers.
    // For the rest, it should work thanks to VMA taking care of the details. But still align just in case.
    size = Stepify(size, alignment);

    const std::uint64_t originalSize = size;
    if (HasFlag(usage, DriverBufferUsage::DynamicPersistent)) {
        size = size * m_FrameCount;
    }
    VkBufferCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    createInfo.size = size;
    createInfo.usage = Raw(ClearFlag(usage, DriverBufferUsage::DynamicPersistent));
    createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaMemoryUsage vmaUsage = VMA_MEMORY_USAGE_UNKNOWN;
    std::uint32_t vmaFlagsToRemove = 0;
    const bool extraGpuMemoryTracking = m_ContextDriver->ExtraGpuMemoryTrackingEnabled();

    VmaAllocationCreateInfo allocCreateInfo = {};
    switch (allocationType) {
    case MemoryAllocationType::Cpu: {
        const bool isSrc = HasFlag(usage, DriverBufferUsage::TransferFrom);
        const bool isDst = HasFlag(usage, DriverBufferUsage::TransferTo);
        if (isSrc && !isDst) {
            // Looks like a staging buffer: CPU maps, writes sequentially, then GPU copies to VRAM.
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
            allocCreateInfo.preferredFlags |= VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            vmaFlagsToRemove |= VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        }
        if (isDst && !isSrc) {
            // Looks like a readback buffer: GPU copies from VRAM, then CPU maps and reads.
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
            allocCreateInfo.preferredFlags |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
            vmaFlagsToRemove |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        }
        vmaUsage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        allocCreateInfo.requiredFlags = (VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    } break;
    case MemoryAllocationType::Gpu: {
        vmaUsage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (!extraGpuMemoryTracking) {
            // We must set it right now or else vmaFindMemoryTypeIndexForBufferInfo will use wrong parameters.
            allocCreateInfo.usage = vmaUsage;
        }
        if (HasFlag(usage, DriverBufferUsage::DynamicPersistent)) {
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        }
        allocCreateInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        if (size <= kSmallAllocationMaxSize) {
            std::uint32_t memTypeIndex = 0;
            vmaFindMemoryTypeIndexForBufferInfo(m_Allocator, &createInfo, &allocCreateInfo, &memTypeIndex);
            allocCreateInfo.pool = FindOrCreateSmallAllocsPool(memTypeIndex);
        }
    } break;
    case MemoryAllocationType::GpuMappable: {
        if (m_DeviceLocalHostVisibleHostCoherentMemorySupport) {
            vmaUsage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            allocCreateInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
            allocCreateInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        } else {
            RUNIC_LOG_ERROR("RUNIC: vulkan: GPU mappable buffers are unsupported on this device");
            return DriverBufferId();
        }
    } break;
    }

    VkBuffer vkBuffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo allocInfo = {};

    if (!extraGpuMemoryTracking) {
        allocCreateInfo.preferredFlags &= ~vmaFlagsToRemove;
        allocCreateInfo.usage = vmaUsage;
        const VkResult err =
            vmaCreateBuffer(m_Allocator, &createInfo, &allocCreateInfo, &vkBuffer, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't create buffer of size: {} (VkResult error {})", size, Raw(err));
            return DriverBufferId();
        }
    } else {
        VkResult err = vkCreateBuffer(m_VkDevice, &createInfo,
                                      VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER), &vkBuffer);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't create buffer of size: {} (VkResult error {})", size, Raw(err));
            return DriverBufferId();
        }
        err = vmaAllocateMemoryForBuffer(m_Allocator, vkBuffer, &allocCreateInfo, &allocation, &allocInfo);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't allocate memory for buffer of size: {} (VkResult error {})", size,
                            Raw(err));
            return DriverBufferId();
        }
        err = vmaBindBufferMemory2(m_Allocator, allocation, 0, vkBuffer, nullptr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: can't bind memory to buffer of size: {} (VkResult error {})", size,
                            Raw(err));
            return DriverBufferId();
        }
    }

    // Bookkeep.
    BufferInfo *bufInfo = nullptr;
    if (HasFlag(usage, DriverBufferUsage::DynamicPersistent)) {
        void *persistentPtr = nullptr;
        const VkResult err = vmaMapMemory(m_Allocator, allocation, &persistentPtr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't map Vulkan buffer memory (VkResult error {})", Raw(err));
            return DriverBufferId();
        }

        auto *dynBuffer = new BufferDynamicInfo();
        bufInfo = dynBuffer;
        dynBuffer->lastFrameMapped = framesDrawn - kPreviousFrame;
        dynBuffer->frameIdx = 0u;
        dynBuffer->persistentPtr = static_cast<std::uint8_t *>(persistentPtr);
    } else {
        bufInfo = new BufferInfo();
    }
    bufInfo->vkBuffer = vkBuffer;
    bufInfo->allocation.handle = allocation;
    bufInfo->allocation.size = allocInfo.size;
    bufInfo->size = originalSize;

    return DriverBufferId{IdOf(bufInfo)};
}

bool VulkanDriver::BufferSetTexelFormat(DriverBufferId buffer, DataFormat format) {
    BufferInfo *bufInfo = As<BufferInfo>(buffer.id);

    RUNIC_ASSERT(!bufInfo->vkView);

    VkBufferViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO;
    viewCreateInfo.buffer = bufInfo->vkBuffer;
    viewCreateInfo.format = RdToVkFormat(format);
    viewCreateInfo.range = bufInfo->allocation.size;

    const VkResult res =
        vkCreateBufferView(m_VkDevice, &viewCreateInfo,
                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER_VIEW), &bufInfo->vkView);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan buffer view (VkResult error {})", Raw(res));
        return false;
    }

    return true;
}

void VulkanDriver::BufferFree(DriverBufferId buffer) {
    BufferInfo *bufInfo = As<BufferInfo>(buffer.id);
    if (bufInfo->vkView) {
        vkDestroyBufferView(m_VkDevice, bufInfo->vkView,
                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER_VIEW));
    }

    if (bufInfo->IsDynamic()) {
        vmaUnmapMemory(m_Allocator, bufInfo->allocation.handle);
    }

    if (!m_ContextDriver->ExtraGpuMemoryTrackingEnabled()) {
        vmaDestroyBuffer(m_Allocator, bufInfo->vkBuffer, bufInfo->allocation.handle);
    } else {
        vkDestroyBuffer(m_VkDevice, bufInfo->vkBuffer, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_BUFFER));
        vmaFreeMemory(m_Allocator, bufInfo->allocation.handle);
    }

    if (bufInfo->IsDynamic()) {
        delete static_cast<BufferDynamicInfo *>(bufInfo);
    } else {
        delete bufInfo;
    }
}

std::uint64_t VulkanDriver::BufferGetAllocationSize(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    return bufInfo->allocation.size;
}

std::uint8_t *VulkanDriver::BufferMap(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    if (bufInfo->IsDynamic()) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: buffer must NOT have DriverBufferUsage::DynamicPersistent. Use "
                        "BufferPersistentMapAdvance() instead.");
        return nullptr;
    }
    void *dataPtr = nullptr;
    const VkResult err = vmaMapMemory(m_Allocator, bufInfo->allocation.handle, &dataPtr);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't map buffer memory (VkResult error {})", Raw(err));
        return nullptr;
    }
    return static_cast<std::uint8_t *>(dataPtr);
}

void VulkanDriver::BufferUnmap(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    vmaUnmapMemory(m_Allocator, bufInfo->allocation.handle);
}

std::uint8_t *VulkanDriver::BufferPersistentMapAdvance(DriverBufferId buffer, std::uint64_t framesDrawn) {
    BufferDynamicInfo *bufInfo = As<BufferDynamicInfo>(buffer.id);
    if (!bufInfo->IsDynamic()) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: buffer must have DriverBufferUsage::DynamicPersistent. Use BufferMap() instead.");
        return nullptr;
    }
    if (bufInfo->lastFrameMapped == framesDrawn) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: buffers with DriverBufferUsage::DynamicPersistent must only be mapped once "
                        "per frame. Otherwise there could be race conditions with the GPU. Amalgamate all data "
                        "uploading into one map(), use an extra buffer, or remove the bit.");
        return nullptr;
    }
    bufInfo->lastFrameMapped = framesDrawn;
    bufInfo->frameIdx = (bufInfo->frameIdx + 1u) % m_FrameCount;
    return bufInfo->persistentPtr + bufInfo->frameIdx * bufInfo->size;
}

std::uint64_t VulkanDriver::BufferGetDynamicOffsets(std::span<const DriverBufferId> buffers) {
    std::uint64_t mask = 0u;
    std::uint64_t shift = 0u;

    for (const DriverBufferId &buf : buffers) {
        const BufferInfo *bufInfo = As<const BufferInfo>(buf.id);
        if (!bufInfo->IsDynamic()) {
            continue;
        }
        mask |= static_cast<std::uint64_t>(bufInfo->frameIdx) << shift;
        shift += kDynamicOffsetBitsPerBuffer;
    }

    return mask;
}

void VulkanDriver::BufferFlush(DriverBufferId buffer) {
    BufferDynamicInfo *bufInfo = As<BufferDynamicInfo>(buffer.id);

    VkMemoryPropertyFlags memPropsFlags = 0;
    vmaGetAllocationMemoryProperties(m_Allocator, bufInfo->allocation.handle, &memPropsFlags);

    const bool needsFlushing = !(memPropsFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    if (needsFlushing) {
        if (bufInfo->IsDynamic()) {
            m_PendingFlushes.allocations.push_back(bufInfo->allocation.handle);
            m_PendingFlushes.offsets.push_back(bufInfo->frameIdx * bufInfo->size);
            m_PendingFlushes.sizes.push_back(bufInfo->size);
        } else {
            m_PendingFlushes.allocations.push_back(bufInfo->allocation.handle);
            m_PendingFlushes.offsets.push_back(0u);
            m_PendingFlushes.sizes.push_back(VK_WHOLE_SIZE);
        }
    }
}

std::uint64_t VulkanDriver::BufferGetDeviceAddress(DriverBufferId buffer) {
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    VkBufferDeviceAddressInfo addressInfo = {};
    addressInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    addressInfo.pNext = nullptr;
    addressInfo.buffer = bufInfo->vkBuffer;
    return vkGetBufferDeviceAddress(m_VkDevice, &addressInfo);
}
