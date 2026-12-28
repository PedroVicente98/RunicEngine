/********************/
/**** SWAP CHAIN ****/
/********************/

namespace {
struct FormatCandidate {
    VkFormat format;
    VkColorSpaceKHR colorspace;
    ColorSpace rddColorspace;
};

// Godot's OS::is_layered_allowed: Runic windows are never layered (transparent to the desktop).
constexpr bool kLayeredAllowed = false;
constexpr std::uint32_t kUndefinedExtent = 0xFFFFFFFF;
constexpr std::uint32_t kOneLayer = 1;
constexpr std::uint32_t kOneAttachment = 1;
constexpr int kRotation0 = 0;
constexpr int kRotation90 = 90;
constexpr int kRotation180 = 180;
constexpr int kRotation270 = 270;
constexpr std::uint64_t kAcquireTimeout = UINT64_MAX;

// The formats a surface offers, in Godot's retry loop. False (logged) when Vulkan fails.
bool GetSurfaceFormats(const VulkanContext::Functions &functions, VkPhysicalDevice physicalDevice, VkSurfaceKHR surface,
                       std::vector<VkSurfaceFormatKHR> &formats) {
    std::uint32_t formatCount = 0;
    // Loop until we get the full format list. This shouldn't have to loop more than twice on most systems.
    while (true) {
        VkResult err = functions.GetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, nullptr);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't retrieve Vulkan surface formats (VkResult error {})", Raw(err));
            return false;
        }

        formats.resize(formatCount);
        err = functions.GetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, formats.data());
        if (err == VK_SUCCESS) {
            break;
        }

        if (err != VK_INCOMPLETE) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't retrieve Vulkan surface formats (VkResult error {})", Raw(err));
            return false;
        }
    }
    formats.resize(formatCount);
    return true;
}
} // namespace

bool VulkanDriver::DetermineSwapChainFormat(SurfaceId surfaceId, VkFormat &format, VkColorSpaceKHR &colorSpace,
                                            ColorSpace &rddColorSpace) {
    RUNIC_ASSERT(surfaceId);

    VulkanContext::Surface *surface = As<VulkanContext::Surface>(surfaceId.id);
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();

    // Retrieve the formats supported by the surface.
    std::vector<VkSurfaceFormatKHR> formats;
    if (!GetSurfaceFormats(functions, m_PhysicalDevice, surface->vkSurface, formats)) {
        return false;
    }
    const auto formatCount = static_cast<std::uint32_t>(formats.size());

    // If the format list includes just one entry of VK_FORMAT_UNDEFINED, the surface has no preferred format.
    if (formatCount == 1 && formats[0].format == VK_FORMAT_UNDEFINED) {
        format = VK_FORMAT_B8G8R8A8_UNORM;
        colorSpace = formats[0].colorSpace;
        return true;
    }

    const bool colorspaceSupported = m_ContextDriver->IsColorspaceSupported();
    const bool hdrOutputRequested = m_ContextDriver->SurfaceGetHdrOutputEnabled(surfaceId);

    // Determine which formats to prefer based on the requested capabilities.
    std::vector<FormatCandidate> preferredFormats;
    if (hdrOutputRequested) {
        // Our preferred HDR format is 16-bit float + extended linear.
        if (m_ContextDriver->IsColorspaceExternallyManaged()) {
            // When the colorspace is managed externally to the driver we need to disable its color management.
            // The colorspace which disables color management is VK_COLOR_SPACE_PASS_THROUGH_EXT.
            preferredFormats.push_back(
                {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709Linear});

            // SRGB_NONLINEAR_KHR is required for some NVIDIA drivers that support HDR output but do not support
            // PASS_THROUGH_EXT.
            preferredFormats.push_back(
                {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709Linear});
        } else if (colorspaceSupported) {
            preferredFormats.push_back(
                {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, ColorSpace::Rec709Linear});
        }
    }

    // Some drivers may use wp-color-management even when performing SDR.
    // https://github.com/godotengine/godot/pull/102987#discussion_r2913373482
    if (m_ContextDriver->IsColorspaceExternallyManaged()) {
        preferredFormats.push_back(
            {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709NonlinearSrgb});
        preferredFormats.push_back(
            {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709NonlinearSrgb});
    }

    // These formats are always considered for SDR.
    preferredFormats.push_back(
        {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709NonlinearSrgb});
    preferredFormats.push_back(
        {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709NonlinearSrgb});

    bool found = false;
    for (const FormatCandidate &candidate : preferredFormats) {
        for (std::uint32_t i = 0; i < formatCount; i++) {
            if (formats[i].format == candidate.format && formats[i].colorSpace == candidate.colorspace) {
                format = formats[i].format;
                colorSpace = formats[i].colorSpace;
                rddColorSpace = candidate.rddColorspace;
                found = true;
                break;
            }
        }

        if (found) {
            break;
        }
    }

    // Warnings for when HDR capabilities are requested but not found.
    if (hdrOutputRequested) {
        if (!colorspaceSupported && !m_ContextDriver->IsColorspaceExternallyManaged()) {
            RUNIC_LOG_WARNING("RUNIC: vulkan: HDR output requested but the vulkan driver does not support "
                              "VK_EXT_swapchain_colorspace, falling back to SDR.");
        }

        if (rddColorSpace == ColorSpace::Rec709NonlinearSrgb) {
            RUNIC_LOG_WARNING(
                "RUNIC: vulkan: HDR output requested but no HDR compatible format was found, falling back to SDR.");
        }
    }

    return found;
}

void VulkanDriver::SwapChainRelease(SwapChain *swapChain) {
    // Destroy views and framebuffers associated to the swapchain's images.
    for (DriverFramebufferId framebuffer : swapChain->framebuffers) {
        FramebufferFree(framebuffer);
    }

    for (VkImageView view : swapChain->imageViews) {
        vkDestroyImageView(m_VkDevice, view, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW));
    }

    swapChain->imageIndex = kNoIndex;
    swapChain->images.clear();
    swapChain->imageViews.clear();
    swapChain->framebuffers.clear();

    if (swapChain->vkSwapchain != VK_NULL_HANDLE) {
        m_DeviceFunctions.DestroySwapchainKHR(m_VkDevice, swapChain->vkSwapchain,
                                              VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SWAPCHAIN_KHR));
        swapChain->vkSwapchain = VK_NULL_HANDLE;
    }

    if (swapChain->renderPass.id != 0) {
        RenderPassFree(swapChain->renderPass);
        swapChain->renderPass = DriverRenderPassId();
    }

    for (std::uint32_t i = 0; i < swapChain->commandQueuesAcquired.size(); i++) {
        RecreateImageSemaphore(swapChain->commandQueuesAcquired[i], swapChain->commandQueuesAcquiredSemaphores[i],
                               false);
    }

    swapChain->commandQueuesAcquired.clear();
    swapChain->commandQueuesAcquiredSemaphores.clear();

    for (VkSemaphore semaphore : swapChain->presentSemaphores) {
        vkDestroySemaphore(m_VkDevice, semaphore, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE));
    }

    swapChain->presentSemaphores.clear();
}

DriverSwapChainId VulkanDriver::SwapChainCreate(SurfaceId surface) {
    RUNIC_ASSERT(surface);

    // Create an empty swap chain until it is resized.
    auto *swapChain = new SwapChain();
    swapChain->surface = surface;
    return DriverSwapChainId{IdOf(swapChain)};
}

Core::Result<void> VulkanDriver::SwapChainResize(DriverCommandQueueId commandQueueId, DriverSwapChainId swapChainId,
                                                 std::uint32_t desiredFramebufferCount) {
    RUNIC_ASSERT(commandQueueId.id != 0);
    RUNIC_ASSERT(swapChainId.id != 0);

    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);
    SwapChain *swapChain = As<SwapChain>(swapChainId.id);

    // Release all current contents of the swap chain.
    SwapChainRelease(swapChain);

    // Validate if the command queue being used supports creating the swap chain for this surface.
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();
    if (!m_ContextDriver->QueueFamilySupportsPresent(m_PhysicalDevice, commandQueue->queueFamily, swapChain->surface)) {
        return Core::Fail("Surface is not supported by device. Did the GPU go offline? Was the window created on "
                          "another monitor? Check previous errors and try launching with --gpu-validation.");
    }

    // Retrieve the surface's capabilities.
    VulkanContext::Surface *surface = As<VulkanContext::Surface>(swapChain->surface.id);
    VkSurfaceCapabilitiesKHR surfaceCapabilities = {};
    VkResult err =
        functions.GetPhysicalDeviceSurfaceCapabilitiesKHR(m_PhysicalDevice, surface->vkSurface, &surfaceCapabilities);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan surface capabilities (VkResult error {}).", Raw(err)));
    }

    // No swapchain yet, this is the first time we're creating it.
    if (!swapChain->vkSwapchain) {
        if (surfaceCapabilities.currentExtent.width == kUndefinedExtent) {
            // The current extent is currently undefined, so the current surface width and height will be clamped to
            // the surface's capabilities. We make sure to overwrite surfaceCapabilities.currentExtent.width so that
            // the same check further below does not set extent.width = CLAMP( surface->width, ... ) on the first run
            // of this function, because that'd be potentially unswapped.
            surfaceCapabilities.currentExtent.width = std::clamp(
                surface->width, surfaceCapabilities.minImageExtent.width, surfaceCapabilities.maxImageExtent.width);
            surfaceCapabilities.currentExtent.height = std::clamp(
                surface->height, surfaceCapabilities.minImageExtent.height, surfaceCapabilities.maxImageExtent.height);
        }

        // We must SWAP() only once otherwise we'll keep ping-ponging between
        // the right and wrong resolutions after multiple calls to SwapChainResize().
        if (surfaceCapabilities.currentTransform & VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ||
            surfaceCapabilities.currentTransform & VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) {
            // Swap to get identity width and height.
            std::swap(surfaceCapabilities.currentExtent.width, surfaceCapabilities.currentExtent.height);
        }
    }

    VkExtent2D extent;
    if (surfaceCapabilities.currentExtent.width == kUndefinedExtent) {
        // The current extent is currently undefined, so the current surface width and height will be clamped to the
        // surface's capabilities. We can only be here on the second call to SwapChainResize(), by which time
        // surface->width & surface->height should already be swapped if needed.
        extent.width = std::clamp(surface->width, surfaceCapabilities.minImageExtent.width,
                                  surfaceCapabilities.maxImageExtent.width);
        extent.height = std::clamp(surface->height, surfaceCapabilities.minImageExtent.height,
                                   surfaceCapabilities.maxImageExtent.height);
    } else {
        // Grab the dimensions from the current extent.
        extent = surfaceCapabilities.currentExtent;
        surface->width = extent.width;
        surface->height = extent.height;
    }

    if (surface->width == 0 || surface->height == 0) {
        // The surface doesn't have valid dimensions, so we can't create a swap chain (Godot's ERR_SKIP).
        return Core::Fail(std::string(kSwapChainSkipped));
    }

    // Find what present modes are supported.
    std::uint32_t presentModesCount = 0;
    err = functions.GetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, surface->vkSurface, &presentModesCount,
                                                            nullptr);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan surface present modes (VkResult error {}).", Raw(err)));
    }

    std::vector<VkPresentModeKHR> presentModes(presentModesCount);
    err = functions.GetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, surface->vkSurface, &presentModesCount,
                                                            presentModes.data());
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan surface present modes (VkResult error {}).", Raw(err)));
    }

    // Choose the present mode based on the display server setting.
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    std::string presentModeName = "Enabled";
    switch (surface->vsyncMode) {
    case VSyncMode::Mailbox:
        presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
        presentModeName = "Mailbox";
        break;
    case VSyncMode::Adaptive:
        presentMode = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
        presentModeName = "Adaptive";
        break;
    case VSyncMode::Enabled:
        presentMode = VK_PRESENT_MODE_FIFO_KHR;
        presentModeName = "Enabled";
        break;
    case VSyncMode::Disabled:
        presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
        presentModeName = "Disabled";
        break;
    }

    const bool presentModeAvailable =
        std::find(presentModes.begin(), presentModes.end(), presentMode) != presentModes.end();
    if (!presentModeAvailable) {
        // Present mode is not available, fall back to FIFO which is guaranteed to be supported.
        RUNIC_LOG_WARNING(
            "RUNIC: vulkan: The requested V-Sync mode {} is not available. Falling back to V-Sync mode Enabled.",
            presentModeName);
        surface->vsyncMode = VSyncMode::Enabled;
        presentMode = VK_PRESENT_MODE_FIFO_KHR;
    }

    // Clamp the desired image count to the surface's capabilities.
    std::uint32_t desiredSwapchainImages = std::max(desiredFramebufferCount, surfaceCapabilities.minImageCount);
    if (surfaceCapabilities.maxImageCount > 0) {
        // Only clamp to the max image count if it's defined. A max image count of 0 means there's no upper limit to
        // the amount of images.
        desiredSwapchainImages = std::min(desiredSwapchainImages, surfaceCapabilities.maxImageCount);
    }

    // Refer to the comment in CommandQueueExecuteAndPresent() for more details.
    const VkSurfaceTransformFlagBitsKHR surfaceTransformBits = surfaceCapabilities.currentTransform;

    VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (kLayeredAllowed || !(surfaceCapabilities.supportedCompositeAlpha & compositeAlpha)) {
        // Find a supported composite alpha mode - one of these is guaranteed to be set.
        const VkCompositeAlphaFlagBitsKHR compositeAlphaFlags[] = {
            VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR};

        for (std::uint32_t i = 0; i < ArraySize(compositeAlphaFlags); i++) {
            if (surfaceCapabilities.supportedCompositeAlpha & compositeAlphaFlags[i]) {
                compositeAlpha = compositeAlphaFlags[i];
                break;
            }
        }
        m_HasCompAlpha[commandQueueId.id] = (compositeAlpha != VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR);
    }

    // Determine the format and color space for the swap chain.
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ColorSpace rddColorSpace = ColorSpace::Rec709NonlinearSrgb;
    if (!DetermineSwapChainFormat(swapChain->surface, format, colorSpace, rddColorSpace)) {
        return Core::Fail("Vulkan surface did not return any valid formats.");
    }
    swapChain->format = format;
    swapChain->colorSpace = colorSpace;
    swapChain->rddColorSpace = rddColorSpace;

    VkSwapchainCreateInfoKHR swapCreateInfo = {};
    swapCreateInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    swapCreateInfo.surface = surface->vkSurface;
    swapCreateInfo.minImageCount = desiredSwapchainImages;
    swapCreateInfo.imageFormat = swapChain->format;
    swapCreateInfo.imageColorSpace = swapChain->colorSpace;
    swapCreateInfo.imageExtent = extent;
    swapCreateInfo.imageArrayLayers = kOneLayer;
    swapCreateInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swapCreateInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swapCreateInfo.preTransform = surfaceTransformBits;
    switch (swapCreateInfo.preTransform) {
    case VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation0;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation90;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation180;
        break;
    case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
        swapChain->preTransformRotationDegrees = kRotation270;
        break;
    default:
        RUNIC_LOG_WARNING("RUNIC: vulkan: Unexpected swapCreateInfo.preTransform = {}.",
                          static_cast<std::uint32_t>(swapCreateInfo.preTransform));
        swapChain->preTransformRotationDegrees = kRotation0;
        break;
    }
    swapCreateInfo.compositeAlpha = compositeAlpha;
    swapCreateInfo.presentMode = presentMode;
    swapCreateInfo.clipped = VK_TRUE;
    err = m_DeviceFunctions.CreateSwapchainKHR(m_VkDevice, &swapCreateInfo,
                                               VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SWAPCHAIN_KHR),
                                               &swapChain->vkSwapchain);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't create Vulkan swapchain (VkResult error {}).", Raw(err)));
    }

    std::uint32_t imageCount = 0;
    err = m_DeviceFunctions.GetSwapchainImagesKHR(m_VkDevice, swapChain->vkSwapchain, &imageCount, nullptr);
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan swapchain images (VkResult error {}).", Raw(err)));
    }

    swapChain->images.resize(imageCount);
    err = m_DeviceFunctions.GetSwapchainImagesKHR(m_VkDevice, swapChain->vkSwapchain, &imageCount,
                                                  swapChain->images.data());
    if (err != VK_SUCCESS) {
        return Core::Fail(std::format("Couldn't get Vulkan swapchain images (VkResult error {}).", Raw(err)));
    }

    VkImageViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCreateInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewCreateInfo.format = swapChain->format;
    viewCreateInfo.components.r = VK_COMPONENT_SWIZZLE_R;
    viewCreateInfo.components.g = VK_COMPONENT_SWIZZLE_G;
    viewCreateInfo.components.b = VK_COMPONENT_SWIZZLE_B;
    viewCreateInfo.components.a = VK_COMPONENT_SWIZZLE_A;
    viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewCreateInfo.subresourceRange.levelCount = kOneMipmap;
    viewCreateInfo.subresourceRange.layerCount = kOneLayer;

    swapChain->imageViews.reserve(imageCount);

    VkImageView imageView = VK_NULL_HANDLE;
    for (std::uint32_t i = 0; i < imageCount; i++) {
        viewCreateInfo.image = swapChain->images[i];
        err = vkCreateImageView(m_VkDevice, &viewCreateInfo,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_IMAGE_VIEW), &imageView);
        if (err != VK_SUCCESS) {
            return Core::Fail(
                std::format("Couldn't create Vulkan image view for swapchain image (VkResult error {}).", Raw(err)));
        }

        swapChain->imageViews.push_back(imageView);
    }

    swapChain->framebuffers.reserve(imageCount);

    // Create the render pass for the chosen format.
    VkAttachmentDescription2KHR attachment = {};
    attachment.sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2_KHR;
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference2KHR colorReference = {};
    colorReference.sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR;
    colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription2KHR subpass = {};
    subpass.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2_KHR;
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = kOneAttachment;
    subpass.pColorAttachments = &colorReference;

    VkRenderPassCreateInfo2KHR passInfo = {};
    passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2_KHR;
    passInfo.attachmentCount = kOneAttachment;
    passInfo.pAttachments = &attachment;
    passInfo.subpassCount = kOneAttachment;
    passInfo.pSubpasses = &subpass;

    VkRenderPass vkRenderPass = VK_NULL_HANDLE;
    err = CreateRenderPass(m_VkDevice, &passInfo, VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_RENDER_PASS),
                           &vkRenderPass);
    if (err != VK_SUCCESS) {
        return Core::Fail(
            std::format("Couldn't create Vulkan render pass for swapchain (VkResult error {}).", Raw(err)));
    }

    auto *renderPassInfo = new RenderPassInfo();
    renderPassInfo->vkRenderPass = vkRenderPass;

    RUNIC_ASSERT(swapChain->renderPass.id == 0);
    swapChain->renderPass = DriverRenderPassId{IdOf(renderPassInfo)};

    VkFramebufferCreateInfo fbCreateInfo = {};
    fbCreateInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbCreateInfo.renderPass = vkRenderPass;
    fbCreateInfo.attachmentCount = kOneAttachment;
    fbCreateInfo.width = surface->width;
    fbCreateInfo.height = surface->height;
    fbCreateInfo.layers = kOneLayer;

    VkFramebuffer vkFramebuffer = VK_NULL_HANDLE;
    for (std::uint32_t i = 0; i < imageCount; i++) {
        fbCreateInfo.pAttachments = &swapChain->imageViews[i];
        err = vkCreateFramebuffer(m_VkDevice, &fbCreateInfo,
                                  VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FRAMEBUFFER), &vkFramebuffer);
        if (err != VK_SUCCESS) {
            return Core::Fail(
                std::format("Couldn't create Vulkan framebuffer for swapchain image (VkResult error {}).", Raw(err)));
        }

        auto *framebuffer = new Framebuffer();
        framebuffer->vkFramebuffer = vkFramebuffer;
        framebuffer->swapChainImage = swapChain->images[i];
        framebuffer->swapChainImageSubresourceRange = viewCreateInfo.subresourceRange;
        swapChain->framebuffers.push_back(DriverFramebufferId{IdOf(framebuffer)});
    }

    VkSemaphore vkSemaphore = VK_NULL_HANDLE;
    for (std::uint32_t i = 0; i < imageCount; i++) {
        VkSemaphoreCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &vkSemaphore);
        if (err != VK_SUCCESS) {
            return Core::Fail(
                std::format("Couldn't create Vulkan semaphore for swapchain image (VkResult error {}).", Raw(err)));
        }

        swapChain->presentSemaphores.push_back(vkSemaphore);
    }

    // Once everything's been created correctly, indicate the surface no longer needs to be resized.
    m_ContextDriver->SurfaceSetNeedsResize(swapChain->surface, false);

    return {};
}

DriverFramebufferId VulkanDriver::SwapChainAcquireFramebuffer(DriverCommandQueueId commandQueueId,
                                                              DriverSwapChainId swapChainId, bool &resizeRequired) {
    RUNIC_ASSERT(commandQueueId);
    RUNIC_ASSERT(swapChainId);

    CommandQueue *commandQueue = As<CommandQueue>(commandQueueId.id);
    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    if ((swapChain->vkSwapchain == VK_NULL_HANDLE) || m_ContextDriver->SurfaceGetNeedsResize(swapChain->surface)) {
        // The surface does not have a valid swap chain or it indicates it requires a resize.
        resizeRequired = true;
        return DriverFramebufferId();
    }

    VkResult err = VK_SUCCESS;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    std::uint32_t semaphoreIndex = 0;
    if (commandQueue->freeImageSemaphores.empty()) {
        // Add a new semaphore if none are free.
        VkSemaphoreCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        err = vkCreateSemaphore(m_VkDevice, &createInfo,
                                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SEMAPHORE), &semaphore);
        if (err != VK_SUCCESS) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan semaphore for acquiring swapchain image (VkResult "
                            "error {})",
                            Raw(err));
            return DriverFramebufferId();
        }

        semaphoreIndex = static_cast<std::uint32_t>(commandQueue->imageSemaphores.size());
        commandQueue->imageSemaphores.push_back(semaphore);
        commandQueue->imageSemaphoresSwapChains.push_back(swapChain);
    } else {
        // Pick a free semaphore.
        const auto freeIndex = static_cast<std::uint32_t>(commandQueue->freeImageSemaphores.size() - 1);
        semaphoreIndex = commandQueue->freeImageSemaphores[freeIndex];
        commandQueue->imageSemaphoresSwapChains[semaphoreIndex] = swapChain;
        commandQueue->freeImageSemaphores.erase(commandQueue->freeImageSemaphores.begin() + freeIndex);
        semaphore = commandQueue->imageSemaphores[semaphoreIndex];
    }

    // Store in the swap chain the acquired semaphore.
    swapChain->commandQueuesAcquired.push_back(commandQueue);
    swapChain->commandQueuesAcquiredSemaphores.push_back(semaphoreIndex);

    err = m_DeviceFunctions.AcquireNextImageKHR(m_VkDevice, swapChain->vkSwapchain, kAcquireTimeout, semaphore,
                                                VK_NULL_HANDLE, &swapChain->imageIndex);
    if (err == VK_ERROR_OUT_OF_DATE_KHR) {
        // Out of date leaves the semaphore in a signaled state that will never finish, so it's necessary to recreate
        // it.
        const bool semaphoreRecreated = RecreateImageSemaphore(commandQueue, semaphoreIndex, true);
        if (!semaphoreRecreated) {
            RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't recreate Vulkan semaphore after swapchain becoming out of date");
            return DriverFramebufferId();
        }

        // Swap chain is out of date and must be recreated.
        resizeRequired = true;
        return DriverFramebufferId();
    }
    if (err != VK_SUCCESS && err != VK_SUBOPTIMAL_KHR) {
        // Swap chain failed to present but the reason is unknown.
        // Refer to the comment in CommandQueueExecuteAndPresent() as to why VK_SUBOPTIMAL_KHR is handled the same as
        // VK_SUCCESS.
        return DriverFramebufferId();
    }

    // Indicate the command queue should wait on these semaphores on the next submission and that it should
    // indicate they're free again on the next fence.
    commandQueue->pendingSemaphoresForExecute.push_back(semaphoreIndex);
    commandQueue->pendingSemaphoresForFence.push_back(semaphoreIndex);

    // Return the corresponding framebuffer to the new current image.
    const DriverFramebufferId framebufferId = swapChain->framebuffers[swapChain->imageIndex];
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);
    framebuffer->swapChainAcquired = true;
    return framebufferId;
}

DriverRenderPassId VulkanDriver::SwapChainGetRenderPass(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    return swapChain->renderPass;
}

int VulkanDriver::SwapChainGetPreRotationDegrees(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    return swapChain->preTransformRotationDegrees;
}

DataFormat VulkanDriver::SwapChainGetFormat(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    switch (swapChain->format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
        return DataFormat::B8G8R8A8Unorm;
    case VK_FORMAT_R8G8B8A8_UNORM:
        return DataFormat::R8G8B8A8Unorm;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return DataFormat::R16G16B16A16Sfloat;
    default:
        RUNIC_ASSERT_MSG(false, "Unknown swap chain format.");
        return DataFormat::Undefined;
    }
}

ColorSpace VulkanDriver::SwapChainGetColorSpace(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    return swapChain->rddColorSpace;
}

bool VulkanDriver::SwapChainGetHdrOutputSupported(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    VulkanContext::Surface *surface = As<VulkanContext::Surface>(swapChain->surface.id);
    const VulkanContext::Functions &functions = m_ContextDriver->FunctionsGet();

    // Retrieve the formats supported by the surface.
    std::vector<VkSurfaceFormatKHR> formats;
    if (!GetSurfaceFormats(functions, m_PhysicalDevice, surface->vkSurface, formats)) {
        return false;
    }
    const auto formatCount = static_cast<std::uint32_t>(formats.size());

    // If the format list includes just one entry of VK_FORMAT_UNDEFINED, the surface has no preferred format.
    // Just to be safe, we assume this means HDR will not be supported.
    if (formatCount == 1 && formats[0].format == VK_FORMAT_UNDEFINED) {
        return false;
    }

    const bool colorspaceSupported = m_ContextDriver->IsColorspaceSupported();

    // Determine which formats to prefer based on the requested capabilities.
    // Our preferred HDR format is 16-bit float + extended linear.
    std::vector<FormatCandidate> hdrFormats;
    if (m_ContextDriver->IsColorspaceExternallyManaged()) {
        // When the colorspace is managed externally to the driver we need to disable its color management.
        // The colorspace which disables color management is VK_COLOR_SPACE_PASS_THROUGH_EXT.
        hdrFormats.push_back(
            {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_PASS_THROUGH_EXT, ColorSpace::Rec709Linear});

        // SRGB_NONLINEAR_KHR is required for some NVIDIA drivers that support HDR output but do not support
        // PASS_THROUGH_EXT.
        hdrFormats.push_back(
            {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, ColorSpace::Rec709Linear});
    } else if (colorspaceSupported) {
        hdrFormats.push_back(
            {VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, ColorSpace::Rec709Linear});
    } else {
        return false;
    }

    for (const FormatCandidate &candidate : hdrFormats) {
        for (std::uint32_t i = 0; i < formatCount; i++) {
            if (formats[i].format == candidate.format && formats[i].colorSpace == candidate.colorspace) {
                return true;
            }
        }
    }

    return false;
}

void VulkanDriver::SwapChainSetMaxFps(DriverSwapChainId swapChainId, int) {
    // Godot paces frames here only with Android's Swappy, which Runic does not build.
    RUNIC_ASSERT(swapChainId.id != 0);
}

void VulkanDriver::SwapChainFree(DriverSwapChainId swapChainId) {
    RUNIC_ASSERT(swapChainId.id != 0);

    SwapChain *swapChain = As<SwapChain>(swapChainId.id);
    SwapChainRelease(swapChain);

    delete swapChain;
}

/*********************/
/**** FRAMEBUFFER ****/
/*********************/

DriverFramebufferId VulkanDriver::FramebufferCreate(DriverRenderPassId renderPassId,
                                                    std::span<const DriverTextureId> attachments, std::uint32_t width,
                                                    std::uint32_t height) {
    RenderPassInfo *renderPass = As<RenderPassInfo>(renderPassId.id);

    const std::uint32_t fragmentDensityMapOffsetsLayers = 0;
    std::vector<VkImageView> vkImgViews(attachments.size());
    for (std::uint32_t i = 0; i < attachments.size(); i++) {
        const TextureInfo *texture = As<const TextureInfo>(attachments[i].id);
        vkImgViews[i] = texture->vkView;
    }

    VkFramebufferCreateInfo framebufferCreateInfo = {};
    framebufferCreateInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebufferCreateInfo.renderPass = renderPass->vkRenderPass;
    framebufferCreateInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    framebufferCreateInfo.pAttachments = PtrOrNull(vkImgViews);
    framebufferCreateInfo.width = width;
    framebufferCreateInfo.height = height;
    framebufferCreateInfo.layers = kOneLayer;

    VkFramebuffer vkFramebuffer = VK_NULL_HANDLE;
    const VkResult err =
        vkCreateFramebuffer(m_VkDevice, &framebufferCreateInfo,
                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FRAMEBUFFER), &vkFramebuffer);
    if (err != VK_SUCCESS) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan framebuffer (VkResult error {})", Raw(err));
        return DriverFramebufferId();
    }

    if (kPrintNativeCommands) {
        RUNIC_LOG_INFO("RUNIC: vulkan: vkCreateFramebuffer 0x{:X} with {} attachments", HandleId(vkFramebuffer),
                       attachments.size());
        for (std::uint32_t i = 0; i < attachments.size(); i++) {
            const TextureInfo *attachmentInfo = As<const TextureInfo>(attachments[i].id);
            RUNIC_LOG_INFO("RUNIC: vulkan:   Attachment #{}: IMAGE 0x{:X} VIEW 0x{:X}", i,
                           HandleId(attachmentInfo->vkViewCreateInfo.image), HandleId(attachmentInfo->vkView));
        }
    }

    auto *framebuffer = new Framebuffer();
    framebuffer->vkFramebuffer = vkFramebuffer;
    framebuffer->fragmentDensityMapOffsetsLayers = fragmentDensityMapOffsetsLayers;
    return DriverFramebufferId{IdOf(framebuffer)};
}

void VulkanDriver::FramebufferFree(DriverFramebufferId framebufferId) {
    Framebuffer *framebuffer = As<Framebuffer>(framebufferId.id);
    vkDestroyFramebuffer(m_VkDevice, framebuffer->vkFramebuffer,
                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_FRAMEBUFFER));
    delete framebuffer;
}
