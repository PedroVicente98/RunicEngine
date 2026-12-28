/*********************/
/**** UNIFORM SET ****/
/*********************/

namespace {
constexpr int kNoLinearPool = -1;
constexpr std::uint32_t kOneSet = 1;
constexpr std::uint32_t kIdsPerSamplerWithResource = 2; // a sampler ID, then the texture or buffer ID
constexpr std::uint32_t kSamplerSlot = 0;
constexpr std::uint32_t kResourceSlot = 1;
constexpr std::uint32_t kFirstId = 0;
constexpr std::uint32_t kOneAccelerationStructure = 1;
constexpr std::uint32_t kNoCopies = 0;
constexpr VkDescriptorPoolCreateFlags kLinearPoolFlags = 0;
constexpr VkDescriptorPoolResetFlags kNoResetFlags = 0;
constexpr std::uint32_t kDynamicOffsetShift = 4u;
constexpr std::uint32_t kMaxFrameIndexInMask = 16u;

// Godot's ALLOCA_ARRAY storage for one uniform set: each array keeps its address until the descriptors are written.
struct DescriptorWriteStorage {
    std::vector<std::vector<VkDescriptorImageInfo>> imageInfos;
    std::vector<std::vector<VkDescriptorBufferInfo>> bufferInfos;
    std::vector<std::vector<VkBufferView>> bufferViews;
    std::vector<std::unique_ptr<VkWriteDescriptorSetAccelerationStructureKHR>> accelerationStructureWrites;

    template <typename T> T *Make(std::vector<std::vector<T>> &arrays, std::size_t count) {
        arrays.emplace_back(count);
        return arrays.back().data();
    }
};
} // namespace

VkDescriptorPool VulkanDriver::DescriptorSetPoolCreate(const DescriptorSetPoolKey &key, bool linearPool) {
    // Here comes more vulkan API strangeness.
    std::array<VkDescriptorPoolSize, kUniformTypeCount> vkSizes = {};
    std::uint32_t vkSizesCount = 0;
    {
        auto add = [&](VkDescriptorType type, std::uint32_t count) {
            VkDescriptorPoolSize &currVkSize = vkSizes[vkSizesCount];
            currVkSize = {};
            currVkSize.type = type;
            currVkSize.descriptorCount = count * m_MaxDescriptorSetsPerPool;
            vkSizesCount++;
        };
        auto count = [&](UniformType type) -> std::uint32_t { return key.uniformType[Raw(type)]; };

        if (count(UniformType::Sampler)) {
            add(VK_DESCRIPTOR_TYPE_SAMPLER, count(UniformType::Sampler));
        }
        if (count(UniformType::SamplerWithTexture)) {
            add(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count(UniformType::SamplerWithTexture));
        }
        if (count(UniformType::Texture)) {
            add(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, count(UniformType::Texture));
        }
        if (count(UniformType::StorageImage)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, count(UniformType::StorageImage));
        }
        if (count(UniformType::TextureBuffer) || count(UniformType::SamplerWithTextureBuffer)) {
            add(VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
                count(UniformType::TextureBuffer) + count(UniformType::SamplerWithTextureBuffer));
        }
        if (count(UniformType::ImageBuffer)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, count(UniformType::ImageBuffer));
        }
        if (count(UniformType::UniformBuffer)) {
            add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count(UniformType::UniformBuffer));
        }
        if (count(UniformType::UniformBufferDynamic)) {
            add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, count(UniformType::UniformBufferDynamic));
        }
        if (count(UniformType::StorageBuffer)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, count(UniformType::StorageBuffer));
        }
        if (count(UniformType::StorageBufferDynamic)) {
            add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, count(UniformType::StorageBufferDynamic));
        }
        if (count(UniformType::InputAttachment)) {
            add(VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, count(UniformType::InputAttachment));
        }
        if (count(UniformType::AccelerationStructure)) {
            add(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, count(UniformType::AccelerationStructure));
        }
        RUNIC_ASSERT(vkSizesCount <= kUniformTypeCount);
    }

    VkDescriptorPoolCreateInfo descriptorSetPoolCreateInfo = {};
    descriptorSetPoolCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    if (m_LinearDescriptorPoolsEnabled && linearPool) {
        descriptorSetPoolCreateInfo.flags = kLinearPoolFlags;
    } else {
        // Can't think how somebody may NOT need this flag.
        descriptorSetPoolCreateInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    }
    descriptorSetPoolCreateInfo.maxSets = m_MaxDescriptorSetsPerPool;
    descriptorSetPoolCreateInfo.poolSizeCount = vkSizesCount;
    descriptorSetPoolCreateInfo.pPoolSizes = vkSizes.data();

    VkDescriptorPool vkPool = VK_NULL_HANDLE;
    const VkResult res =
        vkCreateDescriptorPool(m_VkDevice, &descriptorSetPoolCreateInfo,
                               VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_POOL), &vkPool);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan descriptor pool (VkResult error {})", Raw(res));
        return VK_NULL_HANDLE;
    }

    return vkPool;
}

void VulkanDriver::DescriptorSetPoolUnreference(DescriptorSetPools::iterator poolSetsIt,
                                                VkDescriptorPool vkDescriptorPool, int linearPoolIndex) {
    auto poolRcsIt = poolSetsIt->second.find(vkDescriptorPool);
    poolRcsIt->second--;
    if (poolRcsIt->second == 0) {
        vkDestroyDescriptorPool(m_VkDevice, vkDescriptorPool,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_POOL));
        poolSetsIt->second.erase(vkDescriptorPool);
        if (poolSetsIt->second.empty()) {
            if (m_LinearDescriptorPoolsEnabled && linearPoolIndex >= 0) {
                m_LinearDescriptorSetPools[linearPoolIndex].erase(poolSetsIt);
            } else {
                m_DescriptorSetPools.erase(poolSetsIt);
            }
        }
    }
}

DriverUniformSetId VulkanDriver::UniformSetCreate(std::span<const BoundUniform> uniforms, DriverShaderId shader,
                                                  std::uint32_t setIndex, int linearPoolIndex) {
    if (!m_LinearDescriptorPoolsEnabled) {
        linearPoolIndex = kNoLinearPool;
    }
    DescriptorSetPoolKey poolKey;

    // We first gather dynamic arrays in a local array because the growth of a vector is not efficient when the
    // number of elements is unknown.
    std::array<const BufferInfo *, kMaxDynamicBuffers> dynamicBuffers = {};
    std::uint32_t numDynamicBuffers = 0u;

    // Immutable samplers will be skipped so we need to track the number of vkWrites used.
    std::vector<VkWriteDescriptorSet> vkWrites(uniforms.size());
    DescriptorWriteStorage storage;
    std::uint32_t writesAmount = 0;
    for (std::uint32_t i = 0; i < uniforms.size(); i++) {
        const BoundUniform &uniform = uniforms[i];

        vkWrites[writesAmount] = {};
        vkWrites[writesAmount].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;

        bool addWrite = true;
        std::uint32_t numDescriptors = 1;

        switch (uniform.type) {
        case UniformType::Sampler: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());

            if (uniform.immutableSampler && m_ImmutableSamplersEnabled) {
                addWrite = false;
            } else {
                VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

                for (std::uint32_t j = 0; j < numDescriptors; j++) {
                    vkImgInfos[j] = {};
                    vkImgInfos[j].sampler = HandleOf<VkSampler>(uniform.ids[j]);
                    vkImgInfos[j].imageView = VK_NULL_HANDLE;
                    vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                }

                vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
                vkWrites[writesAmount].pImageInfo = vkImgInfos;
            }
        } break;
        case UniformType::SamplerWithTexture: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size()) / kIdsPerSamplerWithResource;
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const TextureInfo *texture =
                    As<const TextureInfo>(uniform.ids[j * kIdsPerSamplerWithResource + kResourceSlot]);
                if (texture->transient) {
                    RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used for sampling "
                                    "in a shader.");
                }
                vkImgInfos[j] = {};
                vkImgInfos[j].sampler = HandleOf<VkSampler>(uniform.ids[j * kIdsPerSamplerWithResource + kSamplerSlot]);
                vkImgInfos[j].imageView = texture->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::Texture: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const TextureInfo *texture = As<const TextureInfo>(uniform.ids[j]);
                if (texture->transient) {
                    RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used for sampling "
                                    "in a shader.");
                }
                vkImgInfos[j] = {};
                vkImgInfos[j].imageView = texture->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::StorageImage: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const TextureInfo *texture = As<const TextureInfo>(uniform.ids[j]);
                if (texture->transient) {
                    RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used for sampling "
                                    "in a shader.");
                }
                vkImgInfos[j] = {};
                vkImgInfos[j].imageView = texture->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::TextureBuffer: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorBufferInfo *vkBufInfos = storage.Make(storage.bufferInfos, numDescriptors);
            VkBufferView *vkBufViews = storage.Make(storage.bufferViews, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[j]);
                vkBufInfos[j] = {};
                vkBufInfos[j].buffer = bufInfo->vkBuffer;
                vkBufInfos[j].range = bufInfo->size;

                vkBufViews[j] = bufInfo->vkView;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
            vkWrites[writesAmount].pBufferInfo = vkBufInfos;
            vkWrites[writesAmount].pTexelBufferView = vkBufViews;
        } break;
        case UniformType::SamplerWithTextureBuffer: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size()) / kIdsPerSamplerWithResource;
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);
            VkDescriptorBufferInfo *vkBufInfos = storage.Make(storage.bufferInfos, numDescriptors);
            VkBufferView *vkBufViews = storage.Make(storage.bufferViews, numDescriptors);

            for (std::uint32_t j = 0; j < numDescriptors; j++) {
                vkImgInfos[j] = {};
                vkImgInfos[j].sampler = HandleOf<VkSampler>(uniform.ids[j * kIdsPerSamplerWithResource + kSamplerSlot]);

                const BufferInfo *bufInfo =
                    As<const BufferInfo>(uniform.ids[j * kIdsPerSamplerWithResource + kResourceSlot]);
                vkBufInfos[j] = {};
                vkBufInfos[j].buffer = bufInfo->vkBuffer;
                vkBufInfos[j].range = bufInfo->size;

                vkBufViews[j] = bufInfo->vkView;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
            vkWrites[writesAmount].pBufferInfo = vkBufInfos;
            vkWrites[writesAmount].pTexelBufferView = vkBufViews;
        } break;
        case UniformType::ImageBuffer: {
            // Godot: CRASH_NOW_MSG("Unimplemented!"); // TODO.
            RUNIC_LOG_ERROR("RUNIC: vulkan: Unimplemented!");
            std::abort();
        } break;
        case UniformType::UniformBuffer: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer with BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_UNIFORM_BUFFER instead of "
                                "UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::UniformBufferDynamic: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (!bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer without BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_UNIFORM_BUFFER_DYNAMIC instead of "
                                "UNIFORM_TYPE_UNIFORM_BUFFER.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }
            if (numDynamicBuffers >= kMaxDynamicBuffers) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Uniform set exceeded the limit of dynamic/persistent buffers. ({}).",
                                kMaxDynamicBuffers);
                return DriverUniformSetId();
            }

            dynamicBuffers[numDynamicBuffers++] = bufInfo;
            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::StorageBuffer: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer with BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_STORAGE_BUFFER instead of "
                                "UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::StorageBufferDynamic: {
            const BufferInfo *bufInfo = As<const BufferInfo>(uniform.ids[kFirstId]);
            VkDescriptorBufferInfo *vkBufInfo = storage.Make(storage.bufferInfos, kOneDescriptor);
            vkBufInfo->buffer = bufInfo->vkBuffer;
            vkBufInfo->range = bufInfo->size;

            if (!bufInfo->IsDynamic()) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Sent a buffer without BUFFER_USAGE_DYNAMIC_PERSISTENT_BIT but binding "
                                "({}), set ({}) is UNIFORM_TYPE_STORAGE_BUFFER_DYNAMIC instead of "
                                "UNIFORM_TYPE_STORAGE_BUFFER.",
                                uniform.binding, setIndex);
                return DriverUniformSetId();
            }
            if (numDynamicBuffers >= kMaxDynamicBuffers) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: Uniform set exceeded the limit of dynamic/persistent buffers. ({}).",
                                kMaxDynamicBuffers);
                return DriverUniformSetId();
            }

            dynamicBuffers[numDynamicBuffers++] = bufInfo;
            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            vkWrites[writesAmount].pBufferInfo = vkBufInfo;
        } break;
        case UniformType::InputAttachment: {
            numDescriptors = static_cast<std::uint32_t>(uniform.ids.size());
            VkDescriptorImageInfo *vkImgInfos = storage.Make(storage.imageInfos, numDescriptors);

            for (std::uint32_t j = 0; j < uniform.ids.size(); j++) {
                vkImgInfos[j] = {};
                vkImgInfos[j].imageView = As<const TextureInfo>(uniform.ids[j])->vkView;
                vkImgInfos[j].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
            vkWrites[writesAmount].pImageInfo = vkImgInfos;
        } break;
        case UniformType::AccelerationStructure: {
            const AccelerationStructureInfo *accelInfo = As<const AccelerationStructureInfo>(uniform.ids[kFirstId]);
            auto &accelerationStructureWrite = storage.accelerationStructureWrites.emplace_back(
                std::make_unique<VkWriteDescriptorSetAccelerationStructureKHR>());
            accelerationStructureWrite->sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
            accelerationStructureWrite->accelerationStructureCount = kOneAccelerationStructure;
            accelerationStructureWrite->pAccelerationStructures = &accelInfo->vkAccelerationStructure;

            vkWrites[writesAmount].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            vkWrites[writesAmount].pNext = accelerationStructureWrite.get();
        } break;
        default: {
            RUNIC_ASSERT(false);
        }
        }

        if (addWrite) {
            vkWrites[writesAmount].dstBinding = uniform.binding;
            vkWrites[writesAmount].descriptorCount = numDescriptors;
            writesAmount++;
        }

        if (poolKey.uniformType[Raw(uniform.type)] == kMaxUniformPoolElement) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: Uniform set reached the limit of bindings for the same type ({}).",
                            kMaxUniformPoolElement);
            return DriverUniformSetId();
        }
        poolKey.uniformType[Raw(uniform.type)] += numDescriptors;
    }

    const bool linearPool = linearPoolIndex >= 0;
    DescriptorSetPools &pools = linearPool ? m_LinearDescriptorSetPools[linearPoolIndex] : m_DescriptorSetPools;
    auto poolSetsIt = pools.find(poolKey);
    if (poolSetsIt == pools.end()) {
        poolSetsIt = pools.emplace(poolKey, std::unordered_map<VkDescriptorPool, std::uint32_t>()).first;
    }

    VkDescriptorSetAllocateInfo descriptorSetAllocateInfo = {};
    descriptorSetAllocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptorSetAllocateInfo.descriptorSetCount = kOneSet;
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    descriptorSetAllocateInfo.pSetLayouts = &shaderInfo->vkDescriptorSetLayouts[setIndex];

    VkDescriptorSet vkDescriptorSet = VK_NULL_HANDLE;
    for (auto &[pool, count] : poolSetsIt->second) {
        if (count < m_MaxDescriptorSetsPerPool) {
            descriptorSetAllocateInfo.descriptorPool = pool;
            const VkResult res = vkAllocateDescriptorSets(m_VkDevice, &descriptorSetAllocateInfo, &vkDescriptorSet);

            // Break early on success.
            if (res == VK_SUCCESS) {
                break;
            }

            // "Fragmented pool" and "out of memory pool" errors are handled by creating more pools. Any other error
            // is unexpected.
            if (res != VK_ERROR_FRAGMENTED_POOL && res != VK_ERROR_OUT_OF_POOL_MEMORY) {
                RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate Vulkan descriptor sets (VkResult error {})",
                                Raw(res));
                return DriverUniformSetId();
            }
        }
    }

    // Create a new pool when no allocations could be made from the existing pools.
    if (vkDescriptorSet == VK_NULL_HANDLE) {
        descriptorSetAllocateInfo.descriptorPool = DescriptorSetPoolCreate(poolKey, linearPool);
        const VkResult res = vkAllocateDescriptorSets(m_VkDevice, &descriptorSetAllocateInfo, &vkDescriptorSet);

        // All errors are unexpected at this stage.
        if (res != VK_SUCCESS) {
            vkDestroyDescriptorPool(m_VkDevice, descriptorSetAllocateInfo.descriptorPool,
                                    VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_POOL));
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate Vulkan descriptor sets (VkResult error {})", Raw(res));
            return DriverUniformSetId();
        }
    }

    RUNIC_ASSERT(descriptorSetAllocateInfo.descriptorPool != VK_NULL_HANDLE && vkDescriptorSet != VK_NULL_HANDLE);
    poolSetsIt->second[descriptorSetAllocateInfo.descriptorPool]++;

    for (std::uint32_t i = 0; i < writesAmount; i++) {
        vkWrites[i].dstSet = vkDescriptorSet;
    }
    vkUpdateDescriptorSets(m_VkDevice, writesAmount, PtrOrNull(vkWrites), kNoCopies, nullptr);

    // Bookkeep.

    auto *usi = new UniformSetInfo();
    usi->vkDescriptorSet = vkDescriptorSet;
    if (linearPoolIndex >= 0) {
        usi->vkLinearDescriptorPool = descriptorSetAllocateInfo.descriptorPool;
    } else {
        usi->vkDescriptorPool = descriptorSetAllocateInfo.descriptorPool;
    }
    usi->poolSetsIt = poolSetsIt;
    usi->dynamicBuffers.assign(dynamicBuffers.begin(), dynamicBuffers.begin() + numDynamicBuffers);

    return DriverUniformSetId{IdOf(usi)};
}

void VulkanDriver::UniformSetFree(DriverUniformSetId uniformSet) {
    UniformSetInfo *usi = As<UniformSetInfo>(uniformSet.id);

    if (usi->vkLinearDescriptorPool) {
        // Nothing to do. All sets are freed at once using vkResetDescriptorPool.
        //
        // We can NOT decrease the reference count (i.e. call DescriptorSetPoolUnreference())
        // because the pool is linear (i.e. the freed set can't be recycled) and further calls to
        // UniformSetCreate() need usi->poolSetsIt->second to stay so that we can
        // tell if the pool has ran out of space and we need to create a new pool.
    } else {
        vkFreeDescriptorSets(m_VkDevice, usi->vkDescriptorPool, kOneSet, &usi->vkDescriptorSet);
        DescriptorSetPoolUnreference(usi->poolSetsIt, usi->vkDescriptorPool, kNoLinearPool);
    }

    delete usi;
}

bool VulkanDriver::UniformSetsHaveLinearPools() const { return true; }

std::uint32_t VulkanDriver::UniformSetsGetDynamicOffsets(std::span<const DriverUniformSetId> uniformSets,
                                                         DriverShaderId, std::uint32_t, std::uint32_t setCount) const {
    std::uint32_t mask = 0u;
    std::uint32_t shift = 0u;
    std::size_t currDynamicOffset = 0u;

    for (std::uint32_t i = 0; i < setCount; i++) {
        const UniformSetInfo *usi = As<const UniformSetInfo>(uniformSets[i].id);
        // At this point this assert should already have been validated.
        RUNIC_ASSERT(currDynamicOffset + usi->dynamicBuffers.size() <= kMaxDynamicBuffers);

        for (const BufferInfo *dynamicBuffer : usi->dynamicBuffers) {
            RUNIC_ASSERT(dynamicBuffer->frameIdx < kMaxFrameIndexInMask);
            mask |= dynamicBuffer->frameIdx << shift;
            shift += kDynamicOffsetShift;
        }
        currDynamicOffset += usi->dynamicBuffers.size();
    }

    return mask;
}

void VulkanDriver::LinearUniformSetPoolsReset(int linearPoolIndex) {
    if (m_LinearDescriptorPoolsEnabled) {
        DescriptorSetPools &poolsToReset = m_LinearDescriptorSetPools[linearPoolIndex];
        for (auto &[key, poolMap] : poolsToReset) {
            for (auto &[pool, count] : poolMap) {
                vkResetDescriptorPool(m_VkDevice, pool, kNoResetFlags);
                count = 0;
            }
        }
    }
}

// ----- COMMANDS -----

void VulkanDriver::CommandUniformSetPrepareForUse(DriverCommandBufferId, DriverUniformSetId, DriverShaderId,
                                                  std::uint32_t) {}
