/******************/
/**** BARRIERS ****/
/******************/

// PipelineStages == VkPipelineStageFlagBits.
static_assert(Raw(PipelineStages::TopOfPipe) == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT);
static_assert(Raw(PipelineStages::DrawIndirect) == VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT);
static_assert(Raw(PipelineStages::VertexInput) == VK_PIPELINE_STAGE_VERTEX_INPUT_BIT);
static_assert(Raw(PipelineStages::VertexShader) == VK_PIPELINE_STAGE_VERTEX_SHADER_BIT);
static_assert(Raw(PipelineStages::TessellationControlShader) == VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT);
static_assert(Raw(PipelineStages::TessellationEvaluationShader) ==
              VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT);
static_assert(Raw(PipelineStages::GeometryShader) == VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT);
static_assert(Raw(PipelineStages::FragmentShader) == VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
static_assert(Raw(PipelineStages::EarlyFragmentTests) == VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT);
static_assert(Raw(PipelineStages::LateFragmentTests) == VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
static_assert(Raw(PipelineStages::ColorAttachmentOutput) == VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
static_assert(Raw(PipelineStages::ComputeShader) == VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
static_assert(Raw(PipelineStages::BottomOfPipe) == VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
static_assert(Raw(PipelineStages::AllGraphics) == VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT);
static_assert(Raw(PipelineStages::AllCommands) == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
static_assert(Raw(PipelineStages::FragmentShadingRateAttachment) ==
              VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR);
static_assert(Raw(PipelineStages::FragmentDensityProcess) == VK_PIPELINE_STAGE_FRAGMENT_DENSITY_PROCESS_BIT_EXT);
static_assert(Raw(PipelineStages::RayTracingShader) == VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR);
static_assert(Raw(PipelineStages::AccelerationStructureBuild) ==
              VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);

// BarrierAccess == VkAccessFlagBits.
static_assert(Raw(BarrierAccess::IndirectCommandRead) == VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
static_assert(Raw(BarrierAccess::IndexRead) == VK_ACCESS_INDEX_READ_BIT);
static_assert(Raw(BarrierAccess::VertexAttributeRead) == VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT);
static_assert(Raw(BarrierAccess::UniformRead) == VK_ACCESS_UNIFORM_READ_BIT);
static_assert(Raw(BarrierAccess::InputAttachmentRead) == VK_ACCESS_INPUT_ATTACHMENT_READ_BIT);
static_assert(Raw(BarrierAccess::ShaderRead) == VK_ACCESS_SHADER_READ_BIT);
static_assert(Raw(BarrierAccess::ShaderWrite) == VK_ACCESS_SHADER_WRITE_BIT);
static_assert(Raw(BarrierAccess::ColorAttachmentRead) == VK_ACCESS_COLOR_ATTACHMENT_READ_BIT);
static_assert(Raw(BarrierAccess::ColorAttachmentWrite) == VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
static_assert(Raw(BarrierAccess::DepthStencilAttachmentRead) == VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
static_assert(Raw(BarrierAccess::DepthStencilAttachmentWrite) == VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
static_assert(Raw(BarrierAccess::HostRead) == VK_ACCESS_HOST_READ_BIT);
static_assert(Raw(BarrierAccess::HostWrite) == VK_ACCESS_HOST_WRITE_BIT);
static_assert(Raw(BarrierAccess::MemoryRead) == VK_ACCESS_MEMORY_READ_BIT);
static_assert(Raw(BarrierAccess::MemoryWrite) == VK_ACCESS_MEMORY_WRITE_BIT);
static_assert(Raw(BarrierAccess::FragmentShadingRateAttachmentRead) ==
              VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR);
static_assert(Raw(BarrierAccess::FragmentDensityMapAttachmentRead) == VK_ACCESS_FRAGMENT_DENSITY_MAP_READ_BIT_EXT);
static_assert(Raw(BarrierAccess::AccelerationStructureRead) == VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR);
static_assert(Raw(BarrierAccess::AccelerationStructureWrite) == VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);

namespace {
VkPipelineStageFlags RemovePipelineStageShaderBits(VkPipelineStageFlags flags) {
    flags &= ~(VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT |
               VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT | VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT |
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    return flags;
}

constexpr VkDependencyFlags kNoDependencyFlags = 0;
constexpr std::uint32_t kNoBarriers = 0;
} // namespace

void VulkanDriver::CommandPipelineBarrier(DriverCommandBufferId commandBuffer, PipelineStages srcStages,
                                          PipelineStages dstStages, std::span<const MemoryAccessBarrier> memoryBarriers,
                                          std::span<const BufferBarrier> bufferBarriers,
                                          std::span<const TextureBarrier> textureBarriers,
                                          std::span<const AccelerationStructureBarrier> accelerationStructureBarriers) {
    std::vector<VkMemoryBarrier> vkMemoryBarriers(memoryBarriers.size());
    for (std::uint32_t i = 0; i < memoryBarriers.size(); i++) {
        vkMemoryBarriers[i] = {};
        vkMemoryBarriers[i].sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        vkMemoryBarriers[i].srcAccessMask =
            RdToVkAccessFlags(memoryBarriers[i].srcAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkMemoryBarriers[i].dstAccessMask =
            RdToVkAccessFlags(memoryBarriers[i].dstAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    }

    std::vector<VkBufferMemoryBarrier> vkBufferBarriers(bufferBarriers.size());
    for (std::uint32_t i = 0; i < bufferBarriers.size(); i++) {
        vkBufferBarriers[i] = {};
        vkBufferBarriers[i].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        vkBufferBarriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkBufferBarriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkBufferBarriers[i].srcAccessMask =
            RdToVkAccessFlags(bufferBarriers[i].srcAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkBufferBarriers[i].dstAccessMask =
            RdToVkAccessFlags(bufferBarriers[i].dstAccess) & ~VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkBufferBarriers[i].buffer = As<const BufferInfo>(bufferBarriers[i].buffer.id)->vkBuffer;
        vkBufferBarriers[i].offset = bufferBarriers[i].offset;
        vkBufferBarriers[i].size = bufferBarriers[i].size;
    }

    std::vector<VkImageMemoryBarrier> vkImageBarriers(textureBarriers.size());
    for (std::uint32_t i = 0; i < textureBarriers.size(); i++) {
        const TextureInfo *texInfo = As<const TextureInfo>(textureBarriers[i].texture.id);
        vkImageBarriers[i] = {};
        vkImageBarriers[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        vkImageBarriers[i].srcAccessMask = RdToVkAccessFlags(textureBarriers[i].srcAccess);
        vkImageBarriers[i].dstAccessMask = RdToVkAccessFlags(textureBarriers[i].dstAccess);
        vkImageBarriers[i].oldLayout = RdToVkLayout(textureBarriers[i].prevLayout);
        vkImageBarriers[i].newLayout = RdToVkLayout(textureBarriers[i].nextLayout);
        vkImageBarriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkImageBarriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkImageBarriers[i].image = texInfo->vkViewCreateInfo.image;
        vkImageBarriers[i].subresourceRange.aspectMask =
            static_cast<VkImageAspectFlags>(Raw(textureBarriers[i].subresources.aspect));
        vkImageBarriers[i].subresourceRange.baseMipLevel = textureBarriers[i].subresources.baseMipmap;
        vkImageBarriers[i].subresourceRange.levelCount = textureBarriers[i].subresources.mipmapCount;
        vkImageBarriers[i].subresourceRange.baseArrayLayer = textureBarriers[i].subresources.baseLayer;
        vkImageBarriers[i].subresourceRange.layerCount = textureBarriers[i].subresources.layerCount;
    }

    const VkPipelineStageFlags srcStageFlags = RdToVkPipelineStages(srcStages);
    const VkPipelineStageFlags dstStageFlags = RdToVkPipelineStages(dstStages);
    VkPipelineStageFlags accelSrcStages = srcStageFlags;
    VkPipelineStageFlags accelDstStages = dstStageFlags;

    std::vector<VkBufferMemoryBarrier> vkAccelBarriers(accelerationStructureBarriers.size());
    for (std::uint32_t i = 0; i < accelerationStructureBarriers.size(); i++) {
        const VkAccessFlags srcAccess = RdToVkAccessFlags(accelerationStructureBarriers[i].srcAccess);
        const VkAccessFlags dstAccess = RdToVkAccessFlags(accelerationStructureBarriers[i].dstAccess);

        if (!m_RayQuerySupport) {
            // If the rayQuery feature is not enabled and a memory barrier srcAccessMask includes
            // VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR, srcStageMask must not include any of the
            // VK_PIPELINE_STAGE_*_SHADER_BIT stages except VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR
            if ((srcAccess & VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR) != 0) {
                accelSrcStages &= RemovePipelineStageShaderBits(accelSrcStages);
            }

            // If the rayQuery feature is not enabled and a memory barrier dstAccessMask includes
            // VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR, dstStageMask must not include any of the
            // VK_PIPELINE_STAGE_*_SHADER_BIT stages except VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR
            if ((dstAccess & VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR) != 0) {
                accelDstStages = RemovePipelineStageShaderBits(accelDstStages);
            }
        }

        const AccelerationStructureInfo *accelInfo =
            As<const AccelerationStructureInfo>(accelerationStructureBarriers[i].accelerationStructure.id);
        vkAccelBarriers[i] = {};
        vkAccelBarriers[i].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        vkAccelBarriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkAccelBarriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        vkAccelBarriers[i].srcAccessMask = srcAccess;
        vkAccelBarriers[i].dstAccessMask = dstAccess;
        vkAccelBarriers[i].buffer = As<const BufferInfo>(accelInfo->buffer.id)->vkBuffer;
        vkAccelBarriers[i].offset = accelerationStructureBarriers[i].offset;
        vkAccelBarriers[i].size = accelerationStructureBarriers[i].size;
    }

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCmdPipelineBarrier MEMORY {} BUFFER {} TEXTURE {} ACCELERATION STRUCTURE {}",
                       memoryBarriers.size(), bufferBarriers.size(), textureBarriers.size(),
                       accelerationStructureBarriers.size());
        for (std::uint32_t i = 0; i < memoryBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkMemoryBarrier #{} src 0x{:X} dst 0x{:X}", i,
                           vkMemoryBarriers[i].srcAccessMask, vkMemoryBarriers[i].dstAccessMask);
        }

        for (std::uint32_t i = 0; i < bufferBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkBufferMemoryBarrier #{} src 0x{:X} dst 0x{:X} buffer 0x{:x}", i,
                           vkBufferBarriers[i].srcAccessMask, vkBufferBarriers[i].dstAccessMask,
                           HandleId(vkBufferBarriers[i].buffer));
        }

        for (std::uint32_t i = 0; i < textureBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkImageMemoryBarrier #{} src 0x{:X} dst 0x{:X} image 0x{:x} old {} new "
                           "{} ({} {} {} {})",
                           i, vkImageBarriers[i].srcAccessMask, vkImageBarriers[i].dstAccessMask,
                           HandleId(vkImageBarriers[i].image), Raw(vkImageBarriers[i].oldLayout),
                           Raw(vkImageBarriers[i].newLayout), vkImageBarriers[i].subresourceRange.baseMipLevel,
                           vkImageBarriers[i].subresourceRange.levelCount,
                           vkImageBarriers[i].subresourceRange.baseArrayLayer,
                           vkImageBarriers[i].subresourceRange.layerCount);
        }

        for (std::uint32_t i = 0; i < accelerationStructureBarriers.size(); i++) {
            RUNIC_LOG_INFO("RUNIC: vulkan:   VkBufferMemoryBarrier #{} src 0x{:X} dst 0x{:X} acceleration structure "
                           "buffer 0x{:x}",
                           i, vkAccelBarriers[i].srcAccessMask, vkAccelBarriers[i].dstAccessMask,
                           HandleId(vkAccelBarriers[i].buffer));
        }
    }

    const CommandBufferInfo *commandBufferInfo = As<const CommandBufferInfo>(commandBuffer.id);
    vkCmdPipelineBarrier(commandBufferInfo->vkCommandBuffer, srcStageFlags, dstStageFlags, kNoDependencyFlags,
                         static_cast<std::uint32_t>(memoryBarriers.size()), PtrOrNull(vkMemoryBarriers),
                         static_cast<std::uint32_t>(bufferBarriers.size()), PtrOrNull(vkBufferBarriers),
                         static_cast<std::uint32_t>(textureBarriers.size()), PtrOrNull(vkImageBarriers));

    if (!accelerationStructureBarriers.empty()) {
        vkCmdPipelineBarrier(commandBufferInfo->vkCommandBuffer, accelSrcStages, accelDstStages, kNoDependencyFlags,
                             kNoBarriers, nullptr, static_cast<std::uint32_t>(accelerationStructureBarriers.size()),
                             PtrOrNull(vkAccelBarriers), kNoBarriers, nullptr);
    }
}

/****************/
/**** FENCES ****/
/****************/

namespace {
constexpr std::uint32_t kOneFence = 1;
constexpr VkBool32 kWaitAll = VK_TRUE;
constexpr std::uint64_t kWaitForever = UINT64_MAX;
} // namespace

DriverFenceId VulkanDriver::FenceCreate() {
    VkFence vkFence = VK_NULL_HANDLE;
    VkFenceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    const VkResult err =
        vkCreateFence(m_VkDevice, &createInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FENCE), &vkFence);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan fence (VkResult error {})", Raw(err));
        return DriverFenceId();
    }

    auto *fence = new Fence();
    fence->vkFence = vkFence;
    fence->queueSignaledFrom = nullptr;
    return DriverFenceId{IdOf(fence)};
}

Core::Result<void> VulkanDriver::FenceWait(DriverFenceId fenceId) {
    Fence *fence = As<Fence>(fenceId.id);
    const VkResult fenceStatus = vkGetFenceStatus(m_VkDevice, fence->vkFence);
    if (fenceStatus == VK_NOT_READY) {
        const VkResult err = vkWaitForFences(m_VkDevice, kOneFence, &fence->vkFence, kWaitAll, kWaitForever);
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't wait for Vulkan fence (VkResult error {}).", Raw(err)));
        }
    }

    const VkResult err = vkResetFences(m_VkDevice, kOneFence, &fence->vkFence);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't reset Vulkan fence (VkResult error {}).", Raw(err)));
    }

    if (fence->queueSignaledFrom != nullptr) {
        // Release all semaphores that the command queue associated to the fence waited on the last time it was
        // submitted.
        std::vector<std::pair<Fence *, std::uint32_t>> &pairs = fence->queueSignaledFrom->imageSemaphoresForFences;
        std::uint32_t i = 0;
        while (i < pairs.size()) {
            if (pairs[i].first == fence) {
                ReleaseImageSemaphore(fence->queueSignaledFrom, pairs[i].second, true);
                fence->queueSignaledFrom->freeImageSemaphores.push_back(pairs[i].second);
                pairs.erase(pairs.begin() + i);
            } else {
                i++;
            }
        }

        fence->queueSignaledFrom = nullptr;
    }

    return {};
}

void VulkanDriver::FenceFree(DriverFenceId fenceId) {
    Fence *fence = As<Fence>(fenceId.id);
    vkDestroyFence(m_VkDevice, fence->vkFence, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FENCE));
    delete fence;
}

/********************/
/**** SEMAPHORES ****/
/********************/

DriverSemaphoreId VulkanDriver::SemaphoreCreate() {
    VkSemaphore semaphore = VK_NULL_HANDLE;
    VkSemaphoreCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    const VkResult err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &semaphore);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan semaphore (VkResult error {})", Raw(err));
        return DriverSemaphoreId();
    }

    return DriverSemaphoreId{HandleId(semaphore)};
}

void VulkanDriver::SemaphoreFree(DriverSemaphoreId semaphore) {
    vkDestroySemaphore(m_VkDevice, HandleOf<VkSemaphore>(semaphore.id),
                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));
}
