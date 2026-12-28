#pragma once
/**************************************************************************/
/*  rendering_device_driver_vulkan.h                                      */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_device_driver_vulkan.h; rewritten in Runic types.

// Godot's RenderingDeviceDriverVulkan: every DeviceDriver call in Vulkan, on the device a VulkanContext opens.
// Memory goes through the Vulkan Memory Allocator; SPIR-V passes through re-spirv when specialization constants are
// given. Vulkan functions are the global ones volk loaded for the instance (Godot's volk build).

#include "Device/DeviceDriver.hpp"
#include "Drivers/Vulkan/VulkanContext.hpp"
#include "Drivers/Vulkan/VulkanShaderContainer.hpp"

#include <volk.h>

#include <re-spirv.h>
#include <vk_mem_alloc.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

class VulkanDriver final : public DeviceDriver {
    /*****************/
    /**** GENERIC ****/
    /*****************/

    struct CommandQueue;
    struct SwapChain;
    struct CommandBufferInfo;
    struct RenderPassInfo;
    struct Framebuffer;

    struct Queue {
        VkQueue queue = VK_NULL_HANDLE;
        std::uint32_t virtualCount = 0;
        std::mutex submitMutex;
    };

    struct SubgroupCapabilities {
        std::uint32_t size = 0;
        std::uint32_t minSize = 0;
        std::uint32_t maxSize = 0;
        VkShaderStageFlags supportedStages = 0;
        VkSubgroupFeatureFlags supportedOperations = 0;
        VkBool32 quadOperationsInAllStages = VK_FALSE;
        bool sizeControlIsSupported = false;

        std::uint32_t SupportedStagesFlagsRd() const;
        std::string SupportedStagesDesc() const;
        std::uint32_t SupportedOperationsFlagsRd() const;
        std::string SupportedOperationsDesc() const;
    };

    struct ShaderCapabilities {
        bool shaderFloat16IsSupported = false;
        bool shaderInt8IsSupported = false;
    };

    struct StorageBufferCapabilities {
        bool storageBuffer16BitAccessIsSupported = false;
        bool uniformAndStorageBuffer16BitAccessIsSupported = false;
        bool storagePushConstant16IsSupported = false;
        bool storageInputOutput16 = false;
    };

    struct AccelerationStructureCapabilities {
        bool accelerationStructureSupport = false;
        std::uint32_t minAccelerationStructureScratchOffsetAlignment = 0;
    };

    struct RaytracingCapabilities {
        bool raytracingPipelineSupport = false;
        std::uint32_t shaderGroupHandleSize = 0;
        std::uint32_t shaderGroupHandleAlignment = 0;
        std::uint32_t shaderGroupHandleSizeAligned = 0;
        std::uint32_t shaderGroupBaseAlignment = 0;
        bool validation = false;
    };

    struct DeviceFunctions {
        PFN_vkCreateSwapchainKHR CreateSwapchainKHR = nullptr;
        PFN_vkDestroySwapchainKHR DestroySwapchainKHR = nullptr;
        PFN_vkGetSwapchainImagesKHR GetSwapchainImagesKHR = nullptr;
        PFN_vkAcquireNextImageKHR AcquireNextImageKHR = nullptr;
        PFN_vkQueuePresentKHR QueuePresentKHR = nullptr;
        PFN_vkCreateRenderPass2KHR CreateRenderPass2KHR = nullptr;
        PFN_vkCmdEndRenderPass2KHR EndRenderPass2KHR = nullptr;

        // Debug marker extensions.
        PFN_vkCmdDebugMarkerBeginEXT CmdDebugMarkerBeginEXT = nullptr;
        PFN_vkCmdDebugMarkerEndEXT CmdDebugMarkerEndEXT = nullptr;
        PFN_vkCmdDebugMarkerInsertEXT CmdDebugMarkerInsertEXT = nullptr;
        PFN_vkDebugMarkerSetObjectNameEXT DebugMarkerSetObjectNameEXT = nullptr;

        // Debug device fault.
        PFN_vkGetDeviceFaultInfoEXT GetDeviceFaultInfoEXT = nullptr;

        // Raytracing extensions.
        PFN_vkCreateAccelerationStructureKHR CreateAccelerationStructureKHR = nullptr;
        PFN_vkDestroyAccelerationStructureKHR DestroyAccelerationStructureKHR = nullptr;
        PFN_vkGetAccelerationStructureBuildSizesKHR GetAccelerationStructureBuildSizesKHR = nullptr;
        PFN_vkCmdBuildAccelerationStructuresKHR CmdBuildAccelerationStructuresKHR = nullptr;
        PFN_vkCreateRayTracingPipelinesKHR CreateRaytracingPipelinesKHR = nullptr;
        PFN_vkGetRayTracingShaderGroupHandlesKHR GetRayTracingShaderGroupHandlesKHR = nullptr;
        PFN_vkCmdTraceRaysKHR CmdTraceRaysKHR = nullptr;
    };
    // Debug marker extensions.
    VkDebugReportObjectTypeEXT ConvertToDebugReportObjectType(VkObjectType objectType);

    VkDevice m_VkDevice = VK_NULL_HANDLE;
    VulkanContext *m_ContextDriver = nullptr;
    ContextDriver::Device m_ContextDevice = {};
    std::uint32_t m_FrameCount = 1;
    VkPhysicalDevice m_PhysicalDevice = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties m_PhysicalDeviceProperties = {};
    VkPhysicalDeviceFeatures m_PhysicalDeviceFeatures = {};
    VkPhysicalDeviceFeatures m_RequestedDeviceFeatures = {};
    // Godot's HashMap keeps the order extensions were requested in; so does this list.
    std::vector<std::pair<std::string, bool>> m_RequestedDeviceExtensions;
    std::unordered_set<std::string> m_EnabledDeviceExtensionNames;
    std::vector<std::vector<Queue>> m_QueueFamilies;
    std::vector<VkQueueFamilyProperties> m_QueueFamilyProperties;
    DriverCapabilities m_DeviceCapabilities;
    SubgroupCapabilities m_SubgroupCapabilities;
    MultiviewCapabilities m_MultiviewCapabilities;
    FragmentShadingRateCapabilities m_FsrCapabilities;
    FragmentDensityMapCapabilities m_FdmCapabilities;
    ShaderCapabilities m_ShaderCapabilities;
    StorageBufferCapabilities m_StorageBufferCapabilities;
    VulkanShaderContainerFormat m_ShaderContainerFormat;
    bool m_BufferDeviceAddressSupport = false;
    bool m_VulkanMemoryModelSupport = false;
    bool m_VulkanMemoryModelDeviceScopeSupport = false;
    AccelerationStructureCapabilities m_AccelerationStructureCapabilities;
    bool m_RayQuerySupport = false;
    RaytracingCapabilities m_RaytracingCapabilities;
    bool m_PipelineCacheControlSupport = false;
    bool m_DeviceFaultSupport = false;
    bool m_FramebufferDepthResolve = false;
    bool m_DeviceMemoryReportSupport = false;
    bool m_DeviceLocalHostVisibleHostCoherentMemorySupport = false;
    DeviceFunctions m_DeviceFunctions;

    struct PendingFlushes {
        std::vector<VmaAllocation> allocations;
        std::vector<VkDeviceSize> offsets;
        std::vector<VkDeviceSize> sizes;
    };

    PendingFlushes m_PendingFlushes;

    // Godot's PipelineStatistics: the file kRecordPipelineStatistics writes, one line per pipeline stage.
    struct PipelineStatistics {
        std::ofstream fileAccess;
        std::mutex fileAccessMutex;
    };

    PipelineStatistics m_PipelineStatistics;
    DriverWorkarounds m_DriverWorkarounds;
    // Non-null enables Godot's PowerVR Rogue workaround: shader modules and pipelines are created one at a time.
    std::unique_ptr<std::mutex> m_PowervrRogueShaderCrashWorkaroundMutex;

    void RegisterRequestedDeviceExtension(const std::string &extensionName, bool required);
    bool DeviceExtensionRequested(const std::string &extensionName) const;
    bool DeviceExtensionEnabled(const char *extensionName) const;
    Core::Result<void> InitializeDeviceExtensions();
    void CheckDriverWorkarounds(const VkPhysicalDeviceProperties &deviceProperties,
                                const VkPhysicalDeviceDriverPropertiesKHR *driverProperties);
    void GetDeviceProperties();
    Core::Result<void> CheckDeviceFeatures();
    Core::Result<void> CheckDeviceCapabilities();
    void ChooseVrsCapabilities();
    Core::Result<void> AddQueueCreateInfo(std::vector<VkDeviceQueueCreateInfo> &queueCreateInfo);
    Core::Result<void> InitializeDevice(const std::vector<VkDeviceQueueCreateInfo> &queueCreateInfo);
    Core::Result<void> InitializeAllocator();
    Core::Result<void> InitializePipelineCache();
    VkResult CreateRenderPass(VkDevice device, const VkRenderPassCreateInfo2 *createInfo,
                              const VkAllocationCallbacks *allocator, VkRenderPass *renderPass);
    bool ReleaseImageSemaphore(CommandQueue *commandQueue, std::uint32_t semaphoreIndex, bool releaseOnSwapChain);
    bool RecreateImageSemaphore(CommandQueue *commandQueue, std::uint32_t semaphoreIndex, bool releaseOnSwapChain);
    void SetObjectNameInternal(VkObjectType objectType, std::uint64_t objectHandle, std::string_view objectName);

  public:
    Core::Result<void> Initialize(std::uint32_t deviceIndex, std::uint32_t frameCount) override final;

  private:
    /****************/
    /**** MEMORY ****/
    /****************/

    VmaAllocator m_Allocator = nullptr;
    std::unordered_map<std::uint32_t, VmaPool> m_SmallAllocsPools;

    VmaPool FindOrCreateSmallAllocsPool(std::uint32_t memTypeIndex);

    // A circular buffer of the breadcrumbs (Godot keeps it in debug and dev builds; Runic always does).
    DriverBufferId m_BreadcrumbBuffer;
    std::uint32_t m_BreadcrumbOffset = 0u;
    std::uint32_t m_BreadcrumbId = 0u;

  public:
    /*****************/
    /**** BUFFERS ****/
    /*****************/
    static constexpr std::uint64_t kNoAllocationSize = UINT64_MAX;
    static constexpr std::uint32_t kNotDynamic = UINT32_MAX;

    struct BufferInfo {
        VkBuffer vkBuffer = VK_NULL_HANDLE;
        struct {
            VmaAllocation handle = nullptr;
            std::uint64_t size = kNoAllocationSize;
        } allocation;
        std::uint64_t size = 0;
        VkBufferView vkView = VK_NULL_HANDLE; // For texel buffers.
        // If dynamic buffer, then its range is [0; VulkanDriver::m_FrameCount), else it's kNotDynamic.
        std::uint32_t frameIdx = kNotDynamic;

        bool IsDynamic() const { return frameIdx != kNotDynamic; }
    };

    struct BufferDynamicInfo : BufferInfo {
        std::uint8_t *persistentPtr = nullptr;
        // For tracking that a persistent buffer isn't mapped twice in the same frame (Godot: debug builds).
        std::uint64_t lastFrameMapped = 0;
    };

    /*****************/
    /**** TEXTURE ****/
    /*****************/

    struct TextureInfo {
        VkImage vkImage = VK_NULL_HANDLE;
        VkImageView vkView = VK_NULL_HANDLE;
        DataFormat rdFormat = DataFormat::Undefined;
        VkImageCreateInfo vkCreateInfo = {};
        VkImageViewCreateInfo vkViewCreateInfo = {};
        struct {
            VmaAllocation handle = nullptr;
            VmaAllocationInfo info = {};
        } allocation; // All 0/null if just a view.
        bool isSubsampled = false;
        // Godot keeps these two in debug builds; Runic always does.
        bool createdFromExtension = false;
        bool transient = false;
    };

  private:
    VkSampleCountFlagBits EnsureSupportedSampleCount(TextureSamples requestedSampleCount);

    /**********************/
    /**** VERTEX ARRAY ****/
    /**********************/

    struct VertexFormatInfo {
        std::vector<VkVertexInputBindingDescription> vkBindings;
        std::vector<VkVertexInputAttributeDescription> vkAttributes;
        VkPipelineVertexInputStateCreateInfo vkCreateInfo = {};
    };

    /****************/
    /**** FENCES ****/
    /****************/

    struct Fence {
        VkFence vkFence = VK_NULL_HANDLE;
        CommandQueue *queueSignaledFrom = nullptr;
    };

    /******************/
    /**** COMMANDS ****/
    /******************/

    // ----- QUEUE -----

    struct CommandQueue {
        std::vector<VkSemaphore> imageSemaphores;
        std::vector<SwapChain *> imageSemaphoresSwapChains;
        std::vector<std::uint32_t> pendingSemaphoresForExecute;
        std::vector<std::uint32_t> pendingSemaphoresForFence;
        std::vector<std::uint32_t> freeImageSemaphores;
        std::vector<std::pair<Fence *, std::uint32_t>> imageSemaphoresForFences;
        std::uint32_t queueFamily = 0;
        std::uint32_t queueIndex = 0;
    };

    // ----- POOL -----

    struct CommandPool {
        VkCommandPool vkCommandPool = VK_NULL_HANDLE;
        CommandBufferType bufferType = CommandBufferType::Primary;
        std::vector<CommandBufferInfo *> commandBuffersCreated;
    };

    // ----- BUFFER -----

    struct CommandBufferInfo {
        VkCommandBuffer vkCommandBuffer = VK_NULL_HANDLE;
        Framebuffer *activeFramebuffer = nullptr;
        RenderPassInfo *activeRenderPass = nullptr;
    };

    /********************/
    /**** SWAP CHAIN ****/
    /********************/

    struct SwapChain {
        VkSwapchainKHR vkSwapchain = VK_NULL_HANDLE;
        SurfaceId surface = SurfaceId();
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        ColorSpace rddColorSpace = ColorSpace::Rec709NonlinearSrgb;
        std::vector<VkImage> images;
        std::vector<VkImageView> imageViews;
        std::vector<VkSemaphore> presentSemaphores;
        std::vector<DriverFramebufferId> framebuffers;
        std::vector<CommandQueue *> commandQueuesAcquired;
        std::vector<std::uint32_t> commandQueuesAcquiredSemaphores;
        DriverRenderPassId renderPass;
        int preTransformRotationDegrees = 0;
        std::uint32_t imageIndex = 0;
    };

    bool DetermineSwapChainFormat(SurfaceId surface, VkFormat &format, VkColorSpaceKHR &colorSpace,
                                  ColorSpace &rddColorSpace);
    void SwapChainRelease(SwapChain *swapChain);

    /*********************/
    /**** FRAMEBUFFER ****/
    /*********************/

    struct Framebuffer {
        VkFramebuffer vkFramebuffer = VK_NULL_HANDLE;

        // Only filled in if the framebuffer uses a fragment density map with offsets. Unused otherwise.
        std::uint32_t fragmentDensityMapOffsetsLayers = 0;

        // Only filled in by a framebuffer created by a swap chain. Unused otherwise.
        VkImage swapChainImage = VK_NULL_HANDLE;
        VkImageSubresourceRange swapChainImageSubresourceRange = {};
        bool swapChainAcquired = false;
    };

    /****************/
    /**** SHADER ****/
    /****************/

    struct ShaderInfo {
        std::string name;
        VkShaderStageFlags vkPushConstantStages = 0;
        std::vector<VkPipelineShaderStageCreateInfo> vkStagesCreateInfo;
        std::vector<VkDescriptorSetLayout> vkDescriptorSetLayouts;
        std::vector<respv::Shader> respvStageShaders;
        std::vector<std::vector<std::uint8_t>> spirvStageBytes;
        std::vector<std::uint64_t> originalStageSize;
        VkPipelineLayout vkPipelineLayout = VK_NULL_HANDLE;
    };

    /*********************/
    /**** UNIFORM SET ****/
    /*********************/

    // Descriptor sets require allocation from a pool.
    // The documentation on how to use pools properly
    // is scarce, and the documentation is strange.
    //
    // Basically, you can mix and match pools as you
    // like, but you'll run into fragmentation issues.
    // Because of this, the recommended approach is to
    // create a pool for every descriptor set type, as
    // this prevents fragmentation.
    //
    // This is implemented here as a having a list of
    // pools (each can contain up to 64 sets) for each
    // set layout. The amount of sets for each type
    // is used as the key.

    static constexpr std::uint32_t kMaxUniformPoolElement = 65535;

    struct DescriptorSetPoolKey {
        std::uint16_t uniformType[kUniformTypeCount] = {};

        bool operator<(const DescriptorSetPoolKey &other) const {
            return std::memcmp(uniformType, other.uniformType, sizeof(uniformType)) < 0;
        }
    };

    using DescriptorSetPools = std::map<DescriptorSetPoolKey, std::unordered_map<VkDescriptorPool, std::uint32_t>>;
    DescriptorSetPools m_DescriptorSetPools;
    std::uint32_t m_MaxDescriptorSetsPerPool = 0;

    std::unordered_map<int, DescriptorSetPools> m_LinearDescriptorSetPools;
    bool m_LinearDescriptorPoolsEnabled = true;
    VkDescriptorPool DescriptorSetPoolCreate(const DescriptorSetPoolKey &key, bool linearPool);
    void DescriptorSetPoolUnreference(DescriptorSetPools::iterator poolSetsIt, VkDescriptorPool vkDescriptorPool,
                                      int linearPoolIndex);

    // Global flag to toggle usage of immutable sampler when creating pipeline layouts.
    // It cannot change after creating the PSOs, since we need to skipping samplers when creating uniform sets.
    bool m_ImmutableSamplersEnabled = true;

    struct UniformSetInfo {
        VkDescriptorSet vkDescriptorSet = VK_NULL_HANDLE;
        VkDescriptorPool vkDescriptorPool = VK_NULL_HANDLE;
        VkDescriptorPool vkLinearDescriptorPool = VK_NULL_HANDLE;
        DescriptorSetPools::iterator poolSetsIt;
        std::vector<const BufferInfo *> dynamicBuffers;
    };

    bool m_Adreno5xxEmptyDescriptorSetLayoutWorkaround = false;

    /******************/
    /**** PIPELINE ****/
    /******************/

    struct PipelineCacheHeader {
        std::uint32_t magic = 0;
        std::uint32_t dataSize = 0;
        std::uint64_t dataHash = 0;
        std::uint32_t vendorId = 0;
        std::uint32_t deviceId = 0;
        std::uint32_t driverVersion = 0;
        std::uint8_t uuid[VK_UUID_SIZE] = {};
        std::uint8_t driverAbi = 0;
    };

    struct PipelineCache {
        std::string filePath;
        std::size_t currentSize = 0;
        std::vector<std::uint8_t> buffer; // Header then data.
        VkPipelineCache vkCache = VK_NULL_HANDLE;
    };

    static int s_CachingInstanceCount;
    PipelineCache m_PipelinesCache;
    std::string m_PipelineCacheId;
    mutable std::unordered_map<std::uint64_t, bool> m_HasCompAlpha;

    /*******************/
    /**** RENDERING ****/
    /*******************/

    // ----- SUBPASS -----

    struct RenderPassInfo {
        VkRenderPass vkRenderPass = VK_NULL_HANDLE;
        bool usesFragmentDensityMap = false;
    };

    /********************/
    /**** RAYTRACING ****/
    /********************/

    // ----- ACCELERATION STRUCTURE -----

    struct AccelerationStructureInfo {
        VkAccelerationStructureKHR vkAccelerationStructure = VK_NULL_HANDLE;
        // Buffer used for the structure
        DriverBufferId buffer;

        // Alignment of the scratch buffer for building the structure
        std::uint32_t scratchAlignment = 0;
        // Size of the scratch buffer for building the structure
        std::uint32_t scratchSize = 0;

        // Required for building
        std::vector<VkAccelerationStructureGeometryKHR> geometries;
        VkAccelerationStructureBuildGeometryInfoKHR buildInfo = {};
        std::vector<VkAccelerationStructureBuildRangeInfoKHR> rangeInfos;
    };

    void AccelerationStructureCreateInternal(VkAccelerationStructureTypeKHR type,
                                             VkAccelerationStructureBuildSizesInfoKHR sizeInfo,
                                             AccelerationStructureInfo *accelInfo);
    VkStridedDeviceAddressRegionKHR SbtToVkStridedDeviceAddressRegion(const ShaderBindingTable &sbt);

  public:
    /****************/
    /**** DEBUG *****/
    /****************/
    void PrintLostDeviceInfo();
    void OnDeviceLost() const;
    static std::string GetVulkanResult(VkResult err);

    // Every DeviceDriver call, in the interface's order.
    DriverBufferId BufferCreate(std::uint64_t size, DriverBufferUsage usage, MemoryAllocationType allocationType,
                                std::uint64_t framesDrawn) override final;
    bool BufferSetTexelFormat(DriverBufferId buffer, DataFormat format) override final;
    void BufferFree(DriverBufferId buffer) override final;
    std::uint64_t BufferGetAllocationSize(DriverBufferId buffer) override final;
    std::uint8_t *BufferMap(DriverBufferId buffer) override final;
    void BufferUnmap(DriverBufferId buffer) override final;
    std::uint8_t *BufferPersistentMapAdvance(DriverBufferId buffer, std::uint64_t framesDrawn) override final;
    std::uint64_t BufferGetDynamicOffsets(std::span<const DriverBufferId> buffers) override final;
    void BufferFlush(DriverBufferId) override final;
    std::uint64_t BufferGetDeviceAddress(DriverBufferId buffer) override final;
    DriverTextureId TextureCreate(const TextureFormat &format, const TextureView &view) override final;
    TextureSamples TextureGetNearestSupportedSamples(const TextureFormat &format) override final;
    DriverTextureId TextureCreateFromExtension(std::uint64_t nativeTexture, TextureType type, DataFormat format,
                                               std::uint32_t arrayLayers, bool depthStencil,
                                               std::uint32_t mipmaps) override final;
    DriverTextureId TextureCreateShared(DriverTextureId originalTexture, const TextureView &view) override final;
    DriverTextureId TextureCreateSharedFromSlice(DriverTextureId originalTexture, const TextureView &view,
                                                 TextureSliceType sliceType, std::uint32_t layer, std::uint32_t layers,
                                                 std::uint32_t mipmap, std::uint32_t mipmaps) override final;
    void TextureFree(DriverTextureId texture) override final;
    std::uint64_t TextureGetAllocationSize(DriverTextureId texture) override final;
    void TextureGetCopyableLayout(DriverTextureId texture, const TextureSubresource &subresource,
                                  TextureCopyableLayout *layout) override final;
    std::vector<std::uint8_t> TextureGetData(DriverTextureId texture, std::uint32_t layer) override final;
    TextureUsage TextureGetUsagesSupportedByFormat(DataFormat format, bool cpuReadable) override final;
    bool TextureCanMakeSharedWithFormat(DriverTextureId texture, DataFormat format,
                                        bool &rawReinterpretation) override final;
    DriverSamplerId SamplerCreate(const SamplerState &state) override final;
    void SamplerFree(DriverSamplerId sampler) override final;
    bool SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter filter) override final;
    DriverVertexFormatId VertexFormatCreate(std::span<const VertexAttribute> vertexAttribs,
                                            const VertexAttributeBindingsMap &vertexBindings) override final;
    void VertexFormatFree(DriverVertexFormatId vertexFormat) override final;
    void
    CommandPipelineBarrier(DriverCommandBufferId commandBuffer, PipelineStages srcStages, PipelineStages dstStages,
                           std::span<const MemoryAccessBarrier> memoryBarriers,
                           std::span<const BufferBarrier> bufferBarriers,
                           std::span<const TextureBarrier> textureBarriers,
                           std::span<const AccelerationStructureBarrier> accelerationStructureBarriers) override final;
    DriverFenceId FenceCreate() override final;
    Core::Result<void> FenceWait(DriverFenceId fence) override final;
    void FenceFree(DriverFenceId fence) override final;
    DriverSemaphoreId SemaphoreCreate() override final;
    void SemaphoreFree(DriverSemaphoreId semaphore) override final;
    DriverCommandQueueFamilyId CommandQueueFamilyGet(CommandQueueFamilyBits commandQueueFamilyBits,
                                                     SurfaceId surface = {}) override final;
    DriverCommandQueueId CommandQueueCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                            bool identifyAsMainQueue = false) override final;
    Core::Result<void> CommandQueueExecuteAndPresent(DriverCommandQueueId commandQueue,
                                                     std::span<const DriverSemaphoreId> waitSemaphores,
                                                     std::span<const DriverCommandBufferId> commandBuffers,
                                                     std::span<const DriverSemaphoreId> commandSemaphores,
                                                     DriverFenceId commandFence,
                                                     std::span<const DriverSwapChainId> swapChains) override final;
    void CommandQueueFree(DriverCommandQueueId commandQueue) override final;
    DriverCommandPoolId CommandPoolCreate(DriverCommandQueueFamilyId commandQueueFamily,
                                          CommandBufferType commandBufferType) override final;
    bool CommandPoolReset(DriverCommandPoolId commandPool) override final;
    void CommandPoolFree(DriverCommandPoolId commandPool) override final;
    DriverCommandBufferId CommandBufferCreate(DriverCommandPoolId commandPool) override final;
    bool CommandBufferBegin(DriverCommandBufferId commandBuffer) override final;
    bool CommandBufferBeginSecondary(DriverCommandBufferId commandBuffer, DriverRenderPassId renderPass,
                                     std::uint32_t subpass, DriverFramebufferId framebuffer) override final;
    void CommandBufferEnd(DriverCommandBufferId commandBuffer) override final;
    void CommandBufferExecuteSecondary(DriverCommandBufferId commandBuffer,
                                       std::span<const DriverCommandBufferId> secondaryCommandBuffers) override final;
    DriverSwapChainId SwapChainCreate(SurfaceId surface) override final;
    Core::Result<void> SwapChainResize(DriverCommandQueueId commandQueue, DriverSwapChainId swapChain,
                                       std::uint32_t desiredFramebufferCount) override final;
    DriverFramebufferId SwapChainAcquireFramebuffer(DriverCommandQueueId commandQueue, DriverSwapChainId swapChain,
                                                    bool &resizeRequired) override final;
    DriverRenderPassId SwapChainGetRenderPass(DriverSwapChainId swapChain) override final;
    int SwapChainGetPreRotationDegrees(DriverSwapChainId) override final;
    DataFormat SwapChainGetFormat(DriverSwapChainId swapChain) override final;
    ColorSpace SwapChainGetColorSpace(DriverSwapChainId swapChain) override final;
    bool SwapChainGetHdrOutputSupported(DriverSwapChainId swapChain) override final;
    void SwapChainSetMaxFps(DriverSwapChainId, int) override final;
    void SwapChainFree(DriverSwapChainId swapChain) override final;
    DriverFramebufferId FramebufferCreate(DriverRenderPassId renderPass, std::span<const DriverTextureId> attachments,
                                          std::uint32_t width, std::uint32_t height) override final;
    void FramebufferFree(DriverFramebufferId framebuffer) override final;
    DriverShaderId ShaderCreateFromContainer(const ShaderContainer &shaderContainer,
                                             std::span<const ImmutableSampler> immutableSamplers) override final;
    void ShaderFree(DriverShaderId shader) override final;
    void ShaderDestroyModules(DriverShaderId shader) override final;
    DriverUniformSetId UniformSetCreate(std::span<const BoundUniform> uniforms, DriverShaderId shader,
                                        std::uint32_t setIndex, int linearPoolIndex) override final;
    void LinearUniformSetPoolsReset(int) override final;
    void UniformSetFree(DriverUniformSetId uniformSet) override final;
    bool UniformSetsHaveLinearPools() const override final;
    std::uint32_t UniformSetsGetDynamicOffsets(std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                               std::uint32_t firstSetIndex,
                                               std::uint32_t setCount) const override final;
    void CommandUniformSetPrepareForUse(DriverCommandBufferId commandBuffer, DriverUniformSetId uniformSet,
                                        DriverShaderId shader, std::uint32_t setIndex) override final;
    void CommandClearBuffer(DriverCommandBufferId commandBuffer, DriverBufferId buffer, std::uint64_t offset,
                            std::uint64_t size) override final;
    void CommandCopyBuffer(DriverCommandBufferId commandBuffer, DriverBufferId srcBuffer, DriverBufferId dstBuffer,
                           std::span<const BufferCopyRegion> regions) override final;
    void CommandCopyTexture(DriverCommandBufferId commandBuffer, DriverTextureId srcTexture,
                            TextureLayout srcTextureLayout, DriverTextureId dstTexture, TextureLayout dstTextureLayout,
                            std::span<const TextureCopyRegion> regions) override final;
    void CommandResolveTexture(DriverCommandBufferId commandBuffer, DriverTextureId srcTexture,
                               TextureLayout srcTextureLayout, std::uint32_t srcLayer, std::uint32_t srcMipmap,
                               DriverTextureId dstTexture, TextureLayout dstTextureLayout, std::uint32_t dstLayer,
                               std::uint32_t dstMipmap) override final;
    void CommandClearColorTexture(DriverCommandBufferId commandBuffer, DriverTextureId texture,
                                  TextureLayout textureLayout, const ClearColor &color,
                                  const TextureSubresourceRange &subresources) override final;
    void CommandClearDepthStencilTexture(DriverCommandBufferId commandBuffer, DriverTextureId texture,
                                         TextureLayout textureLayout, float depth, std::uint8_t stencil,
                                         const TextureSubresourceRange &subresources) override final;
    void CommandCopyBufferToTexture(DriverCommandBufferId commandBuffer, DriverBufferId srcBuffer,
                                    DriverTextureId dstTexture, TextureLayout dstTextureLayout,
                                    std::span<const BufferTextureCopyRegion> regions) override final;
    void CommandCopyTextureToBuffer(DriverCommandBufferId commandBuffer, DriverTextureId srcTexture,
                                    TextureLayout srcTextureLayout, DriverBufferId dstBuffer,
                                    std::span<const BufferTextureCopyRegion> regions) override final;
    void PipelineFree(DriverPipelineId pipeline) override final;
    void CommandBindPushConstants(DriverCommandBufferId commandBuffer, DriverShaderId shader, std::uint32_t firstIndex,
                                  std::span<const std::uint32_t> data) override final;
    bool PipelineCacheCreate(const std::vector<std::uint8_t> &data) override final;
    void PipelineCacheFree() override final;
    std::size_t PipelineCacheQuerySize() override final;
    std::vector<std::uint8_t> PipelineCacheSerialize() override final;
    DriverRenderPassId RenderPassCreate(std::span<const Attachment> attachments, std::span<const Subpass> subpasses,
                                        std::span<const SubpassDependency> subpassDependencies, std::uint32_t viewCount,
                                        AttachmentReference fragmentDensityMapAttachment) override final;
    void RenderPassFree(DriverRenderPassId renderPass) override final;
    void CommandBeginRenderPass(DriverCommandBufferId commandBuffer, DriverRenderPassId renderPass,
                                DriverFramebufferId framebuffer, CommandBufferType commandBufferType,
                                const Math::Rect2i &rect,
                                std::span<const RenderPassClearValue> clearValues) override final;
    void CommandEndRenderPass(DriverCommandBufferId commandBuffer) override final;
    void CommandNextRenderSubpass(DriverCommandBufferId commandBuffer,
                                  CommandBufferType commandBufferType) override final;
    void CommandRenderSetViewport(DriverCommandBufferId commandBuffer,
                                  std::span<const Math::Rect2i> viewports) override final;
    void CommandRenderSetScissor(DriverCommandBufferId commandBuffer,
                                 std::span<const Math::Rect2i> scissors) override final;
    void CommandRenderClearAttachments(DriverCommandBufferId commandBuffer,
                                       std::span<const AttachmentClear> attachmentClears,
                                       std::span<const Math::Rect2i> rects) override final;
    void CommandBindRenderPipeline(DriverCommandBufferId commandBuffer, DriverPipelineId pipeline) override final;
    void CommandBindRenderUniformSets(DriverCommandBufferId commandBuffer,
                                      std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                      std::uint32_t firstSetIndex, std::uint32_t setCount,
                                      std::uint32_t dynamicOffsets) override final;
    void CommandRenderDraw(DriverCommandBufferId commandBuffer, std::uint32_t vertexCount, std::uint32_t instanceCount,
                           std::uint32_t baseVertex, std::uint32_t firstInstance) override final;
    void CommandRenderDrawIndexed(DriverCommandBufferId commandBuffer, std::uint32_t indexCount,
                                  std::uint32_t instanceCount, std::uint32_t firstIndex, std::int32_t vertexOffset,
                                  std::uint32_t firstInstance) override final;
    void CommandRenderDrawIndexedIndirect(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                          std::uint64_t offset, std::uint32_t drawCount,
                                          std::uint32_t stride) override final;
    void CommandRenderDrawIndexedIndirectCount(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                               std::uint64_t offset, DriverBufferId countBuffer,
                                               std::uint64_t countBufferOffset, std::uint32_t maxDrawCount,
                                               std::uint32_t stride) override final;
    void CommandRenderDrawIndirect(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                   std::uint64_t offset, std::uint32_t drawCount, std::uint32_t stride) override final;
    void CommandRenderDrawIndirectCount(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                        std::uint64_t offset, DriverBufferId countBuffer,
                                        std::uint64_t countBufferOffset, std::uint32_t maxDrawCount,
                                        std::uint32_t stride) override final;
    void CommandRenderBindVertexBuffers(DriverCommandBufferId commandBuffer, std::uint32_t bindingCount,
                                        const DriverBufferId *buffers, const std::uint64_t *offsets,
                                        std::uint64_t dynamicOffsets) override final;
    void CommandRenderBindIndexBuffer(DriverCommandBufferId commandBuffer, DriverBufferId buffer, IndexFormat format,
                                      std::uint64_t offset) override final;
    void CommandRenderSetBlendConstants(DriverCommandBufferId commandBuffer,
                                        const ClearColor &constants) override final;
    void CommandRenderSetLineWidth(DriverCommandBufferId commandBuffer, float width) override final;
    DriverPipelineId
    RenderPipelineCreate(DriverShaderId shader, DriverVertexFormatId vertexFormat, PrimitiveTopology renderPrimitive,
                         PipelineRasterizationState rasterizationState, PipelineMultisampleState multisampleState,
                         PipelineDepthStencilState depthStencilState, PipelineColorBlendState blendState,
                         std::span<const std::int32_t> colorAttachments, PipelineDynamicState dynamicState,
                         DriverRenderPassId renderPass, std::uint32_t renderSubpass,
                         std::span<const PipelineSpecializationConstant> specializationConstants) override final;
    void CommandBindComputePipeline(DriverCommandBufferId commandBuffer, DriverPipelineId pipeline) override final;
    void CommandBindComputeUniformSets(DriverCommandBufferId commandBuffer,
                                       std::span<const DriverUniformSetId> uniformSets, DriverShaderId shader,
                                       std::uint32_t firstSetIndex, std::uint32_t setCount,
                                       std::uint32_t dynamicOffsets) override final;
    void CommandComputeDispatch(DriverCommandBufferId commandBuffer, std::uint32_t xGroups, std::uint32_t yGroups,
                                std::uint32_t zGroups) override final;
    void CommandComputeDispatchIndirect(DriverCommandBufferId commandBuffer, DriverBufferId indirectBuffer,
                                        std::uint64_t offset) override final;
    DriverPipelineId
    ComputePipelineCreate(DriverShaderId shader,
                          std::span<const PipelineSpecializationConstant> specializationConstants) override final;
    DriverAccelerationStructureId BlasCreate(std::span<const AccelerationStructureGeometry> geometries,
                                             AccelerationStructureFlags flags) override final;
    DriverAccelerationStructureId TlasCreate(std::uint32_t maxInstanceCount,
                                             AccelerationStructureFlags flags) override final;
    void AccelerationStructureInstanceWrite(std::uint8_t *driverInstance,
                                            const AccelerationStructureInstance &instance) override final;
    void AccelerationStructureFree(DriverAccelerationStructureId accelerationStructure) override final;
    std::uint32_t
    AccelerationStructureGetScratchSizeBytes(DriverAccelerationStructureId accelerationStructure) override final;
    DriverRaytracingPipelineId RaytracingPipelineCreate(std::span<const PipelineShader> shaders,
                                                        std::span<const std::uint32_t> raygenShaderIndices,
                                                        std::span<const std::uint32_t> missShaderIndices,
                                                        std::span<const HitGroup> hitGroups,
                                                        std::uint32_t maxTraceRecursionDepth,
                                                        DriverShaderId layoutDefiningShader) override final;
    void RaytracingPipelineFree(DriverRaytracingPipelineId pipeline) override final;
    bool RaytracingPipelineGetShaderGroupHandles(DriverRaytracingPipelineId pipeline, std::uint32_t groupIndexOffset,
                                                 std::span<const std::uint32_t> groupIndices, std::uint8_t *data,
                                                 std::uint32_t dataStrideBytes) override final;
    void CommandBuildBlas(DriverCommandBufferId commandBuffer, DriverAccelerationStructureId accelerationStructure,
                          DriverBufferId scratchBuffer) override final;
    void CommandBuildTlas(DriverCommandBufferId commandBuffer, DriverAccelerationStructureId accelerationStructure,
                          DriverBufferId scratchBuffer, DriverBufferId instanceBuffer, std::uint32_t instanceOffset,
                          std::uint32_t instanceCount) override final;
    void CommandBindRaytracingPipeline(DriverCommandBufferId commandBuffer,
                                       DriverRaytracingPipelineId pipeline) override final;
    void CommandBindRaytracingUniformSet(DriverCommandBufferId commandBuffer, DriverUniformSetId uniformSet,
                                         DriverShaderId shader, std::uint32_t setIndex) override final;
    void CommandTraceRays(DriverCommandBufferId commandBuffer, const ShaderBindingTable &raygenSbt,
                          const ShaderBindingTable &missSbt, const ShaderBindingTable &hitSbt, std::uint32_t width,
                          std::uint32_t height, std::uint32_t depth) override final;
    DriverQueryPoolId TimestampQueryPoolCreate(std::uint32_t queryCount) override final;
    void TimestampQueryPoolFree(DriverQueryPoolId poolId) override final;
    void TimestampQueryPoolGetResults(DriverQueryPoolId poolId, std::uint32_t queryCount,
                                      std::uint64_t *results) override final;
    std::uint64_t TimestampQueryResultToTime(std::uint64_t result) override final;
    void CommandTimestampQueryPoolReset(DriverCommandBufferId commandBuffer, DriverQueryPoolId poolId,
                                        std::uint32_t queryCount) override final;
    void CommandTimestampWrite(DriverCommandBufferId commandBuffer, DriverQueryPoolId poolId,
                               std::uint32_t index) override final;
    void CommandBeginLabel(DriverCommandBufferId commandBuffer, const char *labelName,
                           const ClearColor &color) override final;
    void CommandEndLabel(DriverCommandBufferId commandBuffer) override final;
    void CommandInsertBreadcrumb(DriverCommandBufferId commandBuffer, std::uint32_t data) override final;
    void BeginSegment(std::uint32_t frameIndex, std::uint32_t framesDrawn) override final;
    void EndSegment() override final;
    void SetObjectName(ObjectType type, std::uint64_t driverId, std::string_view name) override final;
    std::uint64_t GetResourceNativeHandle(DriverResource type, std::uint64_t driverId) override final;
    std::uint64_t GetTotalMemoryUsed() override final;
    std::uint64_t GetLazilyMemoryUsed() override final;
    std::uint64_t LimitGet(Limit limit) override final;
    std::uint64_t ApiTraitGet(ApiTrait trait) override final;
    bool HasFeature(Feature feature) override final;
    const MultiviewCapabilities &GetMultiviewCapabilities() override final;
    const FragmentShadingRateCapabilities &GetFragmentShadingRateCapabilities() override final;
    const FragmentDensityMapCapabilities &GetFragmentDensityMapCapabilities() override final;
    std::string GetApiName() const override final;
    std::string GetApiVersion() const override final;
    std::string GetPipelineCacheUuid() const override final;
    const DriverCapabilities &GetCapabilities() const override final;
    const ShaderContainerFormat &GetShaderContainerFormat() const override final;
    bool IsCompositeAlphaSupported(DriverCommandQueueId) const override final;
    DriverWorkarounds GetDriverWorkarounds() const override final;

  private:
    /*********************/
    /**** BOOKKEEPING ****/
    /*********************/

    using VersatileResource = VersatileResourceTemplate<BufferInfo, TextureInfo, VertexFormatInfo, ShaderInfo,
                                                        UniformSetInfo, RenderPassInfo, CommandBufferInfo>;
    Core::PagedAllocator<VersatileResource, true> m_ResourcesAllocator;

    /******************/

  public:
    explicit VulkanDriver(VulkanContext *contextDriver);
    ~VulkanDriver() override;
};

} // namespace Runic::Renderer::Detail
