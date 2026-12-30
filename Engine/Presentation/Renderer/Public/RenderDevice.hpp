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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device.h, servers/rendering/rendering_device_enums.h; rewritten in Runic types.

// Runic::Renderer's render device (REN-1, REN-6): Godot's RenderingDevice in Runic types. Its public API is Godot's,
// one to one (names in PascalCase, Godot's order); Godot's whole class lives behind it in Source/Device
// (Detail::RenderingDevice), with the driver, the render graph and the frames in flight. Contract: ARCHITECTURE.md.
//
// Ids: Godot's RID, typed by kind (Core::TypedRid, RunicDocs › Godot-derived code); every kind is a Core::Rid where
// Godot takes any id (FreeRid, a uniform's ids). Godot's script bindings stay out (RunicDocs › Godot-derived code ›
// Left behind).
//
// Threads: as Godot's. The thread that created the device is its render thread; functions Godot guards with
// ERR_RENDER_THREAD_GUARD fail elsewhere, and the device locks itself where Godot's _THREAD_SAFE_METHOD_ does.

#include "Basis.hpp"
#include "Math.hpp"
#include "Rect2i.hpp"
#include "RenderDeviceTypes.hpp"
#include "Result.hpp"
#include "Rid.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace Runic::Window {
class Window;
}

namespace Runic::Core {
class WorkerPool;
}

namespace Runic::Renderer {

class RenderDevice;

namespace Detail {
class RenderingDevice;
class DeviceDriver;
class ContextDriver;
struct DriverCapabilities;
} // namespace Detail

// ---- ids (Godot's RID, by kind) ----------------------------------------------------------------------------------

// A buffer of any of Godot's five buffer owners: uniform, storage, texture, vertex and index buffers.
using BufferId = Core::TypedRid<struct BufferTag>;
using TextureId = Core::TypedRid<struct TextureTag>;
using FramebufferId = Core::TypedRid<struct FramebufferTag>;
using SamplerId = Core::TypedRid<struct SamplerTag>;
using VertexArrayId = Core::TypedRid<struct VertexArrayTag>;
using IndexArrayId = Core::TypedRid<struct IndexArrayTag>;
using ShaderId = Core::TypedRid<struct ShaderTag>;
using UniformSetId = Core::TypedRid<struct UniformSetTag>;
using RenderPipelineId = Core::TypedRid<struct RenderPipelineTag>;
using ComputePipelineId = Core::TypedRid<struct ComputePipelineTag>;
using RaytracingPipelineId = Core::TypedRid<struct RaytracingPipelineTag>;
using AccelerationStructureId = Core::TypedRid<struct AccelerationStructureTag>;
using HitSbtId = Core::TypedRid<struct HitSbtTag>;

// Godot's DrawListID, ComputeListID and RaytracingListID: the list's id type shifted to the id's top bits.
using DrawListId = std::int64_t;
using ComputeListId = std::int64_t;
using RaytracingListId = std::int64_t;

using InvalidationCallback = void (*)(void *);

// A window, as the display names it (Godot's DisplayServerEnums::WindowID); the program numbers its windows.
using WindowId = std::int32_t;
inline constexpr WindowId kMainWindowId = 0;
inline constexpr WindowId kInvalidWindowId = -1;

// ---- id infrastructure -------------------------------------------------------------------------------------------

// Godot's INVALID_FORMAT_ID.
inline constexpr std::int64_t kInvalidFormatId = -1;

// Godot's IDType: the kind in an id's top bits (ID_BASE_SHIFT); ID_MASK is ID_BASE_SHIFT - 1, as Godot writes it.
enum class IdType : std::uint8_t {
    FramebufferFormat,
    VertexFormat,
    DrawList,
    ComputeList = 4,
    RaytracingList = 5,
    Max,
};
inline constexpr int kIdBaseShift = 58; // 5 bits for ID types.
inline constexpr int kIdMask = kIdBaseShift - 1;

// ---- callbacks ---------------------------------------------------------------------------------------------------

enum class CallbackResourceType : std::uint8_t { Texture, Buffer };

enum class CallbackResourceUsage : std::uint8_t {
    None,
    CopyFrom,
    CopyTo,
    ResolveFrom,
    ResolveTo,
    UniformBufferRead,
    IndirectBufferRead,
    TextureBufferRead,
    TextureBufferReadWrite,
    StorageBufferRead,
    StorageBufferReadWrite,
    VertexBufferRead,
    IndexBufferRead,
    TextureSample,
    StorageImageRead,
    StorageImageReadWrite,
    AttachmentColorReadWrite,
    AttachmentDepthStencilReadWrite,
    AttachmentFragmentShadingRateRead,
    AttachmentFragmentDensityMapRead,
    AttachmentRasterizationRateMapRead,
    General,
    AccelerationStructureRead,
    AccelerationStructureReadWrite,
    Max
};

struct CallbackResource {
    Core::Rid rid;
    CallbackResourceType type = CallbackResourceType::Texture;
    CallbackResourceUsage usage = CallbackResourceUsage::None;
};

// Godot's Callable for the asynchronous reads: called with the bytes once the GPU has written them.
using DataCallback = std::function<void(const std::vector<std::uint8_t> &)>;

// ---- VRS ---------------------------------------------------------------------------------------------------------

enum class VrsMethod : std::uint8_t { None, FragmentShadingRate, FragmentDensityMap, RasterizationRateMap };

// ---- framebuffers ------------------------------------------------------------------------------------------------

// Godot's AttachmentFormat::UNUSED_ATTACHMENT.
inline constexpr std::uint32_t kUnusedAttachmentFormat = 0xFFFFFFFF;

struct AttachmentFormat {
    DataFormat format = DataFormat::R8G8B8A8Unorm;
    TextureSamples samples = TextureSamples::Samples1;
    std::uint32_t usageFlags = 0;
};

struct FramebufferPass {
    std::vector<std::int32_t> colorAttachments;
    std::vector<std::int32_t> inputAttachments;
    std::vector<std::int32_t> resolveAttachments;
    std::vector<std::int32_t> preserveAttachments;
    std::int32_t depthAttachment = kAttachmentUnused;
    std::int32_t depthResolveAttachment = kAttachmentUnused;
};

using FramebufferFormatId = std::int64_t;

// The view count of a framebuffer without multiview.
inline constexpr std::uint32_t kSingleView = 1;

// ---- vertex arrays -----------------------------------------------------------------------------------------------

using VertexFormatId = std::int64_t;

enum class BufferCreationBits : std::uint32_t {
    None = 0,
    DeviceAddress = (1 << 0),
    AsStorage = (1 << 1),
    DynamicPersistent = (1 << 2),
    AccelerationStructureBuildInputReadOnly = (1 << 3),
};
RUNIC_RENDERER_FLAGS(BufferCreationBits);

enum class StorageBufferUsage : std::uint32_t {
    None = 0,
    DispatchIndirect = (1 << 0),
};
RUNIC_RENDERER_FLAGS(StorageBufferUsage);

// ---- deprecated (Godot keeps them while DISABLE_DEPRECATED is off, its default) ------------------------------------

enum class BarrierMask : std::uint32_t {
    None = 0,
    Vertex = 1,
    Fragment = 8,
    Compute = 2,
    Transfer = 4,

    Raster = Vertex | Fragment, // 9,
    AllBarriers = 0x7FFF,       // all flags set
    NoBarrier = 0x8000,
};
RUNIC_RENDERER_FLAGS(BarrierMask);

enum class InitialAction : std::uint8_t {
    Load,
    Clear,
    Discard,
    Max,
    ClearRegion = Clear,
    ClearRegionContinue = Clear,
    Keep = Load,
    Drop = Discard,
    Continue = Load,
};

enum class FinalAction : std::uint8_t {
    Store,
    Discard,
    Max,
    Read = Store,
    Continue = Store,
};

// ---- uniforms ----------------------------------------------------------------------------------------------------

struct Uniform {
    UniformType uniformType = UniformType::StorageImage;
    std::uint32_t binding = 0; // Binding index as specified in shader.
    // This flag specifies that this is an immutable sampler to be set when creating pipeline layout.
    bool immutableSampler = false;

  private:
    // In most cases only one ID is provided per binding, so avoid allocating memory unnecessarily for performance.
    Core::Rid m_Id;               // If only one is provided, this is used.
    std::vector<Core::Rid> m_Ids; // If multiple ones are provided, this is used instead.

  public:
    std::uint32_t GetIdCount() const { return (m_Id.IsValid() ? 1 : static_cast<std::uint32_t>(m_Ids.size())); }

    Core::Rid GetId(std::uint32_t idx) const;
    void SetId(std::uint32_t idx, Core::Rid id);

    void AppendId(Core::Rid id) {
        if (m_Ids.empty()) {
            if (m_Id == Core::Rid()) {
                m_Id = id;
            } else {
                m_Ids.push_back(m_Id);
                m_Ids.push_back(id);
                m_Id = Core::Rid();
            }
        } else {
            m_Ids.push_back(id);
        }
    }

    void ClearIds() {
        m_Id = Core::Rid();
        m_Ids.clear();
    }

    Uniform(UniformType type, int bindingIndex, Core::Rid id) {
        uniformType = type;
        binding = bindingIndex;
        m_Id = id;
    }
    Uniform(UniformType type, int bindingIndex, const std::vector<Core::Rid> &ids) {
        uniformType = type;
        binding = bindingIndex;
        m_Ids = ids;
    }
    Uniform() = default;
};

using PipelineImmutableSampler = Uniform;

// ---- pipelines ---------------------------------------------------------------------------------------------------

struct PipelineShader {
    ShaderId shader;
    std::vector<PipelineSpecializationConstant> specializationConstants;

    bool IsValid() const { return shader.IsValid(); }
};

struct HitGroup {
    PipelineShader closestHitShader;
    PipelineShader anyHitShader;
    PipelineShader intersectionShader;
};

// ---- acceleration structures -------------------------------------------------------------------------------------

struct AccelerationStructureGeometry {
    AccelerationStructureGeometryFlags flags = AccelerationStructureGeometryFlags::None;
    BufferId vertexBuffer;
    std::uint32_t vertexOffset = 0;
    std::uint32_t vertexStride = 0;
    std::uint32_t vertexCount = 0;
    DataFormat vertexFormat = DataFormat::Undefined;
    BufferId indexBuffer;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
};

using HitShaderBindingTableRange = std::int64_t;

// Godot's default instance mask: every ray hits it.
inline constexpr std::uint8_t kInstanceMaskAll = 0xFF;

struct AccelerationStructureInstance {
    Math::Basis basis; // Godot's Transform3D: the basis and the origin
    Math::Vec3 origin{0.0f};
    std::uint32_t id = 0;
    std::uint8_t mask = kInstanceMaskAll;
    HitShaderBindingTableRange hitSbtRange = 0;
    AccelerationStructureInstanceFlags flags = AccelerationStructureInstanceFlags::None;
    AccelerationStructureId blas;
};

// ---- draw lists --------------------------------------------------------------------------------------------------

enum class DrawFlags : std::uint32_t {
    DefaultAll = 0,
    ClearColor0 = (1 << 0),
    ClearColor1 = (1 << 1),
    ClearColor2 = (1 << 2),
    ClearColor3 = (1 << 3),
    ClearColor4 = (1 << 4),
    ClearColor5 = (1 << 5),
    ClearColor6 = (1 << 6),
    ClearColor7 = (1 << 7),
    ClearColorMask = 0xFF,
    ClearColorAll = ClearColorMask,
    IgnoreColor0 = (1 << 8),
    IgnoreColor1 = (1 << 9),
    IgnoreColor2 = (1 << 10),
    IgnoreColor3 = (1 << 11),
    IgnoreColor4 = (1 << 12),
    IgnoreColor5 = (1 << 13),
    IgnoreColor6 = (1 << 14),
    IgnoreColor7 = (1 << 15),
    IgnoreColorMask = 0xFF00,
    IgnoreColorAll = IgnoreColorMask,
    ClearDepth = (1 << 16),
    IgnoreDepth = (1 << 17),
    ClearStencil = (1 << 18),
    IgnoreStencil = (1 << 19),
    ClearAll = ClearColorAll | ClearDepth | ClearStencil,
    IgnoreAll = IgnoreColorAll | IgnoreDepth | IgnoreStencil
};
RUNIC_RENDERER_FLAGS(DrawFlags);

// ---- memory ------------------------------------------------------------------------------------------------------

enum class MemoryType : std::uint8_t { Textures, Buffers, Total };

// ---- device creation ---------------------------------------------------------------------------------------------

// Godot's RenderingDeviceEnums::DeviceType (rendering_device_enums.h), in its order, which is VkPhysicalDeviceType's.
enum class DeviceKind : std::uint8_t { Other, Integrated, Discrete, Virtual, Cpu };

// The Khronos validation layer (VK_LAYER_KHRONOS_validation) with synchronization validation (Godot's
// --gpu-validation).
enum class Validation : std::uint8_t {
    Off,
    IfAvailable, // on when the layer is installed; a note in the log when it is not
    Required,    // Create fails without the layer
};

#ifdef NDEBUG
inline constexpr Validation kDefaultValidation = Validation::Off;
#else
inline constexpr Validation kDefaultValidation = Validation::IfAvailable;
#endif

// Which GPU to use when several can draw (Godot's OS::get_user_prefers_integrated_gpu). An environment variable
// overrides it for a run, as Godot's --gpu-index does: RUNIC_GPU=<index in the order the log lists them>.
enum class DevicePreference : std::uint8_t { Discrete, Integrated };

inline constexpr std::string_view kGpuIndexVariable = "RUNIC_GPU";

// Godot's project settings the device reads, with Godot's defaults (core/config/project_settings.cpp).
inline constexpr std::uint32_t kDefaultFrameQueueSize = 2;              // rendering_device/vsync/frame_queue_size
inline constexpr std::uint32_t kDefaultSwapchainImageCount = 3;         // rendering_device/vsync/swapchain_image_count
inline constexpr std::uint32_t kDefaultMaxTimestampQueryElements = 256; // debug/settings/profiler/...
inline constexpr std::uint32_t kDefaultStagingBufferBlockSizeKb = 256;  // rendering_device/staging_buffer/...
inline constexpr std::uint32_t kDefaultStagingBufferMaxSizeMb = 128;
inline constexpr std::uint32_t kDefaultTextureUploadRegionSizePx = 64;
inline constexpr std::uint32_t kDefaultTextureDownloadRegionSizePx = 64;
inline constexpr bool kDefaultPipelineCacheEnable = true;           // rendering_device/pipeline_cache/enable
inline constexpr float kDefaultPipelineCacheSaveChunkSizeMb = 3.0f; // rendering_device/pipeline_cache/...
inline constexpr std::string_view kDefaultApplicationName = "RunicEngine";

// The values Godot writes as default arguments, named.
// A buffer read from its start (offset), to its end (size 0).
inline constexpr std::uint32_t kBufferStart = 0;
inline constexpr std::uint32_t kToBufferEnd = 0;
inline constexpr std::uint32_t kSingleMipmap = 1;
// A slice's layers: 0 takes as many as the slice type has (one, or six for a cubemap).
inline constexpr std::uint32_t kSliceTypeLayers = 0;
// A framebuffer format's or a pipeline's first (or only) pass.
inline constexpr std::uint32_t kFirstPass = 0;
// A label's color when none is given.
inline const LabelColor kWhiteLabelColor = LabelColor(1.0f, 1.0f, 1.0f, 1.0f);
// What a draw list clears the depth and stencil attachments to, when it clears them.
inline constexpr float kDefaultClearDepth = 1.0f;
inline constexpr std::uint32_t kDefaultClearStencil = 0;
// No breadcrumb: Godot's breadcrumbs mark the commands a lost device was running.
inline constexpr std::uint32_t kNoBreadcrumb = 0;
inline constexpr std::uint32_t kSingleInstance = 1;
// A draw without procedural vertices takes its vertices from the bound vertex array.
inline constexpr std::uint32_t kNoProceduralVertices = 0;
inline constexpr std::uint32_t kSingleDraw = 1;
// An indirect draw's commands packed one after the other.
inline constexpr std::uint32_t kPackedStride = 0;
inline constexpr std::uint64_t kFirstDriverResourceIndex = 0;
// SwapBuffers's present: the screens prepared this frame are shown (RenderingServer's swap_buffers(true)).
inline constexpr bool kPresentScreens = true;
// DrawListDraw's useIndices: the bound index array gives the vertices, or the vertex array (or procedural count).
inline constexpr bool kUseIndices = true;
inline constexpr bool kNoIndices = false;

// Godot's rendering methods (its rendering/renderer/rendering_method setting, OS::get_current_rendering_method): the
// device names its pipeline cache file after the method and logs it.
inline constexpr std::string_view kRenderingMethodForwardPlus = "forward_plus";
inline constexpr std::string_view kRenderingMethodMobile = "mobile";
// Godot's rendering drivers (OS::get_current_rendering_driver_name); Runic has Vulkan's.
inline constexpr std::string_view kRenderingDriverVulkan = "vulkan";

// What Godot's RenderingDevice reads from its project settings, its command line, the OS and the Engine singleton,
// given by the program instead.
struct RenderDeviceSpec {
    std::string applicationName = std::string(kDefaultApplicationName);
    Validation validation = kDefaultValidation;
    DevicePreference preference = DevicePreference::Discrete;
    // The main window (Godot's p_main_window), when the device has one: its surface extensions are enabled and the
    // chosen GPU must present to it. A device without a window renders offscreen only.
    Window::Window *window = nullptr;
    // Godot's WorkerThreadPool: the render graph's secondary command buffers and the pipeline cache's saves run on
    // it. Without one they run on the calling thread.
    Core::WorkerPool *workerPool = nullptr;
    // The folder the pipeline cache is kept in between runs (Godot's user://vulkan/); the device names the file after
    // the rendering method and the device, as Godot does. Empty: no cache file. Only a device made for a window keeps
    // one (Godot's main instance).
    std::filesystem::path pipelineCachePath;
    // The folder the compiled shaders are kept in between runs (Godot's Engine::get_shader_cache_path, user:// by
    // default); the compositor gives it to ShaderRD, which keeps them in its shader_cache folder. Empty: no shader
    // cache.
    std::filesystem::path shaderCachePath;
    // Godot's OS::get_current_rendering_method.
    std::string renderingMethod = std::string(kRenderingMethodForwardPlus);
    // Godot's OS::get_current_rendering_driver_name, which ShaderRD defines in every shader (RENDER_DRIVER_VULKAN).
    std::string renderingDriver = std::string(kRenderingDriverVulkan);
    // Godot's Engine::is_editor_hint, which names the editor's own pipeline cache.
    bool editorHint = false;
    // Godot's --generate-spirv-debug-info.
    bool generateSpirvDebugInfo = false;
    std::uint32_t frameQueueSize = kDefaultFrameQueueSize;
    std::uint32_t swapchainImageCount = kDefaultSwapchainImageCount;
    std::uint32_t maxTimestampQueryElements = kDefaultMaxTimestampQueryElements;
    std::uint32_t stagingBufferBlockSizeKb = kDefaultStagingBufferBlockSizeKb;
    std::uint32_t stagingBufferMaxSizeMb = kDefaultStagingBufferMaxSizeMb;
    std::uint32_t textureUploadRegionSizePx = kDefaultTextureUploadRegionSizePx;
    std::uint32_t textureDownloadRegionSizePx = kDefaultTextureDownloadRegionSizePx;
    bool pipelineCacheEnable = kDefaultPipelineCacheEnable;
    float pipelineCacheSaveChunkSizeMb = kDefaultPipelineCacheSaveChunkSizeMb;
};

// What the validation layer reported since the device was created (every message is also logged): a Runic addition
// the tests read.
struct ValidationReport {
    bool enabled = false; // the validation layer was found and is checking the device
    std::uint32_t errors = 0;
    std::uint32_t warnings = 0;
    std::string firstMessage; // the first error or warning, for a test's failure message
};

// Godot's RenderingDevice, public: every function Godot's class offers its users, in Godot's order, forwarding to
// Godot's whole class (Detail::RenderingDevice, private to the module). What stays on the Renderer's side: the
// functions that take the device's own records (a texture's shared fallback, its pending clears...), the driver and
// context getters, the driver callbacks (they take the driver), and Godot's frame steps (_begin_frame,
// _flush_and_stall_for_all_frames...), which only Godot's own server calls. Godot's initialize and finalize are Create
// and the destructor.
//
// Runic additions: Create (what Godot's DisplayServer does: the context, the main window's surface and screen, then
// the device), WindowCreate and WindowDestroy (a further window's surface and screen, as Godot's DisplayServer's
// create_sub_window and delete_sub_window), ValidationMessages, and SetEngineFramesDrawn (Godot reads
// Engine::get_frames_drawn). A screen reads its window's size before it prepares (Godot's DisplayServer tells the
// context when a window is resized).
class RenderDevice {
  public:
    // Opens Vulkan (through the loader found at run time), picks a GPU and creates the device. With spec.window, the
    // window's surface and screen are made first (kMainWindowId) and the GPU must present to it. Fails when no Vulkan
    // loader or no GPU (that presents to the window, when given) is found.
    static Core::Result<std::unique_ptr<RenderDevice>> Create(const RenderDeviceSpec &spec);
    // Frees the windows' screens and surfaces, then finalizes the device (Godot's finalize: waits for the GPU, saves
    // the pipeline cache, reports what was not freed and frees it).
    ~RenderDevice();
    RenderDevice(const RenderDevice &) = delete;
    RenderDevice &operator=(const RenderDevice &) = delete;

    // A further window's surface and screen (Godot's DisplayServer::create_sub_window). The window must outlive them:
    // WindowDestroy, or the device's destruction, frees them.
    Core::Result<void> WindowCreate(WindowId window, const Window::Window &osWindow);
    void WindowDestroy(WindowId window);

    // What the validation layer reported since the device was created (every message is also logged).
    ValidationReport ValidationMessages() const;

    // Godot's whole class, for the Renderer's own code (Source/): its header is private to the module.
    Detail::RenderingDevice &GetRenderingDevice() const;

    /***************************/
    /**** BUFFER MANAGEMENT ****/
    /***************************/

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

    /*****************/
    /**** TEXTURE ****/
    /*****************/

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

    /*************/
    /**** VRS ****/
    /*************/

    VrsMethod VrsGetMethod() const;
    DataFormat VrsGetFormat() const;
    Math::IVec2 VrsGetTexelSize() const;

    /*********************/
    /**** FRAMEBUFFER ****/
    /*********************/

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

    SamplerId SamplerCreate(const SamplerState &state);
    bool SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter samplerFilter) const;

    /**********************/
    /**** VERTEX ARRAY ****/
    /**********************/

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

    /****************/
    /**** SHADER ****/
    /****************/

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
    bool HasFeature(const Feature feature) const;
    std::vector<std::uint8_t> ShaderCompileSpirvFromSource(ShaderStage stage, const std::string &sourceCode,
                                                           ShaderLanguage language = ShaderLanguage::Glsl,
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
    bool IsPipelineCacheEnabled() const;

    /****************/
    /**** SCREEN ****/
    /****************/

    Core::Result<void> ScreenCreate(WindowId screen = kMainWindowId);
    Core::Result<void> ScreenPrepareForDrawing(WindowId screen = kMainWindowId);
    int ScreenGetWidth(WindowId screen = kMainWindowId) const;
    int ScreenGetHeight(WindowId screen = kMainWindowId) const;
    int ScreenGetPreRotationDegrees(WindowId screen = kMainWindowId) const;
    FramebufferFormatId ScreenGetFramebufferFormat(WindowId screen = kMainWindowId) const;
    ColorSpace ScreenGetColorSpace(WindowId screen = kMainWindowId) const;
    bool ScreenGetHdrOutputSupported(WindowId screen = kMainWindowId) const;
    Core::Result<void> ScreenFree(WindowId screen = kMainWindowId);

    /********************************/
    /**** ACCELERATION STRUCTURE ****/
    /********************************/

    AccelerationStructureId BlasCreate(std::span<const Renderer::AccelerationStructureGeometry> geometries,
                                       AccelerationStructureFlags flags);
    AccelerationStructureId TlasCreate(std::uint32_t maxInstanceCount, AccelerationStructureFlags flags);
    Core::Result<void> BlasBuild(AccelerationStructureId blas);
    Core::Result<void> TlasBuild(AccelerationStructureId tlas,
                                 std::span<const Renderer::AccelerationStructureInstance> instances);

    /**********************************/
    /**** HIT SHADER BINDING TABLE ****/
    /**********************************/

    HitSbtId HitSbtCreate(RaytracingPipelineId raytracingPipeline, std::uint32_t initialHitGroupCapacity);
    Core::Result<void> HitSbtSetPipeline(HitSbtId hitSbt, RaytracingPipelineId raytracingPipeline);
    HitShaderBindingTableRange HitSbtRangeAlloc(HitSbtId hitSbt, std::uint32_t hitGroupCount);
    Core::Result<void> HitSbtRangeFree(HitSbtId hitSbt, HitShaderBindingTableRange range);
    Core::Result<void> HitSbtRangeUpdate(HitSbtId hitSbt, HitShaderBindingTableRange range,
                                         std::uint32_t hitGroupOffset, std::span<const std::uint32_t> hitGroupIndices);

    /*************************/
    /**** DRAW LISTS (II) ****/
    /*************************/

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

    /**************************/
    /**** RAYTRACING LISTS ****/
    /**************************/

    RaytracingListId RaytracingListBegin();
    void RaytracingListBindRaytracingPipeline(RaytracingListId list, RaytracingPipelineId raytracingPipeline);
    void RaytracingListBindUniformSet(RaytracingListId list, UniformSetId uniformSet, std::uint32_t index);
    void RaytracingListSetPushConstant(RaytracingListId list, const void *data, std::uint32_t dataSize);
    void RaytracingListTraceRays(RaytracingListId list, std::uint32_t raygenShaderIndex, HitSbtId hitSbt,
                                 std::uint32_t width, std::uint32_t height, std::uint32_t depth);
    void RaytracingListEnd();

    /***********************/
    /**** COMPUTE LISTS ****/
    /***********************/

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

    /**************************/
    /**** FRAME MANAGEMENT ****/
    /**************************/

    bool HasPendingResourcesForProcessing() const;
    void SetMaxFps(int maxFps);
    void FreeRid(Core::Rid rid);
    void TextureReplaceRid(TextureId oldTexture, TextureId newTexture);
    // Godot's Engine::get_frames_drawn, which tags a frame's timestamps: the caller's frame count (D61).
    void SetEngineFramesDrawn(std::uint64_t framesDrawn);

    /****************/
    /**** TIMING ****/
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
    std::uint64_t GetFramesDrawn() const;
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

    // A device of its own on the same GPU (Godot's create_local_device): it renders offscreen, and Submit and Sync
    // run its frames. It must not outlive this device.
    std::unique_ptr<RenderDevice> CreateLocalDevice();

  private:
    RenderDevice(std::unique_ptr<Detail::ContextDriver> ownedContext, Detail::ContextDriver *context,
                 std::unique_ptr<Detail::RenderingDevice> device);
    // Godot's DisplayServer tells the context a window's size when it changes; here the screen reads it.
    void WindowUpdateSize(WindowId window);

    std::unique_ptr<Detail::ContextDriver> m_OwnedContext; // the context Create made (none for a local device)
    Detail::ContextDriver *m_Context = nullptr;
    std::unique_ptr<Detail::RenderingDevice> m_Device;
    // The windows whose surfaces and screens this device made, as Godot's DisplayServer keeps them.
    std::unordered_map<WindowId, const Window::Window *> m_Windows;
};

// Frees id when the device still holds it, and clears it. Godot's code checks rid.is_valid() before free_rid, and the
// type's *_is_valid (uniform_set_is_valid, render_pipeline_is_valid...) for what a freed resource takes with it: a
// texture's framebuffers and uniform sets, a shader's pipelines and uniform sets, a buffer's uniform sets.
template <class Id> void FreeRidIfValid(RenderDevice &device, Id &id) {
    bool held = static_cast<bool>(id);
    if constexpr (std::is_same_v<Id, UniformSetId>) {
        held = held && device.UniformSetIsValid(id);
    } else if constexpr (std::is_same_v<Id, TextureId>) {
        held = held && device.TextureIsValid(id);
    } else if constexpr (std::is_same_v<Id, FramebufferId>) {
        held = held && device.FramebufferIsValid(id);
    } else if constexpr (std::is_same_v<Id, RenderPipelineId>) {
        held = held && device.RenderPipelineIsValid(id);
    } else if constexpr (std::is_same_v<Id, ComputePipelineId>) {
        held = held && device.ComputePipelineIsValid(id);
    } else if constexpr (std::is_same_v<Id, RaytracingPipelineId>) {
        held = held && device.RaytracingPipelineIsValid(id);
    }
    if (held) {
        device.FreeRid(id);
    }
    id = Id();
}

} // namespace Runic::Renderer
