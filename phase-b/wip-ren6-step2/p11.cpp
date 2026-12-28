/******************/
/**** PIPELINE ****/
/******************/

void VulkanDriver::PipelineFree(DriverPipelineId pipeline) {
    vkDestroyPipeline(m_VkDevice, HandleOf<VkPipeline>(pipeline.id),
                      VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE));
}

// ----- BINDING -----

void VulkanDriver::CommandBindPushConstants(DriverCommandBufferId commandBufferId, DriverShaderId shader,
                                            std::uint32_t dstFirstIndex, std::span<const std::uint32_t> data) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    vkCmdPushConstants(commandBuffer->vkCommandBuffer, shaderInfo->vkPipelineLayout, shaderInfo->vkPushConstantStages,
                       static_cast<std::uint32_t>(dstFirstIndex * sizeof(std::uint32_t)),
                       static_cast<std::uint32_t>(data.size() * sizeof(std::uint32_t)), data.data());
}

// ----- CACHE -----

namespace {
// Godot's hash_murmur3_buffer (core/templates/hashfuncs.cpp) with its HASH_MURMUR3_SEED: MurmurHash3, 32-bit. All
// MurmurHash versions are public domain software, and the author disclaims all copyright to their code.
constexpr std::uint32_t kMurmur3Seed = 0x7F07C65;
constexpr std::uint32_t kMurmur3C1 = 0xcc9e2d51;
constexpr std::uint32_t kMurmur3C2 = 0x1b873593;
constexpr std::uint32_t kMurmur3BlockMix = 0xe6546b64;
constexpr std::uint32_t kMurmur3Multiplier = 5;
constexpr int kMurmur3BlockRotation = 15;
constexpr int kMurmur3HashRotation = 13;
constexpr std::uint32_t kMurmur3Fmix1 = 0x85ebca6b;
constexpr std::uint32_t kMurmur3Fmix2 = 0xc2b2ae35;
constexpr int kMurmur3FmixShift1 = 16;
constexpr int kMurmur3FmixShift2 = 13;
constexpr std::uint32_t kMurmur3TailMask = 3;
constexpr std::uint32_t kBitsPerWord = 32;
constexpr int kByteShift1 = 8;
constexpr int kByteShift2 = 16;

constexpr std::uint32_t HashRotl32(std::uint32_t x, int r) { return (x << r) | (x >> (kBitsPerWord - r)); }

constexpr std::uint32_t HashFmix32(std::uint32_t h) {
    h ^= h >> kMurmur3FmixShift1;
    h *= kMurmur3Fmix1;
    h ^= h >> kMurmur3FmixShift2;
    h *= kMurmur3Fmix2;
    h ^= h >> kMurmur3FmixShift1;
    return h;
}

std::uint32_t HashMurmur3Buffer(const void *key, int length, std::uint32_t seed = kMurmur3Seed) {
    const auto *data = static_cast<const std::uint8_t *>(key);
    const int nblocks = length / static_cast<int>(sizeof(std::uint32_t));

    std::uint32_t h1 = seed;

    for (int i = 0; i < nblocks; i++) {
        std::uint32_t k1 = 0;
        // Use memcpy to avoid UB with strict-aliasing.
        std::memcpy(&k1, data + i * sizeof(std::uint32_t), sizeof(std::uint32_t));

        k1 *= kMurmur3C1;
        k1 = HashRotl32(k1, kMurmur3BlockRotation);
        k1 *= kMurmur3C2;

        h1 ^= k1;
        h1 = HashRotl32(h1, kMurmur3HashRotation);
        h1 = h1 * kMurmur3Multiplier + kMurmur3BlockMix;
    }

    const std::uint8_t *tail = data + nblocks * sizeof(std::uint32_t);

    std::uint32_t k1 = 0;

    switch (static_cast<std::uint32_t>(length) & kMurmur3TailMask) {
    case 3:
        k1 ^= static_cast<std::uint32_t>(tail[2]) << kByteShift2;
        [[fallthrough]];
    case 2:
        k1 ^= static_cast<std::uint32_t>(tail[1]) << kByteShift1;
        [[fallthrough]];
    case 1:
        k1 ^= tail[0];
        k1 *= kMurmur3C1;
        k1 = HashRotl32(k1, kMurmur3BlockRotation);
        k1 *= kMurmur3C2;
        h1 ^= k1;
        break;
    default:
        break;
    }

    // Finalize with additional bit mixing.
    h1 ^= static_cast<std::uint32_t>(length);
    return HashFmix32(h1);
}
} // namespace

int VulkanDriver::s_CachingInstanceCount = 0;

bool VulkanDriver::PipelineCacheCreate(const std::vector<std::uint8_t> &data) {
    if (s_CachingInstanceCount) {
        RUNIC_LOG_WARNING("RUNIC: vulkan: There's already a VulkanDriver instance doing PSO caching. Only one can at "
                          "the same time. This one won't.");
        return false;
    }
    s_CachingInstanceCount++;

    m_PipelinesCache.currentSize = 0;
    m_PipelinesCache.buffer.resize(sizeof(PipelineCacheHeader));

    // Parse.
    {
        if (data.empty()) {
            // No pre-existing cache, just create it.
        } else if (data.size() <= sizeof(PipelineCacheHeader)) {
            RUNIC_LOG_DEBUG("RUNIC: vulkan: Invalid/corrupt Vulkan pipelines cache. Existing shader pipeline cache "
                            "will be ignored, which may result in stuttering during gameplay.");
        } else {
            const auto *loadedHeader = reinterpret_cast<const PipelineCacheHeader *>(data.data());
            if (loadedHeader->magic != kPipelineCacheMagicBase + VK_PIPELINE_CACHE_HEADER_VERSION_ONE) {
                RUNIC_LOG_DEBUG("RUNIC: vulkan: Invalid Vulkan pipelines cache magic number. Existing shader "
                                "pipeline cache will be ignored, which may result in stuttering during gameplay.");
            } else {
                const std::uint8_t *loadedBufferStart = data.data() + sizeof(PipelineCacheHeader);
                const auto loadedBufferSize = static_cast<std::uint32_t>(data.size() - sizeof(PipelineCacheHeader));
                const auto *currentHeader =
                    reinterpret_cast<const PipelineCacheHeader *>(m_PipelinesCache.buffer.data());
                if (loadedHeader->dataHash !=
                        HashMurmur3Buffer(loadedBufferStart, static_cast<int>(loadedBufferSize)) ||
                    loadedHeader->dataSize != loadedBufferSize || loadedHeader->vendorId != currentHeader->vendorId ||
                    loadedHeader->deviceId != currentHeader->deviceId ||
                    loadedHeader->driverVersion != currentHeader->driverVersion ||
                    std::memcmp(loadedHeader->uuid, currentHeader->uuid, VK_UUID_SIZE) != 0 ||
                    loadedHeader->driverAbi != currentHeader->driverAbi) {
                    RUNIC_LOG_DEBUG("RUNIC: vulkan: Invalid Vulkan pipelines cache header. This may be due to an "
                                    "engine change, GPU change or graphics driver version change. Existing shader "
                                    "pipeline cache will be ignored, which may result in stuttering during gameplay.");
                } else {
                    m_PipelinesCache.currentSize = loadedBufferSize;
                    m_PipelinesCache.buffer = data;
                }
            }
        }
    }

    // Create.
    {
        VkPipelineCacheCreateInfo cacheInfo = {};
        cacheInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
        cacheInfo.initialDataSize = m_PipelinesCache.buffer.size() - sizeof(PipelineCacheHeader);
        cacheInfo.pInitialData = m_PipelinesCache.buffer.data() + sizeof(PipelineCacheHeader);

        const VkResult err = vkCreatePipelineCache(m_VkDevice, &cacheInfo,
                                                   VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_CACHE),
                                                   &m_PipelinesCache.vkCache);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_WARNING("RUNIC: vulkan: vkCreatePipelinecache failed with error {}.", Raw(err));
            return false;
        }
    }

    return true;
}

void VulkanDriver::PipelineCacheFree() {
    RUNIC_ASSERT(m_PipelinesCache.vkCache);

    vkDestroyPipelineCache(m_VkDevice, m_PipelinesCache.vkCache,
                           VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_CACHE));
    m_PipelinesCache.vkCache = VK_NULL_HANDLE;

    RUNIC_ASSERT(s_CachingInstanceCount > 0);
    s_CachingInstanceCount--;
}

std::size_t VulkanDriver::PipelineCacheQuerySize() {
    RUNIC_ASSERT(m_PipelinesCache.vkCache);

    // FIXME:
    // We're letting the cache grow unboundedly. We may want to set at limit and see if implementations use LRU or the
    // like. If we do, we won't be able to assume any longer that the cache is dirty if, and only if, it has grown.
    const VkResult err =
        vkGetPipelineCacheData(m_VkDevice, m_PipelinesCache.vkCache, &m_PipelinesCache.currentSize, nullptr);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't get Vulkan pipeline cache data (VkResult error {})", Raw(err));
        return 0;
    }

    return m_PipelinesCache.currentSize;
}

std::vector<std::uint8_t> VulkanDriver::PipelineCacheSerialize() {
    RUNIC_ASSERT(m_PipelinesCache.vkCache);

    m_PipelinesCache.buffer.resize(m_PipelinesCache.currentSize + sizeof(PipelineCacheHeader));

    const VkResult err = vkGetPipelineCacheData(m_VkDevice, m_PipelinesCache.vkCache, &m_PipelinesCache.currentSize,
                                                m_PipelinesCache.buffer.data() + sizeof(PipelineCacheHeader));
    // Incomplete is OK because the cache may have grown since the size was queried (unless when exiting).
    if (err != VK_SUCCESS && err != VK_INCOMPLETE) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't get Vulkan pipeline cache data (VkResult error {})", Raw(err));
        return {};
    }

    // The real buffer size may now be bigger than the updated currentSize.
    // We take into account the new size but keep the buffer resized in a worst-case fashion.

    auto *header = reinterpret_cast<PipelineCacheHeader *>(m_PipelinesCache.buffer.data());
    header->dataSize = static_cast<std::uint32_t>(m_PipelinesCache.currentSize);
    header->dataHash = HashMurmur3Buffer(m_PipelinesCache.buffer.data() + sizeof(PipelineCacheHeader),
                                         static_cast<int>(m_PipelinesCache.currentSize));

    return m_PipelinesCache.buffer;
}

/*******************/
/**** RENDERING ****/
/*******************/

// ----- SUBPASS -----

// AttachmentLoadOp == VkAttachmentLoadOp.
static_assert(Raw(AttachmentLoadOp::Load) == VK_ATTACHMENT_LOAD_OP_LOAD);
static_assert(Raw(AttachmentLoadOp::Clear) == VK_ATTACHMENT_LOAD_OP_CLEAR);
static_assert(Raw(AttachmentLoadOp::DontCare) == VK_ATTACHMENT_LOAD_OP_DONT_CARE);

// AttachmentStoreOp == VkAttachmentStoreOp.
static_assert(Raw(AttachmentStoreOp::Store) == VK_ATTACHMENT_STORE_OP_STORE);
static_assert(Raw(AttachmentStoreOp::DontCare) == VK_ATTACHMENT_STORE_OP_DONT_CARE);

// Assuming Vulkan and the driver's are backed by uint32_t in:
// - VkSubpassDescription2::pPreserveAttachments and Subpass::preserveAttachments.
// - VkRenderPassCreateInfo2KHR::pCorrelatedViewMasks and the view correlation mask.

namespace {
constexpr std::uint32_t kSingleView = 1;
constexpr std::uint32_t kNoViewMask = 0;
constexpr std::uint32_t kNoCorrelatedViewMasks = 0;
constexpr std::uint32_t kOneCorrelatedViewMask = 1;
constexpr float kViewportMinDepth = 0.0f;
constexpr float kViewportMaxDepth = 1.0f;
constexpr std::uint32_t kFirstViewport = 0;
constexpr std::uint32_t kFirstScissor = 0;
constexpr std::uint32_t kFirstBinding = 0;
constexpr std::uint32_t kClearBaseLayer = 0;
constexpr std::uint32_t kOneImageBarrier = 1;
constexpr std::uint32_t kDynamicOffsetMask = 0xFu;
constexpr std::uint64_t kVertexFrameMask = 0x3; // Assuming max 4 frames.
constexpr std::uint32_t kVertexFrameShift = 2;

void AttachmentReferenceToVk(const AttachmentReference &attachmentReference,
                             VkAttachmentReference2KHR *vkAttachmentReference) {
    *vkAttachmentReference = {};
    vkAttachmentReference->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
    vkAttachmentReference->attachment = attachmentReference.attachment;
    vkAttachmentReference->layout = RdToVkLayout(attachmentReference.layout);
    vkAttachmentReference->aspectMask = static_cast<VkImageAspectFlags>(Raw(attachmentReference.aspect));
}

std::vector<VkAttachmentReference2KHR> AttachmentReferencesToVk(std::span<const AttachmentReference> references) {
    std::vector<VkAttachmentReference2KHR> vkReferences(references.size());
    for (std::uint32_t j = 0; j < references.size(); j++) {
        AttachmentReferenceToVk(references[j], &vkReferences[j]);
    }
    return vkReferences;
}

VkSubpassContents SubpassContents(CommandBufferType commandBufferType) {
    return commandBufferType == CommandBufferType::Primary ? VK_SUBPASS_CONTENTS_INLINE
                                                           : VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS;
}
} // namespace

DriverRenderPassId VulkanDriver::RenderPassCreate(std::span<const Attachment> attachments,
                                                  std::span<const Subpass> subpasses,
                                                  std::span<const SubpassDependency> subpassDependencies,
                                                  std::uint32_t viewCount,
                                                  AttachmentReference fragmentDensityMapAttachment) {
    // These are only used if we use multiview but we need to define them in scope.
    const std::uint32_t viewMask = (1u << viewCount) - 1;
    const std::uint32_t correlationMask = (1u << viewCount) - 1;

    std::vector<VkAttachmentDescription2KHR> vkAttachments(attachments.size());
    for (std::uint32_t i = 0; i < attachments.size(); i++) {
        vkAttachments[i] = {};
        vkAttachments[i].sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2_KHR;
        vkAttachments[i].format = RdToVkFormat(attachments[i].format);
        vkAttachments[i].samples = EnsureSupportedSampleCount(attachments[i].samples);
        vkAttachments[i].loadOp = static_cast<VkAttachmentLoadOp>(attachments[i].loadOp);
        vkAttachments[i].storeOp = static_cast<VkAttachmentStoreOp>(attachments[i].storeOp);
        vkAttachments[i].stencilLoadOp = static_cast<VkAttachmentLoadOp>(attachments[i].stencilLoadOp);
        vkAttachments[i].stencilStoreOp = static_cast<VkAttachmentStoreOp>(attachments[i].stencilStoreOp);
        vkAttachments[i].initialLayout = RdToVkLayout(attachments[i].initialLayout);
        vkAttachments[i].finalLayout = RdToVkLayout(attachments[i].finalLayout);
    }

    // Godot's ALLOCA storage: every array and struct the subpasses point at lives until the pass is made.
    std::vector<std::vector<VkAttachmentReference2KHR>> referenceStorage;
    std::vector<std::unique_ptr<VkAttachmentReference2KHR>> singleReferenceStorage;
    std::vector<std::unique_ptr<VkFragmentShadingRateAttachmentInfoKHR>> fsrInfoStorage;
    std::vector<std::unique_ptr<VkSubpassDescriptionDepthStencilResolveKHR>> depthResolveInfoStorage;
    auto references = [&](std::span<const AttachmentReference> refs) {
        referenceStorage.push_back(AttachmentReferencesToVk(refs));
        return PtrOrNull(referenceStorage.back());
    };
    auto singleReference = [&]() {
        singleReferenceStorage.push_back(std::make_unique<VkAttachmentReference2KHR>());
        return singleReferenceStorage.back().get();
    };

    std::vector<VkSubpassDescription2KHR> vkSubpasses(subpasses.size());
    for (std::uint32_t i = 0; i < subpasses.size(); i++) {
        const VkAttachmentReference2KHR *vkSubpassInputAttachments = references(subpasses[i].inputReferences);
        const VkAttachmentReference2KHR *vkSubpassColorAttachments = references(subpasses[i].colorReferences);
        const VkAttachmentReference2KHR *vkSubpassResolveAttachments = references(subpasses[i].resolveReferences);

        VkAttachmentReference2KHR *vkSubpassDepthStencilAttachment = nullptr;
        if (subpasses[i].depthStencilReference.attachment != AttachmentReference::kUnused) {
            vkSubpassDepthStencilAttachment = singleReference();
            AttachmentReferenceToVk(subpasses[i].depthStencilReference, vkSubpassDepthStencilAttachment);
        }

        vkSubpasses[i] = {};
        vkSubpasses[i].sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2_KHR;
        vkSubpasses[i].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        vkSubpasses[i].viewMask = viewCount == kSingleView ? kNoViewMask : viewMask;
        vkSubpasses[i].inputAttachmentCount = static_cast<std::uint32_t>(subpasses[i].inputReferences.size());
        vkSubpasses[i].pInputAttachments = vkSubpassInputAttachments;
        vkSubpasses[i].colorAttachmentCount = static_cast<std::uint32_t>(subpasses[i].colorReferences.size());
        vkSubpasses[i].pColorAttachments = vkSubpassColorAttachments;
        vkSubpasses[i].pResolveAttachments = vkSubpassResolveAttachments;
        vkSubpasses[i].pDepthStencilAttachment = vkSubpassDepthStencilAttachment;
        vkSubpasses[i].preserveAttachmentCount = static_cast<std::uint32_t>(subpasses[i].preserveAttachments.size());
        vkSubpasses[i].pPreserveAttachments = PtrOrNull(subpasses[i].preserveAttachments);

        // Fragment shading rate.
        if (m_FsrCapabilities.attachmentSupported &&
            subpasses[i].fragmentShadingRateReference.attachment != AttachmentReference::kUnused) {
            VkAttachmentReference2KHR *vkSubpassFsrAttachment = singleReference();
            vkSubpassFsrAttachment->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
            vkSubpassFsrAttachment->attachment = subpasses[i].fragmentShadingRateReference.attachment;
            vkSubpassFsrAttachment->layout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;

            auto &vkFsrInfo = fsrInfoStorage.emplace_back(std::make_unique<VkFragmentShadingRateAttachmentInfoKHR>());
            vkFsrInfo->sType = VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR;
            vkFsrInfo->pNext = vkSubpasses[i].pNext;
            vkFsrInfo->pFragmentShadingRateAttachment = vkSubpassFsrAttachment;
            vkFsrInfo->shadingRateAttachmentTexelSize.width =
                static_cast<std::uint32_t>(subpasses[i].fragmentShadingRateTexelSize.x);
            vkFsrInfo->shadingRateAttachmentTexelSize.height =
                static_cast<std::uint32_t>(subpasses[i].fragmentShadingRateTexelSize.y);

            vkSubpasses[i].pNext = vkFsrInfo.get();
        }

        // Depth resolve.
        if (m_FramebufferDepthResolve &&
            subpasses[i].depthResolveReference.attachment != AttachmentReference::kUnused) {
            VkAttachmentReference2KHR *vkSubpassDepthResolveAttachment = singleReference();
            vkSubpassDepthResolveAttachment->sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
            vkSubpassDepthResolveAttachment->attachment = subpasses[i].depthResolveReference.attachment;
            vkSubpassDepthResolveAttachment->layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

            auto &vkDepthResolveInfo =
                depthResolveInfoStorage.emplace_back(std::make_unique<VkSubpassDescriptionDepthStencilResolveKHR>());
            vkDepthResolveInfo->sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE;
            vkDepthResolveInfo->pNext = vkSubpasses[i].pNext;
            vkDepthResolveInfo->depthResolveMode = VK_RESOLVE_MODE_MAX_BIT_KHR;
            vkDepthResolveInfo->stencilResolveMode = VK_RESOLVE_MODE_NONE_KHR; // we don't resolve our stencil (for now)
            vkDepthResolveInfo->pDepthStencilResolveAttachment = vkSubpassDepthResolveAttachment;

            vkSubpasses[i].pNext = vkDepthResolveInfo.get();
        }
    }

    std::vector<VkSubpassDependency2KHR> vkSubpassDependencies(subpassDependencies.size());
    for (std::uint32_t i = 0; i < subpassDependencies.size(); i++) {
        vkSubpassDependencies[i] = {};
        vkSubpassDependencies[i].sType = VK_STRUCTURE_TYPE_SUBPASS_DEPENDENCY_2;
        vkSubpassDependencies[i].srcSubpass = subpassDependencies[i].srcSubpass;
        vkSubpassDependencies[i].dstSubpass = subpassDependencies[i].dstSubpass;
        vkSubpassDependencies[i].srcStageMask = RdToVkPipelineStages(subpassDependencies[i].srcStages);
        vkSubpassDependencies[i].dstStageMask = RdToVkPipelineStages(subpassDependencies[i].dstStages);
        vkSubpassDependencies[i].srcAccessMask = RdToVkAccessFlags(subpassDependencies[i].srcAccess);
        vkSubpassDependencies[i].dstAccessMask = RdToVkAccessFlags(subpassDependencies[i].dstAccess);
    }

    VkRenderPassCreateInfo2KHR createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2_KHR;
    createInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    createInfo.pAttachments = PtrOrNull(vkAttachments);
    createInfo.subpassCount = static_cast<std::uint32_t>(subpasses.size());
    createInfo.pSubpasses = PtrOrNull(vkSubpasses);
    createInfo.dependencyCount = static_cast<std::uint32_t>(subpassDependencies.size());
    createInfo.pDependencies = PtrOrNull(vkSubpassDependencies);
    createInfo.correlatedViewMaskCount = viewCount == kSingleView ? kNoCorrelatedViewMasks : kOneCorrelatedViewMask;
    createInfo.pCorrelatedViewMasks = viewCount == kSingleView ? nullptr : &correlationMask;

    // Multiview.
    std::vector<std::uint32_t> vkViewMasks;
    VkRenderPassMultiviewCreateInfo multiviewCreateInfo = {};
    if (viewCount > kSingleView && m_DeviceFunctions.CreateRenderPass2KHR == nullptr) {
        // This is only required when not using vkCreateRenderPass2.
        // We add it if vkCreateRenderPass2KHR is not supported,
        // resulting this in being passed to our vkCreateRenderPass fallback.

        vkViewMasks.assign(subpasses.size(), viewMask);

        multiviewCreateInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
        multiviewCreateInfo.subpassCount = static_cast<std::uint32_t>(subpasses.size());
        multiviewCreateInfo.pViewMasks = PtrOrNull(vkViewMasks);
        multiviewCreateInfo.correlationMaskCount = kOneCorrelatedViewMask;
        multiviewCreateInfo.pCorrelationMasks = &correlationMask;

        createInfo.pNext = &multiviewCreateInfo;
    }

    // Fragment density map.
    const bool usesFragmentDensityMap = m_FdmCapabilities.attachmentSupported &&
                                        fragmentDensityMapAttachment.attachment != AttachmentReference::kUnused;
    VkRenderPassFragmentDensityMapCreateInfoEXT vkFdmInfo = {};
    if (usesFragmentDensityMap) {
        vkFdmInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT;
        vkFdmInfo.fragmentDensityMapAttachment.attachment = fragmentDensityMapAttachment.attachment;
        vkFdmInfo.fragmentDensityMapAttachment.layout = RdToVkLayout(fragmentDensityMapAttachment.layout);
        vkFdmInfo.pNext = createInfo.pNext;
        createInfo.pNext = &vkFdmInfo;
    }

    VkRenderPass vkRenderPass = VK_NULL_HANDLE;
    const VkResult res = CreateRenderPass(
        m_VkDevice, &createInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_RENDER_PASS), &vkRenderPass);
    if (res != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan render pass (VkResult error {})", Raw(res));
        return DriverRenderPassId();
    }

    auto *renderPass = new RenderPassInfo();
    renderPass->vkRenderPass = vkRenderPass;
    renderPass->usesFragmentDensityMap = usesFragmentDensityMap;
    return DriverRenderPassId{IdOf(renderPass)};
}

void VulkanDriver::RenderPassFree(DriverRenderPassId renderPassId) {
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);
    vkDestroyRenderPass(m_VkDevice, renderPass->vkRenderPass,
                        VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_RENDER_PASS));
    delete renderPass;
}

// ----- COMMANDS -----

static_assert(sizeof(RenderPassClearValue) == sizeof(VkClearValue) &&
              offsetof(RenderPassClearValue, color) == offsetof(VkClearValue, color) &&
              offsetof(RenderPassClearValue, depthStencil) == offsetof(VkClearValue, depthStencil));

void VulkanDriver::CommandBeginRenderPass(DriverCommandBufferId commandBufferId, DriverRenderPassId renderPassId,
                                          DriverFramebufferId framebufferId, CommandBufferType commandBufferType,
                                          const PixelRect &rect, std::span<const RenderPassClearValue> clearValues) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);

    if (framebuffer->swapChainAcquired) {
        // Insert a barrier to wait for the acquisition of the framebuffer before the render pass begins.
        VkImageMemoryBarrier imageBarrier = {};
        imageBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        imageBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        imageBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        imageBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        imageBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        imageBarrier.image = framebuffer->swapChainImage;
        imageBarrier.subresourceRange = framebuffer->swapChainImageSubresourceRange;
        vkCmdPipelineBarrier(commandBuffer->vkCommandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, kNoDependencyFlags, kNoBarriers, nullptr,
                             kNoBarriers, nullptr, kOneImageBarrier, &imageBarrier);
        framebuffer->swapChainAcquired = false;
    }

    VkRenderPassBeginInfo renderPassBegin = {};
    renderPassBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    renderPassBegin.renderPass = renderPass->vkRenderPass;
    renderPassBegin.framebuffer = framebuffer->vkFramebuffer;

    renderPassBegin.renderArea.offset.x = rect.x;
    renderPassBegin.renderArea.offset.y = rect.y;
    renderPassBegin.renderArea.extent.width = rect.size.width;
    renderPassBegin.renderArea.extent.height = rect.size.height;

    renderPassBegin.clearValueCount = static_cast<std::uint32_t>(clearValues.size());
    renderPassBegin.pClearValues = reinterpret_cast<const VkClearValue *>(clearValues.data());

    vkCmdBeginRenderPass(commandBuffer->vkCommandBuffer, &renderPassBegin, SubpassContents(commandBufferType));

    commandBuffer->activeFramebuffer = framebuffer;
    commandBuffer->activeRenderPass = renderPass;

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCmdBeginRenderPass Pass 0x{:X} Framebuffer 0x{:X}", renderPassId.id,
                       framebufferId.id);
    }
}

void VulkanDriver::CommandEndRenderPass(DriverCommandBufferId commandBufferId) {
    CommandBufferInfo *commandBuffer = As<CommandBufferInfo>(commandBufferId.id);
    RUNIC_ASSERT_MSG(commandBuffer->activeFramebuffer != nullptr, "A framebuffer must be active.");
    RUNIC_ASSERT_MSG(commandBuffer->activeRenderPass != nullptr, "A render pass must be active.");

    if (m_DeviceFunctions.EndRenderPass2KHR != nullptr && m_FdmCapabilities.offsetSupported &&
        commandBuffer->activeRenderPass->usesFragmentDensityMap) {
        std::vector<VkOffset2D> fragmentDensityOffsets;
        if (VulkanHooks::GetSingleton() != nullptr) {
            VulkanHooks::GetSingleton()->GetFragmentDensityOffsets(fragmentDensityOffsets,
                                                                   m_FdmCapabilities.offsetGranularity);
        }
        if (!fragmentDensityOffsets.empty()) {
            VkSubpassFragmentDensityMapOffsetEndInfoQCOM offsetInfo = {};
            offsetInfo.sType = VK_STRUCTURE_TYPE_SUBPASS_FRAGMENT_DENSITY_MAP_OFFSET_END_INFO_QCOM;
            offsetInfo.pFragmentDensityOffsets = fragmentDensityOffsets.data();
            offsetInfo.fragmentDensityOffsetCount = static_cast<std::uint32_t>(fragmentDensityOffsets.size());

            VkSubpassEndInfo subpassEndInfo = {};
            subpassEndInfo.sType = VK_STRUCTURE_TYPE_SUBPASS_END_INFO;
            subpassEndInfo.pNext = &offsetInfo;

            m_DeviceFunctions.EndRenderPass2KHR(commandBuffer->vkCommandBuffer, &subpassEndInfo);
        } else {
            vkCmdEndRenderPass(commandBuffer->vkCommandBuffer);
        }
    } else {
        vkCmdEndRenderPass(commandBuffer->vkCommandBuffer);
    }

    commandBuffer->activeRenderPass = nullptr;
    commandBuffer->activeFramebuffer = nullptr;

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCmdEndRenderPass");
    }
}

void VulkanDriver::CommandNextRenderSubpass(DriverCommandBufferId commandBufferId,
                                            CommandBufferType commandBufferType) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdNextSubpass(commandBuffer->vkCommandBuffer, SubpassContents(commandBufferType));
}

void VulkanDriver::CommandRenderSetViewport(DriverCommandBufferId commandBufferId,
                                            std::span<const PixelRect> viewports) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    std::vector<VkViewport> vkViewports(viewports.size());
    for (std::uint32_t i = 0; i < viewports.size(); i++) {
        vkViewports[i] = {};
        vkViewports[i].x = static_cast<float>(viewports[i].x);
        vkViewports[i].y = static_cast<float>(viewports[i].y);
        vkViewports[i].width = static_cast<float>(viewports[i].size.width);
        vkViewports[i].height = static_cast<float>(viewports[i].size.height);
        vkViewports[i].minDepth = kViewportMinDepth;
        vkViewports[i].maxDepth = kViewportMaxDepth;
    }
    vkCmdSetViewport(commandBuffer->vkCommandBuffer, kFirstViewport, static_cast<std::uint32_t>(viewports.size()),
                     PtrOrNull(vkViewports));
}

void VulkanDriver::CommandRenderSetScissor(DriverCommandBufferId commandBufferId, std::span<const PixelRect> scissors) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdSetScissor(commandBuffer->vkCommandBuffer, kFirstScissor, static_cast<std::uint32_t>(scissors.size()),
                    reinterpret_cast<const VkRect2D *>(scissors.data()));
}

void VulkanDriver::CommandRenderClearAttachments(DriverCommandBufferId commandBufferId,
                                                 std::span<const AttachmentClear> attachmentClears,
                                                 std::span<const PixelRect> rects) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);

    std::vector<VkClearAttachment> vkClears(attachmentClears.size());
    for (std::uint32_t i = 0; i < attachmentClears.size(); i++) {
        vkClears[i] = {};
        std::memcpy(&vkClears[i].clearValue, &attachmentClears[i].value, sizeof(VkClearValue));
        vkClears[i].colorAttachment = attachmentClears[i].colorAttachment;
        vkClears[i].aspectMask = static_cast<VkImageAspectFlags>(Raw(attachmentClears[i].aspect));
    }

    std::vector<VkClearRect> vkRects(rects.size());
    for (std::uint32_t i = 0; i < rects.size(); i++) {
        vkRects[i] = {};
        vkRects[i].rect.offset.x = rects[i].x;
        vkRects[i].rect.offset.y = rects[i].y;
        vkRects[i].rect.extent.width = rects[i].size.width;
        vkRects[i].rect.extent.height = rects[i].size.height;
        vkRects[i].baseArrayLayer = kClearBaseLayer;
        vkRects[i].layerCount = kOneLayer;
    }

    vkCmdClearAttachments(commandBuffer->vkCommandBuffer, static_cast<std::uint32_t>(attachmentClears.size()),
                          PtrOrNull(vkClears), static_cast<std::uint32_t>(rects.size()), PtrOrNull(vkRects));
}

void VulkanDriver::CommandBindRenderPipeline(DriverCommandBufferId commandBufferId, DriverPipelineId pipeline) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdBindPipeline(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      HandleOf<VkPipeline>(pipeline.id));
}

void VulkanDriver::CommandBindRenderUniformSets(DriverCommandBufferId commandBufferId,
                                                std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                                std::uint32_t firstSetIndex, std::uint32_t setCount,
                                                std::uint32_t dynamicOffsetsMask) {
    if (setCount == 0) {
        return;
    }

    thread_local std::vector<VkDescriptorSet> tSets;
    tSets.clear();
    tSets.resize(setCount);

    std::array<std::uint32_t, kMaxDynamicBuffers> dynamicOffsets = {};
    std::uint32_t shift = 0u;
    std::uint32_t currDynamicOffset = 0u;

    for (std::uint32_t i = 0; i < setCount; i++) {
        const UniformSetInfo *usi = As<const UniformSetInfo>(uniformSets[i].id);

        tSets[i] = usi->vkDescriptorSet;

        // At this point this assert should already have been validated.
        RUNIC_ASSERT(currDynamicOffset + usi->dynamicBuffers.size() <= kMaxDynamicBuffers);

        const auto dynamicOffsetCount = static_cast<std::uint32_t>(usi->dynamicBuffers.size());
        for (std::uint32_t j = 0u; j < dynamicOffsetCount; ++j) {
            const std::uint32_t frameIdx = (dynamicOffsetsMask >> shift) & kDynamicOffsetMask;
            shift += kDynamicOffsetShift;
            dynamicOffsets[currDynamicOffset++] = static_cast<std::uint32_t>(frameIdx * usi->dynamicBuffers[j]->size);
        }
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);
    vkCmdBindDescriptorSets(commandBuffer->vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            shaderInfo->vkPipelineLayout, firstSetIndex, setCount, tSets.data(), currDynamicOffset,
                            dynamicOffsets.data());
}

void VulkanDriver::CommandRenderDraw(DriverCommandBufferId commandBufferId, std::uint32_t vertexCount,
                                     std::uint32_t instanceCount, std::uint32_t baseVertex,
                                     std::uint32_t firstInstance) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdDraw(commandBuffer->vkCommandBuffer, vertexCount, instanceCount, baseVertex, firstInstance);
}

void VulkanDriver::CommandRenderDrawIndexed(DriverCommandBufferId commandBufferId, std::uint32_t indexCount,
                                            std::uint32_t instanceCount, std::uint32_t firstIndex,
                                            std::int32_t vertexOffset, std::uint32_t firstInstance) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdDrawIndexed(commandBuffer->vkCommandBuffer, indexCount, instanceCount, firstIndex, vertexOffset,
                     firstInstance);
}

void VulkanDriver::CommandRenderDrawIndexedIndirect(DriverCommandBufferId commandBufferId,
                                                    DriverBufferId indirectBuffer, std::uint64_t offset,
                                                    std::uint32_t drawCount, std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(indirectBuffer.id);
    vkCmdDrawIndexedIndirect(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset, drawCount, stride);
}

void VulkanDriver::CommandRenderDrawIndexedIndirectCount(DriverCommandBufferId commandBufferId,
                                                         DriverBufferId indirectBuffer, std::uint64_t offset,
                                                         DriverBufferId countBuffer, std::uint64_t countBufferOffset,
                                                         std::uint32_t maxDrawCount, std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *indirectBufInfo = As<const BufferInfo>(indirectBuffer.id);
    const BufferInfo *countBufInfo = As<const BufferInfo>(countBuffer.id);
    vkCmdDrawIndexedIndirectCount(commandBuffer->vkCommandBuffer, indirectBufInfo->vkBuffer, offset,
                                  countBufInfo->vkBuffer, countBufferOffset, maxDrawCount, stride);
}

void VulkanDriver::CommandRenderDrawIndirect(DriverCommandBufferId commandBufferId, DriverBufferId indirectBuffer,
                                             std::uint64_t offset, std::uint32_t drawCount, std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(indirectBuffer.id);
    vkCmdDrawIndirect(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset, drawCount, stride);
}

void VulkanDriver::CommandRenderDrawIndirectCount(DriverCommandBufferId commandBufferId, DriverBufferId indirectBuffer,
                                                  std::uint64_t offset, DriverBufferId countBuffer,
                                                  std::uint64_t countBufferOffset, std::uint32_t maxDrawCount,
                                                  std::uint32_t stride) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *indirectBufInfo = As<const BufferInfo>(indirectBuffer.id);
    const BufferInfo *countBufInfo = As<const BufferInfo>(countBuffer.id);
    vkCmdDrawIndirectCount(commandBuffer->vkCommandBuffer, indirectBufInfo->vkBuffer, offset, countBufInfo->vkBuffer,
                           countBufferOffset, maxDrawCount, stride);
}

void VulkanDriver::CommandRenderBindVertexBuffers(DriverCommandBufferId commandBufferId, std::uint32_t bindingCount,
                                                  const DriverBufferId *buffers, const std::uint64_t *offsets,
                                                  std::uint64_t dynamicOffsets) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    std::vector<VkBuffer> vkBuffers(bindingCount);
    std::vector<VkDeviceSize> vkOffsets(bindingCount);
    for (std::uint32_t i = 0; i < bindingCount; i++) {
        const BufferInfo *bufInfo = As<const BufferInfo>(buffers[i].id);
        std::uint64_t offset = offsets[i];
        if (bufInfo->IsDynamic()) {
            const std::uint64_t frameIdx = dynamicOffsets & kVertexFrameMask;
            dynamicOffsets >>= kVertexFrameShift;
            offset += frameIdx * bufInfo->size;
        }
        vkBuffers[i] = bufInfo->vkBuffer;
        vkOffsets[i] = offset;
    }
    vkCmdBindVertexBuffers(commandBuffer->vkCommandBuffer, kFirstBinding, bindingCount, PtrOrNull(vkBuffers),
                           PtrOrNull(vkOffsets));
}

void VulkanDriver::CommandRenderBindIndexBuffer(DriverCommandBufferId commandBufferId, DriverBufferId buffer,
                                                IndexFormat format, std::uint64_t offset) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    vkCmdBindIndexBuffer(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset,
                         format == IndexFormat::Uint16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
}

void VulkanDriver::CommandRenderSetBlendConstants(DriverCommandBufferId commandBufferId, const ClearColor &constants) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const float blendConstants[] = {constants.r, constants.g, constants.b, constants.a};
    vkCmdSetBlendConstants(commandBuffer->vkCommandBuffer, blendConstants);
}

void VulkanDriver::CommandRenderSetLineWidth(DriverCommandBufferId commandBufferId, float width) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    vkCmdSetLineWidth(commandBuffer->vkCommandBuffer, width);
}
