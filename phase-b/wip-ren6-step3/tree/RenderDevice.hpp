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
    std::uint32_t GetIdCount() const {
        return (m_Id.IsValid() ? 1 : static_cast<std::uint32_t>(m_Ids.size()));
    }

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
inline constexpr std::uint32_t kDefaultFrameQueueSize = 2;       // rendering_device/vsync/frame_queue_size
inline constexpr std::uint32_t kDefaultSwapchainImageCount = 3;  // rendering_device/vsync/swapchain_image_count
inline constexpr std::uint32_t kDefaultMaxTimestampQueryElements = 256; // debug/settings/profiler/...
inline constexpr std::uint32_t kDefaultStagingBufferBlockSizeKb = 256;  // rendering_device/staging_buffer/...
inline constexpr std::uint32_t kDefaultStagingBufferMaxSizeMb = 128;
inline constexpr std::uint32_t kDefaultTextureUploadRegionSizePx = 64;
inline constexpr std::uint32_t kDefaultTextureDownloadRegionSizePx = 64;
inline constexpr bool kDefaultPipelineCacheEnable = true;             // rendering_device/pipeline_cache/enable
inline constexpr float kDefaultPipelineCacheSaveChunkSizeMb = 3.0f;   // rendering_device/pipeline_cache/...
inline constexpr std::string_view kDefaultApplicationName = "RunicEngine";

// Godot's rendering methods (its rendering/renderer/rendering_method setting, OS::get_current_rendering_method): the
// device names its pipeline cache file after the method and logs it.
inline constexpr std::string_view kRenderingMethodForwardPlus = "forward_plus";
inline constexpr std::string_view kRenderingMethodMobile = "mobile";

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
    // Godot's OS::get_current_rendering_method.
    std::string renderingMethod = std::string(kRenderingMethodForwardPlus);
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
    std::uint32_t errors = 0;
    std::uint32_t warnings = 0;
    std::string firstMessage; // the first error or warning, for a test's failure message
};

} // namespace Runic::Renderer
