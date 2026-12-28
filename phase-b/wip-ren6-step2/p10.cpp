/******************/
/**** TRANSFER ****/
/******************/

static_assert(sizeof(BufferCopyRegion) == sizeof(VkBufferCopy) &&
              offsetof(BufferCopyRegion, srcOffset) == offsetof(VkBufferCopy, srcOffset) &&
              offsetof(BufferCopyRegion, dstOffset) == offsetof(VkBufferCopy, dstOffset) &&
              offsetof(BufferCopyRegion, size) == offsetof(VkBufferCopy, size));

namespace {
constexpr std::uint32_t kOneRegion = 1;
constexpr std::uint32_t kOneSubresourceRange = 1;
constexpr std::uint32_t kFillWithZero = 0;
constexpr std::uint32_t kSmallestExtent = 1u;

void TextureSubresourceRangeToVk(const TextureSubresourceRange &subresources, VkImageSubresourceRange *vkSubresources) {
    *vkSubresources = {};
    vkSubresources->aspectMask = static_cast<VkImageAspectFlags>(Raw(subresources.aspect));
    vkSubresources->baseMipLevel = subresources.baseMipmap;
    vkSubresources->levelCount = subresources.mipmapCount;
    vkSubresources->baseArrayLayer = subresources.baseLayer;
    vkSubresources->layerCount = subresources.layerCount;
}

void TextureSubresourceLayersToVk(const TextureSubresourceLayers &subresources,
                                  VkImageSubresourceLayers *vkSubresources) {
    *vkSubresources = {};
    vkSubresources->aspectMask = static_cast<VkImageAspectFlags>(Raw(subresources.aspect));
    vkSubresources->mipLevel = subresources.mipmap;
    vkSubresources->baseArrayLayer = subresources.baseLayer;
    vkSubresources->layerCount = subresources.layerCount;
}

void BufferTextureCopyRegionToVk(const BufferTextureCopyRegion &copyRegion, std::uint32_t bufferRowLength,
                                 VkBufferImageCopy *vkCopyRegion) {
    *vkCopyRegion = {};
    vkCopyRegion->bufferOffset = copyRegion.bufferOffset;
    vkCopyRegion->bufferRowLength = bufferRowLength;
    vkCopyRegion->imageSubresource.aspectMask =
        static_cast<VkImageAspectFlags>(1u << Raw(copyRegion.textureSubresource.aspect));
    vkCopyRegion->imageSubresource.mipLevel = copyRegion.textureSubresource.mipmap;
    vkCopyRegion->imageSubresource.baseArrayLayer = copyRegion.textureSubresource.layer;
    vkCopyRegion->imageSubresource.layerCount = kOneLayer;
    vkCopyRegion->imageOffset.x = copyRegion.textureOffset.x;
    vkCopyRegion->imageOffset.y = copyRegion.textureOffset.y;
    vkCopyRegion->imageOffset.z = copyRegion.textureOffset.z;
    vkCopyRegion->imageExtent.width = static_cast<std::uint32_t>(copyRegion.textureRegionSize.x);
    vkCopyRegion->imageExtent.height = static_cast<std::uint32_t>(copyRegion.textureRegionSize.y);
    vkCopyRegion->imageExtent.depth = static_cast<std::uint32_t>(copyRegion.textureRegionSize.z);
}

void TextureCopyRegionToVk(const TextureCopyRegion &copyRegion, VkImageCopy *vkCopyRegion) {
    *vkCopyRegion = {};
    TextureSubresourceLayersToVk(copyRegion.srcSubresources, &vkCopyRegion->srcSubresource);
    vkCopyRegion->srcOffset.x = copyRegion.srcOffset.x;
    vkCopyRegion->srcOffset.y = copyRegion.srcOffset.y;
    vkCopyRegion->srcOffset.z = copyRegion.srcOffset.z;
    TextureSubresourceLayersToVk(copyRegion.dstSubresources, &vkCopyRegion->dstSubresource);
    vkCopyRegion->dstOffset.x = copyRegion.dstOffset.x;
    vkCopyRegion->dstOffset.y = copyRegion.dstOffset.y;
    vkCopyRegion->dstOffset.z = copyRegion.dstOffset.z;
    vkCopyRegion->extent.width = static_cast<std::uint32_t>(copyRegion.size.x);
    vkCopyRegion->extent.height = static_cast<std::uint32_t>(copyRegion.size.y);
    vkCopyRegion->extent.depth = static_cast<std::uint32_t>(copyRegion.size.z);
}

// The buffer row length in texels Godot derives from a region's row pitch.
std::vector<VkBufferImageCopy> BufferTextureCopyRegionsToVk(DataFormat format,
                                                            std::span<const BufferTextureCopyRegion> regions) {
    const std::uint32_t pixelSize = FormatPixelSize(format);
    const std::uint32_t blockSize = FormatBlockByteSize(format);
    std::uint32_t blockW = 0;
    std::uint32_t blockH = 0;
    FormatBlockDimensions(format, blockW, blockH);

    std::vector<VkBufferImageCopy> vkCopyRegions(regions.size());
    for (std::uint32_t i = 0; i < regions.size(); i++) {
        BufferTextureCopyRegionToVk(regions[i],
                                    static_cast<std::uint32_t>(regions[i].rowPitch * blockW / (pixelSize * blockSize)),
                                    &vkCopyRegions[i]);
    }
    return vkCopyRegions;
}
} // namespace

void VulkanDriver::CommandClearBuffer(DriverCommandBufferId commandBufferId, DriverBufferId buffer,
                                      std::uint64_t offset, std::uint64_t size) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(buffer.id);
    vkCmdFillBuffer(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, offset, size, kFillWithZero);
}

void VulkanDriver::CommandCopyBuffer(DriverCommandBufferId commandBufferId, DriverBufferId srcBuffer,
                                     DriverBufferId dstBuffer, std::span<const BufferCopyRegion> regions) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *srcBufInfo = As<const BufferInfo>(srcBuffer.id);
    const BufferInfo *dstBufInfo = As<const BufferInfo>(dstBuffer.id);
    vkCmdCopyBuffer(commandBuffer->vkCommandBuffer, srcBufInfo->vkBuffer, dstBufInfo->vkBuffer,
                    static_cast<std::uint32_t>(regions.size()), reinterpret_cast<const VkBufferCopy *>(regions.data()));
}

void VulkanDriver::CommandCopyTexture(DriverCommandBufferId commandBufferId, DriverTextureId srcTexture,
                                      TextureLayout srcTextureLayout, DriverTextureId dstTexture,
                                      TextureLayout dstTextureLayout, std::span<const TextureCopyRegion> regions) {
    std::vector<VkImageCopy> vkCopyRegions(regions.size());
    for (std::uint32_t i = 0; i < regions.size(); i++) {
        TextureCopyRegionToVk(regions[i], &vkCopyRegions[i]);
    }

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *srcTexInfo = As<const TextureInfo>(srcTexture.id);
    const TextureInfo *dstTexInfo = As<const TextureInfo>(dstTexture.id);

    if (srcTexInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT srcTexture must not be used in CommandCopyTexture.");
    }
    if (dstTexInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT dstTexture must not be used in CommandCopyTexture.");
    }

    vkCmdCopyImage(commandBuffer->vkCommandBuffer, srcTexInfo->vkViewCreateInfo.image, RdToVkLayout(srcTextureLayout),
                   dstTexInfo->vkViewCreateInfo.image, RdToVkLayout(dstTextureLayout),
                   static_cast<std::uint32_t>(regions.size()), PtrOrNull(vkCopyRegions));
}

void VulkanDriver::CommandResolveTexture(DriverCommandBufferId commandBufferId, DriverTextureId srcTexture,
                                         TextureLayout srcTextureLayout, std::uint32_t srcLayer,
                                         std::uint32_t srcMipmap, DriverTextureId dstTexture,
                                         TextureLayout dstTextureLayout, std::uint32_t dstLayer,
                                         std::uint32_t dstMipmap) {
    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *srcTexInfo = As<const TextureInfo>(srcTexture.id);
    const TextureInfo *dstTexInfo = As<const TextureInfo>(dstTexture.id);

    VkImageResolve vkResolve = {};
    vkResolve.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vkResolve.srcSubresource.mipLevel = srcMipmap;
    vkResolve.srcSubresource.baseArrayLayer = srcLayer;
    vkResolve.srcSubresource.layerCount = kOneLayer;
    vkResolve.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vkResolve.dstSubresource.mipLevel = dstMipmap;
    vkResolve.dstSubresource.baseArrayLayer = dstLayer;
    vkResolve.dstSubresource.layerCount = kOneLayer;
    vkResolve.extent.width = std::max(kSmallestExtent, srcTexInfo->vkCreateInfo.extent.width >> srcMipmap);
    vkResolve.extent.height = std::max(kSmallestExtent, srcTexInfo->vkCreateInfo.extent.height >> srcMipmap);
    vkResolve.extent.depth = std::max(kSmallestExtent, srcTexInfo->vkCreateInfo.extent.depth >> srcMipmap);

    if (srcTexInfo->transient) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT srcTexture must not be used in "
                        "CommandResolveTexture. Use a resolve store action pass instead.");
    }
    if (dstTexInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT dstTexture must not be used in CommandResolveTexture.");
    }

    vkCmdResolveImage(commandBuffer->vkCommandBuffer, srcTexInfo->vkViewCreateInfo.image,
                      RdToVkLayout(srcTextureLayout), dstTexInfo->vkViewCreateInfo.image,
                      RdToVkLayout(dstTextureLayout), kOneRegion, &vkResolve);
}

void VulkanDriver::CommandClearColorTexture(DriverCommandBufferId commandBufferId, DriverTextureId texture,
                                            TextureLayout textureLayout, const ClearColor &color,
                                            const TextureSubresourceRange &subresources) {
    VkClearColorValue vkColor = {};
    static_assert(sizeof(ClearColor) == sizeof(VkClearColorValue::float32));
    std::memcpy(&vkColor.float32, &color, sizeof(VkClearColorValue::float32));

    VkImageSubresourceRange vkSubresources = {};
    TextureSubresourceRangeToVk(subresources, &vkSubresources);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used in "
                        "CommandClearColorTexture. Use a clear store action pass instead.");
    }
    vkCmdClearColorImage(commandBuffer->vkCommandBuffer, texInfo->vkViewCreateInfo.image, RdToVkLayout(textureLayout),
                         &vkColor, kOneSubresourceRange, &vkSubresources);
}

void VulkanDriver::CommandClearDepthStencilTexture(DriverCommandBufferId commandBufferId, DriverTextureId texture,
                                                   TextureLayout textureLayout, float depth, std::uint8_t stencil,
                                                   const TextureSubresourceRange &subresources) {
    VkClearDepthStencilValue vkDepthStencil = {};
    vkDepthStencil.depth = depth;
    vkDepthStencil.stencil = stencil;

    VkImageSubresourceRange vkSubresources = {};
    TextureSubresourceRangeToVk(subresources, &vkSubresources);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const TextureInfo *texInfo = As<const TextureInfo>(texture.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT texture must not be used in "
                        "CommandClearDepthStencilTexture. Use a clear store action pass instead.");
    }
    vkCmdClearDepthStencilImage(commandBuffer->vkCommandBuffer, texInfo->vkViewCreateInfo.image,
                                RdToVkLayout(textureLayout), &vkDepthStencil, kOneSubresourceRange, &vkSubresources);
}

void VulkanDriver::CommandCopyBufferToTexture(DriverCommandBufferId commandBufferId, DriverBufferId srcBuffer,
                                              DriverTextureId dstTexture, TextureLayout dstTextureLayout,
                                              std::span<const BufferTextureCopyRegion> regions) {
    const TextureInfo *texInfo = As<const TextureInfo>(dstTexture.id);

    if (texInfo->isSubsampled) {
        // Subsampled images can't be copied into, only used as attachments to a framebuffer.
        return;
    }

    const std::vector<VkBufferImageCopy> vkCopyRegions = BufferTextureCopyRegionsToVk(texInfo->rdFormat, regions);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(srcBuffer.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT dstTexture must not be used in CommandCopyBufferToTexture.");
    }
    vkCmdCopyBufferToImage(commandBuffer->vkCommandBuffer, bufInfo->vkBuffer, texInfo->vkViewCreateInfo.image,
                           RdToVkLayout(dstTextureLayout), static_cast<std::uint32_t>(regions.size()),
                           PtrOrNull(vkCopyRegions));
}

void VulkanDriver::CommandCopyTextureToBuffer(DriverCommandBufferId commandBufferId, DriverTextureId srcTexture,
                                              TextureLayout srcTextureLayout, DriverBufferId dstBuffer,
                                              std::span<const BufferTextureCopyRegion> regions) {
    const TextureInfo *texInfo = As<const TextureInfo>(srcTexture.id);

    const std::vector<VkBufferImageCopy> vkCopyRegions = BufferTextureCopyRegionsToVk(texInfo->rdFormat, regions);

    const CommandBufferInfo *commandBuffer = As<const CommandBufferInfo>(commandBufferId.id);
    const BufferInfo *bufInfo = As<const BufferInfo>(dstBuffer.id);
    if (texInfo->transient) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: TEXTURE_USAGE_TRANSIENT_BIT srcTexture must not be used in CommandCopyTextureToBuffer.");
    }
    vkCmdCopyImageToBuffer(commandBuffer->vkCommandBuffer, texInfo->vkViewCreateInfo.image,
                           RdToVkLayout(srcTextureLayout), bufInfo->vkBuffer,
                           static_cast<std::uint32_t>(regions.size()), PtrOrNull(vkCopyRegions));
}
