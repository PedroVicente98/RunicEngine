#pragma once

/**************************************************************************/
/*  rendering_device.h                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device.h; rewritten in Runic types.

// Godot's RenderingDevice, whole: its state and every function, behind the public RenderDevice (which forwards to
// it). Private to the Renderer (namespace Detail). Godot's script bindings (_bind_methods, the RD* resource wrappers
// and the *_bind_compat_* functions) stay out (RunicDocs › Godot-derived code › Left behind).

#include "RenderDevice.hpp"

#include "Device/ContextDriver.hpp"
#include "Device/DeviceDriver.hpp"
#include "Device/RenderGraph.hpp"
#include "Rect2i.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "WorkerPool.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class UniformSetCacheRd;

// Godot's MAX_UNIFORM_SETS and MAX_PUSH_CONSTANT_SIZE (the device's, as rendering_device.h declares them).
inline constexpr std::uint32_t kDeviceMaxUniformSets = 16;
inline constexpr std::uint32_t kMaxPushConstantSize = 128;

// Godot's -1 for "no transfer worker" in a resource's transfer_worker_index.
inline constexpr std::int32_t kNoTransferWorker = -1;
// Godot's default alignment of a buffer's staging copy (_buffer_initialize's p_required_align).
inline constexpr std::uint32_t kDefaultBufferAlignment = 32;
// Godot's _shader_uniform_debug with no set: every set.
inline constexpr int kAllUniformSets = -1;
// Godot's UINT32_MAX in a hit shader binding table: nothing to upload.
inline constexpr std::uint32_t kNoDirtyIndex = std::numeric_limits<std::uint32_t>::max();
// A vertex array allows as many instances as wanted until an instanced attribute limits it (Godot's 0xFFFFFFFF).
inline constexpr std::uint32_t kUnlimitedInstances = 0xFFFFFFFF;
// The maximum index of an index buffer created without data: any index passes the validation.
inline constexpr std::uint32_t kUnvalidatedMaxIndex = 0xFFFFFFFF;

class RenderingDevice {
    friend class Runic::Renderer::RenderDevice;

    // Godot's _THREAD_SAFE_CLASS_: one recursive mutex, locked by the functions Godot marks _THREAD_SAFE_METHOD_.
    mutable std::recursive_mutex m_ThreadSafe;
    using ThreadSafeLock = std::lock_guard<std::recursive_mutex>;

  private:
    std::thread::id m_RenderThreadId;

    // Godot's project settings, OS and Engine values the device reads, as the program gave them.
    RenderDeviceSpec m_Spec;

    ContextDriver *m_Context = nullptr;
    std::unique_ptr<DeviceDriver> m_Driver;
    ContextDriver::Device m_Device;

    bool m_LocalDeviceProcessing = false;
    bool m_IsMainInstance = false;

    // The worker pool Godot's WorkerThreadPool tasks run on (the pipeline cache's save); none runs them inline.
    Core::WorkerPool *m_WorkerPool = nullptr;

    /***************************/
    /**** ID INFRASTRUCTURE ****/
    /***************************/
  private:
    std::unordered_map<Core::Rid, std::unordered_set<Core::Rid>> m_DependencyMap; // IDs to IDs that depend on it.
    std::unordered_map<Core::Rid, std::unordered_set<Core::Rid>>
        m_ReverseDependencyMap; // Same as above, but in reverse.

    void AddDependency(Core::Rid id, Core::Rid dependsOn);
    void RemoveDependency(Core::Rid id, Core::Rid dependsOn);
    void FreeDependencies(Core::Rid id);
    void ReplaceDependency(Core::Rid dependent, Core::Rid oldDependency, Core::Rid newDependency);

  private:
    /***************************/
    /**** BUFFER MANAGEMENT ****/
    /***************************/

    // These are temporary buffers on CPU memory that hold
    // the information until the CPU fetches it and places it
    // either on GPU buffers, or images (textures). It ensures
    // updates are properly synchronized with whatever the
    // GPU is doing.
    //
    // The logic here is as follows, only 3 of these
    // blocks are created at the beginning (one per frame)
    // they can each belong to a frame (assigned to current when
    // used) and they can only be reused after the same frame is
    // recycled.
    //
    // When CPU requires to allocate more than what is available,
    // more of these buffers are created. If a limit is reached,
    // then a fence will ensure will wait for blocks allocated
    // in previous frames are processed. If that fails, then
    // another fence will ensure everything pending for the current
    // frame is processed (effectively stalling).
    //
    // See the comments in the code to understand better how it works.

    enum class StagingRequiredAction : std::uint8_t {
        None,
        FlushAndStallAll,
        StallPrevious,
    };

    struct StagingBufferBlock {
        DriverBufferId driverId;
        std::uint64_t frameUsed = 0;
        std::uint32_t fillAmount = 0;
        std::uint8_t *dataPtr = nullptr;
    };

    struct StagingBuffers {
        std::vector<StagingBufferBlock> blocks;
        int current = 0;
        std::uint32_t blockSize = 0;
        std::uint64_t maxSize = 0;
        DriverBufferUsage usageBits = DriverBufferUsage::None;
        bool used = false;
    };

    Core::Result<void> StagingBufferAllocate(StagingBuffers &stagingBuffers, std::uint32_t amount,
                                             std::uint32_t requiredAlign, std::uint32_t &allocOffset,
                                             std::uint32_t &allocSize, StagingRequiredAction &requiredAction,
                                             bool canSegment = true);
    void StagingBufferExecuteRequiredAction(StagingBuffers &stagingBuffers, StagingRequiredAction requiredAction);
    Core::Result<void> InsertStagingBlock(StagingBuffers &stagingBuffers);

    StagingBuffers m_UploadStagingBuffers;
    StagingBuffers m_DownloadStagingBuffers;

    struct Buffer {
        DriverBufferId driverId;
        std::uint32_t size = 0;
        DriverBufferUsage usage = DriverBufferUsage::None;
        MemoryAllocationType allocType = {};
        RenderGraph::ResourceTracker *drawTracker = nullptr;
        std::int32_t transferWorkerIndex = kNoTransferWorker;
        std::uint64_t transferWorkerOperation = 0;
    };

    MemoryAllocationType GetBufferAllocType(bool hasInitialData, std::thread::id threadId) const;

    Buffer *GetBufferFromOwner(Core::Rid buffer);
    Core::Result<void> BufferInitialize(Buffer *buffer, std::span<const std::uint8_t> data,
                                        std::uint32_t requiredAlign = kDefaultBufferAlignment);

    void UpdatePerfReport();
    // Flag for batching descriptor sets.
    bool m_DescriptorSetBatching = true;
    // When true, the final draw call that copies our offscreen result into the Swapchain is put into its
    // own cmd buffer, so that the whole rendering can start early instead of having to wait for the
    // swapchain semaphore to be signaled (which causes bubbles).
    bool m_SplitSwapchainIntoItsOwnCmdBuffer = true;
    std::uint32_t m_GpuCopyCount = 0;
    std::uint32_t m_DirectCopyCount = 0;
    std::uint32_t m_CopyBytesCount = 0;
    std::uint32_t m_PrevGpuCopyCount = 0;
    std::uint32_t m_PrevCopyBytesCount = 0;

    Core::RidOwner<Buffer, true> m_UniformBufferOwner;
    Core::RidOwner<Buffer, true> m_StorageBufferOwner;
    Core::RidOwner<Buffer, true> m_TextureBufferOwner;

    struct BufferGetDataRequest {
        std::uint32_t frameLocalIndex = 0;
        std::uint32_t frameLocalCount = 0;
        DataCallback callback;
        std::uint32_t size = 0;
    };

    Core::Result<void> BufferUpdateInternal(Buffer *buffer, Core::Rid bufferId, std::uint32_t offset,
                                            std::uint32_t size, const void *data);

  public:
    Core::Result<void> BufferCopy(Core::Rid srcBuffer, Core::Rid dstBuffer, std::uint32_t srcOffset,
                                  std::uint32_t dstOffset, std::uint32_t size);
    /**
     * @brief Updates the given GPU buffer at offset and size with the given CPU data.
     * @remarks
     *	Buffer update is queued into the render graph. The render graph will reorder this operation so
     *	that it happens together with other BufferUpdate() in bulk and before rendering operations
     *	(or compute dispatches) that need it.
     *
     *	This means that the following will not work as intended:
     *	@code
     *		BufferUpdate(buffer_a, ..., data_source_x, ...);
     *		DrawListDraw(buffer_a);							// render data_render_x.
     *		BufferUpdate(buffer_a, ..., data_source_y, ...);
     *		DrawListDraw(buffer_a);							// render data_source_y.
     *	@endcode
     *
     *	Because it will be *reordered* to become the following:
     *	@code
     *		BufferUpdate(buffer_a, ..., data_source_x, ...);
     *		BufferUpdate(buffer_a, ..., data_source_y, ...);
     *		DrawListDraw(buffer_a); // render data_source_y. <-- Oops! should be data_source_x
     *		DrawListDraw(buffer_a); // render data_source_y.
     *	@endcode
     *
     *	When skipCheck = true, we will perform checks to prevent this situation from happening
     *	(BufferUpdate must not be called while creating a draw or compute list).
     *	Do NOT set it to false for user-facing public API because users had trouble understanding
     *  this problem when manually creating draw lists.
     *
     *  Godot internally can set skipCheck = true when it believes it will only update
     *  the buffer once and it needs to be done while a draw/compute list is being created.
     *
     *  Important: The Vulkan & Metal APIs do not allow issuing copies while inside a RenderPass.
     *  We can do it because Godot's render graph will reorder them.
     *
     * @param buffer		GPU buffer to update.
     * @param offset		Offset in bytes (relative to buffer).
     * @param size		Size in bytes of the data.
     * @param data		CPU data to transfer to GPU.
     *						Pointer can be deleted after BufferUpdate returns.
     * @param skipCheck	Must always be false for user-facing public API. See remarks.
     * @return				Status result of the operation.
     */
    Core::Result<void> BufferUpdate(Core::Rid buffer, std::uint32_t offset, std::uint32_t size, const void *data,
                                    bool skipCheck = false);
    Core::Result<void> BufferClear(Core::Rid buffer, std::uint32_t offset, std::uint32_t size);
    std::vector<std::uint8_t> BufferGetData(
        Core::Rid buffer, std::uint32_t offset = kBufferStart,
        std::uint32_t size = kToBufferEnd); // This causes stall, only use to retrieve large buffers for saving.
    Core::Result<void> BufferGetDataAsync(Core::Rid buffer, const DataCallback &callback,
                                          std::uint32_t offset = kBufferStart, std::uint32_t size = kToBufferEnd);
    std::uint64_t BufferGetDeviceAddress(Core::Rid buffer);
    std::uint8_t *BufferPersistentMapAdvance(Core::Rid buffer);
    void BufferFlush(Core::Rid buffer);

  private:
    /******************/
    /**** CALLBACK ****/
    /******************/

  public:
    Core::Result<void> DriverCallbackAdd(DriverCallback callback, void *userdata,
                                         std::span<const CallbackResource> resources);

    /*****************/
    /**** TEXTURE ****/
    /*****************/

    // In modern APIs, the concept of textures may not exist;
    // instead there is the image (the memory pretty much,
    // the view (how the memory is interpreted) and the
    // sampler (how it's sampled from the shader).
    //
    // Texture here includes the first two stages, but
    // It's possible to create textures sharing the image
    // but with different views. The main use case for this
    // is textures that can be read as both SRGB/Linear,
    // or slices of a texture (a mipmap, a layer, a 3D slice)
    // for a framebuffer to render into it.

    struct Texture {
        struct SharedFallback {
            std::uint32_t revision = 1;
            DriverTextureId texture;
            RenderGraph::ResourceTracker *textureTracker = nullptr;
            DriverBufferId buffer;
            RenderGraph::ResourceTracker *bufferTracker = nullptr;
            bool rawReinterpretation = false;
        };

        DriverTextureId driverId;

        TextureType type = kNoTextureType;
        DataFormat format = DataFormat::Undefined;
        TextureSamples samples = kNoTextureSamples;
        TextureSliceType sliceType = kNoTextureSliceType;
        Math::Rect2i sliceRect;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t depth = 0;
        std::uint32_t layers = 0;
        std::uint32_t mipmaps = 0;
        std::uint32_t usageFlags = 0;
        std::uint32_t baseMipmap = 0;
        std::uint32_t baseLayer = 0;

        std::vector<DataFormat> allowedSharedFormats;

        bool isResolveBuffer = false;
        bool isDiscardable = false;
        bool isSubsampled = false;
        bool hasInitialData = false;
        bool pendingClear = false;

        TextureAspectBits readAspectFlags = TextureAspectBits::None;
        TextureAspectBits barrierAspectFlags = TextureAspectBits::None;
        bool bound = false; // Bound to framebuffer.
        Core::Rid owner;

        RenderGraph::ResourceTracker *drawTracker = nullptr;
        std::unordered_map<Math::Rect2i, RenderGraph::ResourceTracker *, Math::Rect2iHash> *sliceTrackers = nullptr;
        SharedFallback *sharedFallback = nullptr;
        std::int32_t transferWorkerIndex = kNoTransferWorker;
        std::uint64_t transferWorkerOperation = 0;

        TextureSubresourceRange BarrierRange() const {
            TextureSubresourceRange r;
            r.aspect = barrierAspectFlags;
            r.baseMipmap = baseMipmap;
            r.mipmapCount = mipmaps;
            r.baseLayer = baseLayer;
            r.layerCount = layers;
            return r;
        }

        TextureFormat GetTextureFormat() const {
            TextureFormat tf;
            tf.format = format;
            tf.width = width;
            tf.height = height;
            tf.depth = depth;
            tf.arrayLayers = layers;
            tf.mipmaps = mipmaps;
            tf.textureType = type;
            tf.samples = samples;
            tf.usageBits = usageFlags;
            tf.shareableFormats = allowedSharedFormats;
            tf.isResolveBuffer = isResolveBuffer;
            tf.isDiscardable = isDiscardable;
            return tf;
        }
    };

    Core::RidOwner<Texture, true> m_TextureOwner;
    std::uint32_t m_TextureUploadRegionSizePx = 0;
    std::uint32_t m_TextureDownloadRegionSizePx = 0;

    std::uint32_t TextureLayerCount(Texture *texture) const;
    std::uint32_t TextureAlignment(Texture *texture) const;
    Core::Result<void> TextureInitialize(Core::Rid texture, std::uint32_t layer, const std::vector<std::uint8_t> &data,
                                         TextureLayout dstLayout, bool immediateFlush);
    void TextureCheckSharedFallback(Texture *texture);
    void TextureUpdateSharedFallback(Core::Rid textureRid, Texture *texture, bool forWriting);
    void TextureFreeSharedFallback(Texture *texture);
    void TextureCopyShared(Core::Rid srcTextureRid, Texture *srcTexture, Core::Rid dstTextureRid, Texture *dstTexture);
    void TextureCreateReinterpretBuffer(Texture *texture);
    void TextureCheckPendingClear(Core::Rid textureRid, Texture *texture);
    void TextureClearColor(Core::Rid textureRid, Texture *texture, const ClearColor &color, std::uint32_t baseMipmap,
                           std::uint32_t mipmaps, std::uint32_t baseLayer, std::uint32_t layers);
    void TextureClearDepthStencil(Core::Rid textureRid, Texture *texture, float depth, std::uint8_t stencil,
                                  std::uint32_t baseMipmap, std::uint32_t mipmaps, std::uint32_t baseLayer,
                                  std::uint32_t layers);
    std::uint32_t TextureVrsMethodToUsageBits() const;
    void TextureEnsureShareableFormat(Core::Rid texture, const DataFormat &shareableFormat);

    struct TextureGetDataRequest {
        std::uint32_t frameLocalIndex = 0;
        std::uint32_t frameLocalCount = 0;
        DataCallback callback;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t depth = 0;
        std::uint32_t mipmaps = 0;
        DataFormat format = DataFormat::Undefined;
    };

  public:
    TextureId TextureCreate(const TextureFormat &format, const TextureView &view,
                            const std::vector<std::vector<std::uint8_t>> &data = {});
    TextureId TextureCreateShared(const TextureView &view, TextureId withTexture);
    TextureId TextureCreateFromExtension(TextureType type, DataFormat format, TextureSamples samples,
                                         TextureUsage usage, std::uint64_t image, std::uint64_t width,
                                         std::uint64_t height, std::uint64_t depth, std::uint64_t layers,
                                         std::uint64_t mipmaps = kSingleMipmap);
    TextureId TextureCreateSharedFromSlice(const TextureView &view, TextureId withTexture, std::uint32_t layer,
                                           std::uint32_t mipmap, std::uint32_t mipmaps = kSingleMipmap,
                                           TextureSliceType sliceType = TextureSliceType::Slice2D,
                                           std::uint32_t layers = kSliceTypeLayers);
    Core::Result<void> TextureUpdate(TextureId texture, std::uint32_t layer, const std::vector<std::uint8_t> &data);
    std::vector<std::uint8_t> TextureGetData(
        TextureId texture,
        std::uint32_t layer); // CPU textures will return immediately, while GPU textures will most likely force a flush
    Core::Result<void> TextureGetDataAsync(TextureId texture, std::uint32_t layer, const DataCallback &callback);

    bool TextureIsFormatSupportedForUsage(DataFormat format, TextureUsage usage) const;
    bool TextureIsShared(TextureId texture);
    bool TextureIsValid(TextureId texture);
    TextureFormat TextureGetFormat(TextureId texture);
    TextureSamples TextureGetNearestSupportedSamples(const TextureFormat &format);
    Math::IVec2 TextureSize(TextureId texture);
    std::uint64_t TextureGetNativeHandle(TextureId texture);

    Core::Result<void> TextureCopy(TextureId fromTexture, TextureId toTexture, const Math::Vec3 &from,
                                   const Math::Vec3 &to, const Math::Vec3 &size, std::uint32_t srcMipmap,
                                   std::uint32_t dstMipmap, std::uint32_t srcLayer, std::uint32_t dstLayer);
    Core::Result<void> TextureClear(TextureId texture, const ClearColor &color, std::uint32_t baseMipmap,
                                    std::uint32_t mipmaps, std::uint32_t baseLayer, std::uint32_t layers);
    Core::Result<void> TextureResolveMultisample(TextureId fromTexture, TextureId toTexture);

    void TextureSetDiscardable(TextureId texture, bool discardable);
    bool TextureIsDiscardable(TextureId texture);

  public:
    /*************/
    /**** VRS ****/
    /*************/

  private:
    VrsMethod m_VrsMethod = VrsMethod::None;
    DataFormat m_VrsFormat = DataFormat::Undefined;
    Math::IVec2 m_VrsTexelSize{0};

    static RenderGraph::ResourceUsage VrsUsageFromMethod(VrsMethod method);
    static PipelineStages VrsStagesFromMethod(VrsMethod method);
    static TextureLayout VrsLayoutFromMethod(VrsMethod method);
    void VrsDetectMethod();

  public:
    VrsMethod VrsGetMethod() const;
    DataFormat VrsGetFormat() const;
    Math::IVec2 VrsGetTexelSize() const;

    /*********************/
    /**** FRAMEBUFFER ****/
    /*********************/

    // In modern APIs, generally, framebuffers work similar to how they
    // do in OpenGL, with the exception that
    // the "format" (DriverRenderPassId) is not dynamic
    // and must be more or less the same as the one
    // used for the render pipelines.

  private:
    struct FramebufferFormatKey {
        std::vector<AttachmentFormat> attachments;
        std::vector<FramebufferPass> passes;
        std::uint32_t viewCount = kSingleView;
        VrsMethod vrsMethod = VrsMethod::None;
        std::int32_t vrsAttachment = kAttachmentUnused;
        Math::IVec2 vrsTexelSize{0};

        bool operator<(const FramebufferFormatKey &key) const;
    };

    static DriverRenderPassId
    RenderPassCreate(DeviceDriver *driver, const std::vector<AttachmentFormat> &attachments,
                     const std::vector<FramebufferPass> &passes, std::span<const AttachmentLoadOp> loadOps,
                     std::span<const AttachmentStoreOp> storeOps, std::uint32_t viewCount = kSingleView,
                     VrsMethod vrsMethod = VrsMethod::None, std::int32_t vrsAttachment = kAttachmentUnused,
                     Math::IVec2 vrsTexelSize = Math::IVec2(0), std::vector<TextureSamples> *samples = nullptr);
    static DriverRenderPassId RenderPassCreateFromGraph(DeviceDriver *driver, std::span<const AttachmentLoadOp> loadOps,
                                                        std::span<const AttachmentStoreOp> storeOps, void *userData);

    // This is a cache and it's never freed, it ensures
    // IDs for a given format are always unique.
    std::map<FramebufferFormatKey, FramebufferFormatId> m_FramebufferFormatCache;
    struct FramebufferFormat {
        std::map<FramebufferFormatKey, FramebufferFormatId>::const_iterator e;
        DriverRenderPassId renderPass; // Here for constructing shaders, never used, see section (7.2. Render Pass
                                       // Compatibility from Vulkan spec).
        std::vector<TextureSamples> passSamples;
        std::uint32_t viewCount = kSingleView; // Number of views.
    };

    std::unordered_map<FramebufferFormatId, FramebufferFormat> m_FramebufferFormats;

    struct Framebuffer {
        FramebufferFormatId formatId = 0;
        std::uint32_t storageMask = 0;
        std::vector<Core::Rid> textureIds;
        InvalidationCallback invalidatedCallback = nullptr;
        void *invalidatedCallbackUserdata = nullptr;
        RenderGraph::FramebufferCache *framebufferCache = nullptr;
        Math::Vec2 size{0.0f};
        std::uint32_t viewCount = 0;
    };

    Core::RidOwner<Framebuffer, true> m_FramebufferOwner;

  public:
    // This ID is warranted to be unique for the same formats, does not need to be freed
    FramebufferFormatId FramebufferFormatCreate(const std::vector<AttachmentFormat> &format,
                                                std::uint32_t viewCount = kSingleView,
                                                std::int32_t vrsAttachment = kAttachmentUnused);
    FramebufferFormatId FramebufferFormatCreateMultipass(const std::vector<AttachmentFormat> &attachments,
                                                         const std::vector<FramebufferPass> &passes,
                                                         std::uint32_t viewCount = kSingleView,
                                                         std::int32_t vrsAttachment = kAttachmentUnused);
    FramebufferFormatId FramebufferFormatCreateEmpty(TextureSamples samples = TextureSamples::Samples1);
    TextureSamples FramebufferFormatGetTextureSamples(FramebufferFormatId format, std::uint32_t pass = kFirstPass);

    FramebufferId FramebufferCreate(const std::vector<TextureId> &textureAttachments,
                                    FramebufferFormatId formatCheck = kInvalidId,
                                    std::uint32_t viewCount = kSingleView);
    FramebufferId FramebufferCreateMultipass(const std::vector<TextureId> &textureAttachments,
                                             const std::vector<FramebufferPass> &passes,
                                             FramebufferFormatId formatCheck = kInvalidId,
                                             std::uint32_t viewCount = kSingleView);
    FramebufferId FramebufferCreateEmpty(const Math::IVec2 &size, TextureSamples samples = TextureSamples::Samples1,
                                         FramebufferFormatId formatCheck = kInvalidId);
    bool FramebufferIsValid(FramebufferId framebuffer) const;
    void FramebufferSetInvalidationCallback(FramebufferId framebuffer, InvalidationCallback callback, void *userdata);

    FramebufferFormatId FramebufferGetFormat(FramebufferId framebuffer);
    Math::Vec2 FramebufferGetSize(FramebufferId framebuffer);

    /*****************/
    /**** SAMPLER ****/
    /*****************/
  private:
    Core::RidOwner<DriverSamplerId, true> m_SamplerOwner;

  public:
    SamplerId SamplerCreate(const SamplerState &state);
    bool SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter samplerFilter) const;

    /**********************/
    /**** VERTEX ARRAY ****/
    /**********************/

  private:
    // Vertex buffers in Vulkan are similar to how
    // they work in OpenGL, except that instead of
    // an attribute index, there is a buffer binding
    // index (for binding the buffers in real-time)
    // and a location index (what is used in the shader).
    //
    // This mapping is done here internally, and it's not
    // exposed.

    Core::RidOwner<Buffer, true> m_VertexBufferOwner;

    struct VertexDescriptionKey {
        std::vector<VertexAttribute> vertexFormats;

        bool operator==(const VertexDescriptionKey &key) const;
        std::uint32_t Hash() const;
    };

    struct VertexDescriptionHash {
        std::size_t operator()(const VertexDescriptionKey &key) const { return key.Hash(); }
    };

    // This is a cache and it's never freed, it ensures that
    // ID used for a specific format always remain the same.
    std::unordered_map<VertexDescriptionKey, VertexFormatId, VertexDescriptionHash> m_VertexFormatCache;

    struct VertexDescriptionCache {
        std::vector<VertexAttribute> vertexFormats;
        VertexAttributeBindingsMap bindings;
        DriverVertexFormatId driverId;
    };

    std::unordered_map<VertexFormatId, VertexDescriptionCache> m_VertexFormats;

    struct VertexArray {
        Core::Rid buffer;
        VertexFormatId description = 0;
        int vertexCount = 0;
        std::uint32_t maxInstancesAllowed = 0;

        std::vector<DriverBufferId> buffers;                      // Not owned, just referenced.
        std::vector<RenderGraph::ResourceTracker *> drawTrackers; // Not owned, just referenced.
        std::vector<std::uint64_t> offsets;
        std::vector<std::int32_t> transferWorkerIndices;
        std::vector<std::uint64_t> transferWorkerOperations;
        std::unordered_set<Core::Rid> untrackedBuffers;
    };

    Core::RidOwner<VertexArray, true> m_VertexArrayOwner;

    struct IndexBuffer : public Buffer {
        std::uint32_t maxIndex = 0; // Used for validation.
        std::uint32_t indexCount = 0;
        IndexFormat format = IndexFormat::Uint16;
        bool supportsRestartIndices = false;
    };

    Core::RidOwner<IndexBuffer, true> m_IndexBufferOwner;

    struct IndexArray {
        std::uint32_t maxIndex = 0;                          // Remember the maximum index here too, for validation.
        DriverBufferId driverId;                             // Not owned, inherited from index buffer.
        RenderGraph::ResourceTracker *drawTracker = nullptr; // Not owned, inherited from index buffer.
        std::uint32_t offset = 0;
        std::uint32_t indices = 0;
        IndexFormat format = IndexFormat::Uint16;
        bool supportsRestartIndices = false;
        std::int32_t transferWorkerIndex = kNoTransferWorker;
        std::uint64_t transferWorkerOperation = 0;
    };

    Core::RidOwner<IndexArray, true> m_IndexArrayOwner;

  public:
    BufferId VertexBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data = {},
                                BufferCreationBits creationBits = BufferCreationBits::None);

    // This ID is warranted to be unique for the same formats, does not need to be freed
    VertexFormatId VertexFormatCreate(const std::vector<VertexAttribute> &vertexDescriptions);
    VertexArrayId VertexArrayCreate(std::uint32_t vertexCount, VertexFormatId vertexFormat,
                                    const std::vector<BufferId> &srcBuffers,
                                    const std::vector<std::uint64_t> &offsets = {});

    BufferId IndexBufferCreate(std::uint32_t indexCount, IndexFormat format, std::span<const std::uint8_t> data = {},
                               bool useRestartIndices = false,
                               BufferCreationBits creationBits = BufferCreationBits::None);

    IndexArrayId IndexArrayCreate(BufferId indexBuffer, std::uint32_t indexOffset, std::uint32_t indexCount);

  private:
    DriverBufferUsage CreationToUsageBits(BufferCreationBits creationBits);

    /****************/
    /**** SHADER ****/
    /****************/

    // Some APIs (e.g., Vulkan) specifies a really complex behavior for the application
    // in order to tell when descriptor sets need to be re-bound (or not).
    // "When binding a descriptor set (see Descriptor Set Binding) to set
    //  number N, if the previously bound descriptor sets for sets zero
    //  through N-1 were all bound using compatible pipeline layouts,
    //  then performing this binding does not disturb any of the lower numbered sets.
    //  If, additionally, the previous bound descriptor set for set N was
    //  bound using a pipeline layout compatible for set N, then the bindings
    //  in sets numbered greater than N are also not disturbed."
    // As a result, we need to figure out quickly when something is no longer "compatible".
    // in order to avoid costly rebinds.

  private:
    struct UniformSetFormat {
        std::vector<ShaderUniform> uniforms;

        bool operator<(const UniformSetFormat &other) const {
            if (uniforms.size() != other.uniforms.size()) {
                return uniforms.size() < other.uniforms.size();
            }
            for (std::size_t i = 0; i < uniforms.size(); i++) {
                if (uniforms[i] < other.uniforms[i]) {
                    return true;
                } else if (other.uniforms[i] < uniforms[i]) {
                    return false;
                }
            }
            return false;
        }
    };

    // Always grows, never shrinks, ensuring unique IDs, but we assume
    // the amount of formats will never be a problem, as the amount of shaders
    // in a game is limited.
    std::map<UniformSetFormat, std::uint32_t> m_UniformSetFormatCache;

    // Shaders in Vulkan are just pretty much
    // precompiled blocks of SPIR-V bytecode. They
    // are most likely not really compiled to host
    // assembly until a pipeline is created.
    //
    // When supplying the shaders, this implementation
    // will use the reflection abilities of glslang to
    // understand and cache everything required to
    // create and use the descriptor sets (Vulkan's
    // biggest pain).
    //
    // Additionally, hashes are created for every set
    // to do quick validation and ensuring the user
    // does not submit something invalid.

    struct Shader : public ShaderReflection {
        std::string name; // Used for debug.
        DriverShaderId driverId;
        std::uint32_t layoutHash = 0;
        PipelineStages stageBits = PipelineStages::None;
        std::vector<std::uint32_t> setFormats;
    };

    std::string ShaderUniformDebug(Core::Rid shader, int set = kAllUniformSets);

    Core::RidOwner<Shader, true> m_ShaderOwner;

  public:
    // Deprecated in Godot (kept while DISABLE_DEPRECATED is off, its default).
    void Barrier(BarrierMask from = BarrierMask::AllBarriers, BarrierMask to = BarrierMask::AllBarriers);
    void FullBarrier();
    void DrawCommandInsertLabel(std::string labelName, const LabelColor &color = kWhiteLabelColor);
    Core::Result<void>
    DrawListBeginSplit(FramebufferId framebuffer, std::uint32_t splits, DrawListId *splitIds,
                       InitialAction initialColorAction, FinalAction finalColorAction, InitialAction initialDepthAction,
                       FinalAction finalDepthAction, const std::vector<ClearColor> &clearColorValues = {},
                       float clearDepth = kDefaultClearDepth, std::uint32_t clearStencil = kDefaultClearStencil,
                       const Math::Rect &region = Math::Rect(), const std::vector<TextureId> &storageTextures = {});
    Core::Result<void> DrawListSwitchToNextPassSplit(std::uint32_t splits, DrawListId *splitIds);

  public:
    DeviceDriver *GetDeviceDriver() const { return m_Driver.get(); }
    ContextDriver *GetContextDriver() const { return m_Context; }

    const DriverCapabilities &GetDeviceCapabilities() const { return m_Driver->GetCapabilities(); }

    bool HasFeature(const Feature feature) const;

    std::vector<std::uint8_t>
    ShaderCompileSpirvFromSource(ShaderStage stage, const std::string &sourceCode,
                                 Renderer::ShaderLanguage language = Renderer::ShaderLanguage::Glsl,
                                 std::string *error = nullptr, bool allowCache = true);
    std::vector<std::uint8_t> ShaderCompileBinaryFromSpirv(const std::vector<ShaderStageSpirvData> &spirv,
                                                           const std::string &shaderName = {});

    ShaderId ShaderCreateFromSpirv(const std::vector<ShaderStageSpirvData> &spirv, const std::string &shaderName = {});
    ShaderId ShaderCreateFromBytecode(const std::vector<std::uint8_t> &shaderBinary, ShaderId placeholder = ShaderId());
    ShaderId ShaderCreatePlaceholder();
    void ShaderDestroyModules(ShaderId shader);

    std::uint64_t ShaderGetVertexInputAttributeMask(ShaderId shader);

    /******************/
    /**** UNIFORMS ****/
    /******************/
    std::string GetPerfReport() const;

    /*****************/
    /**** BUFFERS ****/
    /*****************/

    BufferId UniformBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data = {},
                                 BufferCreationBits creationBits = BufferCreationBits::None);

    BufferId StorageBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data = {},
                                 StorageBufferUsage usage = StorageBufferUsage::None,
                                 BufferCreationBits creationBits = BufferCreationBits::None);

    BufferId TextureBufferCreate(std::uint32_t sizeElements, DataFormat format,
                                 std::span<const std::uint8_t> data = {});

    ShaderId ShaderCreateFromBytecodeWithSamplers(const std::vector<std::uint8_t> &shaderBinary,
                                                  ShaderId placeholder = ShaderId(),
                                                  const std::vector<PipelineImmutableSampler> &immutableSamplers = {});

  private:
    static constexpr std::uint32_t kMaxUniformSets = kDeviceMaxUniformSets;
    static constexpr std::uint32_t kMaxPushConstant = kMaxPushConstantSize;

    // This structure contains the descriptor set. They _need_ to be allocated
    // for a shader (and will be erased when this shader is erased), but should
    // work for other shaders as long as the hash matches. This covers using
    // them in shader variants.
    //
    // Keep also in mind that you can share buffers between descriptor sets, so
    // the above restriction is not too serious.

    struct UniformSet {
        std::uint32_t format = 0;
        Core::Rid shaderId;
        std::uint32_t shaderSet = 0;
        DriverUniformSetId driverId;
        struct AttachableTexture {
            std::uint32_t bind = 0;
            Core::Rid texture;
        };

        struct SharedTexture {
            std::uint32_t writing = 0;
            Core::Rid texture;
        };

        std::vector<AttachableTexture> attachableTextures; // Used for validation.
        std::vector<RenderGraph::ResourceTracker *> drawTrackers;
        std::vector<RenderGraph::ResourceUsage> drawTrackersUsage;
        std::unordered_map<Core::Rid, RenderGraph::ResourceUsage> untrackedUsage;
        std::vector<SharedTexture> sharedTexturesToUpdate;
        std::vector<Core::Rid> pendingClearTextures;
        std::vector<Core::Rid> accelerationStructures; // Used for validation.
        InvalidationCallback invalidatedCallback = nullptr;
        void *invalidatedCallbackUserdata = nullptr;

        // Stored for uniform set re-creation during texture replacement.
        std::vector<Uniform> boundUniforms;
        bool isLinearPool = false;
    };

    Core::RidOwner<UniformSet, true> m_UniformSetOwner;

    void UniformSetUpdateShared(UniformSet *uniformSet);
    void UniformSetUpdateClears(UniformSet *uniformSet);

  public:
    /** Bake a set of uniforms that can be bound at runtime with the given shader.
     * @remark				Setting linearPool = true while keeping the RID around for longer than the
     * current frame will result in undefined behavior.
     * @param uniforms	The uniforms to bake into a set.
     * @param shader		The shader you intend to bind these uniforms with.
     * @param setIndex	The set. Should be in range [0; 4)
     *						The value 4 comes from
     * physical_device_properties.limits.maxBoundDescriptorSets. Vulkan only guarantees maxBoundDescriptorSets >= 4 (==
     * 4 is very common on Mobile).
     * @param linearPool	If you call this function every frame (and free the returned RID within the same
     * frame!), set it to true for better performance. If you plan on keeping the return value around for more than one
     * frame (e.g. Sets that are created once and reused forever) you MUST set it to false.
     * @return				Baked descriptor set.
     */
    UniformSetId UniformSetCreate(std::span<const Uniform> uniforms, ShaderId shader, std::uint32_t shaderSet,
                                  bool linearPool = false);
    bool UniformSetIsValid(UniformSetId uniformSet);
    void UniformSetSetInvalidationCallback(UniformSetId uniformSet, InvalidationCallback callback, void *userdata);

    bool UniformSetsHaveLinearPools() const;

    /*******************/
    /**** PIPELINES ****/
    /*******************/

    // Render pipeline contains ALL the
    // information required for drawing.
    // This includes all the rasterizer state
    // as well as shader used, framebuffer format,
    // etc.
    // While the pipeline is just a single object
    // (VkPipeline) a lot of values are also saved
    // here to do validation (vulkan does none by
    // default) and warn the user if something
    // was not supplied as intended.
  private:
    struct RenderPipeline {
        // Cached values for validation (Godot's DEBUG_ENABLED part, in every build: D27).
        struct Validation {
            FramebufferFormatId framebufferFormat = 0;
            std::uint32_t renderPass = 0;
            std::uint32_t dynamicState = 0;
            VertexFormatId vertexFormat = 0;
            bool usesRestartIndices = false;
            std::uint32_t primitiveMinimum = 0;
            std::uint32_t primitiveDivisor = 0;
        } validation;
        // Actual pipeline.
        Core::Rid shader;
        DriverShaderId shaderDriverId;
        std::uint32_t shaderLayoutHash = 0;
        std::vector<std::uint32_t> setFormats;
        DriverPipelineId driverId;
        PipelineStages stageBits = PipelineStages::None;
        std::uint32_t pushConstantSize = 0;
    };

    Core::RidOwner<RenderPipeline, true> m_RenderPipelineOwner;

    bool m_PipelineCacheEnabled = false;
    std::size_t m_PipelineCacheSize = 0;
    std::filesystem::path m_PipelineCacheFilePath;
    std::unique_ptr<Core::JobGroup> m_PipelineCacheSaveTask;

    std::vector<std::uint8_t> LoadPipelineCache();
    static void SavePipelineCache(void *data);

    struct ComputePipeline {
        Core::Rid shader;
        DriverShaderId shaderDriverId;
        std::uint32_t shaderLayoutHash = 0;
        std::vector<std::uint32_t> setFormats;
        DriverPipelineId driverId;
        std::uint32_t pushConstantSize = 0;
        std::uint32_t localGroupSize[kComputeAxes] = {};
    };

    Core::RidOwner<ComputePipeline, true> m_ComputePipelineOwner;

    struct RaytracingPipeline {
        Core::Rid layoutDefiningShader;
        DriverShaderId layoutDefiningShaderDriverId;
        std::uint32_t layoutDefiningShaderLayoutHash = 0;
        std::vector<std::uint32_t> setFormats;
        DriverRaytracingPipelineId driverId;
        std::uint32_t pushConstantSize = 0;
        Buffer sbtBuffer;
        std::uint32_t raygenShaderCount = 0;
        std::uint32_t missShaderCount = 0;
        std::uint32_t hitGroupCount = 0;
    };

    Core::Result<void> RaytracingPipelineCreateSbtBuffer(DriverRaytracingPipelineId raytracingPipeline,
                                                         std::uint32_t raygenShaderCount, std::uint32_t missShaderCount,
                                                         Buffer &sbtBuffer);

    Core::RidOwner<RaytracingPipeline, true> m_RaytracingPipelineOwner;

  public:
    RenderPipelineId
    RenderPipelineCreate(ShaderId shader, FramebufferFormatId framebufferFormat, VertexFormatId vertexFormat,
                         PrimitiveTopology renderPrimitive, const PipelineRasterizationState &rasterizationState,
                         const PipelineMultisampleState &multisampleState,
                         const PipelineDepthStencilState &depthStencilState, const PipelineColorBlendState &blendState,
                         PipelineDynamicState dynamicStateFlags = PipelineDynamicState::None,
                         std::uint32_t forRenderPass = kFirstPass,
                         const std::vector<PipelineSpecializationConstant> &specializationConstants = {});
    bool RenderPipelineIsValid(RenderPipelineId pipeline);

    ComputePipelineId
    ComputePipelineCreate(ShaderId shader,
                          const std::vector<PipelineSpecializationConstant> &specializationConstants = {});
    bool ComputePipelineIsValid(ComputePipelineId pipeline);

    RaytracingPipelineId RaytracingPipelineCreate(std::span<const Renderer::PipelineShader> raygenShaders,
                                                  std::span<const Renderer::PipelineShader> missShaders,
                                                  std::span<const Renderer::HitGroup> hitGroups,
                                                  std::uint32_t maxTraceRecursionDepth);
    bool RaytracingPipelineIsValid(RaytracingPipelineId pipeline);

    void UpdatePipelineCache(bool closing = false);

    bool IsPipelineCacheEnabled() const { return m_PipelineCacheEnabled; }

  private:
    /****************/
    /**** SCREEN ****/
    /****************/
    std::unordered_map<WindowId, DriverSwapChainId> m_ScreenSwapChains;
    std::unordered_map<WindowId, DriverFramebufferId> m_ScreenFramebuffers;

    std::uint32_t GetSwapChainDesiredCount() const;

  public:
    Core::Result<void> ScreenCreate(WindowId screen = kMainWindowId);
    Core::Result<void> ScreenPrepareForDrawing(WindowId screen = kMainWindowId);
    int ScreenGetWidth(WindowId screen = kMainWindowId) const;
    int ScreenGetHeight(WindowId screen = kMainWindowId) const;
    int ScreenGetPreRotationDegrees(WindowId screen = kMainWindowId) const;
    FramebufferFormatId ScreenGetFramebufferFormat(WindowId screen = kMainWindowId) const;
    ColorSpace ScreenGetColorSpace(WindowId screen = kMainWindowId) const;
    bool ScreenGetHdrOutputSupported(WindowId screen = kMainWindowId) const;
    Core::Result<void> ScreenFree(WindowId screen = kMainWindowId);

  private:
    /********************************/
    /**** ACCELERATION STRUCTURE ****/
    /********************************/

    struct AccelerationStructure {
        // --- Shared ---
        DriverAccelerationStructureId driverId;
        AccelerationStructureType type = {};
        RenderGraph::ResourceTracker *drawTracker = nullptr;

        // BLAS/TLAS are weakly linked, as opposed to RD dependencies.
        std::unordered_set<Core::Rid> accelerationStructureDependencies;
        bool invalidated = true;

        // Scratch buffer used during build, owned by the AS.
        DriverBufferId scratchBuffer;

        // --- Bottom Level ---
        std::vector<RenderGraph::ResourceTracker *> drawTrackers;
        std::unordered_set<Core::Rid> untrackedBuffers;

        // --- Top Level ---
        std::uint32_t maxInstanceCount = 0;

        struct InstanceBuffer {
            DriverBufferId driverId;
            std::uint64_t frameUsed = 0;
            std::uint32_t usedSize = 0;
            std::uint8_t *dataPtr = nullptr;
        };

        std::vector<InstanceBuffer> instanceBuffers;
    };

    Core::Result<void> AccelerationStructureScratchBufferCreate(AccelerationStructure *accelerationStructure);
    void BlasRemoveTlasDependencies(AccelerationStructure *blas, Core::Rid blasId);
    void TlasRemoveBlasDependencies(AccelerationStructure *tlas, Core::Rid tlasId);

    Core::RidOwner<AccelerationStructure, true> m_AccelerationStructureOwner;

  public:
    AccelerationStructureId BlasCreate(std::span<const Renderer::AccelerationStructureGeometry> geometries,
                                       AccelerationStructureFlags flags);
    AccelerationStructureId TlasCreate(std::uint32_t maxInstanceCount, AccelerationStructureFlags flags);

    Core::Result<void> BlasBuild(AccelerationStructureId blas);
    Core::Result<void> TlasBuild(AccelerationStructureId tlas,
                                 std::span<const Renderer::AccelerationStructureInstance> instances);

  private:
    /**********************************/
    /**** HIT SHADER BINDING TABLE ****/
    /**********************************/

    struct HitShaderBindingTable : Buffer {
        Core::Rid raytracingPipelineId;
        DriverRaytracingPipelineId raytracingPipeline;
        std::uint32_t indexOffset = 0;
        std::uint32_t raytracingPipelineHitGroupCount = 0; // Used for validation.

        std::vector<std::uint32_t> hitGroupIndices;
        std::uint32_t usedHitGroupCount = 0;

        std::uint32_t firstDirtyIndex = kNoDirtyIndex;
        std::uint32_t lastDirtyIndex = 0;

        using FreeList = std::map<std::uint32_t, std::set<std::uint32_t>>;
        using ReverseFreeList = std::map<std::uint32_t, std::uint32_t>;

        FreeList freeList;
        ReverseFreeList reverseFreeList;
    };

    Core::RidOwner<HitShaderBindingTable, true> m_HitSbtOwner;

    DriverBufferId HitSbtBufferCreate(std::uint32_t bufferSize);
    Core::Result<void> HitSbtBufferUpdate(HitShaderBindingTable *hitSbt, Core::Rid hitSbtId, ShaderBindingTable &sbt);
    void HitSbtAddDirtyRange(HitShaderBindingTable *hitSbt, std::uint32_t offset, std::uint32_t count);

  public:
    HitSbtId HitSbtCreate(RaytracingPipelineId raytracingPipeline, std::uint32_t initialHitGroupCapacity);
    Core::Result<void> HitSbtSetPipeline(HitSbtId hitSbt, RaytracingPipelineId raytracingPipeline);

    HitShaderBindingTableRange HitSbtRangeAlloc(HitSbtId hitSbt, std::uint32_t hitGroupCount);
    Core::Result<void> HitSbtRangeFree(HitSbtId hitSbt, HitShaderBindingTableRange range);
    Core::Result<void> HitSbtRangeUpdate(HitSbtId hitSbt, HitShaderBindingTableRange range,
                                         std::uint32_t hitGroupOffset, std::span<const std::uint32_t> hitGroupIndices);

    /*************************/
    /**** DRAW LISTS (II) ****/
    /*************************/

  private:
    // Draw list contains both the command buffer
    // used for drawing as well as a LOT of
    // information used for validation. This
    // validation is cheap so most of it can
    // also run in release builds.

    struct DrawList {
        Math::Rect2i viewport;
        bool active = false;

        struct SetState {
            std::uint32_t pipelineExpectedFormat = 0;
            std::uint32_t uniformSetFormat = 0;
            DriverUniformSetId uniformSetDriverId;
            Core::Rid uniformSet;
            bool bound = false;
        };

        struct State {
            SetState sets[kDeviceMaxUniformSets];
            std::uint32_t setCount = 0;
            Core::Rid pipeline;
            Core::Rid pipelineShader;
            DriverShaderId pipelineShaderDriverId;
            std::uint32_t pipelineShaderLayoutHash = 0;
            std::uint32_t pipelinePushConstantSize = 0;
            Core::Rid vertexArray;
            Core::Rid indexArray;
            std::uint32_t drawCount = 0;
        } state;

        // Godot's DEBUG_ENABLED validation, in every build (D27).
        struct Validation {
            // Actual render pass values.
            std::uint32_t dynamicState = 0;
            VertexFormatId vertexFormat = kInvalidId;
            std::uint32_t vertexArraySize = 0;
            std::uint32_t vertexMaxInstancesAllowed = kUnlimitedInstances;
            bool indexBufferUsesRestartIndices = false;
            std::uint32_t indexArrayCount = 0;
            std::uint32_t indexArrayMaxIndex = 0;
            std::vector<std::uint32_t> setFormats;
            std::vector<bool> setBound;
            std::vector<Core::Rid> setRids;
            // Last pipeline set values.
            bool pipelineActive = false;
            std::uint32_t pipelineDynamicState = 0;
            VertexFormatId pipelineVertexFormat = kInvalidId;
            Core::Rid pipelineShader;
            bool pipelineUsesRestartIndices = false;
            std::uint32_t pipelinePrimitiveDivisor = 0;
            std::uint32_t pipelinePrimitiveMinimum = 0;
            std::uint32_t pipelinePushConstantSize = 0;
            bool pipelinePushConstantSupplied = false;
        } validation;
    };

    DrawList m_DrawList;
    std::uint32_t m_DrawListSubpassCount = 0;
    FramebufferFormatId m_DrawListFramebufferFormat = kInvalidId;
    std::uint32_t m_DrawListCurrentSubpass = 0;

    std::vector<Core::Rid> m_DrawListBoundTextures;

    void DrawListStart(const Math::Rect2i &viewport);
    void DrawListEndInternal(Math::Rect2i *lastViewport = nullptr);

  public:
    /**
     * @param clearColor Must use linear encoding when HDR 2D is active.
     */
    DrawListId DrawListBeginForScreen(WindowId screen = kMainWindowId, const ClearColor &clearColor = ClearColor());
    /**
     * @param clearColorValues Color values must use linear encoding when HDR 2D is active.
     */
    DrawListId DrawListBegin(FramebufferId framebuffer, DrawFlags drawFlags = DrawFlags::DefaultAll,
                             std::span<const ClearColor> clearColorValues = {},
                             float clearDepthValue = kDefaultClearDepth,
                             std::uint32_t clearStencilValue = kDefaultClearStencil,
                             const Math::Rect &region = Math::Rect(), std::uint32_t breadcrumb = kNoBreadcrumb);

    void DrawListSetBlendConstants(DrawListId list, const ClearColor &color);
    void DrawListBindRenderPipeline(DrawListId list, RenderPipelineId renderPipeline);
    void DrawListBindUniformSet(DrawListId list, UniformSetId uniformSet, std::uint32_t index);
    void DrawListBindVertexArray(DrawListId list, VertexArrayId vertexArray);
    void DrawListBindVertexBuffersFormat(DrawListId list, VertexFormatId vertexFormat, std::uint32_t vertexCount,
                                         std::span<const BufferId> vertexBuffers,
                                         std::span<const std::uint64_t> offsets = {});
    void DrawListBindIndexArray(DrawListId list, IndexArrayId indexArray);
    void DrawListSetLineWidth(DrawListId list, float width);
    void DrawListSetPushConstant(DrawListId list, const void *data, std::uint32_t dataSize);

    void DrawListDraw(DrawListId list, bool useIndices, std::uint32_t instances = kSingleInstance,
                      std::uint32_t proceduralVertices = kNoProceduralVertices);
    void DrawListDrawIndirect(DrawListId list, bool useIndices, BufferId buffer, std::uint32_t offset = kBufferStart,
                              std::uint32_t drawCount = kSingleDraw, std::uint32_t stride = kPackedStride);

    void DrawListSetViewport(DrawListId list, const Math::Rect2i &rect);
    void DrawListEnableScissor(DrawListId list, const Math::Rect &rect);
    void DrawListDisableScissor(DrawListId list);

    std::uint32_t DrawListGetCurrentPass();
    DrawListId DrawListSwitchToNextPass();

    void DrawListEnd();

  private:
    /**************************/
    /**** RAYTRACING LISTS ****/
    /**************************/

    struct RaytracingList {
        bool active = false;
        struct SetState {
            std::uint32_t pipelineExpectedFormat = 0;
            std::uint32_t uniformSetFormat = 0;
            DriverUniformSetId uniformSetDriverId;
            Core::Rid uniformSet;
            bool bound = false;
        };

        struct State {
            SetState sets[kDeviceMaxUniformSets];
            std::uint32_t setCount = 0;
            Core::Rid pipeline;
            DriverRaytracingPipelineId pipelineDriverId;
            Core::Rid layoutDefiningShader;
            DriverShaderId layoutDefiningShaderDriverId;
            std::uint32_t layoutDefiningShaderLayoutHash = 0;
            std::uint8_t pushConstantData[kMaxPushConstantSize] = {};
            std::uint32_t pushConstantSize = 0;
            DriverBufferId sbtBuffer;
            std::uint32_t raygenShaderCount = 0;
            std::uint32_t missShaderCount = 0;
            std::uint32_t traceCount = 0;
        } state;

        // Godot's DEBUG_ENABLED validation, in every build (D27).
        struct Validation {
            bool active = true; // Means command buffer was not closed, so you can keep adding things.
            std::vector<std::uint32_t> setFormats;
            std::vector<bool> setBound;
            std::vector<Core::Rid> setRids;
            // Last pipeline set values.
            bool pipelineActive = false;
            Core::Rid pipelineShader;
            std::uint32_t invalidSetFrom = 0;
            std::uint32_t pipelinePushConstantSize = 0;
            bool pipelinePushConstantSupplied = false;
        } validation;
    };

    RaytracingList m_RaytracingList;
    RaytracingList::State m_RaytracingListBarrierState;

  public:
    RaytracingListId RaytracingListBegin();
    void RaytracingListBindRaytracingPipeline(RaytracingListId list, RaytracingPipelineId raytracingPipeline);
    void RaytracingListBindUniformSet(RaytracingListId list, UniformSetId uniformSet, std::uint32_t index);
    void RaytracingListSetPushConstant(RaytracingListId list, const void *data, std::uint32_t dataSize);
    void RaytracingListTraceRays(RaytracingListId list, std::uint32_t raygenShaderIndex, HitSbtId hitSbt,
                                 std::uint32_t width, std::uint32_t height, std::uint32_t depth);
    void RaytracingListEnd();

  private:
    /***********************/
    /**** COMPUTE LISTS ****/
    /***********************/

    struct ComputeList {
        bool active = false;
        struct SetState {
            std::uint32_t pipelineExpectedFormat = 0;
            std::uint32_t uniformSetFormat = 0;
            DriverUniformSetId uniformSetDriverId;
            Core::Rid uniformSet;
            bool bound = false;
        };

        struct State {
            SetState sets[kDeviceMaxUniformSets];
            std::uint32_t setCount = 0;
            Core::Rid pipeline;
            Core::Rid pipelineShader;
            DriverShaderId pipelineShaderDriverId;
            std::uint32_t pipelineShaderLayoutHash = 0;
            std::uint32_t pipelinePushConstantSize = 0;
            std::uint32_t localGroupSize[kComputeAxes] = {};
            std::uint8_t pushConstantData[kMaxPushConstantSize] = {};
            std::uint32_t pushConstantSize = 0;
            std::uint32_t dispatchCount = 0;
        } state;

        // Godot's DEBUG_ENABLED validation, in every build (D27).
        struct Validation {
            std::vector<std::uint32_t> setFormats;
            std::vector<bool> setBound;
            std::vector<Core::Rid> setRids;
            // Last pipeline set values.
            bool pipelineActive = false;
            Core::Rid pipelineShader;
            std::uint32_t invalidSetFrom = 0;
            std::uint32_t pipelinePushConstantSize = 0;
            bool pipelinePushConstantSupplied = false;
        } validation;
    };

    ComputeList m_ComputeList;
    ComputeList::State m_ComputeListBarrierState;

  public:
    ComputeListId ComputeListBegin();
    void ComputeListBindComputePipeline(ComputeListId list, ComputePipelineId computePipeline);
    void ComputeListBindUniformSet(ComputeListId list, UniformSetId uniformSet, std::uint32_t index);
    void ComputeListSetPushConstant(ComputeListId list, const void *data, std::uint32_t dataSize);
    void ComputeListDispatch(ComputeListId list, std::uint32_t xGroups, std::uint32_t yGroups, std::uint32_t zGroups);
    void ComputeListDispatchThreads(ComputeListId list, std::uint32_t xThreads, std::uint32_t yThreads,
                                    std::uint32_t zThreads);
    void ComputeListDispatchIndirect(ComputeListId list, BufferId buffer, std::uint32_t offset);
    void ComputeListAddBarrier(ComputeListId list);

    void ComputeListEnd();

  private:
    /*************************/
    /**** TRANSFER WORKER ****/
    /*************************/

    struct TransferWorker {
        std::uint32_t index = 0;
        DriverBufferId stagingBuffer;
        std::uint32_t maxTransferSize = 0;
        std::uint32_t stagingBufferSizeInUse = 0;
        std::uint32_t stagingBufferSizeAllocated = 0;
        DriverCommandBufferId commandBuffer;
        DriverCommandPoolId commandPool;
        DriverFenceId commandFence;
        std::vector<TextureBarrier> textureBarriers;
        bool recording = false;
        bool submitted = false;
        std::mutex threadMutex;
        std::uint64_t operationsProcessed = 0;
        std::uint64_t operationsSubmitted = 0;
        std::uint64_t operationsCounter = 0;
        std::mutex operationsMutex;
    };

    std::vector<TransferWorker *> m_TransferWorkerPool;
    std::uint32_t m_TransferWorkerPoolSize = 0;
    std::uint32_t m_TransferWorkerPoolMaxSize = 1;
    std::vector<std::uint64_t> m_TransferWorkerOperationUsedByDraw;
    std::vector<std::uint32_t> m_TransferWorkerPoolAvailableList;
    std::vector<TextureBarrier> m_TransferWorkerPoolTextureBarriers;
    std::mutex m_TransferWorkerPoolMutex;
    std::mutex m_TransferWorkerPoolTextureBarriersMutex;
    std::condition_variable m_TransferWorkerPoolCondition;

    TransferWorker *AcquireTransferWorker(std::uint32_t transferSize, std::uint32_t requiredAlign,
                                          std::uint32_t &stagingOffset);
    void ReleaseTransferWorker(TransferWorker *transferWorker);
    void EndTransferWorker(TransferWorker *transferWorker);
    void SubmitTransferWorker(TransferWorker *transferWorker, std::span<const DriverSemaphoreId> signalSemaphores = {});
    void WaitForTransferWorker(TransferWorker *transferWorker);
    void FlushBarriersForTransferWorker(TransferWorker *transferWorker);
    void CheckTransferWorkerOperation(std::uint32_t transferWorkerIndex, std::uint64_t transferWorkerOperation);
    void CheckTransferWorkerBuffer(Buffer *buffer);
    void CheckTransferWorkerTexture(Texture *texture);
    void CheckTransferWorkerVertexArray(VertexArray *vertexArray);
    void CheckTransferWorkerIndexArray(IndexArray *indexArray);
    void SubmitTransferWorkers(DriverCommandBufferId drawCommandBuffer = DriverCommandBufferId());
    void SubmitTransferBarriers(DriverCommandBufferId drawCommandBuffer);
    void WaitForTransferWorkers();
    void FreeTransferWorkers();

    /***********************/
    /**** COMMAND GRAPH ****/
    /***********************/

    bool TextureMakeMutable(Texture *texture, Core::Rid textureId);
    bool BufferMakeMutable(Buffer *buffer, Core::Rid bufferId);
    bool VertexArrayMakeMutable(VertexArray *vertexArray, Core::Rid resourceId,
                                RenderGraph::ResourceTracker *resourceTracker);
    bool IndexArrayMakeMutable(IndexArray *indexArray, RenderGraph::ResourceTracker *resourceTracker);
    bool UniformSetMakeMutable(UniformSet *uniformSet, Core::Rid resourceId,
                               RenderGraph::ResourceTracker *resourceTracker);
    bool AccelerationStructureMakeMutable(AccelerationStructure *accelerationStructure, Core::Rid resourceId,
                                          RenderGraph::ResourceTracker *resourceTracker);
    bool DependencyMakeMutable(Core::Rid id, Core::Rid resourceId, RenderGraph::ResourceTracker *resourceTracker);
    bool DependenciesMakeMutableRecursive(Core::Rid id, RenderGraph::ResourceTracker *resourceTracker);
    bool DependenciesMakeMutable(Core::Rid id, RenderGraph::ResourceTracker *resourceTracker);

    RenderGraph m_DrawGraph;

    // Godot's DEBUG_ENABLED part, in every build (D27).
    bool m_DrawGraphReorderCommands = true;
    bool m_DrawGraphFullBarriers = false;

    void ConfigureDrawGraphFlags();

    /**************************/
    /**** QUEUE MANAGEMENT ****/
    /**************************/

    DriverCommandQueueFamilyId m_MainQueueFamily;
    DriverCommandQueueFamilyId m_TransferQueueFamily;
    DriverCommandQueueFamilyId m_PresentQueueFamily;
    DriverCommandQueueId m_MainQueue;
    DriverCommandQueueId m_TransferQueue;
    DriverCommandQueueId m_PresentQueue;

    /**************************/
    /**** FRAME MANAGEMENT ****/
    /**************************/

    // This is the frame structure. There are normally
    // 3 of these (used for triple buffering), or 2
    // (double buffering). They are cycled constantly.
    //
    // It contains two command buffers, one that is
    // used internally for setting up (creating stuff)
    // and another used mostly for drawing.
    //
    // They also contains a list of things that need
    // to be disposed of when deleted, which can't
    // happen immediately due to the asynchronous
    // nature of the GPU. They will get deleted
    // when the frame is cycled.

    struct Frame {
        // List in usage order, from last to free to first to free.
        std::list<Buffer> buffersToDisposeOf;
        std::list<Texture> texturesToDisposeOf;
        std::list<Framebuffer> framebuffersToDisposeOf;
        std::list<DriverSamplerId> samplersToDisposeOf;
        std::list<Shader> shadersToDisposeOf;
        std::list<UniformSet> uniformSetsToDisposeOf;
        std::list<RenderPipeline> renderPipelinesToDisposeOf;
        std::list<ComputePipeline> computePipelinesToDisposeOf;
        std::list<AccelerationStructure> accelerationStructuresToDisposeOf;
        std::list<RaytracingPipeline> raytracingPipelinesToDisposeOf;

        // Pending asynchronous data transfer for buffers.
        std::vector<DriverBufferId> downloadBufferStagingBuffers;
        std::vector<BufferCopyRegion> downloadBufferCopyRegions;
        std::vector<BufferGetDataRequest> downloadBufferGetDataRequests;

        // Pending asynchronous data transfer for textures.
        std::vector<DriverBufferId> downloadTextureStagingBuffers;
        std::vector<BufferTextureCopyRegion> downloadBufferTextureCopyRegions;
        std::vector<std::uint32_t> downloadTextureMipmapOffsets;
        std::vector<TextureGetDataRequest> downloadTextureGetDataRequests;

        // The command pool used by the command buffer.
        DriverCommandPoolId commandPool;

        // The command buffer used by the main thread when recording the frame.
        DriverCommandBufferId commandBuffer;

        // Signaled by the command buffer submission. Present must wait on this semaphore.
        DriverSemaphoreId semaphore;

        // Signaled by the command buffer submission. Must wait on this fence before beginning command recording for the
        // frame.
        DriverFenceId fence;
        bool fenceSignaled = false;

        // Semaphores the frame must wait on before executing the command buffer.
        std::vector<DriverSemaphoreId> semaphoresToWaitOn;

        // Swap chains prepared for drawing during the frame that must be presented.
        std::vector<DriverSwapChainId> swapChainsToPresent;

        // Semaphores the transfer workers can use to wait before rendering the frame.
        // This must have the same size of the transfer worker pool.
        std::vector<DriverSemaphoreId> transferWorkerSemaphores;

        // Extra command buffer pool used for driver workarounds or to reduce GPU bubbles by
        // splitting the final render pass to the swapchain into its own cmd buffer.
        RenderGraph::CommandBufferPool commandBufferPool;

        struct Timestamp {
            std::string description;
            std::uint64_t value = 0;
        };

        DriverQueryPoolId timestampPool;

        std::vector<std::string> timestampNames;
        std::vector<std::uint64_t> timestampCpuValues;
        std::uint32_t timestampCount = 0;
        std::vector<std::string> timestampResultNames;
        std::vector<std::uint64_t> timestampCpuResultValues;
        std::vector<std::uint64_t> timestampResultValues;
        std::uint32_t timestampResultCount = 0;
        std::uint64_t index = 0;
    };

    std::uint32_t m_MaxTimestampQueryElements = 0;

    int m_Frame = 0;
    std::vector<Frame> m_Frames;
    std::uint64_t m_FramesDrawn = 0;

    // Whenever logic/physics request a graphics operation (not just deleting a resource) that requires
    // us to flush all graphics commands, we must set m_FramesPendingResourcesForProcessing = frames.size().
    // This is important for when the user requested for the logic loop to still be updated while
    // graphics should not (e.g. headless Multiplayer servers, minimized windows that need to still
    // process something on the background).
    std::uint32_t m_FramesPendingResourcesForProcessing = 0u;

  public:
    bool HasPendingResourcesForProcessing() const { return m_FramesPendingResourcesForProcessing != 0u; }

  private:
    void FreePendingResources(int frame);

    std::atomic<std::uint64_t> m_TextureMemory{0};
    std::atomic<std::uint64_t> m_BufferMemory{0};

  protected:
    void ExecuteChainedCmds(bool presentSwapChain, DriverFenceId drawFence, DriverSemaphoreId dstDrawSemaphoreToSignal);

  public:
    void FreeInternal(Core::Rid id);
    void BeginFrame(bool presented = false);
    void EndFrame();
    void ExecuteFrame(bool present);
    void StallForFrame(std::uint32_t frame);
    void StallForPreviousFrames();
    void FlushAndStallForAllFrames(bool beginFrame = true);

    template <typename T> void FreeRids(T &owner, const char *type);

    // Godot's DEV_ENABLED resource names, in every build (D27).
    std::unordered_map<Core::Rid, std::string> m_ResourceNames;

  public:
    Core::Result<void> Initialize(ContextDriver *context, WindowId mainWindow, const RenderDeviceSpec &spec);
    void Finalize();

    void SetMaxFps(int maxFps);

    void FreeRid(Core::Rid rid);
    void TextureReplaceRid(TextureId oldTexture, TextureId newTexture);

    // Godot's Engine::get_frames_drawn, which tags a frame's timestamps: the caller's frame count (D61). The occlusion
    // culling's buffers keep reading the counter (their jitter and timers).
    void SetEngineFramesDrawn(std::uint64_t framesDrawn) { m_EngineFramesDrawn = framesDrawn; }
    const std::uint64_t &GetEngineFramesDrawn() const { return m_EngineFramesDrawn; }

    // Godot's UniformSetCacheRD::get_singleton(), which texture replacement tells about replaced textures: the cache
    // registers itself with its device (no singletons, D58).
    void SetUniformSetCache(UniformSetCacheRd *cache) { m_UniformSetCache = cache; }
    UniformSetCacheRd *GetUniformSetCache() const { return m_UniformSetCache; }

    // What the Renderer's other Godot code reads from Godot's singletons, as the program gave it to the device (D58):
    // ShaderRD reads OS::get_current_rendering_driver_name and Engine::is_generate_spirv_debug_info_enabled (the spec)
    // and runs its compiles on WorkerThreadPool (the device's worker pool; none runs them inline).
    const RenderDeviceSpec &GetSpec() const { return m_Spec; }
    Core::WorkerPool *GetWorkerPool() const { return m_WorkerPool; }

  private:
    std::uint64_t m_EngineFramesDrawn = 0;
    UniformSetCacheRd *m_UniformSetCache = nullptr;

  public:
    /****************/
    /**** Timing ****/
    /****************/

    void CaptureTimestamp(const std::string &name);
    std::uint32_t GetCapturedTimestampsCount() const;
    std::uint64_t GetCapturedTimestampsFrame() const;
    std::uint64_t GetCapturedTimestampGpuTime(std::uint32_t index) const;
    std::uint64_t GetCapturedTimestampCpuTime(std::uint32_t index) const;
    std::string GetCapturedTimestampName(std::uint32_t index) const;

    /****************/
    /**** LIMITS ****/
    /****************/

    std::uint64_t LimitGet(Limit limit) const;

    void SwapBuffers(bool present);

    std::uint32_t GetFrameDelay() const;

    void Submit();
    void Sync();

    std::uint64_t GetMemoryUsage(MemoryType type) const;

    // Godot's create_local_device: a device without a window on this device's context (which must outlive it), for
    // work submitted and waited for by hand (Submit, Sync).
    std::unique_ptr<RenderingDevice> CreateLocalDevice();

    void SetResourceName(Core::Rid id, const std::string &name);

    void DrawCommandBeginLabel(std::string_view labelName, const LabelColor &color = kWhiteLabelColor);
    void DrawCommandEndLabel();

    std::string GetDeviceVendorName() const;
    std::string GetDeviceName() const;
    DeviceKind GetDeviceType() const;
    std::string GetDeviceApiName() const;
    std::string GetDeviceApiVersion() const;
    std::string GetDevicePipelineCacheUuid() const;

    DriverWorkarounds GetDriverWorkarounds() const;

    std::uint64_t GetFramesDrawn() const { return m_FramesDrawn; }

    bool IsCompositeAlphaSupported() const;

    std::uint64_t GetDriverResource(DriverResource resource, Core::Rid rid = Core::Rid(),
                                    std::uint64_t index = kFirstDriverResourceIndex);

    std::string GetDriverAndDeviceMemoryReport() const;

    std::string GetTrackedObjectName(std::uint32_t typeIndex) const;
    std::uint64_t GetTrackedObjectTypeCount() const;

    std::uint64_t GetDriverTotalMemory() const;
    std::uint64_t GetDriverAllocationCount() const;
    std::uint64_t GetDriverMemoryByObjectType(std::uint32_t type) const;
    std::uint64_t GetDriverAllocsByObjectType(std::uint32_t type) const;

    std::uint64_t GetDeviceTotalMemory() const;
    std::uint64_t GetDeviceAllocationCount() const;
    std::uint64_t GetDeviceMemoryByObjectType(std::uint32_t type) const;
    std::uint64_t GetDeviceAllocsByObjectType(std::uint32_t type) const;

    void MakeCurrent();

    RenderingDevice();
    ~RenderingDevice();

    RenderingDevice(const RenderingDevice &) = delete;
    RenderingDevice &operator=(const RenderingDevice &) = delete;
};

} // namespace Runic::Renderer::Detail
