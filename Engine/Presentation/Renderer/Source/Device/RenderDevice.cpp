/**************************************************************************/
/*  rendering_device.cpp                                                  */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device.cpp; rewritten in Runic types.

#include "RenderDevice.hpp"

#include "Boundary/WindowSurfaces.hpp"
#include "Device/DeviceResources.hpp"
#include "Device/ShaderContainer.hpp"
#include "Drivers/Vulkan/VulkanContext.hpp"
#include "Drivers/Vulkan/VulkanDriver.hpp"
#include "Shaders/ShaderReflection.hpp"

#include "Log.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>

namespace Runic::Renderer {

using namespace Detail;
using Usage = RenderGraph::ResourceUsage;

namespace {

constexpr bool kReorderCommands = true; // Godot's RENDER_GRAPH_REORDER
// Godot's _flush_and_stall_for_all_frames(p_begin_frame) and _execute_frame(p_present).
constexpr bool kBeginFrame = true;
constexpr bool kDontBeginFrame = false;
constexpr bool kDontPresent = false;
constexpr bool kFullBarriers = false;   // Godot's RENDER_GRAPH_FULL_BARRIERS, a debugging aid
// A swapchain keeps one image more than the frames in flight, so acquiring rarely waits.
constexpr std::uint32_t kExtraSwapChainImages = 1;
constexpr float kNoClear = 0.0f;
constexpr std::uint32_t kNoStencil = 0;
constexpr std::uint32_t kOneView = 1; // a render pass draws one view (no multiview)
constexpr std::uint32_t kFirstSubpass = 0;
constexpr int kNoLinearPool = -1; // Godot's linear uniform set pools are not used yet (step 3)
constexpr std::uint32_t kFirstMipmap = 0;
constexpr std::uint32_t kMinFramesInFlight = 1;
constexpr std::uint64_t kBufferStart = 0;
constexpr std::size_t kOneItem = 1;         // a span over a single value
constexpr std::size_t kComputeStageCount = 1; // a compute shader is its one stage
constexpr std::uint32_t kNoImages = 0;
constexpr std::int32_t kOrigin = 0;
// The pipeline cache is written beside its file first, then renamed over it, so a crash mid-write
// never leaves half a cache.
constexpr std::string_view kPartialCacheSuffix = ".partial";

constexpr PipelineStages kRenderPipelineStages =
    PipelineStages::VertexInput | PipelineStages::VertexShader | PipelineStages::FragmentShader |
    PipelineStages::EarlyFragmentTests | PipelineStages::LateFragmentTests | PipelineStages::ColorAttachmentOutput;

const char *KindName(DeviceKind kind) {
    switch (kind) {
    case DeviceKind::Discrete: return "discrete";
    case DeviceKind::Integrated: return "integrated";
    case DeviceKind::Virtual: return "virtual";
    case DeviceKind::Cpu: return "cpu";
    case DeviceKind::Other: return "other";
    }
    return "other";
}

// The GPU index RUNIC_GPU names, when it is set to a number.
std::optional<std::size_t> GpuIndexFromEnvironment() {
    const std::string name(kGpuIndexVariable);
    const char *value = std::getenv(name.c_str());
    if (value == nullptr) {
        return std::nullopt;
    }
    std::size_t index = 0;
    const char *end = value + std::strlen(value);
    const auto [ptr, error] = std::from_chars(value, end, index);
    if (error != std::errc() || ptr != end) {
        RUNIC_LOG_WARNING("RUNIC: renderer: {}={} is not a GPU index; ignored", name, value);
        return std::nullopt;
    }
    return index;
}

// Godot's _get_device_type_score: the device the type prefers scores higher (the user's preference picks between an
// integrated and a discrete GPU).
std::uint32_t DeviceTypeScore(DeviceKind kind, DevicePreference preference) {
    constexpr std::uint32_t kPreferredGpu = 5;
    constexpr std::uint32_t kOtherGpu = 4;
    constexpr std::uint32_t kVirtualGpu = 3;
    constexpr std::uint32_t kCpuDevice = 2;
    constexpr std::uint32_t kOtherDevice = 1;
    const bool preferIntegrated = preference == DevicePreference::Integrated;
    switch (kind) {
    case DeviceKind::Integrated:
        return preferIntegrated ? kPreferredGpu : kOtherGpu;
    case DeviceKind::Discrete:
        return preferIntegrated ? kOtherGpu : kPreferredGpu;
    case DeviceKind::Virtual:
        return kVirtualGpu;
    case DeviceKind::Cpu:
        return kCpuDevice;
    case DeviceKind::Other:
        return kOtherDevice;
    }
    return kOtherDevice;
}

// Phase A's buffer usage as the driver's bits (step 3 brings Godot's buffer functions, which choose them). Godot's
// device makes every buffer a copy source and destination: its updates and reads go through staging copies.
DriverBufferUsage DriverUsageOf(BufferUsage usage) {
    DriverBufferUsage bits = DriverBufferUsage::TransferFrom | DriverBufferUsage::TransferTo;
    const auto add = [&](BufferUsage from, DriverBufferUsage to) {
        if (HasAll(usage, from)) {
            bits = bits | to;
        }
    };
    add(BufferUsage::CopyFrom, DriverBufferUsage::TransferFrom);
    add(BufferUsage::CopyTo, DriverBufferUsage::TransferTo);
    add(BufferUsage::Uniform, DriverBufferUsage::Uniform);
    add(BufferUsage::Storage, DriverBufferUsage::Storage);
    add(BufferUsage::Vertex, DriverBufferUsage::Vertex);
    add(BufferUsage::Index, DriverBufferUsage::Index);
    add(BufferUsage::Indirect, DriverBufferUsage::Indirect);
    return bits;
}

// Godot's RD::TextureFormat of a texture spec.
TextureFormat TextureFormatOf(const TextureSpec &spec) {
    TextureFormat format;
    format.format = spec.format;
    format.width = spec.size.width;
    format.height = spec.size.height;
    format.depth = spec.depth;
    format.arrayLayers = spec.arrayLayers;
    format.mipmaps = spec.mipmaps;
    format.textureType = spec.type;
    format.usageBits = static_cast<std::uint32_t>(spec.usage);
    format.shareableFormats = spec.viewFormats;
    return format;
}

// Godot's Texture::barrier_range for a whole texture: depth (and stencil) for a depth attachment, else color.
TextureSubresourceRange BarrierRangeOf(const TextureSpec &spec) {
    TextureSubresourceRange range;
    if (HasAll(spec.usage, TextureUsage::DepthStencilAttachment)) {
        range.aspect = TextureAspectBits::Depth;
        if (FormatHasStencil(spec.format)) {
            range.aspect = range.aspect | TextureAspectBits::Stencil;
        }
    } else {
        range.aspect = TextureAspectBits::Color;
    }
    range.baseMipmap = kFirstMipmap;
    range.mipmapCount = spec.mipmaps;
    range.baseLayer = 0;
    range.layerCount = spec.arrayLayers;
    return range;
}

// One layer of a texture's first mipmap as a copy region, tightly packed (a row pitch of 0).
BufferTextureCopyRegion LayerCopyRegion(const TextureSpec &spec, std::uint32_t layer) {
    constexpr std::uint64_t kTightRows = 0;
    const std::uint32_t slices = spec.type == TextureType::Texture3D ? spec.depth : 1;
    BufferTextureCopyRegion region;
    region.bufferOffset = 0;
    region.rowPitch = kTightRows;
    region.textureSubresource.aspect = FormatHasDepth(spec.format) ? TextureAspect::Depth : TextureAspect::Color;
    region.textureSubresource.layer = layer;
    region.textureSubresource.mipmap = kFirstMipmap;
    region.textureRegionSize = {static_cast<std::int32_t>(spec.size.width), static_cast<std::int32_t>(spec.size.height),
                                static_cast<std::int32_t>(slices)};
    return region;
}

// Phase A's specialization constants as the driver takes them: the value's 32 bits.
std::vector<PipelineSpecializationConstant> DriverConstantsOf(std::span<const SpecializationConstant> constants) {
    std::vector<PipelineSpecializationConstant> driverConstants;
    for (const SpecializationConstant &constant : constants) {
        PipelineSpecializationConstant driverConstant;
        driverConstant.type = SpecializationConstantType::Int;
        driverConstant.constantId = constant.constantId;
        driverConstant.intValue = constant.bits;
        driverConstants.push_back(driverConstant);
    }
    return driverConstants;
}

bool SameAttributes(const std::vector<VertexAttribute> &a, const std::vector<VertexAttribute> &b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const VertexAttribute &x, const VertexAttribute &y) {
        return x.location == y.location && x.format == y.format && x.offset == y.offset && x.binding == y.binding &&
               x.stride == y.stride && x.frequency == y.frequency;
    });
}

Usage UsageOf(const UniformBinding &binding) {
    switch (binding.type) {
    case UniformType::UniformBuffer: return Usage::UniformBufferRead;
    case UniformType::StorageBuffer: return binding.writable ? Usage::StorageBufferReadWrite : Usage::StorageBufferRead;
    case UniformType::StorageImage: return binding.writable ? Usage::StorageImageReadWrite : Usage::StorageImageRead;
    case UniformType::Texture:
    case UniformType::SamplerWithTexture:
        return Usage::TextureSample;
    case UniformType::Sampler:
        break; // a sampler is no graph resource
    case UniformType::TextureBuffer:
    case UniformType::SamplerWithTextureBuffer:
    case UniformType::ImageBuffer:
    case UniformType::InputAttachment:
    case UniformType::UniformBufferDynamic:
    case UniformType::StorageBufferDynamic:
    case UniformType::AccelerationStructure:
        break; // the device makes no such uniform yet: REN-6 checkpoint 1, step 3 (rendering_device)
    }
    return Usage::None;
}

bool TakesBuffer(UniformType type) { return type == UniformType::UniformBuffer || type == UniformType::StorageBuffer; }
bool TakesTextures(UniformType type) {
    return type == UniformType::StorageImage || type == UniformType::Texture || type == UniformType::SamplerWithTexture;
}
bool TakesSamplers(UniformType type) { return type == UniformType::Sampler || type == UniformType::SamplerWithTexture; }

// A uniform's elements: its arrays, or its one texture or sampler.
std::vector<TextureId> TexturesOf(const Uniform &uniform) {
    return !uniform.textures.empty() ? uniform.textures : std::vector<TextureId>{uniform.texture};
}
std::vector<SamplerId> SamplersOf(const Uniform &uniform) {
    return !uniform.samplers.empty() ? uniform.samplers : std::vector<SamplerId>{uniform.sampler};
}

// The pixels of one layer of a texture's first mipmap.
std::uint64_t LayerBytes(const TextureSpec &spec) {
    const std::uint64_t slices = spec.type == TextureType::Texture3D ? spec.depth : 1;
    return std::uint64_t{spec.size.width} * spec.size.height * slices * FormatPixelSize(spec.format);
}

std::uint32_t TextureLayers(const TextureSpec &spec) { return spec.arrayLayers; }

// The pipeline cache file's bytes (none when there is no file yet): Godot's _load_pipeline_cache.
std::vector<std::uint8_t> ReadPipelineCache(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::vector<std::uint8_t> data(bytes.size());
    std::memcpy(data.data(), bytes.data(), bytes.size());
    return data;
}

std::unique_ptr<RenderGraph::ResourceTracker> BufferTracker(DriverBufferId buffer) {
    auto tracker = std::make_unique<RenderGraph::ResourceTracker>();
    tracker->bufferDriverId = buffer;
    return tracker;
}

} // namespace

// The frame and list steps rendering_device.cpp keeps as private members; here they take the
// private state, so the public header names none of them.
static void BeginFrame(RenderDevice::Impl &d);
static void StallForAllFrames(RenderDevice::Impl &d);
static void EndFrame(RenderDevice::Impl &d);
static void ExecuteFrame(RenderDevice::Impl &d, bool present);
static void FlushAndStallForAllFrames(RenderDevice::Impl &d, bool beginFrame);
static void DeferFree(RenderDevice::Impl &d, std::function<void()> free);
static DriverRenderPassId RenderPassFor(RenderDevice::Impl &d, const FramebufferFormat &format, AttachmentLoad load,
                                        AttachmentLoad depthLoad);

// ---- creation and destruction ----------------------------------------------------------------------

RenderDevice::RenderDevice(std::unique_ptr<Impl> impl) : m_Impl(std::move(impl)) {}

Core::Result<std::unique_ptr<RenderDevice>> RenderDevice::Create(const RenderDeviceSpec &spec) {
    if (spec.framesInFlight < kMinFramesInFlight || spec.framesInFlight > kMaxFramesInFlight) {
        return Core::Fail(std::format("framesInFlight must be {} to {}", kMinFramesInFlight, kMaxFramesInFlight));
    }
    auto impl = std::make_unique<Impl>();
    impl->spec = spec;

    VulkanContextSpec contextSpec;
    contextSpec.applicationName = spec.applicationName;
    contextSpec.validation = spec.validation;
    if (spec.window != nullptr) {
        contextSpec.surfaceExtensions = WindowSurfaceExtensions();
    }
    impl->context = std::make_unique<VulkanContext>(std::move(contextSpec));
    if (auto initialized = impl->context->Initialize(); !initialized) {
        return initialized.GetError();
    }
    VulkanContext &vulkan = *impl->context;

    // The window's surface first: the GPU must present to it (Godot's main window surface).
    SurfaceId mainSurface;
    if (spec.window != nullptr) {
        auto created = CreateWindowSurface(*spec.window, vulkan.InstanceGet());
        if (!created) {
            return created.GetError();
        }
        const VkSurfaceKHR vkSurface = created.Value();
        mainSurface = vulkan.SurfaceCreate(&vkSurface);
        const Extent size = WindowDrawableSize(*spec.window);
        vulkan.SurfaceSetSize(mainSurface, size.width, size.height);
        impl->pendingWindow = spec.window;
        impl->pendingSurface = mainSurface;
    }

    // Godot's device choice: the GPU RUNIC_GPU names (Godot's --gpu-index), else the best type score among the
    // devices that present to the window.
    impl->driver = vulkan.DriverCreate();
    const std::uint32_t deviceCount = vulkan.DeviceGetCount();
    const std::optional<std::size_t> requested = GpuIndexFromEnvironment();
    const bool indexOutOfRange = requested && *requested >= deviceCount;
    const bool detectDevice = !requested || indexOutOfRange;
    if (indexOutOfRange) {
        RUNIC_LOG_WARNING("RUNIC: renderer: The specified GPU index {} is out of range on this system (0-{}). Falling "
                          "back to automatic device selection.",
                          *requested, deviceCount - 1);
    }
    constexpr std::uint32_t kNoDevice = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t deviceIndex = detectDevice ? kNoDevice : static_cast<std::uint32_t>(*requested);
    std::uint32_t deviceTypeScore = 0;
    for (std::uint32_t i = 0; i < deviceCount; i++) {
        const ContextDriver::Device &option = vulkan.DeviceGet(i);
        const bool presentSupported = mainSurface ? vulkan.DeviceSupportsPresent(i, mainSurface) : false;
        RUNIC_LOG_INFO("RUNIC: renderer: GPU {}: {} - {}, {}", i, option.name,
                       presentSupported ? "Supported" : "Unsupported", KindName(option.type));
        if (detectDevice && (presentSupported || !mainSurface)) {
            // If a window was specified, present must be supported by the device to be available as an option.
            const std::uint32_t optionScore = DeviceTypeScore(option.type, spec.preference);
            if (optionScore > deviceTypeScore) {
                deviceIndex = i;
                deviceTypeScore = optionScore;
            }
        }
    }
    const auto destroyPendingSurface = [&] {
        if (impl->pendingSurface) {
            vulkan.SurfaceDestroy(impl->pendingSurface);
            impl->pendingSurface = {};
        }
    };
    if (deviceIndex == kNoDevice) {
        destroyPendingSurface();
        return Core::Fail(deviceCount == 0
                              ? std::string("no Vulkan GPU found")
                              : std::string("None of the devices supports both graphics and present queues."));
    }

    if (auto initialized = impl->driver->Initialize(deviceIndex, spec.framesInFlight); !initialized) {
        destroyPendingSurface();
        return Core::Fail(std::format("Failed to initialize driver for device: {}", initialized.GetError().message));
    }

    // Godot's main queue: graphics and compute (either implies transfer), presenting to the window when one family can.
    const CommandQueueFamilyBits mainQueueBits = CommandQueueFamilyBits::Graphics | CommandQueueFamilyBits::Compute;
    impl->mainQueueFamily = impl->driver->CommandQueueFamilyGet(mainQueueBits, mainSurface);
    if (!impl->mainQueueFamily && mainSurface) {
        // If it was not possible to find a main queue that supports the surface, we attempt to get two different
        // queues instead.
        impl->mainQueueFamily = impl->driver->CommandQueueFamilyGet(mainQueueBits);
        impl->presentQueueFamily = impl->driver->CommandQueueFamilyGet(CommandQueueFamilyBits::None, mainSurface);
        if (!impl->presentQueueFamily) {
            destroyPendingSurface();
            return Core::Fail("no queue family presents to the window");
        }
    }
    if (!impl->mainQueueFamily) {
        destroyPendingSurface();
        return Core::Fail("no queue family draws and computes");
    }
    constexpr bool kIdentifyAsMainQueue = true;
    impl->mainQueue = impl->driver->CommandQueueCreate(impl->mainQueueFamily, kIdentifyAsMainQueue);
    if (impl->presentQueueFamily) {
        impl->presentQueue = impl->driver->CommandQueueCreate(impl->presentQueueFamily);
    } else {
        // Use main queue as the present queue.
        impl->presentQueue = impl->mainQueue;
        impl->presentQueueFamily = impl->mainQueueFamily;
    }
    if (!impl->mainQueue || !impl->presentQueue) {
        destroyPendingSurface();
        return Core::Fail("the device's queues could not be created");
    }

    impl->graph = std::make_unique<RenderGraph>(*impl->driver);

    const ContextDriver::Device &chosen = vulkan.DeviceGet(deviceIndex);
    impl->info.name = chosen.name;
    impl->info.apiVersion = impl->driver->GetApiVersion();
    impl->info.kind = chosen.type;
    impl->info.validation = vulkan.ValidationEnabled();
    impl->info.debugLabels = vulkan.IsDebugUtilsEnabled();
    // Godot's pipeline cache: made only with a file to keep it in; its startup size is recorded.
    if (!spec.pipelineCachePath.empty()) {
        impl->pipelineCacheEnabled = impl->driver->PipelineCacheCreate(ReadPipelineCache(spec.pipelineCachePath));
        if (impl->pipelineCacheEnabled) {
            impl->info.pipelineCacheSize = impl->driver->PipelineCacheQuerySize();
        }
    }

    impl->frames.resize(spec.framesInFlight);
    for (DeviceFrame &frame : impl->frames) {
        // Create command pool, command buffers, semaphores and fences.
        frame.commandPool = impl->driver->CommandPoolCreate(impl->mainQueueFamily, CommandBufferType::Primary);
        frame.commandBuffer =
            frame.commandPool ? impl->driver->CommandBufferCreate(frame.commandPool) : DriverCommandBufferId();
        frame.semaphore = impl->driver->SemaphoreCreate();
        frame.fence = impl->driver->FenceCreate();
        if (!frame.commandPool || !frame.commandBuffer || !frame.semaphore || !frame.fence) {
            destroyPendingSurface();
            return Core::Fail("the device's frames could not be created");
        }
    }

    RUNIC_LOG_INFO("RUNIC: renderer: {} (Vulkan {}), {} frames in flight, validation {}, debug labels {}",
                   impl->info.name, impl->info.apiVersion, spec.framesInFlight, impl->info.validation ? "on" : "off",
                   impl->info.debugLabels ? "on" : "off");

    std::unique_ptr<RenderDevice> device(new RenderDevice(std::move(impl)));
    BeginFrame(*device->m_Impl);
    return device;
}

RenderDevice::~RenderDevice() {
    Impl &d = *m_Impl;
    DeviceDriver &driver = *d.driver;
    // Godot's finalize: wait for all frames to have finished rendering (the frame being recorded is submitted too, so
    // the queue's last presents are known to be done before the swap chains are freed).
    FlushAndStallForAllFrames(d, kDontBeginFrame);
    if (d.pipelineCacheEnabled) {
        if (auto saved = SavePipelineCache(); !saved) {
            RUNIC_LOG_WARNING("RUNIC: renderer: {}", saved.GetError().message);
        }
        driver.PipelineCacheFree();
    }
    for (DeviceFrame &frame : d.frames) {
        for (auto &free : frame.pendingFrees) {
            free();
        }
        frame.pendingFrees.clear();
    }
    d.screens.Drain([&](DeviceScreen &screen) {
        driver.SwapChainFree(screen.swapChain);
        d.context->SurfaceDestroy(screen.surface);
    });
    if (d.pendingSurface) {
        d.context->SurfaceDestroy(d.pendingSurface);
    }
    d.uniformSets.Drain([&](DeviceUniformSet &set) { driver.UniformSetFree(set.driver); });
    d.renderPipelines.Drain([&](DeviceRenderPipeline &pipeline) { driver.PipelineFree(pipeline.driver); });
    d.computePipelines.Drain([&](DeviceComputePipeline &pipeline) { driver.PipelineFree(pipeline.driver); });
    d.framebuffers.Drain([&](DeviceFramebuffer &framebuffer) { driver.FramebufferFree(framebuffer.driver); });
    d.shaders.Drain([&](DeviceShader &shader) { driver.ShaderFree(shader.driver); });
    // Views before the textures they show.
    std::vector<DriverTextureId> owners;
    d.textures.Drain([&](DeviceTexture &texture) {
        if (texture.owner) {
            driver.TextureFree(texture.driver);
        } else {
            owners.push_back(texture.driver);
        }
    });
    for (DriverTextureId owner : owners) {
        driver.TextureFree(owner);
    }
    d.samplers.Drain([&](DeviceSampler &sampler) { driver.SamplerFree(sampler.driver); });
    d.buffers.Drain([&](DeviceBuffer &buffer) { driver.BufferFree(buffer.driver); });
    for (auto &[key, pass] : d.renderPasses) {
        driver.RenderPassFree(pass);
    }
    for (auto &[layout, format] : d.vertexFormats) {
        driver.VertexFormatFree(format);
    }
    for (DeviceFrame &frame : d.frames) {
        driver.CommandPoolFree(frame.commandPool);
        driver.SemaphoreFree(frame.semaphore);
        driver.FenceFree(frame.fence);
    }
    if (d.presentQueue != d.mainQueue) {
        driver.CommandQueueFree(d.presentQueue);
    }
    driver.CommandQueueFree(d.mainQueue);
    d.graph.reset();
    d.driver.reset();
    d.context.reset();
}

const DeviceInfo &RenderDevice::Info() const { return m_Impl->info; }

// ---- the pipeline cache (Godot's _load_pipeline_cache and _save_pipeline_cache) -------------------

Core::Result<void> RenderDevice::SavePipelineCache() {
    const std::filesystem::path &path = m_Impl->spec.pipelineCachePath;
    if (path.empty() || !m_Impl->pipelineCacheEnabled) {
        return {};
    }
    // Godot's update_pipeline_cache when closing: the cache is saved when it has grown (the size is queried first,
    // which also tells the driver how much to serialize).
    {
        const std::size_t newPipelinesCacheSize = m_Impl->driver->PipelineCacheQuerySize();
        if (newPipelinesCacheSize == 0) {
            return Core::Fail("the pipeline cache has no size");
        }
        const std::size_t difference = newPipelinesCacheSize - m_Impl->info.pipelineCacheSize;
        const bool mustSave = difference > 0;
        if (!mustSave) {
            return {};
        }
        m_Impl->info.pipelineCacheSize = newPipelinesCacheSize;
    }
    const std::vector<std::uint8_t> data = m_Impl->driver->PipelineCacheSerialize();
    if (data.empty()) {
        return Core::Fail("the pipeline cache has no data to save");
    }
    std::error_code error;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), error);
    }
    std::filesystem::path partial = path;
    partial += kPartialCacheSuffix;
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!file) {
            return Core::Fail(std::format("cannot write the pipeline cache {}", partial.string()));
        }
    }
    std::filesystem::rename(partial, path, error);
    if (error) {
        return Core::Fail(std::format("cannot replace the pipeline cache {}: {}", path.string(), error.message()));
    }
    return {};
}
ValidationReport RenderDevice::ValidationMessages() const { return m_Impl->context->Report(); }
std::uint64_t RenderDevice::FramesDrawn() const { return m_Impl->framesDrawn; }

// ---- frames ---------------------------------------------------------------------------------------

// Godot's _stall_for_frame: wait for the GPU to finish the frame that last used the slot.
static void StallForFrame(RenderDevice::Impl &d, std::uint32_t frameIndex) {
    DeviceFrame &frame = d.frames[frameIndex];
    if (frame.fenceSignaled) {
        if (auto waited = d.driver->FenceWait(frame.fence); !waited) {
            RUNIC_LOG_ERROR("RUNIC: renderer: {}", waited.GetError().message);
        }
        frame.fenceSignaled = false;
    }
}

static void StallForAllFrames(RenderDevice::Impl &d) {
    for (std::uint32_t i = 0; i < d.frames.size(); ++i) {
        StallForFrame(d, i);
    }
}

static void BeginFrame(RenderDevice::Impl &d) {
    DeviceFrame &frame = d.frames[d.frame];
    // Wait for the GPU to finish the frame that last used this slot, then free what it used.
    StallForFrame(d, d.frame);
    for (auto &free : frame.pendingFrees) {
        free();
    }
    frame.pendingFrees.clear();
    d.driver->CommandPoolReset(frame.commandPool);
    d.driver->CommandBufferBegin(frame.commandBuffer);
    d.graph->Begin();
}

static void EndFrame(RenderDevice::Impl &d) {
    if (d.openList == OpenList::Draw) {
        RUNIC_LOG_ERROR("RUNIC: renderer: found an open draw list at the end of the frame; it is closed");
        d.graph->AddDrawListEnd();
        d.drawListPipeline.reset();
    } else if (d.openList == OpenList::Compute) {
        RUNIC_LOG_ERROR("RUNIC: renderer: found an open compute list at the end of the frame; it is closed");
        d.graph->AddComputeListEnd();
        d.computeListPipeline.reset();
    }
    d.openList = OpenList::None;
    const DriverCommandBufferId commandBuffer = d.frames[d.frame].commandBuffer;
    d.graph->End(kReorderCommands, kFullBarriers, commandBuffer);
    d.driver->CommandBufferEnd(commandBuffer);
}

static void ExecuteFrame(RenderDevice::Impl &d, bool present) {
    DeviceFrame &frame = d.frames[d.frame];
    std::vector<DriverSwapChainId> swapChains;
    std::vector<DeviceScreen *> presented;
    if (present) {
        for (ScreenId id : frame.screensToPresent) {
            DeviceScreen *screen = d.screens.Get(id.value);
            if (screen != nullptr && screen->framebuffer) {
                swapChains.push_back(screen->swapChain);
                presented.push_back(screen);
            }
        }
    }
    // Godot's _execute_frame: a separate present queue waits on the frame's semaphore, then presents.
    const bool frameCanPresent = present && !swapChains.empty();
    const bool separatePresentQueue = d.mainQueue != d.presentQueue;
    const bool needsSemaphore = frameCanPresent && separatePresentQueue;
    const bool presentSwapChain = frameCanPresent && !separatePresentQueue;
    const std::span<const DriverSemaphoreId> signal =
        needsSemaphore ? std::span<const DriverSemaphoreId>(&frame.semaphore, kOneItem)
                       : std::span<const DriverSemaphoreId>();
    if (auto executed = d.driver->CommandQueueExecuteAndPresent(
            d.mainQueue, {}, {&frame.commandBuffer, kOneItem}, signal, frame.fence,
            presentSwapChain ? std::span<const DriverSwapChainId>(swapChains) : std::span<const DriverSwapChainId>());
        !executed) {
        RUNIC_LOG_ERROR("RUNIC: renderer: {}", executed.GetError().message);
    }
    frame.fenceSignaled = true;
    if (needsSemaphore) {
        if (auto presented = d.driver->CommandQueueExecuteAndPresent(d.presentQueue, {&frame.semaphore, kOneItem}, {},
                                                                     {}, {}, swapChains);
            !presented) {
            RUNIC_LOG_ERROR("RUNIC: renderer: {}", presented.GetError().message);
        }
    }
    if (present) {
        for (DeviceScreen *screen : presented) {
            screen->info.presents++;
            screen->framebuffer = {};
        }
        frame.screensToPresent.clear();
    }
}

void RenderDevice::SwapBuffers() {
    Impl &d = *m_Impl;
    EndFrame(d);
    ExecuteFrame(d, true);
    d.frame = (d.frame + 1) % static_cast<std::uint32_t>(d.frames.size());
    d.framesDrawn++;
    BeginFrame(d);
}

// Godot's _flush_and_stall_for_all_frames: wait for every frame, submit this one without presenting, then begin it
// again (which waits for it) or only wait for it.
static void FlushAndStallForAllFrames(RenderDevice::Impl &d, bool beginFrame) {
    StallForAllFrames(d);
    EndFrame(d);
    ExecuteFrame(d, kDontPresent);
    if (beginFrame) {
        BeginFrame(d);
    } else {
        StallForFrame(d, d.frame);
    }
}

void RenderDevice::Flush() { FlushAndStallForAllFrames(*m_Impl, kBeginFrame); }

static void DeferFree(RenderDevice::Impl &d, std::function<void()> free) {
    d.frames[d.frame].pendingFrees.push_back(std::move(free));
}

// ---- buffers ----------------------------------------------------------------------------------------

BufferId RenderDevice::CreateBuffer(const BufferSpec &spec) {
    Impl &d = *m_Impl;
    if (spec.size == 0) {
        RUNIC_LOG_ERROR("RUNIC: renderer: buffer {} has no size", spec.name);
        return {};
    }
    if (spec.initialData.size() > spec.size) {
        RUNIC_LOG_ERROR("RUNIC: renderer: buffer {}: initial data larger than the buffer", spec.name);
        return {};
    }
    const DriverBufferId driver =
        d.driver->BufferCreate(spec.size, DriverUsageOf(spec.usage), MemoryAllocationType::Gpu, d.framesDrawn);
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectType::Buffer, driver.id, spec.name);
    const BufferId id{d.buffers.Insert(DeviceBuffer{driver, spec.size, spec.usage, BufferTracker(driver)})};
    if (!spec.initialData.empty()) {
        (void)UpdateBuffer(id, kBufferStart, spec.initialData);
    }
    return id;
}

Core::Result<void> RenderDevice::UpdateBuffer(BufferId id, std::uint64_t offset, std::span<const std::byte> data) {
    Impl &d = *m_Impl;
    DeviceBuffer *buffer = d.buffers.Get(id.value);
    if (buffer == nullptr) {
        return Core::Fail("UpdateBuffer: no such buffer");
    }
    if (data.empty() || offset + data.size() > buffer->size) {
        return Core::Fail("UpdateBuffer: the data does not fit the buffer");
    }
    // A staging buffer for this copy, freed with the frame (Godot reuses staging blocks; a later
    // rung brings them back when uploads are measured).
    const DriverBufferId staging =
        d.driver->BufferCreate(data.size(), DriverBufferUsage::TransferFrom, MemoryAllocationType::Cpu, d.framesDrawn);
    if (!staging) {
        return Core::Fail("UpdateBuffer: no memory for the staging buffer");
    }
    std::memcpy(d.driver->BufferMap(staging), data.data(), data.size());
    d.driver->BufferUnmap(staging);
    const RenderGraph::RecordedBufferCopy copy{staging, {kBufferStart, offset, data.size()}};
    d.graph->AddBufferUpdate(buffer->driver, buffer->tracker.get(), {&copy, kOneItem});
    DeviceDriver *driver = d.driver.get();
    DeferFree(d, [driver, staging] { driver->BufferFree(staging); });
    return {};
}

std::vector<std::byte> RenderDevice::GetBufferData(BufferId id) {
    Impl &d = *m_Impl;
    DeviceBuffer *buffer = d.buffers.Get(id.value);
    if (buffer == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: renderer: GetBufferData: no such buffer");
        return {};
    }
    if (d.openList != OpenList::None) {
        RUNIC_LOG_ERROR("RUNIC: renderer: GetBufferData while a list is open");
        return {};
    }
    const std::uint64_t size = buffer->size;
    const DriverBufferId readback =
        d.driver->BufferCreate(size, DriverBufferUsage::TransferTo, MemoryAllocationType::Cpu, d.framesDrawn);
    if (!readback) {
        return {};
    }
    d.graph->AddBufferGetData(buffer->driver, buffer->tracker.get(), readback, {kBufferStart, kBufferStart, size});
    Flush();
    std::vector<std::byte> data(size);
    std::memcpy(data.data(), d.driver->BufferMap(readback), size);
    d.driver->BufferUnmap(readback);
    d.driver->BufferFree(readback);
    return data;
}

// ---- textures ---------------------------------------------------------------------------------------

TextureId RenderDevice::CreateTexture(const TextureSpec &spec) {
    Impl &d = *m_Impl;
    if (spec.size.width == 0 || spec.size.height == 0 || spec.format == DataFormat::Undefined) {
        RUNIC_LOG_ERROR("RUNIC: renderer: texture {} has no size or no format", spec.name);
        return {};
    }
    const bool cube = spec.type == TextureType::TextureCube || spec.type == TextureType::TextureCubeArray;
    constexpr std::uint32_t kCubeFaces = 6;
    if (spec.arrayLayers == 0 || spec.mipmaps == 0 || spec.depth == 0 || (cube && spec.arrayLayers % kCubeFaces != 0)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: texture {} needs layers (6 per cube), mipmaps and depth", spec.name);
        return {};
    }
    if (!spec.initialData.empty() && spec.initialData.size() != spec.arrayLayers) {
        RUNIC_LOG_ERROR("RUNIC: renderer: texture {}: initial data needs one span per layer", spec.name);
        return {};
    }
    for (std::span<const std::byte> layer : spec.initialData) {
        if (layer.size() != LayerBytes(spec)) {
            RUNIC_LOG_ERROR("RUNIC: renderer: texture {}: a layer's initial data is {} bytes, not {}", spec.name,
                            layer.size(), LayerBytes(spec));
            return {};
        }
    }
    TextureSpec stored = spec;
    stored.initialData.clear();
    if (!spec.initialData.empty()) {
        stored.usage = stored.usage | TextureUsage::CanUpdate; // the upload copies into it
    }
    TextureView view;
    view.format = stored.format;
    const DriverTextureId driver = d.driver->TextureCreate(TextureFormatOf(stored), view);
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectType::Texture, driver.id, spec.name);
    auto tracker = std::make_unique<RenderGraph::ResourceTracker>();
    tracker->textureDriverId = driver;
    tracker->textureSubresources = BarrierRangeOf(stored);
    const TextureId id{d.textures.Insert(DeviceTexture{driver, std::move(stored), std::move(tracker), {}, {}})};
    for (std::uint32_t layer = 0; layer < spec.initialData.size(); ++layer) {
        (void)UpdateTexture(id, layer, spec.initialData[layer]);
    }
    return id;
}

TextureId RenderDevice::CreateTextureView(TextureId ownerId, const TextureViewSpec &view) {
    Impl &d = *m_Impl;
    DeviceTexture *owner = d.textures.Get(ownerId.value);
    if (owner == nullptr || owner->owner) {
        RUNIC_LOG_ERROR("RUNIC: renderer: CreateTextureView: no such texture (a view of a view is not made)");
        return {};
    }
    const TextureSpec &spec = owner->spec;
    const DataFormat format = view.format == DataFormat::Undefined ? spec.format : view.format;
    if (format != spec.format &&
        std::find(spec.viewFormats.begin(), spec.viewFormats.end(), format) == spec.viewFormats.end()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: texture {}: a view's format must be among its viewFormats", spec.name);
        return {};
    }
    const std::uint32_t layers =
        view.layerCount != 0 ? view.layerCount : spec.arrayLayers - std::min(view.baseLayer, spec.arrayLayers);
    const std::uint32_t mipmaps =
        view.mipmapCount != 0 ? view.mipmapCount : spec.mipmaps - std::min(view.baseMipmap, spec.mipmaps);
    if (view.baseLayer + layers > spec.arrayLayers || view.baseMipmap + mipmaps > spec.mipmaps || layers == 0 ||
        mipmaps == 0) {
        RUNIC_LOG_ERROR("RUNIC: renderer: texture {}: the view's layers or mipmaps are out of range", spec.name);
        return {};
    }
    // Godot's texture_create_shared for the whole texture, texture_create_shared_from_slice for part of it or another
    // type.
    TextureView driverView;
    driverView.format = format;
    const bool whole = view.baseLayer == 0 && layers == spec.arrayLayers && view.baseMipmap == 0 &&
                       mipmaps == spec.mipmaps && (!view.type || *view.type == spec.type);
    DriverTextureId driver;
    if (whole) {
        driver = d.driver->TextureCreateShared(owner->driver, driverView);
    } else {
        TextureSliceType sliceType = TextureSliceType::Slice2D;
        switch (view.type.value_or(spec.type)) {
        case TextureType::TextureCube:
            sliceType = TextureSliceType::SliceCubemap;
            break;
        case TextureType::Texture3D:
            sliceType = TextureSliceType::Slice3D;
            break;
        case TextureType::Texture2DArray:
        case TextureType::TextureCubeArray:
        case TextureType::Texture1DArray:
            sliceType = TextureSliceType::Slice2DArray;
            break;
        default:
            sliceType = TextureSliceType::Slice2D;
            break;
        }
        driver = d.driver->TextureCreateSharedFromSlice(owner->driver, driverView, sliceType, view.baseLayer, layers,
                                                        view.baseMipmap, mipmaps);
    }
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectType::Texture, driver.id, view.name);
    TextureSpec viewSpec = spec;
    viewSpec.format = format;
    viewSpec.arrayLayers = layers;
    viewSpec.mipmaps = mipmaps;
    viewSpec.type = view.type.value_or(spec.type);
    viewSpec.name = view.name;
    const TextureId id{d.textures.Insert(DeviceTexture{driver, std::move(viewSpec), nullptr, ownerId, {}})};
    d.textures.Get(ownerId.value)->views.push_back(id);
    return id;
}

TextureSpec RenderDevice::GetTextureSpec(TextureId id) const {
    const DeviceTexture *texture = m_Impl->textures.Get(id.value);
    return texture != nullptr ? texture->spec : TextureSpec{};
}

Core::Result<void> RenderDevice::UpdateTexture(TextureId id, std::uint32_t layer, std::span<const std::byte> data) {
    Impl &d = *m_Impl;
    DeviceTexture *texture = d.textures.Get(id.value);
    if (texture == nullptr || texture->owner) {
        return Core::Fail("UpdateTexture: no such texture (update the texture, not its view)");
    }
    if (!HasAll(texture->spec.usage, TextureUsage::CanUpdate)) {
        return Core::Fail(std::format("UpdateTexture: texture {} was not created with CanUpdate", texture->spec.name));
    }
    if (layer >= TextureLayers(texture->spec) || data.size() != LayerBytes(texture->spec)) {
        return Core::Fail(std::format("UpdateTexture: texture {}: layer {} takes {} bytes", texture->spec.name, layer,
                                      LayerBytes(texture->spec)));
    }
    if (d.openList != OpenList::None) {
        return Core::Fail("UpdateTexture while a list is open");
    }
    const DriverBufferId staging =
        d.driver->BufferCreate(data.size(), DriverBufferUsage::TransferFrom, MemoryAllocationType::Cpu, d.framesDrawn);
    if (!staging) {
        return Core::Fail("UpdateTexture: no memory for the staging buffer");
    }
    std::memcpy(d.driver->BufferMap(staging), data.data(), data.size());
    d.driver->BufferUnmap(staging);
    const RenderGraph::RecordedBufferToTextureCopy copy{staging, LayerCopyRegion(texture->spec, layer)};
    d.graph->AddTextureUpdate(texture->driver, texture->tracker.get(), {&copy, kOneItem});
    DeviceDriver *driver = d.driver.get();
    DeferFree(d, [driver, staging] { driver->BufferFree(staging); });
    return {};
}

SamplerId RenderDevice::CreateSampler(const SamplerSpec &spec) {
    Impl &d = *m_Impl;
    const DriverSamplerId driver = d.driver->SamplerCreate(spec);
    if (!driver) {
        RUNIC_LOG_ERROR("RUNIC: renderer: sampler {} could not be created", spec.name);
        return {};
    }
    d.driver->SetObjectName(ObjectType::Sampler, driver.id, spec.name);
    return SamplerId{d.samplers.Insert(DeviceSampler{driver})};
}

std::vector<std::byte> RenderDevice::GetTextureData(TextureId id, std::uint32_t layer) {
    Impl &d = *m_Impl;
    DeviceTexture *texture = d.textures.Get(id.value);
    if (texture == nullptr || texture->owner) {
        RUNIC_LOG_ERROR("RUNIC: renderer: GetTextureData: no such texture (read the texture, not its view)");
        return {};
    }
    if (layer >= TextureLayers(texture->spec)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: GetTextureData: texture {} has no layer {}", texture->spec.name, layer);
        return {};
    }
    if (!HasAll(texture->spec.usage, TextureUsage::CanCopyFrom)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: texture {} was not created with CanCopyFrom", texture->spec.name);
        return {};
    }
    if (d.openList != OpenList::None) {
        RUNIC_LOG_ERROR("RUNIC: renderer: GetTextureData while a list is open");
        return {};
    }
    const std::uint64_t bytes = LayerBytes(texture->spec);
    const DriverBufferId readback =
        d.driver->BufferCreate(bytes, DriverBufferUsage::TransferTo, MemoryAllocationType::Cpu, d.framesDrawn);
    if (!readback) {
        return {};
    }
    d.graph->AddTextureGetData(texture->driver, texture->tracker.get(), readback,
                               LayerCopyRegion(texture->spec, layer));
    Flush();
    std::vector<std::byte> data(bytes);
    std::memcpy(data.data(), d.driver->BufferMap(readback), bytes);
    d.driver->BufferUnmap(readback);
    d.driver->BufferFree(readback);
    return data;
}

// ---- shaders, uniform sets, pipelines ----------------------------------------------------------------

ShaderLayout RenderDevice::GetShaderLayout(ShaderId shaderId) const {
    const DeviceShader *shader = m_Impl->shaders.Get(shaderId.value);
    return shader == nullptr ? ShaderLayout{} : shader->layout;
}

ShaderId RenderDevice::CreateShader(const ShaderSpec &spec) {
    Impl &d = *m_Impl;
    if (spec.stages.empty()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {} has no stages", spec.name);
        return {};
    }
    const bool compute = std::any_of(spec.stages.begin(), spec.stages.end(),
                                     [](const ShaderStageCode &stage) { return stage.stage == ShaderStage::Compute; });
    if (compute && spec.stages.size() != kComputeStageCount) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: a compute stage stands alone", spec.name);
        return {};
    }
    for (const ShaderStageCode &stage : spec.stages) {
        if (stage.spirv.empty()) {
            RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: a stage has no SPIR-V", spec.name);
            return {};
        }
    }
    auto layout = ReflectShader(spec.stages);
    if (!layout) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: {}", spec.name, layout.GetError().message);
        return {};
    }
    const std::uint32_t pushConstantBytes = layout.Value().pushConstantBytes;
    const std::uint64_t maxPushConstantBytes = d.driver->LimitGet(Limit::MaxPushConstantSize);
    if (pushConstantBytes > maxPushConstantBytes) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: {} push constant bytes exceed the GPU's {}", spec.name,
                        pushConstantBytes, maxPushConstantBytes);
        return {};
    }
    // Godot's shader_create_from_spirv: shader_compile_binary_from_spirv puts the SPIR-V in the driver's shader
    // container and keeps its bytes, shader_create_from_bytecode reads them back and makes the driver's shader.
    std::vector<ShaderStageSpirvData> spirv;
    for (const ShaderStageCode &stage : spec.stages) {
        ShaderStageSpirvData data;
        data.shaderStage = stage.stage;
        data.spirv.resize(stage.spirv.size_bytes());
        std::memcpy(data.spirv.data(), stage.spirv.data(), stage.spirv.size_bytes());
        spirv.push_back(std::move(data));
    }
    const ShaderContainerFormat &containerFormat = d.driver->GetShaderContainerFormat();
    std::unique_ptr<ShaderContainer> compiled = containerFormat.CreateContainer();
    if (compiled == nullptr || !compiled->SetCodeFromSpirv(spec.name, spirv)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: Failed to compile code to native for SPIR-V.", spec.name);
        return {};
    }
    const std::vector<std::uint8_t> bytecode = compiled->ToBytes();
    std::unique_ptr<ShaderContainer> container = containerFormat.CreateContainer();
    if (container == nullptr || !container->FromBytes(bytecode)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: Failed to parse shader container from binary.", spec.name);
        return {};
    }
    const DriverShaderId driver = d.driver->ShaderCreateFromContainer(*container, {});
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectType::Shader, driver.id, spec.name);
    return ShaderId{d.shaders.Insert(DeviceShader{driver, std::move(layout).Value(), compute})};
}

UniformSetId RenderDevice::CreateUniformSet(std::span<const Uniform> uniforms, ShaderId shaderId, std::uint32_t setIndex) {
    Impl &d = *m_Impl;
    const DeviceShader *shader = d.shaders.Get(shaderId.value);
    if (shader == nullptr || setIndex >= shader->layout.uniformSets.size()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: no such shader or set {}", setIndex);
        return {};
    }
    // Godot's rule: every binding the shader declares in the set is given (uniforms for bindings it
    // does not declare are ignored), with its type and, for an array, every element.
    const std::vector<UniformBinding> &layout = shader->layout.uniformSets[setIndex];
    std::vector<BoundUniform> driverUniforms;
    std::vector<DeviceUniformSet::Use> uses;
    for (const UniformBinding &binding : layout) {
        const auto found = std::find_if(uniforms.begin(), uniforms.end(),
                                        [&](const Uniform &u) { return u.binding == binding.binding; });
        if (found == uniforms.end() || found->type != binding.type) {
            RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: set {} binding {} is not given, or not as its type",
                            setIndex, binding.binding);
            return {};
        }
        const Uniform &uniform = *found;
        BoundUniform driverUniform;
        driverUniform.type = uniform.type;
        driverUniform.binding = uniform.binding;
        std::vector<std::uint64_t> textureIds;
        std::vector<std::uint64_t> samplerIds;
        if (TakesBuffer(uniform.type)) {
            const DeviceBuffer *buffer = d.buffers.Get(uniform.buffer.value);
            if (buffer == nullptr) {
                RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} names no buffer", uniform.binding);
                return {};
            }
            driverUniform.ids.push_back(buffer->driver.id);
            uses.push_back({uniform.buffer, {}, UsageOf(binding)});
        }
        if (TakesTextures(uniform.type)) {
            const std::vector<TextureId> textures = TexturesOf(uniform);
            if (textures.size() != binding.arraySize) {
                RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} takes {} textures, {} given",
                                uniform.binding, binding.arraySize, textures.size());
                return {};
            }
            for (TextureId textureId : textures) {
                const DeviceTexture *texture = d.textures.Get(textureId.value);
                const TextureUsage needed =
                    uniform.type == UniformType::StorageImage ? TextureUsage::Storage : TextureUsage::Sampling;
                if (texture == nullptr) {
                    RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} names no texture", uniform.binding);
                    return {};
                }
                // Godot 4.8: the texture has the type the shader declares for the binding.
                if (binding.textureType && texture->spec.type != *binding.textureType) {
                    RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: texture (binding: {}) needs to have the same "
                                    "type as the uniform (expected: {}, actual: {})",
                                    uniform.binding, TextureTypeName(*binding.textureType),
                                    TextureTypeName(texture->spec.type));
                    return {};
                }
                if (!HasAll(texture->spec.usage, needed)) {
                    RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} names no texture with that usage",
                                    uniform.binding);
                    return {};
                }
                textureIds.push_back(texture->driver.id);
                uses.push_back({{}, textureId, UsageOf(binding)});
            }
        }
        if (TakesSamplers(uniform.type)) {
            const std::vector<SamplerId> samplers = SamplersOf(uniform);
            if (samplers.size() != binding.arraySize) {
                RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} takes {} samplers, {} given",
                                uniform.binding, binding.arraySize, samplers.size());
                return {};
            }
            for (SamplerId samplerId : samplers) {
                const DeviceSampler *sampler = d.samplers.Get(samplerId.value);
                if (sampler == nullptr) {
                    RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} names no sampler", uniform.binding);
                    return {};
                }
                samplerIds.push_back(sampler->driver.id);
            }
        }
        if (uniform.type == UniformType::SamplerWithTexture) {
            for (std::size_t j = 0; j < textureIds.size(); ++j) {
                driverUniform.ids.push_back(samplerIds[j]);
                driverUniform.ids.push_back(textureIds[j]);
            }
        } else {
            driverUniform.ids.insert(driverUniform.ids.end(), samplerIds.begin(), samplerIds.end());
            driverUniform.ids.insert(driverUniform.ids.end(), textureIds.begin(), textureIds.end());
        }
        driverUniforms.push_back(std::move(driverUniform));
    }
    const DriverUniformSetId driver =
        d.driver->UniformSetCreate(driverUniforms, shader->driver, setIndex, kNoLinearPool);
    if (!driver) {
        return {};
    }
    return UniformSetId{d.uniformSets.Insert(DeviceUniformSet{driver, shaderId, setIndex, layout, std::move(uses)})};
}

// Godot's rule for binding: a set made for any shader fits a pipeline whose shader declares the same
// bindings in that set (uniform_set_format), so the scene shares its sets among material shaders.
static bool SetFits(const RenderDevice::Impl &d, const DeviceUniformSet &set, ShaderId pipelineShader,
                    std::uint32_t setIndex) {
    if (set.setIndex != setIndex) {
        return false;
    }
    if (set.shader == pipelineShader) {
        return true;
    }
    const DeviceShader *shader = d.shaders.Get(pipelineShader.value);
    return shader != nullptr && setIndex < shader->layout.uniformSets.size() &&
           shader->layout.uniformSets[setIndex] == set.layout;
}

static AttachmentLoadOp LoadOpOf(AttachmentLoad load) {
    switch (load) {
    case AttachmentLoad::Clear:
        return AttachmentLoadOp::Clear;
    case AttachmentLoad::Keep:
        return AttachmentLoadOp::Load;
    case AttachmentLoad::Discard:
        return AttachmentLoadOp::DontCare;
    }
    return AttachmentLoadOp::Clear;
}

static DriverRenderPassId RenderPassFor(RenderDevice::Impl &d, const FramebufferFormat &format, AttachmentLoad load,
                                        AttachmentLoad depthLoad) {
    const RenderPassKey key{format.colors, format.depth, load, depthLoad};
    if (const auto found = d.renderPasses.find(key); found != d.renderPasses.end()) {
        return found->second;
    }
    const AttachmentLoadOp loadOp = LoadOpOf(load);
    // The graph moves the attachments into their attachment layouts before the pass, so the pass
    // keeps them there.
    std::vector<Attachment> attachments;
    Subpass subpass;
    for (DataFormat color : format.colors) {
        Attachment attachment;
        attachment.format = color;
        attachment.loadOp = loadOp;
        attachment.storeOp = AttachmentStoreOp::Store;
        attachment.initialLayout = TextureLayout::ColorAttachmentOptimal;
        attachment.finalLayout = TextureLayout::ColorAttachmentOptimal;
        AttachmentReference reference;
        reference.attachment = static_cast<std::uint32_t>(attachments.size());
        reference.layout = TextureLayout::ColorAttachmentOptimal;
        reference.aspect = TextureAspectBits::Color;
        subpass.colorReferences.push_back(reference);
        attachments.push_back(attachment);
    }
    if (format.depth != DataFormat::Undefined) {
        Attachment attachment;
        attachment.format = format.depth;
        attachment.loadOp = LoadOpOf(depthLoad);
        attachment.storeOp = AttachmentStoreOp::Store;
        if (FormatHasStencil(format.depth)) {
            attachment.stencilLoadOp = attachment.loadOp;
            attachment.stencilStoreOp = AttachmentStoreOp::Store;
        }
        attachment.initialLayout = TextureLayout::DepthStencilAttachmentOptimal;
        attachment.finalLayout = TextureLayout::DepthStencilAttachmentOptimal;
        subpass.depthStencilReference.attachment = static_cast<std::uint32_t>(attachments.size());
        subpass.depthStencilReference.layout = TextureLayout::DepthStencilAttachmentOptimal;
        subpass.depthStencilReference.aspect = TextureAspectBits::Depth;
        attachments.push_back(attachment);
    }
    const DriverRenderPassId pass =
        d.driver->RenderPassCreate(attachments, {&subpass, kOneItem}, {}, kOneView, AttachmentReference());
    d.renderPasses.emplace(key, pass);
    return pass;
}

RenderPipelineId RenderDevice::CreateRenderPipeline(const RenderPipelineSpec &spec) {
    Impl &d = *m_Impl;
    const DeviceShader *shader = d.shaders.Get(spec.shader.value);
    if (shader == nullptr || shader->compute) {
        RUNIC_LOG_ERROR("RUNIC: renderer: render pipeline {}: no such vertex and fragment shader", spec.name);
        return {};
    }
    if (spec.framebufferFormat.colors.empty() && spec.framebufferFormat.depth == DataFormat::Undefined) {
        RUNIC_LOG_ERROR("RUNIC: renderer: render pipeline {}: the framebuffer format has no attachment", spec.name);
        return {};
    }
    if (!spec.blend.empty() && spec.blend.size() != spec.framebufferFormat.colors.size()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: render pipeline {}: one blend state per color attachment", spec.name);
        return {};
    }
    // Godot's vertex_format_create: one format per distinct layout.
    DriverVertexFormatId vertexFormat;
    if (!spec.vertexLayout.attributes.empty()) {
        const auto found = std::find_if(d.vertexFormats.begin(), d.vertexFormats.end(), [&](const auto &entry) {
            return SameAttributes(entry.first, spec.vertexLayout.attributes);
        });
        if (found != d.vertexFormats.end()) {
            vertexFormat = found->second;
        } else {
            std::vector<DriverVertexAttribute> attributes;
            VertexAttributeBindingsMap bindings;
            for (const VertexAttribute &attribute : spec.vertexLayout.attributes) {
                DriverVertexAttribute driverAttribute;
                driverAttribute.binding = attribute.binding;
                driverAttribute.location = attribute.location;
                driverAttribute.offset = attribute.offset;
                driverAttribute.format = attribute.format;
                driverAttribute.stride = attribute.stride;
                driverAttribute.frequency = attribute.frequency;
                attributes.push_back(driverAttribute);
                bindings.try_emplace(attribute.binding, VertexAttributeBinding{attribute.stride, attribute.frequency});
            }
            vertexFormat = d.driver->VertexFormatCreate(attributes, bindings);
            d.vertexFormats.emplace_back(spec.vertexLayout.attributes, vertexFormat);
        }
    }
    PipelineRasterizationState rasterization;
    rasterization.enableDepthClamp = spec.depthClamp;
    rasterization.wireframe = spec.wireframe;
    rasterization.cullMode = spec.cull;
    rasterization.frontFace = spec.frontFace;
    PipelineMultisampleState multisample;
    PipelineDepthStencilState depthStencil;
    depthStencil.enableDepthTest = spec.depthTest;
    depthStencil.enableDepthWrite = spec.depthWrite;
    depthStencil.depthCompareOperator = spec.depthCompare;
    PipelineColorBlendState blend;
    std::vector<std::int32_t> colorAttachments;
    for (std::size_t i = 0; i < spec.framebufferFormat.colors.size(); ++i) {
        PipelineColorBlendState::Attachment attachment;
        if (i < spec.blend.size()) {
            const ColorBlend &colorBlend = spec.blend[i];
            attachment.enableBlend = colorBlend.enable;
            attachment.srcColorBlendFactor = colorBlend.srcColor;
            attachment.dstColorBlendFactor = colorBlend.dstColor;
            attachment.colorBlendOp = colorBlend.colorOp;
            attachment.srcAlphaBlendFactor = colorBlend.srcAlpha;
            attachment.dstAlphaBlendFactor = colorBlend.dstAlpha;
            attachment.alphaBlendOp = colorBlend.alphaOp;
            attachment.writeR = attachment.writeG = attachment.writeB = attachment.writeA = colorBlend.writeColor;
        }
        blend.attachments.push_back(attachment);
        colorAttachments.push_back(static_cast<std::int32_t>(i));
    }
    const std::vector<PipelineSpecializationConstant> constants = DriverConstantsOf(spec.specializationConstants);
    const DriverPipelineId driver = d.driver->RenderPipelineCreate(
        shader->driver, vertexFormat, spec.topology, rasterization, multisample, depthStencil, blend, colorAttachments,
        PipelineDynamicState::None,
        RenderPassFor(d, spec.framebufferFormat, AttachmentLoad::Clear, AttachmentLoad::Clear), kFirstSubpass,
        constants);
    if (!driver) {
        RUNIC_LOG_ERROR("RUNIC: renderer: render pipeline {} could not be created", spec.name);
        return {};
    }
    d.driver->SetObjectName(ObjectType::Pipeline, driver.id, spec.name);
    return RenderPipelineId{
        d.renderPipelines.Insert(DeviceRenderPipeline{driver, spec.shader, shader->driver, spec.framebufferFormat})};
}

ComputePipelineId RenderDevice::CreateComputePipeline(const ComputePipelineSpec &spec) {
    Impl &d = *m_Impl;
    const DeviceShader *shader = d.shaders.Get(spec.shader.value);
    if (shader == nullptr || !shader->compute) {
        RUNIC_LOG_ERROR("RUNIC: renderer: compute pipeline {}: no such compute shader", spec.name);
        return {};
    }
    const DriverPipelineId driver =
        d.driver->ComputePipelineCreate(shader->driver, DriverConstantsOf(spec.specializationConstants));
    if (!driver) {
        RUNIC_LOG_ERROR("RUNIC: renderer: compute pipeline {} could not be created", spec.name);
        return {};
    }
    d.driver->SetObjectName(ObjectType::Pipeline, driver.id, spec.name);
    return ComputePipelineId{d.computePipelines.Insert(DeviceComputePipeline{driver, spec.shader, shader->driver})};
}

FramebufferId RenderDevice::CreateFramebuffer(const FramebufferSpec &spec) {
    Impl &d = *m_Impl;
    if (spec.attachments.empty()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: framebuffer {} has no attachments", spec.name);
        return {};
    }
    FramebufferFormat format;
    std::vector<DriverTextureId> driverTextures;
    Extent size;
    for (std::size_t i = 0; i < spec.attachments.size(); ++i) {
        const DeviceTexture *texture = d.textures.Get(spec.attachments[i].value);
        if (texture == nullptr) {
            RUNIC_LOG_ERROR("RUNIC: renderer: framebuffer {}: attachment {} names no texture", spec.name, i);
            return {};
        }
        if (i == 0) {
            size = texture->spec.size;
        } else if (texture->spec.size != size) {
            RUNIC_LOG_ERROR("RUNIC: renderer: framebuffer {}: attachments differ in size", spec.name);
            return {};
        }
        const bool depth = FormatHasDepth(texture->spec.format);
        const TextureUsage needed = depth ? TextureUsage::DepthStencilAttachment : TextureUsage::ColorAttachment;
        if (!HasAll(texture->spec.usage, needed) || (depth && i + 1 != spec.attachments.size())) {
            RUNIC_LOG_ERROR("RUNIC: renderer: framebuffer {}: attachment {} is not an attachment texture (depth last)",
                            spec.name, i);
            return {};
        }
        if (depth) {
            format.depth = texture->spec.format;
        } else {
            format.colors.push_back(texture->spec.format);
        }
        driverTextures.push_back(texture->driver);
    }
    const DriverFramebufferId driver =
        d.driver->FramebufferCreate(RenderPassFor(d, format, AttachmentLoad::Clear, AttachmentLoad::Clear),
                                    driverTextures, size.width, size.height);
    if (!driver) {
        return {};
    }
    return FramebufferId{d.framebuffers.Insert(DeviceFramebuffer{driver, spec.attachments, format, size})};
}

FramebufferFormat RenderDevice::GetFramebufferFormat(FramebufferId id) const {
    const DeviceFramebuffer *framebuffer = m_Impl->framebuffers.Get(id.value);
    return framebuffer != nullptr ? framebuffer->format : FramebufferFormat{};
}

// ---- frees: the handle dies now, the GPU object when the frame's GPU work is done ----

void RenderDevice::Free(BufferId id) {
    if (auto buffer = m_Impl->buffers.Remove(id.value)) {
        DeviceDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, b = std::make_shared<DeviceBuffer>(std::move(*buffer))] { driver->BufferFree(b->driver); });
    }
}
void RenderDevice::Free(TextureId id) {
    Impl &d = *m_Impl;
    auto texture = d.textures.Remove(id.value);
    if (!texture) {
        return;
    }
    DeviceDriver *driver = d.driver.get();
    if (texture->owner) {
        if (DeviceTexture *owner = d.textures.Get(texture->owner.value)) {
            std::erase(owner->views, id);
        }
    } else {
        // Its views die with it, first (Godot frees a texture's dependents).
        for (TextureId view : std::vector<TextureId>(texture->views)) {
            Free(view);
        }
    }
    DeferFree(d,
              [driver, t = std::make_shared<DeviceTexture>(std::move(*texture))] { driver->TextureFree(t->driver); });
}
void RenderDevice::Free(SamplerId id) {
    if (auto sampler = m_Impl->samplers.Remove(id.value)) {
        DeviceDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, s = sampler->driver] { driver->SamplerFree(s); });
    }
}
void RenderDevice::Free(ShaderId id) {
    if (auto shader = m_Impl->shaders.Remove(id.value)) {
        DeviceDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, s = shader->driver] { driver->ShaderFree(s); });
    }
}
void RenderDevice::Free(UniformSetId id) {
    if (auto set = m_Impl->uniformSets.Remove(id.value)) {
        DeviceDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, s = set->driver] { driver->UniformSetFree(s); });
    }
}
void RenderDevice::Free(RenderPipelineId id) {
    if (auto pipeline = m_Impl->renderPipelines.Remove(id.value)) {
        DeviceDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, p = pipeline->driver] { driver->PipelineFree(p); });
    }
}
void RenderDevice::Free(ComputePipelineId id) {
    if (auto pipeline = m_Impl->computePipelines.Remove(id.value)) {
        DeviceDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, p = pipeline->driver] { driver->PipelineFree(p); });
    }
}
void RenderDevice::Free(FramebufferId id) {
    if (auto framebuffer = m_Impl->framebuffers.Remove(id.value)) {
        DeviceDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, f = framebuffer->driver] { driver->FramebufferFree(f); });
    }
}

// ---- screens ----------------------------------------------------------------------------------------

// Godot's _get_swap_chain_desired_count: the images a swap chain asks for (Godot's project setting; here one more
// than the frames in flight).
static std::uint32_t SwapChainDesiredCount(const RenderDevice::Impl &d) {
    return static_cast<std::uint32_t>(d.frames.size()) + kExtraSwapChainImages;
}

// What a screen reports after its swap chain is resized: the surface's size (Godot's screen_get_width and
// screen_get_height), the swap chain's format, and the images asked of it (Godot's driver does not report the count
// it got).
static void UpdateScreenInfo(RenderDevice::Impl &d, DeviceScreen &screen, std::uint32_t desired) {
    screen.info.size = {d.context->SurfaceGetWidth(screen.surface), d.context->SurfaceGetHeight(screen.surface)};
    screen.info.format = {{d.driver->SwapChainGetFormat(screen.swapChain)}, DataFormat::Undefined};
    screen.info.imageCount = desired;
}

Core::Result<ScreenId> RenderDevice::CreateScreen(Window::Window &window) {
    Impl &d = *m_Impl;
    SurfaceId surface;
    if (d.pendingWindow == &window && d.pendingSurface) {
        surface = d.pendingSurface;
        d.pendingSurface = {};
        d.pendingWindow = nullptr;
    } else {
        auto created = CreateWindowSurface(window, d.context->InstanceGet());
        if (!created) {
            return created.GetError();
        }
        const VkSurfaceKHR vkSurface = created.Value();
        surface = d.context->SurfaceCreate(&vkSurface);
        const Extent size = WindowDrawableSize(window);
        d.context->SurfaceSetSize(surface, size.width, size.height);
    }
    DeviceScreen screen;
    screen.window = &window;
    screen.surface = surface;
    screen.swapChain = d.driver->SwapChainCreate(surface);
    if (!screen.swapChain) {
        d.context->SurfaceDestroy(surface);
        return Core::Fail("Unable to create swap chain.");
    }
    const std::uint32_t desired = SwapChainDesiredCount(d);
    if (d.driver->SwapChainResize(d.mainQueue, screen.swapChain, desired)) {
        UpdateScreenInfo(d, screen, desired);
    }
    RUNIC_LOG_INFO("RUNIC: renderer: screen {}x{}, {} images", screen.info.size.width, screen.info.size.height,
                   screen.info.imageCount);
    return ScreenId{d.screens.Insert(std::move(screen))};
}

Core::Result<void> RenderDevice::PrepareScreen(ScreenId id) {
    Impl &d = *m_Impl;
    DeviceScreen *screen = d.screens.Get(id.value);
    if (screen == nullptr) {
        return Core::Fail("PrepareScreen: no such screen");
    }
    if (screen->framebuffer) {
        return {}; // already prepared this frame
    }
    const Extent drawable = WindowDrawableSize(*screen->window);
    if (drawable.width != d.context->SurfaceGetWidth(screen->surface) ||
        drawable.height != d.context->SurfaceGetHeight(screen->surface)) {
        d.context->SurfaceSetSize(screen->surface, drawable.width, drawable.height);
    }
    // Godot's screen_prepare_for_drawing: a swap chain that must be resized is, after every frame using it is done.
    bool resizeRequired = false;
    DriverFramebufferId framebuffer =
        d.driver->SwapChainAcquireFramebuffer(d.mainQueue, screen->swapChain, resizeRequired);
    if (resizeRequired) {
        const bool hadImages = screen->info.imageCount > 0;
        Flush();
        const std::uint32_t desired = SwapChainDesiredCount(d);
        if (!d.driver->SwapChainResize(d.mainQueue, screen->swapChain, desired)) {
            screen->info.imageCount = kNoImages;
            return Core::Fail("PrepareScreen: the window has no area");
        }
        if (hadImages) {
            screen->info.resizes++;
        }
        UpdateScreenInfo(d, *screen, desired);
        resizeRequired = false;
        framebuffer = d.driver->SwapChainAcquireFramebuffer(d.mainQueue, screen->swapChain, resizeRequired);
    }
    if (!framebuffer) {
        return Core::Fail("PrepareScreen: could not acquire a swapchain image");
    }
    screen->framebuffer = framebuffer;
    d.frames[d.frame].screensToPresent.push_back(id);
    return {};
}

ScreenInfo RenderDevice::GetScreenInfo(ScreenId id) const {
    const DeviceScreen *screen = m_Impl->screens.Get(id.value);
    return screen != nullptr ? screen->info : ScreenInfo{};
}

void RenderDevice::FreeScreen(ScreenId id) {
    Impl &d = *m_Impl;
    if (d.screens.Get(id.value) == nullptr) {
        return;
    }
    Flush();
    for (DeviceFrame &frame : d.frames) {
        std::erase(frame.screensToPresent, id);
    }
    auto screen = d.screens.Remove(id.value);
    d.driver->SwapChainFree(screen->swapChain);
    d.context->SurfaceDestroy(screen->surface);
}

// ---- draw lists -------------------------------------------------------------------------------------

DrawListId RenderDevice::DrawListBeginForScreen(ScreenId id, const ClearColor &clear) {
    Impl &d = *m_Impl;
    if (d.openList != OpenList::None) {
        RUNIC_LOG_ERROR("RUNIC: renderer: only one draw or compute list can be open at a time");
        return {};
    }
    const DeviceScreen *screen = d.screens.Get(id.value);
    if (screen == nullptr || !screen->framebuffer) {
        RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBeginForScreen: the screen was not prepared this frame");
        return {};
    }
    const PixelRect region{kOrigin, kOrigin, screen->info.size};
    RenderPassClearValue clearValue;
    clearValue.color = clear;
    d.graph->AddDrawListBegin(d.driver->SwapChainGetRenderPass(screen->swapChain), screen->framebuffer, region,
                              {&clearValue, kOneItem}, PipelineStages::ColorAttachmentOutput);
    d.graph->AddDrawListSetViewport(region);
    d.graph->AddDrawListSetScissor(region);
    d.drawListFormat = screen->info.format;
    d.drawListRegion = region;
    d.openList = OpenList::Draw;
    d.drawList = DrawListId{++d.listCounter};
    return d.drawList;
}

DrawListId RenderDevice::DrawListBegin(FramebufferId id, AttachmentLoad load, std::span<const ClearColor> clearColors,
                                       float clearDepth, AttachmentLoad depthLoad, std::optional<Region> drawRegion) {
    Impl &d = *m_Impl;
    if (d.openList != OpenList::None) {
        RUNIC_LOG_ERROR("RUNIC: renderer: only one draw or compute list can be open at a time");
        return {};
    }
    const DeviceFramebuffer *framebuffer = d.framebuffers.Get(id.value);
    if (framebuffer == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBegin: no such framebuffer");
        return {};
    }
    std::vector<RenderPassClearValue> clears;
    for (std::size_t i = 0; i < framebuffer->format.colors.size(); ++i) {
        RenderPassClearValue value;
        value.color = i < clearColors.size() ? clearColors[i] : ClearColor{kNoClear};
        clears.push_back(value);
    }
    PipelineStages stages = PipelineStages::ColorAttachmentOutput;
    if (framebuffer->format.depth != DataFormat::Undefined) {
        RenderPassClearValue value;
        value.depthStencil = {clearDepth, kNoStencil};
        clears.push_back(value);
        stages = stages | PipelineStages::EarlyFragmentTests | PipelineStages::LateFragmentTests;
    }
    PixelRect region{kOrigin, kOrigin, framebuffer->size};
    if (drawRegion) {
        const bool inside =
            drawRegion->x >= kOrigin && drawRegion->y >= kOrigin &&
            drawRegion->x + static_cast<std::int64_t>(drawRegion->size.width) <= framebuffer->size.width &&
            drawRegion->y + static_cast<std::int64_t>(drawRegion->size.height) <= framebuffer->size.height;
        if (!inside) {
            RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBegin: the region is outside the framebuffer");
            return {};
        }
        region = {drawRegion->x, drawRegion->y, drawRegion->size};
    }
    d.graph->AddDrawListBegin(RenderPassFor(d, framebuffer->format, load, depthLoad), framebuffer->driver, region,
                              clears, stages);
    for (TextureId attachment : framebuffer->attachments) {
        DeviceTexture *texture = d.textures.Get(attachment.value);
        RenderGraph::ResourceTracker *tracker = texture != nullptr ? texture->Tracker(d.textures) : nullptr;
        if (tracker == nullptr) {
            RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBegin: an attachment of the framebuffer was freed");
            continue;
        }
        d.graph->AddDrawListUsage(tracker, FormatHasDepth(texture->spec.format) ? Usage::AttachmentDepthStencilReadWrite
                                                                                : Usage::AttachmentColorReadWrite);
    }
    d.graph->AddDrawListSetViewport(region);
    d.graph->AddDrawListSetScissor(region);
    d.drawListFormat = framebuffer->format;
    d.drawListRegion = region;
    d.openList = OpenList::Draw;
    d.drawList = DrawListId{++d.listCounter};
    return d.drawList;
}

// What a draw list call needs besides the open list.
constexpr bool kPipelineBound = true; // a render pipeline bound before it
constexpr bool kAnyPipeline = false;  // nothing more

static bool CheckDrawList(const RenderDevice::Impl &d, DrawListId list, bool needsPipeline) {
    if (d.openList != OpenList::Draw || list != d.drawList) {
        RUNIC_LOG_ERROR("RUNIC: renderer: that draw list is not open");
        return false;
    }
    if (needsPipeline && !d.drawListPipeline) {
        RUNIC_LOG_ERROR("RUNIC: renderer: bind a render pipeline first");
        return false;
    }
    return true;
}

void RenderDevice::DrawListBindRenderPipeline(DrawListId list, RenderPipelineId id) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kAnyPipeline)) {
        return;
    }
    const DeviceRenderPipeline *pipeline = d.renderPipelines.Get(id.value);
    if (pipeline == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBindRenderPipeline: no such pipeline");
        return;
    }
    if (pipeline->format != d.drawListFormat) {
        RUNIC_LOG_ERROR("RUNIC: renderer: the pipeline's framebuffer format does not match the draw list's");
        return;
    }
    d.graph->AddDrawListBindPipeline(pipeline->driver, kRenderPipelineStages);
    d.drawListPipeline = id;
}

static bool AddUniformSetUses(RenderDevice::Impl &d, const DeviceUniformSet &set, bool compute) {
    for (const DeviceUniformSet::Use &use : set.uses) {
        RenderGraph::ResourceTracker *tracker = nullptr;
        if (const DeviceBuffer *buffer = d.buffers.Get(use.buffer.value)) {
            tracker = buffer->tracker.get();
        } else if (DeviceTexture *texture = d.textures.Get(use.texture.value)) {
            tracker = texture->Tracker(d.textures);
        }
        if (tracker == nullptr) {
            RUNIC_LOG_ERROR("RUNIC: renderer: a uniform set points at a freed resource");
            return false;
        }
        if (compute) {
            d.graph->AddComputeListUsage(tracker, use.usage);
        } else {
            d.graph->AddDrawListUsage(tracker, use.usage);
        }
    }
    return true;
}

void RenderDevice::DrawListBindUniformSet(DrawListId list, UniformSetId id, std::uint32_t setIndex) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kPipelineBound)) {
        return;
    }
    const DeviceUniformSet *set = d.uniformSets.Get(id.value);
    const DeviceRenderPipeline *pipeline = d.renderPipelines.Get(d.drawListPipeline->value);
    if (set == nullptr || pipeline == nullptr || !SetFits(d, *set, pipeline->shader, setIndex)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: the uniform set does not fit set {} of the bound pipeline's shader",
                        setIndex);
        return;
    }
    if (AddUniformSetUses(d, *set, false)) {
        d.graph->AddDrawListBindUniformSet(pipeline->driverShader, set->driver, setIndex);
    }
}

void RenderDevice::DrawListBindVertexBuffer(DrawListId list, BufferId id, std::uint64_t offset) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kAnyPipeline)) {
        return;
    }
    DeviceBuffer *buffer = d.buffers.Get(id.value);
    if (buffer == nullptr || !HasAll(buffer->usage, BufferUsage::Vertex)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBindVertexBuffer: no such vertex buffer");
        return;
    }
    d.graph->AddDrawListUsage(buffer->tracker.get(), Usage::VertexBufferRead);
    d.graph->AddDrawListBindVertexBuffer(buffer->driver, offset);
}

void RenderDevice::DrawListBindVertexBuffers(DrawListId list, std::span<const BufferId> buffers,
                                             std::span<const std::uint64_t> offsets) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kAnyPipeline)) {
        return;
    }
    if (!offsets.empty() && offsets.size() != buffers.size()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBindVertexBuffers: one offset per buffer, or none");
        return;
    }
    std::vector<DriverBufferId> driverBuffers;
    std::vector<std::uint64_t> driverOffsets;
    for (std::size_t i = 0; i < buffers.size(); ++i) {
        DeviceBuffer *buffer = d.buffers.Get(buffers[i].value);
        if (buffer == nullptr || !HasAll(buffer->usage, BufferUsage::Vertex)) {
            RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBindVertexBuffers: buffer {} is no vertex buffer", i);
            return;
        }
        driverBuffers.push_back(buffer->driver);
        driverOffsets.push_back(offsets.empty() ? kBufferStart : offsets[i]);
    }
    for (BufferId id : buffers) {
        d.graph->AddDrawListUsage(d.buffers.Get(id.value)->tracker.get(), Usage::VertexBufferRead);
    }
    d.graph->AddDrawListBindVertexBuffers(driverBuffers, driverOffsets);
}

void RenderDevice::DrawListBindIndexBuffer(DrawListId list, BufferId id, IndexFormat format, std::uint64_t offset) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kAnyPipeline)) {
        return;
    }
    DeviceBuffer *buffer = d.buffers.Get(id.value);
    if (buffer == nullptr || !HasAll(buffer->usage, BufferUsage::Index)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBindIndexBuffer: no such index buffer");
        return;
    }
    d.graph->AddDrawListUsage(buffer->tracker.get(), Usage::IndexBufferRead);
    d.graph->AddDrawListBindIndexBuffer(buffer->driver, format, offset);
}

void RenderDevice::DrawListEnableScissor(DrawListId list, const Region &rect) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kAnyPipeline)) {
        return;
    }
    // Godot's draw_list_enable_scissor: the rectangle clipped to the list's region.
    const PixelRect &region = d.drawListRegion;
    const std::int32_t left = std::max(rect.x, region.x);
    const std::int32_t top = std::max(rect.y, region.y);
    const std::int32_t right = std::min(rect.x + static_cast<std::int32_t>(rect.size.width),
                                        region.x + static_cast<std::int32_t>(region.size.width));
    const std::int32_t bottom = std::min(rect.y + static_cast<std::int32_t>(rect.size.height),
                                         region.y + static_cast<std::int32_t>(region.size.height));
    const Extent size{static_cast<std::uint32_t>(std::max(right - left, 0)),
                      static_cast<std::uint32_t>(std::max(bottom - top, 0))};
    d.graph->AddDrawListSetScissor(PixelRect{left, top, size});
}

void RenderDevice::DrawListDisableScissor(DrawListId list) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kAnyPipeline)) {
        return;
    }
    d.graph->AddDrawListSetScissor(d.drawListRegion);
}

void RenderDevice::DrawListDrawIndexed(DrawListId list, std::uint32_t indexCount, std::uint32_t instanceCount,
                                       std::uint32_t firstIndex) {
    if (CheckDrawList(*m_Impl, list, kPipelineBound)) {
        m_Impl->graph->AddDrawListDrawIndexed(indexCount, instanceCount, firstIndex);
    }
}

void RenderDevice::DrawListSetPushConstant(DrawListId list, std::span<const std::byte> data) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, kPipelineBound)) {
        return;
    }
    const DeviceRenderPipeline *pipeline = d.renderPipelines.Get(d.drawListPipeline->value);
    const DeviceShader *shader = d.shaders.Get(pipeline->shader.value);
    if (shader == nullptr || data.size() != shader->layout.pushConstantBytes) {
        RUNIC_LOG_ERROR("RUNIC: renderer: the push constant size does not match the shader's");
        return;
    }
    d.graph->AddDrawListSetPushConstant(pipeline->driverShader, data);
}

void RenderDevice::DrawListDraw(DrawListId list, std::uint32_t vertexCount, std::uint32_t instanceCount) {
    if (CheckDrawList(*m_Impl, list, kPipelineBound)) {
        m_Impl->graph->AddDrawListDraw(vertexCount, instanceCount);
    }
}

void RenderDevice::DrawListEnd() {
    Impl &d = *m_Impl;
    if (d.openList != OpenList::Draw) {
        RUNIC_LOG_ERROR("RUNIC: renderer: DrawListEnd without an open draw list");
        return;
    }
    d.graph->AddDrawListEnd();
    d.openList = OpenList::None;
    d.drawList = {};
    d.drawListPipeline.reset();
}

// ---- compute lists ----------------------------------------------------------------------------------

ComputeListId RenderDevice::ComputeListBegin() {
    Impl &d = *m_Impl;
    if (d.openList != OpenList::None) {
        RUNIC_LOG_ERROR("RUNIC: renderer: only one draw or compute list can be open at a time");
        return {};
    }
    d.graph->AddComputeListBegin();
    d.openList = OpenList::Compute;
    d.computeList = ComputeListId{++d.listCounter};
    return d.computeList;
}

static bool CheckComputeList(const RenderDevice::Impl &d, ComputeListId list, bool needsPipeline) {
    if (d.openList != OpenList::Compute || list != d.computeList) {
        RUNIC_LOG_ERROR("RUNIC: renderer: that compute list is not open");
        return false;
    }
    if (needsPipeline && !d.computeListPipeline) {
        RUNIC_LOG_ERROR("RUNIC: renderer: bind a compute pipeline first");
        return false;
    }
    return true;
}

void RenderDevice::ComputeListBindComputePipeline(ComputeListId list, ComputePipelineId id) {
    Impl &d = *m_Impl;
    if (!CheckComputeList(*m_Impl, list, false)) {
        return;
    }
    const DeviceComputePipeline *pipeline = d.computePipelines.Get(id.value);
    if (pipeline == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: renderer: ComputeListBindComputePipeline: no such pipeline");
        return;
    }
    d.graph->AddComputeListBindPipeline(pipeline->driver);
    d.computeListPipeline = id;
}

void RenderDevice::ComputeListBindUniformSet(ComputeListId list, UniformSetId id, std::uint32_t setIndex) {
    Impl &d = *m_Impl;
    if (!CheckComputeList(*m_Impl, list, true)) {
        return;
    }
    const DeviceUniformSet *set = d.uniformSets.Get(id.value);
    const DeviceComputePipeline *pipeline = d.computePipelines.Get(d.computeListPipeline->value);
    if (set == nullptr || pipeline == nullptr || !SetFits(d, *set, pipeline->shader, setIndex)) {
        RUNIC_LOG_ERROR("RUNIC: renderer: the uniform set does not fit set {} of the bound pipeline's shader",
                        setIndex);
        return;
    }
    if (AddUniformSetUses(d, *set, true)) {
        d.graph->AddComputeListBindUniformSet(pipeline->driverShader, set->driver, setIndex);
    }
}

void RenderDevice::ComputeListSetPushConstant(ComputeListId list, std::span<const std::byte> data) {
    Impl &d = *m_Impl;
    if (!CheckComputeList(*m_Impl, list, true)) {
        return;
    }
    const DeviceComputePipeline *pipeline = d.computePipelines.Get(d.computeListPipeline->value);
    const DeviceShader *shader = d.shaders.Get(pipeline->shader.value);
    if (shader == nullptr || data.size() != shader->layout.pushConstantBytes) {
        RUNIC_LOG_ERROR("RUNIC: renderer: the push constant size does not match the shader's");
        return;
    }
    d.graph->AddComputeListSetPushConstant(pipeline->driverShader, data);
}

void RenderDevice::ComputeListDispatch(ComputeListId list, std::uint32_t groupsX, std::uint32_t groupsY,
                                       std::uint32_t groupsZ) {
    if (CheckComputeList(*m_Impl, list, true)) {
        m_Impl->graph->AddComputeListDispatch(groupsX, groupsY, groupsZ);
    }
}

void RenderDevice::ComputeListEnd() {
    Impl &d = *m_Impl;
    if (d.openList != OpenList::Compute) {
        RUNIC_LOG_ERROR("RUNIC: renderer: ComputeListEnd without an open compute list");
        return;
    }
    d.graph->AddComputeListEnd();
    d.openList = OpenList::None;
    d.computeList = {};
    d.computeListPipeline.reset();
}

// ---- labels -----------------------------------------------------------------------------------------

void RenderDevice::BeginLabel(std::string_view name, const LabelColor &color) { m_Impl->graph->BeginLabel(name, color); }
void RenderDevice::EndLabel() { m_Impl->graph->EndLabel(); }

} // namespace Runic::Renderer
