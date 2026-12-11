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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/rendering_device.cpp; rewritten in Runic types.

#include "RenderDevice.hpp"

#include "Boundary/WindowSurfaces.hpp"
#include "Device/DeviceResources.hpp"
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
#include <string>

namespace Runic::Renderer {

using namespace Detail;
using Usage = RenderGraph::ResourceUsage;

namespace {

constexpr bool kReorderCommands = true; // Godot's RENDER_GRAPH_REORDER
constexpr bool kFullBarriers = false;   // Godot's RENDER_GRAPH_FULL_BARRIERS, a debugging aid
// A swapchain keeps one image more than the frames in flight, so acquiring rarely waits.
constexpr std::uint32_t kExtraSwapChainImages = 1;
constexpr std::uint32_t kRequiredApiVersion = VK_API_VERSION_1_2;
constexpr float kNoClear = 0.0f;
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

// Where a kind comes in the preference order (lower first).
int Rank(DeviceKind kind, DevicePreference preference) {
    constexpr int kFirst = 0;
    constexpr int kSecond = 1;
    constexpr int kThird = 2;
    constexpr int kLast = 3;
    const DeviceKind preferred = preference == DevicePreference::Discrete ? DeviceKind::Discrete : DeviceKind::Integrated;
    const DeviceKind other = preference == DevicePreference::Discrete ? DeviceKind::Integrated : DeviceKind::Discrete;
    if (kind == preferred) {
        return kFirst;
    }
    if (kind == other) {
        return kSecond;
    }
    return kind == DeviceKind::Virtual ? kThird : kLast;
}

Usage UsageOf(const UniformBinding &binding) {
    switch (binding.type) {
    case UniformType::UniformBuffer: return Usage::UniformBufferRead;
    case UniformType::StorageBuffer: return binding.writable ? Usage::StorageBufferReadWrite : Usage::StorageBufferRead;
    case UniformType::StorageImage: return binding.writable ? Usage::StorageImageReadWrite : Usage::StorageImageRead;
    case UniformType::Sampler:
    case UniformType::Texture:
    case UniformType::SamplerWithTexture: break; // uniform sets of them arrive with REN-3
    }
    return Usage::None;
}

// What a uniform set can hold today: buffers and storage images, one per binding. Shaders may
// declare samplers, textures and arrays (their layouts do); sets of them arrive with REN-3.
bool UniformSetsSupport(const UniformBinding &binding) {
    constexpr std::uint32_t kSingleDescriptor = 1;
    const bool supportedType = binding.type == UniformType::UniformBuffer || binding.type == UniformType::StorageBuffer ||
                               binding.type == UniformType::StorageImage;
    return supportedType && binding.arraySize == kSingleDescriptor;
}

// The pipeline cache file's bytes (none when there is no path or no file yet).
std::vector<std::byte> ReadPipelineCache(const std::filesystem::path &path) {
    if (path.empty()) {
        return {};
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::vector<std::byte> data(bytes.size());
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
static void EndFrame(RenderDevice::Impl &d);
static void ExecuteFrame(RenderDevice::Impl &d, bool present);
static void DeferFree(RenderDevice::Impl &d, std::function<void()> free);
static DriverRenderPassId RenderPassFor(RenderDevice::Impl &d, const FramebufferFormat &format, AttachmentLoad load);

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
    auto context = VulkanContext::Create(contextSpec);
    if (!context) {
        return context.GetError();
    }
    impl->context = std::move(context).Value();
    VulkanContext &vulkan = *impl->context;

    // The window's surface first: the GPU must present to it.
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (spec.window != nullptr) {
        auto created = CreateWindowSurface(*spec.window, vulkan.Instance());
        if (!created) {
            return created.GetError();
        }
        surface = created.Value();
        impl->pendingWindow = spec.window;
        impl->pendingSurface = vulkan.SurfaceAdopt(surface, WindowDrawableSize(*spec.window));
    }

    // The GPU: the one RUNIC_GPU names, else the first in the preference order that can do the job.
    const std::vector<VulkanGpu> &gpus = vulkan.Gpus();
    std::vector<std::size_t> candidates;
    for (std::size_t i = 0; i < gpus.size(); ++i) {
        std::uint32_t family = 0;
        const bool usable = gpus[i].apiVersion >= kRequiredApiVersion && VulkanDriver::FindGraphicsQueueFamily(gpus[i], family) &&
                            (surface == VK_NULL_HANDLE || VulkanDriver::CanPresent(gpus[i], surface));
        RUNIC_LOG_INFO("RUNIC: renderer: GPU {}: {} ({}){}", i, gpus[i].name, KindName(gpus[i].kind),
                       usable ? "" : ", cannot be used");
        if (usable) {
            candidates.push_back(i);
        }
    }
    if (candidates.empty()) {
        if (surface != VK_NULL_HANDLE) {
            vulkan.SurfaceDestroy(impl->pendingSurface);
        }
        return Core::Fail(gpus.empty() ? std::string("no Vulkan GPU found")
                                        : std::format("no Vulkan {}.{} GPU that can draw (and present to the window)",
                                                      VK_API_VERSION_MAJOR(kRequiredApiVersion),
                                                      VK_API_VERSION_MINOR(kRequiredApiVersion)));
    }
    std::stable_sort(candidates.begin(), candidates.end(), [&](std::size_t a, std::size_t b) {
        return Rank(gpus[a].kind, spec.preference) < Rank(gpus[b].kind, spec.preference);
    });
    std::size_t chosen = candidates.front();
    if (const auto requested = GpuIndexFromEnvironment()) {
        if (std::find(candidates.begin(), candidates.end(), *requested) != candidates.end()) {
            chosen = *requested;
        } else {
            RUNIC_LOG_WARNING("RUNIC: renderer: GPU {} cannot be used; using GPU {}", *requested, chosen);
        }
    }

    auto driver = VulkanDriver::Create(vulkan, gpus[chosen], spec.framesInFlight);
    if (!driver) {
        if (surface != VK_NULL_HANDLE) {
            vulkan.SurfaceDestroy(impl->pendingSurface);
        }
        return driver.GetError();
    }
    impl->driver = std::move(driver).Value();
    impl->graph = std::make_unique<RenderGraph>(*impl->driver);

    impl->info.name = gpus[chosen].name;
    impl->info.apiVersion = impl->driver->ApiVersionText();
    impl->info.kind = gpus[chosen].kind;
    impl->info.validation = vulkan.ValidationEnabled();
    impl->info.debugLabels = vulkan.DebugUtilsEnabled();
    impl->info.pipelineCacheBytesLoaded = impl->driver->PipelineCacheCreate(ReadPipelineCache(spec.pipelineCachePath));

    impl->frames.resize(spec.framesInFlight);
    for (DeviceFrame &frame : impl->frames) {
        frame.commandPool = impl->driver->CommandPoolCreate();
        frame.commandBuffer = impl->driver->CommandBufferCreate(frame.commandPool);
        frame.fence = impl->driver->FenceCreate();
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
    VulkanDriver &driver = *d.driver;
    if (d.openList != OpenList::None) {
        RUNIC_LOG_ERROR("RUNIC: renderer: a list was still open when the device was destroyed");
    }
    // End the frame being recorded so its command buffer is complete, then wait for everything.
    d.graph->End(kReorderCommands, kFullBarriers, d.frames[d.frame].commandBuffer);
    driver.CommandBufferEnd(d.frames[d.frame].commandBuffer);
    driver.WaitIdle();
    if (auto saved = SavePipelineCache(); !saved) {
        RUNIC_LOG_WARNING("RUNIC: renderer: {}", saved.GetError().message);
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
    d.textures.Drain([&](DeviceTexture &texture) { driver.TextureFree(texture.driver); });
    d.buffers.Drain([&](DeviceBuffer &buffer) { driver.BufferFree(buffer.driver); });
    for (auto &[key, pass] : d.renderPasses) {
        driver.RenderPassFree(pass);
    }
    for (DeviceFrame &frame : d.frames) {
        driver.FenceFree(frame.fence);
        driver.CommandPoolFree(frame.commandPool);
    }
    d.graph.reset();
    d.driver.reset();
    d.context.reset();
}

const DeviceInfo &RenderDevice::Info() const { return m_Impl->info; }

// ---- the pipeline cache (Godot's _load_pipeline_cache and _save_pipeline_cache) -------------------

Core::Result<void> RenderDevice::SavePipelineCache() {
    const std::filesystem::path &path = m_Impl->spec.pipelineCachePath;
    if (path.empty()) {
        return {};
    }
    const std::vector<std::byte> data = m_Impl->driver->PipelineCacheSerialize();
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

static void BeginFrame(RenderDevice::Impl &d) {
    DeviceFrame &frame = d.frames[d.frame];
    // Wait for the GPU to finish the frame that last used this slot, then free what it used.
    if (frame.fenceSignaled) {
        d.driver->FenceWait(frame.fence);
        frame.fenceSignaled = false;
    }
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
    d.driver->QueueExecuteAndPresent({&frame.commandBuffer, kOneItem}, frame.fence, swapChains);
    frame.fenceSignaled = true;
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

void RenderDevice::Flush() {
    Impl &d = *m_Impl;
    // Godot's _flush_and_stall_for_all_frames: wait for the other frames, submit this one without
    // presenting, then begin it again (which waits for it).
    for (std::uint32_t i = 0; i < d.frames.size(); ++i) {
        if (i != d.frame && d.frames[i].fenceSignaled) {
            d.driver->FenceWait(d.frames[i].fence);
            d.frames[i].fenceSignaled = false;
        }
    }
    EndFrame(d);
    ExecuteFrame(d, false);
    BeginFrame(d);
}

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
    const DriverBufferId driver = d.driver->BufferCreate(spec.size, spec.usage, MemoryKind::GpuOnly);
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectKind::Buffer, driver.id, spec.name);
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
    const DriverBufferId staging = d.driver->BufferCreate(data.size(), BufferUsage::CopyFrom, MemoryKind::Upload);
    if (!staging) {
        return Core::Fail("UpdateBuffer: no memory for the staging buffer");
    }
    std::memcpy(d.driver->BufferMap(staging), data.data(), data.size());
    d.driver->BufferUnmap(staging);
    const RenderGraph::RecordedBufferCopy copy{staging, {kBufferStart, offset, data.size()}};
    d.graph->AddBufferUpdate(buffer->driver, buffer->tracker.get(), {&copy, kOneItem});
    VulkanDriver *driver = d.driver.get();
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
    const DriverBufferId readback = d.driver->BufferCreate(size, BufferUsage::CopyTo, MemoryKind::Readback);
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
    const DriverTextureId driver = d.driver->TextureCreate(spec);
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectKind::Texture, driver.id, spec.name);
    auto tracker = std::make_unique<RenderGraph::ResourceTracker>();
    tracker->textureDriverId = driver;
    tracker->depth = IsDepthFormat(spec.format);
    return TextureId{d.textures.Insert(DeviceTexture{driver, spec, std::move(tracker)})};
}

std::vector<std::byte> RenderDevice::GetTextureData(TextureId id) {
    Impl &d = *m_Impl;
    DeviceTexture *texture = d.textures.Get(id.value);
    if (texture == nullptr) {
        RUNIC_LOG_ERROR("RUNIC: renderer: GetTextureData: no such texture");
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
    const Extent size = texture->spec.size;
    const std::uint64_t bytes = std::uint64_t{size.width} * size.height * FormatBytes(texture->spec.format);
    const DriverBufferId readback = d.driver->BufferCreate(bytes, BufferUsage::CopyTo, MemoryKind::Readback);
    if (!readback) {
        return {};
    }
    d.graph->AddTextureGetData(texture->driver, texture->tracker.get(), readback,
                               {kBufferStart, size, IsDepthFormat(texture->spec.format)});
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
    if (pushConstantBytes > d.driver->Capabilities().maxPushConstantBytes) {
        RUNIC_LOG_ERROR("RUNIC: renderer: shader {}: {} push constant bytes exceed the GPU's {}", spec.name,
                        pushConstantBytes, d.driver->Capabilities().maxPushConstantBytes);
        return {};
    }
    const DriverShaderId driver = d.driver->ShaderCreate(spec, layout.Value());
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectKind::Shader, driver.id, spec.name);
    return ShaderId{d.shaders.Insert(DeviceShader{driver, std::move(layout).Value(), compute})};
}

UniformSetId RenderDevice::CreateUniformSet(std::span<const Uniform> uniforms, ShaderId shaderId, std::uint32_t setIndex) {
    Impl &d = *m_Impl;
    const DeviceShader *shader = d.shaders.Get(shaderId.value);
    if (shader == nullptr || setIndex >= shader->layout.uniformSets.size()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: no such shader or set {}", setIndex);
        return {};
    }
    const std::vector<UniformBinding> &layout = shader->layout.uniformSets[setIndex];
    if (uniforms.size() != layout.size()) {
        RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: set {} has {} bindings, {} given", setIndex, layout.size(),
                        uniforms.size());
        return {};
    }
    std::vector<DriverUniform> driverUniforms;
    std::vector<DeviceUniformSet::Use> uses;
    for (const Uniform &uniform : uniforms) {
        const auto binding = std::find_if(layout.begin(), layout.end(),
                                          [&](const UniformBinding &b) { return b.binding == uniform.binding; });
        if (binding == layout.end() || binding->type != uniform.type) {
            RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} is not in set {} as that type", uniform.binding,
                            setIndex);
            return {};
        }
        if (!UniformSetsSupport(*binding)) {
            RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} is a sampler, texture or array (REN-3)",
                            uniform.binding);
            return {};
        }
        DriverUniform driverUniform{uniform.binding, uniform.type, {}, {}};
        if (uniform.type == UniformType::StorageImage) {
            const DeviceTexture *texture = d.textures.Get(uniform.texture.value);
            if (texture == nullptr) {
                RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} names no texture", uniform.binding);
                return {};
            }
            driverUniform.texture = texture->driver;
        } else {
            const DeviceBuffer *buffer = d.buffers.Get(uniform.buffer.value);
            if (buffer == nullptr) {
                RUNIC_LOG_ERROR("RUNIC: renderer: CreateUniformSet: binding {} names no buffer", uniform.binding);
                return {};
            }
            driverUniform.buffer = buffer->driver;
        }
        driverUniforms.push_back(driverUniform);
        uses.push_back({uniform.buffer, uniform.texture, UsageOf(*binding)});
    }
    const DriverUniformSetId driver = d.driver->UniformSetCreate(driverUniforms, shader->driver, setIndex);
    if (!driver) {
        return {};
    }
    return UniformSetId{d.uniformSets.Insert(DeviceUniformSet{driver, shaderId, setIndex, std::move(uses)})};
}

static DriverRenderPassId RenderPassFor(RenderDevice::Impl &d, const FramebufferFormat &format, AttachmentLoad load) {
    const RenderPassKey key{format.colors, format.depth, load};
    if (const auto found = d.renderPasses.find(key); found != d.renderPasses.end()) {
        return found->second;
    }
    AttachmentLoadOp loadOp = AttachmentLoadOp::Clear;
    if (load == AttachmentLoad::Keep) {
        loadOp = AttachmentLoadOp::Load;
    } else if (load == AttachmentLoad::Discard) {
        loadOp = AttachmentLoadOp::DontCare;
    }
    // The graph moves the attachments into their attachment layouts before the pass, so the pass
    // keeps them there.
    std::vector<RenderPassAttachment> attachments;
    for (DataFormat color : format.colors) {
        attachments.push_back({color, loadOp, AttachmentStoreOp::Store, TextureLayout::ColorAttachmentOptimal,
                               TextureLayout::ColorAttachmentOptimal});
    }
    if (format.depth != DataFormat::Undefined) {
        attachments.push_back({format.depth, loadOp, AttachmentStoreOp::Store, TextureLayout::DepthStencilAttachmentOptimal,
                               TextureLayout::DepthStencilAttachmentOptimal});
    }
    const DriverRenderPassId pass = d.driver->RenderPassCreate(attachments);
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
    DriverRenderPipelineSpec driverSpec;
    driverSpec.shader = shader->driver;
    driverSpec.renderPass = RenderPassFor(d, spec.framebufferFormat, AttachmentLoad::Clear);
    driverSpec.colorAttachmentCount = static_cast<std::uint32_t>(spec.framebufferFormat.colors.size());
    driverSpec.vertexLayout = &spec.vertexLayout;
    driverSpec.topology = spec.topology;
    driverSpec.cull = spec.cull;
    driverSpec.depthTest = spec.depthTest;
    driverSpec.depthWrite = spec.depthWrite;
    const DriverPipelineId driver = d.driver->RenderPipelineCreate(driverSpec);
    if (!driver) {
        RUNIC_LOG_ERROR("RUNIC: renderer: render pipeline {} could not be created", spec.name);
        return {};
    }
    d.driver->SetObjectName(ObjectKind::Pipeline, driver.id, spec.name);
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
    const DriverPipelineId driver = d.driver->ComputePipelineCreate(shader->driver);
    if (!driver) {
        RUNIC_LOG_ERROR("RUNIC: renderer: compute pipeline {} could not be created", spec.name);
        return {};
    }
    d.driver->SetObjectName(ObjectKind::Pipeline, driver.id, spec.name);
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
        const bool depth = IsDepthFormat(texture->spec.format);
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
        d.driver->FramebufferCreate(RenderPassFor(d, format, AttachmentLoad::Clear), driverTextures, size);
    if (!driver) {
        return {};
    }
    d.driver->SetObjectName(ObjectKind::Framebuffer, driver.id, spec.name);
    return FramebufferId{d.framebuffers.Insert(DeviceFramebuffer{driver, spec.attachments, format, size})};
}

FramebufferFormat RenderDevice::GetFramebufferFormat(FramebufferId id) const {
    const DeviceFramebuffer *framebuffer = m_Impl->framebuffers.Get(id.value);
    return framebuffer != nullptr ? framebuffer->format : FramebufferFormat{};
}

// ---- frees: the handle dies now, the GPU object when the frame's GPU work is done ----

void RenderDevice::Free(BufferId id) {
    if (auto buffer = m_Impl->buffers.Remove(id.value)) {
        VulkanDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, b = std::make_shared<DeviceBuffer>(std::move(*buffer))] { driver->BufferFree(b->driver); });
    }
}
void RenderDevice::Free(TextureId id) {
    if (auto texture = m_Impl->textures.Remove(id.value)) {
        VulkanDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, t = std::make_shared<DeviceTexture>(std::move(*texture))] { driver->TextureFree(t->driver); });
    }
}
void RenderDevice::Free(ShaderId id) {
    if (auto shader = m_Impl->shaders.Remove(id.value)) {
        VulkanDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, s = shader->driver] { driver->ShaderFree(s); });
    }
}
void RenderDevice::Free(UniformSetId id) {
    if (auto set = m_Impl->uniformSets.Remove(id.value)) {
        VulkanDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, s = set->driver] { driver->UniformSetFree(s); });
    }
}
void RenderDevice::Free(RenderPipelineId id) {
    if (auto pipeline = m_Impl->renderPipelines.Remove(id.value)) {
        VulkanDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, p = pipeline->driver] { driver->PipelineFree(p); });
    }
}
void RenderDevice::Free(ComputePipelineId id) {
    if (auto pipeline = m_Impl->computePipelines.Remove(id.value)) {
        VulkanDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, p = pipeline->driver] { driver->PipelineFree(p); });
    }
}
void RenderDevice::Free(FramebufferId id) {
    if (auto framebuffer = m_Impl->framebuffers.Remove(id.value)) {
        VulkanDriver *driver = m_Impl->driver.get();
        DeferFree(*m_Impl, [driver, f = framebuffer->driver] { driver->FramebufferFree(f); });
    }
}

// ---- screens ----------------------------------------------------------------------------------------

Core::Result<ScreenId> RenderDevice::CreateScreen(Window::Window &window) {
    Impl &d = *m_Impl;
    SurfaceId surface;
    if (d.pendingWindow == &window && d.pendingSurface) {
        surface = d.pendingSurface;
        d.pendingSurface = {};
        d.pendingWindow = nullptr;
    } else {
        auto created = CreateWindowSurface(window, d.context->Instance());
        if (!created) {
            return created.GetError();
        }
        surface = d.context->SurfaceAdopt(created.Value(), WindowDrawableSize(window));
    }
    DeviceScreen screen;
    screen.window = &window;
    screen.surface = surface;
    screen.swapChain = d.driver->SwapChainCreate(surface);
    const std::uint32_t desired = static_cast<std::uint32_t>(d.frames.size()) + kExtraSwapChainImages;
    if (d.driver->SwapChainResize(screen.swapChain, desired)) {
        screen.info.size = d.driver->SwapChainExtent(screen.swapChain);
        screen.info.format = {{d.driver->SwapChainFormat(screen.swapChain)}, DataFormat::Undefined};
        screen.info.imageCount = d.driver->SwapChainImageCount(screen.swapChain);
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
    d.context->SurfaceSetSize(screen->surface, WindowDrawableSize(*screen->window));
    bool resizeRequired = false;
    DriverFramebufferId framebuffer = d.driver->SwapChainAcquireFramebuffer(screen->swapChain, d.frame, resizeRequired);
    if (resizeRequired) {
        const bool hadImages = screen->info.imageCount > 0;
        Flush();
        d.driver->WaitIdle();
        const std::uint32_t desired = static_cast<std::uint32_t>(d.frames.size()) + kExtraSwapChainImages;
        if (!d.driver->SwapChainResize(screen->swapChain, desired)) {
            screen->info.imageCount = kNoImages;
            return Core::Fail("PrepareScreen: the window has no area");
        }
        if (hadImages) {
            screen->info.resizes++;
        }
        screen->info.size = d.driver->SwapChainExtent(screen->swapChain);
        screen->info.format = {{d.driver->SwapChainFormat(screen->swapChain)}, DataFormat::Undefined};
        screen->info.imageCount = d.driver->SwapChainImageCount(screen->swapChain);
        resizeRequired = false;
        framebuffer = d.driver->SwapChainAcquireFramebuffer(screen->swapChain, d.frame, resizeRequired);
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
    d.driver->WaitIdle();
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
    const ClearValue clearValue{clear, kNoClear};
    d.graph->AddDrawListBegin(d.driver->SwapChainRenderPass(screen->swapChain), screen->framebuffer, region,
                              {&clearValue, kOneItem}, PipelineStages::ColorAttachmentOutput);
    d.graph->AddDrawListSetViewport(region);
    d.graph->AddDrawListSetScissor(region);
    d.drawListFormat = screen->info.format;
    d.openList = OpenList::Draw;
    d.drawList = DrawListId{++d.listCounter};
    return d.drawList;
}

DrawListId RenderDevice::DrawListBegin(FramebufferId id, AttachmentLoad load, std::span<const ClearColor> clearColors,
                                       float clearDepth) {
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
    std::vector<ClearValue> clears;
    for (std::size_t i = 0; i < framebuffer->format.colors.size(); ++i) {
        clears.push_back({i < clearColors.size() ? clearColors[i] : ClearColor{kNoClear}, kNoClear});
    }
    PipelineStages stages = PipelineStages::ColorAttachmentOutput;
    if (framebuffer->format.depth != DataFormat::Undefined) {
        clears.push_back({ClearColor{kNoClear}, clearDepth});
        stages = stages | PipelineStages::EarlyFragmentTests | PipelineStages::LateFragmentTests;
    }
    const PixelRect region{kOrigin, kOrigin, framebuffer->size};
    d.graph->AddDrawListBegin(RenderPassFor(d, framebuffer->format, load), framebuffer->driver, region, clears, stages);
    for (TextureId attachment : framebuffer->attachments) {
        DeviceTexture *texture = d.textures.Get(attachment.value);
        if (texture == nullptr) {
            RUNIC_LOG_ERROR("RUNIC: renderer: DrawListBegin: an attachment of the framebuffer was freed");
            continue;
        }
        d.graph->AddDrawListUsage(texture->tracker.get(), IsDepthFormat(texture->spec.format)
                                                              ? Usage::AttachmentDepthStencilReadWrite
                                                              : Usage::AttachmentColorReadWrite);
    }
    d.graph->AddDrawListSetViewport(region);
    d.graph->AddDrawListSetScissor(region);
    d.drawListFormat = framebuffer->format;
    d.openList = OpenList::Draw;
    d.drawList = DrawListId{++d.listCounter};
    return d.drawList;
}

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
    if (!CheckDrawList(*m_Impl, list, false)) {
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
        } else if (const DeviceTexture *texture = d.textures.Get(use.texture.value)) {
            tracker = texture->tracker.get();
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
    if (!CheckDrawList(*m_Impl, list, true)) {
        return;
    }
    const DeviceUniformSet *set = d.uniformSets.Get(id.value);
    const DeviceRenderPipeline *pipeline = d.renderPipelines.Get(d.drawListPipeline->value);
    if (set == nullptr || pipeline == nullptr || set->shader != pipeline->shader || set->setIndex != setIndex) {
        RUNIC_LOG_ERROR("RUNIC: renderer: the uniform set was not made for set {} of the bound pipeline's shader", setIndex);
        return;
    }
    if (AddUniformSetUses(d, *set, false)) {
        d.graph->AddDrawListBindUniformSet(pipeline->driverShader, set->driver, setIndex);
    }
}

void RenderDevice::DrawListBindVertexBuffer(DrawListId list, BufferId id, std::uint64_t offset) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, false)) {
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

void RenderDevice::DrawListSetPushConstant(DrawListId list, std::span<const std::byte> data) {
    Impl &d = *m_Impl;
    if (!CheckDrawList(*m_Impl, list, true)) {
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
    if (CheckDrawList(*m_Impl, list, true)) {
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
    if (set == nullptr || pipeline == nullptr || set->shader != pipeline->shader || set->setIndex != setIndex) {
        RUNIC_LOG_ERROR("RUNIC: renderer: the uniform set was not made for set {} of the bound pipeline's shader", setIndex);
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
