/******************/
/**** COMMANDS ****/
/******************/

// ----- QUEUE FAMILY -----

namespace {
// Since 0 is a valid index and we use 0 as the error case, family IDs start from 1 instead.
constexpr std::uint64_t kFamilyIdOffset = 1;
constexpr std::uint32_t kNoIndex = UINT32_MAX;
constexpr std::uint32_t kOneSubmit = 1;
constexpr std::uint32_t kOneCommandBuffer = 1;
} // namespace

DriverCommandQueueFamilyId VulkanDriver::CommandQueueFamilyGet(CommandQueueFamilyBits commandQueueFamilyBits,
                                                               SurfaceId surface) {
    // Pick the queue with the least amount of bits that can fulfill the requirements.
    VkQueueFlags pickedQueueFlags = VK_QUEUE_FLAG_BITS_MAX_ENUM;
    std::uint32_t pickedFamilyIndex = kNoIndex;
    for (std::uint32_t i = 0; i < m_QueueFamilyProperties.size(); i++) {
        if (m_QueueFamilies[i].empty()) {
            // Ignore empty queue families.
            continue;
        }

        if (surface && !m_ContextDriver->QueueFamilySupportsPresent(m_PhysicalDevice, i, surface)) {
            // Present is not an actual bit but something that must be queried manually.
            continue;
        }

        // Preferring a queue with less bits will get us closer to getting a queue that performs better for our
        // requirements. For example, dedicated compute and transfer queues are usually indicated as such.
        const VkQueueFlags optionQueueFlags = m_QueueFamilyProperties[i].queueFlags;
        const bool includesAllBits = (Raw(commandQueueFamilyBits) & optionQueueFlags) == Raw(commandQueueFamilyBits);
        const bool preferLessBits = optionQueueFlags < pickedQueueFlags;
        if (includesAllBits && preferLessBits) {
            pickedFamilyIndex = i;
            pickedQueueFlags = optionQueueFlags;
        }
    }

    if (pickedFamilyIndex >= m_QueueFamilyProperties.size()) {
        return DriverCommandQueueFamilyId();
    }

    // Since 0 is a valid index and we use 0 as the error case, we make the index start from 1 instead.
    return DriverCommandQueueFamilyId{pickedFamilyIndex + kFamilyIdOffset};
}

// ----- QUEUE -----

DriverCommandQueueId VulkanDriver::CommandQueueCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                                      bool identifyAsMainQueue) {
    RUNIC_ASSERT(commandQueueFamily.id != 0);

    // Make a virtual queue on top of a real queue. Use the queue from the family with the least amount of virtual
    // queues created.
    const auto familyIndex = static_cast<std::uint32_t>(commandQueueFamily.id - kFamilyIdOffset);
    std::vector<Queue> &queueFamily = m_QueueFamilies[familyIndex];
    std::uint32_t pickedQueueIndex = kNoIndex;
    std::uint32_t pickedVirtualCount = kNoIndex;
    for (std::uint32_t i = 0; i < queueFamily.size(); i++) {
        if (queueFamily[i].virtualCount < pickedVirtualCount) {
            pickedQueueIndex = i;
            pickedVirtualCount = queueFamily[i].virtualCount;
        }
    }

    if (pickedQueueIndex >= queueFamily.size()) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't find a Vulkan command queue in the picked family");
        return DriverCommandQueueId();
    }

    // Create the virtual queue.
    auto *commandQueue = new CommandQueue();
    commandQueue->queueFamily = familyIndex;
    commandQueue->queueIndex = pickedQueueIndex;
    queueFamily[pickedQueueIndex].virtualCount++;

    // If is was identified as the main queue and a hook is active, indicate it as such to the hook.
    if (identifyAsMainQueue && (VulkanHooks::GetSingleton() != nullptr)) {
        VulkanHooks::GetSingleton()->SetDirectQueueFamilyAndIndex(familyIndex, pickedQueueIndex);
    }

    return DriverCommandQueueId{IdOf(commandQueue)};
}

Core::Result<void> VulkanDriver::CommandQueueExecuteAndPresent(DriverCommandQueueId commandQueueId,
                                                               std::span<const DriverSemaphoreId> waitSemaphores,
                                                               std::span<const DriverCommandBufferId> commandBuffers,
                                                               std::span<const DriverSemaphoreId> commandSemaphores,
                                                               DriverFenceId commandFence,
                                                               std::span<const DriverSwapChainId> swapChains) {
    RUNIC_ASSERT(commandQueueId.id != 0);

    VkResult err = VK_SUCCESS;
    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);
    Queue &deviceQueue = m_QueueFamilies[commandQueue->queueFamily][commandQueue->queueIndex];
    Fence *fence = As<Fence>(commandFence.id);
    VkFence vkFence = (fence != nullptr) ? fence->vkFence : VK_NULL_HANDLE;

    thread_local std::vector<VkSemaphore> tWaitSemaphores;
    thread_local std::vector<VkPipelineStageFlags> tWaitSemaphoresStages;
    tWaitSemaphores.clear();
    tWaitSemaphoresStages.clear();

    if (!commandQueue->pendingSemaphoresForExecute.empty()) {
        for (std::uint32_t i = 0; i < commandQueue->pendingSemaphoresForExecute.size(); i++) {
            VkSemaphore waitSemaphore = commandQueue->imageSemaphores[commandQueue->pendingSemaphoresForExecute[i]];
            tWaitSemaphores.push_back(waitSemaphore);
            tWaitSemaphoresStages.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        }

        commandQueue->pendingSemaphoresForExecute.clear();
    }

    for (std::uint32_t i = 0; i < waitSemaphores.size(); i++) {
        // FIXME: Allow specifying the stage mask in more detail.
        tWaitSemaphores.push_back(HandleOf<VkSemaphore>(waitSemaphores[i].id));
        tWaitSemaphoresStages.push_back(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }

    if (!m_PendingFlushes.allocations.empty()) {
        // We must do this now, even if commandBuffers is empty; because afterwards m_PendingFlushes.allocations
        // could become dangling. We cannot delay this call for the next frame(s).
        err = vmaFlushAllocations(m_Allocator, static_cast<std::uint32_t>(m_PendingFlushes.allocations.size()),
                                  m_PendingFlushes.allocations.data(), m_PendingFlushes.offsets.data(),
                                  m_PendingFlushes.sizes.data());
        m_PendingFlushes.allocations.clear();
        m_PendingFlushes.offsets.clear();
        m_PendingFlushes.sizes.clear();
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't flush Vulkan memory allocations (VkResult error {}).", Raw(err)));
        }
    }

    if (!commandBuffers.empty()) {
        thread_local std::vector<VkCommandBuffer> tCommandBuffers;
        thread_local std::vector<VkSemaphore> tPresentSemaphores;
        thread_local std::vector<VkSemaphore> tSignalSemaphores;
        tCommandBuffers.clear();
        tPresentSemaphores.clear();
        tSignalSemaphores.clear();

        for (std::uint32_t i = 0; i < commandBuffers.size(); i++) {
            const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBuffers[i].id);
            tCommandBuffers.push_back(commandBuffer->vkCommandBuffer);
        }

        for (std::uint32_t i = 0; i < commandSemaphores.size(); i++) {
            tSignalSemaphores.push_back(HandleOf<VkSemaphore>(commandSemaphores[i].id));
        }

        for (std::uint32_t i = 0; i < swapChains.size(); i++) {
            const SwapChain *swapChain = As<const SwapChain>(swapChains[i].id);
            VkSemaphore semaphore = swapChain->presentSemaphores[swapChain->imageIndex];
            tPresentSemaphores.push_back(semaphore);
            tSignalSemaphores.push_back(semaphore);
        }

        VkSubmitInfo submitInfo = {};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.waitSemaphoreCount = static_cast<std::uint32_t>(tWaitSemaphores.size());
        submitInfo.pWaitSemaphores = PtrOrNull(tWaitSemaphores);
        submitInfo.pWaitDstStageMask = PtrOrNull(tWaitSemaphoresStages);
        submitInfo.commandBufferCount = static_cast<std::uint32_t>(tCommandBuffers.size());
        submitInfo.pCommandBuffers = PtrOrNull(tCommandBuffers);
        submitInfo.signalSemaphoreCount = static_cast<std::uint32_t>(tSignalSemaphores.size());
        submitInfo.pSignalSemaphores = PtrOrNull(tSignalSemaphores);

        {
            std::lock_guard lock(deviceQueue.submitMutex);
            err = vkQueueSubmit(deviceQueue.queue, kOneSubmit, &submitInfo, vkFence);
        }

        if (err == VK_ERROR_DEVICE_LOST) {
            PrintLostDeviceInfo();
            RUNIC_LOG_ERROR("RUNIC: vulkan: Vulkan device was lost. This could be due to a driver issue, a hardware "
                            "issue, or the driver resetting itself because it was unresponsive for too long (TDR).");
            std::abort(); // Godot's CRASH_NOW_MSG
        }
        if (err != VK_SUCCESS) {
            return Core::Fail(std::format("Couldn't submit to Vulkan queue (VkResult error {}).", Raw(err)));
        }

        if (fence != nullptr && !commandQueue->pendingSemaphoresForFence.empty()) {
            fence->queueSignaledFrom = commandQueue;

            // Indicate to the fence that it should release the semaphores that were waited on this submission the
            // next time the fence is waited on.
            for (std::uint32_t i = 0; i < commandQueue->pendingSemaphoresForFence.size(); i++) {
                commandQueue->imageSemaphoresForFences.emplace_back(fence, commandQueue->pendingSemaphoresForFence[i]);
            }

            commandQueue->pendingSemaphoresForFence.clear();
        }

        if (!tPresentSemaphores.empty()) {
            // If command buffers were executed, swap chains must wait on the present semaphore used by the command
            // queue.
            tWaitSemaphores = tPresentSemaphores;
        }
    }

    if (!swapChains.empty()) {
        thread_local std::vector<VkSwapchainKHR> tSwapchains;
        thread_local std::vector<std::uint32_t> tImageIndices;
        thread_local std::vector<VkResult> tResults;
        tSwapchains.clear();
        tImageIndices.clear();

        for (std::uint32_t i = 0; i < swapChains.size(); i++) {
            SwapChain *swapChain = As<SwapChain>(swapChains[i].id);
            tSwapchains.push_back(swapChain->vkSwapchain);
            RUNIC_ASSERT(swapChain->imageIndex < swapChain->images.size());
            tImageIndices.push_back(swapChain->imageIndex);
        }

        tResults.resize(tSwapchains.size());

        VkPresentInfoKHR presentInfo = {};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = static_cast<std::uint32_t>(tWaitSemaphores.size());
        presentInfo.pWaitSemaphores = PtrOrNull(tWaitSemaphores);
        presentInfo.swapchainCount = static_cast<std::uint32_t>(tSwapchains.size());
        presentInfo.pSwapchains = tSwapchains.data();
        presentInfo.pImageIndices = tImageIndices.data();
        presentInfo.pResults = tResults.data();

        {
            std::lock_guard lock(deviceQueue.submitMutex);
            err = m_DeviceFunctions.QueuePresentKHR(deviceQueue.queue, &presentInfo);
        }

        // Set the index to an invalid value. If any of the swap chains returned out of date, indicate it should be
        // resized the next time it's acquired.
        bool anyResultIsOutOfDate = false;
        for (std::uint32_t i = 0; i < swapChains.size(); i++) {
            SwapChain *swapChain = As<SwapChain>(swapChains[i].id);
            swapChain->imageIndex = kNoIndex;
            if (tResults[i] == VK_ERROR_OUT_OF_DATE_KHR) {
                m_ContextDriver->SurfaceSetNeedsResize(swapChain->surface, true);
                anyResultIsOutOfDate = true;
            }
        }

        if (anyResultIsOutOfDate || err == VK_ERROR_OUT_OF_DATE_KHR) {
            // It is possible for presentation to fail with out of date while acquire might've succeeded previously.
            // This case will be considered a silent failure as it can be triggered easily by resizing a window in the
            // OS natively.
            return Core::Fail("out of date");
        }

        // Handling VK_SUBOPTIMAL_KHR the same as VK_SUCCESS is completely intentional.
        //
        // Godot does not currently support native rotation in Android when creating the swap chain. It intentionally
        // uses VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR instead of the current transform bits available in the surface
        // capabilities. Choosing the transform that leads to optimal presentation leads to distortion that makes the
        // application unusable, as the rotation of all the content is not handled at the moment.
        //
        // VK_SUBOPTIMAL_KHR is accepted as a successful case even if it's not the most efficient solution to work
        // around this problem. This behavior should not be changed unless the swap chain recreation uses the current
        // transform bits, as it'll lead to very low performance in Android by entering an endless loop where it'll
        // always resize the swap chain every frame.

        if (err != VK_SUCCESS && err != VK_SUBOPTIMAL_KHR) {
            return Core::Fail("Couldn't present to Vulkan queue (VkResult error " + GetVulkanResult(err) + ").");
        }
    }

    return {};
}

void VulkanDriver::CommandQueueFree(DriverCommandQueueId commandQueueId) {
    RUNIC_ASSERT(commandQueueId);

    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);

    // Erase all the semaphores used for image acquisition.
    for (VkSemaphore semaphore : commandQueue->imageSemaphores) {
        vkDestroySemaphore(m_VkDevice, semaphore, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));
    }

    // Retrieve the queue family corresponding to the virtual queue.
    RUNIC_ASSERT(commandQueue->queueFamily < m_QueueFamilies.size());
    std::vector<Queue> &queueFamily = m_QueueFamilies[commandQueue->queueFamily];

    // Decrease the virtual queue count.
    RUNIC_ASSERT(commandQueue->queueIndex < queueFamily.size());
    RUNIC_ASSERT(queueFamily[commandQueue->queueIndex].virtualCount > 0);
    queueFamily[commandQueue->queueIndex].virtualCount--;

    // Destroy the virtual queue structure.
    delete commandQueue;
}

// ----- POOL -----

DriverCommandPoolId VulkanDriver::CommandPoolCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                                    CommandBufferType commandBufferType) {
    RUNIC_ASSERT(commandQueueFamily.id != 0);

    const auto familyIndex = static_cast<std::uint32_t>(commandQueueFamily.id - kFamilyIdOffset);
    VkCommandPoolCreateInfo cmdPoolInfo = {};
    cmdPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cmdPoolInfo.queueFamilyIndex = familyIndex;

    if (!kCommandPoolResetEnabled) {
        cmdPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    }

    VkCommandPool vkCommandPool = VK_NULL_HANDLE;
    const VkResult res = vkCreateCommandPool(
        m_VkDevice, &cmdPoolInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_COMMAND_POOL), &vkCommandPool);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan command pool (VkResult error {})", Raw(res));
        return DriverCommandPoolId();
    }

    auto *commandPool = new CommandPool();
    commandPool->vkCommandPool = vkCommandPool;
    commandPool->bufferType = commandBufferType;
    return DriverCommandPoolId{IdOf(commandPool)};
}

bool VulkanDriver::CommandPoolReset(DriverCommandPoolId commandPoolId) {
    RUNIC_ASSERT(commandPoolId);

    CommandPool *commandPool = As<CommandPool>(commandPoolId.id);
    constexpr VkCommandPoolResetFlags kKeepResources = 0;
    const VkResult err = vkResetCommandPool(m_VkDevice, commandPool->vkCommandPool, kKeepResources);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't reset Vulkan command pool (VkResult error {})", Raw(err));
        return false;
    }

    return true;
}

void VulkanDriver::CommandPoolFree(DriverCommandPoolId commandPoolId) {
    RUNIC_ASSERT(commandPoolId);

    CommandPool *commandPool = As<CommandPool>(commandPoolId.id);
    for (CommandBufferInfo *commandBuffer : commandPool->commandBuffersCreated) {
        delete commandBuffer;
    }

    vkDestroyCommandPool(m_VkDevice, commandPool->vkCommandPool,
                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_COMMAND_POOL));
    delete commandPool;
}

// ----- BUFFER -----

DriverCommandBufferId VulkanDriver::CommandBufferCreate(DriverCommandPoolId commandPoolId) {
    RUNIC_ASSERT(commandPoolId);

    CommandPool *commandPool = As<CommandPool>(commandPoolId.id);
    VkCommandBufferAllocateInfo cmdBufInfo = {};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdBufInfo.commandPool = commandPool->vkCommandPool;
    cmdBufInfo.commandBufferCount = kOneCommandBuffer;

    if (commandPool->bufferType == CommandBufferType::Secondary) {
        cmdBufInfo.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    } else {
        cmdBufInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    }

    VkCommandBuffer vkCommandBuffer = VK_NULL_HANDLE;
    const VkResult err = vkAllocateCommandBuffers(m_VkDevice, &cmdBufInfo, &vkCommandBuffer);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't allocate Vulkan command buffer (VkResult error {})", Raw(err));
        return DriverCommandBufferId();
    }

    auto *commandBuffer = new CommandBufferInfo();
    commandBuffer->vkCommandBuffer = vkCommandBuffer;
    commandPool->commandBuffersCreated.push_back(commandBuffer);
    return DriverCommandBufferId{IdOf(commandBuffer)};
}

bool VulkanDriver::CommandBufferBegin(DriverCommandBufferId commandBufferId) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);

    VkCommandBufferBeginInfo cmdBufBeginInfo = {};
    cmdBufBeginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    cmdBufBeginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    const VkResult err = vkBeginCommandBuffer(commandBuffer->vkCommandBuffer, &cmdBufBeginInfo);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't begin Vulkan command buffer (VkResult error {})", Raw(err));
        return false;
    }

    return true;
}

bool VulkanDriver::CommandBufferBeginSecondary(DriverCommandBufferId commandBufferId, DriverRenderPassId renderPassId,
                                               std::uint32_t subpass, DriverFramebufferId framebufferId) {
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);

    VkCommandBufferInheritanceInfo inheritanceInfo = {};
    inheritanceInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
    inheritanceInfo.renderPass = renderPass->vkRenderPass;
    inheritanceInfo.subpass = subpass;
    inheritanceInfo.framebuffer = framebuffer->vkFramebuffer;

    VkCommandBufferBeginInfo cmdBufBeginInfo = {};
    cmdBufBeginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    cmdBufBeginInfo.flags =
        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    cmdBufBeginInfo.pInheritanceInfo = &inheritanceInfo;

    const VkResult err = vkBeginCommandBuffer(commandBuffer->vkCommandBuffer, &cmdBufBeginInfo);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't begin Vulkan command buffer (VkResult error {})", Raw(err));
        return false;
    }

    return true;
}

void VulkanDriver::CommandBufferEnd(DriverCommandBufferId commandBufferId) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    vkEndCommandBuffer(commandBuffer->vkCommandBuffer);
}

void VulkanDriver::CommandBufferExecuteSecondary(DriverCommandBufferId commandBufferId,
                                                 std::span<const DriverCommandBufferId> secondaryCommandBuffers) {
    thread_local std::vector<VkCommandBuffer> tSecondaryCommandBuffers;
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    tSecondaryCommandBuffers.resize(secondaryCommandBuffers.size());
    for (std::uint32_t i = 0; i < secondaryCommandBuffers.size(); i++) {
        CommandBufferInfo *secondaryCommandBuffer = As<CommandBufferInfo>(secondaryCommandBuffers[i].id);
        tSecondaryCommandBuffers[i] = secondaryCommandBuffer->vkCommandBuffer;
    }

    vkCmdExecuteCommands(commandBuffer->vkCommandBuffer, static_cast<std::uint32_t>(secondaryCommandBuffers.size()),
                         PtrOrNull(tSecondaryCommandBuffers));
}
