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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device.h (RD::Uniform's get_id and set_id), platform/linuxbsd/x11/display_server_x11.cpp (the device's creation, its windows and their destruction); rewritten in Runic types.

// The public render device (Public/RenderDevice.hpp): Godot's public API forwarding to Godot's whole class, and what
// Godot's DisplayServer does for the device (the context, the windows' surfaces and screens).

#include "RenderDevice.hpp"

#include "Boundary/WindowSurfaces.hpp"
#include "Device/ErrorChecks.hpp"
#include "Device/RenderingDevice.hpp"
#include "Drivers/Vulkan/VulkanContext.hpp"

#include <utility>

namespace Runic::Renderer {

namespace {

constexpr std::string_view kErrorArea = "render device";

// A uniform with one id holds it alone, at index 0.
constexpr std::uint32_t kSingleIdIndex = 0;

Detail::VulkanContext &VulkanOf(Detail::ContextDriver *context) {
    // Runic's only context driver is Vulkan's (Godot's D3D12 and Metal drivers are not ported).
    return *static_cast<Detail::VulkanContext *>(context);
}

} // namespace

// ---- RD::Uniform -------------------------------------------------------------------------------------------------

Core::Rid Uniform::GetId(std::uint32_t idx) const {
    if (m_Id.IsValid()) {
        RUNIC_ERR_FAIL_COND_V(idx != kSingleIdIndex, Core::Rid());
        return m_Id;
    } else {
        RUNIC_CRASH_BAD_UNSIGNED_INDEX(idx, m_Ids.size());
        return m_Ids[idx];
    }
}

void Uniform::SetId(std::uint32_t idx, Core::Rid id) {
    if (m_Id.IsValid()) {
        RUNIC_ERR_FAIL_COND(idx != kSingleIdIndex);
        m_Id = id;
    } else {
        RUNIC_CRASH_BAD_UNSIGNED_INDEX(idx, m_Ids.size());
        m_Ids[idx] = id;
    }
}

// ---- creation and windows (Godot's DisplayServer) ----------------------------------------------------------------

RenderDevice::RenderDevice(std::unique_ptr<Detail::ContextDriver> ownedContext, Detail::ContextDriver *context,
                           std::unique_ptr<Detail::RenderingDevice> device)
    : m_OwnedContext(std::move(ownedContext)), m_Context(context), m_Device(std::move(device)) {}

Core::Result<std::unique_ptr<RenderDevice>> RenderDevice::Create(const RenderDeviceSpec &spec) {
    Detail::VulkanContextSpec contextSpec;
    contextSpec.applicationName = spec.applicationName;
    contextSpec.validation = spec.validation;
    contextSpec.generateSpirvDebugInfo = spec.generateSpirvDebugInfo;
    if (spec.window != nullptr) {
        contextSpec.surfaceExtensions = Detail::WindowSurfaceExtensions();
    }
    auto context = std::make_unique<Detail::VulkanContext>(std::move(contextSpec));
    if (auto initialized = context->Initialize(); !initialized) {
        return initialized.GetError();
    }
    Detail::ContextDriver *contextDriver = context.get();
    std::unique_ptr<RenderDevice> device(
        new RenderDevice(std::move(context), contextDriver, std::make_unique<Detail::RenderingDevice>()));

    // The main window's surface first: the GPU must present to it.
    WindowId mainWindow = kInvalidWindowId;
    if (spec.window != nullptr) {
        auto surface = Detail::CreateWindowSurface(*spec.window, VulkanOf(contextDriver).InstanceGet());
        if (!surface) {
            return surface.GetError();
        }
        const VkSurfaceKHR vkSurface = surface.Value();
        if (auto created = contextDriver->WindowCreate(kMainWindowId, &vkSurface); !created) {
            return created.GetError();
        }
        const Math::IVec2 size = Detail::WindowDrawableSize(*spec.window);
        contextDriver->WindowSetSize(kMainWindowId, static_cast<std::uint32_t>(size.x),
                                     static_cast<std::uint32_t>(size.y));
        mainWindow = kMainWindowId;
    }

    if (auto initialized = device->m_Device->Initialize(contextDriver, mainWindow, spec); !initialized) {
        if (mainWindow != kInvalidWindowId) {
            contextDriver->WindowDestroy(mainWindow);
        }
        return initialized.GetError();
    }

    if (mainWindow != kInvalidWindowId) {
        if (auto screen = device->m_Device->ScreenCreate(mainWindow); !screen) {
            contextDriver->WindowDestroy(mainWindow);
            return screen.GetError();
        }
        device->m_Windows.emplace(mainWindow, spec.window);
    }
    return device;
}

RenderDevice::~RenderDevice() {
    // Godot's DisplayServer: every window's screen, then its surface, then the device, then the context.
    for (const auto &[window, osWindow] : m_Windows) {
        static_cast<void>(m_Device->ScreenFree(window));
        m_Context->WindowDestroy(window);
    }
    m_Windows.clear();
    m_Device.reset();
    m_OwnedContext.reset();
}

Core::Result<void> RenderDevice::WindowCreate(WindowId window, const Window::Window &osWindow) {
    RUNIC_ERR_FAIL_COND_V_MSG(m_OwnedContext == nullptr, Detail::ErrUnavailable(),
                              "A local device renders offscreen only.");
    RUNIC_ERR_FAIL_COND_V_MSG(!VulkanOf(m_Context).SurfacesEnabled(), Detail::ErrUnavailable(),
                              "The device was created without a window: it has no surface extensions.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_Windows.contains(window), Detail::ErrInvalidParameter(),
                              "The window already has a surface.");

    auto surface = Detail::CreateWindowSurface(osWindow, VulkanOf(m_Context).InstanceGet());
    if (!surface) {
        return surface.GetError();
    }
    const VkSurfaceKHR vkSurface = surface.Value();
    if (auto created = m_Context->WindowCreate(window, &vkSurface); !created) {
        return created.GetError();
    }
    const Math::IVec2 size = Detail::WindowDrawableSize(osWindow);
    m_Context->WindowSetSize(window, static_cast<std::uint32_t>(size.x), static_cast<std::uint32_t>(size.y));

    if (auto screen = m_Device->ScreenCreate(window); !screen) {
        m_Context->WindowDestroy(window);
        return screen.GetError();
    }
    m_Windows.emplace(window, &osWindow);
    return {};
}

void RenderDevice::WindowDestroy(WindowId window) {
    const auto found = m_Windows.find(window);
    RUNIC_ERR_FAIL_COND_MSG(found == m_Windows.end(), "The window has no surface on this device.");
    static_cast<void>(m_Device->ScreenFree(window));
    m_Context->WindowDestroy(window);
    m_Windows.erase(found);
}

void RenderDevice::WindowUpdateSize(WindowId window) {
    const auto found = m_Windows.find(window);
    if (found == m_Windows.end()) {
        return;
    }
    const Math::IVec2 size = Detail::WindowDrawableSize(*found->second);
    const auto width = static_cast<std::uint32_t>(size.x);
    const auto height = static_cast<std::uint32_t>(size.y);
    const Detail::SurfaceId surface = m_Context->SurfaceGetFromWindow(window);
    if (m_Context->SurfaceGetWidth(surface) != width || m_Context->SurfaceGetHeight(surface) != height) {
        m_Context->WindowSetSize(window, width, height);
    }
}

ValidationReport RenderDevice::ValidationMessages() const {
    ValidationReport report = VulkanOf(m_Context).Report();
    report.enabled = VulkanOf(m_Context).ValidationEnabled();
    return report;
}

Detail::RenderingDevice &RenderDevice::GetRenderingDevice() const { return *m_Device; }

std::unique_ptr<RenderDevice> RenderDevice::CreateLocalDevice() {
    std::unique_ptr<Detail::RenderingDevice> local = m_Device->CreateLocalDevice();
    if (local == nullptr) {
        return nullptr;
    }
    // The local device shares this device's context (owned here).
    return std::unique_ptr<RenderDevice>(new RenderDevice(nullptr, m_Context, std::move(local)));
}

// ---- buffer management ---------------------------------------------------------------------------------------------

Core::Result<void> RenderDevice::BufferCopy(Core::Rid srcBuffer, Core::Rid dstBuffer, std::uint32_t srcOffset,
                                            std::uint32_t dstOffset, std::uint32_t size) {
    return m_Device->BufferCopy(srcBuffer, dstBuffer, srcOffset, dstOffset, size);
}
Core::Result<void> RenderDevice::BufferUpdate(Core::Rid buffer, std::uint32_t offset, std::uint32_t size,
                                              const void *data, bool skipCheck) {
    return m_Device->BufferUpdate(buffer, offset, size, data, skipCheck);
}
Core::Result<void> RenderDevice::BufferClear(Core::Rid buffer, std::uint32_t offset, std::uint32_t size) {
    return m_Device->BufferClear(buffer, offset, size);
}
std::vector<std::uint8_t> RenderDevice::BufferGetData(Core::Rid buffer, std::uint32_t offset, std::uint32_t size) {
    return m_Device->BufferGetData(buffer, offset, size);
}
Core::Result<void> RenderDevice::BufferGetDataAsync(Core::Rid buffer, const DataCallback &callback,
                                                    std::uint32_t offset, std::uint32_t size) {
    return m_Device->BufferGetDataAsync(buffer, callback, offset, size);
}
std::uint64_t RenderDevice::BufferGetDeviceAddress(Core::Rid buffer) {
    return m_Device->BufferGetDeviceAddress(buffer);
}
std::uint8_t *RenderDevice::BufferPersistentMapAdvance(Core::Rid buffer) {
    return m_Device->BufferPersistentMapAdvance(buffer);
}
void RenderDevice::BufferFlush(Core::Rid buffer) { m_Device->BufferFlush(buffer); }

// ---- texture -------------------------------------------------------------------------------------------------------

TextureId RenderDevice::TextureCreate(const TextureFormat &format, const TextureView &view,
                                      const std::vector<std::vector<std::uint8_t>> &data) {
    return m_Device->TextureCreate(format, view, data);
}
TextureId RenderDevice::TextureCreateShared(const TextureView &view, TextureId withTexture) {
    return m_Device->TextureCreateShared(view, withTexture);
}
TextureId RenderDevice::TextureCreateFromExtension(TextureType type, DataFormat format, TextureSamples samples,
                                                   TextureUsage usage, std::uint64_t image, std::uint64_t width,
                                                   std::uint64_t height, std::uint64_t depth, std::uint64_t layers,
                                                   std::uint64_t mipmaps) {
    return m_Device->TextureCreateFromExtension(type, format, samples, usage, image, width, height, depth, layers,
                                                mipmaps);
}
TextureId RenderDevice::TextureCreateSharedFromSlice(const TextureView &view, TextureId withTexture,
                                                     std::uint32_t layer, std::uint32_t mipmap, std::uint32_t mipmaps,
                                                     TextureSliceType sliceType, std::uint32_t layers) {
    return m_Device->TextureCreateSharedFromSlice(view, withTexture, layer, mipmap, mipmaps, sliceType, layers);
}
Core::Result<void> RenderDevice::TextureUpdate(TextureId texture, std::uint32_t layer,
                                               const std::vector<std::uint8_t> &data) {
    return m_Device->TextureUpdate(texture, layer, data);
}
std::vector<std::uint8_t> RenderDevice::TextureGetData(TextureId texture, std::uint32_t layer) {
    return m_Device->TextureGetData(texture, layer);
}
Core::Result<void> RenderDevice::TextureGetDataAsync(TextureId texture, std::uint32_t layer,
                                                     const DataCallback &callback) {
    return m_Device->TextureGetDataAsync(texture, layer, callback);
}
bool RenderDevice::TextureIsFormatSupportedForUsage(DataFormat format, TextureUsage usage) const {
    return m_Device->TextureIsFormatSupportedForUsage(format, usage);
}
bool RenderDevice::TextureIsShared(TextureId texture) { return m_Device->TextureIsShared(texture); }
bool RenderDevice::TextureIsValid(TextureId texture) { return m_Device->TextureIsValid(texture); }
TextureFormat RenderDevice::TextureGetFormat(TextureId texture) { return m_Device->TextureGetFormat(texture); }
TextureSamples RenderDevice::TextureGetNearestSupportedSamples(const TextureFormat &format) {
    return m_Device->TextureGetNearestSupportedSamples(format);
}
Math::IVec2 RenderDevice::TextureSize(TextureId texture) { return m_Device->TextureSize(texture); }
std::uint64_t RenderDevice::TextureGetNativeHandle(TextureId texture) {
    return m_Device->TextureGetNativeHandle(texture);
}
Core::Result<void> RenderDevice::TextureCopy(TextureId fromTexture, TextureId toTexture, const Math::Vec3 &from,
                                             const Math::Vec3 &to, const Math::Vec3 &size, std::uint32_t srcMipmap,
                                             std::uint32_t dstMipmap, std::uint32_t srcLayer, std::uint32_t dstLayer) {
    return m_Device->TextureCopy(fromTexture, toTexture, from, to, size, srcMipmap, dstMipmap, srcLayer, dstLayer);
}
Core::Result<void> RenderDevice::TextureClear(TextureId texture, const ClearColor &color, std::uint32_t baseMipmap,
                                              std::uint32_t mipmaps, std::uint32_t baseLayer, std::uint32_t layers) {
    return m_Device->TextureClear(texture, color, baseMipmap, mipmaps, baseLayer, layers);
}
Core::Result<void> RenderDevice::TextureResolveMultisample(TextureId fromTexture, TextureId toTexture) {
    return m_Device->TextureResolveMultisample(fromTexture, toTexture);
}
void RenderDevice::TextureSetDiscardable(TextureId texture, bool discardable) {
    m_Device->TextureSetDiscardable(texture, discardable);
}
bool RenderDevice::TextureIsDiscardable(TextureId texture) { return m_Device->TextureIsDiscardable(texture); }

// ---- vrs -----------------------------------------------------------------------------------------------------------

VrsMethod RenderDevice::VrsGetMethod() const { return m_Device->VrsGetMethod(); }
DataFormat RenderDevice::VrsGetFormat() const { return m_Device->VrsGetFormat(); }
Math::IVec2 RenderDevice::VrsGetTexelSize() const { return m_Device->VrsGetTexelSize(); }

// ---- framebuffer ---------------------------------------------------------------------------------------------------

FramebufferFormatId RenderDevice::FramebufferFormatCreate(const std::vector<AttachmentFormat> &format,
                                                          std::uint32_t viewCount, std::int32_t vrsAttachment) {
    return m_Device->FramebufferFormatCreate(format, viewCount, vrsAttachment);
}
FramebufferFormatId RenderDevice::FramebufferFormatCreateMultipass(const std::vector<AttachmentFormat> &attachments,
                                                                   const std::vector<FramebufferPass> &passes,
                                                                   std::uint32_t viewCount,
                                                                   std::int32_t vrsAttachment) {
    return m_Device->FramebufferFormatCreateMultipass(attachments, passes, viewCount, vrsAttachment);
}
FramebufferFormatId RenderDevice::FramebufferFormatCreateEmpty(TextureSamples samples) {
    return m_Device->FramebufferFormatCreateEmpty(samples);
}
TextureSamples RenderDevice::FramebufferFormatGetTextureSamples(FramebufferFormatId format, std::uint32_t pass) {
    return m_Device->FramebufferFormatGetTextureSamples(format, pass);
}
FramebufferId RenderDevice::FramebufferCreate(const std::vector<TextureId> &textureAttachments,
                                              FramebufferFormatId formatCheck, std::uint32_t viewCount) {
    return m_Device->FramebufferCreate(textureAttachments, formatCheck, viewCount);
}
FramebufferId RenderDevice::FramebufferCreateMultipass(const std::vector<TextureId> &textureAttachments,
                                                       const std::vector<FramebufferPass> &passes,
                                                       FramebufferFormatId formatCheck, std::uint32_t viewCount) {
    return m_Device->FramebufferCreateMultipass(textureAttachments, passes, formatCheck, viewCount);
}
FramebufferId RenderDevice::FramebufferCreateEmpty(const Math::IVec2 &size, TextureSamples samples,
                                                   FramebufferFormatId formatCheck) {
    return m_Device->FramebufferCreateEmpty(size, samples, formatCheck);
}
bool RenderDevice::FramebufferIsValid(FramebufferId framebuffer) const {
    return m_Device->FramebufferIsValid(framebuffer);
}
void RenderDevice::FramebufferSetInvalidationCallback(FramebufferId framebuffer, InvalidationCallback callback,
                                                      void *userdata) {
    m_Device->FramebufferSetInvalidationCallback(framebuffer, callback, userdata);
}
FramebufferFormatId RenderDevice::FramebufferGetFormat(FramebufferId framebuffer) {
    return m_Device->FramebufferGetFormat(framebuffer);
}
Math::Vec2 RenderDevice::FramebufferGetSize(FramebufferId framebuffer) {
    return m_Device->FramebufferGetSize(framebuffer);
}

// ---- sampler -------------------------------------------------------------------------------------------------------

SamplerId RenderDevice::SamplerCreate(const SamplerState &state) { return m_Device->SamplerCreate(state); }
bool RenderDevice::SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter samplerFilter) const {
    return m_Device->SamplerIsFormatSupportedForFilter(format, samplerFilter);
}

// ---- vertex array --------------------------------------------------------------------------------------------------

BufferId RenderDevice::VertexBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data,
                                          BufferCreationBits creationBits) {
    return m_Device->VertexBufferCreate(sizeBytes, data, creationBits);
}
VertexFormatId RenderDevice::VertexFormatCreate(const std::vector<VertexAttribute> &vertexDescriptions) {
    return m_Device->VertexFormatCreate(vertexDescriptions);
}
VertexArrayId RenderDevice::VertexArrayCreate(std::uint32_t vertexCount, VertexFormatId vertexFormat,
                                              const std::vector<BufferId> &srcBuffers,
                                              const std::vector<std::uint64_t> &offsets) {
    return m_Device->VertexArrayCreate(vertexCount, vertexFormat, srcBuffers, offsets);
}
BufferId RenderDevice::IndexBufferCreate(std::uint32_t indexCount, IndexFormat format,
                                         std::span<const std::uint8_t> data, bool useRestartIndices,
                                         BufferCreationBits creationBits) {
    return m_Device->IndexBufferCreate(indexCount, format, data, useRestartIndices, creationBits);
}
IndexArrayId RenderDevice::IndexArrayCreate(BufferId indexBuffer, std::uint32_t indexOffset, std::uint32_t indexCount) {
    return m_Device->IndexArrayCreate(indexBuffer, indexOffset, indexCount);
}

// ---- shader --------------------------------------------------------------------------------------------------------

void RenderDevice::Barrier(BarrierMask from, BarrierMask to) { m_Device->Barrier(from, to); }
void RenderDevice::FullBarrier() { m_Device->FullBarrier(); }
void RenderDevice::DrawCommandInsertLabel(std::string labelName, const LabelColor &color) {
    m_Device->DrawCommandInsertLabel(labelName, color);
}
Core::Result<void> RenderDevice::DrawListBeginSplit(FramebufferId framebuffer, std::uint32_t splits,
                                                    DrawListId *splitIds, InitialAction initialColorAction,
                                                    FinalAction finalColorAction, InitialAction initialDepthAction,
                                                    FinalAction finalDepthAction,
                                                    const std::vector<ClearColor> &clearColorValues, float clearDepth,
                                                    std::uint32_t clearStencil, const Math::Rect &region,
                                                    const std::vector<TextureId> &storageTextures) {
    return m_Device->DrawListBeginSplit(framebuffer, splits, splitIds, initialColorAction, finalColorAction,
                                        initialDepthAction, finalDepthAction, clearColorValues, clearDepth,
                                        clearStencil, region, storageTextures);
}
Core::Result<void> RenderDevice::DrawListSwitchToNextPassSplit(std::uint32_t splits, DrawListId *splitIds) {
    return m_Device->DrawListSwitchToNextPassSplit(splits, splitIds);
}
bool RenderDevice::HasFeature(const Feature feature) const { return m_Device->HasFeature(feature); }
std::vector<std::uint8_t> RenderDevice::ShaderCompileSpirvFromSource(ShaderStage stage, const std::string &sourceCode,
                                                                     ShaderLanguage language, std::string *error,
                                                                     bool allowCache) {
    return m_Device->ShaderCompileSpirvFromSource(stage, sourceCode, language, error, allowCache);
}
std::vector<std::uint8_t> RenderDevice::ShaderCompileBinaryFromSpirv(const std::vector<ShaderStageSpirvData> &spirv,
                                                                     const std::string &shaderName) {
    return m_Device->ShaderCompileBinaryFromSpirv(spirv, shaderName);
}
ShaderId RenderDevice::ShaderCreateFromSpirv(const std::vector<ShaderStageSpirvData> &spirv,
                                             const std::string &shaderName) {
    return m_Device->ShaderCreateFromSpirv(spirv, shaderName);
}
ShaderId RenderDevice::ShaderCreateFromBytecode(const std::vector<std::uint8_t> &shaderBinary, ShaderId placeholder) {
    return m_Device->ShaderCreateFromBytecode(shaderBinary, placeholder);
}
ShaderId RenderDevice::ShaderCreatePlaceholder() { return m_Device->ShaderCreatePlaceholder(); }
void RenderDevice::ShaderDestroyModules(ShaderId shader) { m_Device->ShaderDestroyModules(shader); }
std::uint64_t RenderDevice::ShaderGetVertexInputAttributeMask(ShaderId shader) {
    return m_Device->ShaderGetVertexInputAttributeMask(shader);
}

// ---- uniforms ------------------------------------------------------------------------------------------------------

std::string RenderDevice::GetPerfReport() const { return m_Device->GetPerfReport(); }

// ---- buffers -------------------------------------------------------------------------------------------------------

BufferId RenderDevice::UniformBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data,
                                           BufferCreationBits creationBits) {
    return m_Device->UniformBufferCreate(sizeBytes, data, creationBits);
}
BufferId RenderDevice::StorageBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data,
                                           StorageBufferUsage usage, BufferCreationBits creationBits) {
    return m_Device->StorageBufferCreate(sizeBytes, data, usage, creationBits);
}
BufferId RenderDevice::TextureBufferCreate(std::uint32_t sizeElements, DataFormat format,
                                           std::span<const std::uint8_t> data) {
    return m_Device->TextureBufferCreate(sizeElements, format, data);
}
ShaderId
RenderDevice::ShaderCreateFromBytecodeWithSamplers(const std::vector<std::uint8_t> &shaderBinary, ShaderId placeholder,
                                                   const std::vector<PipelineImmutableSampler> &immutableSamplers) {
    return m_Device->ShaderCreateFromBytecodeWithSamplers(shaderBinary, placeholder, immutableSamplers);
}
UniformSetId RenderDevice::UniformSetCreate(std::span<const Uniform> uniforms, ShaderId shader, std::uint32_t shaderSet,
                                            bool linearPool) {
    return m_Device->UniformSetCreate(uniforms, shader, shaderSet, linearPool);
}
bool RenderDevice::UniformSetIsValid(UniformSetId uniformSet) { return m_Device->UniformSetIsValid(uniformSet); }
void RenderDevice::UniformSetSetInvalidationCallback(UniformSetId uniformSet, InvalidationCallback callback,
                                                     void *userdata) {
    m_Device->UniformSetSetInvalidationCallback(uniformSet, callback, userdata);
}
bool RenderDevice::UniformSetsHaveLinearPools() const { return m_Device->UniformSetsHaveLinearPools(); }

// ---- pipelines -----------------------------------------------------------------------------------------------------

RenderPipelineId RenderDevice::RenderPipelineCreate(
    ShaderId shader, FramebufferFormatId framebufferFormat, VertexFormatId vertexFormat,
    PrimitiveTopology renderPrimitive, const PipelineRasterizationState &rasterizationState,
    const PipelineMultisampleState &multisampleState, const PipelineDepthStencilState &depthStencilState,
    const PipelineColorBlendState &blendState, PipelineDynamicState dynamicStateFlags, std::uint32_t forRenderPass,
    const std::vector<PipelineSpecializationConstant> &specializationConstants) {
    return m_Device->RenderPipelineCreate(shader, framebufferFormat, vertexFormat, renderPrimitive, rasterizationState,
                                          multisampleState, depthStencilState, blendState, dynamicStateFlags,
                                          forRenderPass, specializationConstants);
}
bool RenderDevice::RenderPipelineIsValid(RenderPipelineId pipeline) {
    return m_Device->RenderPipelineIsValid(pipeline);
}
ComputePipelineId
RenderDevice::ComputePipelineCreate(ShaderId shader,
                                    const std::vector<PipelineSpecializationConstant> &specializationConstants) {
    return m_Device->ComputePipelineCreate(shader, specializationConstants);
}
bool RenderDevice::ComputePipelineIsValid(ComputePipelineId pipeline) {
    return m_Device->ComputePipelineIsValid(pipeline);
}
RaytracingPipelineId RenderDevice::RaytracingPipelineCreate(std::span<const Renderer::PipelineShader> raygenShaders,
                                                            std::span<const Renderer::PipelineShader> missShaders,
                                                            std::span<const Renderer::HitGroup> hitGroups,
                                                            std::uint32_t maxTraceRecursionDepth) {
    return m_Device->RaytracingPipelineCreate(raygenShaders, missShaders, hitGroups, maxTraceRecursionDepth);
}
bool RenderDevice::RaytracingPipelineIsValid(RaytracingPipelineId pipeline) {
    return m_Device->RaytracingPipelineIsValid(pipeline);
}
void RenderDevice::UpdatePipelineCache(bool closing) { m_Device->UpdatePipelineCache(closing); }
bool RenderDevice::IsPipelineCacheEnabled() const { return m_Device->IsPipelineCacheEnabled(); }

// ---- screen --------------------------------------------------------------------------------------------------------

Core::Result<void> RenderDevice::ScreenCreate(WindowId screen) { return m_Device->ScreenCreate(screen); }
Core::Result<void> RenderDevice::ScreenPrepareForDrawing(WindowId screen) {
    WindowUpdateSize(screen);
    return m_Device->ScreenPrepareForDrawing(screen);
}
int RenderDevice::ScreenGetWidth(WindowId screen) const { return m_Device->ScreenGetWidth(screen); }
int RenderDevice::ScreenGetHeight(WindowId screen) const { return m_Device->ScreenGetHeight(screen); }
int RenderDevice::ScreenGetPreRotationDegrees(WindowId screen) const {
    return m_Device->ScreenGetPreRotationDegrees(screen);
}
FramebufferFormatId RenderDevice::ScreenGetFramebufferFormat(WindowId screen) const {
    return m_Device->ScreenGetFramebufferFormat(screen);
}
ColorSpace RenderDevice::ScreenGetColorSpace(WindowId screen) const { return m_Device->ScreenGetColorSpace(screen); }
bool RenderDevice::ScreenGetHdrOutputSupported(WindowId screen) const {
    return m_Device->ScreenGetHdrOutputSupported(screen);
}
Core::Result<void> RenderDevice::ScreenFree(WindowId screen) { return m_Device->ScreenFree(screen); }

// ---- acceleration structure ----------------------------------------------------------------------------------------

AccelerationStructureId RenderDevice::BlasCreate(std::span<const Renderer::AccelerationStructureGeometry> geometries,
                                                 AccelerationStructureFlags flags) {
    return m_Device->BlasCreate(geometries, flags);
}
AccelerationStructureId RenderDevice::TlasCreate(std::uint32_t maxInstanceCount, AccelerationStructureFlags flags) {
    return m_Device->TlasCreate(maxInstanceCount, flags);
}
Core::Result<void> RenderDevice::BlasBuild(AccelerationStructureId blas) { return m_Device->BlasBuild(blas); }
Core::Result<void> RenderDevice::TlasBuild(AccelerationStructureId tlas,
                                           std::span<const Renderer::AccelerationStructureInstance> instances) {
    return m_Device->TlasBuild(tlas, instances);
}

// ---- hit shader binding table --------------------------------------------------------------------------------------

HitSbtId RenderDevice::HitSbtCreate(RaytracingPipelineId raytracingPipeline, std::uint32_t initialHitGroupCapacity) {
    return m_Device->HitSbtCreate(raytracingPipeline, initialHitGroupCapacity);
}
Core::Result<void> RenderDevice::HitSbtSetPipeline(HitSbtId hitSbt, RaytracingPipelineId raytracingPipeline) {
    return m_Device->HitSbtSetPipeline(hitSbt, raytracingPipeline);
}
HitShaderBindingTableRange RenderDevice::HitSbtRangeAlloc(HitSbtId hitSbt, std::uint32_t hitGroupCount) {
    return m_Device->HitSbtRangeAlloc(hitSbt, hitGroupCount);
}
Core::Result<void> RenderDevice::HitSbtRangeFree(HitSbtId hitSbt, HitShaderBindingTableRange range) {
    return m_Device->HitSbtRangeFree(hitSbt, range);
}
Core::Result<void> RenderDevice::HitSbtRangeUpdate(HitSbtId hitSbt, HitShaderBindingTableRange range,
                                                   std::uint32_t hitGroupOffset,
                                                   std::span<const std::uint32_t> hitGroupIndices) {
    return m_Device->HitSbtRangeUpdate(hitSbt, range, hitGroupOffset, hitGroupIndices);
}

// ---- draw lists (ii) -----------------------------------------------------------------------------------------------

DrawListId RenderDevice::DrawListBeginForScreen(WindowId screen, const ClearColor &clearColor) {
    return m_Device->DrawListBeginForScreen(screen, clearColor);
}
DrawListId RenderDevice::DrawListBegin(FramebufferId framebuffer, DrawFlags drawFlags,
                                       std::span<const ClearColor> clearColorValues, float clearDepthValue,
                                       std::uint32_t clearStencilValue, const Math::Rect &region,
                                       std::uint32_t breadcrumb) {
    return m_Device->DrawListBegin(framebuffer, drawFlags, clearColorValues, clearDepthValue, clearStencilValue, region,
                                   breadcrumb);
}
void RenderDevice::DrawListSetBlendConstants(DrawListId list, const ClearColor &color) {
    m_Device->DrawListSetBlendConstants(list, color);
}
void RenderDevice::DrawListBindRenderPipeline(DrawListId list, RenderPipelineId renderPipeline) {
    m_Device->DrawListBindRenderPipeline(list, renderPipeline);
}
void RenderDevice::DrawListBindUniformSet(DrawListId list, UniformSetId uniformSet, std::uint32_t index) {
    m_Device->DrawListBindUniformSet(list, uniformSet, index);
}
void RenderDevice::DrawListBindVertexArray(DrawListId list, VertexArrayId vertexArray) {
    m_Device->DrawListBindVertexArray(list, vertexArray);
}
void RenderDevice::DrawListBindVertexBuffersFormat(DrawListId list, VertexFormatId vertexFormat,
                                                   std::uint32_t vertexCount, std::span<const BufferId> vertexBuffers,
                                                   std::span<const std::uint64_t> offsets) {
    m_Device->DrawListBindVertexBuffersFormat(list, vertexFormat, vertexCount, vertexBuffers, offsets);
}
void RenderDevice::DrawListBindIndexArray(DrawListId list, IndexArrayId indexArray) {
    m_Device->DrawListBindIndexArray(list, indexArray);
}
void RenderDevice::DrawListSetLineWidth(DrawListId list, float width) { m_Device->DrawListSetLineWidth(list, width); }
void RenderDevice::DrawListSetPushConstant(DrawListId list, const void *data, std::uint32_t dataSize) {
    m_Device->DrawListSetPushConstant(list, data, dataSize);
}
void RenderDevice::DrawListDraw(DrawListId list, bool useIndices, std::uint32_t instances,
                                std::uint32_t proceduralVertices) {
    m_Device->DrawListDraw(list, useIndices, instances, proceduralVertices);
}
void RenderDevice::DrawListDrawIndirect(DrawListId list, bool useIndices, BufferId buffer, std::uint32_t offset,
                                        std::uint32_t drawCount, std::uint32_t stride) {
    m_Device->DrawListDrawIndirect(list, useIndices, buffer, offset, drawCount, stride);
}
void RenderDevice::DrawListSetViewport(DrawListId list, const Math::Rect2i &rect) {
    m_Device->DrawListSetViewport(list, rect);
}
void RenderDevice::DrawListEnableScissor(DrawListId list, const Math::Rect &rect) {
    m_Device->DrawListEnableScissor(list, rect);
}
void RenderDevice::DrawListDisableScissor(DrawListId list) { m_Device->DrawListDisableScissor(list); }
std::uint32_t RenderDevice::DrawListGetCurrentPass() { return m_Device->DrawListGetCurrentPass(); }
DrawListId RenderDevice::DrawListSwitchToNextPass() { return m_Device->DrawListSwitchToNextPass(); }
void RenderDevice::DrawListEnd() { m_Device->DrawListEnd(); }

// ---- raytracing lists ----------------------------------------------------------------------------------------------

RaytracingListId RenderDevice::RaytracingListBegin() { return m_Device->RaytracingListBegin(); }
void RenderDevice::RaytracingListBindRaytracingPipeline(RaytracingListId list,
                                                        RaytracingPipelineId raytracingPipeline) {
    m_Device->RaytracingListBindRaytracingPipeline(list, raytracingPipeline);
}
void RenderDevice::RaytracingListBindUniformSet(RaytracingListId list, UniformSetId uniformSet, std::uint32_t index) {
    m_Device->RaytracingListBindUniformSet(list, uniformSet, index);
}
void RenderDevice::RaytracingListSetPushConstant(RaytracingListId list, const void *data, std::uint32_t dataSize) {
    m_Device->RaytracingListSetPushConstant(list, data, dataSize);
}
void RenderDevice::RaytracingListTraceRays(RaytracingListId list, std::uint32_t raygenShaderIndex, HitSbtId hitSbt,
                                           std::uint32_t width, std::uint32_t height, std::uint32_t depth) {
    m_Device->RaytracingListTraceRays(list, raygenShaderIndex, hitSbt, width, height, depth);
}
void RenderDevice::RaytracingListEnd() { m_Device->RaytracingListEnd(); }

// ---- compute lists -------------------------------------------------------------------------------------------------

ComputeListId RenderDevice::ComputeListBegin() { return m_Device->ComputeListBegin(); }
void RenderDevice::ComputeListBindComputePipeline(ComputeListId list, ComputePipelineId computePipeline) {
    m_Device->ComputeListBindComputePipeline(list, computePipeline);
}
void RenderDevice::ComputeListBindUniformSet(ComputeListId list, UniformSetId uniformSet, std::uint32_t index) {
    m_Device->ComputeListBindUniformSet(list, uniformSet, index);
}
void RenderDevice::ComputeListSetPushConstant(ComputeListId list, const void *data, std::uint32_t dataSize) {
    m_Device->ComputeListSetPushConstant(list, data, dataSize);
}
void RenderDevice::ComputeListDispatch(ComputeListId list, std::uint32_t xGroups, std::uint32_t yGroups,
                                       std::uint32_t zGroups) {
    m_Device->ComputeListDispatch(list, xGroups, yGroups, zGroups);
}
void RenderDevice::ComputeListDispatchThreads(ComputeListId list, std::uint32_t xThreads, std::uint32_t yThreads,
                                              std::uint32_t zThreads) {
    m_Device->ComputeListDispatchThreads(list, xThreads, yThreads, zThreads);
}
void RenderDevice::ComputeListDispatchIndirect(ComputeListId list, BufferId buffer, std::uint32_t offset) {
    m_Device->ComputeListDispatchIndirect(list, buffer, offset);
}
void RenderDevice::ComputeListAddBarrier(ComputeListId list) { m_Device->ComputeListAddBarrier(list); }
void RenderDevice::ComputeListEnd() { m_Device->ComputeListEnd(); }

// ---- frame management ----------------------------------------------------------------------------------------------

bool RenderDevice::HasPendingResourcesForProcessing() const { return m_Device->HasPendingResourcesForProcessing(); }
void RenderDevice::SetMaxFps(int maxFps) { m_Device->SetMaxFps(maxFps); }
void RenderDevice::FreeRid(Core::Rid rid) { m_Device->FreeRid(rid); }
void RenderDevice::TextureReplaceRid(TextureId oldTexture, TextureId newTexture) {
    m_Device->TextureReplaceRid(oldTexture, newTexture);
}
void RenderDevice::SetEngineFramesDrawn(std::uint64_t framesDrawn) { m_Device->SetEngineFramesDrawn(framesDrawn); }

// ---- timing --------------------------------------------------------------------------------------------------------

void RenderDevice::CaptureTimestamp(const std::string &name) { m_Device->CaptureTimestamp(name); }
std::uint32_t RenderDevice::GetCapturedTimestampsCount() const { return m_Device->GetCapturedTimestampsCount(); }
std::uint64_t RenderDevice::GetCapturedTimestampsFrame() const { return m_Device->GetCapturedTimestampsFrame(); }
std::uint64_t RenderDevice::GetCapturedTimestampGpuTime(std::uint32_t index) const {
    return m_Device->GetCapturedTimestampGpuTime(index);
}
std::uint64_t RenderDevice::GetCapturedTimestampCpuTime(std::uint32_t index) const {
    return m_Device->GetCapturedTimestampCpuTime(index);
}
std::string RenderDevice::GetCapturedTimestampName(std::uint32_t index) const {
    return m_Device->GetCapturedTimestampName(index);
}

// ---- limits --------------------------------------------------------------------------------------------------------

std::uint64_t RenderDevice::LimitGet(Limit limit) const { return m_Device->LimitGet(limit); }
void RenderDevice::SwapBuffers(bool present) { m_Device->SwapBuffers(present); }
std::uint32_t RenderDevice::GetFrameDelay() const { return m_Device->GetFrameDelay(); }
void RenderDevice::Submit() { m_Device->Submit(); }
void RenderDevice::Sync() { m_Device->Sync(); }
std::uint64_t RenderDevice::GetMemoryUsage(MemoryType type) const { return m_Device->GetMemoryUsage(type); }
void RenderDevice::SetResourceName(Core::Rid id, const std::string &name) { m_Device->SetResourceName(id, name); }
void RenderDevice::DrawCommandBeginLabel(std::string_view labelName, const LabelColor &color) {
    m_Device->DrawCommandBeginLabel(labelName, color);
}
void RenderDevice::DrawCommandEndLabel() { m_Device->DrawCommandEndLabel(); }
std::string RenderDevice::GetDeviceVendorName() const { return m_Device->GetDeviceVendorName(); }
std::string RenderDevice::GetDeviceName() const { return m_Device->GetDeviceName(); }
DeviceKind RenderDevice::GetDeviceType() const { return m_Device->GetDeviceType(); }
std::string RenderDevice::GetDeviceApiName() const { return m_Device->GetDeviceApiName(); }
std::string RenderDevice::GetDeviceApiVersion() const { return m_Device->GetDeviceApiVersion(); }
std::string RenderDevice::GetDevicePipelineCacheUuid() const { return m_Device->GetDevicePipelineCacheUuid(); }
DriverWorkarounds RenderDevice::GetDriverWorkarounds() const { return m_Device->GetDriverWorkarounds(); }
std::uint64_t RenderDevice::GetFramesDrawn() const { return m_Device->GetFramesDrawn(); }
bool RenderDevice::IsCompositeAlphaSupported() const { return m_Device->IsCompositeAlphaSupported(); }
std::uint64_t RenderDevice::GetDriverResource(DriverResource resource, Core::Rid rid, std::uint64_t index) {
    return m_Device->GetDriverResource(resource, rid, index);
}
std::string RenderDevice::GetDriverAndDeviceMemoryReport() const { return m_Device->GetDriverAndDeviceMemoryReport(); }
std::string RenderDevice::GetTrackedObjectName(std::uint32_t typeIndex) const {
    return m_Device->GetTrackedObjectName(typeIndex);
}
std::uint64_t RenderDevice::GetTrackedObjectTypeCount() const { return m_Device->GetTrackedObjectTypeCount(); }
std::uint64_t RenderDevice::GetDriverTotalMemory() const { return m_Device->GetDriverTotalMemory(); }
std::uint64_t RenderDevice::GetDriverAllocationCount() const { return m_Device->GetDriverAllocationCount(); }
std::uint64_t RenderDevice::GetDriverMemoryByObjectType(std::uint32_t type) const {
    return m_Device->GetDriverMemoryByObjectType(type);
}
std::uint64_t RenderDevice::GetDriverAllocsByObjectType(std::uint32_t type) const {
    return m_Device->GetDriverAllocsByObjectType(type);
}
std::uint64_t RenderDevice::GetDeviceTotalMemory() const { return m_Device->GetDeviceTotalMemory(); }
std::uint64_t RenderDevice::GetDeviceAllocationCount() const { return m_Device->GetDeviceAllocationCount(); }
std::uint64_t RenderDevice::GetDeviceMemoryByObjectType(std::uint32_t type) const {
    return m_Device->GetDeviceMemoryByObjectType(type);
}
std::uint64_t RenderDevice::GetDeviceAllocsByObjectType(std::uint32_t type) const {
    return m_Device->GetDeviceAllocsByObjectType(type);
}
void RenderDevice::MakeCurrent() { m_Device->MakeCurrent(); }

} // namespace Runic::Renderer
