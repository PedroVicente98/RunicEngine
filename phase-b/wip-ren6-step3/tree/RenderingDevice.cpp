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

// Godot's RenderingDevice, whole (Detail::RenderingDevice); the public RenderDevice forwards to it. Godot's
// _bind_methods, its RD* resource wrappers and the *_bind_compat_* functions are script bindings and stay out
// (RunicDocs › Godot-derived code › Left behind). Godot's DEBUG_ENABLED and DEV_ENABLED parts are in every build (D27).

#include "Device/RenderingDevice.hpp"

#include "Assert.hpp"
#include "Device/ErrorChecks.hpp"
#include "Device/ShaderContainer.hpp"
#include "Device/ProfileZones.hpp"
#include "FixedVector.hpp"
#include "HashFunctions.hpp"
#include "Log.hpp"
#include "Shaders/GlslCompiler.hpp"
#include "Shaders/ShaderIncludeDb.hpp"
#include "Storage/UniformSetCacheRd.hpp"
#include "Time.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <thread>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "render device";

// Godot's FORCE_SEPARATE_PRESENT_QUEUE and PRINT_FRAMEBUFFER_FORMAT.
constexpr bool kForceSeparatePresentQueue = false;
constexpr bool kPrintFramebufferFormat = false;

// Godot's ERR_UNAVAILABLE as a number: hit_sbt_range_alloc's render thread guard returns it as a range (a Godot bug,
// kept: the caller receives the range 2).
constexpr std::uint64_t kGodotErrUnavailableCode = 2;

// Godot's BitField has_flag and is_empty, on the Runic flag enums.
template <class E> constexpr bool IsEmpty(E bits) { return bits == E{}; }
template <class E> constexpr bool HasFlag(E bits, E flag) { return (bits & flag) != E{}; }
template <class E> constexpr std::underlying_type_t<E> Raw(E bits) { return static_cast<std::underlying_type_t<E>>(bits); }
template <class E> constexpr E ClearFlag(E bits, E flag) { return static_cast<E>(Raw(bits) & ~Raw(flag)); }
// The depth of a copy region in a 2D slice: one texel.
constexpr int kFlatRegionDepth = 1;

// A TextureUsage bit as TextureFormat's usageBits holds it.
constexpr std::uint32_t Usage(TextureUsage usage) { return Raw(usage); }

// Godot's Vector::has.
template <class T> bool Contains(const std::vector<T> &values, const T &value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

// The alignment Godot asks of staging space for buffer updates and downloads.
constexpr std::uint32_t kStagingRequiredAlign = 32;
// Buffer clears write whole 32-bit words.
constexpr std::uint32_t kBufferClearAlignment = 4;
// What buffer_get_device_address returns when it fails.
constexpr std::uint64_t kNoDeviceAddress = 0;
// A cubemap's faces: its layers come in sixes.
constexpr std::uint32_t kCubeFaces = 6;
// Every byte of a VRS texture created without data starts as this.
constexpr std::uint8_t kVrsInitialValue = 255;
// _texture_initialize's two passes: the first sizes the staging space, the second (the copy pass) copies.
constexpr std::uint32_t kTextureInitializePasses = 2;
constexpr std::uint32_t kTextureInitializeCopyPass = 1;
// Texture uploads and downloads take their staging space in one piece.
constexpr bool kCannotSegment = false;
// What a pending clear writes to a depth-stencil texture.
constexpr float kClearDepth = 0.0f;
constexpr std::uint8_t kClearStencil = 0;

} // namespace

#define RUNIC_ERR_RENDER_THREAD_MSG std::format("This function ({}) can only be called from the render thread. ", __func__)
#define RUNIC_ERR_RENDER_THREAD_GUARD()                                                                               \
    RUNIC_ERR_FAIL_COND_MSG(m_RenderThreadId != std::this_thread::get_id(), RUNIC_ERR_RENDER_THREAD_MSG)
#define RUNIC_ERR_RENDER_THREAD_GUARD_V(ret)                                                                          \
    RUNIC_ERR_FAIL_COND_V_MSG(m_RenderThreadId != std::this_thread::get_id(), (ret), RUNIC_ERR_RENDER_THREAD_MSG)

/**************************/
/**** HELPER FUNCTIONS ****/
/**************************/

namespace {

std::string GetDeviceVendorName(const ContextDriver::Device &device) {
    switch (device.vendor) {
    case ContextDriver::Vendor::kAmd:
        return "AMD";
    case ContextDriver::Vendor::kImgtec:
        return "ImgTec";
    case ContextDriver::Vendor::kApple:
        return "Apple";
    case ContextDriver::Vendor::kNvidia:
        return "NVIDIA";
    case ContextDriver::Vendor::kArm:
        return "ARM";
    case ContextDriver::Vendor::kMicrosoft:
        return "Microsoft";
    case ContextDriver::Vendor::kQualcomm:
        return "Qualcomm";
    case ContextDriver::Vendor::kIntel:
        return "Intel";
    default:
        return "Unknown";
    }
}

std::string GetDeviceTypeName(const ContextDriver::Device &device) {
    switch (device.type) {
    case DeviceKind::Integrated:
        return "Integrated";
    case DeviceKind::Discrete:
        return "Discrete";
    case DeviceKind::Virtual:
        return "Virtual";
    case DeviceKind::Cpu:
        return "CPU";
    case DeviceKind::Other:
    default:
        return "Other";
    }
}

// Godot's device type scores: the preferred kind of GPU first, then the other kind, a virtual GPU, the CPU, the rest.
constexpr std::uint32_t kPreferredGpuScore = 5;
constexpr std::uint32_t kOtherGpuScore = 4;
constexpr std::uint32_t kVirtualGpuScore = 3;
constexpr std::uint32_t kCpuScore = 2;
constexpr std::uint32_t kOtherDeviceScore = 1;

// Godot reads the user's preference from the OS (get_user_prefers_integrated_gpu); the program gives it in the spec.
std::uint32_t GetDeviceTypeScore(const ContextDriver::Device &device, bool preferIntegrated) {
    switch (device.type) {
    case DeviceKind::Integrated:
        return preferIntegrated ? kPreferredGpuScore : kOtherGpuScore;
    case DeviceKind::Discrete:
        return preferIntegrated ? kOtherGpuScore : kPreferredGpuScore;
    case DeviceKind::Virtual:
        return kVirtualGpuScore;
    case DeviceKind::Cpu:
        return kCpuScore;
    case DeviceKind::Other:
    default:
        return kOtherDeviceScore;
    }
}

// A hit shader binding table range: the count in the high 32 bits, the offset in the low 32.
constexpr std::uint64_t kHitSbtRangeOffsetMask = 0xFFFFFFFF;
constexpr unsigned kHitSbtRangeCountShift = 32;

std::uint32_t DecodeHitSbtRangeOffset(HitShaderBindingTableRange range) {
    return std::uint32_t(std::uint64_t(range) & kHitSbtRangeOffsetMask);
}

std::uint32_t DecodeHitSbtRangeCount(HitShaderBindingTableRange range) {
    return std::uint32_t((std::uint64_t(range) >> kHitSbtRangeCountShift) & kHitSbtRangeOffsetMask);
}

HitShaderBindingTableRange EncodeHitSbtRange(std::uint32_t offset, std::uint32_t count) {
    return HitShaderBindingTableRange((std::uint64_t(count) << kHitSbtRangeCountShift) | std::uint64_t(offset));
}

} // namespace

/**************************/
/**** RENDERING DEVICE ****/
/**************************/

namespace {

// When true, the command graph will attempt to reorder the rendering commands submitted by the user based on the dependencies detected from
// the commands automatically. This should improve rendering performance in most scenarios at the cost of some extra CPU overhead.
//
// This behavior can be disabled if it's suspected that the graph is not detecting dependencies correctly and more control over the order of
// the commands is desired (e.g. debugging).

constexpr bool kRenderGraphReorder = true;

// Synchronization barriers are issued between the graph's levels only with the necessary amount of detail to achieve the correct result. If
// it's suspected that the graph is not doing this correctly, full barriers can be issued instead that will block all types of operations
// between the synchronization levels. This setting will have a very negative impact on performance when enabled, so it's only intended for
// debugging purposes.

constexpr bool kRenderGraphFullBarriers = false;

// The command graph can automatically issue secondary command buffers and record them on background threads when they reach an arbitrary
// size threshold. This can be very beneficial towards reducing the time the main thread takes to record all the rendering commands. However,
// this setting is not enabled by default as it's been shown to cause some strange issues with certain IHVs that have yet to be understood.

constexpr std::uint32_t kSecondaryCommandBuffersPerFrame = 0;

// The settings above can also be overridden at runtime with environment variables for debugging purposes (Godot's
// GODOT_RG_REORDER and GODOT_RG_FULL_BARRIERS, read the way RUNIC_GPU is).
constexpr const char *kRenderGraphReorderVariable = "RUNIC_RG_REORDER";
constexpr const char *kRenderGraphFullBarriersVariable = "RUNIC_RG_FULL_BARRIERS";
constexpr std::string_view kVariableEnabledValue = "1";

// The variable's value; empty when it is not set.
std::string_view EnvironmentValue(const char *name) {
    const char *value = std::getenv(name);
    return value == nullptr ? std::string_view() : std::string_view(value);
}

} // namespace

void RenderingDevice::ConfigureDrawGraphFlags() {
    m_DrawGraphReorderCommands = kRenderGraphReorder;
    m_DrawGraphFullBarriers = kRenderGraphFullBarriers;

    const std::string_view reorder = EnvironmentValue(kRenderGraphReorderVariable);
    const std::string_view fullBarriers = EnvironmentValue(kRenderGraphFullBarriersVariable);

    if (!reorder.empty()) {
        m_DrawGraphReorderCommands = (reorder == kVariableEnabledValue);
    }
    if (!fullBarriers.empty()) {
        m_DrawGraphFullBarriers = (fullBarriers == kVariableEnabledValue);
    }

    if (!m_DrawGraphReorderCommands) {
        RUNIC_LOG_INFO("RUNIC: render device: RG: Disable reordering");
    }
    if (m_DrawGraphFullBarriers) {
        RUNIC_LOG_INFO("RUNIC: render device: RG: Enable full barriers");
    }
}

// Godot's singleton (get_singleton) is not ported: the program owns its devices and hands them to what draws.

/***************************/
/**** ID INFRASTRUCTURE ****/
/***************************/

void RenderingDevice::AddDependency(Core::Rid id, Core::Rid dependsOn) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    m_DependencyMap[dependsOn].insert(id);
    m_ReverseDependencyMap[id].insert(dependsOn);
}

void RenderingDevice::RemoveDependency(Core::Rid id, Core::Rid dependsOn) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    auto set = m_DependencyMap.find(dependsOn);
    if (set != m_DependencyMap.end()) {
        set->second.erase(id);
    }

    set = m_ReverseDependencyMap.find(id);
    if (set != m_ReverseDependencyMap.end()) {
        set->second.erase(dependsOn);
    }
}

void RenderingDevice::FreeDependencies(Core::Rid id) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    // Direct dependencies must be freed.

    auto e = m_DependencyMap.find(id);
    if (e != m_DependencyMap.end()) {
        // Freeing a dependent may rehash the map: its element (unlike Godot's HashMap iterator) stays valid only by
        // reference, so the loop holds the set and the map erases by key.
        std::unordered_set<Core::Rid> &dependents = e->second;
        while (!dependents.empty()) {
            FreeRid(*dependents.begin());
        }
        m_DependencyMap.erase(id);
    }

    // Reverse dependencies must be unreferenced.
    e = m_ReverseDependencyMap.find(id);

    if (e != m_ReverseDependencyMap.end()) {
        for (const Core::Rid &f : e->second) {
            auto g = m_DependencyMap.find(f);
            RUNIC_ERR_CONTINUE(g == m_DependencyMap.end());
            RUNIC_ERR_CONTINUE(!g->second.contains(id));
            g->second.erase(id);
        }

        m_ReverseDependencyMap.erase(e);
    }
}

void RenderingDevice::ReplaceDependency(Core::Rid dependent, Core::Rid oldDependency, Core::Rid newDependency) {
    // Remove the edge: oldDependency -> dependent.
    {
        auto set = m_DependencyMap.find(oldDependency);
        if (set != m_DependencyMap.end()) {
            set->second.erase(dependent);
        }
    }

    // Remove the reverse edge: dependent -> oldDependency.
    {
        auto set = m_ReverseDependencyMap.find(dependent);
        if (set != m_ReverseDependencyMap.end()) {
            set->second.erase(oldDependency);
        }
    }

    // Add the new edge: newDependency -> dependent.
    AddDependency(dependent, newDependency);
}

/*******************************/
/**** SHADER INFRASTRUCTURE ****/
/*******************************/

std::vector<std::uint8_t> RenderingDevice::ShaderCompileSpirvFromSource(ShaderStage stage, const std::string &sourceCode,
                                                                        ShaderLanguage language, std::string *error,
                                                                        bool allowCache) {
    (void)allowCache; // Godot takes it and does not read it.
    switch (language) {
    case ShaderLanguage::Glsl: {
        const ShaderLanguageVersion languageVersion = m_Driver->GetShaderContainerFormat().GetShaderLanguageVersion();
        const ShaderSpirvVersion spirvVersion = m_Driver->GetShaderContainerFormat().GetShaderSpirvVersion(stage);
        return CompileGlslangShader(stage, ShaderIncludeDb::ParseIncludeFiles(sourceCode), languageVersion,
                                    spirvVersion, m_Spec.generateSpirvDebugInfo, error);
    }
    default:
        RUNIC_ERR_FAIL_V_MSG(std::vector<std::uint8_t>(), "Shader language is not supported.");
    }
}

ShaderId RenderingDevice::ShaderCreateFromSpirv(const std::vector<ShaderStageSpirvData> &spirv,
                                                const std::string &shaderName) {
    std::vector<std::uint8_t> bytecode = ShaderCompileBinaryFromSpirv(spirv, shaderName);
    RUNIC_ERR_FAIL_COND_V(bytecode.empty(), ShaderId());
    return ShaderCreateFromBytecode(bytecode);
}

/********************************/
/**** ACCELERATION STRUCTURE ****/
/********************************/

Core::Result<void> RenderingDevice::AccelerationStructureScratchBufferCreate(AccelerationStructure *accelerationStructure) {
    const std::uint64_t scratchSize = m_Driver->AccelerationStructureGetScratchSizeBytes(accelerationStructure->driverId);

    if (accelerationStructure->scratchBuffer) {
        const std::uint64_t scratchBufferSize = m_Driver->BufferGetAllocationSize(accelerationStructure->scratchBuffer);
        if (scratchBufferSize < scratchSize) {
            Buffer toDispose = Buffer();
            toDispose.driverId = accelerationStructure->scratchBuffer;
            RUNIC_ASSERT(scratchBufferSize <= UINT32_MAX);
            toDispose.size = static_cast<std::uint32_t>(scratchBufferSize);
            m_Frames[m_Frame].buffersToDisposeOf.push_back(toDispose);
            accelerationStructure->scratchBuffer = DriverBufferId();
        }
    }

    if (!accelerationStructure->scratchBuffer) {
        accelerationStructure->scratchBuffer =
            m_Driver->BufferCreate(scratchSize, DriverBufferUsage::Storage | DriverBufferUsage::DeviceAddress,
                                   MemoryAllocationType::Gpu, m_FramesDrawn);
        RUNIC_ERR_FAIL_COND_V(!accelerationStructure->scratchBuffer, ErrCantCreate());

        m_BufferMemory.fetch_add(scratchSize);
    }

    return {};
}

void RenderingDevice::BlasRemoveTlasDependencies(AccelerationStructure *blas, Core::Rid blasId) {
    for (Core::Rid id : blas->accelerationStructureDependencies) {
        AccelerationStructure *tlas = m_AccelerationStructureOwner.GetOrNull(id);
        RUNIC_ERR_FAIL_NULL(tlas);
        RUNIC_ERR_FAIL_COND(tlas->type != AccelerationStructureType::TopLevel);

        tlas->invalidated = true;
        tlas->accelerationStructureDependencies.erase(blasId);
    }

    blas->accelerationStructureDependencies.clear();
}

void RenderingDevice::TlasRemoveBlasDependencies(AccelerationStructure *tlas, Core::Rid tlasId) {
    for (Core::Rid id : tlas->accelerationStructureDependencies) {
        AccelerationStructure *blas = m_AccelerationStructureOwner.GetOrNull(id);
        RUNIC_ERR_FAIL_NULL(blas);
        RUNIC_ERR_FAIL_COND(blas->type != AccelerationStructureType::BottomLevel);

        blas->accelerationStructureDependencies.erase(tlasId);
    }

    tlas->accelerationStructureDependencies.clear();
}

AccelerationStructureId RenderingDevice::BlasCreate(std::span<const Renderer::AccelerationStructureGeometry> geometries,
                                                    AccelerationStructureFlags flags) {
    RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::RaytracingPipeline) && !HasFeature(Feature::RayQuery),
                              AccelerationStructureId(),
                              "The current rendering device has neither raytracing pipeline nor ray query support.");

    thread_local std::vector<AccelerationStructureGeometry> rddGeometries;
    rddGeometries.resize(geometries.size());

    std::vector<RenderGraph::ResourceTracker *> drawTrackers;
    std::unordered_set<Core::Rid> untrackedBuffers;

    for (std::uint64_t i = 0; i < geometries.size(); i++) {
        const Renderer::AccelerationStructureGeometry &rdGeometry = geometries[i];
        if (rdGeometry.indexBuffer.IsValid()) {
            RUNIC_ERR_FAIL_COND_V_MSG((rdGeometry.indexCount % 3) != 0, AccelerationStructureId(),
                                      "An indexed geometry must have an index count that is a multiple of 3.");
        } else {
            RUNIC_ERR_FAIL_COND_V_MSG((rdGeometry.vertexCount % 3) != 0, AccelerationStructureId(),
                                      "A non-indexed geometry must have a vertex count that is a multiple of 3.");
        }

        AccelerationStructureGeometry &rddGeometry = rddGeometries[i];
        rddGeometry = {};
        rddGeometry.flags = rdGeometry.flags;

        Buffer *vertexBuffer = m_VertexBufferOwner.GetOrNull(rdGeometry.vertexBuffer);
        RUNIC_ERR_FAIL_NULL_V(vertexBuffer, AccelerationStructureId());

        RUNIC_ERR_FAIL_COND_V_MSG((rdGeometry.vertexOffset + rdGeometry.vertexCount * rdGeometry.vertexStride) >
                                      vertexBuffer->size,
                                  AccelerationStructureId(),
                                  "The specified vertex offset and count are outside the range of the vertex buffer.");
        RUNIC_ERR_FAIL_COND_V_MSG(rdGeometry.vertexFormat >= DataFormat::Undefined, AccelerationStructureId(),
                                  "An invalid vertex format was specified.");

        rddGeometry.vertexBuffer = vertexBuffer->driverId;
        rddGeometry.vertexOffset = rdGeometry.vertexOffset;
        rddGeometry.vertexStride = rdGeometry.vertexStride;
        rddGeometry.vertexCount = rdGeometry.vertexCount;
        rddGeometry.vertexFormat = rdGeometry.vertexFormat;

        if (vertexBuffer->drawTracker != nullptr) {
            drawTrackers.push_back(vertexBuffer->drawTracker);
        } else {
            untrackedBuffers.insert(rdGeometry.vertexBuffer);
        }

        CheckTransferWorkerBuffer(vertexBuffer);

        if (rdGeometry.indexBuffer.IsValid()) {
            IndexBuffer *indexBuffer = m_IndexBufferOwner.GetOrNull(rdGeometry.indexBuffer);
            RUNIC_ERR_FAIL_NULL_V(indexBuffer, AccelerationStructureId());

            const std::uint32_t indexStride =
                (indexBuffer->format == IndexFormat::Uint32 ? sizeof(std::uint32_t) : sizeof(std::uint16_t));
            RUNIC_ERR_FAIL_COND_V_MSG(
                (rdGeometry.indexOffset + rdGeometry.indexCount * indexStride) > indexBuffer->size,
                AccelerationStructureId(),
                "The specified index offset and count are outside the range of the index buffer.");
            RUNIC_ERR_FAIL_COND_V_MSG(indexBuffer->maxIndex != 0xFFFFFFFF &&
                                          indexBuffer->maxIndex >= rdGeometry.vertexCount,
                                      AccelerationStructureId(),
                                      "The index buffer contains an index that is outside the specified vertex range.");
            rddGeometry.indexBuffer = indexBuffer->driverId;
            rddGeometry.indexOffset = rdGeometry.indexOffset;
            rddGeometry.indexCount = rdGeometry.indexCount;
            rddGeometry.indexFormat = indexBuffer->format;

            if (indexBuffer->drawTracker != nullptr) {
                drawTrackers.push_back(indexBuffer->drawTracker);
            } else {
                untrackedBuffers.insert(rdGeometry.indexBuffer);
            }

            CheckTransferWorkerBuffer(indexBuffer);
        }
    }

    AccelerationStructure accelerationStructure;
    accelerationStructure.type = AccelerationStructureType::BottomLevel;
    accelerationStructure.driverId = m_Driver->BlasCreate(rddGeometries, flags);
    RUNIC_ERR_FAIL_COND_V_MSG(!accelerationStructure.driverId, AccelerationStructureId(), "Failed to create BLAS.");

    accelerationStructure.drawTracker = RenderGraph::ResourceTrackerCreate();
    accelerationStructure.drawTracker->accelerationStructureDriverId = accelerationStructure.driverId;
    // Assume we are going to build this acceleration structure
    accelerationStructure.drawTracker->usage = RenderGraph::ResourceUsage::AccelerationStructureReadWrite;

    accelerationStructure.drawTrackers = std::move(drawTrackers);
    accelerationStructure.untrackedBuffers = std::move(untrackedBuffers);

    const AccelerationStructureId id(m_AccelerationStructureOwner.MakeRid(accelerationStructure));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));

    for (std::uint32_t i = 0; i < geometries.size(); i++) {
        const Renderer::AccelerationStructureGeometry &geometry = geometries[i];
        AddDependency(id, geometry.vertexBuffer);

        if (geometry.indexBuffer.IsValid()) {
            AddDependency(id, geometry.indexBuffer);
        }
    }

    return id;
}

DriverBufferUsage RenderingDevice::CreationToUsageBits(BufferCreationBits creationBits) {
    DriverBufferUsage usage = DriverBufferUsage::None;

    if (HasFlag(creationBits, BufferCreationBits::AsStorage)) {
        usage = usage | DriverBufferUsage::Storage;
    }

    if (HasFlag(creationBits, BufferCreationBits::DeviceAddress)) {
        RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::BufferDeviceAddress), DriverBufferUsage::None,
                                  "The GPU doesn't support buffer address flag.");
        usage = usage | DriverBufferUsage::DeviceAddress;
    }

    if (HasFlag(creationBits, BufferCreationBits::AccelerationStructureBuildInputReadOnly)) {
        RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::RaytracingPipeline) && !HasFeature(Feature::RayQuery),
                                  DriverBufferUsage::None,
                                  "The GPU doesn't support acceleration structure build input flag.");
        usage = usage | DriverBufferUsage::AccelerationStructureBuildInputReadOnly;
    }

    return usage;
}

AccelerationStructureId RenderingDevice::TlasCreate(std::uint32_t maxInstanceCount, AccelerationStructureFlags flags) {
    RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::RaytracingPipeline) && !HasFeature(Feature::RayQuery),
                              AccelerationStructureId(),
                              "The current rendering device has neither raytracing pipeline nor ray query support.");

    AccelerationStructure accelerationStructure;
    accelerationStructure.type = AccelerationStructureType::TopLevel;
    accelerationStructure.driverId = m_Driver->TlasCreate(maxInstanceCount, flags);
    RUNIC_ERR_FAIL_COND_V_MSG(!accelerationStructure.driverId, AccelerationStructureId(), "Failed to create TLAS.");

    accelerationStructure.drawTracker = RenderGraph::ResourceTrackerCreate();
    accelerationStructure.drawTracker->accelerationStructureDriverId = accelerationStructure.driverId;
    // Assume we are going to build this acceleration structure
    accelerationStructure.drawTracker->usage = RenderGraph::ResourceUsage::AccelerationStructureReadWrite;

    accelerationStructure.maxInstanceCount = maxInstanceCount;

    const AccelerationStructureId id(m_AccelerationStructureOwner.MakeRid(accelerationStructure));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return id;
}

Core::Result<void> RenderingDevice::BlasBuild(AccelerationStructureId blasId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, ErrInvalidParameter(),
                              "Building BLAS is forbidden during creation of a draw list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, ErrInvalidParameter(),
                              "Building BLAS is forbidden during creation of a compute list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, ErrInvalidParameter(),
                              "Building BLAS is forbidden during creation of a raytracing list.");

    AccelerationStructure *blas = m_AccelerationStructureOwner.GetOrNull(blasId);
    RUNIC_ERR_FAIL_NULL_V_MSG(blas, ErrInvalidParameter(), "BLAS argument is not valid.");

    Core::Result<void> err = AccelerationStructureScratchBufferCreate(blas);
    RUNIC_ERR_FAIL_COND_V(!err, err);

    m_DrawGraph.AddBlasBuild(blas->driverId, blas->scratchBuffer, blas->drawTracker, blas->drawTrackers);

    blas->invalidated = false;
    BlasRemoveTlasDependencies(blas, blasId);

    return {};
}

Core::Result<void> RenderingDevice::TlasBuild(AccelerationStructureId tlasId,
                                              std::span<const Renderer::AccelerationStructureInstance> instances) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, ErrInvalidParameter(),
                              "Building TLAS is forbidden during creation of a draw list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, ErrInvalidParameter(),
                              "Building TLAS is forbidden during creation of a compute list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, ErrInvalidParameter(),
                              "Building TLAS is forbidden during creation of a raytracing list.");

    AccelerationStructure *tlas = m_AccelerationStructureOwner.GetOrNull(tlasId);
    RUNIC_ERR_FAIL_NULL_V_MSG(tlas, ErrInvalidParameter(), "TLAS argument is not valid.");
    RUNIC_ERR_FAIL_COND_V_MSG(instances.size() > tlas->maxInstanceCount, ErrInvalidParameter(),
                              "Exceeded the maximum amount of instances allowed in the TLAS.");

    Core::Result<void> err = AccelerationStructureScratchBufferCreate(tlas);
    RUNIC_ERR_FAIL_COND_V(!err, err);

    const std::uint32_t instanceSize =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::AccelerationStructureInstanceSize));
    const std::uint32_t instanceBufferSize = instanceSize * tlas->maxInstanceCount;

    std::uint32_t instanceBufferOffset = 0;
    const std::uint32_t instanceBufferUsedSize = instanceSize * static_cast<std::uint32_t>(instances.size());

    std::uint32_t instanceBufferIndex = UINT32_MAX;
    for (std::uint32_t i = 0; i < tlas->instanceBuffers.size(); i++) {
        AccelerationStructure::InstanceBuffer &instanceBuffer = tlas->instanceBuffers[i];

        if ((m_FramesDrawn - instanceBuffer.frameUsed) >= m_Frames.size()) {
            instanceBuffer.frameUsed = m_FramesDrawn;
            instanceBuffer.usedSize = 0;
        }

        if (m_FramesDrawn == instanceBuffer.frameUsed &&
            (instanceBuffer.usedSize + instanceBufferUsedSize) <= instanceBufferSize) {
            instanceBufferOffset = instanceBuffer.usedSize;
            instanceBuffer.usedSize += instanceBufferUsedSize;
            instanceBufferIndex = i;
            break;
        }
    }

    if (instanceBufferIndex == UINT32_MAX) {
        const DriverBufferId instanceBufferDriverId = m_Driver->BufferCreate(
            instanceBufferSize,
            DriverBufferUsage::TransferFrom | DriverBufferUsage::DeviceAddress |
                DriverBufferUsage::AccelerationStructureBuildInputReadOnly,
            MemoryAllocationType::Cpu, m_FramesDrawn);
        RUNIC_ERR_FAIL_COND_V(!instanceBufferDriverId, ErrCantCreate());

        std::uint8_t *dataPtr = m_Driver->BufferMap(instanceBufferDriverId);
        if (!dataPtr) [[unlikely]] {
            m_Driver->BufferFree(instanceBufferDriverId);
            RUNIC_ERR_FAIL_V(ErrCantCreate());
        }

        m_BufferMemory.fetch_add(instanceBufferSize);

        AccelerationStructure::InstanceBuffer instanceBuffer;
        instanceBuffer.driverId = instanceBufferDriverId;
        instanceBuffer.frameUsed = m_FramesDrawn;
        instanceBuffer.usedSize = 0;
        instanceBuffer.dataPtr = dataPtr;

        instanceBufferIndex = static_cast<std::uint32_t>(tlas->instanceBuffers.size());
        tlas->instanceBuffers.push_back(instanceBuffer);
    }

    AccelerationStructure::InstanceBuffer &instanceBuffer = tlas->instanceBuffers[instanceBufferIndex];

    TlasRemoveBlasDependencies(tlas, tlasId);

    thread_local std::vector<RenderGraph::ResourceTracker *> drawTrackers;
    drawTrackers.clear();

    for (std::uint32_t i = 0; i < instances.size(); i++) {
        const Renderer::AccelerationStructureInstance &rdInstance = instances[i];

        AccelerationStructureInstance rddInstance;
        rddInstance.basis = rdInstance.basis;
        rddInstance.origin = rdInstance.origin;
        rddInstance.id = rdInstance.id;
        rddInstance.mask = rdInstance.mask;
        rddInstance.hitSbtOffset = DecodeHitSbtRangeOffset(rdInstance.hitSbtRange);
        rddInstance.flags = rdInstance.flags;

        if (rdInstance.blas.IsValid()) {
            RUNIC_ERR_FAIL_COND_V_MSG(!rdInstance.hitSbtRange, ErrInvalidParameter(),
                                      "Instance " + std::to_string(i) +
                                          " has an invalid hit shader binding table range.");

            AccelerationStructure *blas = m_AccelerationStructureOwner.GetOrNull(rdInstance.blas);
            RUNIC_ERR_FAIL_NULL_V(blas, ErrInvalidParameter());
            RUNIC_ERR_FAIL_COND_V(blas->type != AccelerationStructureType::BottomLevel, ErrInvalidParameter());
            RUNIC_ERR_FAIL_COND_V_MSG(
                blas->invalidated, ErrInvalidParameter(),
                "BLAS either has not been built yet, or has been invalidated by an operation and needs to be rebuilt.");
            rddInstance.blas = blas->driverId;

            if (!tlas->accelerationStructureDependencies.contains(rdInstance.blas)) {
                tlas->accelerationStructureDependencies.insert(rdInstance.blas);
                blas->accelerationStructureDependencies.insert(tlasId);

                if (blas->drawTracker != nullptr) {
                    drawTrackers.push_back(blas->drawTracker);
                }
            }
        }

        m_Driver->AccelerationStructureInstanceWrite(instanceBuffer.dataPtr + instanceBufferOffset + (instanceSize * i),
                                                     rddInstance);
    }

    m_DrawGraph.AddTlasBuild(tlas->driverId, tlas->scratchBuffer, instanceBuffer.driverId, instanceBufferOffset,
                             static_cast<std::uint32_t>(instances.size()), tlas->drawTracker, drawTrackers);

    tlas->invalidated = false;

    return {};
}

/**********************************/
/**** HIT SHADER BINDING TABLE ****/
/**********************************/

DriverBufferId RenderingDevice::HitSbtBufferCreate(std::uint32_t bufferSize) {
    const DriverBufferId buffer = m_Driver->BufferCreate(
        bufferSize,
        DriverBufferUsage::TransferTo | DriverBufferUsage::DeviceAddress | DriverBufferUsage::ShaderBindingTable,
        MemoryAllocationType::Gpu, m_FramesDrawn);
    if (buffer) {
        m_BufferMemory.fetch_add(bufferSize);
    }

    return buffer;
}

Core::Result<void> RenderingDevice::HitSbtBufferUpdate(HitShaderBindingTable *hitSbt, Core::Rid hitSbtId,
                                                       ShaderBindingTable &sbt) {
    const std::uint32_t shaderGroupHandleSize =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupHandleSize));
    const std::uint32_t shaderGroupHandleAlignment =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupHandleAlignment));
    const std::uint32_t shaderGroupStride = Stepify(shaderGroupHandleSize, shaderGroupHandleAlignment);

    const std::uint32_t bufferSize = static_cast<std::uint32_t>(hitSbt->hitGroupIndices.size()) * shaderGroupStride;

    if (hitSbt->size != bufferSize) {
        const DriverBufferId buffer = HitSbtBufferCreate(bufferSize);
        RUNIC_ERR_FAIL_COND_V(!buffer, ErrCantCreate());

        RenderGraph::ResourceTrackerFree(hitSbt->drawTracker);
        m_Frames[m_Frame].buffersToDisposeOf.push_back(*hitSbt);

        hitSbt->driverId = buffer;
        hitSbt->size = bufferSize;
        hitSbt->drawTracker = RenderGraph::ResourceTrackerCreate();
        hitSbt->drawTracker->bufferDriverId = buffer;

        HitSbtAddDirtyRange(hitSbt, 0, hitSbt->usedHitGroupCount);
    }

    if (hitSbt->firstDirtyIndex != UINT32_MAX) {
        const std::uint32_t count = hitSbt->lastDirtyIndex - hitSbt->firstDirtyIndex;
        const std::uint32_t offset = shaderGroupStride * hitSbt->firstDirtyIndex;
        const std::uint32_t size = shaderGroupStride * count;

        thread_local std::vector<std::uint8_t> data;
        data.resize(size);

        const bool success = m_Driver->RaytracingPipelineGetShaderGroupHandles(
            hitSbt->raytracingPipeline, hitSbt->indexOffset,
            std::span<const std::uint32_t>(hitSbt->hitGroupIndices.data() + hitSbt->firstDirtyIndex, count),
            data.data(), shaderGroupStride);
        RUNIC_ERR_FAIL_COND_V(!success, ErrCantCreate());

        Core::Result<void> err = BufferUpdateInternal(hitSbt, hitSbtId, offset, size, data.data());
        RUNIC_ERR_FAIL_COND_V(!err, err);

        hitSbt->firstDirtyIndex = UINT32_MAX;
        hitSbt->lastDirtyIndex = 0;
    }

    sbt.buffer = hitSbt->driverId;
    sbt.offset = 0;
    sbt.stride = shaderGroupStride;
    sbt.size = bufferSize;

    return {};
}

void RenderingDevice::HitSbtAddDirtyRange(HitShaderBindingTable *hitSbt, std::uint32_t offset, std::uint32_t count) {
    hitSbt->firstDirtyIndex = std::min(hitSbt->firstDirtyIndex, offset);
    hitSbt->lastDirtyIndex = std::max(hitSbt->lastDirtyIndex, offset + count);
}

HitSbtId RenderingDevice::HitSbtCreate(RaytracingPipelineId raytracingPipelineId,
                                       std::uint32_t initialHitGroupCapacity) {
    RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::RaytracingPipeline) && !HasFeature(Feature::RayQuery),
                              HitSbtId(),
                              "The current rendering device has neither raytracing pipeline nor ray query support.");

    RaytracingPipeline *raytracingPipeline = m_RaytracingPipelineOwner.GetOrNull(raytracingPipelineId);
    RUNIC_ERR_FAIL_NULL_V(raytracingPipeline, HitSbtId());
    RUNIC_ERR_FAIL_COND_V(initialHitGroupCapacity == 0, HitSbtId());

    const std::uint32_t shaderGroupSize =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupHandleSize));

    HitShaderBindingTable hitSbt;
    hitSbt.size = initialHitGroupCapacity * shaderGroupSize;
    hitSbt.driverId = HitSbtBufferCreate(hitSbt.size);
    RUNIC_ERR_FAIL_COND_V(!hitSbt.driverId, HitSbtId());

    hitSbt.drawTracker = RenderGraph::ResourceTrackerCreate();
    hitSbt.drawTracker->bufferDriverId = hitSbt.driverId;

    hitSbt.raytracingPipelineId = raytracingPipelineId;
    hitSbt.raytracingPipeline = raytracingPipeline->driverId;
    hitSbt.indexOffset = raytracingPipeline->raygenShaderCount + raytracingPipeline->missShaderCount;
    hitSbt.raytracingPipelineHitGroupCount = raytracingPipeline->hitGroupCount;
    hitSbt.hitGroupIndices.resize(initialHitGroupCapacity);

    const HitSbtId id(m_HitSbtOwner.MakeRid(hitSbt));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    AddDependency(id, raytracingPipelineId);

    return id;
}

Core::Result<void> RenderingDevice::HitSbtSetPipeline(HitSbtId hitSbtId, RaytracingPipelineId raytracingPipelineId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    HitShaderBindingTable *hitSbt = m_HitSbtOwner.GetOrNull(hitSbtId);
    RUNIC_ERR_FAIL_NULL_V(hitSbt, ErrInvalidParameter());

    if (hitSbt->raytracingPipelineId != raytracingPipelineId) {
        RaytracingPipeline *raytracingPipeline = m_RaytracingPipelineOwner.GetOrNull(raytracingPipelineId);
        RUNIC_ERR_FAIL_NULL_V(raytracingPipeline, ErrInvalidParameter());
        RUNIC_ERR_FAIL_COND_V_MSG(raytracingPipeline->hitGroupCount < hitSbt->raytracingPipelineHitGroupCount,
                                  ErrInvalidParameter(), "The new pipeline must be a superset of the existing pipeline.");

        RemoveDependency(hitSbtId, hitSbt->raytracingPipelineId);

        hitSbt->raytracingPipelineId = raytracingPipelineId;
        hitSbt->raytracingPipeline = raytracingPipeline->driverId;
        hitSbt->indexOffset = raytracingPipeline->raygenShaderCount + raytracingPipeline->missShaderCount;
        hitSbt->raytracingPipelineHitGroupCount = raytracingPipeline->hitGroupCount;

        AddDependency(hitSbtId, raytracingPipelineId);

        HitSbtAddDirtyRange(hitSbt, 0, hitSbt->usedHitGroupCount);
    }

    return {};
}

HitShaderBindingTableRange RenderingDevice::HitSbtRangeAlloc(HitSbtId hitSbtId, std::uint32_t hitGroupCount) {
    // Godot returns ERR_UNAVAILABLE here, which converts to the range 2: kept as Godot writes it.
    RUNIC_ERR_RENDER_THREAD_GUARD_V(HitShaderBindingTableRange(kGodotErrUnavailableCode));

    HitShaderBindingTable *hitSbt = m_HitSbtOwner.GetOrNull(hitSbtId);
    RUNIC_ERR_FAIL_NULL_V(hitSbt, HitShaderBindingTableRange());
    RUNIC_ERR_FAIL_COND_V(hitGroupCount == 0, HitShaderBindingTableRange());

    std::uint32_t offset;

    auto freeListElem = hitSbt->freeList.lower_bound(hitGroupCount);
    if (freeListElem != hitSbt->freeList.end()) {
        const std::uint32_t freeCount = freeListElem->first;
        std::set<std::uint32_t> &freeOffsets = freeListElem->second;
        auto freeOffsetElem = freeOffsets.begin();
        RUNIC_ASSERT(freeOffsetElem != freeOffsets.end());

        offset = *freeOffsetElem;

        freeOffsets.erase(freeOffsetElem);
        if (freeOffsets.empty()) {
            hitSbt->freeList.erase(freeListElem);
        }
        hitSbt->reverseFreeList.erase(offset);

        const std::uint32_t remaining = freeCount - hitGroupCount;
        if (remaining > 0) {
            const std::uint32_t newOffset = offset + hitGroupCount;
            hitSbt->freeList[remaining].insert(newOffset);
            hitSbt->reverseFreeList[newOffset] = remaining;
        }
    } else {
        offset = hitSbt->usedHitGroupCount;
        hitSbt->usedHitGroupCount += hitGroupCount;

        if (hitSbt->hitGroupIndices.size() < hitSbt->usedHitGroupCount) {
            hitSbt->hitGroupIndices.resize(
                std::max<std::size_t>(hitSbt->hitGroupIndices.size() * 2, hitSbt->usedHitGroupCount));
        }
    }

    HitSbtAddDirtyRange(hitSbt, offset, hitGroupCount);

    return EncodeHitSbtRange(offset, hitGroupCount);
}

Core::Result<void> RenderingDevice::HitSbtRangeFree(HitSbtId hitSbtId, HitShaderBindingTableRange range) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    HitShaderBindingTable *hitSbt = m_HitSbtOwner.GetOrNull(hitSbtId);
    RUNIC_ERR_FAIL_NULL_V(hitSbt, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(!range, ErrInvalidParameter());

    std::uint32_t offset = DecodeHitSbtRangeOffset(range);
    std::uint32_t count = DecodeHitSbtRangeCount(range);

    RUNIC_ERR_FAIL_COND_V((offset + count) > hitSbt->usedHitGroupCount, ErrInvalidParameter());

    auto nextReverseFreeListElem = hitSbt->reverseFreeList.lower_bound(offset);
    if (nextReverseFreeListElem != hitSbt->reverseFreeList.end()) {
        if (nextReverseFreeListElem != hitSbt->reverseFreeList.begin()) {
            auto prevReverseFreeListElem = std::prev(nextReverseFreeListElem);
            const std::uint32_t prevFreeOffset = prevReverseFreeListElem->first;
            const std::uint32_t prevFreeCount = prevReverseFreeListElem->second;

            if ((prevFreeOffset + prevFreeCount) == offset) {
                offset = prevFreeOffset;
                count += prevFreeCount;

                auto prevFreeListElem = hitSbt->freeList.find(prevFreeCount);
                RUNIC_ASSERT(prevFreeListElem != hitSbt->freeList.end());

                prevFreeListElem->second.erase(prevFreeOffset);
                if (prevFreeListElem->second.empty()) {
                    hitSbt->freeList.erase(prevFreeListElem);
                }

                hitSbt->reverseFreeList.erase(prevReverseFreeListElem);
            }
        }

        const std::uint32_t nextFreeOffset = nextReverseFreeListElem->first;
        const std::uint32_t nextFreeCount = nextReverseFreeListElem->second;

        if ((offset + count) == nextFreeOffset) {
            count += nextFreeCount;

            auto nextFreeListElem = hitSbt->freeList.find(nextFreeCount);
            RUNIC_ASSERT(nextFreeListElem != hitSbt->freeList.end());

            nextFreeListElem->second.erase(nextFreeOffset);
            if (nextFreeListElem->second.empty()) {
                hitSbt->freeList.erase(nextFreeListElem);
            }

            hitSbt->reverseFreeList.erase(nextReverseFreeListElem);
        }
    }

    if ((offset + count) == hitSbt->usedHitGroupCount) {
        hitSbt->usedHitGroupCount = offset;
    } else {
        hitSbt->freeList[count].insert(offset);
        hitSbt->reverseFreeList[offset] = count;
    }

    return {};
}

Core::Result<void> RenderingDevice::HitSbtRangeUpdate(HitSbtId hitSbtId, HitShaderBindingTableRange range,
                                                      std::uint32_t hitGroupOffset,
                                                      std::span<const std::uint32_t> hitGroupIndices) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    HitShaderBindingTable *hitSbt = m_HitSbtOwner.GetOrNull(hitSbtId);
    RUNIC_ERR_FAIL_NULL_V(hitSbt, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(!range, ErrInvalidParameter());

    const std::uint32_t offset = DecodeHitSbtRangeOffset(range);
    const std::uint32_t count = DecodeHitSbtRangeCount(range);

    RUNIC_ERR_FAIL_COND_V((offset + count) > hitSbt->usedHitGroupCount, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V((hitGroupOffset + hitGroupIndices.size()) > count, ErrInvalidParameter());

    for (std::uint32_t i = 0; i < hitGroupIndices.size(); i++) {
        RUNIC_ERR_FAIL_COND_V(hitGroupIndices[i] >= hitSbt->raytracingPipelineHitGroupCount, ErrInvalidParameter());
    }

    std::memcpy(hitSbt->hitGroupIndices.data() + (offset + hitGroupOffset), hitGroupIndices.data(),
                sizeof(std::uint32_t) * hitGroupIndices.size());

    HitSbtAddDirtyRange(hitSbt, offset + hitGroupOffset, static_cast<std::uint32_t>(hitGroupIndices.size()));

    return {};
}

/***************************/
/**** BUFFER MANAGEMENT ****/
/***************************/

MemoryAllocationType RenderingDevice::GetBufferAllocType(bool hasInitialData, std::thread::id threadId) const {
    bool gpuMappable = false;

    if (hasInitialData && m_Driver->HasFeature(Feature::GpuMappableBuffer)) {
        // Integrated GPUs have no cost when copying to GPU mappable buffers.
        if (m_Device.type == DeviceKind::Integrated) {
            gpuMappable = true;
        } else {
            // Discrete GPUs can have extra cost when copying to GPU mappable buffers. Avoid that work on the render thread.
            if (threadId != m_RenderThreadId) {
                gpuMappable = true;
            }
        }
    }

    return gpuMappable ? MemoryAllocationType::GpuMappable : MemoryAllocationType::Gpu;
}

RenderingDevice::Buffer *RenderingDevice::GetBufferFromOwner(Core::Rid bufferId) {
    Buffer *buffer = nullptr;
    if (m_VertexBufferOwner.Owns(bufferId)) {
        buffer = m_VertexBufferOwner.GetOrNull(bufferId);
    } else if (m_IndexBufferOwner.Owns(bufferId)) {
        buffer = m_IndexBufferOwner.GetOrNull(bufferId);
    } else if (m_UniformBufferOwner.Owns(bufferId)) {
        buffer = m_UniformBufferOwner.GetOrNull(bufferId);
    } else if (m_TextureBufferOwner.Owns(bufferId)) {
        RUNIC_ASSERT_MSG(false, "FIXME: Broken.");
        // buffer = m_TextureBufferOwner.GetOrNull(bufferId)->buffer;
    } else if (m_StorageBufferOwner.Owns(bufferId)) {
        buffer = m_StorageBufferOwner.GetOrNull(bufferId);
    }
    return buffer;
}

Core::Result<void> RenderingDevice::BufferInitialize(Buffer *buffer, std::span<const std::uint8_t> data,
                                                     std::uint32_t requiredAlign) {
    if (buffer->allocType == MemoryAllocationType::GpuMappable) {
        // Copy directly to the buffer if available.
        std::uint8_t *dataPtr = m_Driver->BufferMap(buffer->driverId);
        RUNIC_ERR_FAIL_NULL_V(dataPtr, ErrCantCreate());

        std::memcpy(dataPtr, data.data(), data.size());

        m_Driver->BufferUnmap(buffer->driverId);
    } else {
        // Otherwise, use a transfer worker.
        std::uint32_t transferWorkerOffset;
        TransferWorker *transferWorker =
            AcquireTransferWorker(static_cast<std::uint32_t>(data.size()), requiredAlign, transferWorkerOffset);
        buffer->transferWorkerIndex = static_cast<std::int32_t>(transferWorker->index);

        {
            std::lock_guard lock(transferWorker->operationsMutex);
            buffer->transferWorkerOperation = ++transferWorker->operationsCounter;
        }

        // Copy to the worker's staging buffer.
        std::uint8_t *dataPtr = m_Driver->BufferMap(transferWorker->stagingBuffer);
        RUNIC_ERR_FAIL_NULL_V(dataPtr, ErrCantCreate());

        std::memcpy(dataPtr + transferWorkerOffset, data.data(), data.size());
        m_Driver->BufferUnmap(transferWorker->stagingBuffer);

        // Copy from the staging buffer to the real buffer.
        BufferCopyRegion region;
        region.srcOffset = transferWorkerOffset;
        region.dstOffset = 0;
        region.size = data.size();
        m_Driver->CommandCopyBuffer(transferWorker->commandBuffer, transferWorker->stagingBuffer, buffer->driverId,
                                    SpanOfOne(region));

        ReleaseTransferWorker(transferWorker);
    }

    return {};
}

Core::Result<void> RenderingDevice::InsertStagingBlock(StagingBuffers &stagingBuffers) {
    StagingBufferBlock block;

    block.driverId = m_Driver->BufferCreate(stagingBuffers.blockSize, stagingBuffers.usageBits,
                                            MemoryAllocationType::Cpu, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!block.driverId, ErrCantCreate());
    m_Driver->SetObjectName(ObjectType::Buffer, block.driverId.id, "Staging");

    block.frameUsed = 0;
    block.fillAmount = 0;
    block.dataPtr = m_Driver->BufferMap(block.driverId);

    if (block.dataPtr == nullptr) {
        m_Driver->BufferFree(block.driverId);
        return ErrCantCreate();
    }

    stagingBuffers.blocks.insert(stagingBuffers.blocks.begin() + stagingBuffers.current, block);
    return {};
}

Core::Result<void> RenderingDevice::StagingBufferAllocate(StagingBuffers &stagingBuffers, std::uint32_t amount,
                                                          std::uint32_t requiredAlign, std::uint32_t &allocOffset,
                                                          std::uint32_t &allocSize,
                                                          StagingRequiredAction &requiredAction, bool canSegment) {
    // Determine a block to use.

    allocSize = amount;
    requiredAction = StagingRequiredAction::None;

    while (true) {
        allocOffset = 0;

        // See if we can use current block.
        if (stagingBuffers.blocks[stagingBuffers.current].frameUsed == m_FramesDrawn) {
            // We used this block this frame, let's see if there is still room.

            std::uint32_t writeFrom = stagingBuffers.blocks[stagingBuffers.current].fillAmount;

            {
                const std::uint32_t alignRemainder = writeFrom % requiredAlign;
                if (alignRemainder != 0) {
                    writeFrom += requiredAlign - alignRemainder;
                }
            }

            const std::int32_t availableBytes = std::int32_t(stagingBuffers.blockSize) - std::int32_t(writeFrom);

            if ((std::int32_t)amount < availableBytes) {
                // All is good, we should be ok, all will fit.
                allocOffset = writeFrom;
            } else if (canSegment && availableBytes >= (std::int32_t)requiredAlign) {
                // Ok all won't fit but at least we can fit a chunkie.
                // All is good, update what needs to be written to.
                allocOffset = writeFrom;
                allocSize = availableBytes - (availableBytes % requiredAlign);

            } else {
                // Can't fit it into this buffer.
                // Will need to try next buffer.

                stagingBuffers.current = (stagingBuffers.current + 1) % static_cast<int>(stagingBuffers.blocks.size());

                // Before doing anything, though, let's check that we didn't manage to fill all blocks.
                // Possible in a single frame.
                if (stagingBuffers.blocks[stagingBuffers.current].frameUsed == m_FramesDrawn) {
                    // Guess we did.. ok, let's see if we can insert a new block.
                    if ((std::uint64_t)stagingBuffers.blocks.size() * stagingBuffers.blockSize < stagingBuffers.maxSize) {
                        // We can, so we are safe.
                        RUNIC_RETURN_IF_ERROR(InsertStagingBlock(stagingBuffers));
                        // Claim for this frame.
                        stagingBuffers.blocks[stagingBuffers.current].frameUsed = m_FramesDrawn;
                    } else {
                        // Ok, worst case scenario, all the staging buffers belong to this frame
                        // and this frame is not even done.
                        // If this is the main thread, it means the user is likely loading a lot of resources at once,.
                        // Otherwise, the thread should just be blocked until the next frame (currently unimplemented).
                        requiredAction = StagingRequiredAction::FlushAndStallAll;
                    }

                } else {
                    // Not from current frame, so continue and try again.
                    continue;
                }
            }

        } else if (stagingBuffers.blocks[stagingBuffers.current].frameUsed <= m_FramesDrawn - m_Frames.size()) {
            // This is an old block, which was already processed, let's reuse.
            stagingBuffers.blocks[stagingBuffers.current].frameUsed = m_FramesDrawn;
            stagingBuffers.blocks[stagingBuffers.current].fillAmount = 0;
        } else {
            // This block may still be in use, let's not touch it unless we have to, so.. can we create a new one?
            if ((std::uint64_t)stagingBuffers.blocks.size() * stagingBuffers.blockSize < stagingBuffers.maxSize) {
                // We are still allowed to create a new block, so let's do that and insert it for current pos.
                RUNIC_RETURN_IF_ERROR(InsertStagingBlock(stagingBuffers));
                // Claim for this frame.
                stagingBuffers.blocks[stagingBuffers.current].frameUsed = m_FramesDrawn;
            } else {
                // Oops, we are out of room and we can't create more.
                // Let's flush older frames.
                // The logic here is that if a game is loading a lot of data from the main thread, it will need to be stalled anyway.
                // If loading from a separate thread, we can block that thread until next frame when more room is made (not currently implemented, though).
                requiredAction = StagingRequiredAction::StallPrevious;
            }
        }

        // All was good, break.
        break;
    }

    stagingBuffers.used = true;

    return {};
}

void RenderingDevice::StagingBufferExecuteRequiredAction(StagingBuffers &stagingBuffers,
                                                         StagingRequiredAction requiredAction) {
    switch (requiredAction) {
    case StagingRequiredAction::None: {
        // Do nothing.
    } break;
    case StagingRequiredAction::FlushAndStallAll: {
        FlushAndStallForAllFrames();

        // Clear the whole staging buffer.
        for (std::size_t i = 0; i < stagingBuffers.blocks.size(); i++) {
            stagingBuffers.blocks[i].frameUsed = 0;
            stagingBuffers.blocks[i].fillAmount = 0;
        }

        // Claim for current frame.
        stagingBuffers.blocks[stagingBuffers.current].frameUsed = m_FramesDrawn;
    } break;
    case StagingRequiredAction::StallPrevious: {
        StallForPreviousFrames();

        for (std::size_t i = 0; i < stagingBuffers.blocks.size(); i++) {
            // Clear all blocks but the ones from this frame.
            const std::size_t blockIdx = (i + stagingBuffers.current) % stagingBuffers.blocks.size();
            if (stagingBuffers.blocks[blockIdx].frameUsed == m_FramesDrawn) {
                break; // Ok, we reached something from this frame, abort.
            }

            stagingBuffers.blocks[blockIdx].frameUsed = 0;
            stagingBuffers.blocks[blockIdx].fillAmount = 0;
        }

        // Claim for current frame.
        stagingBuffers.blocks[stagingBuffers.current].frameUsed = m_FramesDrawn;
    } break;
    default: {
        RUNIC_ASSERT_MSG(false, "Unknown required action.");
    } break;
    }
}

Core::Result<void> RenderingDevice::BufferCopy(Core::Rid srcBufferId, Core::Rid dstBufferId, std::uint32_t srcOffset,
                                               std::uint32_t dstOffset, std::uint32_t size) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, ErrInvalidParameter(),
                              "Copying buffers is forbidden during creation of a draw list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, ErrInvalidParameter(),
                              "Copying buffers is forbidden during creation of a compute list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, ErrInvalidParameter(),
                              "Copying buffers is forbidden during creation of a raytracing list.");

    Buffer *srcBuffer = GetBufferFromOwner(srcBufferId);
    if (!srcBuffer) {
        RUNIC_ERR_FAIL_V_MSG(ErrInvalidParameter(), "Source buffer argument is not a valid buffer of any type.");
    }

    Buffer *dstBuffer = GetBufferFromOwner(dstBufferId);
    if (!dstBuffer) {
        RUNIC_ERR_FAIL_V_MSG(ErrInvalidParameter(), "Destination buffer argument is not a valid buffer of any type.");
    }

    // Validate the copy's dimensions for both buffers.
    RUNIC_ERR_FAIL_COND_V_MSG((size + srcOffset) > srcBuffer->size, ErrInvalidParameter(),
                              "Size is larger than the source buffer.");
    RUNIC_ERR_FAIL_COND_V_MSG((size + dstOffset) > dstBuffer->size, ErrInvalidParameter(),
                              "Size is larger than the destination buffer.");

    CheckTransferWorkerBuffer(srcBuffer);
    CheckTransferWorkerBuffer(dstBuffer);

    // Perform the copy.
    BufferCopyRegion region;
    region.srcOffset = srcOffset;
    region.dstOffset = dstOffset;
    region.size = size;

    if (BufferMakeMutable(dstBuffer, dstBufferId)) {
        // The destination buffer must be mutable to be used as a copy destination.
        m_DrawGraph.AddSynchronization();
    }

    m_DrawGraph.AddBufferCopy(srcBuffer->driverId, srcBuffer->drawTracker, dstBuffer->driverId, dstBuffer->drawTracker,
                              region);

    return {};
}

Core::Result<void> RenderingDevice::BufferUpdateInternal(Buffer *buffer, Core::Rid bufferId, std::uint32_t offset,
                                                         std::uint32_t size, const void *data) {
    m_CopyBytesCount += size;

    if (HasFlag(buffer->usage, DriverBufferUsage::DynamicPersistent)) {
        std::uint8_t *dstData = m_Driver->BufferPersistentMapAdvance(buffer->driverId, m_FramesDrawn);

        std::memcpy(dstData + offset, data, size);
        m_DirectCopyCount++;
        BufferFlush(bufferId);
        return {};
    }

    CheckTransferWorkerBuffer(buffer);

    // Submitting may get chunked for various reasons, so convert this to a task.
    std::size_t toSubmit = size;
    std::size_t submitFrom = 0;

    thread_local std::vector<RenderGraph::RecordedBufferCopy> commandBufferCopiesVector;
    commandBufferCopiesVector.clear();

    const std::uint8_t *srcData = reinterpret_cast<const std::uint8_t *>(data);
    const std::uint32_t requiredAlign = kStagingRequiredAlign;
    while (toSubmit > 0) {
        std::uint32_t blockWriteOffset;
        std::uint32_t blockWriteAmount;
        StagingRequiredAction requiredAction;

        RUNIC_RETURN_IF_ERROR(StagingBufferAllocate(
            m_UploadStagingBuffers,
            static_cast<std::uint32_t>(std::min<std::size_t>(toSubmit, m_UploadStagingBuffers.blockSize)),
            requiredAlign, blockWriteOffset, blockWriteAmount, requiredAction));

        if (!commandBufferCopiesVector.empty() && requiredAction == StagingRequiredAction::FlushAndStallAll) {
            if (BufferMakeMutable(buffer, bufferId)) {
                // The buffer must be mutable to be used as a copy destination.
                m_DrawGraph.AddSynchronization();
            }

            m_DrawGraph.AddBufferUpdate(buffer->driverId, buffer->drawTracker, commandBufferCopiesVector);
            commandBufferCopiesVector.clear();
        }

        StagingBufferExecuteRequiredAction(m_UploadStagingBuffers, requiredAction);

        // Copy to staging buffer.
        std::memcpy(m_UploadStagingBuffers.blocks[m_UploadStagingBuffers.current].dataPtr + blockWriteOffset,
                    srcData + submitFrom, blockWriteAmount);

        // Insert a command to copy this.
        BufferCopyRegion region;
        region.srcOffset = blockWriteOffset;
        region.dstOffset = submitFrom + offset;
        region.size = blockWriteAmount;

        RenderGraph::RecordedBufferCopy bufferCopy;
        bufferCopy.source = m_UploadStagingBuffers.blocks[m_UploadStagingBuffers.current].driverId;
        bufferCopy.region = region;
        commandBufferCopiesVector.push_back(bufferCopy);

        m_UploadStagingBuffers.blocks[m_UploadStagingBuffers.current].fillAmount = blockWriteOffset + blockWriteAmount;

        toSubmit -= blockWriteAmount;
        submitFrom += blockWriteAmount;
    }

    if (!commandBufferCopiesVector.empty()) {
        if (BufferMakeMutable(buffer, bufferId)) {
            // The buffer must be mutable to be used as a copy destination.
            m_DrawGraph.AddSynchronization();
        }

        m_DrawGraph.AddBufferUpdate(buffer->driverId, buffer->drawTracker, commandBufferCopiesVector);
    }

    m_GpuCopyCount++;

    return {};
}

Core::Result<void> RenderingDevice::BufferUpdate(Core::Rid bufferId, std::uint32_t offset, std::uint32_t size,
                                                 const void *data, bool skipCheck) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active && !skipCheck, ErrInvalidParameter(),
                              "Updating buffers is forbidden during creation of a draw list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active && !skipCheck, ErrInvalidParameter(),
                              "Updating buffers is forbidden during creation of a compute list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active && !skipCheck, ErrInvalidParameter(),
                              "Updating buffers is forbidden during creation of a raytracing list.");

    Buffer *buffer = GetBufferFromOwner(bufferId);
    RUNIC_ERR_FAIL_NULL_V_MSG(buffer, ErrInvalidParameter(), "Buffer argument is not a valid buffer of any type.");
    RUNIC_ERR_FAIL_COND_V_MSG(offset + size > buffer->size, ErrInvalidParameter(),
                              "Attempted to write buffer (" + std::to_string((offset + size) - buffer->size) +
                                  " bytes) past the end.");

    return BufferUpdateInternal(buffer, bufferId, offset, size, data);
}

Core::Result<void> RenderingDevice::DriverCallbackAdd(DriverCallback callback, void *userdata,
                                                      std::span<const CallbackResource> resources) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, ErrInvalidParameter(),
                              "Driver callback is forbidden during creation of a draw list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, ErrInvalidParameter(),
                              "Driver callback is forbidden during creation of a compute list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, ErrInvalidParameter(),
                              "Driver callback is forbidden during creation of a raytracing list.");

    thread_local std::vector<RenderGraph::ResourceTracker *> trackers;
    thread_local std::vector<RenderGraph::ResourceUsage> usages;

    const std::uint32_t resourceCount = static_cast<std::uint32_t>(resources.size());
    trackers.resize(resourceCount);
    usages.resize(resourceCount);

    if (resourceCount > 0) {
        for (std::uint32_t i = 0; i < resources.size(); i++) {
            const CallbackResource &cr = resources[i];
            switch (cr.type) {
            case CallbackResourceType::Buffer: {
                Buffer *buffer = GetBufferFromOwner(cr.rid);
                if (!buffer) {
                    RUNIC_ERR_FAIL_V_MSG(ErrInvalidParameter(),
                                         std::format("Argument {} is not a valid buffer of any type.", i));
                }
                if (BufferMakeMutable(buffer, cr.rid)) {
                    m_DrawGraph.AddSynchronization();
                }
                trackers[i] = buffer->drawTracker;
                usages[i] = static_cast<RenderGraph::ResourceUsage>(cr.usage);
            } break;
            case CallbackResourceType::Texture: {
                Texture *texture = m_TextureOwner.GetOrNull(cr.rid);
                if (!texture) {
                    RUNIC_ERR_FAIL_V_MSG(ErrInvalidParameter(), std::format("Argument {} is not a valid texture.", i));
                }
                if (TextureMakeMutable(texture, cr.rid)) {
                    m_DrawGraph.AddSynchronization();
                }
                trackers[i] = texture->drawTracker;
                usages[i] = static_cast<RenderGraph::ResourceUsage>(cr.usage);
            } break;
            default: {
                RUNIC_CRASH_NOW_MSG("Invalid callback resource type.");
            } break;
            }
        }
    }

    m_DrawGraph.AddDriverCallback(callback, userdata, trackers, usages);

    return {};
}

std::string RenderingDevice::GetPerfReport() const {
    std::string perfReportText;
    perfReportText += " gpu:" + std::to_string(m_GpuCopyCount);
    perfReportText += " direct:" + std::to_string(m_DirectCopyCount);
    perfReportText += " bytes:" + std::to_string(m_CopyBytesCount);

    perfReportText += " lazily alloc:" + std::to_string(m_Driver->GetLazilyMemoryUsed());
    return perfReportText;
}

void RenderingDevice::UpdatePerfReport() {
    m_PrevGpuCopyCount = m_GpuCopyCount;
    m_PrevCopyBytesCount = m_CopyBytesCount;
    m_GpuCopyCount = 0;
    m_DirectCopyCount = 0;
    m_CopyBytesCount = 0;
}

Core::Result<void> RenderingDevice::BufferClear(Core::Rid bufferId, std::uint32_t offset, std::uint32_t size) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    RUNIC_ERR_FAIL_COND_V_MSG((size % kBufferClearAlignment) != 0, ErrInvalidParameter(),
                              "Size must be a multiple of four.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, ErrInvalidParameter(),
                              "Updating buffers in is forbidden during creation of a draw list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, ErrInvalidParameter(),
                              "Updating buffers is forbidden during creation of a compute list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, ErrInvalidParameter(),
                              "Updating buffers is forbidden during creation of a raytracing list.");

    Buffer *buffer = GetBufferFromOwner(bufferId);
    if (!buffer) {
        RUNIC_ERR_FAIL_V_MSG(ErrInvalidParameter(), "Buffer argument is not a valid buffer of any type.");
    }

    RUNIC_ERR_FAIL_COND_V_MSG(offset + size > buffer->size, ErrInvalidParameter(),
                              "Attempted to write buffer (" + std::to_string((offset + size) - buffer->size) +
                                  " bytes) past the end.");

    CheckTransferWorkerBuffer(buffer);

    if (BufferMakeMutable(buffer, bufferId)) {
        // The destination buffer must be mutable to be used as a clear destination.
        m_DrawGraph.AddSynchronization();
    }

    m_DrawGraph.AddBufferClear(buffer->driverId, buffer->drawTracker, offset, size);

    return {};
}

std::vector<std::uint8_t> RenderingDevice::BufferGetData(Core::Rid bufferId, std::uint32_t offset, std::uint32_t size) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(std::vector<std::uint8_t>());

    Buffer *buffer = GetBufferFromOwner(bufferId);
    if (!buffer) {
        RUNIC_ERR_FAIL_V_MSG(std::vector<std::uint8_t>(),
                             "Buffer is either invalid or this type of buffer can't be retrieved.");
    }

    // Size of buffer to retrieve.
    if (!size) {
        size = buffer->size;
    } else {
        RUNIC_ERR_FAIL_COND_V_MSG(size + offset > buffer->size, std::vector<std::uint8_t>(),
                                  "Size is larger than the buffer.");
    }

    CheckTransferWorkerBuffer(buffer);

    const DriverBufferId tmpBuffer =
        m_Driver->BufferCreate(buffer->size, DriverBufferUsage::TransferTo, MemoryAllocationType::Cpu, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!tmpBuffer, std::vector<std::uint8_t>());

    BufferCopyRegion region;
    region.srcOffset = offset;
    region.size = size;

    m_DrawGraph.AddBufferGetData(buffer->driverId, buffer->drawTracker, tmpBuffer, region);

    // Flush everything so memory can be safely mapped.
    FlushAndStallForAllFrames();

    std::uint8_t *bufferMem = m_Driver->BufferMap(tmpBuffer);
    RUNIC_ERR_FAIL_NULL_V(bufferMem, std::vector<std::uint8_t>());

    std::vector<std::uint8_t> bufferData;
    {
        bufferData.resize(size);
        std::uint8_t *w = bufferData.data();
        std::memcpy(w, bufferMem, size);
    }

    m_Driver->BufferUnmap(tmpBuffer);

    m_Driver->BufferFree(tmpBuffer);

    return bufferData;
}

Core::Result<void> RenderingDevice::BufferGetDataAsync(Core::Rid bufferId, const DataCallback &callback,
                                                       std::uint32_t offset, std::uint32_t size) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    Buffer *buffer = GetBufferFromOwner(bufferId);
    if (buffer == nullptr) {
        RUNIC_ERR_FAIL_V_MSG(ErrInvalidParameter(), "Buffer is either invalid or this type of buffer can't be retrieved.");
    }

    if (size == 0) {
        size = buffer->size;
    }

    RUNIC_ERR_FAIL_COND_V_MSG(size + offset > buffer->size, ErrInvalidParameter(), "Size is larger than the buffer.");
    RUNIC_ERR_FAIL_COND_V_MSG(!callback, ErrInvalidParameter(), "Callback must be valid.");

    CheckTransferWorkerBuffer(buffer);

    BufferGetDataRequest getDataRequest;
    getDataRequest.callback = callback;
    getDataRequest.frameLocalIndex = static_cast<std::uint32_t>(m_Frames[m_Frame].downloadBufferCopyRegions.size());
    getDataRequest.size = size;

    const std::uint32_t requiredAlign = kStagingRequiredAlign;
    std::uint32_t blockWriteOffset;
    std::uint32_t blockWriteAmount;
    StagingRequiredAction requiredAction;
    std::uint32_t toSubmit = size;
    std::uint32_t submitFrom = 0;
    while (toSubmit > 0) {
        RUNIC_RETURN_IF_ERROR(StagingBufferAllocate(m_DownloadStagingBuffers,
                                                    std::min(toSubmit, m_DownloadStagingBuffers.blockSize),
                                                    requiredAlign, blockWriteOffset, blockWriteAmount, requiredAction));

        const bool flushFrames =
            (getDataRequest.frameLocalCount > 0) && requiredAction == StagingRequiredAction::FlushAndStallAll;
        if (flushFrames) {
            if (BufferMakeMutable(buffer, bufferId)) {
                // The buffer must be mutable to be used as a copy source.
                m_DrawGraph.AddSynchronization();
            }

            for (std::uint32_t i = 0; i < getDataRequest.frameLocalCount; i++) {
                const std::uint32_t localIndex = getDataRequest.frameLocalIndex + i;
                m_DrawGraph.AddBufferGetData(buffer->driverId, buffer->drawTracker,
                                             m_Frames[m_Frame].downloadBufferStagingBuffers[localIndex],
                                             m_Frames[m_Frame].downloadBufferCopyRegions[localIndex]);
            }
        }

        StagingBufferExecuteRequiredAction(m_DownloadStagingBuffers, requiredAction);

        if (flushFrames) {
            getDataRequest.frameLocalCount = 0;
            getDataRequest.frameLocalIndex = static_cast<std::uint32_t>(m_Frames[m_Frame].downloadBufferCopyRegions.size());
        }

        BufferCopyRegion region;
        region.srcOffset = submitFrom + offset;
        region.dstOffset = blockWriteOffset;
        region.size = blockWriteAmount;

        m_Frames[m_Frame].downloadBufferStagingBuffers.push_back(
            m_DownloadStagingBuffers.blocks[m_DownloadStagingBuffers.current].driverId);
        m_Frames[m_Frame].downloadBufferCopyRegions.push_back(region);
        getDataRequest.frameLocalCount++;

        m_DownloadStagingBuffers.blocks[m_DownloadStagingBuffers.current].fillAmount = blockWriteOffset + blockWriteAmount;

        toSubmit -= blockWriteAmount;
        submitFrom += blockWriteAmount;
    }

    if (getDataRequest.frameLocalCount > 0) {
        if (BufferMakeMutable(buffer, bufferId)) {
            // The buffer must be mutable to be used as a copy source.
            m_DrawGraph.AddSynchronization();
        }

        for (std::uint32_t i = 0; i < getDataRequest.frameLocalCount; i++) {
            const std::uint32_t localIndex = getDataRequest.frameLocalIndex + i;
            m_DrawGraph.AddBufferGetData(buffer->driverId, buffer->drawTracker,
                                         m_Frames[m_Frame].downloadBufferStagingBuffers[localIndex],
                                         m_Frames[m_Frame].downloadBufferCopyRegions[localIndex]);
        }

        m_Frames[m_Frame].downloadBufferGetDataRequests.push_back(getDataRequest);
    }

    return {};
}

std::uint64_t RenderingDevice::BufferGetDeviceAddress(Core::Rid bufferId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kNoDeviceAddress);

    Buffer *buffer = GetBufferFromOwner(bufferId);
    RUNIC_ERR_FAIL_NULL_V_MSG(buffer, kNoDeviceAddress, "Buffer argument is not a valid buffer of any type.");
    RUNIC_ERR_FAIL_COND_V_MSG(!HasFlag(buffer->usage, DriverBufferUsage::DeviceAddress), kNoDeviceAddress,
                              "Buffer was not created with device address flag.");

    return m_Driver->BufferGetDeviceAddress(buffer->driverId);
}

std::uint8_t *RenderingDevice::BufferPersistentMapAdvance(Core::Rid bufferId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(nullptr);

    Buffer *buffer = GetBufferFromOwner(bufferId);
    RUNIC_ERR_FAIL_NULL_V_MSG(buffer, nullptr, "Buffer argument is not a valid buffer of any type.");
    m_DirectCopyCount++;
    return m_Driver->BufferPersistentMapAdvance(buffer->driverId, m_FramesDrawn);
}

void RenderingDevice::BufferFlush(Core::Rid bufferId) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    Buffer *buffer = GetBufferFromOwner(bufferId);
    RUNIC_ERR_FAIL_NULL_MSG(buffer, "Buffer argument is not a valid buffer of any type.");
    m_Driver->BufferFlush(buffer->driverId);
}

BufferId RenderingDevice::StorageBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data,
                                              StorageBufferUsage usage, BufferCreationBits creationBits) {
    RUNIC_ERR_FAIL_COND_V(data.size() && (std::uint32_t)data.size() != sizeBytes, BufferId());

    Buffer buffer;
    buffer.size = sizeBytes;
    buffer.usage = (DriverBufferUsage::TransferFrom | DriverBufferUsage::TransferTo | DriverBufferUsage::Storage);
    if (HasFlag(creationBits, BufferCreationBits::DynamicPersistent)) {
        buffer.usage = buffer.usage | DriverBufferUsage::DynamicPersistent;

        // This is a precaution: Persistent buffers are meant for frequent CPU -> GPU transfers.
        // Writing to this buffer from GPU might cause sync issues if both CPU & GPU try to write at the
        // same time. It's probably fine (since CPU always advances the pointer before writing) but let's
        // stick to the known/intended use cases and scream if we deviate from it.
        buffer.usage = ClearFlag(buffer.usage, DriverBufferUsage::TransferTo);
    }
    if (HasFlag(usage, StorageBufferUsage::DispatchIndirect)) {
        buffer.usage = buffer.usage | DriverBufferUsage::Indirect;
    }
    if (HasFlag(creationBits, BufferCreationBits::DeviceAddress)) {
        RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::BufferDeviceAddress), BufferId(),
                                  "The GPU doesn't support buffer address flag.");

        buffer.usage = buffer.usage | DriverBufferUsage::DeviceAddress;
    }
    if (HasFlag(creationBits, BufferCreationBits::AccelerationStructureBuildInputReadOnly)) {
        RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::RaytracingPipeline) && !HasFeature(Feature::RayQuery), BufferId(),
                                  "The GPU doesn't support acceleration structure build input flag.");
        buffer.usage = buffer.usage | DriverBufferUsage::AccelerationStructureBuildInputReadOnly;
    }

    buffer.allocType = GetBufferAllocType(!data.empty(), std::this_thread::get_id());

    buffer.driverId = m_Driver->BufferCreate(buffer.size, buffer.usage, buffer.allocType, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!buffer.driverId, BufferId());

    // Storage buffers are assumed to be mutable.
    buffer.drawTracker = RenderGraph::ResourceTrackerCreate();
    buffer.drawTracker->bufferDriverId = buffer.driverId;

    if (data.size()) {
        (void)BufferInitialize(&buffer, data);
    }

    m_BufferMemory.fetch_add(buffer.size);

    const BufferId id(m_StorageBufferOwner.MakeRid(buffer));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return id;
}

BufferId RenderingDevice::TextureBufferCreate(std::uint32_t sizeElements, DataFormat format,
                                              std::span<const std::uint8_t> data) {
    const std::uint32_t elementSize = FormatVertexSize(format);
    RUNIC_ERR_FAIL_COND_V_MSG(elementSize == 0, BufferId(), "Format requested is not supported for texture buffers");
    const std::uint64_t sizeBytes = std::uint64_t(elementSize) * sizeElements;

    RUNIC_ERR_FAIL_COND_V(data.size() && (std::uint32_t)data.size() != sizeBytes, BufferId());

    Buffer textureBuffer;
    textureBuffer.size = static_cast<std::uint32_t>(sizeBytes);
    const DriverBufferUsage usage = (DriverBufferUsage::TransferFrom | DriverBufferUsage::TransferTo | DriverBufferUsage::Texel);
    textureBuffer.driverId = m_Driver->BufferCreate(sizeBytes, usage, MemoryAllocationType::Gpu, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!textureBuffer.driverId, BufferId());

    // Texture buffers are assumed to be immutable unless they don't have initial data.
    if (data.empty()) {
        textureBuffer.drawTracker = RenderGraph::ResourceTrackerCreate();
        textureBuffer.drawTracker->bufferDriverId = textureBuffer.driverId;
    }

    const bool ok = m_Driver->BufferSetTexelFormat(textureBuffer.driverId, format);
    if (!ok) {
        m_Driver->BufferFree(textureBuffer.driverId);
        RUNIC_ERR_FAIL_V(BufferId());
    }

    if (data.size()) {
        (void)BufferInitialize(&textureBuffer, data);
    }

    m_BufferMemory.fetch_add(sizeBytes);

    const BufferId id(m_TextureBufferOwner.MakeRid(textureBuffer));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return id;
}

/*****************/
/**** TEXTURE ****/
/*****************/

TextureId RenderingDevice::TextureCreate(const TextureFormat &textureFormat, const TextureView &view,
                                         const std::vector<std::vector<std::uint8_t>> &initialData) {
    // Some adjustments will happen.
    TextureFormat format = textureFormat;

    if (format.shareableFormats.size()) {
        RUNIC_ERR_FAIL_COND_V_MSG(!Contains(format.shareableFormats, format.format), TextureId(),
                                  "If supplied a list of shareable formats, the current format must be present in the list");
        RUNIC_ERR_FAIL_COND_V_MSG(view.format != DataFormat::Undefined && !Contains(format.shareableFormats, view.format),
                                  TextureId(),
                                  "If supplied a list of shareable formats, the current view format override must be present in the list");
    }

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(format.textureType), kTextureTypeCount, TextureId());

    RUNIC_ERR_FAIL_COND_V_MSG(format.width < 1, TextureId(), "Width must be equal or greater than 1 for all textures");

    if (format.textureType != TextureType::Texture1D && format.textureType != TextureType::Texture1DArray) {
        RUNIC_ERR_FAIL_COND_V_MSG(format.height < 1, TextureId(),
                                  "Height must be equal or greater than 1 for 2D and 3D textures");
    }

    if (format.textureType == TextureType::Texture3D) {
        RUNIC_ERR_FAIL_COND_V_MSG(format.depth < 1, TextureId(), "Depth must be equal or greater than 1 for 3D textures");
    }

    RUNIC_ERR_FAIL_COND_V(format.mipmaps < 1, TextureId());

    if (format.textureType == TextureType::Texture1DArray || format.textureType == TextureType::Texture2DArray ||
        format.textureType == TextureType::TextureCubeArray || format.textureType == TextureType::TextureCube) {
        RUNIC_ERR_FAIL_COND_V_MSG(format.arrayLayers < 1, TextureId(),
                                  "Number of layers must be equal or greater than 1 for arrays and cubemaps.");
        RUNIC_ERR_FAIL_COND_V_MSG((format.textureType == TextureType::TextureCubeArray || format.textureType == TextureType::TextureCube) &&
                                      (format.arrayLayers % kCubeFaces) != 0,
                                  TextureId(),
                                  "Cubemap and cubemap array textures must provide a layer number that is multiple of 6");
        RUNIC_ERR_FAIL_COND_V_MSG(
            ((format.textureType == TextureType::TextureCubeArray || format.textureType == TextureType::TextureCube)) &&
                (format.width != format.height),
            TextureId(), "Cubemap and cubemap array textures must have equal width and height.");
        RUNIC_ERR_FAIL_COND_V_MSG(format.arrayLayers > m_Driver->LimitGet(Limit::MaxTextureArrayLayers), TextureId(),
                                  "Number of layers exceeds device maximum.");
    } else {
        format.arrayLayers = 1;
    }

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(format.samples), kTextureSamplesCount, TextureId());
    RUNIC_ERR_FAIL_COND_V_MSG(format.samples > TextureSamples::Samples1 && format.textureType != TextureType::Texture2D &&
                                  format.textureType != TextureType::Texture2DArray,
                              TextureId(), "Multisample textures must be 2D or 2D array.");

    RUNIC_ERR_FAIL_COND_V_MSG(format.usageBits == 0, TextureId(), "No usage bits specified (at least one is needed)");

    format.height =
        format.textureType != TextureType::Texture1D && format.textureType != TextureType::Texture1DArray ? format.height : 1;
    format.depth = format.textureType == TextureType::Texture3D ? format.depth : 1;

    std::uint64_t sizeMax = 0;
    switch (format.textureType) {
    case TextureType::Texture1D:
    case TextureType::Texture1DArray:
        sizeMax = m_Driver->LimitGet(Limit::MaxTextureSize1D);
        break;
    case TextureType::Texture2D:
    case TextureType::Texture2DArray:
        sizeMax = m_Driver->LimitGet(Limit::MaxTextureSize2D);
        break;
    case TextureType::TextureCube:
    case TextureType::TextureCubeArray:
        sizeMax = m_Driver->LimitGet(Limit::MaxTextureSizeCube);
        break;
    case TextureType::Texture3D:
        sizeMax = m_Driver->LimitGet(Limit::MaxTextureSize3D);
        break;
    }
    RUNIC_ERR_FAIL_COND_V_MSG(format.width > sizeMax || format.height > sizeMax || format.depth > sizeMax, TextureId(),
                              "Texture dimensions exceed device maximum.");

    const std::uint32_t requiredMipmaps = ImageRequiredMipmaps(format.width, format.height, format.depth);

    RUNIC_ERR_FAIL_COND_V_MSG(requiredMipmaps < format.mipmaps, TextureId(),
                              "Too many mipmaps requested for texture format and dimensions (" +
                                  std::to_string(format.mipmaps) + "), maximum allowed: (" +
                                  std::to_string(requiredMipmaps) + ").");

    std::vector<std::vector<std::uint8_t>> data = initialData;
    bool immediateFlush = false;

    // If this is a VRS texture, we make sure that it is created with valid initial data. This prevents a crash on Qualcomm Snapdragon XR2 Gen 1
    // (used in Quest 2, Quest Pro, Pico 4, HTC Vive XR Elite and others) where the driver will read the texture before we've had time to finish updating it.
    if (data.empty() && (textureFormat.usageBits & Usage(TextureUsage::VrsAttachment))) {
        immediateFlush = true;
        for (std::uint32_t i = 0; i < format.arrayLayers; i++) {
            const std::uint32_t requiredSize =
                ImageFormatRequiredSize(format.format, format.width, format.height, format.depth, format.mipmaps);
            std::vector<std::uint8_t> layer;
            layer.resize(requiredSize);
            std::fill(layer.begin(), layer.end(), kVrsInitialValue);
            data.push_back(layer);
        }
    }

    std::uint32_t forcedUsageBits = TextureVrsMethodToUsageBits();
    if (data.size()) {
        RUNIC_ERR_FAIL_COND_V_MSG(data.size() != format.arrayLayers, TextureId(),
                                  "Default supplied data for image format is of invalid length (" +
                                      std::to_string(data.size()) + "), should be (" +
                                      std::to_string(format.arrayLayers) + ").");

        for (std::uint32_t i = 0; i < format.arrayLayers; i++) {
            const std::uint32_t requiredSize =
                ImageFormatRequiredSize(format.format, format.width, format.height, format.depth, format.mipmaps);
            RUNIC_ERR_FAIL_COND_V_MSG((std::uint32_t)data[i].size() != requiredSize, TextureId(),
                                      "Data for slice index " + std::to_string(i) + " (mapped to layer " +
                                          std::to_string(i) + ") differs in size (supplied: " +
                                          std::to_string(data[i].size()) + ") than what is required by the format (" +
                                          std::to_string(requiredSize) + ").");
        }

        RUNIC_ERR_FAIL_COND_V_MSG(format.usageBits & Usage(TextureUsage::DepthStencilAttachment), TextureId(),
                                  "Textures created as depth attachments can't be initialized with data directly. Use "
                                  "RenderingDevice::texture_update() instead.");

        if (!(format.usageBits & Usage(TextureUsage::CanUpdate))) {
            forcedUsageBits |= Usage(TextureUsage::CanUpdate);
        }
    }

    {
        // Validate that this image is supported for the intended use.
        const bool cpuReadable = (format.usageBits & Usage(TextureUsage::CpuRead));
        const TextureUsage supportedUsage = m_Driver->TextureGetUsagesSupportedByFormat(format.format, cpuReadable);

        const std::string formatText = "'" + std::string(FormatName(format.format)) + "'";

        if ((format.usageBits & Usage(TextureUsage::Sampling)) && !HasFlag(supportedUsage, TextureUsage::Sampling)) {
            RUNIC_ERR_FAIL_V_MSG(TextureId(), "Format " + formatText + " does not support usage as sampling texture.");
        }
        if ((format.usageBits & Usage(TextureUsage::ColorAttachment)) &&
            !HasFlag(supportedUsage, TextureUsage::ColorAttachment)) {
            RUNIC_ERR_FAIL_V_MSG(TextureId(), "Format " + formatText + " does not support usage as color attachment.");
        }
        if ((format.usageBits & Usage(TextureUsage::DepthStencilAttachment)) &&
            !HasFlag(supportedUsage, TextureUsage::DepthStencilAttachment)) {
            RUNIC_ERR_FAIL_V_MSG(TextureId(),
                                 "Format " + formatText + " does not support usage as depth-stencil attachment.");
        }
        if ((format.usageBits & Usage(TextureUsage::Storage)) && !HasFlag(supportedUsage, TextureUsage::Storage)) {
            RUNIC_ERR_FAIL_V_MSG(TextureId(), "Format " + formatText + " does not support usage as storage image.");
        }
        if ((format.usageBits & Usage(TextureUsage::StorageAtomic)) &&
            !HasFlag(supportedUsage, TextureUsage::StorageAtomic)) {
            RUNIC_ERR_FAIL_V_MSG(TextureId(), "Format " + formatText + " does not support usage as atomic storage image.");
        }
        if ((format.usageBits & Usage(TextureUsage::VrsAttachment)) &&
            !HasFlag(supportedUsage, TextureUsage::VrsAttachment)) {
            RUNIC_ERR_FAIL_V_MSG(TextureId(), "Format " + formatText +
                                                  " does not support usage as variable shading rate attachment.");
        }
    }

    // Transfer and validate view info.

    TextureView tv;
    if (view.format == DataFormat::Undefined) {
        tv.format = format.format;
    } else {
        RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(view.format), kDataFormatCount, TextureId());
        tv.format = view.format;
    }
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(view.swizzleR), kTextureSwizzleCount, TextureId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(view.swizzleG), kTextureSwizzleCount, TextureId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(view.swizzleB), kTextureSwizzleCount, TextureId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(view.swizzleA), kTextureSwizzleCount, TextureId());
    tv.swizzleR = view.swizzleR;
    tv.swizzleG = view.swizzleG;
    tv.swizzleB = view.swizzleB;
    tv.swizzleA = view.swizzleA;

    // Create.

    Texture texture;
    format.usageBits |= forcedUsageBits;
    format.samples = m_Driver->TextureGetNearestSupportedSamples(format);
    texture.driverId = m_Driver->TextureCreate(format, tv);
    RUNIC_ERR_FAIL_COND_V(!texture.driverId, TextureId());
    texture.type = format.textureType;
    texture.format = format.format;
    texture.width = format.width;
    texture.height = format.height;
    texture.depth = format.depth;
    texture.layers = format.arrayLayers;
    texture.mipmaps = format.mipmaps;
    texture.baseMipmap = 0;
    texture.baseLayer = 0;
    texture.isResolveBuffer = format.isResolveBuffer;
    texture.isDiscardable = format.isDiscardable;
    texture.isSubsampled = format.isSubsampled;
    texture.usageFlags = format.usageBits & ~forcedUsageBits;
    texture.samples = format.samples;
    texture.allowedSharedFormats = format.shareableFormats;
    texture.hasInitialData = !data.empty();

    if (m_Driver->ApiTraitGet(ApiTrait::TextureOutputsRequireClears)) {
        // Check if a clear for this texture must be performed the first time it's used if the driver requires explicit clears after initialization.
        texture.pendingClear = !texture.hasInitialData &&
                               (format.usageBits & (Usage(TextureUsage::Storage) | Usage(TextureUsage::ColorAttachment) |
                                                    Usage(TextureUsage::DepthStencilAttachment)));
    }

    if ((format.usageBits &
         (Usage(TextureUsage::DepthStencilAttachment) | Usage(TextureUsage::DepthResolveAttachment)))) {
        texture.readAspectFlags = texture.readAspectFlags | TextureAspectBits::Depth;
        texture.barrierAspectFlags = texture.barrierAspectFlags | TextureAspectBits::Depth;
        if (FormatHasStencil(format.format)) {
            texture.barrierAspectFlags = texture.barrierAspectFlags | TextureAspectBits::Stencil;
        }
    } else {
        texture.readAspectFlags = texture.readAspectFlags | TextureAspectBits::Color;
        texture.barrierAspectFlags = texture.barrierAspectFlags | TextureAspectBits::Color;
    }

    texture.bound = false;

    // Textures are only assumed to be immutable if they have initial data and none of the other bits that indicate write usage are enabled.
    const bool textureMutableByDefault =
        texture.usageFlags & (Usage(TextureUsage::ColorAttachment) | Usage(TextureUsage::DepthStencilAttachment) |
                              Usage(TextureUsage::DepthResolveAttachment) | Usage(TextureUsage::Storage) |
                              Usage(TextureUsage::StorageAtomic));
    if (data.empty() || textureMutableByDefault) {
        TextureMakeMutable(&texture, Core::Rid());
    }

    m_TextureMemory.fetch_add(m_Driver->TextureGetAllocationSize(texture.driverId));

    const TextureId id(m_TextureOwner.MakeRid(texture));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));

    if (data.size()) {
        const bool useGeneralInCopyQueues = m_Driver->ApiTraitGet(ApiTrait::UseGeneralInCopyQueues);
        const TextureLayout dstLayout = useGeneralInCopyQueues ? TextureLayout::General : TextureLayout::CopyDstOptimal;
        for (std::uint32_t i = 0; i < format.arrayLayers; i++) {
            (void)TextureInitialize(id, i, data[i], dstLayout, immediateFlush);
        }

        if (texture.drawTracker != nullptr) {
            texture.drawTracker->usage =
                useGeneralInCopyQueues ? RenderGraph::ResourceUsage::General : RenderGraph::ResourceUsage::CopyTo;
        }
    }

    return id;
}

TextureId RenderingDevice::TextureCreateShared(const TextureView &view, TextureId withTexture) {
    Texture *srcTexture = m_TextureOwner.GetOrNull(withTexture);
    RUNIC_ERR_FAIL_NULL_V(srcTexture, TextureId());

    if (srcTexture->owner.IsValid()) { // Ahh this is a share. The RenderingDeviceDriver needs the actual owner.
        withTexture = TextureId(srcTexture->owner);
        srcTexture = m_TextureOwner.GetOrNull(srcTexture->owner);
        RUNIC_ERR_FAIL_NULL_V(srcTexture, TextureId()); // This is a bug.
    }

    // Create view.

    Texture texture = *srcTexture;
    texture.sliceTrackers = nullptr;
    texture.sharedFallback = nullptr;

    TextureView tv;
    bool createShared = true;
    bool rawReintepretation = false;
    if (view.format == DataFormat::Undefined || view.format == texture.format) {
        tv.format = texture.format;
    } else {
        RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(view.format), kDataFormatCount, TextureId());

        RUNIC_ERR_FAIL_COND_V_MSG(!Contains(texture.allowedSharedFormats, view.format), TextureId(),
                                  "Format override is not in the list of allowed shareable formats for original texture.");
        tv.format = view.format;
        createShared = m_Driver->TextureCanMakeSharedWithFormat(texture.driverId, view.format, rawReintepretation);
    }
    tv.swizzleR = view.swizzleR;
    tv.swizzleG = view.swizzleG;
    tv.swizzleB = view.swizzleB;
    tv.swizzleA = view.swizzleA;

    if (createShared) {
        texture.driverId = m_Driver->TextureCreateShared(texture.driverId, tv);
    } else {
        // The regular view will use the same format as the main texture.
        TextureView regularView = tv;
        regularView.format = srcTexture->format;
        texture.driverId = m_Driver->TextureCreateShared(texture.driverId, regularView);

        // Create the independent texture for the alias.
        TextureFormat aliasFormat = texture.GetTextureFormat();
        aliasFormat.format = tv.format;
        aliasFormat.usageBits = Usage(TextureUsage::Sampling) | Usage(TextureUsage::CanCopyTo);

        TextureCheckSharedFallback(srcTexture);
        TextureCheckSharedFallback(&texture);

        texture.sharedFallback->texture = m_Driver->TextureCreate(aliasFormat, tv);
        texture.sharedFallback->rawReinterpretation = rawReintepretation;
        m_TextureMemory.fetch_add(m_Driver->TextureGetAllocationSize(texture.sharedFallback->texture));

        RenderGraph::ResourceTracker *tracker = RenderGraph::ResourceTrackerCreate();
        tracker->textureDriverId = texture.sharedFallback->texture;
        tracker->textureSize = Math::IVec2(texture.width, texture.height);
        tracker->textureSubresources = texture.BarrierRange();
        tracker->textureUsage = aliasFormat.usageBits;
        tracker->isDiscardable = texture.isDiscardable;
        tracker->referenceCount = 1;
        texture.sharedFallback->textureTracker = tracker;
        texture.sharedFallback->revision = 0;

        if (rawReintepretation && srcTexture->sharedFallback->buffer.id == 0) {
            // For shared textures of the same size, we create the buffer on the main texture if it doesn't have it already.
            TextureCreateReinterpretBuffer(srcTexture);
        }
    }

    RUNIC_ERR_FAIL_COND_V(!texture.driverId, TextureId());

    if (texture.drawTracker != nullptr) {
        texture.drawTracker->referenceCount++;
    }

    texture.owner = withTexture;
    const TextureId id(m_TextureOwner.MakeRid(texture));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    AddDependency(id, withTexture);

    return id;
}

TextureId RenderingDevice::TextureCreateFromExtension(TextureType type, DataFormat format, TextureSamples samples,
                                                      TextureUsage usage, std::uint64_t image, std::uint64_t width,
                                                      std::uint64_t height, std::uint64_t depth, std::uint64_t layers,
                                                      std::uint64_t mipmaps) {
    // This method creates a texture object using a VkImage created by an extension, module or other external source (OpenXR uses this).

    Texture texture;
    texture.type = type;
    texture.format = format;
    texture.samples = samples;
    texture.width = static_cast<std::uint32_t>(width);
    texture.height = static_cast<std::uint32_t>(height);
    texture.depth = static_cast<std::uint32_t>(depth);
    texture.layers = static_cast<std::uint32_t>(layers);
    texture.mipmaps = static_cast<std::uint32_t>(mipmaps);
    texture.usageFlags = Raw(usage);
    texture.baseMipmap = 0;
    texture.baseLayer = 0;
    texture.allowedSharedFormats.push_back(DataFormat::R8G8B8A8Unorm);
    texture.allowedSharedFormats.push_back(DataFormat::R8G8B8A8Srgb);

    if (HasFlag(usage, TextureUsage::DepthStencilAttachment) || HasFlag(usage, TextureUsage::DepthResolveAttachment)) {
        texture.readAspectFlags = texture.readAspectFlags | TextureAspectBits::Depth;
        texture.barrierAspectFlags = texture.barrierAspectFlags | TextureAspectBits::Depth;
        /*if (format_has_stencil(p_format.format)) {
            texture.barrier_aspect_flags.set_flag(RDD::TEXTURE_ASPECT_STENCIL_BIT);
        }*/
    } else {
        texture.readAspectFlags = texture.readAspectFlags | TextureAspectBits::Color;
        texture.barrierAspectFlags = texture.barrierAspectFlags | TextureAspectBits::Color;
    }

    texture.driverId = m_Driver->TextureCreateFromExtension(
        image, type, format, static_cast<std::uint32_t>(layers),
        (texture.usageFlags &
         (Usage(TextureUsage::DepthStencilAttachment) | Usage(TextureUsage::DepthResolveAttachment))),
        static_cast<std::uint32_t>(mipmaps));
    RUNIC_ERR_FAIL_COND_V(!texture.driverId, TextureId());

    TextureMakeMutable(&texture, Core::Rid());

    const TextureId id(m_TextureOwner.MakeRid(texture));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));

    return id;
}

TextureId RenderingDevice::TextureCreateSharedFromSlice(const TextureView &view, TextureId withTexture,
                                                        std::uint32_t layer, std::uint32_t mipmap, std::uint32_t mipmaps,
                                                        TextureSliceType sliceType, std::uint32_t layers) {
    Texture *srcTexture = m_TextureOwner.GetOrNull(withTexture);
    RUNIC_ERR_FAIL_NULL_V(srcTexture, TextureId());

    if (srcTexture->owner.IsValid()) { // // Ahh this is a share. The RenderingDeviceDriver needs the actual owner.
        withTexture = TextureId(srcTexture->owner);
        srcTexture = m_TextureOwner.GetOrNull(srcTexture->owner);
        RUNIC_ERR_FAIL_NULL_V(srcTexture, TextureId()); // This is a bug.
    }

    RUNIC_ERR_FAIL_COND_V_MSG(sliceType == TextureSliceType::SliceCubemap &&
                                  (srcTexture->type != TextureType::TextureCube && srcTexture->type != TextureType::TextureCubeArray),
                              TextureId(), "Can only create a cubemap slice from a cubemap or cubemap array mipmap");

    RUNIC_ERR_FAIL_COND_V_MSG(sliceType == TextureSliceType::Slice3D && srcTexture->type != TextureType::Texture3D,
                              TextureId(), "Can only create a 3D slice from a 3D texture");

    RUNIC_ERR_FAIL_COND_V_MSG(sliceType == TextureSliceType::Slice2DArray &&
                                  (srcTexture->type != TextureType::Texture2DArray),
                              TextureId(), "Can only create an array slice from a 2D array mipmap");

    // Create view.

    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(mipmap, srcTexture->mipmaps, TextureId());
    RUNIC_ERR_FAIL_COND_V(mipmap + mipmaps > srcTexture->mipmaps, TextureId());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(layer, srcTexture->layers, TextureId());

    std::uint32_t sliceLayers = 1;
    if (layers != 0) {
        RUNIC_ERR_FAIL_COND_V_MSG(layers > 1 && sliceType != TextureSliceType::Slice2DArray, TextureId(),
                                  "layer slicing only supported for 2D arrays");
        RUNIC_ERR_FAIL_COND_V_MSG(layer + layers > srcTexture->layers, TextureId(), "layer slice is out of bounds");
        sliceLayers = layers;
    } else if (sliceType == TextureSliceType::Slice2DArray) {
        RUNIC_ERR_FAIL_COND_V_MSG(layer != 0, TextureId(), "layer must be 0 when obtaining a 2D array mipmap slice");
        sliceLayers = srcTexture->layers;
    } else if (sliceType == TextureSliceType::SliceCubemap) {
        sliceLayers = kCubeFaces;
    }

    Texture texture = *srcTexture;
    texture.sliceTrackers = nullptr;
    texture.sharedFallback = nullptr;

    ImageFormatRequiredSize(texture.format, texture.width, texture.height, texture.depth, mipmap + 1, &texture.width,
                            &texture.height);
    texture.mipmaps = mipmaps;
    texture.layers = sliceLayers;
    texture.baseMipmap = mipmap;
    texture.baseLayer = layer;

    if (sliceType == TextureSliceType::Slice2D) {
        texture.type = TextureType::Texture2D;
    } else if (sliceType == TextureSliceType::Slice3D) {
        texture.type = TextureType::Texture3D;
    }

    TextureView tv;
    bool createShared = true;
    bool rawReintepretation = false;
    if (view.format == DataFormat::Undefined || view.format == texture.format) {
        tv.format = texture.format;
    } else {
        RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(view.format), kDataFormatCount, TextureId());

        RUNIC_ERR_FAIL_COND_V_MSG(!Contains(texture.allowedSharedFormats, view.format), TextureId(),
                                  "Format override is not in the list of allowed shareable formats for original texture.");
        tv.format = view.format;
        createShared = m_Driver->TextureCanMakeSharedWithFormat(texture.driverId, view.format, rawReintepretation);
    }

    tv.swizzleR = view.swizzleR;
    tv.swizzleG = view.swizzleG;
    tv.swizzleB = view.swizzleB;
    tv.swizzleA = view.swizzleA;

    if (sliceType == TextureSliceType::SliceCubemap) {
        RUNIC_ERR_FAIL_COND_V_MSG(layer >= srcTexture->layers, TextureId(), "Specified layer is invalid for cubemap");
        RUNIC_ERR_FAIL_COND_V_MSG((layer % kCubeFaces) != 0, TextureId(), "Specified layer must be a multiple of 6.");
    }

    if (createShared) {
        texture.driverId = m_Driver->TextureCreateSharedFromSlice(srcTexture->driverId, tv, sliceType, layer, sliceLayers,
                                                                  mipmap, mipmaps);
    } else {
        // The regular view will use the same format as the main texture.
        TextureView regularView = tv;
        regularView.format = srcTexture->format;
        texture.driverId = m_Driver->TextureCreateSharedFromSlice(srcTexture->driverId, regularView, sliceType, layer,
                                                                  sliceLayers, mipmap, mipmaps);

        // Create the independent texture for the slice.
        TextureSubresourceRange sliceRange = texture.BarrierRange();
        sliceRange.baseMipmap = 0;
        sliceRange.baseLayer = 0;

        TextureFormat sliceFormat = texture.GetTextureFormat();
        sliceFormat.width = std::max(texture.width >> mipmap, 1U);
        sliceFormat.height = std::max(texture.height >> mipmap, 1U);
        sliceFormat.depth = std::max(texture.depth >> mipmap, 1U);
        sliceFormat.format = tv.format;
        sliceFormat.usageBits = Usage(TextureUsage::Sampling) | Usage(TextureUsage::CanCopyTo);

        TextureCheckSharedFallback(srcTexture);
        TextureCheckSharedFallback(&texture);

        texture.sharedFallback->texture = m_Driver->TextureCreate(sliceFormat, tv);
        texture.sharedFallback->rawReinterpretation = rawReintepretation;
        m_TextureMemory.fetch_add(m_Driver->TextureGetAllocationSize(texture.sharedFallback->texture));

        RenderGraph::ResourceTracker *tracker = RenderGraph::ResourceTrackerCreate();
        tracker->textureDriverId = texture.sharedFallback->texture;
        tracker->textureSize = Math::IVec2(texture.width, texture.height);
        tracker->textureSubresources = sliceRange;
        tracker->textureUsage = sliceFormat.usageBits;
        tracker->isDiscardable = sliceFormat.isDiscardable;
        tracker->referenceCount = 1;
        texture.sharedFallback->textureTracker = tracker;
        texture.sharedFallback->revision = 0;

        if (rawReintepretation && srcTexture->sharedFallback->buffer.id == 0) {
            // For shared texture slices, we create the buffer on the slice if the source texture has no reinterpretation buffer.
            TextureCreateReinterpretBuffer(&texture);
        }
    }

    RUNIC_ERR_FAIL_COND_V(!texture.driverId, TextureId());

    const Math::Rect2i sliceRect(static_cast<int>(mipmap), static_cast<int>(layer), static_cast<int>(mipmaps),
                                 static_cast<int>(sliceLayers));
    texture.owner = withTexture;
    texture.sliceType = sliceType;
    texture.sliceRect = sliceRect;

    // If parent is mutable, make slice mutable by default.
    if (srcTexture->drawTracker != nullptr) {
        texture.drawTracker = nullptr;
        TextureMakeMutable(&texture, Core::Rid());
    }

    const TextureId id(m_TextureOwner.MakeRid(texture));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    AddDependency(id, withTexture);

    return id;
}

namespace {

inline void CopyRegion(const std::uint8_t *__restrict src, std::uint8_t *__restrict dst, std::uint32_t srcX,
                       std::uint32_t srcY, std::uint32_t srcW, std::uint32_t srcH, std::uint32_t srcFullW,
                       std::uint32_t dstPitch, std::uint32_t unitSize) {
    std::uint32_t srcOffset = (srcY * srcFullW + srcX) * unitSize;
    std::uint32_t dstOffset = 0;
    for (std::uint32_t y = srcH; y > 0; y--) {
        const std::uint8_t *__restrict srcRow = src + srcOffset;
        std::uint8_t *__restrict dstRow = dst + dstOffset;
        std::memcpy(dstRow, srcRow, std::size_t(srcW) * unitSize);
        srcOffset += srcFullW * unitSize;
        dstOffset += dstPitch;
    }
}

inline void CopyRegionBlockOrRegular(const std::uint8_t *readPtr, std::uint8_t *writePtr, std::uint32_t x,
                                     std::uint32_t y, std::uint32_t width, std::uint32_t regionW,
                                     std::uint32_t regionH, std::uint32_t blockW, std::uint32_t blockH,
                                     std::uint32_t dstPitch, std::uint32_t pixelSize, std::uint32_t blockSize) {
    if (blockW != 1 || blockH != 1) {
        // Block format.
        const std::uint32_t xb = x / blockW;
        const std::uint32_t yb = y / blockH;
        const std::uint32_t wb = width / blockW;
        const std::uint32_t regionWb = regionW / blockW;
        const std::uint32_t regionHb = regionH / blockH;
        CopyRegion(readPtr, writePtr, xb, yb, regionWb, regionHb, wb, dstPitch, blockSize);
    } else {
        // Regular format.
        CopyRegion(readPtr, writePtr, x, y, regionW, regionH, width, dstPitch, pixelSize);
    }
}

std::uint32_t GreatestCommonDenominator(std::uint32_t a, std::uint32_t b) {
    // Euclidean algorithm.
    std::uint32_t t;
    while (b != 0) {
        t = b;
        b = a % b;
        a = t;
    }

    return a;
}

std::uint32_t LeastCommonMultiple(std::uint32_t a, std::uint32_t b) {
    if (a == 0 || b == 0) {
        return 0;
    }

    return (a / GreatestCommonDenominator(a, b)) * b;
}

// The aspect a copy of the texture reads or writes: depth for a depth texture, else color.
TextureAspect ReadAspect(TextureAspectBits readAspectFlags) {
    return HasFlag(readAspectFlags, TextureAspectBits::Depth) ? TextureAspect::Depth : TextureAspect::Color;
}

} // namespace

std::uint32_t RenderingDevice::TextureLayerCount(Texture *texture) const {
    switch (texture->type) {
    case TextureType::TextureCube:
    case TextureType::TextureCubeArray:
        return texture->layers * kCubeFaces;
    default:
        return texture->layers;
    }
}

std::uint32_t RenderingDevice::TextureAlignment(Texture *texture) const {
    std::uint32_t alignment = FormatBlockByteSize(texture->format);
    if (alignment == 1) {
        alignment = FormatPixelSize(texture->format);
    }

    return LeastCommonMultiple(alignment,
                               static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::TextureTransferAlignment)));
}

Core::Result<void> RenderingDevice::TextureInitialize(Core::Rid textureId, std::uint32_t layer,
                                                      const std::vector<std::uint8_t> &data, TextureLayout dstLayout,
                                                      bool immediateFlush) {
    Texture *texture = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(texture, ErrInvalidParameter());

    if (texture->owner != Core::Rid()) {
        textureId = texture->owner;
        texture = m_TextureOwner.GetOrNull(texture->owner);
        RUNIC_ERR_FAIL_NULL_V(texture, ErrBug()); // This is a bug.
    }

    const std::uint32_t layerCount = TextureLayerCount(texture);
    RUNIC_ERR_FAIL_COND_V(layer >= layerCount, ErrInvalidParameter());

    std::uint32_t width, height;
    std::uint32_t tightMipSize = ImageFormatRequiredSize(texture->format, texture->width, texture->height,
                                                         texture->depth, texture->mipmaps, &width, &height);
    const std::uint32_t requiredSize = tightMipSize;
    const std::uint32_t requiredAlign = TextureAlignment(texture);

    RUNIC_ERR_FAIL_COND_V_MSG(requiredSize != (std::uint32_t)data.size(), ErrInvalidParameter(),
                              "Required size for texture update (" + std::to_string(requiredSize) +
                                  ") does not match data supplied size (" + std::to_string(data.size()) + ").");

    std::uint32_t blockW, blockH;
    FormatBlockDimensions(texture->format, blockW, blockH);

    const std::uint32_t pixelSize = FormatPixelSize(texture->format);
    const std::uint32_t blockSize = FormatBlockByteSize(texture->format);

    // The algorithm operates on two passes, one to figure out the total size the staging buffer will require to allocate and another one where the copy is actually performed.
    std::uint32_t stagingWorkerOffset = 0;
    std::uint32_t stagingLocalOffset = 0;
    TransferWorker *transferWorker = nullptr;
    const std::uint8_t *readPtr = data.data();
    std::uint8_t *writePtr = nullptr;
    for (std::uint32_t pass = 0; pass < kTextureInitializePasses; pass++) {
        const bool copyPass = (pass == kTextureInitializeCopyPass);
        if (copyPass) {
            transferWorker = AcquireTransferWorker(stagingLocalOffset, requiredAlign, stagingWorkerOffset);
            texture->transferWorkerIndex = static_cast<std::int32_t>(transferWorker->index);

            {
                std::lock_guard lock(transferWorker->operationsMutex);
                texture->transferWorkerOperation = ++transferWorker->operationsCounter;
            }

            stagingLocalOffset = 0;

            writePtr = m_Driver->BufferMap(transferWorker->stagingBuffer);
            RUNIC_ERR_FAIL_NULL_V(writePtr, ErrCantCreate());

            if (m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers) &&
                m_Driver->ApiTraitGet(ApiTrait::TexturesRequireLayoutTransitions)) {
                // Transition the texture to the optimal layout.
                TextureBarrier tb;
                tb.texture = texture->driverId;
                tb.dstAccess = BarrierAccess::CopyWrite;
                tb.prevLayout = TextureLayout::Undefined;
                tb.nextLayout = dstLayout;
                tb.subresources.aspect = texture->barrierAspectFlags;
                tb.subresources.mipmapCount = texture->mipmaps;
                tb.subresources.baseLayer = layer;
                tb.subresources.layerCount = 1;
                m_Driver->CommandPipelineBarrier(transferWorker->commandBuffer, PipelineStages::BottomOfPipe,
                                                 PipelineStages::Copy, {}, {}, SpanOfOne(tb),
                                                 {});
            }
        }

        std::uint32_t mipmapOffset = 0;
        std::uint32_t logicWidth = texture->width;
        std::uint32_t logicHeight = texture->height;
        for (std::uint32_t mmI = 0; mmI < texture->mipmaps; mmI++) {
            std::uint32_t depth = 0;
            const std::uint32_t imageTotal = ImageFormatRequiredSize(texture->format, texture->width, texture->height,
                                                                     texture->depth, mmI + 1, &width, &height, &depth);

            const std::uint8_t *readPtrMipmap = readPtr + mipmapOffset;
            tightMipSize = imageTotal - mipmapOffset;

            for (std::uint32_t z = 0; z < depth; z++) {
                if (requiredAlign > 0) {
                    const std::uint32_t alignOffset = stagingLocalOffset % requiredAlign;
                    if (alignOffset != 0) {
                        stagingLocalOffset += requiredAlign - alignOffset;
                    }
                }

                std::uint32_t pitch = FormatPixelsShifted(texture->format, width * pixelSize * blockW);
                const std::uint32_t pitchStep =
                    static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::TextureDataRowPitchStep));
                pitch = Stepify(pitch, pitchStep);
                const std::uint32_t toAllocate = FormatPixelsShifted(texture->format, pitch * height);

                if (copyPass) {
                    const std::uint8_t *readPtrMipmapLayer = readPtrMipmap + (tightMipSize / depth) * z;
                    const std::uint64_t stagingBufferOffset = stagingWorkerOffset + stagingLocalOffset;
                    std::uint8_t *writePtrMipmapLayer = writePtr + stagingBufferOffset;
                    CopyRegionBlockOrRegular(readPtrMipmapLayer, writePtrMipmapLayer, 0, 0, width, width, height, blockW,
                                             blockH, pitch, pixelSize, blockSize);

                    BufferTextureCopyRegion copyRegion;
                    copyRegion.bufferOffset = stagingBufferOffset;
                    copyRegion.rowPitch = pitch;
                    copyRegion.textureSubresource.aspect = ReadAspect(texture->readAspectFlags);
                    copyRegion.textureSubresource.mipmap = mmI;
                    copyRegion.textureSubresource.layer = layer;
                    copyRegion.textureOffset = Math::IVec3(0, 0, z);
                    copyRegion.textureRegionSize = Math::IVec3(logicWidth, logicHeight, kFlatRegionDepth);
                    m_Driver->CommandCopyBufferToTexture(transferWorker->commandBuffer, transferWorker->stagingBuffer,
                                                         texture->driverId, dstLayout,
                                                         SpanOfOne(copyRegion));
                }

                stagingLocalOffset += toAllocate;
            }

            mipmapOffset = imageTotal;
            logicWidth = std::max(1u, logicWidth >> 1);
            logicHeight = std::max(1u, logicHeight >> 1);
        }

        if (copyPass) {
            m_Driver->BufferUnmap(transferWorker->stagingBuffer);

            // If the texture does not have a tracker, it means it must be transitioned to the sampling state.
            if (texture->drawTracker == nullptr && m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers) &&
                m_Driver->ApiTraitGet(ApiTrait::TexturesRequireLayoutTransitions)) {
                TextureBarrier tb;
                tb.texture = texture->driverId;
                tb.srcAccess = BarrierAccess::CopyWrite;
                tb.prevLayout = dstLayout;
                tb.nextLayout = TextureLayout::ShaderReadOnlyOptimal;
                tb.subresources.aspect = texture->barrierAspectFlags;
                tb.subresources.mipmapCount = texture->mipmaps;
                tb.subresources.baseLayer = layer;
                tb.subresources.layerCount = 1;
                transferWorker->textureBarriers.push_back(tb);
            }

            if (immediateFlush) {
                EndTransferWorker(transferWorker);
                SubmitTransferWorker(transferWorker);
                WaitForTransferWorker(transferWorker);
            }

            ReleaseTransferWorker(transferWorker);
        }
    }

    return {};
}

Core::Result<void> RenderingDevice::TextureUpdate(TextureId textureId, std::uint32_t layer,
                                                  const std::vector<std::uint8_t> &data) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, ErrInvalidParameter(),
                              "Updating textures is forbidden during creation of a draw list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, ErrInvalidParameter(),
                              "Updating textures is forbidden during creation of a compute list.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, ErrInvalidParameter(),
                              "Updating textures is forbidden during creation of a raytracing list.");

    Texture *texture = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(texture, ErrInvalidParameter());

    if (texture->owner != Core::Rid()) {
        textureId = TextureId(texture->owner);
        texture = m_TextureOwner.GetOrNull(texture->owner);
        RUNIC_ERR_FAIL_NULL_V(texture, ErrBug()); // This is a bug.
    }

    RUNIC_ERR_FAIL_COND_V_MSG(texture->bound, ErrCantAcquireResource(),
                              "Texture can't be updated while a draw list that uses it as part of a framebuffer is "
                              "being created. Ensure the draw list is finalized (and that the color/depth texture using "
                              "it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to update this texture.");

    RUNIC_ERR_FAIL_COND_V_MSG(!(texture->usageFlags & Usage(TextureUsage::CanUpdate)), ErrInvalidParameter(),
                              "Texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_UPDATE_BIT` to be set to be "
                              "updatable.");

    const std::uint32_t layerCount = TextureLayerCount(texture);
    RUNIC_ERR_FAIL_COND_V(layer >= layerCount, ErrInvalidParameter());

    std::uint32_t width, height;
    std::uint32_t tightMipSize = ImageFormatRequiredSize(texture->format, texture->width, texture->height,
                                                         texture->depth, texture->mipmaps, &width, &height);
    const std::uint32_t requiredSize = tightMipSize;
    const std::uint32_t requiredAlign = TextureAlignment(texture);

    RUNIC_ERR_FAIL_COND_V_MSG(requiredSize != (std::uint32_t)data.size(), ErrInvalidParameter(),
                              "Required size for texture update (" + std::to_string(requiredSize) +
                                  ") does not match data supplied size (" + std::to_string(data.size()) + ").");

    // Clear the texture if the driver requires it during its first use.
    TextureCheckPendingClear(textureId, texture);

    CheckTransferWorkerTexture(texture);

    std::uint32_t blockW, blockH;
    FormatBlockDimensions(texture->format, blockW, blockH);

    const std::uint32_t pixelSize = FormatPixelSize(texture->format);
    const std::uint32_t blockSize = FormatBlockByteSize(texture->format);

    const std::uint32_t regionSize = m_TextureUploadRegionSizePx;

    const std::uint8_t *readPtr = data.data();

    thread_local std::vector<RenderGraph::RecordedBufferToTextureCopy> commandBufferToTextureCopiesVector;
    commandBufferToTextureCopiesVector.clear();

    // Indicate the texture will get modified for the shared texture fallback.
    TextureUpdateSharedFallback(textureId, texture, true);

    std::uint32_t mipmapOffset = 0;

    std::uint32_t logicWidth = texture->width;
    std::uint32_t logicHeight = texture->height;

    for (std::uint32_t mmI = 0; mmI < texture->mipmaps; mmI++) {
        std::uint32_t depth = 0;
        const std::uint32_t imageTotal = ImageFormatRequiredSize(texture->format, texture->width, texture->height,
                                                                 texture->depth, mmI + 1, &width, &height, &depth);

        const std::uint8_t *readPtrMipmap = readPtr + mipmapOffset;
        tightMipSize = imageTotal - mipmapOffset;

        for (std::uint32_t z = 0; z < depth; z++) {
            const std::uint8_t *readPtrMipmapLayer = readPtrMipmap + (tightMipSize / depth) * z;
            for (std::uint32_t y = 0; y < height; y += regionSize) {
                for (std::uint32_t x = 0; x < width; x += regionSize) {
                    const std::uint32_t regionW = std::min(regionSize, width - x);
                    const std::uint32_t regionH = std::min(regionSize, height - y);

                    const std::uint32_t regionLogicW = std::min(regionSize, logicWidth - x);
                    const std::uint32_t regionLogicH = std::min(regionSize, logicHeight - y);

                    std::uint32_t regionPitch = FormatPixelsShifted(texture->format, regionW * pixelSize * blockW);
                    const std::uint32_t pitchStep =
                        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::TextureDataRowPitchStep));
                    regionPitch = Stepify(regionPitch, pitchStep);
                    const std::uint32_t toAllocate = regionPitch * regionH;
                    std::uint32_t allocOffset = 0, allocSize = 0;
                    StagingRequiredAction requiredAction;
                    const Core::Result<void> err =
                        StagingBufferAllocate(m_UploadStagingBuffers, toAllocate, requiredAlign, allocOffset, allocSize,
                                              requiredAction, kCannotSegment);
                    RUNIC_ERR_FAIL_COND_V(!err, ErrCantCreate());

                    if (!commandBufferToTextureCopiesVector.empty() &&
                        requiredAction == StagingRequiredAction::FlushAndStallAll) {
                        if (TextureMakeMutable(texture, textureId)) {
                            // The texture must be mutable to be used as a copy destination.
                            m_DrawGraph.AddSynchronization();
                        }

                        // If the staging buffer requires flushing everything, we submit the command early and clear the current vector.
                        m_DrawGraph.AddTextureUpdate(texture->driverId, texture->drawTracker,
                                                     commandBufferToTextureCopiesVector);
                        commandBufferToTextureCopiesVector.clear();
                    }

                    StagingBufferExecuteRequiredAction(m_UploadStagingBuffers, requiredAction);

                    std::uint8_t *writePtr =
                        m_UploadStagingBuffers.blocks[m_UploadStagingBuffers.current].dataPtr + allocOffset;

                    RUNIC_ERR_FAIL_COND_V(regionW % blockW, ErrBug());
                    RUNIC_ERR_FAIL_COND_V(regionH % blockH, ErrBug());

                    CopyRegionBlockOrRegular(readPtrMipmapLayer, writePtr, x, y, width, regionW, regionH, blockW, blockH,
                                             regionPitch, pixelSize, blockSize);

                    BufferTextureCopyRegion copyRegion;
                    copyRegion.bufferOffset = allocOffset;
                    copyRegion.rowPitch = regionPitch;
                    copyRegion.textureSubresource.aspect = ReadAspect(texture->readAspectFlags);
                    copyRegion.textureSubresource.mipmap = mmI;
                    copyRegion.textureSubresource.layer = layer;
                    copyRegion.textureOffset = Math::IVec3(x, y, z);
                    copyRegion.textureRegionSize = Math::IVec3(regionLogicW, regionLogicH, kFlatRegionDepth);

                    RenderGraph::RecordedBufferToTextureCopy bufferToTextureCopy;
                    bufferToTextureCopy.fromBuffer = m_UploadStagingBuffers.blocks[m_UploadStagingBuffers.current].driverId;
                    bufferToTextureCopy.region = copyRegion;
                    commandBufferToTextureCopiesVector.push_back(bufferToTextureCopy);

                    m_UploadStagingBuffers.blocks[m_UploadStagingBuffers.current].fillAmount = allocOffset + allocSize;
                }
            }
        }

        mipmapOffset = imageTotal;
        logicWidth = std::max(1u, logicWidth >> 1);
        logicHeight = std::max(1u, logicHeight >> 1);
    }

    if (TextureMakeMutable(texture, textureId)) {
        // The texture must be mutable to be used as a copy destination.
        m_DrawGraph.AddSynchronization();
    }

    m_DrawGraph.AddTextureUpdate(texture->driverId, texture->drawTracker, commandBufferToTextureCopiesVector);

    return {};
}

void RenderingDevice::TextureCheckSharedFallback(Texture *texture) {
    if (texture->sharedFallback == nullptr) {
        texture->sharedFallback = new Texture::SharedFallback;
    }
}

void RenderingDevice::TextureUpdateSharedFallback(Core::Rid textureRid, Texture *texture, bool forWriting) {
    if (texture->sharedFallback == nullptr) {
        // This texture does not use any of the shared texture fallbacks.
        return;
    }

    if (texture->owner.IsValid()) {
        Texture *ownerTexture = m_TextureOwner.GetOrNull(texture->owner);
        RUNIC_ERR_FAIL_NULL(ownerTexture);
        if (forWriting) {
            // Only the main texture is used for writing when using the shared fallback.
            ownerTexture->sharedFallback->revision++;
        } else if (texture->sharedFallback->revision != ownerTexture->sharedFallback->revision) {
            // Copy the contents of the main texture into the shared texture fallback slice. Update the revision.
            TextureCopyShared(texture->owner, ownerTexture, textureRid, texture);
            texture->sharedFallback->revision = ownerTexture->sharedFallback->revision;
        }
    } else if (forWriting) {
        // Increment the revision of the texture so shared texture fallback slices must be updated.
        texture->sharedFallback->revision++;
    }
}

void RenderingDevice::TextureFreeSharedFallback(Texture *texture) {
    if (texture->sharedFallback != nullptr) {
        if (texture->sharedFallback->textureTracker != nullptr) {
            RenderGraph::ResourceTrackerFree(texture->sharedFallback->textureTracker);
        }

        if (texture->sharedFallback->bufferTracker != nullptr) {
            RenderGraph::ResourceTrackerFree(texture->sharedFallback->bufferTracker);
        }

        if (texture->sharedFallback->texture.id != 0) {
            m_TextureMemory.fetch_sub(m_Driver->TextureGetAllocationSize(texture->sharedFallback->texture));
            m_Driver->TextureFree(texture->sharedFallback->texture);
        }

        if (texture->sharedFallback->buffer.id != 0) {
            m_BufferMemory.fetch_sub(m_Driver->BufferGetAllocationSize(texture->sharedFallback->buffer));
            m_Driver->BufferFree(texture->sharedFallback->buffer);
        }

        delete texture->sharedFallback;
        texture->sharedFallback = nullptr;
    }
}

void RenderingDevice::TextureCopyShared(Core::Rid srcTextureRid, Texture *srcTexture, Core::Rid dstTextureRid,
                                        Texture *dstTexture) {
    // The only type of copying allowed is from the main texture to the slice texture, as slice textures are not allowed to be used for writing when using this fallback.
    RUNIC_ASSERT(srcTexture != nullptr);
    RUNIC_ASSERT(dstTexture != nullptr);
    RUNIC_ASSERT(srcTexture->owner.IsNull());
    RUNIC_ASSERT(dstTexture->owner == srcTextureRid);

    const bool srcMadeMutable = TextureMakeMutable(srcTexture, srcTextureRid);
    const bool dstMadeMutable = TextureMakeMutable(dstTexture, dstTextureRid);
    if (srcMadeMutable || dstMadeMutable) {
        m_DrawGraph.AddSynchronization();
    }

    if (dstTexture->sharedFallback->rawReinterpretation) {
        // If one of the textures is a main texture and they have a reinterpret buffer, we prefer using that as it's guaranteed to be big enough to hold
        // anything and it's how the shared textures that don't use slices are created.
        const bool srcHasBuffer = srcTexture->sharedFallback->buffer.id != 0;
        const bool dstHasBuffer = dstTexture->sharedFallback->buffer.id != 0;
        bool fromSrc = srcTexture->owner.IsNull() && srcHasBuffer;
        bool fromDst = dstTexture->owner.IsNull() && dstHasBuffer;
        if (!fromSrc && !fromDst) {
            // If neither texture passed the condition, we just pick whichever texture has a reinterpretation buffer.
            fromSrc = srcHasBuffer;
            fromDst = dstHasBuffer;
        }

        // Pick the buffer and tracker to use from the right texture.
        DriverBufferId sharedBuffer;
        RenderGraph::ResourceTracker *sharedBufferTracker = nullptr;
        if (fromSrc) {
            sharedBuffer = srcTexture->sharedFallback->buffer;
            sharedBufferTracker = srcTexture->sharedFallback->bufferTracker;
        } else if (fromDst) {
            sharedBuffer = dstTexture->sharedFallback->buffer;
            sharedBufferTracker = dstTexture->sharedFallback->bufferTracker;
        } else {
            RUNIC_ASSERT_MSG(false, "This path should not be reachable.");
        }

        // Copying each mipmap from main texture to a buffer and then to the slice texture.
        thread_local std::vector<BufferTextureCopyRegion> getDataVector;
        thread_local std::vector<RenderGraph::RecordedBufferToTextureCopy> updateVector;
        getDataVector.clear();
        updateVector.clear();

        std::uint32_t bufferSize = 0;
        const std::uint32_t transferAlignment =
            static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::TextureTransferAlignment));

        for (std::uint32_t i = 0; i < dstTexture->layers; i++) {
            for (std::uint32_t j = 0; j < dstTexture->mipmaps; j++) {
                // FIXME: When using reinterpretation buffers, the only texture aspect supported is color. Depth or stencil contents won't get copied.
                TextureSubresource textureSubresource;
                textureSubresource.aspect = TextureAspect::Color;
                textureSubresource.layer = i;
                textureSubresource.mipmap = j;

                TextureCopyableLayout copyableLayout;
                m_Driver->TextureGetCopyableLayout(dstTexture->sharedFallback->texture, textureSubresource,
                                                   &copyableLayout);

                const std::uint32_t mipmap = dstTexture->baseMipmap + j;

                BufferTextureCopyRegion getDataRegion;
                getDataRegion.bufferOffset = Stepify(bufferSize, transferAlignment);
                getDataRegion.rowPitch = copyableLayout.rowPitch;
                getDataRegion.textureSubresource.aspect = TextureAspect::Color;
                getDataRegion.textureSubresource.layer = dstTexture->baseLayer + i;
                getDataRegion.textureSubresource.mipmap = mipmap;
                getDataRegion.textureRegionSize.x = static_cast<int>(std::max(1U, srcTexture->width >> mipmap));
                getDataRegion.textureRegionSize.y = static_cast<int>(std::max(1U, srcTexture->height >> mipmap));
                getDataRegion.textureRegionSize.z = static_cast<int>(std::max(1U, srcTexture->depth >> mipmap));
                getDataVector.push_back(getDataRegion);

                RenderGraph::RecordedBufferToTextureCopy updateCopy;
                updateCopy.fromBuffer = sharedBuffer;
                updateCopy.region.bufferOffset = getDataRegion.bufferOffset;
                updateCopy.region.rowPitch = getDataRegion.rowPitch;
                updateCopy.region.textureSubresource.aspect = TextureAspect::Color;
                updateCopy.region.textureSubresource.layer = textureSubresource.layer;
                updateCopy.region.textureSubresource.mipmap = textureSubresource.mipmap;
                updateCopy.region.textureRegionSize.x = getDataRegion.textureRegionSize.x;
                updateCopy.region.textureRegionSize.y = getDataRegion.textureRegionSize.y;
                updateCopy.region.textureRegionSize.z = getDataRegion.textureRegionSize.z;
                updateVector.push_back(updateCopy);

                bufferSize = static_cast<std::uint32_t>(getDataRegion.bufferOffset + copyableLayout.size);
            }
        }

        RUNIC_ASSERT(bufferSize <= m_Driver->BufferGetAllocationSize(sharedBuffer));

        m_DrawGraph.AddTextureGetData(srcTexture->driverId, srcTexture->drawTracker, sharedBuffer, getDataVector,
                                      sharedBufferTracker);
        m_DrawGraph.AddTextureUpdate(dstTexture->sharedFallback->texture, dstTexture->sharedFallback->textureTracker,
                                     updateVector,
                                     SpanOfOne(sharedBufferTracker));
    } else {
        // Raw reinterpretation is not required. Use a regular texture copy.
        TextureCopyRegion copyRegion;
        copyRegion.srcSubresources.aspect = srcTexture->readAspectFlags;
        copyRegion.srcSubresources.baseLayer = dstTexture->baseLayer;
        copyRegion.srcSubresources.layerCount = dstTexture->layers;
        copyRegion.dstSubresources.aspect = dstTexture->readAspectFlags;
        copyRegion.dstSubresources.baseLayer = 0;
        copyRegion.dstSubresources.layerCount = copyRegion.srcSubresources.layerCount;

        // Copying each mipmap from main texture to to the slice texture.
        thread_local std::vector<TextureCopyRegion> regionVector;
        regionVector.clear();
        for (std::uint32_t i = 0; i < dstTexture->mipmaps; i++) {
            const std::uint32_t mipmap = dstTexture->baseMipmap + i;
            copyRegion.srcSubresources.mipmap = mipmap;
            copyRegion.dstSubresources.mipmap = i;
            copyRegion.size.x = static_cast<int>(std::max(1U, srcTexture->width >> mipmap));
            copyRegion.size.y = static_cast<int>(std::max(1U, srcTexture->height >> mipmap));
            copyRegion.size.z = static_cast<int>(std::max(1U, srcTexture->depth >> mipmap));
            regionVector.push_back(copyRegion);
        }

        m_DrawGraph.AddTextureCopy(srcTexture->driverId, srcTexture->drawTracker, dstTexture->sharedFallback->texture,
                                   dstTexture->sharedFallback->textureTracker, regionVector);
    }
}

void RenderingDevice::TextureCreateReinterpretBuffer(Texture *texture) {
    const std::uint64_t rowPitchStep = m_Driver->ApiTraitGet(ApiTrait::TextureDataRowPitchStep);
    const std::uint64_t transferAlignment = m_Driver->ApiTraitGet(ApiTrait::TextureTransferAlignment);
    const std::uint32_t pixelBytes = FormatPixelSize(texture->format);
    const std::uint32_t rowPitch =
        static_cast<std::uint32_t>(Stepify<std::uint64_t>(texture->width * pixelBytes, rowPitchStep));
    const std::uint64_t bufferSize = Stepify<std::uint64_t>(
        std::uint64_t(pixelBytes * rowPitch * texture->height * texture->depth), transferAlignment);
    texture->sharedFallback->buffer =
        m_Driver->BufferCreate(bufferSize, DriverBufferUsage::TransferFrom | DriverBufferUsage::TransferTo,
                               MemoryAllocationType::Gpu, m_FramesDrawn);
    m_BufferMemory.fetch_add(m_Driver->BufferGetAllocationSize(texture->sharedFallback->buffer));

    RenderGraph::ResourceTracker *tracker = RenderGraph::ResourceTrackerCreate();
    tracker->bufferDriverId = texture->sharedFallback->buffer;
    texture->sharedFallback->bufferTracker = tracker;
}

std::uint32_t RenderingDevice::TextureVrsMethodToUsageBits() const {
    switch (m_VrsMethod) {
    case VrsMethod::FragmentShadingRate:
        return kTextureUsageVrsFragmentShadingRateBit;
    case VrsMethod::FragmentDensityMap:
        return kTextureUsageVrsFragmentDensityMapBit;
    case VrsMethod::RasterizationRateMap:
        // Rasterization rate map is not a real texture and it's readonly from shaders.
        // Its usage is managed by the Metal rendering driver, so it doesn't need any usage bits.
        return 0;
    default:
        return 0;
    }
}

void RenderingDevice::TextureEnsureShareableFormat(Core::Rid textureId, const DataFormat &shareableFormat) {
    Texture *texture = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL(texture);
    if (!Contains(texture->allowedSharedFormats, shareableFormat)) {
        texture->allowedSharedFormats.push_back(shareableFormat);
    }
}

void RenderingDevice::TextureCheckPendingClear(Core::Rid textureRid, Texture *texture) {
    RUNIC_ASSERT(texture != nullptr);

    if (!texture->pendingClear) {
        return;
    }

    bool clear = true;
    texture->pendingClear = false;

    if (texture->owner.IsValid()) {
        // Check the owner texture instead if it exists.
        textureRid = texture->owner;
        texture = m_TextureOwner.GetOrNull(textureRid);
        clear = texture->pendingClear;
    }

    if (texture != nullptr && clear) {
        if (texture->usageFlags & Usage(TextureUsage::DepthStencilAttachment)) {
            TextureClearDepthStencil(textureRid, texture, kClearDepth, kClearStencil, 0, texture->mipmaps, 0,
                                     texture->layers);
        } else {
            TextureClearColor(textureRid, texture, ClearColor(), 0, texture->mipmaps, 0, texture->layers);
        }
        texture->pendingClear = false;
    }
}

void RenderingDevice::TextureClearColor(Core::Rid textureRid, Texture *texture, const ClearColor &color,
                                        std::uint32_t baseMipmap, std::uint32_t mipmaps, std::uint32_t baseLayer,
                                        std::uint32_t layers) {
    CheckTransferWorkerTexture(texture);

    TextureSubresourceRange range;
    range.aspect = TextureAspectBits::Color;
    range.baseMipmap = texture->baseMipmap + baseMipmap;
    range.mipmapCount = mipmaps;
    range.baseLayer = texture->baseLayer + baseLayer;
    range.layerCount = layers;

    // Indicate the texture will get modified for the shared texture fallback.
    TextureUpdateSharedFallback(textureRid, texture, true);

    if (TextureMakeMutable(texture, textureRid)) {
        // The texture must be mutable to be used as a clear destination.
        m_DrawGraph.AddSynchronization();
    }

    m_DrawGraph.AddTextureClearColor(texture->driverId, texture->drawTracker, color, range);
}

void RenderingDevice::TextureClearDepthStencil(Core::Rid textureRid, Texture *texture, float depth,
                                               std::uint8_t stencil, std::uint32_t baseMipmap, std::uint32_t mipmaps,
                                               std::uint32_t baseLayer, std::uint32_t layers) {
    CheckTransferWorkerTexture(texture);

    TextureSubresourceRange range;
    if (FormatHasDepth(texture->format)) {
        range.aspect = range.aspect | TextureAspectBits::Depth;
    }
    if (FormatHasStencil(texture->format)) {
        range.aspect = range.aspect | TextureAspectBits::Stencil;
    }
    range.baseMipmap = texture->baseMipmap + baseMipmap;
    range.mipmapCount = mipmaps;
    range.baseLayer = texture->baseLayer + baseLayer;
    range.layerCount = layers;

    // Indicate the texture will get modified for the shared texture fallback.
    TextureUpdateSharedFallback(textureRid, texture, true);

    if (TextureMakeMutable(texture, textureRid)) {
        // The texture must be mutable to be used as a clear destination.
        m_DrawGraph.AddSynchronization();
    }

    m_DrawGraph.AddTextureClearDepthStencil(texture->driverId, texture->drawTracker, depth, stencil, range);
}

std::vector<std::uint8_t> RenderingDevice::TextureGetData(TextureId textureId, std::uint32_t layer) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(std::vector<std::uint8_t>());

    Texture *tex = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(tex, std::vector<std::uint8_t>());

    RUNIC_ERR_FAIL_COND_V_MSG(tex->bound, std::vector<std::uint8_t>(),
                              "Texture can't be retrieved while a draw list that uses it as part of a framebuffer is "
                              "being created. Ensure the draw list is finalized (and that the color/depth texture using "
                              "it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to retrieve this texture.");
    RUNIC_ERR_FAIL_COND_V_MSG(!(tex->usageFlags & Usage(TextureUsage::CanCopyFrom)), std::vector<std::uint8_t>(),
                              "Texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT` to be set to be "
                              "retrieved.");

    RUNIC_ERR_FAIL_COND_V(layer >= tex->layers, std::vector<std::uint8_t>());

    // Clear the texture if the driver requires it during its first use.
    TextureCheckPendingClear(textureId, tex);

    CheckTransferWorkerTexture(tex);

    if (tex->usageFlags & Usage(TextureUsage::CpuRead)) {
        return m_Driver->TextureGetData(tex->driverId, layer);
    } else {
        const TextureAspect aspect = ReadAspect(tex->readAspectFlags);
        const std::uint32_t mipAlignment =
            static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::TextureTransferAlignment));
        std::uint32_t bufferSize = 0;

        thread_local std::vector<TextureCopyableLayout> mipLayouts;
        thread_local std::vector<BufferTextureCopyRegion> copyRegions;
        mipLayouts.resize(tex->mipmaps);
        copyRegions.resize(tex->mipmaps);

        for (std::uint32_t i = 0; i < tex->mipmaps; i++) {
            TextureSubresource subres;
            subres.aspect = aspect;
            subres.layer = layer;
            subres.mipmap = i;

            TextureCopyableLayout &mipLayout = mipLayouts[i];
            m_Driver->TextureGetCopyableLayout(tex->driverId, subres, &mipLayout);

            const std::uint32_t mipOffset = Stepify(bufferSize, mipAlignment);
            bufferSize = static_cast<std::uint32_t>(mipOffset + mipLayout.size);

            BufferTextureCopyRegion &copyRegion = copyRegions[i];
            copyRegion.bufferOffset = mipOffset;
            copyRegion.rowPitch = mipLayout.rowPitch;
            copyRegion.textureSubresource.aspect = aspect;
            copyRegion.textureSubresource.mipmap = i;
            copyRegion.textureSubresource.layer = layer;
            copyRegion.textureRegionSize.x = static_cast<int>(std::max(1u, tex->width >> i));
            copyRegion.textureRegionSize.y = static_cast<int>(std::max(1u, tex->height >> i));
            copyRegion.textureRegionSize.z = static_cast<int>(std::max(1u, tex->depth >> i));
        }

        const DriverBufferId tmpBuffer =
            m_Driver->BufferCreate(bufferSize, DriverBufferUsage::TransferTo, MemoryAllocationType::Cpu, m_FramesDrawn);
        RUNIC_ERR_FAIL_COND_V(!tmpBuffer, std::vector<std::uint8_t>());

        if (TextureMakeMutable(tex, textureId)) {
            // The texture must be mutable to be used as a copy source due to layout transitions.
            m_DrawGraph.AddSynchronization();
        }

        m_DrawGraph.AddTextureGetData(tex->driverId, tex->drawTracker, tmpBuffer, copyRegions);

        // Flush everything so memory can be safely mapped.
        FlushAndStallForAllFrames();

        const std::uint8_t *readPtr = m_Driver->BufferMap(tmpBuffer);
        RUNIC_ERR_FAIL_NULL_V(readPtr, std::vector<std::uint8_t>());

        std::uint32_t blockW = 0;
        std::uint32_t blockH = 0;
        FormatBlockDimensions(tex->format, blockW, blockH);

        std::vector<std::uint8_t> bufferData;
        const std::uint32_t tightBufferSize =
            ImageFormatRequiredSize(tex->format, tex->width, tex->height, tex->depth, tex->mipmaps);
        bufferData.resize(tightBufferSize);

        std::uint8_t *writePtr = bufferData.data();

        for (std::uint32_t i = 0; i < tex->mipmaps; i++) {
            std::uint32_t width = 0, height = 0, depth = 0;

            const std::uint32_t tightMipSize = ImageFormatRequiredSize(
                tex->format, std::max(1u, tex->width >> i), std::max(1u, tex->height >> i),
                std::max(1u, tex->depth >> i), 1, &width, &height, &depth);

            const std::uint32_t rowCount = (height / blockH) * depth;
            const std::uint32_t tightRowPitch = tightMipSize / rowCount;

            const std::uint8_t *rp = readPtr + copyRegions[i].bufferOffset;
            const std::uint32_t rowPitch = static_cast<std::uint32_t>(mipLayouts[i].rowPitch);

            if (tightRowPitch == rowPitch) {
                // Same row pitch, we can copy directly.
                std::memcpy(writePtr, rp, tightMipSize);
                writePtr += tightMipSize;
            } else {
                // Copy row-by-row to erase padding.
                for (std::uint32_t j = 0; j < rowCount; j++) {
                    std::memcpy(writePtr, rp, tightRowPitch);
                    rp += rowPitch;
                    writePtr += tightRowPitch;
                }
            }
        }

        m_Driver->BufferUnmap(tmpBuffer);
        m_Driver->BufferFree(tmpBuffer);

        return bufferData;
    }
}

Core::Result<void> RenderingDevice::TextureGetDataAsync(TextureId textureId, std::uint32_t layer,
                                                        const DataCallback &callback) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    Texture *tex = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(tex, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(tex->bound, ErrInvalidParameter(),
                              "Texture can't be retrieved while a draw list that uses it as part of a framebuffer is "
                              "being created. Ensure the draw list is finalized (and that the color/depth texture using "
                              "it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to retrieve this texture.");
    RUNIC_ERR_FAIL_COND_V_MSG(!(tex->usageFlags & Usage(TextureUsage::CanCopyFrom)), ErrInvalidParameter(),
                              "Texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT` to be set to be "
                              "retrieved.");
    RUNIC_ERR_FAIL_COND_V(layer >= tex->layers, ErrInvalidParameter());

    // Clear the texture if the driver requires it during its first use.
    TextureCheckPendingClear(textureId, tex);

    CheckTransferWorkerTexture(tex);

    if (TextureMakeMutable(tex, textureId)) {
        // The texture must be mutable to be used as a copy source due to layout transitions.
        m_DrawGraph.AddSynchronization();
    }

    TextureGetDataRequest getDataRequest;
    getDataRequest.callback = callback;
    getDataRequest.frameLocalIndex =
        static_cast<std::uint32_t>(m_Frames[m_Frame].downloadBufferTextureCopyRegions.size());
    getDataRequest.width = tex->width;
    getDataRequest.height = tex->height;
    getDataRequest.depth = tex->depth;
    getDataRequest.format = tex->format;
    getDataRequest.mipmaps = tex->mipmaps;

    std::uint32_t blockW, blockH;
    FormatBlockDimensions(tex->format, blockW, blockH);

    std::uint32_t w, h, d;
    const std::uint32_t pixelSize = FormatPixelSize(tex->format);
    const std::uint32_t requiredAlign =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::TextureTransferAlignment));
    const std::uint32_t pitchStep =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::TextureDataRowPitchStep));
    const std::uint32_t regionSize = m_TextureDownloadRegionSizePx;
    std::uint32_t logicW = tex->width;
    std::uint32_t logicH = tex->height;
    std::uint32_t mipmapOffset = 0;
    std::uint32_t blockWriteOffset;
    std::uint32_t blockWriteAmount;
    StagingRequiredAction requiredAction;
    for (std::uint32_t i = 0; i < tex->mipmaps; i++) {
        const std::uint32_t imageTotal =
            ImageFormatRequiredSize(tex->format, tex->width, tex->height, tex->depth, i + 1, &w, &h, &d);
        const std::uint32_t tightMipSize = imageTotal - mipmapOffset;
        for (std::uint32_t z = 0; z < d; z++) {
            for (std::uint32_t y = 0; y < h; y += regionSize) {
                for (std::uint32_t x = 0; x < w; x += regionSize) {
                    const std::uint32_t regionW = std::min(regionSize, w - x);
                    const std::uint32_t regionH = std::min(regionSize, h - y);
                    RUNIC_ERR_FAIL_COND_V(regionW % blockW, ErrBug());
                    RUNIC_ERR_FAIL_COND_V(regionH % blockH, ErrBug());

                    const std::uint32_t regionLogicW = std::min(regionSize, logicW - x);
                    const std::uint32_t regionLogicH = std::min(regionSize, logicH - y);
                    std::uint32_t regionPitch = FormatPixelsShifted(tex->format, regionW * pixelSize * blockW);
                    regionPitch = Stepify(regionPitch, pitchStep);

                    const std::uint32_t toAllocate = regionPitch * regionH;
                    const Core::Result<void> err =
                        StagingBufferAllocate(m_DownloadStagingBuffers, toAllocate, requiredAlign, blockWriteOffset,
                                              blockWriteAmount, requiredAction, kCannotSegment);
                    RUNIC_ERR_FAIL_COND_V(!err, ErrCantCreate());

                    const bool flushFrames = (getDataRequest.frameLocalCount > 0) &&
                                             requiredAction == StagingRequiredAction::FlushAndStallAll;
                    if (flushFrames) {
                        for (std::uint32_t j = 0; j < getDataRequest.frameLocalCount; j++) {
                            const std::uint32_t localIndex = getDataRequest.frameLocalIndex + j;
                            m_DrawGraph.AddTextureGetData(
                                tex->driverId, tex->drawTracker,
                                m_Frames[m_Frame].downloadTextureStagingBuffers[localIndex],
                                SpanOfOne(m_Frames[m_Frame].downloadBufferTextureCopyRegions[localIndex]));
                        }
                    }

                    StagingBufferExecuteRequiredAction(m_DownloadStagingBuffers, requiredAction);

                    if (flushFrames) {
                        getDataRequest.frameLocalCount = 0;
                        getDataRequest.frameLocalIndex =
                            static_cast<std::uint32_t>(m_Frames[m_Frame].downloadBufferTextureCopyRegions.size());
                    }

                    BufferTextureCopyRegion copyRegion;
                    copyRegion.bufferOffset = blockWriteOffset;
                    copyRegion.rowPitch = regionPitch;
                    copyRegion.textureSubresource.aspect = ReadAspect(tex->readAspectFlags);
                    copyRegion.textureSubresource.mipmap = i;
                    copyRegion.textureSubresource.layer = layer;
                    copyRegion.textureOffset = Math::IVec3(x, y, z);
                    copyRegion.textureRegionSize = Math::IVec3(regionLogicW, regionLogicH, kFlatRegionDepth);
                    m_Frames[m_Frame].downloadTextureStagingBuffers.push_back(
                        m_DownloadStagingBuffers.blocks[m_DownloadStagingBuffers.current].driverId);
                    m_Frames[m_Frame].downloadBufferTextureCopyRegions.push_back(copyRegion);
                    m_Frames[m_Frame].downloadTextureMipmapOffsets.push_back(mipmapOffset + (tightMipSize / d) * z);
                    getDataRequest.frameLocalCount++;

                    m_DownloadStagingBuffers.blocks[m_DownloadStagingBuffers.current].fillAmount =
                        blockWriteOffset + blockWriteAmount;
                }
            }
        }

        mipmapOffset = imageTotal;
        logicW = std::max(1u, logicW >> 1);
        logicH = std::max(1u, logicH >> 1);
    }

    if (getDataRequest.frameLocalCount > 0) {
        for (std::uint32_t i = 0; i < getDataRequest.frameLocalCount; i++) {
            const std::uint32_t localIndex = getDataRequest.frameLocalIndex + i;
            m_DrawGraph.AddTextureGetData(tex->driverId, tex->drawTracker,
                                          m_Frames[m_Frame].downloadTextureStagingBuffers[localIndex],
                                          SpanOfOne(m_Frames[m_Frame].downloadBufferTextureCopyRegions[localIndex]));
        }

        m_Frames[m_Frame].downloadTextureGetDataRequests.push_back(getDataRequest);
    }

    return {};
}

bool RenderingDevice::TextureIsShared(TextureId textureId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(false);

    Texture *tex = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(tex, false);
    return tex->owner.IsValid();
}

bool RenderingDevice::TextureIsValid(TextureId textureId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(false);

    return m_TextureOwner.Owns(textureId);
}

TextureSamples RenderingDevice::TextureGetNearestSupportedSamples(const TextureFormat &format) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(TextureSamples::Samples1);

    return m_Driver->TextureGetNearestSupportedSamples(format);
}

TextureFormat RenderingDevice::TextureGetFormat(TextureId textureId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(TextureFormat());

    Texture *tex = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(tex, TextureFormat());

    TextureFormat tf;

    tf.format = tex->format;
    tf.width = tex->width;
    tf.height = tex->height;
    tf.depth = tex->depth;
    tf.arrayLayers = tex->layers;
    tf.mipmaps = tex->mipmaps;
    tf.textureType = tex->type;
    tf.samples = tex->samples;
    tf.usageBits = tex->usageFlags;
    tf.shareableFormats = tex->allowedSharedFormats;
    tf.isResolveBuffer = tex->isResolveBuffer;
    tf.isDiscardable = tex->isDiscardable;

    return tf;
}

Math::IVec2 RenderingDevice::TextureSize(TextureId textureId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(Math::IVec2(0));

    Texture *tex = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(tex, Math::IVec2(0));
    return Math::IVec2(tex->width, tex->height);
}

std::uint64_t RenderingDevice::TextureGetNativeHandle(TextureId textureId) {
    return GetDriverResource(DriverResource::Texture, textureId);
}

Core::Result<void> RenderingDevice::TextureCopy(TextureId fromTexture, TextureId toTexture, const Math::Vec3 &from,
                                                const Math::Vec3 &to, const Math::Vec3 &size, std::uint32_t srcMipmap,
                                                std::uint32_t dstMipmap, std::uint32_t srcLayer,
                                                std::uint32_t dstLayer) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    Texture *srcTex = m_TextureOwner.GetOrNull(fromTexture);
    RUNIC_ERR_FAIL_NULL_V(srcTex, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->bound, ErrInvalidParameter(),
                              "Source texture can't be copied while a draw list that uses it as part of a framebuffer "
                              "is being created. Ensure the draw list is finalized (and that the color/depth texture "
                              "using it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to copy this texture.");
    RUNIC_ERR_FAIL_COND_V_MSG(!(srcTex->usageFlags & Usage(TextureUsage::CanCopyFrom)), ErrInvalidParameter(),
                              "Source texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT` to be set "
                              "to be retrieved.");

    RUNIC_ERR_FAIL_COND_V(size.x == 0, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(size.y == 0, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(size.z == 0, ErrInvalidParameter());

    std::uint32_t srcWidth, srcHeight, srcDepth;
    ImageFormatRequiredSize(srcTex->format, srcTex->width, srcTex->height, srcTex->depth, srcMipmap + 1, &srcWidth,
                            &srcHeight, &srcDepth);

    RUNIC_ERR_FAIL_COND_V(from.x < 0 || from.x + size.x > srcWidth, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(from.y < 0 || from.y + size.y > srcHeight, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(from.z < 0 || from.z + size.z > srcDepth, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(srcMipmap >= srcTex->mipmaps, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(srcLayer >= srcTex->layers, ErrInvalidParameter());

    Texture *dstTex = m_TextureOwner.GetOrNull(toTexture);
    RUNIC_ERR_FAIL_NULL_V(dstTex, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(dstTex->bound, ErrInvalidParameter(),
                              "Destination texture can't be copied while a draw list that uses it as part of a "
                              "framebuffer is being created. Ensure the draw list is finalized (and that the "
                              "color/depth texture using it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to "
                              "copy this texture.");
    RUNIC_ERR_FAIL_COND_V_MSG(!(dstTex->usageFlags & Usage(TextureUsage::CanCopyTo)), ErrInvalidParameter(),
                              "Destination texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_COPY_TO_BIT` to be "
                              "set to be retrieved.");

    std::uint32_t dstWidth, dstHeight, dstDepth;
    ImageFormatRequiredSize(dstTex->format, dstTex->width, dstTex->height, dstTex->depth, dstMipmap + 1, &dstWidth,
                            &dstHeight, &dstDepth);

    RUNIC_ERR_FAIL_COND_V(to.x < 0 || to.x + size.x > dstWidth, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(to.y < 0 || to.y + size.y > dstHeight, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(to.z < 0 || to.z + size.z > dstDepth, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(dstMipmap >= dstTex->mipmaps, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(dstLayer >= dstTex->layers, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->readAspectFlags != dstTex->readAspectFlags, ErrInvalidParameter(),
                              "Source and destination texture must be of the same type (color or depth).");

    // Clear the textures if the driver requires it during its first use.
    TextureCheckPendingClear(fromTexture, srcTex);
    TextureCheckPendingClear(toTexture, dstTex);

    CheckTransferWorkerTexture(srcTex);
    CheckTransferWorkerTexture(dstTex);

    TextureCopyRegion copyRegion;
    copyRegion.srcSubresources.aspect = srcTex->readAspectFlags;
    copyRegion.srcSubresources.mipmap = srcMipmap;
    copyRegion.srcSubresources.baseLayer = srcLayer;
    copyRegion.srcSubresources.layerCount = 1;
    copyRegion.srcOffset = Math::IVec3(from);

    copyRegion.dstSubresources.aspect = dstTex->readAspectFlags;
    copyRegion.dstSubresources.mipmap = dstMipmap;
    copyRegion.dstSubresources.baseLayer = dstLayer;
    copyRegion.dstSubresources.layerCount = 1;
    copyRegion.dstOffset = Math::IVec3(to);

    copyRegion.size = Math::IVec3(size);

    // Indicate the texture will get modified for the shared texture fallback.
    TextureUpdateSharedFallback(toTexture, dstTex, true);

    // The textures must be mutable to be used in the copy operation.
    const bool srcMadeMutable = TextureMakeMutable(srcTex, fromTexture);
    const bool dstMadeMutable = TextureMakeMutable(dstTex, toTexture);
    if (srcMadeMutable || dstMadeMutable) {
        m_DrawGraph.AddSynchronization();
    }

    m_DrawGraph.AddTextureCopy(srcTex->driverId, srcTex->drawTracker, dstTex->driverId, dstTex->drawTracker,
                               SpanOfOne(copyRegion));

    return {};
}

Core::Result<void> RenderingDevice::TextureResolveMultisample(TextureId fromTexture, TextureId toTexture) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    Texture *srcTex = m_TextureOwner.GetOrNull(fromTexture);
    RUNIC_ERR_FAIL_NULL_V(srcTex, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->bound, ErrInvalidParameter(),
                              "Source texture can't be copied while a draw list that uses it as part of a framebuffer "
                              "is being created. Ensure the draw list is finalized (and that the color/depth texture "
                              "using it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to copy this texture.");
    RUNIC_ERR_FAIL_COND_V_MSG(!(srcTex->usageFlags & Usage(TextureUsage::CanCopyFrom)), ErrInvalidParameter(),
                              "Source texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT` to be set "
                              "to be retrieved.");

    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->type != TextureType::Texture2D, ErrInvalidParameter(),
                              "Source texture must be 2D (or a slice of a 3D/Cube texture)");
    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->samples == TextureSamples::Samples1, ErrInvalidParameter(),
                              "Source texture must be multisampled.");

    Texture *dstTex = m_TextureOwner.GetOrNull(toTexture);
    RUNIC_ERR_FAIL_NULL_V(dstTex, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(dstTex->bound, ErrInvalidParameter(),
                              "Destination texture can't be copied while a draw list that uses it as part of a "
                              "framebuffer is being created. Ensure the draw list is finalized (and that the "
                              "color/depth texture using it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to "
                              "copy this texture.");
    RUNIC_ERR_FAIL_COND_V_MSG(!(dstTex->usageFlags & Usage(TextureUsage::CanCopyTo)), ErrInvalidParameter(),
                              "Destination texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_COPY_TO_BIT` to be "
                              "set to be retrieved.");

    RUNIC_ERR_FAIL_COND_V_MSG(dstTex->type != TextureType::Texture2D, ErrInvalidParameter(),
                              "Destination texture must be 2D (or a slice of a 3D/Cube texture).");
    RUNIC_ERR_FAIL_COND_V_MSG(dstTex->samples != TextureSamples::Samples1, ErrInvalidParameter(),
                              "Destination texture must not be multisampled.");

    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->format != dstTex->format, ErrInvalidParameter(),
                              "Source and Destination textures must be the same format.");
    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->width != dstTex->width && srcTex->height != dstTex->height &&
                                  srcTex->depth != dstTex->depth,
                              ErrInvalidParameter(), "Source and Destination textures must have the same dimensions.");

    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->readAspectFlags != dstTex->readAspectFlags, ErrInvalidParameter(),
                              "Source and destination texture must be of the same type (color or depth).");

    // Indicate the texture will get modified for the shared texture fallback.
    TextureUpdateSharedFallback(toTexture, dstTex, true);

    // Clear the textures if the driver requires it during its first use.
    TextureCheckPendingClear(fromTexture, srcTex);
    TextureCheckPendingClear(toTexture, dstTex);

    CheckTransferWorkerTexture(srcTex);
    CheckTransferWorkerTexture(dstTex);

    // The textures must be mutable to be used in the resolve operation.
    const bool srcMadeMutable = TextureMakeMutable(srcTex, fromTexture);
    const bool dstMadeMutable = TextureMakeMutable(dstTex, toTexture);
    if (srcMadeMutable || dstMadeMutable) {
        m_DrawGraph.AddSynchronization();
    }

    m_DrawGraph.AddTextureResolve(srcTex->driverId, srcTex->drawTracker, dstTex->driverId, dstTex->drawTracker,
                                  srcTex->baseLayer, srcTex->baseMipmap, dstTex->baseLayer, dstTex->baseMipmap);

    return {};
}

void RenderingDevice::TextureSetDiscardable(TextureId textureId, bool discardable) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    Texture *texture = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL(texture);

    texture->isDiscardable = discardable;

    if (texture->drawTracker != nullptr) {
        texture->drawTracker->isDiscardable = discardable;
    }

    if (texture->sharedFallback != nullptr && texture->sharedFallback->textureTracker != nullptr) {
        texture->sharedFallback->textureTracker->isDiscardable = discardable;
    }
}

bool RenderingDevice::TextureIsDiscardable(TextureId textureId) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(false);

    Texture *texture = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(texture, false);

    return texture->isDiscardable;
}

Core::Result<void> RenderingDevice::TextureClear(TextureId textureId, const ClearColor &color,
                                                 std::uint32_t baseMipmap, std::uint32_t mipmaps,
                                                 std::uint32_t baseLayer, std::uint32_t layers) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    Texture *srcTex = m_TextureOwner.GetOrNull(textureId);
    RUNIC_ERR_FAIL_NULL_V(srcTex, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(srcTex->bound, ErrInvalidParameter(),
                              "Source texture can't be cleared while a draw list that uses it as part of a framebuffer "
                              "is being created. Ensure the draw list is finalized (and that the color/depth texture "
                              "using it is not set to `RenderingDevice.FINAL_ACTION_CONTINUE`) to clear this texture.");

    RUNIC_ERR_FAIL_COND_V(layers == 0, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(mipmaps == 0, ErrInvalidParameter());

    RUNIC_ERR_FAIL_COND_V_MSG(!(srcTex->usageFlags & Usage(TextureUsage::CanCopyTo)), ErrInvalidParameter(),
                              "Source texture requires the `RenderingDevice.TEXTURE_USAGE_CAN_COPY_TO_BIT` to be set "
                              "to be cleared.");

    RUNIC_ERR_FAIL_COND_V(baseMipmap + mipmaps > srcTex->mipmaps, ErrInvalidParameter());
    RUNIC_ERR_FAIL_COND_V(baseLayer + layers > srcTex->layers, ErrInvalidParameter());

    // Clear the texture if the driver requires it during its first use.
    TextureCheckPendingClear(textureId, srcTex);

    TextureClearColor(textureId, srcTex, color, baseMipmap, mipmaps, baseLayer, layers);

    return {};
}

bool RenderingDevice::TextureIsFormatSupportedForUsage(DataFormat format, TextureUsage usage) const {
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(format), kDataFormatCount, false);

    const bool cpuReadable = HasFlag(usage, TextureUsage::CpuRead);
    const TextureUsage supported = m_Driver->TextureGetUsagesSupportedByFormat(format, cpuReadable);
    const bool anyUnsupported = ((static_cast<std::int64_t>(Raw(supported))) | (static_cast<std::int64_t>(Raw(usage)))) !=
                                (static_cast<std::int64_t>(Raw(supported)));
    return !anyUnsupported;
}

/*********************/
/**** FRAMEBUFFER ****/
/*********************/

namespace {

// An attachment no pass has used yet.
constexpr std::int32_t kNoPass = -1;
// The texel sizes Godot asks of each VRS method (clamped to what the GPU supports).
constexpr int kFragmentShadingRateTexelSize = 16;
constexpr int kFragmentDensityMapTexelSize = 32;
constexpr int kRasterizationRateMapTexelSize = 16;
// An empty framebuffer's render pass has one subpass and no attachments.
constexpr std::size_t kEmptyFramebufferSubpasses = 1;
// A vertex array allows as many instances as wanted until an instanced attribute limits it.
constexpr std::uint32_t kUnlimitedInstances = 0xFFFFFFFF;
// The index that restarts a strip, by index format.
constexpr std::uint16_t kRestartIndex16 = 0xFFFF;
constexpr std::uint32_t kRestartIndex32 = 0xFFFFFFFF;
// The maximum index of an index buffer created without data: any index passes the validation.
constexpr std::uint32_t kUnvalidatedMaxIndex = 0xFFFFFFFF;

// Godot's Vector2i::clamp: CLAMP on each component (the lower bound wins when the bounds cross).
Math::IVec2 ClampComponents(const Math::IVec2 &value, const Math::IVec2 &min, const Math::IVec2 &max) {
    return Math::IVec2(value.x < min.x ? min.x : (value.x > max.x ? max.x : value.x),
                       value.y < min.y ? min.y : (value.y > max.y ? max.y : value.y));
}

// Godot's Vector2i::operator<.
bool LessComponents(const Math::IVec2 &a, const Math::IVec2 &b) {
    return (a.x == b.x) ? (a.y < b.y) : (a.x < b.x);
}

// Godot's hash_murmur3_one_32 and hash_fmix32 (core/templates/hashfuncs.h), from Core.
using Core::HashFmix32;
using Core::HashMurmur3One32;

} // namespace

bool RenderingDevice::FramebufferFormatKey::operator<(const FramebufferFormatKey &key) const {
    if (vrsTexelSize != key.vrsTexelSize) {
        return LessComponents(vrsTexelSize, key.vrsTexelSize);
    }

    if (vrsAttachment != key.vrsAttachment) {
        return vrsAttachment < key.vrsAttachment;
    }

    if (vrsMethod != key.vrsMethod) {
        return vrsMethod < key.vrsMethod;
    }

    if (viewCount != key.viewCount) {
        return viewCount < key.viewCount;
    }

    const std::uint32_t passSize = static_cast<std::uint32_t>(passes.size());
    const std::uint32_t keyPassSize = static_cast<std::uint32_t>(key.passes.size());
    if (passSize != keyPassSize) {
        return passSize < keyPassSize;
    }
    const FramebufferPass *passPtr = passes.data();
    const FramebufferPass *keyPassPtr = key.passes.data();

    for (std::uint32_t i = 0; i < passSize; i++) {
        { // Compare color attachments.
            const std::uint32_t attachmentSize = static_cast<std::uint32_t>(passPtr[i].colorAttachments.size());
            const std::uint32_t keyAttachmentSize = static_cast<std::uint32_t>(keyPassPtr[i].colorAttachments.size());
            if (attachmentSize != keyAttachmentSize) {
                return attachmentSize < keyAttachmentSize;
            }
            const std::int32_t *passAttachmentPtr = passPtr[i].colorAttachments.data();
            const std::int32_t *keyPassAttachmentPtr = keyPassPtr[i].colorAttachments.data();

            for (std::uint32_t j = 0; j < attachmentSize; j++) {
                if (passAttachmentPtr[j] != keyPassAttachmentPtr[j]) {
                    return passAttachmentPtr[j] < keyPassAttachmentPtr[j];
                }
            }
        }
        { // Compare input attachments.
            const std::uint32_t attachmentSize = static_cast<std::uint32_t>(passPtr[i].inputAttachments.size());
            const std::uint32_t keyAttachmentSize = static_cast<std::uint32_t>(keyPassPtr[i].inputAttachments.size());
            if (attachmentSize != keyAttachmentSize) {
                return attachmentSize < keyAttachmentSize;
            }
            const std::int32_t *passAttachmentPtr = passPtr[i].inputAttachments.data();
            const std::int32_t *keyPassAttachmentPtr = keyPassPtr[i].inputAttachments.data();

            for (std::uint32_t j = 0; j < attachmentSize; j++) {
                if (passAttachmentPtr[j] != keyPassAttachmentPtr[j]) {
                    return passAttachmentPtr[j] < keyPassAttachmentPtr[j];
                }
            }
        }
        { // Compare resolve attachments.
            const std::uint32_t attachmentSize = static_cast<std::uint32_t>(passPtr[i].resolveAttachments.size());
            const std::uint32_t keyAttachmentSize =
                static_cast<std::uint32_t>(keyPassPtr[i].resolveAttachments.size());
            if (attachmentSize != keyAttachmentSize) {
                return attachmentSize < keyAttachmentSize;
            }
            const std::int32_t *passAttachmentPtr = passPtr[i].resolveAttachments.data();
            const std::int32_t *keyPassAttachmentPtr = keyPassPtr[i].resolveAttachments.data();

            for (std::uint32_t j = 0; j < attachmentSize; j++) {
                if (passAttachmentPtr[j] != keyPassAttachmentPtr[j]) {
                    return passAttachmentPtr[j] < keyPassAttachmentPtr[j];
                }
            }
        }
        { // Compare preserve attachments.
            const std::uint32_t attachmentSize = static_cast<std::uint32_t>(passPtr[i].preserveAttachments.size());
            const std::uint32_t keyAttachmentSize =
                static_cast<std::uint32_t>(keyPassPtr[i].preserveAttachments.size());
            if (attachmentSize != keyAttachmentSize) {
                return attachmentSize < keyAttachmentSize;
            }
            const std::int32_t *passAttachmentPtr = passPtr[i].preserveAttachments.data();
            const std::int32_t *keyPassAttachmentPtr = keyPassPtr[i].preserveAttachments.data();

            for (std::uint32_t j = 0; j < attachmentSize; j++) {
                if (passAttachmentPtr[j] != keyPassAttachmentPtr[j]) {
                    return passAttachmentPtr[j] < keyPassAttachmentPtr[j];
                }
            }
        }
        if (passPtr[i].depthAttachment != keyPassPtr[i].depthAttachment) {
            return passPtr[i].depthAttachment < keyPassPtr[i].depthAttachment;
        }
    }

    const int as = static_cast<int>(attachments.size());
    const int bs = static_cast<int>(key.attachments.size());
    if (as != bs) {
        return as < bs;
    }

    const AttachmentFormat *afA = attachments.data();
    const AttachmentFormat *afB = key.attachments.data();
    for (int i = 0; i < as; i++) {
        const AttachmentFormat &a = afA[i];
        const AttachmentFormat &b = afB[i];
        if (a.format != b.format) {
            return a.format < b.format;
        }
        if (a.samples != b.samples) {
            return a.samples < b.samples;
        }
        if (a.usageFlags != b.usageFlags) {
            return a.usageFlags < b.usageFlags;
        }
    }

    return false; // Equal.
}

DriverRenderPassId RenderingDevice::RenderPassCreate(DeviceDriver *driver, const std::vector<AttachmentFormat> &attachments,
                                                     const std::vector<FramebufferPass> &passes,
                                                     std::span<const AttachmentLoadOp> loadOps,
                                                     std::span<const AttachmentStoreOp> storeOps, std::uint32_t viewCount,
                                                     VrsMethod vrsMethod, std::int32_t vrsAttachment,
                                                     Math::IVec2 vrsTexelSize, std::vector<TextureSamples> *samples) {
    // NOTE:
    // Before the refactor to RenderingDevice-RenderingDeviceDriver, there was commented out code to
    // specify dependencies to external subpasses. Since it had been unused for a long timel it wasn't ported
    // to the new architecture.

    std::vector<std::int32_t> attachmentLastPass;
    attachmentLastPass.resize(attachments.size());

    if (viewCount > kSingleView) {
        const MultiviewCapabilities &capabilities = driver->GetMultiviewCapabilities();

        // This only works with multiview!
        RUNIC_ERR_FAIL_COND_V_MSG(!capabilities.isSupported, DriverRenderPassId(), "Multiview not supported");

        // Make sure we limit this to the number of views we support.
        RUNIC_ERR_FAIL_COND_V_MSG(viewCount > capabilities.maxViewCount, DriverRenderPassId(),
                                  "Hardware does not support requested number of views for Multiview render pass");
    }

    std::vector<Attachment> driverAttachments;
    std::vector<std::uint32_t> attachmentRemap;

    for (std::int32_t i = 0; i < std::ssize(attachments); i++) {
        if (attachments[i].usageFlags == kUnusedAttachmentFormat) {
            attachmentRemap.push_back(AttachmentReference::kUnused);
            continue;
        }

        RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(attachments[i].format), kDataFormatCount,
                               DriverRenderPassId());
        RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(attachments[i].samples), kTextureSamplesCount,
                               DriverRenderPassId());
        RUNIC_ERR_FAIL_COND_V_MSG(
            !(attachments[i].usageFlags &
              (Usage(TextureUsage::ColorAttachment) | Usage(TextureUsage::DepthStencilAttachment) |
               Usage(TextureUsage::DepthResolveAttachment) | Usage(TextureUsage::InputAttachment) |
               Usage(TextureUsage::VrsAttachment))),
            DriverRenderPassId(),
            "Texture format for index (" + std::to_string(i) +
                ") requires an attachment (color, depth-stencil, input or VRS) bit set.");

        Attachment description;
        description.format = attachments[i].format;
        description.samples = attachments[i].samples;

        // We can setup a framebuffer where we write to our VRS texture to set it up.
        // We make the assumption here that if our texture is actually used as our VRS attachment.
        // It is used as such for each subpass. This is fairly certain seeing the restrictions on subpasses.
        const bool isVrs = (attachments[i].usageFlags & Usage(TextureUsage::VrsAttachment)) && i == vrsAttachment;
        if (isVrs) {
            description.loadOp = AttachmentLoadOp::Load;
            description.storeOp = AttachmentStoreOp::DontCare;
            description.stencilLoadOp = AttachmentLoadOp::DontCare;
            description.stencilStoreOp = AttachmentStoreOp::DontCare;
            description.initialLayout = VrsLayoutFromMethod(vrsMethod);
            description.finalLayout = VrsLayoutFromMethod(vrsMethod);
        } else {
            if (attachments[i].usageFlags & Usage(TextureUsage::ColorAttachment)) {
                description.loadOp = loadOps[i];
                description.storeOp = storeOps[i];
                description.stencilLoadOp = AttachmentLoadOp::DontCare;
                description.stencilStoreOp = AttachmentStoreOp::DontCare;
                description.initialLayout = TextureLayout::ColorAttachmentOptimal;
                description.finalLayout = TextureLayout::ColorAttachmentOptimal;
            } else if (attachments[i].usageFlags & Usage(TextureUsage::DepthStencilAttachment)) {
                description.loadOp = loadOps[i];
                description.storeOp = storeOps[i];
                description.stencilLoadOp = loadOps[i];
                description.stencilStoreOp = storeOps[i];
                description.initialLayout = TextureLayout::DepthStencilAttachmentOptimal;
                description.finalLayout = TextureLayout::DepthStencilAttachmentOptimal;
            } else if (attachments[i].usageFlags & Usage(TextureUsage::DepthResolveAttachment)) {
                description.loadOp = loadOps[i];
                description.storeOp = storeOps[i];
                description.stencilLoadOp = loadOps[i];
                description.stencilStoreOp = storeOps[i];
                description.initialLayout = TextureLayout::DepthStencilAttachmentOptimal;
                description.finalLayout = TextureLayout::DepthStencilAttachmentOptimal;
            } else {
                description.loadOp = AttachmentLoadOp::DontCare;
                description.storeOp = AttachmentStoreOp::DontCare;
                description.stencilLoadOp = AttachmentLoadOp::DontCare;
                description.stencilStoreOp = AttachmentStoreOp::DontCare;
                description.initialLayout = TextureLayout::Undefined;
                description.finalLayout = TextureLayout::Undefined;
            }
        }

        attachmentLastPass[i] = kNoPass;
        attachmentRemap.push_back(static_cast<std::uint32_t>(driverAttachments.size()));
        driverAttachments.push_back(description);
    }

    std::vector<Subpass> subpasses;
    subpasses.resize(passes.size());
    std::vector<SubpassDependency> subpassDependencies;

    for (std::int32_t i = 0; i < std::ssize(passes); i++) {
        const FramebufferPass *pass = &passes[i];
        Subpass &subpass = subpasses[i];

        TextureSamples textureSamples = TextureSamples::Samples1;
        bool isMultisampleFirst = true;

        for (std::int32_t j = 0; j < std::ssize(pass->colorAttachments); j++) {
            const std::int32_t attachment = pass->colorAttachments[j];
            AttachmentReference reference;
            if (attachment == kAttachmentUnused) {
                reference.attachment = AttachmentReference::kUnused;
                reference.layout = TextureLayout::Undefined;
            } else {
                RUNIC_ERR_FAIL_INDEX_V_MSG(
                    attachment, attachments.size(), DriverRenderPassId(),
                    std::format("Invalid framebuffer format attachment({}), in pass ({}), color attachment ({}).",
                                attachment, i, j));
                RUNIC_ERR_FAIL_COND_V_MSG(!(attachments[attachment].usageFlags & Usage(TextureUsage::ColorAttachment)),
                                          DriverRenderPassId(),
                                          std::format("Invalid framebuffer format attachment({}), in pass ({}), it's "
                                                      "marked as depth, but it's not usable as color attachment.",
                                                      attachment, i));
                RUNIC_ERR_FAIL_COND_V_MSG(attachmentLastPass[attachment] == i, DriverRenderPassId(),
                                          std::format("Invalid framebuffer format attachment({}), in pass ({}), it "
                                                      "already was used for something else before in this pass.",
                                                      attachment, i));

                if (isMultisampleFirst) {
                    textureSamples = attachments[attachment].samples;
                    isMultisampleFirst = false;
                } else {
                    RUNIC_ERR_FAIL_COND_V_MSG(
                        textureSamples != attachments[attachment].samples, DriverRenderPassId(),
                        std::format("Invalid framebuffer format attachment({}), in pass ({}), if an attachment is "
                                    "marked as multisample, all of them should be multisample and use the same number "
                                    "of samples.",
                                    attachment, i));
                }
                reference.attachment = attachmentRemap[attachment];
                reference.layout = TextureLayout::ColorAttachmentOptimal;
                attachmentLastPass[attachment] = i;
            }
            reference.aspect = TextureAspectBits::Color;
            subpass.colorReferences.push_back(reference);
        }

        for (std::int32_t j = 0; j < std::ssize(pass->inputAttachments); j++) {
            const std::int32_t attachment = pass->inputAttachments[j];
            AttachmentReference reference;
            if (attachment == kAttachmentUnused) {
                reference.attachment = AttachmentReference::kUnused;
                reference.layout = TextureLayout::Undefined;
            } else {
                RUNIC_ERR_FAIL_INDEX_V_MSG(
                    attachment, attachments.size(), DriverRenderPassId(),
                    std::format("Invalid framebuffer format attachment({}), in pass ({}), input attachment ({}).",
                                attachment, i, j));
                RUNIC_ERR_FAIL_COND_V_MSG(
                    !(attachments[attachment].usageFlags & Usage(TextureUsage::InputAttachment)), DriverRenderPassId(),
                    std::format("Invalid framebuffer format attachment({}), in pass ({}), it isn't marked as an input "
                                "texture.",
                                attachment, i));
                RUNIC_ERR_FAIL_COND_V_MSG(attachmentLastPass[attachment] == i, DriverRenderPassId(),
                                          std::format("Invalid framebuffer format attachment({}), in pass ({}), it "
                                                      "already was used for something else before in this pass.",
                                                      attachment, i));
                reference.attachment = attachmentRemap[attachment];
                reference.layout = TextureLayout::ShaderReadOnlyOptimal;
                attachmentLastPass[attachment] = i;
            }
            reference.aspect = TextureAspectBits::Color;
            subpass.inputReferences.push_back(reference);
        }

        if (pass->resolveAttachments.size() > 0) {
            RUNIC_ERR_FAIL_COND_V_MSG(pass->resolveAttachments.size() != pass->colorAttachments.size(),
                                      DriverRenderPassId(),
                                      "The amount of resolve attachments (" +
                                          std::to_string(pass->resolveAttachments.size()) +
                                          ") must match the number of color attachments (" +
                                          std::to_string(pass->colorAttachments.size()) + ").");
            RUNIC_ERR_FAIL_COND_V_MSG(textureSamples == TextureSamples::Samples1, DriverRenderPassId(),
                                      "Resolve attachments specified, but color attachments are not multisample.");
        }
        for (std::int32_t j = 0; j < std::ssize(pass->resolveAttachments); j++) {
            const std::int32_t attachment = pass->resolveAttachments[j];
            // Godot writes the attachment's load op before it checks the attachment is used, by the attachment's own
            // index rather than its remapped one (a Godot bug kept); an unused one stops the program there, as Godot's
            // LocalVector does.
            RUNIC_CRASH_BAD_UNSIGNED_INDEX(static_cast<std::uint32_t>(attachment), driverAttachments.size());
            driverAttachments[static_cast<std::uint32_t>(attachment)].loadOp = AttachmentLoadOp::DontCare;

            AttachmentReference reference;
            if (attachment == kAttachmentUnused) {
                reference.attachment = AttachmentReference::kUnused;
                reference.layout = TextureLayout::Undefined;
            } else {
                RUNIC_ERR_FAIL_INDEX_V_MSG(
                    attachment, attachments.size(), DriverRenderPassId(),
                    std::format("Invalid framebuffer format attachment({}), in pass ({}), resolve attachment ({}).",
                                attachment, i, j));
                RUNIC_ERR_FAIL_COND_V_MSG(pass->colorAttachments[j] == kAttachmentUnused, DriverRenderPassId(),
                                          std::format("Invalid framebuffer format attachment({}), in pass ({}), "
                                                      "resolve attachment ({}), the respective color attachment is "
                                                      "marked as unused.",
                                                      attachment, i, j));
                RUNIC_ERR_FAIL_COND_V_MSG(!(attachments[attachment].usageFlags & Usage(TextureUsage::ColorAttachment)),
                                          DriverRenderPassId(),
                                          std::format("Invalid framebuffer format attachment({}), in pass ({}), "
                                                      "resolve attachment, it isn't marked as a color texture.",
                                                      attachment, i));
                RUNIC_ERR_FAIL_COND_V_MSG(attachmentLastPass[attachment] == i, DriverRenderPassId(),
                                          std::format("Invalid framebuffer format attachment({}), in pass ({}), it "
                                                      "already was used for something else before in this pass.",
                                                      attachment, i));
                const bool multisample = attachments[attachment].samples > TextureSamples::Samples1;
                RUNIC_ERR_FAIL_COND_V_MSG(multisample, DriverRenderPassId(),
                                          std::format("Invalid framebuffer format attachment({}), in pass ({}), "
                                                      "resolve attachments can't be multisample.",
                                                      attachment, i));
                reference.attachment = attachmentRemap[attachment];
                reference.layout = TextureLayout::ColorAttachmentOptimal; // TextureLayout::ShaderReadOnlyOptimal
                attachmentLastPass[attachment] = i;
            }
            reference.aspect = TextureAspectBits::Color;
            subpass.resolveReferences.push_back(reference);
        }

        if (pass->depthAttachment != kAttachmentUnused) {
            std::int32_t attachment = pass->depthAttachment;
            RUNIC_ERR_FAIL_INDEX_V_MSG(
                attachment, attachments.size(), DriverRenderPassId(),
                std::format("Invalid framebuffer depth format attachment({}), in pass ({}), depth attachment.",
                            attachment, i));
            RUNIC_ERR_FAIL_COND_V_MSG(
                !(attachments[attachment].usageFlags & Usage(TextureUsage::DepthStencilAttachment)),
                DriverRenderPassId(),
                std::format("Invalid framebuffer depth format attachment({}), in pass ({}), it's marked as depth, but "
                            "it's not a depth attachment.",
                            attachment, i));
            RUNIC_ERR_FAIL_COND_V_MSG(attachmentLastPass[attachment] == i, DriverRenderPassId(),
                                      std::format("Invalid framebuffer depth format attachment({}), in pass ({}), it "
                                                  "already was used for something else before in this pass.",
                                                  attachment, i));
            subpass.depthStencilReference.attachment = attachmentRemap[attachment];
            subpass.depthStencilReference.layout = TextureLayout::DepthStencilAttachmentOptimal;
            attachmentLastPass[attachment] = i;

            if (isMultisampleFirst) {
                textureSamples = attachments[attachment].samples;
                isMultisampleFirst = false;
            } else {
                RUNIC_ERR_FAIL_COND_V_MSG(
                    textureSamples != attachments[attachment].samples, DriverRenderPassId(),
                    std::format("Invalid framebuffer depth format attachment({}), in pass ({}), if an attachment is "
                                "marked as multisample, all of them should be multisample and use the same number of "
                                "samples including the depth.",
                                attachment, i));
            }

            if (pass->depthResolveAttachment != kAttachmentUnused) {
                attachment = pass->depthResolveAttachment;

                // As our fallbacks are handled outside of our pass, we should never be setting up a render pass with a depth resolve attachment when not supported.
                RUNIC_ERR_FAIL_COND_V_MSG(!driver->HasFeature(Feature::FramebufferDepthResolve), DriverRenderPassId(),
                                          std::format("Invalid framebuffer depth format attachment({}), in pass ({}), "
                                                      "a depth resolve attachment was supplied when driver doesn't "
                                                      "support this feature.",
                                                      attachment, i));

                RUNIC_ERR_FAIL_INDEX_V_MSG(attachment, attachments.size(), DriverRenderPassId(),
                                           std::format("Invalid framebuffer depth resolve format attachment({}), in "
                                                       "pass ({}), depth resolve attachment.",
                                                       attachment, i));
                RUNIC_ERR_FAIL_COND_V_MSG(
                    !(attachments[attachment].usageFlags & Usage(TextureUsage::DepthResolveAttachment)),
                    DriverRenderPassId(),
                    std::format("Invalid framebuffer depth resolve format attachment({}), in pass ({}), it's marked as "
                                "depth, but it's not a depth resolve attachment.",
                                attachment, i));
                RUNIC_ERR_FAIL_COND_V_MSG(attachmentLastPass[attachment] == i, DriverRenderPassId(),
                                          std::format("Invalid framebuffer depth resolve format attachment({}), in "
                                                      "pass ({}), it already was used for something else before in "
                                                      "this pass.",
                                                      attachment, i));

                subpass.depthResolveReference.attachment = attachmentRemap[attachment];
                subpass.depthResolveReference.layout = TextureLayout::DepthStencilAttachmentOptimal;
                attachmentLastPass[attachment] = i;
            }

        } else {
            subpass.depthStencilReference.attachment = AttachmentReference::kUnused;
            subpass.depthStencilReference.layout = TextureLayout::Undefined;
        }

        if (vrsMethod == VrsMethod::FragmentShadingRate && vrsAttachment >= 0) {
            const std::int32_t attachment = vrsAttachment;
            RUNIC_ERR_FAIL_INDEX_V_MSG(
                attachment, attachments.size(), DriverRenderPassId(),
                std::format("Invalid framebuffer VRS format attachment({}), in pass ({}), VRS attachment.", attachment,
                            i));
            RUNIC_ERR_FAIL_COND_V_MSG(!(attachments[attachment].usageFlags & Usage(TextureUsage::VrsAttachment)),
                                      DriverRenderPassId(),
                                      std::format("Invalid framebuffer VRS format attachment({}), in pass ({}), it's "
                                                  "marked as VRS, but it's not a VRS attachment.",
                                                  attachment, i));
            RUNIC_ERR_FAIL_COND_V_MSG(attachmentLastPass[attachment] == i, DriverRenderPassId(),
                                      std::format("Invalid framebuffer VRS attachment({}), in pass ({}), it already "
                                                  "was used for something else before in this pass.",
                                                  attachment, i));

            subpass.fragmentShadingRateReference.attachment = attachmentRemap[attachment];
            subpass.fragmentShadingRateReference.layout = TextureLayout::FragmentShadingRateAttachmentOptimal;
            subpass.fragmentShadingRateTexelSize = vrsTexelSize;

            attachmentLastPass[attachment] = i;
        }

        for (std::int32_t j = 0; j < std::ssize(pass->preserveAttachments); j++) {
            const std::int32_t attachment = pass->preserveAttachments[j];

            RUNIC_ERR_FAIL_COND_V_MSG(attachment == kAttachmentUnused, DriverRenderPassId(),
                                      std::format("Invalid framebuffer format attachment({}), in pass ({}), preserve "
                                                  "attachment ({}). Preserve attachments can't be unused.",
                                                  attachment, i, j));

            RUNIC_ERR_FAIL_INDEX_V_MSG(
                attachment, attachments.size(), DriverRenderPassId(),
                std::format("Invalid framebuffer format attachment({}), in pass ({}), preserve attachment ({}).",
                            attachment, i, j));

            if (attachmentLastPass[attachment] != i) {
                // Preserve can still be used to keep depth or color from being discarded after use.
                attachmentLastPass[attachment] = i;
                subpasses[i].preserveAttachments.push_back(static_cast<std::uint32_t>(attachment));
            }
        }

        if (samples) {
            samples->push_back(textureSamples);
        }

        if (i > 0) {
            SubpassDependency dependency;
            dependency.srcSubpass = static_cast<std::uint32_t>(i - 1);
            dependency.dstSubpass = static_cast<std::uint32_t>(i);
            dependency.srcStages = (PipelineStages::ColorAttachmentOutput | PipelineStages::EarlyFragmentTests |
                                    PipelineStages::LateFragmentTests);
            dependency.dstStages = (PipelineStages::ColorAttachmentOutput | PipelineStages::EarlyFragmentTests |
                                    PipelineStages::LateFragmentTests | PipelineStages::FragmentShader);
            dependency.srcAccess = (BarrierAccess::ColorAttachmentWrite | BarrierAccess::DepthStencilAttachmentWrite);
            dependency.dstAccess = (BarrierAccess::ColorAttachmentRead | BarrierAccess::ColorAttachmentWrite |
                                    BarrierAccess::DepthStencilAttachmentRead | BarrierAccess::InputAttachmentRead);
            subpassDependencies.push_back(dependency);
        }
    }

    // Note: We can ignore the case when the method is VrsMethod::RasterizationRateMap, as
    // the fragmentDensityMapAttachmentReference parameter is ignored by the Metal rendering driver
    AttachmentReference fragmentDensityMapAttachmentReference;
    if (vrsMethod == VrsMethod::FragmentDensityMap && vrsAttachment >= 0) {
        fragmentDensityMapAttachmentReference.attachment = static_cast<std::uint32_t>(vrsAttachment);
        fragmentDensityMapAttachmentReference.layout = TextureLayout::FragmentDensityMapAttachmentOptimal;
    }

    const DriverRenderPassId renderPass = driver->RenderPassCreate(driverAttachments, subpasses, subpassDependencies,
                                                                   viewCount, fragmentDensityMapAttachmentReference);
    RUNIC_ERR_FAIL_COND_V(!renderPass, DriverRenderPassId());

    return renderPass;
}

DriverRenderPassId RenderingDevice::RenderPassCreateFromGraph(DeviceDriver *driver,
                                                              std::span<const AttachmentLoadOp> loadOps,
                                                              std::span<const AttachmentStoreOp> storeOps,
                                                              void *userData) {
    RUNIC_ASSERT(driver != nullptr);
    RUNIC_ASSERT(userData != nullptr);

    // The graph delegates the creation of the render pass to the user according to the load and store ops that were determined as necessary after
    // resolving the dependencies between commands. This function creates a render pass for the framebuffer accordingly.
    const FramebufferFormatKey *key = static_cast<const FramebufferFormatKey *>(userData);
    return RenderPassCreate(driver, key->attachments, key->passes, loadOps, storeOps, key->viewCount, key->vrsMethod,
                            key->vrsAttachment, key->vrsTexelSize);
}

RenderGraph::ResourceUsage RenderingDevice::VrsUsageFromMethod(VrsMethod method) {
    switch (method) {
    case VrsMethod::FragmentShadingRate:
        return RenderGraph::ResourceUsage::AttachmentFragmentShadingRateRead;
    case VrsMethod::FragmentDensityMap:
        return RenderGraph::ResourceUsage::AttachmentFragmentDensityMapRead;
    case VrsMethod::RasterizationRateMap:
        return RenderGraph::ResourceUsage::AttachmentRasterizationRateMapRead;
    default:
        return RenderGraph::ResourceUsage::None;
    }
}

PipelineStages RenderingDevice::VrsStagesFromMethod(VrsMethod method) {
    switch (method) {
    case VrsMethod::FragmentShadingRate:
        return PipelineStages::FragmentShadingRateAttachment;
    case VrsMethod::FragmentDensityMap:
        return PipelineStages::FragmentDensityProcess;
    case VrsMethod::RasterizationRateMap:
        // Rasterization rate map is not a real texture and it's readonly from shaders.
        // Its usage is managed by the Metal rendering driver, so it doesn't need any pipeline stage bits.
        return PipelineStages::None;
    default:
        return PipelineStages::None;
    }
}

TextureLayout RenderingDevice::VrsLayoutFromMethod(VrsMethod method) {
    switch (method) {
    case VrsMethod::FragmentShadingRate:
        return TextureLayout::FragmentShadingRateAttachmentOptimal;
    case VrsMethod::FragmentDensityMap:
        return TextureLayout::FragmentDensityMapAttachmentOptimal;
    case VrsMethod::RasterizationRateMap:
        // Rasterization rate map is not a real texture and it's readonly from shaders.
        // Its usage is managed by the Metal rendering driver, so it doesn't need a layout.
        return TextureLayout::Undefined;
    default:
        return TextureLayout::Undefined;
    }
}

void RenderingDevice::VrsDetectMethod() {
    const FragmentShadingRateCapabilities &fsrCapabilities = m_Driver->GetFragmentShadingRateCapabilities();
    const FragmentDensityMapCapabilities &fdmCapabilities = m_Driver->GetFragmentDensityMapCapabilities();
    if (fsrCapabilities.attachmentSupported) {
        m_VrsMethod = VrsMethod::FragmentShadingRate;
    } else if (fdmCapabilities.attachmentSupported) {
        m_VrsMethod = VrsMethod::FragmentDensityMap;
    } else if (m_Driver->HasFeature(Feature::RasterizationRateMap)) {
        m_VrsMethod = VrsMethod::RasterizationRateMap;
    }

    switch (m_VrsMethod) {
    case VrsMethod::FragmentShadingRate:
        m_VrsFormat = DataFormat::R8Uint;
        m_VrsTexelSize = ClampComponents(Math::IVec2(kFragmentShadingRateTexelSize), fsrCapabilities.minTexelSize,
                                         fsrCapabilities.maxTexelSize);
        break;
    case VrsMethod::FragmentDensityMap:
        m_VrsFormat = DataFormat::R8G8Unorm;
        m_VrsTexelSize = ClampComponents(Math::IVec2(kFragmentDensityMapTexelSize), fdmCapabilities.minTexelSize,
                                         fdmCapabilities.maxTexelSize);
        break;
    case VrsMethod::RasterizationRateMap:
        // Rasterization rate map is not a real texture. It's a opaque object that contains screen space distortion metadata.
        // For the sake of consistency with other APIs, we wrap it as a texture.
        m_VrsFormat = DataFormat::R8Uint;
        m_VrsTexelSize = Math::IVec2(kRasterizationRateMapTexelSize);
        break;
    default:
        break;
    }
}

VrsMethod RenderingDevice::VrsGetMethod() const {
    return m_VrsMethod;
}

DataFormat RenderingDevice::VrsGetFormat() const {
    return m_VrsFormat;
}

Math::IVec2 RenderingDevice::VrsGetTexelSize() const {
    return m_VrsTexelSize;
}

FramebufferFormatId RenderingDevice::FramebufferFormatCreate(const std::vector<AttachmentFormat> &format,
                                                             std::uint32_t viewCount,
                                                             std::int32_t fragmentDensityMapAttachment) {
    FramebufferPass pass;
    for (std::int32_t i = 0; i < std::ssize(format); i++) {
        if (format[i].usageFlags & Usage(TextureUsage::DepthStencilAttachment)) {
            pass.depthAttachment = i;
        } else if (format[i].usageFlags & Usage(TextureUsage::DepthResolveAttachment)) {
            pass.depthResolveAttachment = i;
        } else {
            pass.colorAttachments.push_back(i);
        }
    }

    std::vector<FramebufferPass> passes;
    passes.push_back(pass);
    return FramebufferFormatCreateMultipass(format, passes, viewCount, fragmentDensityMapAttachment);
}

FramebufferFormatId RenderingDevice::FramebufferFormatCreateMultipass(const std::vector<AttachmentFormat> &attachments,
                                                                      const std::vector<FramebufferPass> &passes,
                                                                      std::uint32_t viewCount,
                                                                      std::int32_t vrsAttachment) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    FramebufferFormatKey key;
    key.attachments = attachments;
    key.passes = passes;
    key.viewCount = viewCount;
    key.vrsMethod = m_VrsMethod;
    key.vrsAttachment = vrsAttachment;
    key.vrsTexelSize = m_VrsTexelSize;

    auto e = m_FramebufferFormatCache.find(key);
    if (e != m_FramebufferFormatCache.end()) {
        // Exists, return.
        return e->second;
    }

    std::vector<TextureSamples> samples;
    std::vector<AttachmentLoadOp> loadOps;
    std::vector<AttachmentStoreOp> storeOps;
    for (std::size_t i = 0; i < attachments.size(); i++) {
        loadOps.push_back(AttachmentLoadOp::Clear);
        storeOps.push_back(AttachmentStoreOp::Store);
    }

    const DriverRenderPassId renderPass =
        RenderPassCreate(m_Driver.get(), attachments, passes, loadOps, storeOps, viewCount, m_VrsMethod, vrsAttachment,
                         m_VrsTexelSize, &samples); // Actions don't matter for this use case.
    if (!renderPass) {                              // Was likely invalid.
        return kInvalidId;
    }

    const FramebufferFormatId id =
        static_cast<FramebufferFormatId>(m_FramebufferFormatCache.size()) |
        (static_cast<FramebufferFormatId>(IdType::FramebufferFormat) << static_cast<FramebufferFormatId>(kIdBaseShift));
    e = m_FramebufferFormatCache.insert({key, id}).first;

    FramebufferFormat fbFormat;
    fbFormat.e = e;
    fbFormat.renderPass = renderPass;
    fbFormat.passSamples = samples;
    fbFormat.viewCount = viewCount;
    m_FramebufferFormats[id] = fbFormat;

    if constexpr (kPrintFramebufferFormat) {
        RUNIC_LOG_INFO("RUNIC: render device: FRAMEBUFFER FORMAT: {} ATTACHMENTS: {} PASSES: {}", id,
                       attachments.size(), passes.size());
        for (const AttachmentFormat &attachment : attachments) {
            RUNIC_LOG_INFO("RUNIC: render device: FORMAT: {} SAMPLES: {} USAGE FLAGS: {}",
                           static_cast<int>(attachment.format), static_cast<int>(attachment.samples),
                           attachment.usageFlags);
        }
    }

    return id;
}

FramebufferFormatId RenderingDevice::FramebufferFormatCreateEmpty(TextureSamples samples) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    FramebufferFormatKey key;
    key.passes.push_back(FramebufferPass());

    auto e = m_FramebufferFormatCache.find(key);
    if (e != m_FramebufferFormatCache.end()) {
        // Exists, return.
        return e->second;
    }

    std::vector<Subpass> subpass;
    subpass.resize(kEmptyFramebufferSubpasses);

    const DriverRenderPassId renderPass = m_Driver->RenderPassCreate({}, subpass, {}, kSingleView, AttachmentReference());
    RUNIC_ERR_FAIL_COND_V(!renderPass, FramebufferFormatId());

    const FramebufferFormatId id =
        static_cast<FramebufferFormatId>(m_FramebufferFormatCache.size()) |
        (static_cast<FramebufferFormatId>(IdType::FramebufferFormat) << static_cast<FramebufferFormatId>(kIdBaseShift));

    e = m_FramebufferFormatCache.insert({key, id}).first;

    FramebufferFormat fbFormat;
    fbFormat.e = e;
    fbFormat.renderPass = renderPass;
    fbFormat.passSamples.push_back(samples);
    m_FramebufferFormats[id] = fbFormat;

    if constexpr (kPrintFramebufferFormat) {
        RUNIC_LOG_INFO("RUNIC: render device: FRAMEBUFFER FORMAT: {} ATTACHMENTS: EMPTY", id);
    }

    return id;
}

TextureSamples RenderingDevice::FramebufferFormatGetTextureSamples(FramebufferFormatId format, std::uint32_t pass) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    auto e = m_FramebufferFormats.find(format);
    RUNIC_ERR_FAIL_COND_V(e == m_FramebufferFormats.end(), TextureSamples::Samples1);
    RUNIC_ERR_FAIL_COND_V(pass >= std::uint32_t(e->second.passSamples.size()), TextureSamples::Samples1);

    return e->second.passSamples[pass];
}

FramebufferId RenderingDevice::FramebufferCreateEmpty(const Math::IVec2 &size, TextureSamples samples,
                                                      FramebufferFormatId formatCheck) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    Framebuffer framebuffer;
    framebuffer.formatId = FramebufferFormatCreateEmpty(samples);
    RUNIC_ERR_FAIL_COND_V(formatCheck != kInvalidFormatId && framebuffer.formatId != formatCheck, FramebufferId());
    framebuffer.size = Math::Vec2(size);
    framebuffer.viewCount = kSingleView;

    RenderGraph::FramebufferCache *framebufferCache = RenderGraph::FramebufferCacheCreate();
    framebufferCache->width = static_cast<std::uint32_t>(size.x);
    framebufferCache->height = static_cast<std::uint32_t>(size.y);
    framebuffer.framebufferCache = framebufferCache;

    const FramebufferId id(m_FramebufferOwner.MakeRid(framebuffer));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));

    // This relies on the fact that HashMap will not change the address of an object after it's been inserted into the container.
    framebufferCache->renderPassCreationUserData =
        const_cast<FramebufferFormatKey *>(&m_FramebufferFormats[framebuffer.formatId].e->first);

    return id;
}

FramebufferId RenderingDevice::FramebufferCreate(const std::vector<TextureId> &textureAttachments,
                                                 FramebufferFormatId formatCheck, std::uint32_t viewCount) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    FramebufferPass pass;

    for (std::int32_t i = 0; i < std::ssize(textureAttachments); i++) {
        Texture *texture = m_TextureOwner.GetOrNull(textureAttachments[i]);

        RUNIC_ERR_FAIL_COND_V_MSG(texture && texture->layers != viewCount, FramebufferId(),
                                  "Layers of our texture doesn't match view count for this framebuffer");

        if (texture != nullptr) {
            CheckTransferWorkerTexture(texture);
        }

        if (texture && (texture->usageFlags & Usage(TextureUsage::DepthStencilAttachment))) {
            pass.depthAttachment = i;
        } else if (texture && (texture->usageFlags & Usage(TextureUsage::DepthResolveAttachment))) {
            pass.depthResolveAttachment = i;
        } else if (texture && (texture->usageFlags & Usage(TextureUsage::VrsAttachment))) {
            // Prevent the VRS attachment from being added to the color_attachments.
        } else {
            if (texture && texture->isResolveBuffer) {
                pass.resolveAttachments.push_back(i);
            } else {
                pass.colorAttachments.push_back(texture ? i : kAttachmentUnused);
            }
        }
    }

    std::vector<FramebufferPass> passes;
    passes.push_back(pass);

    return FramebufferCreateMultipass(textureAttachments, passes, formatCheck, viewCount);
}

FramebufferId RenderingDevice::FramebufferCreateMultipass(const std::vector<TextureId> &textureAttachments,
                                                          const std::vector<FramebufferPass> &passes,
                                                          FramebufferFormatId formatCheck, std::uint32_t viewCount) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    std::vector<AttachmentFormat> attachments;
    std::vector<DriverTextureId> textures;
    std::vector<RenderGraph::ResourceTracker *> trackers;
    std::int32_t vrsAttachment = kAttachmentUnused;
    attachments.resize(textureAttachments.size());
    Math::IVec2 size(0);
    bool sizeSet = false;
    Math::IVec2 vrsOverriddenSize(0);
    for (std::int32_t i = 0; i < std::ssize(textureAttachments); i++) {
        AttachmentFormat af;
        Texture *texture = m_TextureOwner.GetOrNull(textureAttachments[i]);
        if (!texture) {
            af.usageFlags = kUnusedAttachmentFormat;
            trackers.push_back(nullptr);
        } else {
            RUNIC_ERR_FAIL_COND_V_MSG(texture->layers != viewCount, FramebufferId(),
                                      "Layers of our texture doesn't match view count for this framebuffer");

            CheckTransferWorkerTexture(texture);

            if (i != 0 && (texture->usageFlags & Usage(TextureUsage::VrsAttachment))) {
                // Detect if the texture is the fragment density map and it's not the first attachment.
                vrsAttachment = i;
            }

            // Rasterization map enables a bigger logical viewport than the physical texture.
            if ((texture->usageFlags & Usage(TextureUsage::VrsAttachment)) &&
                m_VrsMethod == VrsMethod::RasterizationRateMap) {
                vrsOverriddenSize.x = static_cast<int>(texture->width);
                vrsOverriddenSize.y = static_cast<int>(texture->height);
            }

            if (!sizeSet) {
                size.x = static_cast<int>(texture->width);
                size.y = static_cast<int>(texture->height);
                sizeSet = true;
            } else if (texture->usageFlags & Usage(TextureUsage::VrsAttachment)) {
                // If this is not the first attachment we assume this is used as the VRS attachment.
                // In this case this texture will be 1/16th the size of the color attachment.
                // So we skip the size check.
            } else {
                RUNIC_ERR_FAIL_COND_V_MSG((std::uint32_t)size.x != texture->width ||
                                              (std::uint32_t)size.y != texture->height,
                                          FramebufferId(), "All textures in a framebuffer should be the same size.");
            }

            af.format = texture->format;
            af.samples = texture->samples;
            af.usageFlags = texture->usageFlags;

            TextureMakeMutable(texture, textureAttachments[i]);

            textures.push_back(texture->driverId);
            trackers.push_back(texture->drawTracker);
        }
        attachments[i] = af;
    }

    RUNIC_ERR_FAIL_COND_V_MSG(!sizeSet, FramebufferId(), "All attachments unused.");

    if (vrsOverriddenSize != Math::IVec2(0)) {
        size = vrsOverriddenSize;
    }

    const FramebufferFormatId formatId = FramebufferFormatCreateMultipass(attachments, passes, viewCount, vrsAttachment);
    if (formatId == kInvalidId) {
        return FramebufferId();
    }

    RUNIC_ERR_FAIL_COND_V_MSG(formatCheck != kInvalidId && formatId != formatCheck, FramebufferId(),
                              "The format used to check this framebuffer differs from the intended framebuffer "
                              "format.");

    Framebuffer framebuffer;
    framebuffer.formatId = formatId;
    framebuffer.textureIds.assign(textureAttachments.begin(), textureAttachments.end());
    framebuffer.size = Math::Vec2(size);
    framebuffer.viewCount = viewCount;

    RenderGraph::FramebufferCache *framebufferCache = RenderGraph::FramebufferCacheCreate();
    framebufferCache->width = static_cast<std::uint32_t>(size.x);
    framebufferCache->height = static_cast<std::uint32_t>(size.y);
    framebufferCache->textures = textures;
    framebufferCache->trackers = trackers;
    framebuffer.framebufferCache = framebufferCache;

    const FramebufferId id(m_FramebufferOwner.MakeRid(framebuffer));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));

    for (std::size_t i = 0; i < textureAttachments.size(); i++) {
        if (textureAttachments[i].IsValid()) {
            AddDependency(id, textureAttachments[i]);
        }
    }

    // This relies on the fact that HashMap will not change the address of an object after it's been inserted into the container.
    framebufferCache->renderPassCreationUserData =
        const_cast<FramebufferFormatKey *>(&m_FramebufferFormats[framebuffer.formatId].e->first);

    return id;
}

FramebufferFormatId RenderingDevice::FramebufferGetFormat(FramebufferId framebufferId) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    Framebuffer *framebuffer = m_FramebufferOwner.GetOrNull(framebufferId);
    RUNIC_ERR_FAIL_NULL_V(framebuffer, kInvalidId);

    return framebuffer->formatId;
}

Math::Vec2 RenderingDevice::FramebufferGetSize(FramebufferId framebufferId) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    Framebuffer *framebuffer = m_FramebufferOwner.GetOrNull(framebufferId);
    RUNIC_ERR_FAIL_NULL_V(framebuffer, Math::Vec2(0.0f));

    return framebuffer->size;
}

bool RenderingDevice::FramebufferIsValid(FramebufferId framebuffer) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    return m_FramebufferOwner.Owns(framebuffer);
}

void RenderingDevice::FramebufferSetInvalidationCallback(FramebufferId framebufferId, InvalidationCallback callback,
                                                         void *userdata) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    Framebuffer *framebuffer = m_FramebufferOwner.GetOrNull(framebufferId);
    RUNIC_ERR_FAIL_NULL(framebuffer);

    framebuffer->invalidatedCallback = callback;
    framebuffer->invalidatedCallbackUserdata = userdata;
}

/*****************/
/**** SAMPLER ****/
/*****************/

SamplerId RenderingDevice::SamplerCreate(const SamplerState &state) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(state.repeatU), kSamplerRepeatCount, SamplerId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(state.repeatV), kSamplerRepeatCount, SamplerId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(state.repeatW), kSamplerRepeatCount, SamplerId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(state.compareOp), kCompareOpCount, SamplerId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(state.borderColor), kSamplerBorderColorCount, SamplerId());

    const DriverSamplerId sampler = m_Driver->SamplerCreate(state);
    RUNIC_ERR_FAIL_COND_V(!sampler, SamplerId());

    const SamplerId id(m_SamplerOwner.MakeRid(sampler));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return id;
}

bool RenderingDevice::SamplerIsFormatSupportedForFilter(DataFormat format, SamplerFilter samplerFilter) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(format), kDataFormatCount, false);

    return m_Driver->SamplerIsFormatSupportedForFilter(format, samplerFilter);
}

/***********************/
/**** VERTEX BUFFER ****/
/***********************/

bool RenderingDevice::VertexDescriptionKey::operator==(const VertexDescriptionKey &key) const {
    const std::size_t vdc = vertexFormats.size();
    const std::size_t vdck = key.vertexFormats.size();

    if (vdc != vdck) {
        return false;
    } else {
        const VertexAttribute *aPtr = vertexFormats.data();
        const VertexAttribute *bPtr = key.vertexFormats.data();
        for (std::size_t i = 0; i < vdc; i++) {
            const VertexAttribute &a = aPtr[i];
            const VertexAttribute &b = bPtr[i];

            if (a.location != b.location) {
                return false;
            }
            if (a.offset != b.offset) {
                return false;
            }
            if (a.format != b.format) {
                return false;
            }
            if (a.stride != b.stride) {
                return false;
            }
            if (a.frequency != b.frequency) {
                return false;
            }
        }
        return true; // They are equal.
    }
}

std::uint32_t RenderingDevice::VertexDescriptionKey::Hash() const {
    const std::uint32_t vdc = static_cast<std::uint32_t>(vertexFormats.size());
    std::uint32_t h = HashMurmur3One32(vdc);
    const VertexAttribute *ptr = vertexFormats.data();
    for (std::uint32_t i = 0; i < vdc; i++) {
        const VertexAttribute &vd = ptr[i];
        h = HashMurmur3One32(vd.location, h);
        h = HashMurmur3One32(vd.offset, h);
        h = HashMurmur3One32(static_cast<std::uint32_t>(vd.format), h);
        h = HashMurmur3One32(vd.stride, h);
        h = HashMurmur3One32(static_cast<std::uint32_t>(vd.frequency), h);
    }
    return HashFmix32(h);
}

BufferId RenderingDevice::VertexBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data,
                                             BufferCreationBits creationBits) {
    RUNIC_ERR_FAIL_COND_V(data.size() && (std::uint32_t)data.size() != sizeBytes, BufferId());

    Buffer buffer;
    buffer.size = sizeBytes;
    buffer.usage = DriverBufferUsage::TransferFrom | DriverBufferUsage::TransferTo | DriverBufferUsage::Vertex;
    if (HasFlag(creationBits, BufferCreationBits::AsStorage)) {
        buffer.usage = buffer.usage | DriverBufferUsage::Storage;
    }
    if (HasFlag(creationBits, BufferCreationBits::DynamicPersistent)) {
        buffer.usage = buffer.usage | DriverBufferUsage::DynamicPersistent;

        // Persistent buffers expect frequent CPU -> GPU writes, so GPU writes should avoid the same path.
        buffer.usage = ClearFlag(buffer.usage, DriverBufferUsage::TransferTo);
    }
    if (HasFlag(creationBits, BufferCreationBits::DeviceAddress)) {
        buffer.usage = buffer.usage | DriverBufferUsage::DeviceAddress;
    }
    if (HasFlag(creationBits, BufferCreationBits::AccelerationStructureBuildInputReadOnly)) {
        buffer.usage = buffer.usage | DriverBufferUsage::AccelerationStructureBuildInputReadOnly;
    }

    buffer.allocType = GetBufferAllocType(!data.empty(), std::this_thread::get_id());

    buffer.driverId = m_Driver->BufferCreate(buffer.size, buffer.usage, buffer.allocType, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!buffer.driverId, BufferId());

    // Vertex buffers are assumed to be immutable unless they don't have initial data or they've been marked for storage explicitly.
    if (data.empty() || HasFlag(creationBits, BufferCreationBits::AsStorage) ||
        HasFlag(creationBits, BufferCreationBits::DynamicPersistent)) {
        buffer.drawTracker = RenderGraph::ResourceTrackerCreate();
        buffer.drawTracker->bufferDriverId = buffer.driverId;
    }

    if (data.size()) {
        (void)BufferInitialize(&buffer, data);
    }

    m_BufferMemory.fetch_add(buffer.size);

    const BufferId id(m_VertexBufferOwner.MakeRid(buffer));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return id;
}

// Internally reference counted, this ID is warranted to be unique for the same description, but needs to be freed as many times as it was allocated.
VertexFormatId RenderingDevice::VertexFormatCreate(const std::vector<VertexAttribute> &vertexDescriptionsIn) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    VertexDescriptionKey key;
    key.vertexFormats = vertexDescriptionsIn;

    const auto idIt = m_VertexFormatCache.find(key);
    if (idIt != m_VertexFormatCache.end()) {
        return idIt->second;
    }

    VertexAttributeBindingsMap bindings;
    bool hasImplicit = false;
    bool hasExplicit = false;
    std::vector<VertexAttribute> vertexDescriptions = vertexDescriptionsIn;
    std::unordered_set<std::uint32_t> usedLocations;
    for (std::size_t i = 0; i < vertexDescriptions.size(); i++) {
        VertexAttribute &attr = vertexDescriptions[i];
        RUNIC_ERR_CONTINUE(static_cast<std::size_t>(attr.format) >= kDataFormatCount);
        RUNIC_ERR_FAIL_COND_V(usedLocations.contains(attr.location), kInvalidId);
        RUNIC_ERR_FAIL_COND_V_MSG(FormatVertexSize(attr.format) == 0, kInvalidId,
                                  std::format("Data format for attribute ({}), '{}', is not valid for a vertex array.",
                                              attr.location, FormatName(attr.format)));

        if (attr.binding == kAttributeOwnBinding) {
            attr.binding = static_cast<std::uint32_t>(i); // Implicitly assigned binding
            hasImplicit = true;
        } else {
            hasExplicit = true;
        }
        RUNIC_ERR_FAIL_COND_V_MSG(!(hasImplicit ^ hasExplicit), kInvalidId,
                                  "Vertex attributes must use either all explicit or all implicit bindings.");

        const auto existing = bindings.find(attr.binding);
        if (existing == bindings.end()) {
            bindings.insert({attr.binding, VertexAttributeBinding{attr.stride, attr.frequency}});
        } else {
            RUNIC_ERR_FAIL_COND_V_MSG(
                existing->second.stride != attr.stride, kInvalidId,
                std::format("Vertex attributes with binding ({}) have an inconsistent stride.", attr.binding));
            RUNIC_ERR_FAIL_COND_V_MSG(
                existing->second.frequency != attr.frequency, kInvalidId,
                std::format("Vertex attributes with binding ({}) have an inconsistent frequency.", attr.binding));
        }

        usedLocations.insert(attr.location);
    }

    const DriverVertexFormatId driverId = m_Driver->VertexFormatCreate(vertexDescriptions, bindings);
    RUNIC_ERR_FAIL_COND_V(!driverId, kInvalidId);

    const VertexFormatId id = (static_cast<VertexFormatId>(m_VertexFormatCache.size()) |
                               (static_cast<std::int64_t>(IdType::VertexFormat) << kIdBaseShift));
    m_VertexFormatCache[key] = id;
    VertexDescriptionCache &ce = m_VertexFormats.insert_or_assign(id, VertexDescriptionCache()).first->second;
    ce.vertexFormats = vertexDescriptions;
    ce.bindings = std::move(bindings);
    ce.driverId = driverId;
    return id;
}

VertexArrayId RenderingDevice::VertexArrayCreate(std::uint32_t vertexCount, VertexFormatId vertexFormat,
                                                 const std::vector<BufferId> &srcBuffers,
                                                 const std::vector<std::uint64_t> &offsets) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    RUNIC_ERR_FAIL_COND_V(!m_VertexFormats.contains(vertexFormat), VertexArrayId());
    const VertexDescriptionCache &vd = m_VertexFormats[vertexFormat];

    VertexArray vertexArray;

    if (offsets.empty()) {
        vertexArray.offsets.resize(srcBuffers.size());
    } else {
        RUNIC_ERR_FAIL_COND_V(offsets.size() != srcBuffers.size(), VertexArrayId());
        vertexArray.offsets = offsets;
    }

    vertexArray.vertexCount = static_cast<int>(vertexCount);
    vertexArray.description = vertexFormat;
    vertexArray.maxInstancesAllowed = kUnlimitedInstances; // By default as many as you want.
    vertexArray.buffers.resize(srcBuffers.size());

    std::unordered_set<Core::Rid> uniqueBuffers;
    uniqueBuffers.reserve(srcBuffers.size());

    for (const VertexAttribute &atf : vd.vertexFormats) {
        RUNIC_ERR_FAIL_COND_V_MSG(atf.binding >= srcBuffers.size(), VertexArrayId(),
                                  std::format("Vertex attribute location ({}) is missing a buffer for binding ({}).",
                                              atf.location, atf.binding));
        const Core::Rid buf = srcBuffers[atf.binding];
        RUNIC_ERR_FAIL_COND_V(!m_VertexBufferOwner.Owns(buf), VertexArrayId());

        Buffer *buffer = m_VertexBufferOwner.GetOrNull(buf);

        // Validate with buffer.
        {
            const std::uint32_t elementSize = FormatVertexSize(atf.format);
            RUNIC_ERR_FAIL_COND_V(elementSize == 0, VertexArrayId()); // Should never happen since this was prevalidated.

            if (atf.frequency == VertexFrequency::Vertex) {
                // Validate size for regular drawing.
                const std::uint64_t totalSize =
                    std::uint64_t(atf.stride) * (vertexCount - 1) + atf.offset + elementSize;
                RUNIC_ERR_FAIL_COND_V_MSG(
                    totalSize > buffer->size, VertexArrayId(),
                    std::format("Vertex attribute ({}) will read past the end of the buffer.", atf.location));

            } else {
                // Validate size for instances drawing.
                const std::uint64_t available = buffer->size - atf.offset;
                RUNIC_ERR_FAIL_COND_V_MSG(
                    available < elementSize, VertexArrayId(),
                    std::format("Vertex attribute ({}) uses instancing, but it's just too small.", atf.location));

                std::uint32_t instancesAllowed = static_cast<std::uint32_t>(available / atf.stride);

                // The remaining space might be able to fit another instance.
                if ((available % atf.stride) >= elementSize) {
                    ++instancesAllowed;
                }

                vertexArray.maxInstancesAllowed = std::min(instancesAllowed, vertexArray.maxInstancesAllowed);
            }
        }

        vertexArray.buffers[atf.binding] = buffer->driverId;

        if (uniqueBuffers.contains(buf)) {
            // No need to add dependencies multiple times.
            continue;
        }

        uniqueBuffers.insert(buf);

        if (buffer->drawTracker != nullptr) {
            vertexArray.drawTrackers.push_back(buffer->drawTracker);
        } else {
            vertexArray.untrackedBuffers.insert(buf);
        }

        if (buffer->transferWorkerIndex >= 0) {
            vertexArray.transferWorkerIndices.push_back(buffer->transferWorkerIndex);
            vertexArray.transferWorkerOperations.push_back(buffer->transferWorkerOperation);
        }
    }

    const VertexArrayId id(m_VertexArrayOwner.MakeRid(vertexArray));
    for (const Core::Rid &buf : uniqueBuffers) {
        AddDependency(id, buf);
    }

    return id;
}

BufferId RenderingDevice::IndexBufferCreate(std::uint32_t indexCount, IndexFormat format,
                                            std::span<const std::uint8_t> data, bool useRestartIndices,
                                            BufferCreationBits creationBits) {
    RUNIC_ERR_FAIL_COND_V(indexCount == 0, BufferId());

    IndexBuffer indexBuffer;
    indexBuffer.format = format;
    indexBuffer.supportsRestartIndices = useRestartIndices;
    indexBuffer.indexCount = indexCount;
    const std::uint32_t sizeBytes = static_cast<std::uint32_t>(
        indexCount * ((format == IndexFormat::Uint16) ? sizeof(std::uint16_t) : sizeof(std::uint32_t)));
    // Godot validates the indices in its debug builds only (DEBUG_ENABLED); this port always does.
    if (data.size()) {
        indexBuffer.maxIndex = 0;
        RUNIC_ERR_FAIL_COND_V_MSG((std::uint32_t)data.size() != sizeBytes, BufferId(),
                                  "Default index buffer initializer array size (" + std::to_string(data.size()) +
                                      ") does not match format required size (" + std::to_string(sizeBytes) + ").");
        const std::uint8_t *r = data.data();
        if (format == IndexFormat::Uint16) {
            for (std::uint32_t i = 0; i < indexCount; i++) {
                std::uint16_t index16;
                std::memcpy(&index16, r + std::size_t(i) * sizeof(index16), sizeof(index16));
                if (useRestartIndices && index16 == kRestartIndex16) {
                    continue; // Restart index, ignore.
                }
                indexBuffer.maxIndex = std::max<std::uint32_t>(index16, indexBuffer.maxIndex);
            }
        } else {
            for (std::uint32_t i = 0; i < indexCount; i++) {
                std::uint32_t index32;
                std::memcpy(&index32, r + std::size_t(i) * sizeof(index32), sizeof(index32));
                if (useRestartIndices && index32 == kRestartIndex32) {
                    continue; // Restart index, ignore.
                }
                indexBuffer.maxIndex = std::max(index32, indexBuffer.maxIndex);
            }
        }
    } else {
        indexBuffer.maxIndex = kUnvalidatedMaxIndex;
    }
    indexBuffer.size = sizeBytes;
    indexBuffer.usage = (DriverBufferUsage::TransferFrom | DriverBufferUsage::TransferTo | DriverBufferUsage::Index);
    if (HasFlag(creationBits, BufferCreationBits::AsStorage)) {
        indexBuffer.usage = indexBuffer.usage | DriverBufferUsage::Storage;
    }
    if (HasFlag(creationBits, BufferCreationBits::DeviceAddress)) {
        indexBuffer.usage = indexBuffer.usage | DriverBufferUsage::DeviceAddress;
    }
    if (HasFlag(creationBits, BufferCreationBits::AccelerationStructureBuildInputReadOnly)) {
        indexBuffer.usage = indexBuffer.usage | DriverBufferUsage::AccelerationStructureBuildInputReadOnly;
    }

    indexBuffer.allocType = GetBufferAllocType(!data.empty(), std::this_thread::get_id());

    indexBuffer.driverId =
        m_Driver->BufferCreate(indexBuffer.size, indexBuffer.usage, indexBuffer.allocType, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!indexBuffer.driverId, BufferId());

    // Index buffers are assumed to be immutable unless they don't have initial data.
    if (data.empty()) {
        indexBuffer.drawTracker = RenderGraph::ResourceTrackerCreate();
        indexBuffer.drawTracker->bufferDriverId = indexBuffer.driverId;
    }

    if (data.size()) {
        (void)BufferInitialize(&indexBuffer, data);
    }

    m_BufferMemory.fetch_add(indexBuffer.size);

    const BufferId id(m_IndexBufferOwner.MakeRid(indexBuffer));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return id;
}

IndexArrayId RenderingDevice::IndexArrayCreate(BufferId indexBufferId, std::uint32_t indexOffset,
                                               std::uint32_t indexCount) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    RUNIC_ERR_FAIL_COND_V(!m_IndexBufferOwner.Owns(indexBufferId), IndexArrayId());

    IndexBuffer *indexBuffer = m_IndexBufferOwner.GetOrNull(indexBufferId);

    RUNIC_ERR_FAIL_COND_V(indexCount == 0, IndexArrayId());
    RUNIC_ERR_FAIL_COND_V(indexOffset + indexCount > indexBuffer->indexCount, IndexArrayId());

    IndexArray indexArray;
    indexArray.maxIndex = indexBuffer->maxIndex;
    indexArray.driverId = indexBuffer->driverId;
    indexArray.drawTracker = indexBuffer->drawTracker;
    indexArray.offset = indexOffset;
    indexArray.indices = indexCount;
    indexArray.format = indexBuffer->format;
    indexArray.supportsRestartIndices = indexBuffer->supportsRestartIndices;
    indexArray.transferWorkerIndex = indexBuffer->transferWorkerIndex;
    indexArray.transferWorkerOperation = indexBuffer->transferWorkerOperation;

    const IndexArrayId id(m_IndexArrayOwner.MakeRid(indexArray));
    AddDependency(id, indexBufferId);
    return id;
}

/****************/
/**** SHADER ****/
/****************/

namespace {

// Keep the values in sync with the `UniformType` enum (file RenderDeviceTypes.hpp).
constexpr const char *kShaderUniformNames[kUniformTypeCount] = {
    "Sampler",
    "CombinedSampler", // UniformType::SamplerWithTexture
    "Texture",
    "Image",
    "TextureBuffer",
    "SamplerTextureBuffer",
    "ImageBuffer",
    "UniformBuffer",
    "StorageBuffer",
    "InputAttachment",
    "UniformBufferDynamic",
    "StorageBufferDynamic",
    "AccelerationStructure",
};

const char *ShaderUniformName(UniformType type) {
    return kShaderUniformNames[static_cast<std::size_t>(type)];
}

// The format of a shader set without uniforms.
constexpr std::uint32_t kNoUniformSetFormat = 0;
// What a shader that does not exist reports as its vertex inputs.
constexpr std::uint64_t kNoVertexInputMask = 0;
// A uniform that is not an array holds one element; a single-id uniform's id is its first.
constexpr std::uint32_t kSingleUniformElement = 1;
constexpr std::uint32_t kOnlyId = 0;
// Sampler-with-texture (and sampler-with-buffer) uniforms take their ids in pairs: the sampler, then the resource.
constexpr std::uint32_t kIdsPerPair = 2;
constexpr std::uint32_t kPairSampler = 0;
constexpr std::uint32_t kPairResource = 1;
// A storage buffer uniform of length 0 is sized when the shader is linked.
constexpr std::uint32_t kSizedAtLinkTime = 0;
// No uniform of the given ones has the binding a shader set asks for.
constexpr int kUniformNotFound = -1;
// A uniform set created outside the linear pools.
constexpr int kNoLinearPool = -1;
// What a shared texture in a uniform set is used for (Godot's SharedTexture::writing).
constexpr bool kSharedForReading = false;
constexpr bool kSharedForWriting = true;

} // namespace

std::string RenderingDevice::ShaderUniformDebug(Core::Rid shaderId, int set) {
    std::string ret;
    const Shader *shader = m_ShaderOwner.GetOrNull(shaderId);
    RUNIC_ERR_FAIL_NULL_V(shader, std::string());
    for (int i = 0; i < std::ssize(shader->uniformSets); i++) {
        if (set >= 0 && i != set) {
            continue;
        }
        for (int j = 0; j < std::ssize(shader->uniformSets[i]); j++) {
            const ShaderUniform &ui = shader->uniformSets[i][j];
            if (!ret.empty()) {
                ret += "\n";
            }
            ret += "Set: " + std::to_string(i) + " Binding: " + std::to_string(ui.binding) +
                   " Type: " + ShaderUniformName(ui.type) + " Writable: " + (ui.writable ? "Y" : "N") +
                   " Length: " + std::to_string(ui.length);

            if (ui.textureType != kNoTextureType) {
                ret += " Texture Type: ";
                ret += TextureTypeName(ui.textureType);
            }

            if (ui.textureFormat != DataFormat::Undefined) {
                ret += " Texture Format: ";
                ret += FormatName(ui.textureFormat);
            }
        }
    }
    return ret;
}

std::vector<std::uint8_t> RenderingDevice::ShaderCompileBinaryFromSpirv(const std::vector<ShaderStageSpirvData> &spirv,
                                                                        const std::string &shaderName) {
    const ShaderContainerFormat &containerFormat = m_Driver->GetShaderContainerFormat();
    std::unique_ptr<ShaderContainer> shaderContainer = containerFormat.CreateContainer();
    RUNIC_ERR_FAIL_COND_V(shaderContainer == nullptr, std::vector<std::uint8_t>());

    // Compile shader binary from SPIR-V.
    const bool codeCompiled = shaderContainer->SetCodeFromSpirv(shaderName, spirv);
    RUNIC_ERR_FAIL_COND_V_MSG(!codeCompiled, std::vector<std::uint8_t>(), "Failed to compile code to native for SPIR-V.");

    return shaderContainer->ToBytes();
}

ShaderId RenderingDevice::ShaderCreateFromBytecode(const std::vector<std::uint8_t> &shaderBinary, ShaderId placeholder) {
    // Immutable samplers :
    // Expanding api when creating shader to allow passing optionally a set of immutable samplers
    // keeping existing api but extending it by sending an empty set.
    std::vector<PipelineImmutableSampler> immutableSamplers;
    return ShaderCreateFromBytecodeWithSamplers(shaderBinary, placeholder, immutableSamplers);
}

ShaderId RenderingDevice::ShaderCreateFromBytecodeWithSamplers(
    const std::vector<std::uint8_t> &shaderBinary, ShaderId placeholder,
    const std::vector<PipelineImmutableSampler> &immutableSamplers) {
    std::unique_ptr<ShaderContainer> shaderContainer = m_Driver->GetShaderContainerFormat().CreateContainer();
    RUNIC_ERR_FAIL_COND_V(shaderContainer == nullptr, ShaderId());

    const bool parsedContainer = shaderContainer->FromBytes(shaderBinary);
    RUNIC_ERR_FAIL_COND_V_MSG(!parsedContainer, ShaderId(), "Failed to parse shader container from binary.");

    std::vector<ImmutableSampler> driverImmutableSamplers;
    for (const PipelineImmutableSampler &sourceSampler : immutableSamplers) {
        ImmutableSampler driverSampler;
        driverSampler.type = sourceSampler.uniformType;
        driverSampler.binding = sourceSampler.binding;

        for (std::uint32_t j = 0; j < sourceSampler.GetIdCount(); j++) {
            // Godot reads the sampler without checking it exists (a Godot bug kept).
            DriverSamplerId *samplerDriverId = m_SamplerOwner.GetOrNull(sourceSampler.GetId(j));
            driverSampler.ids.push_back(samplerDriverId->id);
        }

        driverImmutableSamplers.push_back(driverSampler);
    }

    const DriverShaderId shaderDriverId = m_Driver->ShaderCreateFromContainer(*shaderContainer, driverImmutableSamplers);
    RUNIC_ERR_FAIL_COND_V(!shaderDriverId, ShaderId());

    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    // All good, let's create modules.

    Core::Rid id;
    if (placeholder.IsNull()) {
        id = m_ShaderOwner.MakeRid();
    } else {
        id = placeholder;
    }

    Shader *shader = m_ShaderOwner.GetOrNull(id);
    RUNIC_ERR_FAIL_NULL_V(shader, ShaderId());

    *static_cast<ShaderReflection *>(shader) = shaderContainer->GetShaderReflection();
    shader->name.clear();
    shader->name.append(shaderContainer->shaderName);
    shader->driverId = shaderDriverId;
    shader->layoutHash = m_Driver->ShaderGetLayoutHash(shaderDriverId);

    for (std::size_t i = 0; i < shader->uniformSets.size(); i++) {
        std::uint32_t format = kNoUniformSetFormat; // No format, default.

        if (shader->uniformSets[i].size()) {
            // Sort and hash.

            std::sort(shader->uniformSets[i].begin(), shader->uniformSets[i].end());

            UniformSetFormat usformat;
            usformat.uniforms = shader->uniformSets[i];
            const auto e = m_UniformSetFormatCache.find(usformat);
            if (e != m_UniformSetFormatCache.end()) {
                format = e->second;
            } else {
                format = static_cast<std::uint32_t>(m_UniformSetFormatCache.size()) + 1;
                m_UniformSetFormatCache.insert({usformat, format});
            }
        }

        shader->setFormats.push_back(format);
    }

    for (ShaderStage stage : shader->stagesVector) {
        switch (stage) {
        case ShaderStage::Vertex:
            shader->stageBits = shader->stageBits | PipelineStages::VertexShader;
            break;
        case ShaderStage::Fragment:
            shader->stageBits = shader->stageBits | PipelineStages::FragmentShader;
            break;
        case ShaderStage::TesselationControl:
            shader->stageBits = shader->stageBits | PipelineStages::TessellationControlShader;
            break;
        case ShaderStage::TesselationEvaluation:
            shader->stageBits = shader->stageBits | PipelineStages::TessellationEvaluationShader;
            break;
        case ShaderStage::Compute:
            shader->stageBits = shader->stageBits | PipelineStages::ComputeShader;
            break;
        case ShaderStage::Raygen:
        case ShaderStage::AnyHit:
        case ShaderStage::ClosestHit:
        case ShaderStage::Miss:
        case ShaderStage::Intersection:
            shader->stageBits = shader->stageBits | PipelineStages::RayTracingShader;
            break;
        default:
            RUNIC_ASSERT_MSG(false, "Unknown shader stage.");
            break;
        }
    }

    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return ShaderId(id);
}

void RenderingDevice::ShaderDestroyModules(ShaderId shaderId) {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderId);
    RUNIC_ERR_FAIL_NULL(shader);
    m_Driver->ShaderDestroyModules(shader->driverId);
}

ShaderId RenderingDevice::ShaderCreatePlaceholder() {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    Shader shader;
    return ShaderId(m_ShaderOwner.MakeRid(shader));
}

std::uint64_t RenderingDevice::ShaderGetVertexInputAttributeMask(ShaderId shaderId) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const Shader *shader = m_ShaderOwner.GetOrNull(shaderId);
    RUNIC_ERR_FAIL_NULL_V(shader, kNoVertexInputMask);
    return shader->vertexInputMask;
}

/******************/
/**** UNIFORMS ****/
/******************/

BufferId RenderingDevice::UniformBufferCreate(std::uint32_t sizeBytes, std::span<const std::uint8_t> data,
                                              BufferCreationBits creationBits) {
    RUNIC_ERR_FAIL_COND_V(data.size() && (std::uint32_t)data.size() != sizeBytes, BufferId());

    Buffer buffer;
    buffer.size = sizeBytes;
    buffer.usage = (DriverBufferUsage::TransferTo | DriverBufferUsage::Uniform);
    if (HasFlag(creationBits, BufferCreationBits::DeviceAddress)) {
        buffer.usage = buffer.usage | DriverBufferUsage::DeviceAddress;
    }
    if (HasFlag(creationBits, BufferCreationBits::DynamicPersistent)) {
        buffer.usage = buffer.usage | DriverBufferUsage::DynamicPersistent;

        // This is a precaution: Persistent buffers are meant for frequent CPU -> GPU transfers.
        // Writing to this buffer from GPU might cause sync issues if both CPU & GPU try to write at the
        // same time. It's probably fine (since CPU always advances the pointer before writing) but let's
        // stick to the known/intended use cases and scream if we deviate from it.
        buffer.usage = ClearFlag(buffer.usage, DriverBufferUsage::TransferTo);
    }

    buffer.allocType = GetBufferAllocType(!data.empty(), std::this_thread::get_id());

    buffer.driverId = m_Driver->BufferCreate(buffer.size, buffer.usage, buffer.allocType, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!buffer.driverId, BufferId());

    // Uniform buffers are assumed to be immutable unless they don't have initial data.
    if (data.empty()) {
        buffer.drawTracker = RenderGraph::ResourceTrackerCreate();
        buffer.drawTracker->bufferDriverId = buffer.driverId;
    }

    if (data.size()) {
        (void)BufferInitialize(&buffer, data);
    }

    m_BufferMemory.fetch_add(buffer.size);

    const BufferId id(m_UniformBufferOwner.MakeRid(buffer));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    return id;
}

void RenderingDevice::UniformSetUpdateShared(UniformSet *uniformSet) {
    for (UniformSet::SharedTexture shared : uniformSet->sharedTexturesToUpdate) {
        Texture *texture = m_TextureOwner.GetOrNull(shared.texture);
        RUNIC_ERR_CONTINUE(texture == nullptr);
        TextureUpdateSharedFallback(shared.texture, texture, shared.writing);
    }
}

void RenderingDevice::UniformSetUpdateClears(UniformSet *uniformSet) {
    if (uniformSet->pendingClearTextures.empty()) {
        return;
    }

    for (Core::Rid textureId : uniformSet->pendingClearTextures) {
        Texture *texture = m_TextureOwner.GetOrNull(textureId);
        if (texture != nullptr) {
            TextureCheckPendingClear(textureId, texture);
        }
    }

    uniformSet->pendingClearTextures.clear();
}

UniformSetId RenderingDevice::UniformSetCreate(std::span<const Uniform> uniformsIn, ShaderId shaderId,
                                               std::uint32_t shaderSet, bool linearPool) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    RUNIC_ERR_FAIL_COND_V(uniformsIn.size() == 0, UniformSetId());

    Shader *shader = m_ShaderOwner.GetOrNull(shaderId);
    RUNIC_ERR_FAIL_NULL_V(shader, UniformSetId());

    RUNIC_ERR_FAIL_COND_V_MSG(shaderSet >= (std::uint32_t)shader->uniformSets.size() ||
                                  shader->uniformSets[shaderSet].empty(),
                              UniformSetId(), "Desired set (" + std::to_string(shaderSet) + ") not used by shader.");
    // See that all sets in shader are satisfied.

    const std::vector<ShaderUniform> &set = shader->uniformSets[shaderSet];

    const std::uint32_t uniformCount = static_cast<std::uint32_t>(uniformsIn.size());
    const Uniform *uniforms = uniformsIn.data();

    const std::uint32_t setUniformCount = static_cast<std::uint32_t>(set.size());
    const ShaderUniform *setUniforms = set.data();

    std::vector<BoundUniform> driverUniforms;
    driverUniforms.resize(setUniformCount);

    // Used for verification to make sure a uniform set does not use a framebuffer bound texture.
    std::vector<UniformSet::AttachableTexture> attachableTextures;
    std::vector<RenderGraph::ResourceTracker *> drawTrackers;
    std::vector<RenderGraph::ResourceUsage> drawTrackersUsage;
    std::unordered_map<Core::Rid, RenderGraph::ResourceUsage> untrackedUsage;
    std::vector<UniformSet::SharedTexture> sharedTexturesToUpdate;
    std::vector<Core::Rid> pendingClearTextures;
    std::vector<Core::Rid> accelerationStructures;

    for (std::uint32_t i = 0; i < setUniformCount; i++) {
        const ShaderUniform &setUniform = setUniforms[i];
        int uniformIdx = kUniformNotFound;
        for (int j = 0; j < (int)uniformCount; j++) {
            if (uniforms[j].binding == setUniform.binding) {
                uniformIdx = j;
                break;
            }
        }
        RUNIC_ERR_FAIL_COND_V_MSG(uniformIdx == kUniformNotFound, UniformSetId(),
                                  "All the shader bindings for the given set must be covered by the uniforms provided. "
                                  "Binding (" +
                                      std::to_string(setUniform.binding) + "), set (" + std::to_string(shaderSet) +
                                      ") was not provided.");

        const Uniform &uniform = uniforms[uniformIdx];

        RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(uniform.uniformType), kUniformTypeCount, UniformSetId());
        RUNIC_ERR_FAIL_COND_V_MSG(uniform.uniformType != setUniform.type, UniformSetId(),
                                  "Shader '" + shader->name + "' Mismatch uniform type for binding (" +
                                      std::to_string(setUniform.binding) + "), set (" + std::to_string(shaderSet) +
                                      "). Expected '" + ShaderUniformName(setUniform.type) + "', supplied: '" +
                                      ShaderUniformName(uniform.uniformType) + "'.");

        BoundUniform &driverUniform = driverUniforms[i];
        driverUniform.type = uniform.uniformType;
        driverUniform.binding = uniform.binding;

        // Mark immutable samplers to be skipped when creating uniform set.
        driverUniform.immutableSampler = uniform.immutableSampler;

        switch (uniform.uniformType) {
        case UniformType::Sampler: {
            if (uniform.GetIdCount() != (std::uint32_t)setUniform.length) {
                if (setUniform.length > kSingleUniformElement) {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Sampler (binding: " + std::to_string(uniform.binding) +
                                                             ") is an array of (" + std::to_string(setUniform.length) +
                                                             ") sampler elements, so it should be provided equal "
                                                             "number of sampler IDs to satisfy it (IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                } else {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Sampler (binding: " + std::to_string(uniform.binding) +
                                                             ") should provide one ID referencing a sampler (IDs "
                                                             "provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                }
            }

            for (std::uint32_t j = 0; j < uniform.GetIdCount(); j++) {
                DriverSamplerId *samplerDriverId = m_SamplerOwner.GetOrNull(uniform.GetId(j));
                RUNIC_ERR_FAIL_NULL_V_MSG(samplerDriverId, UniformSetId(),
                                          "Sampler (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) + ") is not a valid sampler.");

                driverUniform.ids.push_back(samplerDriverId->id);
            }
        } break;
        case UniformType::SamplerWithTexture: {
            if (uniform.GetIdCount() != (std::uint32_t)setUniform.length * kIdsPerPair) {
                if (setUniform.length > kSingleUniformElement) {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "SamplerTexture (binding: " + std::to_string(uniform.binding) +
                                                             ") is an array of (" + std::to_string(setUniform.length) +
                                                             ") sampler&texture elements, so it should provided twice "
                                                             "the amount of IDs (sampler,texture pairs) to satisfy it "
                                                             "(IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                } else {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "SamplerTexture (binding: " + std::to_string(uniform.binding) +
                                                             ") should provide two IDs referencing a sampler and then "
                                                             "a texture (IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                }
            }

            for (std::uint32_t j = 0; j < uniform.GetIdCount(); j += kIdsPerPair) {
                DriverSamplerId *samplerDriverId = m_SamplerOwner.GetOrNull(uniform.GetId(j + kPairSampler));
                RUNIC_ERR_FAIL_NULL_V_MSG(samplerDriverId, UniformSetId(),
                                          "SamplerBuffer (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j + 1) + ") is not a valid sampler.");

                const Core::Rid textureId = uniform.GetId(j + kPairResource);
                Texture *texture = m_TextureOwner.GetOrNull(textureId);
                RUNIC_ERR_FAIL_NULL_V_MSG(texture, UniformSetId(),
                                          "Texture (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) + ") is not a valid texture.");

                RUNIC_ERR_FAIL_COND_V_MSG(texture->type != setUniform.textureType, UniformSetId(),
                                          "Texture (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) +
                                              ") needs to have the same type as the uniform (expected: " +
                                              std::string(TextureTypeName(setUniform.textureType)) +
                                              ", actual: " + std::string(TextureTypeName(texture->type)) + ").");

                RUNIC_ERR_FAIL_COND_V_MSG(!(texture->usageFlags & Usage(TextureUsage::Sampling)), UniformSetId(),
                                          "Texture (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) +
                                              ") needs the TEXTURE_USAGE_SAMPLING_BIT usage flag set in order to be "
                                              "used as uniform.");

                if ((texture->usageFlags &
                     (Usage(TextureUsage::ColorAttachment) | Usage(TextureUsage::DepthStencilAttachment) |
                      Usage(TextureUsage::DepthResolveAttachment) | Usage(TextureUsage::InputAttachment)))) {
                    UniformSet::AttachableTexture attachableTexture;
                    attachableTexture.bind = setUniform.binding;
                    attachableTexture.texture =
                        texture->owner.IsValid() ? texture->owner : uniform.GetId(j + kPairResource);
                    attachableTextures.push_back(attachableTexture);
                }

                if (texture->pendingClear) {
                    pendingClearTextures.push_back(textureId);
                }

                DriverTextureId driverId = texture->driverId;
                RenderGraph::ResourceTracker *tracker = texture->drawTracker;
                if (texture->sharedFallback != nullptr && texture->sharedFallback->texture.id != 0) {
                    driverId = texture->sharedFallback->texture;
                    tracker = texture->sharedFallback->textureTracker;
                    sharedTexturesToUpdate.push_back({kSharedForReading, textureId});
                }

                if (tracker != nullptr) {
                    drawTrackers.push_back(tracker);
                    drawTrackersUsage.push_back(RenderGraph::ResourceUsage::TextureSample);
                } else {
                    untrackedUsage[textureId] = RenderGraph::ResourceUsage::TextureSample;
                }

                RUNIC_ASSERT(!texture->owner.IsValid() || m_TextureOwner.GetOrNull(texture->owner));

                driverUniform.ids.push_back(samplerDriverId->id);
                driverUniform.ids.push_back(driverId.id);
                CheckTransferWorkerTexture(texture);
            }
        } break;
        case UniformType::Texture: {
            if (uniform.GetIdCount() != (std::uint32_t)setUniform.length) {
                if (setUniform.length > kSingleUniformElement) {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Texture (binding: " + std::to_string(uniform.binding) +
                                                             ") is an array of (" + std::to_string(setUniform.length) +
                                                             ") textures, so it should be provided equal number of "
                                                             "texture IDs to satisfy it (IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                } else {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Texture (binding: " + std::to_string(uniform.binding) +
                                                             ") should provide one ID referencing a texture (IDs "
                                                             "provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                }
            }

            for (std::uint32_t j = 0; j < uniform.GetIdCount(); j++) {
                const Core::Rid textureId = uniform.GetId(j);
                Texture *texture = m_TextureOwner.GetOrNull(textureId);
                RUNIC_ERR_FAIL_NULL_V_MSG(texture, UniformSetId(),
                                          "Texture (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) + ") is not a valid texture.");

                RUNIC_ERR_FAIL_COND_V_MSG(texture->type != setUniform.textureType, UniformSetId(),
                                          "Texture (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) +
                                              ") needs to have the same type as the uniform (expected: " +
                                              std::string(TextureTypeName(setUniform.textureType)) +
                                              ", actual: " + std::string(TextureTypeName(texture->type)) + ").");

                RUNIC_ERR_FAIL_COND_V_MSG(!(texture->usageFlags & Usage(TextureUsage::Sampling)), UniformSetId(),
                                          "Texture (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) +
                                              ") needs the TEXTURE_USAGE_SAMPLING_BIT usage flag set in order to be "
                                              "used as uniform.");

                if ((texture->usageFlags &
                     (Usage(TextureUsage::ColorAttachment) | Usage(TextureUsage::DepthStencilAttachment) |
                      Usage(TextureUsage::DepthResolveAttachment) | Usage(TextureUsage::InputAttachment)))) {
                    UniformSet::AttachableTexture attachableTexture;
                    attachableTexture.bind = setUniform.binding;
                    attachableTexture.texture = texture->owner.IsValid() ? texture->owner : uniform.GetId(j);
                    attachableTextures.push_back(attachableTexture);
                }

                if (texture->pendingClear) {
                    pendingClearTextures.push_back(textureId);
                }

                DriverTextureId driverId = texture->driverId;
                RenderGraph::ResourceTracker *tracker = texture->drawTracker;
                if (texture->sharedFallback != nullptr && texture->sharedFallback->texture.id != 0) {
                    driverId = texture->sharedFallback->texture;
                    tracker = texture->sharedFallback->textureTracker;
                    sharedTexturesToUpdate.push_back({kSharedForReading, textureId});
                }

                if (tracker != nullptr) {
                    drawTrackers.push_back(tracker);
                    drawTrackersUsage.push_back(RenderGraph::ResourceUsage::TextureSample);
                } else {
                    untrackedUsage[textureId] = RenderGraph::ResourceUsage::TextureSample;
                }

                RUNIC_ASSERT(!texture->owner.IsValid() || m_TextureOwner.GetOrNull(texture->owner));

                driverUniform.ids.push_back(driverId.id);
                CheckTransferWorkerTexture(texture);
            }
        } break;
        case UniformType::StorageImage: {
            if (uniform.GetIdCount() != (std::uint32_t)setUniform.length) {
                if (setUniform.length > kSingleUniformElement) {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Image (binding: " + std::to_string(uniform.binding) +
                                                             ") is an array of (" + std::to_string(setUniform.length) +
                                                             ") textures, so it should be provided equal number of "
                                                             "texture IDs to satisfy it (IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                } else {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Image (binding: " + std::to_string(uniform.binding) +
                                                             ") should provide one ID referencing a texture (IDs "
                                                             "provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                }
            }

            for (std::uint32_t j = 0; j < uniform.GetIdCount(); j++) {
                const Core::Rid textureId = uniform.GetId(j);
                Texture *texture = m_TextureOwner.GetOrNull(textureId);

                RUNIC_ERR_FAIL_NULL_V_MSG(texture, UniformSetId(),
                                          "Image (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) + ") is not a valid texture.");

                RUNIC_ERR_FAIL_COND_V_MSG(texture->type != setUniform.textureType, UniformSetId(),
                                          "Image (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) +
                                              ") needs to have the same texture type as the uniform (expected: " +
                                              std::string(TextureTypeName(setUniform.textureType)) +
                                              ", actual: " + std::string(TextureTypeName(texture->type)) + ").");

                if (setUniform.textureFormat != DataFormat::Undefined && texture->format != setUniform.textureFormat)
                    [[unlikely]] {
                    RUNIC_LOG_DEBUG("RUNIC: render device: Image (binding: {}, index {}) needs to have the same texture "
                                    "format as the uniform (expected: {}, actual: {}).",
                                    uniform.binding, j, FormatName(setUniform.textureFormat),
                                    FormatName(texture->format));
                }

                RUNIC_ERR_FAIL_COND_V_MSG(!(texture->usageFlags & Usage(TextureUsage::Storage)), UniformSetId(),
                                          "Image (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) +
                                              ") needs the TEXTURE_USAGE_STORAGE_BIT usage flag set in order to be "
                                              "used as uniform.");

                if (texture->owner.IsNull() && texture->sharedFallback != nullptr) {
                    sharedTexturesToUpdate.push_back({kSharedForWriting, textureId});
                }

                if (texture->pendingClear) {
                    pendingClearTextures.push_back(textureId);
                }

                if (TextureMakeMutable(texture, textureId)) {
                    // The texture must be mutable as a layout transition will be required.
                    m_DrawGraph.AddSynchronization();
                }

                if (texture->drawTracker != nullptr) {
                    drawTrackers.push_back(texture->drawTracker);

                    if (setUniform.writable) {
                        drawTrackersUsage.push_back(RenderGraph::ResourceUsage::StorageImageReadWrite);
                    } else {
                        drawTrackersUsage.push_back(RenderGraph::ResourceUsage::StorageImageRead);
                    }
                }

                RUNIC_ASSERT(!texture->owner.IsValid() || m_TextureOwner.GetOrNull(texture->owner));

                driverUniform.ids.push_back(texture->driverId.id);
                CheckTransferWorkerTexture(texture);
            }
        } break;
        case UniformType::TextureBuffer: {
            if (uniform.GetIdCount() != (std::uint32_t)setUniform.length) {
                if (setUniform.length > kSingleUniformElement) {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Buffer (binding: " + std::to_string(uniform.binding) +
                                                             ") is an array of (" + std::to_string(setUniform.length) +
                                                             ") texture buffer elements, so it should be provided "
                                                             "equal number of texture buffer IDs to satisfy it (IDs "
                                                             "provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                } else {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "Buffer (binding: " + std::to_string(uniform.binding) +
                                                             ") should provide one ID referencing a texture buffer "
                                                             "(IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                }
            }

            for (std::uint32_t j = 0; j < uniform.GetIdCount(); j++) {
                const Core::Rid bufferId = uniform.GetId(j);
                Buffer *buffer = m_TextureBufferOwner.GetOrNull(bufferId);
                RUNIC_ERR_FAIL_NULL_V_MSG(buffer, UniformSetId(),
                                          "Texture Buffer (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j) + ") is not a valid texture buffer.");

                if (setUniform.writable && BufferMakeMutable(buffer, bufferId)) {
                    // The buffer must be mutable if it's used for writing.
                    m_DrawGraph.AddSynchronization();
                }

                if (buffer->drawTracker != nullptr) {
                    drawTrackers.push_back(buffer->drawTracker);

                    if (setUniform.writable) {
                        drawTrackersUsage.push_back(RenderGraph::ResourceUsage::TextureBufferReadWrite);
                    } else {
                        drawTrackersUsage.push_back(RenderGraph::ResourceUsage::TextureBufferRead);
                    }
                } else {
                    untrackedUsage[bufferId] = RenderGraph::ResourceUsage::TextureBufferRead;
                }

                driverUniform.ids.push_back(buffer->driverId.id);
                CheckTransferWorkerBuffer(buffer);
            }
        } break;
        case UniformType::SamplerWithTextureBuffer: {
            if (uniform.GetIdCount() != (std::uint32_t)setUniform.length * kIdsPerPair) {
                if (setUniform.length > kSingleUniformElement) {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "SamplerBuffer (binding: " + std::to_string(uniform.binding) +
                                                             ") is an array of (" + std::to_string(setUniform.length) +
                                                             ") sampler buffer elements, so it should provided twice "
                                                             "the amount of IDs (sampler,buffer pairs) to satisfy it "
                                                             "(IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                } else {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "SamplerBuffer (binding: " + std::to_string(uniform.binding) +
                                                             ") should provide two IDs referencing a sampler and then "
                                                             "a texture buffer (IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                }
            }

            for (std::uint32_t j = 0; j < uniform.GetIdCount(); j += kIdsPerPair) {
                DriverSamplerId *samplerDriverId = m_SamplerOwner.GetOrNull(uniform.GetId(j + kPairSampler));
                RUNIC_ERR_FAIL_NULL_V_MSG(samplerDriverId, UniformSetId(),
                                          "SamplerBuffer (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j + 1) + ") is not a valid sampler.");

                const Core::Rid bufferId = uniform.GetId(j + kPairResource);
                Buffer *buffer = m_TextureBufferOwner.GetOrNull(bufferId);
                RUNIC_ERR_FAIL_NULL_V_MSG(buffer, UniformSetId(),
                                          "SamplerBuffer (binding: " + std::to_string(uniform.binding) + ", index " +
                                              std::to_string(j + 1) + ") is not a valid texture buffer.");

                if (buffer->drawTracker != nullptr) {
                    drawTrackers.push_back(buffer->drawTracker);
                    drawTrackersUsage.push_back(RenderGraph::ResourceUsage::TextureBufferRead);
                } else {
                    untrackedUsage[bufferId] = RenderGraph::ResourceUsage::TextureBufferRead;
                }

                driverUniform.ids.push_back(samplerDriverId->id);
                driverUniform.ids.push_back(buffer->driverId.id);
                CheckTransferWorkerBuffer(buffer);
            }
        } break;
        case UniformType::ImageBuffer: {
            // Todo.
        } break;
        case UniformType::UniformBuffer:
        case UniformType::UniformBufferDynamic: {
            RUNIC_ERR_FAIL_COND_V_MSG(uniform.GetIdCount() != kSingleUniformElement, UniformSetId(),
                                      "Uniform buffer supplied (binding: " + std::to_string(uniform.binding) +
                                          ") must provide one ID (" + std::to_string(uniform.GetIdCount()) +
                                          " provided).");

            const Core::Rid bufferId = uniform.GetId(kOnlyId);
            Buffer *buffer = m_UniformBufferOwner.GetOrNull(bufferId);
            RUNIC_ERR_FAIL_NULL_V_MSG(buffer, UniformSetId(),
                                      "Uniform buffer supplied (binding: " + std::to_string(uniform.binding) +
                                          ") is invalid.");

            RUNIC_ERR_FAIL_COND_V_MSG(buffer->size < (std::uint32_t)setUniform.length, UniformSetId(),
                                      "Uniform buffer supplied (binding: " + std::to_string(uniform.binding) +
                                          ") size (" + std::to_string(buffer->size) +
                                          ") is smaller than size of shader uniform: (" +
                                          std::to_string(setUniform.length) + ").");

            if (buffer->drawTracker != nullptr) {
                drawTrackers.push_back(buffer->drawTracker);
                drawTrackersUsage.push_back(RenderGraph::ResourceUsage::UniformBufferRead);
            } else {
                untrackedUsage[bufferId] = RenderGraph::ResourceUsage::UniformBufferRead;
            }

            driverUniform.ids.push_back(buffer->driverId.id);
            CheckTransferWorkerBuffer(buffer);
        } break;
        case UniformType::StorageBuffer:
        case UniformType::StorageBufferDynamic: {
            RUNIC_ERR_FAIL_COND_V_MSG(uniform.GetIdCount() != kSingleUniformElement, UniformSetId(),
                                      "Storage buffer supplied (binding: " + std::to_string(uniform.binding) +
                                          ") must provide one ID (" + std::to_string(uniform.GetIdCount()) +
                                          " provided).");

            Buffer *buffer = nullptr;

            const Core::Rid bufferId = uniform.GetId(kOnlyId);
            if (m_StorageBufferOwner.Owns(bufferId)) {
                buffer = m_StorageBufferOwner.GetOrNull(bufferId);
            } else if (m_VertexBufferOwner.Owns(bufferId)) {
                buffer = m_VertexBufferOwner.GetOrNull(bufferId);

                RUNIC_ERR_FAIL_COND_V_MSG(!(HasFlag(buffer->usage, DriverBufferUsage::Storage)), UniformSetId(),
                                          "Vertex buffer supplied (binding: " + std::to_string(uniform.binding) +
                                              ") was not created with storage flag.");
            } else if (m_IndexBufferOwner.Owns(bufferId)) {
                buffer = m_IndexBufferOwner.GetOrNull(bufferId);

                RUNIC_ERR_FAIL_COND_V_MSG(!(HasFlag(buffer->usage, DriverBufferUsage::Storage)), UniformSetId(),
                                          "Index buffer supplied (binding: " + std::to_string(uniform.binding) +
                                              ") was not created with storage flag.");
            }
            RUNIC_ERR_FAIL_NULL_V_MSG(buffer, UniformSetId(),
                                      "Storage buffer supplied (binding: " + std::to_string(uniform.binding) +
                                          ") is invalid.");

            // If 0, then it's sized on link time.
            RUNIC_ERR_FAIL_COND_V_MSG(setUniform.length > kSizedAtLinkTime &&
                                          buffer->size != (std::uint32_t)setUniform.length,
                                      UniformSetId(),
                                      "Storage buffer supplied (binding: " + std::to_string(uniform.binding) +
                                          ") size (" + std::to_string(buffer->size) +
                                          ") does not match size of shader uniform: (" +
                                          std::to_string(setUniform.length) + ").");

            if (setUniform.writable && BufferMakeMutable(buffer, bufferId)) {
                // The buffer must be mutable if it's used for writing.
                m_DrawGraph.AddSynchronization();
            }

            if (buffer->drawTracker != nullptr) {
                drawTrackers.push_back(buffer->drawTracker);

                if (setUniform.writable) {
                    drawTrackersUsage.push_back(RenderGraph::ResourceUsage::StorageBufferReadWrite);
                } else {
                    drawTrackersUsage.push_back(RenderGraph::ResourceUsage::StorageBufferRead);
                }
            } else {
                untrackedUsage[bufferId] = RenderGraph::ResourceUsage::StorageBufferRead;
            }

            driverUniform.ids.push_back(buffer->driverId.id);
            CheckTransferWorkerBuffer(buffer);
        } break;
        case UniformType::InputAttachment: {
            RUNIC_ERR_FAIL_COND_V_MSG(shader->pipelineType != PipelineType::Rasterization, UniformSetId(),
                                      "InputAttachment (binding: " + std::to_string(uniform.binding) +
                                          ") supplied for non-render shader (this is not allowed).");

            if (uniform.GetIdCount() != (std::uint32_t)setUniform.length) {
                if (setUniform.length > kSingleUniformElement) {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "InputAttachment (binding: " +
                                                             std::to_string(uniform.binding) + ") is an array of (" +
                                                             std::to_string(setUniform.length) +
                                                             ") textures, so it should be provided equal number of "
                                                             "texture IDs to satisfy it (IDs provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                } else {
                    RUNIC_ERR_FAIL_V_MSG(UniformSetId(), "InputAttachment (binding: " +
                                                             std::to_string(uniform.binding) +
                                                             ") should provide one ID referencing a texture (IDs "
                                                             "provided: " +
                                                             std::to_string(uniform.GetIdCount()) + ").");
                }
            }

            for (std::uint32_t j = 0; j < uniform.GetIdCount(); j++) {
                const Core::Rid textureId = uniform.GetId(j);
                Texture *texture = m_TextureOwner.GetOrNull(textureId);

                RUNIC_ERR_FAIL_NULL_V_MSG(texture, UniformSetId(),
                                          "InputAttachment (binding: " + std::to_string(uniform.binding) +
                                              ", index " + std::to_string(j) + ") is not a valid texture.");

                RUNIC_ERR_FAIL_COND_V_MSG(!(texture->usageFlags & Usage(TextureUsage::Sampling)), UniformSetId(),
                                          "InputAttachment (binding: " + std::to_string(uniform.binding) +
                                              ", index " + std::to_string(j) +
                                              ") needs the TEXTURE_USAGE_SAMPLING_BIT usage flag set in order to be "
                                              "used as uniform.");

                RUNIC_ASSERT(!texture->owner.IsValid() || m_TextureOwner.GetOrNull(texture->owner));

                driverUniform.ids.push_back(texture->driverId.id);
                CheckTransferWorkerTexture(texture);
            }
        } break;
        case UniformType::AccelerationStructure: {
            RUNIC_ERR_FAIL_COND_V_MSG(uniform.GetIdCount() != kSingleUniformElement, UniformSetId(),
                                      "Acceleration structure supplied (binding: " + std::to_string(uniform.binding) +
                                          ") must provide one ID (" + std::to_string(uniform.GetIdCount()) +
                                          " provided).");

            const Core::Rid accelId = uniform.GetId(kOnlyId);
            AccelerationStructure *accel = m_AccelerationStructureOwner.GetOrNull(accelId);
            RUNIC_ERR_FAIL_NULL_V_MSG(accel, UniformSetId(),
                                      "Acceleration Structure supplied (binding: " + std::to_string(uniform.binding) +
                                          ") is invalid.");

            if (accel->drawTracker != nullptr) {
                drawTrackers.push_back(accel->drawTracker);
                // Acceleration structure is never going to be writable from raytracing shaders
                drawTrackersUsage.push_back(RenderGraph::ResourceUsage::AccelerationStructureRead);
            }

            driverUniform.ids.push_back(accel->driverId.id);
            accelerationStructures.push_back(accelId);
        } break;
        default: {
        }
        }
    }

    const DriverUniformSetId driverUniformSet = m_Driver->UniformSetCreate(driverUniforms, shader->driverId, shaderSet,
                                                                           linearPool ? m_Frame : kNoLinearPool);
    RUNIC_ERR_FAIL_COND_V(!driverUniformSet, UniformSetId());

    UniformSet uniformSet;
    uniformSet.driverId = driverUniformSet;
    uniformSet.format = shader->setFormats[shaderSet];
    uniformSet.attachableTextures = attachableTextures;
    uniformSet.drawTrackers = drawTrackers;
    uniformSet.drawTrackersUsage = drawTrackersUsage;
    uniformSet.untrackedUsage = untrackedUsage;
    uniformSet.sharedTexturesToUpdate = sharedTexturesToUpdate;
    uniformSet.pendingClearTextures = pendingClearTextures;
    uniformSet.accelerationStructures = accelerationStructures;
    uniformSet.shaderSet = shaderSet;
    uniformSet.shaderId = shaderId;
    uniformSet.isLinearPool = linearPool;

    // Store the original uniforms so the set can be re-created if a texture is replaced.
    uniformSet.boundUniforms.resize(uniformCount);
    for (std::uint32_t i = 0; i < uniformCount; i++) {
        uniformSet.boundUniforms[i] = uniforms[i];
    }

    const UniformSetId id(m_UniformSetOwner.MakeRid(uniformSet));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));
    // Add dependencies.
    AddDependency(id, shaderId);
    for (std::uint32_t i = 0; i < uniformCount; i++) {
        const Uniform &uniform = uniforms[i];
        const int idCount = static_cast<int>(uniform.GetIdCount());
        for (int j = 0; j < idCount; j++) {
            AddDependency(id, uniform.GetId(static_cast<std::uint32_t>(j)));
        }
    }

    return id;
}

bool RenderingDevice::UniformSetIsValid(UniformSetId uniformSet) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    return m_UniformSetOwner.Owns(uniformSet);
}

void RenderingDevice::UniformSetSetInvalidationCallback(UniformSetId uniformSet, InvalidationCallback callback,
                                                        void *userdata) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    UniformSet *us = m_UniformSetOwner.GetOrNull(uniformSet);
    RUNIC_ERR_FAIL_NULL(us);
    us->invalidatedCallback = callback;
    us->invalidatedCallbackUserdata = userdata;
}

bool RenderingDevice::UniformSetsHaveLinearPools() const {
    return m_Driver->UniformSetsHaveLinearPools();
}

/*******************/
/**** PIPELINES ****/
/*******************/

namespace {

// The bits of a shader's vertex input mask: one per input location.
constexpr std::uint32_t kVertexInputMaskBits = std::numeric_limits<std::uint64_t>::digits;
// Godot's primitive_divisor and primitive_minimum, by PrimitiveTopology: how many indices make a primitive, and the
// fewest a draw needs.
constexpr std::uint32_t kPrimitiveDivisor[kPrimitiveTopologyCount] = {1, 2, 1, 1, 1, 3, 1, 1, 1, 1, 1};
constexpr std::uint32_t kPrimitiveMinimum[kPrimitiveTopologyCount] = {
    1,
    2,
    2,
    2,
    2,
    3,
    3,
    3,
    3,
    3,
    1,
};
// The pipeline's shader groups start with the ray generation ones.
constexpr std::uint32_t kRaygenGroupOffset = 0;

// Godot's hash_murmur3_one_64 (core/templates/hashfuncs.h), from Core.
using Core::HashMurmur3One64;

} // namespace

RenderPipelineId RenderingDevice::RenderPipelineCreate(
    ShaderId shaderId, FramebufferFormatId framebufferFormat, VertexFormatId vertexFormat,
    PrimitiveTopology renderPrimitive, const PipelineRasterizationState &rasterizationState,
    const PipelineMultisampleState &multisampleState, const PipelineDepthStencilState &depthStencilState,
    const PipelineColorBlendState &blendState, PipelineDynamicState dynamicStateFlags, std::uint32_t forRenderPass,
    const std::vector<PipelineSpecializationConstant> &specializationConstants) {
    // Needs a shader.
    Shader *shader = m_ShaderOwner.GetOrNull(shaderId);
    RUNIC_ERR_FAIL_NULL_V(shader, RenderPipelineId());
    RUNIC_ERR_FAIL_COND_V_MSG(shader->pipelineType != PipelineType::Rasterization, RenderPipelineId(),
                              "Only render shaders can be used in render pipelines");

    // Validate pre-raster shader. One of stages must be vertex shader or mesh shader (not implemented yet).
    RUNIC_ERR_FAIL_COND_V_MSG(!HasFlag(shader->stageBits, PipelineStages::VertexShader), RenderPipelineId(),
                              "Pre-raster shader (vertex shader) is not provided for pipeline creation.");

    FramebufferFormat fbFormat;
    {
        ThreadSafeLock threadSafeMethod(m_ThreadSafe);

        if (framebufferFormat == kInvalidId) {
            // If nothing provided, use an empty one (no attachments).
            framebufferFormat = FramebufferFormatCreate(std::vector<AttachmentFormat>());
        }
        RUNIC_ERR_FAIL_COND_V(!m_FramebufferFormats.contains(framebufferFormat), RenderPipelineId());
        fbFormat = m_FramebufferFormats[framebufferFormat];
    }

    // Validate shader vs. framebuffer.
    {
        RUNIC_ERR_FAIL_COND_V_MSG(forRenderPass >= std::uint32_t(fbFormat.e->first.passes.size()), RenderPipelineId(),
                                  "Render pass requested for pipeline creation (" + std::to_string(forRenderPass) +
                                      ") is out of bounds");
        const FramebufferPass &pass = fbFormat.e->first.passes[forRenderPass];
        std::uint32_t outputMask = 0;
        for (std::uint32_t i = 0; i < pass.colorAttachments.size(); i++) {
            if (pass.colorAttachments[i] != kAttachmentUnused) {
                outputMask |= 1u << i;
            }
        }
        RUNIC_ERR_FAIL_COND_V_MSG(shader->fragmentOutputMask != outputMask, RenderPipelineId(),
                                  "Mismatch fragment shader output mask (" +
                                      std::to_string(shader->fragmentOutputMask) +
                                      ") and framebuffer color output mask (" + std::to_string(outputMask) +
                                      ") when binding both in render pipeline.");
    }

    DriverVertexFormatId driverVertexFormat;
    if (vertexFormat != kInvalidId) {
        // Uses vertices, else it does not.
        const VertexDescriptionCache *vd;
        {
            ThreadSafeLock threadSafeMethod(m_ThreadSafe);
            const auto vertexFormatIt = m_VertexFormats.find(vertexFormat);
            vd = vertexFormatIt != m_VertexFormats.end() ? &vertexFormatIt->second : nullptr;
        }
        RUNIC_ERR_FAIL_NULL_V(vd, RenderPipelineId());

        driverVertexFormat = vd->driverId;

        // Validate with inputs.
        for (std::uint32_t i = 0; i < kVertexInputMaskBits; i++) {
            if (!(shader->vertexInputMask & ((std::uint64_t)1) << i)) {
                continue;
            }
            bool found = false;
            for (std::size_t j = 0; j < vd->vertexFormats.size(); j++) {
                if (vd->vertexFormats[j].location == i) {
                    found = true;
                    break;
                }
            }

            RUNIC_ERR_FAIL_COND_V_MSG(!found, RenderPipelineId(),
                                      "Shader vertex input location (" + std::to_string(i) +
                                          ") not provided in vertex input description for pipeline creation.");
        }

    } else {
        RUNIC_ERR_FAIL_COND_V_MSG(shader->vertexInputMask != kNoVertexInputMask, RenderPipelineId(),
                                  "Shader contains vertex inputs, but no vertex input description was provided for "
                                  "pipeline creation.");
    }

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(renderPrimitive), kPrimitiveTopologyCount, RenderPipelineId());

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(rasterizationState.cullMode), kCullModeCount, RenderPipelineId());

    if (multisampleState.sampleMask.size()) {
        // Use sample mask.
        RUNIC_ERR_FAIL_COND_V((int)TextureSamplesCount(multisampleState.sampleCount) !=
                                  (int)multisampleState.sampleMask.size(),
                              RenderPipelineId());
    }

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.depthCompareOperator), kCompareOpCount,
                           RenderPipelineId());

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.frontOp.fail), kStencilOpCount,
                           RenderPipelineId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.frontOp.pass), kStencilOpCount,
                           RenderPipelineId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.frontOp.depthFail), kStencilOpCount,
                           RenderPipelineId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.frontOp.compare), kCompareOpCount,
                           RenderPipelineId());

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.backOp.fail), kStencilOpCount,
                           RenderPipelineId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.backOp.pass), kStencilOpCount,
                           RenderPipelineId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.backOp.depthFail), kStencilOpCount,
                           RenderPipelineId());
    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(depthStencilState.backOp.compare), kCompareOpCount,
                           RenderPipelineId());

    RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(blendState.logicOp), kLogicOpCount, RenderPipelineId());

    const FramebufferPass &pass = fbFormat.e->first.passes[forRenderPass];
    RUNIC_ERR_FAIL_COND_V(blendState.attachments.size() < pass.colorAttachments.size(), RenderPipelineId());
    for (std::size_t i = 0; i < pass.colorAttachments.size(); i++) {
        if (pass.colorAttachments[i] != kAttachmentUnused) {
            RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(blendState.attachments[i].srcColorBlendFactor),
                                   kBlendFactorCount, RenderPipelineId());
            RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(blendState.attachments[i].dstColorBlendFactor),
                                   kBlendFactorCount, RenderPipelineId());
            RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(blendState.attachments[i].colorBlendOp), kBlendOpCount,
                                   RenderPipelineId());

            RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(blendState.attachments[i].srcAlphaBlendFactor),
                                   kBlendFactorCount, RenderPipelineId());
            RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(blendState.attachments[i].dstAlphaBlendFactor),
                                   kBlendFactorCount, RenderPipelineId());
            RUNIC_ERR_FAIL_INDEX_V(static_cast<std::size_t>(blendState.attachments[i].alphaBlendOp), kBlendOpCount,
                                   RenderPipelineId());
        }
    }

    for (std::size_t i = 0; i < shader->specializationConstants.size(); i++) {
        const ShaderSpecializationConstant &sc = shader->specializationConstants[i];
        for (std::size_t j = 0; j < specializationConstants.size(); j++) {
            const PipelineSpecializationConstant &psc = specializationConstants[j];
            if (psc.constantId == sc.constantId) {
                RUNIC_ERR_FAIL_COND_V_MSG(psc.type != sc.type, RenderPipelineId(),
                                          "Specialization constant provided for id (" + std::to_string(sc.constantId) +
                                              ") is of the wrong type.");
                break;
            }
        }
    }

    RenderPipeline pipeline;
    pipeline.driverId = m_Driver->RenderPipelineCreate(
        shader->driverId, driverVertexFormat, renderPrimitive, rasterizationState, multisampleState, depthStencilState,
        blendState, pass.colorAttachments, dynamicStateFlags, fbFormat.renderPass, forRenderPass,
        specializationConstants);

    // Don't print error when it's expected.
    if (!pipeline.driverId && m_Driver->GetDriverWorkarounds().dontPrintOnRenderPipelineCreationFailure)
        [[unlikely]] {
        return RenderPipelineId();
    }

    RUNIC_ERR_FAIL_COND_V(!pipeline.driverId, RenderPipelineId());

    if (m_PipelineCacheEnabled) {
        UpdatePipelineCache();
    }

    pipeline.shader = shaderId;
    pipeline.shaderDriverId = shader->driverId;
    pipeline.shaderLayoutHash = shader->layoutHash;
    pipeline.setFormats = shader->setFormats;
    pipeline.pushConstantSize = shader->pushConstantSize;
    pipeline.stageBits = shader->stageBits;

    // Godot keeps these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    pipeline.validation.dynamicState = Raw(dynamicStateFlags);
    pipeline.validation.framebufferFormat = framebufferFormat;
    pipeline.validation.renderPass = forRenderPass;
    pipeline.validation.vertexFormat = vertexFormat;
    pipeline.validation.usesRestartIndices = renderPrimitive == PrimitiveTopology::TriangleStripWithRestartIndex;
    pipeline.validation.primitiveDivisor = kPrimitiveDivisor[static_cast<std::size_t>(renderPrimitive)];
    pipeline.validation.primitiveMinimum = kPrimitiveMinimum[static_cast<std::size_t>(renderPrimitive)];

    // Create ID to associate with this pipeline.
    const RenderPipelineId id(m_RenderPipelineOwner.MakeRid(pipeline));
    {
        ThreadSafeLock threadSafeMethod(m_ThreadSafe);

        SetResourceName(id, "RID:" + std::to_string(id.GetId()));
        // Now add all the dependencies.
        AddDependency(id, shaderId);
    }

    return id;
}

bool RenderingDevice::RenderPipelineIsValid(RenderPipelineId pipeline) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    return m_RenderPipelineOwner.Owns(pipeline);
}

ComputePipelineId RenderingDevice::ComputePipelineCreate(
    ShaderId shaderId, const std::vector<PipelineSpecializationConstant> &specializationConstants) {
    Shader *shader;

    {
        ThreadSafeLock threadSafeMethod(m_ThreadSafe);

        // Needs a shader.
        shader = m_ShaderOwner.GetOrNull(shaderId);
        RUNIC_ERR_FAIL_NULL_V(shader, ComputePipelineId());

        RUNIC_ERR_FAIL_COND_V_MSG(shader->pipelineType != PipelineType::Compute, ComputePipelineId(),
                                  "Non-compute shaders can't be used in compute pipelines");
    }

    for (std::size_t i = 0; i < shader->specializationConstants.size(); i++) {
        const ShaderSpecializationConstant &sc = shader->specializationConstants[i];
        for (std::size_t j = 0; j < specializationConstants.size(); j++) {
            const PipelineSpecializationConstant &psc = specializationConstants[j];
            if (psc.constantId == sc.constantId) {
                RUNIC_ERR_FAIL_COND_V_MSG(psc.type != sc.type, ComputePipelineId(),
                                          "Specialization constant provided for id (" + std::to_string(sc.constantId) +
                                              ") is of the wrong type.");
                break;
            }
        }
    }

    ComputePipeline pipeline;
    pipeline.driverId = m_Driver->ComputePipelineCreate(shader->driverId, specializationConstants);
    RUNIC_ERR_FAIL_COND_V(!pipeline.driverId, ComputePipelineId());

    if (m_PipelineCacheEnabled) {
        UpdatePipelineCache();
    }

    pipeline.shader = shaderId;
    pipeline.shaderDriverId = shader->driverId;
    pipeline.shaderLayoutHash = shader->layoutHash;
    pipeline.setFormats = shader->setFormats;
    pipeline.pushConstantSize = shader->pushConstantSize;
    for (std::size_t axis = 0; axis < kComputeAxes; axis++) {
        pipeline.localGroupSize[axis] = shader->computeLocalSize[axis];
    }

    // Create ID to associate with this pipeline.
    const ComputePipelineId id(m_ComputePipelineOwner.MakeRid(pipeline));
    {
        ThreadSafeLock threadSafeMethod(m_ThreadSafe);

        SetResourceName(id, "RID:" + std::to_string(id.GetId()));
        // Now add all the dependencies.
        AddDependency(id, shaderId);
    }

    return id;
}

bool RenderingDevice::ComputePipelineIsValid(ComputePipelineId pipeline) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    return m_ComputePipelineOwner.Owns(pipeline);
}

Core::Result<void> RenderingDevice::RaytracingPipelineCreateSbtBuffer(DriverRaytracingPipelineId raytracingPipeline,
                                                                      std::uint32_t raygenShaderCount,
                                                                      std::uint32_t missShaderCount,
                                                                      Buffer &sbtBuffer) {
    // Ray generation and miss shader group handles are placed next to each other in the same buffer.

    const std::uint32_t shaderGroupHandleSize =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupHandleSize));
    const std::uint32_t shaderGroupHandleAlignment =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupHandleAlignment));
    const std::uint32_t shaderGroupBaseAlignment =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupBaseAlignment));

    const std::uint32_t shaderGroupStride = Stepify(shaderGroupHandleSize, shaderGroupHandleAlignment);
    const std::uint32_t raygenShaderGroupStride = Stepify(shaderGroupStride, shaderGroupBaseAlignment);

    // Make sure to reserve a full base-aligned slot for every raygen shader.
    const std::uint32_t raygenSbtSize = raygenShaderCount * raygenShaderGroupStride;
    const std::uint32_t missSbtOffset = Stepify(raygenSbtSize, shaderGroupBaseAlignment);
    // Reserve handle-aligned slots for miss shaders.
    const std::uint32_t missSbtSize = missShaderCount * shaderGroupStride;

    sbtBuffer.size = missSbtOffset + missSbtSize;
    sbtBuffer.driverId = m_Driver->BufferCreate(
        sbtBuffer.size,
        DriverBufferUsage::TransferTo | DriverBufferUsage::ShaderBindingTable | DriverBufferUsage::DeviceAddress,
        MemoryAllocationType::Gpu, m_FramesDrawn);
    RUNIC_ERR_FAIL_COND_V(!sbtBuffer.driverId, ErrCantCreate());

    thread_local std::vector<std::uint8_t> sbtData;
    sbtData.resize(sbtBuffer.size);

    thread_local std::vector<std::uint32_t> raygenShaderGroupIndices;
    raygenShaderGroupIndices.resize(raygenShaderCount);
    for (std::uint32_t i = 0; i < raygenShaderCount; i++) {
        raygenShaderGroupIndices[i] = i;
    }
    bool success = m_Driver->RaytracingPipelineGetShaderGroupHandles(
        raytracingPipeline, kRaygenGroupOffset, raygenShaderGroupIndices, sbtData.data(), raygenShaderGroupStride);
    if (!success) [[unlikely]] {
        m_Driver->BufferFree(sbtBuffer.driverId);
        RUNIC_ERR_FAIL_V(ErrCantCreate());
    }

    thread_local std::vector<std::uint32_t> missShaderGroupIndices;
    missShaderGroupIndices.resize(missShaderCount);
    for (std::uint32_t i = 0; i < missShaderCount; i++) {
        missShaderGroupIndices[i] = i;
    }
    success = m_Driver->RaytracingPipelineGetShaderGroupHandles(raytracingPipeline, raygenShaderCount,
                                                                missShaderGroupIndices, sbtData.data() + missSbtOffset,
                                                                shaderGroupStride);
    if (!success) [[unlikely]] {
        m_Driver->BufferFree(sbtBuffer.driverId);
        RUNIC_ERR_FAIL_V(ErrCantCreate());
    }

    const Core::Result<void> err = BufferInitialize(&sbtBuffer, sbtData);
    if (!err) [[unlikely]] {
        m_Driver->BufferFree(sbtBuffer.driverId);
        RUNIC_ERR_FAIL_V(err);
    }

    m_BufferMemory.fetch_add(sbtBuffer.size);

    return {};
}

RaytracingPipelineId RenderingDevice::RaytracingPipelineCreate(std::span<const Renderer::PipelineShader> raygenShaders,
                                                               std::span<const Renderer::PipelineShader> missShaders,
                                                               std::span<const Renderer::HitGroup> hitGroupsIn,
                                                               std::uint32_t maxTraceRecursionDepth) {
    RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::RaytracingPipeline) && !HasFeature(Feature::RayQuery),
                              RaytracingPipelineId(),
                              "The current rendering device has neither raytracing pipeline nor ray query support.");

    struct PipelineShaderKey : Renderer::PipelineShader {
        ShaderStage shaderStage = {};

        std::uint32_t Hash() const {
            std::uint32_t h = HashMurmur3One64(shader.GetId());
            h = HashMurmur3One32(static_cast<std::uint32_t>(shaderStage), h);

            for (std::uint32_t i = 0; i < specializationConstants.size(); i++) {
                const PipelineSpecializationConstant &specializationConstant = specializationConstants[i];
                h = HashMurmur3One32(static_cast<std::uint32_t>(specializationConstant.type), h);
                h = HashMurmur3One32(specializationConstant.constantId, h);
                h = HashMurmur3One32(specializationConstant.intValue, h);
            }

            return HashFmix32(h);
        }

        bool operator==(const PipelineShaderKey &rhs) const {
            if (shader != rhs.shader) {
                return false;
            }
            if (shaderStage != rhs.shaderStage) {
                return false;
            }
            if (specializationConstants != rhs.specializationConstants) {
                return false;
            }
            return true;
        }
    };
    struct PipelineShaderKeyHash {
        std::size_t operator()(const PipelineShaderKey &key) const { return key.Hash(); }
    };

    thread_local std::vector<PipelineShader> shaders;
    thread_local std::unordered_map<PipelineShaderKey, std::uint32_t, PipelineShaderKeyHash> shaderIndices;
    thread_local std::vector<std::uint32_t> raygenAndMissShaderIndices;
    thread_local std::vector<HitGroup> hitGroups;
    shaders.clear();
    shaderIndices.clear();
    raygenAndMissShaderIndices.clear();
    hitGroups.clear();

    Core::Rid layoutDefiningShaderRid;
    Shader *layoutDefiningShader = nullptr;

    auto getShaderIndex = [&](const Renderer::PipelineShader &pipelineShader,
                              ShaderStage shaderStage) -> std::uint32_t {
        PipelineShaderKey shaderKey;
        shaderKey.shader = pipelineShader.shader;
        shaderKey.specializationConstants = pipelineShader.specializationConstants;
        shaderKey.shaderStage = shaderStage;

        std::uint32_t &index = shaderIndices[shaderKey];
        if (!index) {
            Shader *shader = m_ShaderOwner.GetOrNull(pipelineShader.shader);
            RUNIC_ERR_FAIL_NULL_V(shader, kNoShaderIndex);
            RUNIC_ERR_FAIL_COND_V_MSG(shader->pipelineType != PipelineType::Raytracing, kNoShaderIndex,
                                      "Only raytracing shaders can be used in raytracing pipelines.");
            RUNIC_ERR_FAIL_COND_V_MSG(!HasFlag(shader->stagesBits, StageBit(shaderStage)), kNoShaderIndex,
                                      "Shader does not contain the required stage.");

            for (std::size_t i = 0; i < shader->specializationConstants.size(); i++) {
                const ShaderSpecializationConstant &sc = shader->specializationConstants[i];
                for (std::size_t j = 0; j < pipelineShader.specializationConstants.size(); j++) {
                    const PipelineSpecializationConstant &psc = pipelineShader.specializationConstants[j];
                    if (psc.constantId == sc.constantId) {
                        RUNIC_ERR_FAIL_COND_V_MSG(psc.type != sc.type, kNoShaderIndex,
                                                  "Specialization constant provided for id (" +
                                                      std::to_string(sc.constantId) + ") is of the wrong type.");
                        break;
                    }
                }
            }

            if (layoutDefiningShader) {
                bool compatibleLayout = true;

                for (std::size_t i = 0; i < std::min(layoutDefiningShader->setFormats.size(), shader->setFormats.size());
                     i++) {
                    if (layoutDefiningShader->setFormats[i] != shader->setFormats[i]) {
                        compatibleLayout = false;
                        break;
                    }
                }

                if (layoutDefiningShader->pushConstantSize != shader->pushConstantSize ||
                    layoutDefiningShader->pushConstantStages != shader->pushConstantStages) {
                    compatibleLayout = false;
                }

                RUNIC_ERR_FAIL_COND_V_MSG(!compatibleLayout, kNoShaderIndex, "All shaders must have compatible layouts.");
            }

            if (!layoutDefiningShader || layoutDefiningShader->setFormats.size() < shader->setFormats.size()) {
                layoutDefiningShaderRid = pipelineShader.shader;
                layoutDefiningShader = shader;
            }

            index = static_cast<std::uint32_t>(shaders.size()) + 1;

            PipelineShader rddShader;
            rddShader.shader = shader->driverId;
            rddShader.shaderStage = shaderStage;
            rddShader.specializationConstants = pipelineShader.specializationConstants;
            shaders.push_back(rddShader);
        }

        return index - 1;
    };

    for (std::size_t i = 0; i < raygenShaders.size(); i++) {
        const std::uint32_t raygenShaderIndex = getShaderIndex(raygenShaders[i], ShaderStage::Raygen);
        RUNIC_ERR_FAIL_COND_V(raygenShaderIndex == kNoShaderIndex, RaytracingPipelineId());

        raygenAndMissShaderIndices.push_back(raygenShaderIndex);
    }

    for (std::size_t i = 0; i < missShaders.size(); i++) {
        const std::uint32_t missShaderIndex = getShaderIndex(missShaders[i], ShaderStage::Miss);
        RUNIC_ERR_FAIL_COND_V(missShaderIndex == kNoShaderIndex, RaytracingPipelineId());

        raygenAndMissShaderIndices.push_back(missShaderIndex);
    }

    for (std::size_t i = 0; i < hitGroupsIn.size(); i++) {
        const Renderer::HitGroup &hitGroup = hitGroupsIn[i];

        HitGroup rddHitGroup;

        if (hitGroup.closestHitShader.IsValid()) {
            rddHitGroup.closestHitShaderIndex = getShaderIndex(hitGroup.closestHitShader, ShaderStage::ClosestHit);
            RUNIC_ERR_FAIL_COND_V(rddHitGroup.closestHitShaderIndex == kNoShaderIndex, RaytracingPipelineId());
        }

        if (hitGroup.anyHitShader.IsValid()) {
            rddHitGroup.anyHitShaderIndex = getShaderIndex(hitGroup.anyHitShader, ShaderStage::AnyHit);
            RUNIC_ERR_FAIL_COND_V(rddHitGroup.anyHitShaderIndex == kNoShaderIndex, RaytracingPipelineId());
        }

        if (hitGroup.intersectionShader.IsValid()) {
            rddHitGroup.intersectionShaderIndex =
                getShaderIndex(hitGroup.intersectionShader, ShaderStage::Intersection);
            RUNIC_ERR_FAIL_COND_V(rddHitGroup.intersectionShaderIndex == kNoShaderIndex, RaytracingPipelineId());
        }

        hitGroups.push_back(rddHitGroup);
    }

    RUNIC_ERR_FAIL_NULL_V(layoutDefiningShader, RaytracingPipelineId());

    RaytracingPipeline pipeline;
    pipeline.driverId = m_Driver->RaytracingPipelineCreate(
        shaders, std::span<const std::uint32_t>(raygenAndMissShaderIndices.data(), raygenShaders.size()),
        std::span<const std::uint32_t>(raygenAndMissShaderIndices.data() + raygenShaders.size(), missShaders.size()),
        hitGroups, maxTraceRecursionDepth, layoutDefiningShader->driverId);

    RUNIC_ERR_FAIL_COND_V(!pipeline.driverId, RaytracingPipelineId());

    if (m_PipelineCacheEnabled) {
        UpdatePipelineCache();
    }

    pipeline.layoutDefiningShader = layoutDefiningShaderRid;
    pipeline.layoutDefiningShaderDriverId = layoutDefiningShader->driverId;
    pipeline.layoutDefiningShaderLayoutHash = layoutDefiningShader->layoutHash;
    pipeline.setFormats = layoutDefiningShader->setFormats;
    pipeline.pushConstantSize = layoutDefiningShader->pushConstantSize;

    const Core::Result<void> err = RaytracingPipelineCreateSbtBuffer(
        pipeline.driverId, static_cast<std::uint32_t>(raygenShaders.size()),
        static_cast<std::uint32_t>(missShaders.size()), pipeline.sbtBuffer);
    if (!err) [[unlikely]] {
        m_Driver->RaytracingPipelineFree(pipeline.driverId);
        RUNIC_ERR_FAIL_V(RaytracingPipelineId());
    }

    pipeline.raygenShaderCount = static_cast<std::uint32_t>(raygenShaders.size());
    pipeline.missShaderCount = static_cast<std::uint32_t>(missShaders.size());
    pipeline.hitGroupCount = static_cast<std::uint32_t>(hitGroupsIn.size());

    // Create ID to associate with this pipeline.
    const RaytracingPipelineId id(m_RaytracingPipelineOwner.MakeRid(pipeline));
    SetResourceName(id, "RID:" + std::to_string(id.GetId()));

    // Now add all the dependencies.
    for (std::size_t i = 0; i < raygenShaders.size(); i++) {
        AddDependency(id, raygenShaders[i].shader);
    }
    for (std::size_t i = 0; i < missShaders.size(); i++) {
        AddDependency(id, missShaders[i].shader);
    }
    for (std::size_t i = 0; i < hitGroupsIn.size(); i++) {
        const Renderer::HitGroup &hitGroup = hitGroupsIn[i];

        if (hitGroup.closestHitShader.IsValid()) {
            AddDependency(id, hitGroup.closestHitShader.shader);
        }

        if (hitGroup.anyHitShader.IsValid()) {
            AddDependency(id, hitGroup.anyHitShader.shader);
        }

        if (hitGroup.intersectionShader.IsValid()) {
            AddDependency(id, hitGroup.intersectionShader.shader);
        }
    }

    return id;
}

bool RenderingDevice::RaytracingPipelineIsValid(RaytracingPipelineId pipeline) {
    return m_RaytracingPipelineOwner.Owns(pipeline);
}

/****************/
/**** SCREEN ****/
/****************/

namespace {

// Godot's floor on the swap chain image count: two images at least.
constexpr std::uint32_t kMinSwapChainImageCount = 2;
// Godot's ERR_CANT_CREATE as a number: screen_get_pre_rotation_degrees returns it as the degrees when the screen has
// no swap chain (a Godot bug, kept: the caller receives 20 degrees).
constexpr int kGodotErrCantCreateCode = 20;
// Godot's one draw list at a time: its id is the id type alone.
constexpr DrawListId kDrawListId = static_cast<DrawListId>(IdType::DrawList) << kIdBaseShift;
// A screen's draw list clears its one attachment, the swap chain image.
constexpr RenderGraph::AttachmentOperation kScreenAttachmentOperations[] = {RenderGraph::AttachmentOperation::Clear};
// Godot's FixedVector<…, 32>: what one bind of vertex buffers holds without allocating.
constexpr std::size_t kVertexBufferBindCapacity = 32;
// Godot's sizes of one indirect draw's arguments: VkDrawIndexedIndirectCommand and VkDrawIndirectCommand.
constexpr std::uint32_t kDrawIndexedIndirectCommandSize = 20;
constexpr std::uint32_t kDrawIndirectCommandSize = 16;
// No uniform set format: the pipeline expects nothing in the set, or nothing was bound to it.
constexpr std::uint32_t kNoSetFormat = 0;
// Godot's UINT32_MAX first invalid set: every bound set stays valid.
constexpr std::uint32_t kAllSetsValid = std::numeric_limits<std::uint32_t>::max();
// An indexed draw starts at the index array's first index.
constexpr std::uint32_t kFirstIndex = 0;
// The procedural vertex count of a draw that reads its vertices from the bound vertex array.
constexpr std::uint32_t kNoProceduralVertices = 0;

// Godot's Rect2's operator Rect2i: each value truncated toward zero.
Math::Rect2i ToRect2i(const Math::Rect &rect) {
    return Math::Rect2i(Math::IVec2(rect.position), Math::IVec2(rect.size));
}

// Godot's FixedVector::resize_initialized: past the capacity it logs and keeps the vector as it is.
template <class T, std::size_t N> void ResizeInitialized(Core::FixedVector<T, N> &vector, std::size_t size) {
    if (size > vector.Size()) {
        RUNIC_ERR_FAIL_COND(size > N);
        while (vector.Size() < size) {
            vector.TryPushBack(T());
        }
    } else {
        while (vector.Size() > size) {
            vector.PopBack();
        }
    }
}

// Godot's FixedVector::push_back: past the capacity it logs and drops the value.
template <class T, std::size_t N> void PushBack(Core::FixedVector<T, N> &vector, const T &value) {
    RUNIC_ERR_FAIL_COND(!vector.TryPushBack(value));
}

} // namespace

std::uint32_t RenderingDevice::GetSwapChainDesiredCount() const {
    return std::max(kMinSwapChainImageCount, m_Spec.swapchainImageCount);
}

Core::Result<void> RenderingDevice::ScreenCreate(WindowId screen) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const SurfaceId surface = m_Context->SurfaceGetFromWindow(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(!surface, ErrCantCreate(), "A surface was not created for the screen.");

    const auto it = m_ScreenSwapChains.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(it != m_ScreenSwapChains.end(), ErrCantCreate(),
                              "A swap chain was already created for the screen.");

    const DriverSwapChainId swapChain = m_Driver->SwapChainCreate(surface);
    RUNIC_ERR_FAIL_COND_V_MSG(!swapChain, ErrCantCreate(), "Unable to create swap chain.");

    m_ScreenSwapChains[screen] = swapChain;

    return {};
}

Core::Result<void> RenderingDevice::ScreenPrepareForDrawing(WindowId screen) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    // After submitting work, acquire the swapchain image(s).
    const auto it = m_ScreenSwapChains.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(it == m_ScreenSwapChains.end(), ErrCantCreate(),
                              "A swap chain was not created for the screen.");

    // Erase the framebuffer corresponding to this screen from the map in case any of the operations fail.
    m_ScreenFramebuffers.erase(screen);

    // If this frame has already queued this swap chain for presentation, we present it and remove it from the pending
    // list.
    std::uint32_t toPresentIndex = 0;
    while (toPresentIndex < m_Frames[m_Frame].swapChainsToPresent.size()) {
        if (m_Frames[m_Frame].swapChainsToPresent[toPresentIndex] == it->second) {
            const DriverSwapChainId swapChains[] = {it->second};
            (void)m_Driver->CommandQueueExecuteAndPresent(m_PresentQueue, {}, {}, {}, {}, swapChains);
            m_Frames[m_Frame].swapChainsToPresent.erase(m_Frames[m_Frame].swapChainsToPresent.begin() +
                                                        toPresentIndex);
        } else {
            toPresentIndex++;
        }
    }

    bool resizeRequired = false;
    DriverFramebufferId framebuffer = m_Driver->SwapChainAcquireFramebuffer(m_MainQueue, it->second, resizeRequired);
    if (resizeRequired) {
        // Flush everything so nothing can be using the swap chain before resizing it.
        FlushAndStallForAllFrames();

        const Core::Result<void> err = m_Driver->SwapChainResize(m_MainQueue, it->second, GetSwapChainDesiredCount());
        if (!err) {
            // Resize is allowed to fail silently because the window can be minimized.
            return err;
        }

        framebuffer = m_Driver->SwapChainAcquireFramebuffer(m_MainQueue, it->second, resizeRequired);
    }

    if (!framebuffer) {
        // Some drivers like NVIDIA are fast enough to invalidate the swap chain between resizing and acquisition
        // (GH-94104). This typically occurs during continuous window resizing operations, especially if done quickly.
        // Allow this to fail silently since it has no visual consequences.
        return ErrCantCreate();
    }

    // Store the framebuffer that will be used next to draw to this screen.
    m_ScreenFramebuffers[screen] = framebuffer;
    m_Frames[m_Frame].swapChainsToPresent.push_back(it->second);

    return {};
}

int RenderingDevice::ScreenGetWidth(WindowId screen) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const SurfaceId surface = m_Context->SurfaceGetFromWindow(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(!surface, 0, "A surface was not created for the screen.");
    return static_cast<int>(m_Context->SurfaceGetWidth(surface));
}

int RenderingDevice::ScreenGetHeight(WindowId screen) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const SurfaceId surface = m_Context->SurfaceGetFromWindow(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(!surface, 0, "A surface was not created for the screen.");
    return static_cast<int>(m_Context->SurfaceGetHeight(surface));
}

int RenderingDevice::ScreenGetPreRotationDegrees(WindowId screen) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const auto it = m_ScreenSwapChains.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(it == m_ScreenSwapChains.end(), kGodotErrCantCreateCode,
                              "A swap chain was not created for the screen.");

    return m_Driver->SwapChainGetPreRotationDegrees(it->second);
}

FramebufferFormatId RenderingDevice::ScreenGetFramebufferFormat(WindowId screen) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const auto it = m_ScreenSwapChains.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(it == m_ScreenSwapChains.end(), kInvalidId, "Screen was never prepared.");

    const DataFormat format = m_Driver->SwapChainGetFormat(it->second);
    RUNIC_ERR_FAIL_COND_V(format == DataFormat::Undefined, kInvalidId);

    AttachmentFormat attachment;
    attachment.format = format;
    attachment.samples = TextureSamples::Samples1;
    attachment.usageFlags = Usage(TextureUsage::ColorAttachment);
    std::vector<AttachmentFormat> screenAttachment;
    screenAttachment.push_back(attachment);
    return const_cast<RenderingDevice *>(this)->FramebufferFormatCreate(screenAttachment);
}

ColorSpace RenderingDevice::ScreenGetColorSpace(WindowId screen) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const auto it = m_ScreenSwapChains.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(it == m_ScreenSwapChains.end(), kNoColorSpace, "Screen was never prepared.");

    const ColorSpace colorSpace = m_Driver->SwapChainGetColorSpace(it->second);
    RUNIC_ERR_FAIL_COND_V_MSG(colorSpace == kNoColorSpace, kNoColorSpace, "Unknown color space.");
    return colorSpace;
}

bool RenderingDevice::ScreenGetHdrOutputSupported(WindowId screen) const {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const auto it = m_ScreenSwapChains.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(it == m_ScreenSwapChains.end(), false, "Screen was never prepared.");

    return m_Driver->SwapChainGetHdrOutputSupported(it->second);
}

Core::Result<void> RenderingDevice::ScreenFree(WindowId screen) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    const auto it = m_ScreenSwapChains.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(it == m_ScreenSwapChains.end(), ErrFailed(), "Screen was never created.");

    // Flush everything so nothing can be using the swap chain before erasing it.
    FlushAndStallForAllFrames();

    const WindowId erasedScreen = it->first;
    const DriverSwapChainId swapChain = it->second;
    m_Driver->SwapChainFree(swapChain);
    m_ScreenFramebuffers.erase(erasedScreen);
    m_ScreenSwapChains.erase(erasedScreen);

    return {};
}

/*******************/
/**** DRAW LIST ****/
/*******************/

DrawListId RenderingDevice::DrawListBeginForScreen(WindowId screen, const ClearColor &clearColor) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kInvalidId);

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, kInvalidId, "Only one draw list can be active at the same time.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, kInvalidId,
                              "Only one draw/compute list can be active at the same time.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, kInvalidId,
                              "Only one draw/raytracing list can be active at the same time.");

    const SurfaceId surface = m_Context->SurfaceGetFromWindow(screen);
    const auto scIt = m_ScreenSwapChains.find(screen);
    const auto fbIt = m_ScreenFramebuffers.find(screen);
    RUNIC_ERR_FAIL_COND_V_MSG(!surface, 0, "A surface was not created for the screen.");
    RUNIC_ERR_FAIL_COND_V_MSG(scIt == m_ScreenSwapChains.end(), kInvalidId, "Screen was never prepared.");
    RUNIC_ERR_FAIL_COND_V_MSG(fbIt == m_ScreenFramebuffers.end(), kInvalidId, "Framebuffer was never prepared.");

    const Math::Rect2i viewport = Math::Rect2i(Math::IVec2(0), Math::IVec2(m_Context->SurfaceGetWidth(surface),
                                                                           m_Context->SurfaceGetHeight(surface)));

    DrawListStart(viewport);
    // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_DrawListFramebufferFormat = ScreenGetFramebufferFormat(screen);
    m_DrawListSubpassCount = kEmptyFramebufferSubpasses;

    RenderPassClearValue clearValue;
    clearValue.color = clearColor;
    const RenderPassClearValue clearValues[] = {clearValue};

    const DriverRenderPassId renderPass = m_Driver->SwapChainGetRenderPass(scIt->second);
    m_DrawGraph.AddDrawListBegin(renderPass, fbIt->second, viewport, kScreenAttachmentOperations, clearValues,
                                 PipelineStages::ColorAttachmentOutput, Raw(BreadcrumbMarker::BlitPass),
                                 m_SplitSwapchainIntoItsOwnCmdBuffer);

    m_DrawGraph.AddDrawListSetViewport(viewport);
    m_DrawGraph.AddDrawListSetScissor(viewport);

    return kDrawListId;
}

DrawListId RenderingDevice::DrawListBegin(FramebufferId framebufferId, DrawFlags drawFlags,
                                          std::span<const ClearColor> clearColorValues, float clearDepthValue,
                                          std::uint32_t clearStencilValue, const Math::Rect &region,
                                          std::uint32_t breadcrumb) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kInvalidId);

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, kInvalidId, "Only one draw list can be active at the same time.");

    Framebuffer *framebuffer = m_FramebufferOwner.GetOrNull(framebufferId);
    RUNIC_ERR_FAIL_NULL_V(framebuffer, kInvalidId);

    const FramebufferFormatKey *framebufferKey;
    {
        ThreadSafeLock threadSafeMethod(m_ThreadSafe);
        framebufferKey = &m_FramebufferFormats[framebuffer->formatId].e->first;
    }

    Math::IVec2 viewportOffset(0);
    Math::IVec2 viewportSize(framebuffer->size);

    if (region != Math::Rect() && region != Math::Rect{Math::Vec2(0.0f), Math::Vec2(viewportSize)}) {
        // Check custom region.
        const Math::Rect2i viewport(viewportOffset, viewportSize);
        const Math::Rect2i regioni = ToRect2i(region);
        if (!((regioni.position.x >= viewport.position.x) && (regioni.position.y >= viewport.position.y) &&
              ((regioni.position.x + regioni.size.x) <= (viewport.position.x + viewport.size.x)) &&
              ((regioni.position.y + regioni.size.y) <= (viewport.position.y + viewport.size.y)))) {
            RUNIC_ERR_FAIL_V_MSG(kInvalidId,
                                 "When supplying a custom region, it must be contained within the framebuffer rectangle");
        }

        viewportOffset = regioni.position;
        viewportSize = regioni.size;
    }

    thread_local std::vector<RenderGraph::AttachmentOperation> operations;
    thread_local std::vector<RenderPassClearValue> clearValues;
    thread_local std::vector<RenderGraph::ResourceTracker *> resourceTrackers;
    thread_local std::vector<RenderGraph::ResourceUsage> resourceUsages;
    PipelineStages stages = PipelineStages::None;
    operations.resize(framebuffer->textureIds.size());
    clearValues.resize(framebuffer->textureIds.size());
    resourceTrackers.clear();
    resourceUsages.clear();
    stages = PipelineStages::None;

    std::uint32_t colorIndex = 0;
    for (std::size_t i = 0; i < framebuffer->textureIds.size(); i++) {
        const Core::Rid textureRid = framebuffer->textureIds[i];
        Texture *texture = m_TextureOwner.GetOrNull(textureRid);
        if (texture == nullptr) {
            operations[i] = RenderGraph::AttachmentOperation::Default;
            clearValues[i] = RenderPassClearValue();
            continue;
        }

        // Clear the texture if the driver requires it during its first use.
        TextureCheckPendingClear(textureRid, texture);

        // Indicate the texture will get modified for the shared texture fallback.
        TextureUpdateSharedFallback(textureRid, texture, kSharedForWriting);

        RenderGraph::AttachmentOperation operation = RenderGraph::AttachmentOperation::Default;
        RenderPassClearValue clearValue;
        if (framebufferKey->vrsAttachment == static_cast<std::int32_t>(i) &&
            (texture->usageFlags & Usage(TextureUsage::VrsAttachment))) {
            resourceTrackers.push_back(texture->drawTracker);
            resourceUsages.push_back(VrsUsageFromMethod(framebufferKey->vrsMethod));
            stages = stages | VrsStagesFromMethod(framebufferKey->vrsMethod);
        } else if (texture->usageFlags & Usage(TextureUsage::ColorAttachment)) {
            if (HasFlag(drawFlags, static_cast<DrawFlags>(Raw(DrawFlags::ClearColor0) << colorIndex))) {
                RUNIC_ERR_FAIL_COND_V_MSG(colorIndex >= clearColorValues.size(), kInvalidId,
                                          std::format("Color texture ({}) was specified to be cleared but no color "
                                                      "value was provided.",
                                                      colorIndex));
                operation = RenderGraph::AttachmentOperation::Clear;
                clearValue.color = clearColorValues[colorIndex];
            } else if (HasFlag(drawFlags, static_cast<DrawFlags>(Raw(DrawFlags::IgnoreColor0) << colorIndex))) {
                operation = RenderGraph::AttachmentOperation::Ignore;
            }

            resourceTrackers.push_back(texture->drawTracker);
            resourceUsages.push_back(RenderGraph::ResourceUsage::AttachmentColorReadWrite);
            stages = stages | PipelineStages::ColorAttachmentOutput;
            colorIndex++;
        } else if (texture->usageFlags &
                   (Usage(TextureUsage::DepthStencilAttachment) | Usage(TextureUsage::DepthResolveAttachment))) {
            if (HasFlag(drawFlags, DrawFlags::ClearDepth) || HasFlag(drawFlags, DrawFlags::ClearStencil)) {
                operation = RenderGraph::AttachmentOperation::Clear;
                clearValue.depthStencil.depth = clearDepthValue;
                clearValue.depthStencil.stencil = clearStencilValue;
            } else if (HasFlag(drawFlags, DrawFlags::IgnoreDepth) || HasFlag(drawFlags, DrawFlags::IgnoreStencil)) {
                operation = RenderGraph::AttachmentOperation::Ignore;
            }

            resourceTrackers.push_back(texture->drawTracker);
            resourceUsages.push_back(RenderGraph::ResourceUsage::AttachmentDepthStencilReadWrite);
            stages = stages | PipelineStages::EarlyFragmentTests;
            stages = stages | PipelineStages::LateFragmentTests;
        }

        operations[i] = operation;
        clearValues[i] = clearValue;
    }

    m_DrawGraph.AddDrawListBegin(framebuffer->framebufferCache, Math::Rect2i(viewportOffset, viewportSize), operations,
                                 clearValues, stages, breadcrumb);
    m_DrawGraph.AddDrawListUsages(resourceTrackers, resourceUsages);

    // Mark textures as bound.
    m_DrawListBoundTextures.clear();

    for (std::size_t i = 0; i < framebuffer->textureIds.size(); i++) {
        Texture *texture = m_TextureOwner.GetOrNull(framebuffer->textureIds[i]);
        if (texture == nullptr) {
            continue;
        }

        texture->bound = true;
        m_DrawListBoundTextures.push_back(framebuffer->textureIds[i]);
    }

    DrawListStart(Math::Rect2i(viewportOffset, viewportSize));
    // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_DrawListFramebufferFormat = framebuffer->formatId;
    m_DrawListCurrentSubpass = 0;
    m_DrawListSubpassCount = static_cast<std::uint32_t>(framebufferKey->passes.size());

    const Math::Rect2i viewportRect(viewportOffset, viewportSize);
    m_DrawGraph.AddDrawListSetViewport(viewportRect);
    m_DrawGraph.AddDrawListSetScissor(viewportRect);

    return kDrawListId;
}

void RenderingDevice::DrawListSetBlendConstants(DrawListId, const ClearColor &color) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    m_DrawGraph.AddDrawListSetBlendConstants(color);
}

void RenderingDevice::DrawListBindRenderPipeline(DrawListId, RenderPipelineId renderPipeline) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    const RenderPipeline *pipeline = m_RenderPipelineOwner.GetOrNull(renderPipeline);
    RUNIC_ERR_FAIL_NULL(pipeline);
    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND(pipeline->validation.framebufferFormat != m_DrawListFramebufferFormat &&
                        pipeline->validation.renderPass != m_DrawListCurrentSubpass);

    if (Core::Rid(renderPipeline) == m_DrawList.state.pipeline) {
        return; // Redundant state, return.
    }

    m_DrawList.state.pipeline = renderPipeline;

    m_DrawGraph.AddDrawListBindPipeline(pipeline->driverId, pipeline->stageBits);

    if (m_DrawList.state.pipelineShader != pipeline->shader) {
        // Shader changed, so descriptor sets may become incompatible.

        const std::uint32_t pcount = static_cast<std::uint32_t>(pipeline->setFormats.size()); // Formats count in this pipeline.
        m_DrawList.state.setCount = std::max(m_DrawList.state.setCount, pcount);
        const std::uint32_t *pformats = pipeline->setFormats.data(); // Pipeline set formats.

        std::uint32_t firstInvalidSet = kAllSetsValid; // All valid by default.
        if (pipeline->pushConstantSize != m_DrawList.state.pipelinePushConstantSize) {
            // All sets must be invalidated as the pipeline layout is not compatible if the push constant range is
            // different.
            m_DrawList.state.pipelinePushConstantSize = pipeline->pushConstantSize;
            firstInvalidSet = 0;
        } else {
            switch (static_cast<ShaderChangeInvalidation>(m_Driver->ApiTraitGet(ApiTrait::ShaderChangeInvalidation))) {
            case ShaderChangeInvalidation::AllBoundUniformSets: {
                firstInvalidSet = 0;
            } break;
            case ShaderChangeInvalidation::IncompatibleSetsPlusCascade: {
                for (std::uint32_t i = 0; i < pcount; i++) {
                    if (m_DrawList.state.sets[i].pipelineExpectedFormat != pformats[i]) {
                        firstInvalidSet = i;
                        break;
                    }
                }
            } break;
            case ShaderChangeInvalidation::AllOrNoneAccordingToLayoutHash: {
                if (m_DrawList.state.pipelineShaderLayoutHash != pipeline->shaderLayoutHash) {
                    firstInvalidSet = 0;
                }
            } break;
            }
        }

        if (pipeline->pushConstantSize) {
            // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
            m_DrawList.validation.pipelinePushConstantSupplied = false;
        }

        for (std::uint32_t i = 0; i < pcount; i++) {
            m_DrawList.state.sets[i].bound = m_DrawList.state.sets[i].bound && i < firstInvalidSet;
            m_DrawList.state.sets[i].pipelineExpectedFormat = pformats[i];
        }

        for (std::uint32_t i = pcount; i < m_DrawList.state.setCount; i++) {
            // Unbind the ones above (not used) if exist.
            m_DrawList.state.sets[i].bound = false;
        }

        m_DrawList.state.setCount = pcount; // Update set count.

        m_DrawList.state.pipelineShader = pipeline->shader;
        m_DrawList.state.pipelineShaderDriverId = pipeline->shaderDriverId;
        m_DrawList.state.pipelineShaderLayoutHash = pipeline->shaderLayoutHash;
    }

    // Godot keeps these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    // Update render pass pipeline info.
    m_DrawList.validation.pipelineActive = true;
    m_DrawList.validation.pipelineDynamicState = pipeline->validation.dynamicState;
    m_DrawList.validation.pipelineVertexFormat = pipeline->validation.vertexFormat;
    m_DrawList.validation.pipelineUsesRestartIndices = pipeline->validation.usesRestartIndices;
    m_DrawList.validation.pipelinePrimitiveDivisor = pipeline->validation.primitiveDivisor;
    m_DrawList.validation.pipelinePrimitiveMinimum = pipeline->validation.primitiveMinimum;
    m_DrawList.validation.pipelinePushConstantSize = pipeline->pushConstantSize;
}

void RenderingDevice::DrawListBindUniformSet(DrawListId, UniformSetId uniformSetId, std::uint32_t index) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(index >= m_Driver->LimitGet(Limit::MaxBoundUniformSets) || index >= kMaxUniformSets,
                            "Attempting to bind a descriptor set (" + std::to_string(index) +
                                ") greater than what the hardware supports (" +
                                std::to_string(m_Driver->LimitGet(Limit::MaxBoundUniformSets)) + ").");

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    const UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(uniformSetId);
    RUNIC_ERR_FAIL_NULL(uniformSet);

    if (index > m_DrawList.state.setCount) {
        m_DrawList.state.setCount = index;
    }

    m_DrawList.state.sets[index].uniformSetDriverId = uniformSet->driverId; // Update set pointer.
    m_DrawList.state.sets[index].bound = false;                             // Needs rebind.
    m_DrawList.state.sets[index].uniformSetFormat = uniformSet->format;
    m_DrawList.state.sets[index].uniformSet = uniformSetId;

    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    { // Validate that textures bound are not attached as framebuffer bindings.
        const std::size_t attachableCount = uniformSet->attachableTextures.size();
        const UniformSet::AttachableTexture *attachablePtr = uniformSet->attachableTextures.data();
        const std::size_t boundCount = m_DrawListBoundTextures.size();
        const Core::Rid *boundPtr = m_DrawListBoundTextures.data();
        for (std::size_t i = 0; i < attachableCount; i++) {
            for (std::size_t j = 0; j < boundCount; j++) {
                RUNIC_ERR_FAIL_COND_MSG(attachablePtr[i].texture == boundPtr[j],
                                        "Attempted to use the same texture in framebuffer attachment and a uniform "
                                        "(set: " +
                                            std::to_string(index) +
                                            ", binding: " + std::to_string(attachablePtr[i].bind) +
                                            "), this is not allowed.");
            }
        }
    }
}

void RenderingDevice::DrawListBindVertexArray(DrawListId, VertexArrayId vertexArrayId) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    VertexArray *vertexArray = m_VertexArrayOwner.GetOrNull(vertexArrayId);
    RUNIC_ERR_FAIL_NULL(vertexArray);

    if (m_DrawList.state.vertexArray == Core::Rid(vertexArrayId)) {
        return; // Already set.
    }

    CheckTransferWorkerVertexArray(vertexArray);

    m_DrawList.state.vertexArray = vertexArrayId;

    // Godot keeps these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_DrawList.validation.vertexFormat = vertexArray->description;
    m_DrawList.validation.vertexMaxInstancesAllowed = vertexArray->maxInstancesAllowed;
    m_DrawList.validation.vertexArraySize = static_cast<std::uint32_t>(vertexArray->vertexCount);

    m_DrawGraph.AddDrawListBindVertexBuffers(vertexArray->buffers, vertexArray->offsets);

    for (std::size_t i = 0; i < vertexArray->drawTrackers.size(); i++) {
        m_DrawGraph.AddDrawListUsage(vertexArray->drawTrackers[i], RenderGraph::ResourceUsage::VertexBufferRead);
    }
}

void RenderingDevice::DrawListBindVertexBuffersFormat(DrawListId, VertexFormatId vertexFormat,
                                                      std::uint32_t vertexCount,
                                                      std::span<const BufferId> vertexBuffers,
                                                      std::span<const std::uint64_t> offsetsIn) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    const VertexDescriptionCache *vertexDescription;
    {
        ThreadSafeLock threadSafeMethod(m_ThreadSafe);
        const auto vertexFormatIt = m_VertexFormats.find(vertexFormat);
        vertexDescription = vertexFormatIt != m_VertexFormats.end() ? &vertexFormatIt->second : nullptr;
    }
    RUNIC_ERR_FAIL_NULL_MSG(vertexDescription, "Supplied vertex format does not exist.");

    std::span<const std::uint64_t> offsetsSpan = offsetsIn;
    Core::FixedVector<std::uint64_t, kVertexBufferBindCapacity> offsets;
    if (offsetsSpan.empty()) {
        ResizeInitialized(offsets, vertexBuffers.size());
        offsetsSpan = std::span<const std::uint64_t>(offsets.begin(), offsets.Size());
    } else {
        RUNIC_ERR_FAIL_COND_MSG(offsetsSpan.size() != vertexBuffers.size(),
                                "Number of vertex buffer offsets (" + std::to_string(offsetsSpan.size()) +
                                    ") does not match number of vertex buffers (" +
                                    std::to_string(vertexBuffers.size()) + ").");
    }

    Core::FixedVector<DriverBufferId, kVertexBufferBindCapacity> driverBuffers;
    ResizeInitialized(driverBuffers, vertexBuffers.size());

    Core::FixedVector<RenderGraph::ResourceTracker *, kVertexBufferBindCapacity> drawTrackers;

    // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    std::uint32_t maxInstancesAllowed = kUnlimitedInstances;

    for (std::uint32_t i = 0; i < vertexBuffers.size(); i++) {
        const Core::Rid bufferRid = vertexBuffers[i];
        if (!bufferRid.IsValid()) {
            // The buffer array can be sparse.
            continue;
        }
        RUNIC_ERR_FAIL_COND_MSG(!m_VertexBufferOwner.Owns(bufferRid),
                                "Vertex buffer at index " + std::to_string(i) + " is invalid.");

        Buffer *buffer = m_VertexBufferOwner.GetOrNull(bufferRid);
        RUNIC_ERR_FAIL_NULL(buffer);

        CheckTransferWorkerBuffer(buffer);

        // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
        const std::uint64_t bindingOffset = offsetsSpan[i];
        RUNIC_ERR_FAIL_COND_MSG(bindingOffset > buffer->size,
                                "Vertex buffer offset for attachment (" + std::to_string(i) + ") exceeds buffer size.");

        const VertexAttribute &attribute = vertexDescription->vertexFormats[i];
        const std::uint32_t elementSize = FormatVertexSize(attribute.format);
        RUNIC_ERR_FAIL_COND_MSG(elementSize == 0,
                                "Vertex attribute format for attachment (" + std::to_string(i) + ") is invalid.");

        const std::uint64_t attributeOffset = bindingOffset + attribute.offset;
        RUNIC_ERR_FAIL_COND_MSG(attributeOffset > buffer->size, "Vertex attribute offset for attachment (" +
                                                                     std::to_string(i) + ") exceeds buffer size.");
        RUNIC_ERR_FAIL_COND_MSG(attributeOffset + elementSize > buffer->size,
                                "Vertex buffer (" + std::to_string(i) + ") will read past the end of the buffer.");

        if (attribute.frequency == VertexFrequency::Vertex) {
            RUNIC_ERR_FAIL_COND_MSG(vertexCount == 0, "Vertex count must be greater than 0 when binding vertex buffers.");

            std::uint64_t requiredSize = attributeOffset + elementSize;
            if (vertexCount > 1) {
                requiredSize += std::uint64_t(attribute.stride) * (std::uint64_t(vertexCount) - 1);
            }

            RUNIC_ERR_FAIL_COND_MSG(requiredSize > buffer->size,
                                    "Vertex buffer (" + std::to_string(i) + ") will read past the end of the buffer.");
        } else {
            const std::uint64_t available = buffer->size - attributeOffset;
            RUNIC_ERR_FAIL_COND_MSG(available < elementSize,
                                    "Vertex buffer (" + std::to_string(i) + ") uses instancing, but it's just too small.");

            const std::uint32_t instancesAllowed =
                attribute.stride == 0 ? 0 : std::uint32_t(buffer->size / attribute.stride);
            maxInstancesAllowed = std::min(instancesAllowed, maxInstancesAllowed);
        }

        driverBuffers[i] = buffer->driverId;

        if (buffer->drawTracker != nullptr) {
            PushBack(drawTrackers, buffer->drawTracker);
        }
    }

    m_DrawList.state.vertexArray = Core::Rid();

    m_DrawGraph.AddDrawListBindVertexBuffers(std::span<const DriverBufferId>(driverBuffers.begin(), driverBuffers.Size()),
                                             offsetsSpan);

    for (RenderGraph::ResourceTracker *tracker : drawTrackers) {
        m_DrawGraph.AddDrawListUsage(tracker, RenderGraph::ResourceUsage::VertexBufferRead);
    }

    m_DrawList.validation.vertexArraySize = vertexCount;

    // Godot keeps these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_DrawList.validation.vertexFormat = vertexFormat;
    m_DrawList.validation.vertexMaxInstancesAllowed = maxInstancesAllowed;
}

void RenderingDevice::DrawListBindIndexArray(DrawListId, IndexArrayId indexArrayId) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    IndexArray *indexArray = m_IndexArrayOwner.GetOrNull(indexArrayId);
    RUNIC_ERR_FAIL_NULL(indexArray);

    if (m_DrawList.state.indexArray == Core::Rid(indexArrayId)) {
        return; // Already set.
    }

    CheckTransferWorkerIndexArray(indexArray);

    m_DrawList.state.indexArray = indexArrayId;
    // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_DrawList.validation.indexArrayMaxIndex = indexArray->maxIndex;
    m_DrawList.validation.indexArrayCount = indexArray->indices;

    const std::uint64_t offsetBytes =
        indexArray->offset * (indexArray->format == IndexFormat::Uint16 ? sizeof(std::uint16_t) : sizeof(std::uint32_t));
    m_DrawGraph.AddDrawListBindIndexBuffer(indexArray->driverId, indexArray->format,
                                           static_cast<std::uint32_t>(offsetBytes));

    if (indexArray->drawTracker != nullptr) {
        m_DrawGraph.AddDrawListUsage(indexArray->drawTracker, RenderGraph::ResourceUsage::IndexBufferRead);
    }
}

void RenderingDevice::DrawListSetLineWidth(DrawListId, float width) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    m_DrawGraph.AddDrawListSetLineWidth(width);
}

void RenderingDevice::DrawListSetPushConstant(DrawListId, const void *data, std::uint32_t dataSize) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(dataSize != m_DrawList.validation.pipelinePushConstantSize,
                            "This render pipeline requires (" +
                                std::to_string(m_DrawList.validation.pipelinePushConstantSize) +
                                ") bytes of push constant data, supplied: (" + std::to_string(dataSize) + ")");

    m_DrawGraph.AddDrawListSetPushConstant(m_DrawList.state.pipelineShaderDriverId, data, dataSize);

    // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_DrawList.validation.pipelinePushConstantSupplied = true;
}

void RenderingDevice::DrawListDraw(DrawListId, bool useIndices, std::uint32_t instances,
                                   std::uint32_t proceduralVertices) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(!m_DrawList.validation.pipelineActive, "No render pipeline was set before attempting to draw.");
    if (m_DrawList.validation.pipelineVertexFormat != kInvalidId) {
        // Pipeline uses vertices, validate format.
        RUNIC_ERR_FAIL_COND_MSG(m_DrawList.validation.vertexFormat == kInvalidId,
                                "No vertex array was bound, and render pipeline expects vertices.");
        // Make sure format is right.
        RUNIC_ERR_FAIL_COND_MSG(m_DrawList.validation.pipelineVertexFormat != m_DrawList.validation.vertexFormat,
                                "The vertex format used to create the pipeline does not match the vertex format bound.");
        // Make sure number of instances is valid.
        RUNIC_ERR_FAIL_COND_MSG(instances > m_DrawList.validation.vertexMaxInstancesAllowed,
                                "Number of instances requested (" + std::to_string(instances) +
                                    " is larger than the maximum number supported by the bound vertex array (" +
                                    std::to_string(m_DrawList.validation.vertexMaxInstancesAllowed) + ").");
    }

    if (m_DrawList.validation.pipelinePushConstantSize > 0) {
        // Using push constants, check that they were supplied.
        RUNIC_ERR_FAIL_COND_MSG(!m_DrawList.validation.pipelinePushConstantSupplied,
                                "The shader in this pipeline requires a push constant to be set before drawing, but "
                                "it's not present.");
    }

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    for (std::uint32_t i = 0; i < m_DrawList.state.setCount; i++) {
        if (m_DrawList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            // Nothing expected by this pipeline.
            continue;
        }

        if (m_DrawList.state.sets[i].pipelineExpectedFormat != m_DrawList.state.sets[i].uniformSetFormat) {
            if (m_DrawList.state.sets[i].uniformSetFormat == kNoSetFormat) {
                RUNIC_ERR_FAIL_MSG(std::format("Uniforms were never supplied for set ({}) at the time of drawing, "
                                               "which are required by the pipeline.",
                                               i));
            } else if (m_UniformSetOwner.Owns(m_DrawList.state.sets[i].uniformSet)) {
                UniformSet *us = m_UniformSetOwner.GetOrNull(m_DrawList.state.sets[i].uniformSet);
                const std::string usInfo =
                    us ? std::format("({}):\n{}\n", i, ShaderUniformDebug(us->shaderId, static_cast<int>(us->shaderSet)))
                       : std::format("({}, which was just freed) ", i);
                RUNIC_ERR_FAIL_MSG(std::format("Uniforms supplied for set {}are not the same format as required by "
                                               "the pipeline shader. Pipeline shader requires the following "
                                               "bindings:\n{}",
                                               usInfo, ShaderUniformDebug(m_DrawList.state.pipelineShader)));
            } else {
                RUNIC_ERR_FAIL_MSG(std::format("Uniforms supplied for set ({}, which was just freed) are not the same "
                                               "format as required by the pipeline shader. Pipeline shader requires "
                                               "the following bindings:\n{}",
                                               i, ShaderUniformDebug(m_DrawList.state.pipelineShader)));
            }
        }
    }
    thread_local std::vector<DriverUniformSetId> validDescriptorIds;
    validDescriptorIds.clear();
    validDescriptorIds.resize(m_DrawList.state.setCount);
    std::uint32_t validSetCount = 0;
    std::uint32_t firstSetIndex = 0;
    std::uint32_t lastSetIndex = 0;
    bool foundFirstSet = false;

    for (std::uint32_t i = 0; i < m_DrawList.state.setCount; i++) {
        if (m_DrawList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            continue; // Nothing expected by this pipeline.
        }

        if (!m_DrawList.state.sets[i].bound && !foundFirstSet) {
            firstSetIndex = i;
            foundFirstSet = true;
        }
        // Prepare descriptor sets if the API doesn't use pipeline barriers.
        if (!m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers)) {
            m_DrawGraph.AddDrawListUniformSetPrepareForUse(m_DrawList.state.pipelineShaderDriverId,
                                                           m_DrawList.state.sets[i].uniformSetDriverId, i);
        }
    }

    // Bind descriptor sets.
    for (std::uint32_t i = firstSetIndex; i < m_DrawList.state.setCount; i++) {
        if (m_DrawList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            continue; // Nothing expected by this pipeline.
        }

        if (!m_DrawList.state.sets[i].bound) {
            // Batch contiguous descriptor sets in a single call.
            if (m_DescriptorSetBatching) {
                // All good, see if this requires re-binding.
                if (i - lastSetIndex > 1) {
                    // If the descriptor sets are not contiguous, bind the previous ones and start a new batch.
                    m_DrawGraph.AddDrawListBindUniformSets(m_DrawList.state.pipelineShaderDriverId, validDescriptorIds,
                                                           firstSetIndex, validSetCount);

                    firstSetIndex = i;
                    validSetCount = 1;
                    validDescriptorIds[0] = m_DrawList.state.sets[i].uniformSetDriverId;
                } else {
                    // Otherwise, keep storing in the current batch.
                    validDescriptorIds[validSetCount] = m_DrawList.state.sets[i].uniformSetDriverId;
                    validSetCount++;
                }

                UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(m_DrawList.state.sets[i].uniformSet);
                RUNIC_ERR_FAIL_NULL(uniformSet);
                UniformSetUpdateShared(uniformSet);
                UniformSetUpdateClears(uniformSet);

                m_DrawGraph.AddDrawListUsages(uniformSet->drawTrackers, uniformSet->drawTrackersUsage);
                m_DrawList.state.sets[i].bound = true;

                lastSetIndex = i;
            } else {
                m_DrawGraph.AddDrawListBindUniformSet(m_DrawList.state.pipelineShaderDriverId,
                                                      m_DrawList.state.sets[i].uniformSetDriverId, i);
            }
        }
    }

    // Bind the remaining batch.
    if (m_DescriptorSetBatching && validSetCount > 0) {
        m_DrawGraph.AddDrawListBindUniformSets(m_DrawList.state.pipelineShaderDriverId, validDescriptorIds,
                                               firstSetIndex, validSetCount);
    }

    if (useIndices) {
        // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
        RUNIC_ERR_FAIL_COND_MSG(proceduralVertices > 0, "Procedural vertices can't be used together with indices.");

        RUNIC_ERR_FAIL_COND_MSG(!m_DrawList.validation.indexArrayCount,
                                "Draw command requested indices, but no index buffer was set.");

        RUNIC_ERR_FAIL_COND_MSG(m_DrawList.validation.pipelineUsesRestartIndices !=
                                    m_DrawList.validation.indexBufferUsesRestartIndices,
                                "The usage of restart indices in index buffer does not match the render primitive in "
                                "the pipeline.");
        const std::uint32_t toDraw = m_DrawList.validation.indexArrayCount;

        // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
        RUNIC_ERR_FAIL_COND_MSG(toDraw < m_DrawList.validation.pipelinePrimitiveMinimum,
                                "Too few indices (" + std::to_string(toDraw) +
                                    ") for the render primitive set in the render pipeline (" +
                                    std::to_string(m_DrawList.validation.pipelinePrimitiveMinimum) + ").");

        RUNIC_ERR_FAIL_COND_MSG((toDraw % m_DrawList.validation.pipelinePrimitiveDivisor) != 0,
                                "Index amount (" + std::to_string(toDraw) +
                                    ") must be a multiple of the amount of indices required by the render primitive (" +
                                    std::to_string(m_DrawList.validation.pipelinePrimitiveDivisor) + ").");

        m_DrawGraph.AddDrawListDrawIndexed(toDraw, instances, kFirstIndex);
    } else {
        std::uint32_t toDraw;

        if (proceduralVertices > kNoProceduralVertices) {
            toDraw = proceduralVertices;
        } else {
            // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
            RUNIC_ERR_FAIL_COND_MSG(m_DrawList.validation.pipelineVertexFormat == kInvalidId,
                                    "Draw command lacks indices, but pipeline format does not use vertices.");
            toDraw = m_DrawList.validation.vertexArraySize;
        }

        // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
        RUNIC_ERR_FAIL_COND_MSG(toDraw < m_DrawList.validation.pipelinePrimitiveMinimum,
                                "Too few vertices (" + std::to_string(toDraw) +
                                    ") for the render primitive set in the render pipeline (" +
                                    std::to_string(m_DrawList.validation.pipelinePrimitiveMinimum) + ").");

        RUNIC_ERR_FAIL_COND_MSG((toDraw % m_DrawList.validation.pipelinePrimitiveDivisor) != 0,
                                "Vertex amount (" + std::to_string(toDraw) +
                                    ") must be a multiple of the amount of vertices required by the render primitive (" +
                                    std::to_string(m_DrawList.validation.pipelinePrimitiveDivisor) + ").");

        m_DrawGraph.AddDrawListDraw(toDraw, instances);
    }

    m_DrawList.state.drawCount++;
}

void RenderingDevice::DrawListDrawIndirect(DrawListId, bool useIndices, BufferId bufferId, std::uint32_t offset,
                                           std::uint32_t drawCount, std::uint32_t stride) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    Buffer *buffer = m_StorageBufferOwner.GetOrNull(bufferId);
    RUNIC_ERR_FAIL_NULL(buffer);

    RUNIC_ERR_FAIL_COND_MSG(!HasFlag(buffer->usage, DriverBufferUsage::Indirect),
                            "Buffer provided was not created to do indirect dispatch.");

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(!m_DrawList.validation.pipelineActive, "No render pipeline was set before attempting to draw.");
    if (m_DrawList.validation.pipelineVertexFormat != kInvalidId) {
        // Pipeline uses vertices, validate format.
        RUNIC_ERR_FAIL_COND_MSG(m_DrawList.validation.vertexFormat == kInvalidId,
                                "No vertex array was bound, and render pipeline expects vertices.");
        // Make sure format is right.
        RUNIC_ERR_FAIL_COND_MSG(m_DrawList.validation.pipelineVertexFormat != m_DrawList.validation.vertexFormat,
                                "The vertex format used to create the pipeline does not match the vertex format bound.");
    }

    if (m_DrawList.validation.pipelinePushConstantSize > 0) {
        // Using push constants, check that they were supplied.
        RUNIC_ERR_FAIL_COND_MSG(!m_DrawList.validation.pipelinePushConstantSupplied,
                                "The shader in this pipeline requires a push constant to be set before drawing, but "
                                "it's not present.");
    }

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    for (std::uint32_t i = 0; i < m_DrawList.state.setCount; i++) {
        if (m_DrawList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            // Nothing expected by this pipeline.
            continue;
        }

        if (m_DrawList.state.sets[i].pipelineExpectedFormat != m_DrawList.state.sets[i].uniformSetFormat) {
            if (m_DrawList.state.sets[i].uniformSetFormat == kNoSetFormat) {
                RUNIC_ERR_FAIL_MSG(std::format("Uniforms were never supplied for set ({}) at the time of drawing, "
                                               "which are required by the pipeline.",
                                               i));
            } else if (m_UniformSetOwner.Owns(m_DrawList.state.sets[i].uniformSet)) {
                UniformSet *us = m_UniformSetOwner.GetOrNull(m_DrawList.state.sets[i].uniformSet);
                const std::string usInfo =
                    us ? std::format("({}):\n{}\n", i, ShaderUniformDebug(us->shaderId, static_cast<int>(us->shaderSet)))
                       : std::format("({}, which was just freed) ", i);
                RUNIC_ERR_FAIL_MSG(std::format("Uniforms supplied for set {}are not the same format as required by "
                                               "the pipeline shader. Pipeline shader requires the following "
                                               "bindings:\n{}",
                                               usInfo, ShaderUniformDebug(m_DrawList.state.pipelineShader)));
            } else {
                RUNIC_ERR_FAIL_MSG(std::format("Uniforms supplied for set ({}, which was just freed) are not the same "
                                               "format as required by the pipeline shader. Pipeline shader requires "
                                               "the following bindings:\n{}",
                                               i, ShaderUniformDebug(m_DrawList.state.pipelineShader)));
            }
        }
    }

    // Prepare descriptor sets if the API doesn't use pipeline barriers.
    if (!m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers)) {
        for (std::uint32_t i = 0; i < m_DrawList.state.setCount; i++) {
            if (m_DrawList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
                // Nothing expected by this pipeline.
                continue;
            }

            m_DrawGraph.AddDrawListUniformSetPrepareForUse(m_DrawList.state.pipelineShaderDriverId,
                                                           m_DrawList.state.sets[i].uniformSetDriverId, i);
        }
    }

    // Bind descriptor sets.
    for (std::uint32_t i = 0; i < m_DrawList.state.setCount; i++) {
        if (m_DrawList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            continue; // Nothing expected by this pipeline.
        }
        if (!m_DrawList.state.sets[i].bound) {
            // All good, see if this requires re-binding.
            m_DrawGraph.AddDrawListBindUniformSet(m_DrawList.state.pipelineShaderDriverId,
                                                  m_DrawList.state.sets[i].uniformSetDriverId, i);

            UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(m_DrawList.state.sets[i].uniformSet);
            RUNIC_ERR_FAIL_NULL(uniformSet);
            UniformSetUpdateShared(uniformSet);
            UniformSetUpdateClears(uniformSet);

            m_DrawGraph.AddDrawListUsages(uniformSet->drawTrackers, uniformSet->drawTrackersUsage);

            m_DrawList.state.sets[i].bound = true;
        }
    }

    if (useIndices) {
        // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
        RUNIC_ERR_FAIL_COND_MSG(!m_DrawList.validation.indexArrayCount,
                                "Draw command requested indices, but no index buffer was set.");

        RUNIC_ERR_FAIL_COND_MSG(m_DrawList.validation.pipelineUsesRestartIndices !=
                                    m_DrawList.validation.indexBufferUsesRestartIndices,
                                "The usage of restart indices in index buffer does not match the render primitive in "
                                "the pipeline.");

        RUNIC_ERR_FAIL_COND_MSG(offset + kDrawIndexedIndirectCommandSize > buffer->size,
                                "Offset provided (+20) is past the end of buffer.");

        m_DrawGraph.AddDrawListDrawIndexedIndirect(buffer->driverId, offset, drawCount, stride);
    } else {
        RUNIC_ERR_FAIL_COND_MSG(offset + kDrawIndirectCommandSize > buffer->size,
                                "Offset provided (+16) is past the end of buffer.");

        m_DrawGraph.AddDrawListDrawIndirect(buffer->driverId, offset, drawCount, stride);
    }

    m_DrawList.state.drawCount++;

    if (buffer->drawTracker != nullptr) {
        m_DrawGraph.AddDrawListUsage(buffer->drawTracker, RenderGraph::ResourceUsage::IndirectBufferRead);
    }

    CheckTransferWorkerBuffer(buffer);
}

void RenderingDevice::DrawListSetViewport(DrawListId, const Math::Rect2i &rect) {
    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    if (rect.GetArea() == 0) {
        return;
    }

    m_DrawList.viewport = rect;
    m_DrawGraph.AddDrawListSetViewport(rect);
}

void RenderingDevice::DrawListEnableScissor(DrawListId, const Math::Rect &rectIn) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    Math::Rect2i rect = ToRect2i(rectIn);
    rect.position += m_DrawList.viewport.position;

    rect = m_DrawList.viewport.Intersection(rect);

    if (rect.GetArea() == 0) {
        return;
    }

    m_DrawGraph.AddDrawListSetScissor(rect);
}

void RenderingDevice::DrawListDisableScissor(DrawListId) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_DrawList.active);

    m_DrawGraph.AddDrawListSetScissor(m_DrawList.viewport);
}

std::uint32_t RenderingDevice::DrawListGetCurrentPass() {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(0);

    return m_DrawListCurrentSubpass;
}

DrawListId RenderingDevice::DrawListSwitchToNextPass() {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kInvalidId);

    RUNIC_ERR_FAIL_COND_V(!m_DrawList.active, kInvalidFormatId);
    RUNIC_ERR_FAIL_COND_V(m_DrawListCurrentSubpass >= m_DrawListSubpassCount - 1, kInvalidFormatId);

    m_DrawListCurrentSubpass++;

    Math::Rect2i viewport;
    DrawListEndInternal(&viewport);

    m_DrawGraph.AddDrawListNextSubpass(CommandBufferType::Primary);

    DrawListStart(viewport);

    return kDrawListId;
}

void RenderingDevice::DrawListStart(const Math::Rect2i &viewport) {
    m_DrawList.viewport = viewport;
    m_DrawList.active = true;
}

void RenderingDevice::DrawListEndInternal(Math::Rect2i *lastViewport) {
    if (lastViewport) {
        *lastViewport = m_DrawList.viewport;
    }

    m_DrawList = DrawList();
}

void RenderingDevice::DrawListEnd() {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND_MSG(!m_DrawList.active, "Immediate draw list is already inactive.");

    m_DrawGraph.AddDrawListEnd();

    DrawListEndInternal();

    for (std::size_t i = 0; i < m_DrawListBoundTextures.size(); i++) {
        Texture *texture = m_TextureOwner.GetOrNull(m_DrawListBoundTextures[i]);
        RUNIC_ERR_CONTINUE(!texture); // Wtf.
        if (texture->usageFlags & Usage(TextureUsage::ColorAttachment)) {
            texture->bound = false;
        }
        if (texture->usageFlags & Usage(TextureUsage::DepthStencilAttachment)) {
            texture->bound = false;
        }
        if (texture->usageFlags & Usage(TextureUsage::DepthResolveAttachment)) {
            texture->bound = false;
        }
    }

    m_DrawListBoundTextures.clear();
}

// Deprecated in Godot (kept while DISABLE_DEPRECATED is off, its default): split draw lists are automatic.
Core::Result<void> RenderingDevice::DrawListBeginSplit(FramebufferId, std::uint32_t, DrawListId *, InitialAction,
                                                       FinalAction, InitialAction, FinalAction,
                                                       const std::vector<ClearColor> &, float, std::uint32_t,
                                                       const Math::Rect &, const std::vector<TextureId> &) {
    RUNIC_ERR_FAIL_V_MSG(ErrUnavailable(), "Deprecated. Split draw lists are used automatically by RenderingDevice.");
}

// Deprecated in Godot (kept while DISABLE_DEPRECATED is off, its default): split draw lists are automatic.
Core::Result<void> RenderingDevice::DrawListSwitchToNextPassSplit(std::uint32_t, DrawListId *) {
    RUNIC_ERR_FAIL_V_MSG(ErrUnavailable(), "Deprecated. Split draw lists are used automatically by RenderingDevice.");
}

/***************************/
/**** RAYTRACING LISTS ****/
/**************************/

namespace {

// Godot's ids of the one ray tracing list and the one compute list: their id types, not shifted.
constexpr RaytracingListId kRaytracingListId = static_cast<RaytracingListId>(IdType::RaytracingList);
constexpr ComputeListId kComputeListId = static_cast<ComputeListId>(IdType::ComputeList);
// Godot's size of an indirect dispatch's arguments: VkDispatchIndirectCommand.
constexpr std::uint32_t kDispatchIndirectCommandSize = 12;

// The axes of a compute dispatch, as indices of its local group size.
constexpr std::size_t kAxisX = 0;
constexpr std::size_t kAxisY = 1;
constexpr std::size_t kAxisZ = 2;

// Godot's Math::division_round_up, for unsigned values.
constexpr std::uint32_t DivisionRoundUp(std::uint32_t num, std::uint32_t den) { return (num + den - 1) / den; }

} // namespace

RaytracingListId RenderingDevice::RaytracingListBegin() {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kInvalidId);

    RUNIC_ERR_FAIL_COND_V_MSG(!HasFeature(Feature::RaytracingPipeline), kInvalidId,
                              "The current rendering device has no raytracing pipeline support.");

    RUNIC_ERR_FAIL_COND_V_MSG(m_DrawList.active, kInvalidId,
                              "Only one draw/raytracing list can be active at the same time.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, kInvalidId,
                              "Only one compute/raytracing list can be active at the same time.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, kInvalidId,
                              "Only one raytracing list can be active at the same time.");

    m_RaytracingList.active = true;

    m_DrawGraph.AddRaytracingListBegin();

    return kRaytracingListId;
}

void RenderingDevice::RaytracingListBindRaytracingPipeline(RaytracingListId list,
                                                           RaytracingPipelineId raytracingPipeline) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kRaytracingListId);
    RUNIC_ERR_FAIL_COND(!m_RaytracingList.active);

    RaytracingPipeline *pipeline = m_RaytracingPipelineOwner.GetOrNull(raytracingPipeline);
    RUNIC_ERR_FAIL_NULL(pipeline);

    if (Core::Rid(raytracingPipeline) == m_RaytracingList.state.pipeline) {
        return; // Redundant state, return.
    }

    CheckTransferWorkerBuffer(&pipeline->sbtBuffer);

    m_RaytracingList.state.pipeline = raytracingPipeline;
    m_RaytracingList.state.pipelineDriverId = pipeline->driverId;
    m_RaytracingList.state.sbtBuffer = pipeline->sbtBuffer.driverId;
    m_RaytracingList.state.raygenShaderCount = pipeline->raygenShaderCount;
    m_RaytracingList.state.missShaderCount = pipeline->missShaderCount;

    m_DrawGraph.AddRaytracingListBindPipeline(pipeline->driverId);

    if (m_RaytracingList.state.layoutDefiningShader != pipeline->layoutDefiningShader) {
        // Shader changed, so descriptor sets may become incompatible.

        const std::uint32_t pcount = static_cast<std::uint32_t>(pipeline->setFormats.size()); // Formats count in this pipeline.
        m_RaytracingList.state.setCount = std::max(m_RaytracingList.state.setCount, pcount);
        const std::uint32_t *pformats = pipeline->setFormats.data(); // Pipeline set formats.

        std::uint32_t firstInvalidSet = kAllSetsValid; // All valid by default.
        switch (static_cast<ShaderChangeInvalidation>(m_Driver->ApiTraitGet(ApiTrait::ShaderChangeInvalidation))) {
        case ShaderChangeInvalidation::AllBoundUniformSets: {
            firstInvalidSet = 0;
        } break;
        case ShaderChangeInvalidation::IncompatibleSetsPlusCascade: {
            for (std::uint32_t i = 0; i < pcount; i++) {
                if (m_RaytracingList.state.sets[i].pipelineExpectedFormat != pformats[i]) {
                    firstInvalidSet = i;
                    break;
                }
            }
        } break;
        case ShaderChangeInvalidation::AllOrNoneAccordingToLayoutHash: {
            if (m_RaytracingList.state.layoutDefiningShaderLayoutHash != pipeline->layoutDefiningShaderLayoutHash) {
                firstInvalidSet = 0;
            }
        } break;
        }

        for (std::uint32_t i = 0; i < pcount; i++) {
            m_RaytracingList.state.sets[i].bound = m_RaytracingList.state.sets[i].bound && i < firstInvalidSet;
            m_RaytracingList.state.sets[i].pipelineExpectedFormat = pformats[i];
        }

        for (std::uint32_t i = pcount; i < m_RaytracingList.state.setCount; i++) {
            // Unbind the ones above (not used) if exist.
            m_RaytracingList.state.sets[i].bound = false;
        }

        m_RaytracingList.state.setCount = pcount; // Update set count.

        if (pipeline->pushConstantSize) {
            // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
            m_RaytracingList.validation.pipelinePushConstantSupplied = false;
        }

        m_RaytracingList.state.layoutDefiningShader = pipeline->layoutDefiningShader;
        m_RaytracingList.state.layoutDefiningShaderDriverId = pipeline->layoutDefiningShaderDriverId;
        m_RaytracingList.state.layoutDefiningShaderLayoutHash = pipeline->layoutDefiningShaderLayoutHash;
    }

    // Godot keeps these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    // Update raytracing pass pipeline info.
    m_RaytracingList.validation.pipelineActive = true;
    m_RaytracingList.validation.pipelinePushConstantSize = pipeline->pushConstantSize;
}

void RenderingDevice::RaytracingListBindUniformSet(RaytracingListId list, UniformSetId uniformSetId,
                                                   std::uint32_t index) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kRaytracingListId);
    RUNIC_ERR_FAIL_COND(!m_RaytracingList.active);

    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(index >= m_Driver->LimitGet(Limit::MaxBoundUniformSets) || index >= kMaxUniformSets,
                            "Attempting to bind a descriptor set (" + std::to_string(index) +
                                ") greater than what the hardware supports (" +
                                std::to_string(m_Driver->LimitGet(Limit::MaxBoundUniformSets)) + ").");

    UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(uniformSetId);
    RUNIC_ERR_FAIL_NULL(uniformSet);

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    // Validate the acceleration structures.
    for (const Core::Rid accelerationStructureId : uniformSet->accelerationStructures) {
        AccelerationStructure *accelerationStructure = m_AccelerationStructureOwner.GetOrNull(accelerationStructureId);
        RUNIC_ERR_FAIL_NULL(accelerationStructure);
        RUNIC_ERR_FAIL_COND_MSG(accelerationStructure->invalidated,
                                "Acceleration structure either has not been built yet, or has been invalidated by an "
                                "operation and needs to be rebuilt.");
    }

    if (index > m_RaytracingList.state.setCount) {
        m_RaytracingList.state.setCount = index;
    }

    m_RaytracingList.state.sets[index].uniformSetDriverId = uniformSet->driverId; // Update set pointer.
    m_RaytracingList.state.sets[index].bound = false;                             // Needs rebind.
    m_RaytracingList.state.sets[index].uniformSetFormat = uniformSet->format;
    m_RaytracingList.state.sets[index].uniformSet = uniformSetId;
}

void RenderingDevice::RaytracingListSetPushConstant(RaytracingListId list, const void *data, std::uint32_t dataSize) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kRaytracingListId);
    RUNIC_ERR_FAIL_COND(!m_RaytracingList.active);

    RUNIC_ERR_FAIL_COND_MSG(dataSize > kMaxPushConstantSize,
                            "Push constants can't be bigger than 128 bytes to maintain compatibility.");

    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(dataSize != m_RaytracingList.validation.pipelinePushConstantSize,
                            "This raytracing pipeline requires (" +
                                std::to_string(m_RaytracingList.validation.pipelinePushConstantSize) +
                                ") bytes of push constant data, supplied: (" + std::to_string(dataSize) + ")");

    m_DrawGraph.AddRaytracingListSetPushConstant(m_RaytracingList.state.layoutDefiningShaderDriverId, data, dataSize);

    // Store it in the state in case we need to restart the raytracing list.
    std::memcpy(m_RaytracingList.state.pushConstantData, data, dataSize);
    m_RaytracingList.state.pushConstantSize = dataSize;

    // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_RaytracingList.validation.pipelinePushConstantSupplied = true;
}

void RenderingDevice::RaytracingListTraceRays(RaytracingListId list, std::uint32_t raygenShaderIndex,
                                              HitSbtId hitSbtId, std::uint32_t width, std::uint32_t height,
                                              std::uint32_t depth) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kRaytracingListId);
    RUNIC_ERR_FAIL_COND(!m_RaytracingList.active);

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_NULL_MSG(m_ShaderOwner.GetOrNull(m_RaytracingList.state.layoutDefiningShader),
                            "No shader was set before attempting to trace rays.");
    RUNIC_ERR_FAIL_NULL_MSG(m_RaytracingPipelineOwner.GetOrNull(m_RaytracingList.state.pipeline),
                            "No raytracing pipeline was set before attempting to trace rays.");

    RUNIC_ERR_FAIL_COND_MSG(!m_RaytracingList.validation.pipelineActive,
                            "No raytracing pipeline was set before attempting to draw.");

    if (m_RaytracingList.validation.pipelinePushConstantSize > 0) {
        // Using push constants, check that they were supplied.
        RUNIC_ERR_FAIL_COND_MSG(!m_RaytracingList.validation.pipelinePushConstantSupplied,
                                "The shader in this pipeline requires a push constant to be set before drawing, but "
                                "it's not present.");
    }

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    for (std::uint32_t i = 0; i < m_RaytracingList.state.setCount; i++) {
        if (m_RaytracingList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            // Nothing expected by this pipeline.
            continue;
        }

        if (m_RaytracingList.state.sets[i].pipelineExpectedFormat != m_RaytracingList.state.sets[i].uniformSetFormat) {
            if (m_RaytracingList.state.sets[i].uniformSetFormat == kNoSetFormat) {
                RUNIC_ERR_FAIL_MSG("Uniforms were never supplied for set (" + std::to_string(i) +
                                   ") at the time of drawing, which are required by the pipeline.");
            } else if (m_UniformSetOwner.Owns(m_RaytracingList.state.sets[i].uniformSet)) {
                UniformSet *us = m_UniformSetOwner.GetOrNull(m_RaytracingList.state.sets[i].uniformSet);
                RUNIC_ERR_FAIL_MSG("Uniforms supplied for set (" + std::to_string(i) + "):\n" +
                                   ShaderUniformDebug(us->shaderId, static_cast<int>(us->shaderSet)) +
                                   "\nare not the same format as required by the pipeline shader. Pipeline shader "
                                   "requires the following bindings:\n" +
                                   ShaderUniformDebug(m_RaytracingList.state.layoutDefiningShader));
            } else {
                RUNIC_ERR_FAIL_MSG("Uniforms supplied for set (" + std::to_string(i) +
                                   ", which was just freed) are not the same format as required by the pipeline "
                                   "shader. Pipeline shader requires the following bindings:\n" +
                                   ShaderUniformDebug(m_RaytracingList.state.layoutDefiningShader));
            }
        }
    }

    // Prepare descriptor sets if the API doesn't use pipeline barriers.
    if (!m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers)) {
        for (std::uint32_t i = 0; i < m_RaytracingList.state.setCount; i++) {
            if (m_RaytracingList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
                // Nothing expected by this pipeline.
                continue;
            }

            m_DrawGraph.AddRaytracingListUniformSetPrepareForUse(m_RaytracingList.state.layoutDefiningShaderDriverId,
                                                                 m_RaytracingList.state.sets[i].uniformSetDriverId, i);
        }
    }

    // Bind descriptor sets.
    for (std::uint32_t i = 0; i < m_RaytracingList.state.setCount; i++) {
        if (m_RaytracingList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            continue; // Nothing expected by this pipeline.
        }
        if (!m_RaytracingList.state.sets[i].bound) {
            // All good, see if this requires re-binding.
            m_DrawGraph.AddRaytracingListBindUniformSet(m_RaytracingList.state.layoutDefiningShaderDriverId,
                                                        m_RaytracingList.state.sets[i].uniformSetDriverId, i);

            UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(m_RaytracingList.state.sets[i].uniformSet);
            UniformSetUpdateShared(uniformSet);

            m_DrawGraph.AddRaytracingListUsages(uniformSet->drawTrackers, uniformSet->drawTrackersUsage);

            m_RaytracingList.state.sets[i].bound = true;
        }
    }

    const std::uint32_t shaderGroupHandleSize =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupHandleSize));
    const std::uint32_t shaderGroupHandleAlignment =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupHandleAlignment));
    const std::uint32_t shaderGroupBaseAlignment =
        static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::ShaderGroupBaseAlignment));

    const std::uint32_t shaderGroupStride = Stepify(shaderGroupHandleSize, shaderGroupHandleAlignment);
    const std::uint32_t raygenShaderGroupStride = Stepify(shaderGroupStride, shaderGroupBaseAlignment);

    RUNIC_ERR_FAIL_COND(raygenShaderIndex >= m_RaytracingList.state.raygenShaderCount);

    ShaderBindingTable raygenSbt;
    raygenSbt.buffer = m_RaytracingList.state.sbtBuffer;
    raygenSbt.offset = raygenShaderIndex * raygenShaderGroupStride;
    raygenSbt.stride = raygenShaderGroupStride;
    raygenSbt.size = raygenShaderGroupStride;

    ShaderBindingTable missSbt;
    missSbt.buffer = m_RaytracingList.state.sbtBuffer;
    missSbt.offset =
        Stepify(m_RaytracingList.state.raygenShaderCount * raygenShaderGroupStride, shaderGroupBaseAlignment);
    missSbt.stride = shaderGroupStride;
    missSbt.size = m_RaytracingList.state.missShaderCount * shaderGroupStride;

    HitShaderBindingTable *hitSbt = m_HitSbtOwner.GetOrNull(hitSbtId);
    RUNIC_ERR_FAIL_NULL(hitSbt);
    RUNIC_ERR_FAIL_COND(hitSbt->raytracingPipeline != m_RaytracingList.state.pipelineDriverId);

    ShaderBindingTable rddHitSbt;
    const Core::Result<void> err = HitSbtBufferUpdate(hitSbt, hitSbtId, rddHitSbt);
    RUNIC_ERR_FAIL_COND(!err);

    if (hitSbt->drawTracker != nullptr) {
        m_DrawGraph.AddRaytracingListUsage(hitSbt->drawTracker, RenderGraph::ResourceUsage::StorageBufferRead);
    }

    m_DrawGraph.AddRaytracingListTraceRays(raygenSbt, missSbt, rddHitSbt, width, height, depth);
    m_RaytracingList.state.traceCount++;
}

void RenderingDevice::RaytracingListEnd() {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_RaytracingList.active);

    m_DrawGraph.AddRaytracingListEnd();

    m_RaytracingList = RaytracingList();
}

/***********************/
/**** COMPUTE LISTS ****/
/***********************/

ComputeListId RenderingDevice::ComputeListBegin() {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kInvalidId);

    RUNIC_ERR_FAIL_COND_V_MSG(m_ComputeList.active, kInvalidId, "Only one compute list can be active at the same time.");
    RUNIC_ERR_FAIL_COND_V_MSG(m_RaytracingList.active, kInvalidId,
                              "Only one raytracing list can be active at the same time.");

    m_ComputeList.active = true;

    m_DrawGraph.AddComputeListBegin();

    return kComputeListId;
}

void RenderingDevice::ComputeListBindComputePipeline(ComputeListId list, ComputePipelineId computePipeline) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kComputeListId);
    RUNIC_ERR_FAIL_COND(!m_ComputeList.active);

    const ComputePipeline *pipeline = m_ComputePipelineOwner.GetOrNull(computePipeline);
    RUNIC_ERR_FAIL_NULL(pipeline);

    if (Core::Rid(computePipeline) == m_ComputeList.state.pipeline) {
        return; // Redundant state, return.
    }

    m_ComputeList.state.pipeline = computePipeline;

    m_DrawGraph.AddComputeListBindPipeline(pipeline->driverId);

    if (m_ComputeList.state.pipelineShader != pipeline->shader) {
        // Shader changed, so descriptor sets may become incompatible.

        const std::uint32_t pcount = static_cast<std::uint32_t>(pipeline->setFormats.size()); // Formats count in this pipeline.
        m_ComputeList.state.setCount = std::max(m_ComputeList.state.setCount, pcount);
        const std::uint32_t *pformats = pipeline->setFormats.data(); // Pipeline set formats.

        std::uint32_t firstInvalidSet = kAllSetsValid; // All valid by default.
        if (pipeline->pushConstantSize != m_ComputeList.state.pipelinePushConstantSize) {
            // All sets must be invalidated as the pipeline layout is not compatible if the push constant range is
            // different.
            m_ComputeList.state.pipelinePushConstantSize = pipeline->pushConstantSize;
            m_ComputeList.state.pushConstantSize = 0;
            firstInvalidSet = 0;
        } else {
            switch (static_cast<ShaderChangeInvalidation>(m_Driver->ApiTraitGet(ApiTrait::ShaderChangeInvalidation))) {
            case ShaderChangeInvalidation::AllBoundUniformSets: {
                firstInvalidSet = 0;
            } break;
            case ShaderChangeInvalidation::IncompatibleSetsPlusCascade: {
                for (std::uint32_t i = 0; i < pcount; i++) {
                    if (m_ComputeList.state.sets[i].pipelineExpectedFormat != pformats[i]) {
                        firstInvalidSet = i;
                        break;
                    }
                }
            } break;
            case ShaderChangeInvalidation::AllOrNoneAccordingToLayoutHash: {
                if (m_ComputeList.state.pipelineShaderLayoutHash != pipeline->shaderLayoutHash) {
                    firstInvalidSet = 0;
                }
            } break;
            }
        }

        for (std::uint32_t i = 0; i < pcount; i++) {
            m_ComputeList.state.sets[i].bound = m_ComputeList.state.sets[i].bound && i < firstInvalidSet;
            m_ComputeList.state.sets[i].pipelineExpectedFormat = pformats[i];
        }

        for (std::uint32_t i = pcount; i < m_ComputeList.state.setCount; i++) {
            // Unbind the ones above (not used) if exist.
            m_ComputeList.state.sets[i].bound = false;
        }

        m_ComputeList.state.setCount = pcount; // Update set count.

        if (pipeline->pushConstantSize) {
            // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
            m_ComputeList.validation.pipelinePushConstantSupplied = false;
        }

        m_ComputeList.state.pipelineShader = pipeline->shader;
        m_ComputeList.state.pipelineShaderDriverId = pipeline->shaderDriverId;
        m_ComputeList.state.pipelineShaderLayoutHash = pipeline->shaderLayoutHash;
        for (std::size_t axis = 0; axis < kComputeAxes; axis++) {
            m_ComputeList.state.localGroupSize[axis] = pipeline->localGroupSize[axis];
        }
    }

    // Godot keeps these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    // Update compute pass pipeline info.
    m_ComputeList.validation.pipelineActive = true;
    m_ComputeList.validation.pipelinePushConstantSize = pipeline->pushConstantSize;
}

void RenderingDevice::ComputeListBindUniformSet(ComputeListId list, UniformSetId uniformSetId, std::uint32_t index) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kComputeListId);
    RUNIC_ERR_FAIL_COND(!m_ComputeList.active);

    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(index >= m_Driver->LimitGet(Limit::MaxBoundUniformSets) || index >= kMaxUniformSets,
                            "Attempting to bind a descriptor set (" + std::to_string(index) +
                                ") greater than what the hardware supports (" +
                                std::to_string(m_Driver->LimitGet(Limit::MaxBoundUniformSets)) + ").");

    UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(uniformSetId);
    RUNIC_ERR_FAIL_NULL(uniformSet);

    if (index > m_ComputeList.state.setCount) {
        m_ComputeList.state.setCount = index;
    }

    m_ComputeList.state.sets[index].uniformSetDriverId = uniformSet->driverId; // Update set pointer.
    m_ComputeList.state.sets[index].bound = false;                             // Needs rebind.
    m_ComputeList.state.sets[index].uniformSetFormat = uniformSet->format;
    m_ComputeList.state.sets[index].uniformSet = uniformSetId;

    // Godot's check that textures bound are not attached as framebuffer bindings is disabled there (#if 0), so it is
    // not ported.
}

void RenderingDevice::ComputeListSetPushConstant(ComputeListId list, const void *data, std::uint32_t dataSize) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kComputeListId);
    RUNIC_ERR_FAIL_COND(!m_ComputeList.active);
    RUNIC_ERR_FAIL_COND_MSG(dataSize > kMaxPushConstantSize,
                            "Push constants can't be bigger than 128 bytes to maintain compatibility.");

    // Godot checks this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(dataSize != m_ComputeList.validation.pipelinePushConstantSize,
                            "This compute pipeline requires (" +
                                std::to_string(m_ComputeList.validation.pipelinePushConstantSize) +
                                ") bytes of push constant data, supplied: (" + std::to_string(dataSize) + ")");

    m_DrawGraph.AddComputeListSetPushConstant(m_ComputeList.state.pipelineShaderDriverId, data, dataSize);

    // Store it in the state in case we need to restart the compute list.
    std::memcpy(m_ComputeList.state.pushConstantData, data, dataSize);
    m_ComputeList.state.pushConstantSize = dataSize;

    // Godot keeps this in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    m_ComputeList.validation.pipelinePushConstantSupplied = true;
}

void RenderingDevice::ComputeListDispatch(ComputeListId list, std::uint32_t xGroups, std::uint32_t yGroups,
                                          std::uint32_t zGroups) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kComputeListId);
    RUNIC_ERR_FAIL_COND(!m_ComputeList.active);

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(xGroups == 0, "Dispatch amount of X compute groups (" + std::to_string(xGroups) +
                                              ") is zero.");
    RUNIC_ERR_FAIL_COND_MSG(zGroups == 0, "Dispatch amount of Z compute groups (" + std::to_string(zGroups) +
                                              ") is zero.");
    RUNIC_ERR_FAIL_COND_MSG(yGroups == 0, "Dispatch amount of Y compute groups (" + std::to_string(yGroups) +
                                              ") is zero.");
    RUNIC_ERR_FAIL_COND_MSG(xGroups > m_Driver->LimitGet(Limit::MaxComputeWorkgroupCountX),
                            "Dispatch amount of X compute groups (" + std::to_string(xGroups) +
                                ") is larger than device limit (" +
                                std::to_string(m_Driver->LimitGet(Limit::MaxComputeWorkgroupCountX)) + ")");
    RUNIC_ERR_FAIL_COND_MSG(yGroups > m_Driver->LimitGet(Limit::MaxComputeWorkgroupCountY),
                            "Dispatch amount of Y compute groups (" + std::to_string(yGroups) +
                                ") is larger than device limit (" +
                                std::to_string(m_Driver->LimitGet(Limit::MaxComputeWorkgroupCountY)) + ")");
    RUNIC_ERR_FAIL_COND_MSG(zGroups > m_Driver->LimitGet(Limit::MaxComputeWorkgroupCountZ),
                            "Dispatch amount of Z compute groups (" + std::to_string(zGroups) +
                                ") is larger than device limit (" +
                                std::to_string(m_Driver->LimitGet(Limit::MaxComputeWorkgroupCountZ)) + ")");

    RUNIC_ERR_FAIL_COND_MSG(!m_ComputeList.validation.pipelineActive,
                            "No compute pipeline was set before attempting to draw.");

    if (m_ComputeList.validation.pipelinePushConstantSize > 0) {
        // Using push constants, check that they were supplied.
        RUNIC_ERR_FAIL_COND_MSG(!m_ComputeList.validation.pipelinePushConstantSupplied,
                                "The shader in this pipeline requires a push constant to be set before drawing, but "
                                "it's not present.");
    }

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    for (std::uint32_t i = 0; i < m_ComputeList.state.setCount; i++) {
        if (m_ComputeList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            // Nothing expected by this pipeline.
            continue;
        }

        if (m_ComputeList.state.sets[i].pipelineExpectedFormat != m_ComputeList.state.sets[i].uniformSetFormat) {
            if (m_ComputeList.state.sets[i].uniformSetFormat == kNoSetFormat) {
                RUNIC_ERR_FAIL_MSG("Uniforms were never supplied for set (" + std::to_string(i) +
                                   ") at the time of drawing, which are required by the pipeline.");
            } else if (m_UniformSetOwner.Owns(m_ComputeList.state.sets[i].uniformSet)) {
                UniformSet *us = m_UniformSetOwner.GetOrNull(m_ComputeList.state.sets[i].uniformSet);
                RUNIC_ERR_FAIL_MSG("Uniforms supplied for set (" + std::to_string(i) + "):\n" +
                                   ShaderUniformDebug(us->shaderId, static_cast<int>(us->shaderSet)) +
                                   "\nare not the same format as required by the pipeline shader. Pipeline shader "
                                   "requires the following bindings:\n" +
                                   ShaderUniformDebug(m_ComputeList.state.pipelineShader));
            } else {
                RUNIC_ERR_FAIL_MSG("Uniforms supplied for set (" + std::to_string(i) +
                                   ", which was just freed) are not the same format as required by the pipeline "
                                   "shader. Pipeline shader requires the following bindings:\n" +
                                   ShaderUniformDebug(m_ComputeList.state.pipelineShader));
            }
        }
    }
    thread_local std::vector<DriverUniformSetId> validDescriptorIds;
    validDescriptorIds.clear();
    validDescriptorIds.resize(m_ComputeList.state.setCount);

    std::uint32_t validSetCount = 0;
    std::uint32_t firstSetIndex = 0;
    std::uint32_t lastSetIndex = 0;
    bool foundFirstSet = false;

    for (std::uint32_t i = 0; i < m_ComputeList.state.setCount; i++) {
        if (m_ComputeList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            // Nothing expected by this pipeline.
            continue;
        }

        if (!m_ComputeList.state.sets[i].bound && !foundFirstSet) {
            firstSetIndex = i;
            foundFirstSet = true;
        }
        // Prepare descriptor sets if the API doesn't use pipeline barriers.
        if (!m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers)) {
            m_DrawGraph.AddComputeListUniformSetPrepareForUse(m_ComputeList.state.pipelineShaderDriverId,
                                                              m_ComputeList.state.sets[i].uniformSetDriverId, i);
        }
    }

    // Bind descriptor sets.
    for (std::uint32_t i = firstSetIndex; i < m_ComputeList.state.setCount; i++) {
        if (m_ComputeList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            continue; // Nothing expected by this pipeline.
        }

        if (!m_ComputeList.state.sets[i].bound) {
            // Descriptor set batching
            if (m_DescriptorSetBatching) {
                // All good, see if this requires re-binding.
                if (i - lastSetIndex > 1) {
                    // If the descriptor sets are not contiguous, bind the previous ones and start a new batch.
                    m_DrawGraph.AddComputeListBindUniformSets(m_ComputeList.state.pipelineShaderDriverId,
                                                              validDescriptorIds, firstSetIndex, validSetCount);

                    firstSetIndex = i;
                    validSetCount = 1;
                    validDescriptorIds[0] = m_ComputeList.state.sets[i].uniformSetDriverId;
                } else {
                    // Otherwise, keep storing in the current batch.
                    validDescriptorIds[validSetCount] = m_ComputeList.state.sets[i].uniformSetDriverId;
                    validSetCount++;
                }

                lastSetIndex = i;
            } else {
                m_DrawGraph.AddComputeListBindUniformSet(m_ComputeList.state.pipelineShaderDriverId,
                                                         m_ComputeList.state.sets[i].uniformSetDriverId, i);
            }
            UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(m_ComputeList.state.sets[i].uniformSet);
            UniformSetUpdateShared(uniformSet);
            UniformSetUpdateClears(uniformSet);

            m_DrawGraph.AddComputeListUsages(uniformSet->drawTrackers, uniformSet->drawTrackersUsage);
            m_ComputeList.state.sets[i].bound = true;
        }
    }

    // Bind the remaining batch.
    if (validSetCount > 0) {
        m_DrawGraph.AddComputeListBindUniformSets(m_ComputeList.state.pipelineShaderDriverId, validDescriptorIds,
                                                  firstSetIndex, validSetCount);
    }
    m_DrawGraph.AddComputeListDispatch(xGroups, yGroups, zGroups);
    m_ComputeList.state.dispatchCount++;
}

void RenderingDevice::ComputeListDispatchThreads(ComputeListId list, std::uint32_t xThreads, std::uint32_t yThreads,
                                                 std::uint32_t zThreads) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kComputeListId);
    RUNIC_ERR_FAIL_COND(!m_ComputeList.active);

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(xThreads == 0, "Dispatch amount of X compute threads (" + std::to_string(xThreads) +
                                               ") is zero.");
    RUNIC_ERR_FAIL_COND_MSG(yThreads == 0, "Dispatch amount of Y compute threads (" + std::to_string(yThreads) +
                                               ") is zero.");
    RUNIC_ERR_FAIL_COND_MSG(zThreads == 0, "Dispatch amount of Z compute threads (" + std::to_string(zThreads) +
                                               ") is zero.");

    RUNIC_ERR_FAIL_COND_MSG(!m_ComputeList.validation.pipelineActive,
                            "No compute pipeline was set before attempting to draw.");

    if (m_ComputeList.validation.pipelinePushConstantSize > 0) {
        // Using push constants, check that they were supplied.
        RUNIC_ERR_FAIL_COND_MSG(!m_ComputeList.validation.pipelinePushConstantSupplied,
                                "The shader in this pipeline requires a push constant to be set before drawing, but "
                                "it's not present.");
    }

    ComputeListDispatch(list, DivisionRoundUp(xThreads, m_ComputeList.state.localGroupSize[kAxisX]),
                        DivisionRoundUp(yThreads, m_ComputeList.state.localGroupSize[kAxisY]),
                        DivisionRoundUp(zThreads, m_ComputeList.state.localGroupSize[kAxisZ]));
}

void RenderingDevice::ComputeListDispatchIndirect(ComputeListId list, BufferId bufferId, std::uint32_t offset) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(list != kComputeListId);
    RUNIC_ERR_FAIL_COND(!m_ComputeList.active);

    Buffer *buffer = m_StorageBufferOwner.GetOrNull(bufferId);
    RUNIC_ERR_FAIL_NULL(buffer);

    RUNIC_ERR_FAIL_COND_MSG(!HasFlag(buffer->usage, DriverBufferUsage::Indirect),
                            "Buffer provided was not created to do indirect dispatch.");

    RUNIC_ERR_FAIL_COND_MSG(offset + kDispatchIndirectCommandSize > buffer->size,
                            "Offset provided (+12) is past the end of buffer.");

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    RUNIC_ERR_FAIL_COND_MSG(!m_ComputeList.validation.pipelineActive,
                            "No compute pipeline was set before attempting to draw.");

    if (m_ComputeList.validation.pipelinePushConstantSize > 0) {
        // Using push constants, check that they were supplied.
        RUNIC_ERR_FAIL_COND_MSG(!m_ComputeList.validation.pipelinePushConstantSupplied,
                                "The shader in this pipeline requires a push constant to be set before drawing, but "
                                "it's not present.");
    }

    // Godot checks these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    for (std::uint32_t i = 0; i < m_ComputeList.state.setCount; i++) {
        if (m_ComputeList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            // Nothing expected by this pipeline.
            continue;
        }

        if (m_ComputeList.state.sets[i].pipelineExpectedFormat != m_ComputeList.state.sets[i].uniformSetFormat) {
            if (m_ComputeList.state.sets[i].uniformSetFormat == kNoSetFormat) {
                RUNIC_ERR_FAIL_MSG("Uniforms were never supplied for set (" + std::to_string(i) +
                                   ") at the time of drawing, which are required by the pipeline.");
            } else if (m_UniformSetOwner.Owns(m_ComputeList.state.sets[i].uniformSet)) {
                UniformSet *us = m_UniformSetOwner.GetOrNull(m_ComputeList.state.sets[i].uniformSet);
                RUNIC_ERR_FAIL_MSG("Uniforms supplied for set (" + std::to_string(i) + "):\n" +
                                   ShaderUniformDebug(us->shaderId, static_cast<int>(us->shaderSet)) +
                                   "\nare not the same format as required by the pipeline shader. Pipeline shader "
                                   "requires the following bindings:\n" +
                                   ShaderUniformDebug(m_ComputeList.state.pipelineShader));
            } else {
                RUNIC_ERR_FAIL_MSG("Uniforms supplied for set (" + std::to_string(i) +
                                   ", which was just freed) are not the same format as required by the pipeline "
                                   "shader. Pipeline shader requires the following bindings:\n" +
                                   ShaderUniformDebug(m_ComputeList.state.pipelineShader));
            }
        }
    }
    thread_local std::vector<DriverUniformSetId> validDescriptorIds;
    validDescriptorIds.clear();
    validDescriptorIds.resize(m_ComputeList.state.setCount);

    std::uint32_t validSetCount = 0;
    std::uint32_t firstSetIndex = 0;
    std::uint32_t lastSetIndex = 0;
    bool foundFirstSet = false;

    for (std::uint32_t i = 0; i < m_ComputeList.state.setCount; i++) {
        if (m_ComputeList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            // Nothing expected by this pipeline.
            continue;
        }

        if (!m_ComputeList.state.sets[i].bound && !foundFirstSet) {
            firstSetIndex = i;
            foundFirstSet = true;
        }

        // Prepare descriptor sets if the API doesn't use pipeline barriers.
        if (!m_Driver->ApiTraitGet(ApiTrait::HonorsPipelineBarriers)) {
            m_DrawGraph.AddComputeListUniformSetPrepareForUse(m_ComputeList.state.pipelineShaderDriverId,
                                                              m_ComputeList.state.sets[i].uniformSetDriverId, i);
        }
    }

    // Bind descriptor sets.
    for (std::uint32_t i = firstSetIndex; i < m_ComputeList.state.setCount; i++) {
        if (m_ComputeList.state.sets[i].pipelineExpectedFormat == kNoSetFormat) {
            continue; // Nothing expected by this pipeline.
        }

        if (!m_ComputeList.state.sets[i].bound) {
            // All good, see if this requires re-binding.
            if (i - lastSetIndex > 1) {
                // If the descriptor sets are not contiguous, bind the previous ones and start a new batch.
                m_DrawGraph.AddComputeListBindUniformSets(m_ComputeList.state.pipelineShaderDriverId, validDescriptorIds,
                                                          firstSetIndex, validSetCount);

                firstSetIndex = i;
                validSetCount = 1;
                validDescriptorIds[0] = m_ComputeList.state.sets[i].uniformSetDriverId;
            } else {
                // Otherwise, keep storing in the current batch.
                validDescriptorIds[validSetCount] = m_ComputeList.state.sets[i].uniformSetDriverId;
                validSetCount++;
            }

            lastSetIndex = i;

            UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(m_ComputeList.state.sets[i].uniformSet);
            UniformSetUpdateShared(uniformSet);
            UniformSetUpdateClears(uniformSet);

            m_DrawGraph.AddComputeListUsages(uniformSet->drawTrackers, uniformSet->drawTrackersUsage);
            m_ComputeList.state.sets[i].bound = true;
        }
    }

    // Bind the remaining batch.
    if (validSetCount > 0) {
        m_DrawGraph.AddComputeListBindUniformSets(m_ComputeList.state.pipelineShaderDriverId, validDescriptorIds,
                                                  firstSetIndex, validSetCount);
    }

    m_DrawGraph.AddComputeListDispatchIndirect(buffer->driverId, offset);
    m_ComputeList.state.dispatchCount++;

    if (buffer->drawTracker != nullptr) {
        m_DrawGraph.AddComputeListUsage(buffer->drawTracker, RenderGraph::ResourceUsage::IndirectBufferRead);
    }

    CheckTransferWorkerBuffer(buffer);
}

void RenderingDevice::ComputeListAddBarrier(ComputeListId list) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    m_ComputeListBarrierState = m_ComputeList.state;
    ComputeListEnd();
    ComputeListBegin();

    if (m_ComputeListBarrierState.pipeline.IsValid()) {
        ComputeListBindComputePipeline(list, ComputePipelineId(m_ComputeListBarrierState.pipeline));
    }

    for (std::uint32_t i = 0; i < m_ComputeListBarrierState.setCount; i++) {
        if (m_ComputeListBarrierState.sets[i].uniformSet.IsValid()) {
            ComputeListBindUniformSet(list, UniformSetId(m_ComputeListBarrierState.sets[i].uniformSet), i);
        }
    }

    if (m_ComputeListBarrierState.pushConstantSize > 0) {
        ComputeListSetPushConstant(list, m_ComputeListBarrierState.pushConstantData,
                                   m_ComputeListBarrierState.pushConstantSize);
    }
}

void RenderingDevice::ComputeListEnd() {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND(!m_ComputeList.active);

    m_DrawGraph.AddComputeListEnd();

    m_ComputeList = ComputeList();
}

// Deprecated in Godot (kept while DISABLE_DEPRECATED is off, its default): barriers are automatic.
void RenderingDevice::Barrier(BarrierMask, BarrierMask) {
    RUNIC_WARN_PRINT("Deprecated. Barriers are automatically inserted by RenderingDevice.");
}

// Deprecated in Godot (kept while DISABLE_DEPRECATED is off, its default): barriers are automatic.
void RenderingDevice::FullBarrier() {
    RUNIC_WARN_PRINT("Deprecated. Barriers are automatically inserted by RenderingDevice.");
}

/*************************/
/**** TRANSFER WORKER ****/
/*************************/

namespace {

// Godot's smallest staging buffer a transfer worker allocates: 16 KiB.
constexpr std::uint32_t kExpectedStagingBufferSizeMinimum = 16 * 1024;
// A transfer worker's staging offset when no alignment is required.
constexpr std::uint32_t kNoAlignmentOffset = 0;

std::uint32_t GetAlignmentOffset(std::uint32_t offset, std::uint32_t requiredAlign) {
    std::uint32_t alignmentOffset = (requiredAlign > 0) ? (offset % requiredAlign) : kNoAlignmentOffset;
    if (alignmentOffset != 0) {
        // If a particular alignment is required, add the offset as part of the required size.
        alignmentOffset = requiredAlign - alignmentOffset;
    }

    return alignmentOffset;
}

// Godot's Math::next_power_of_2 (core/math/math_funcs_binary.h): 0 stays 0.
constexpr std::uint32_t NextPowerOf2(std::uint32_t number) {
    if (number == 0) {
        return 0;
    }

    --number;
    number |= number >> 1;
    number |= number >> 2;
    number |= number >> 4;
    number |= number >> 8;
    number |= number >> 16;

    return ++number;
}

} // namespace

RenderingDevice::TransferWorker *RenderingDevice::AcquireTransferWorker(std::uint32_t transferSize,
                                                                        std::uint32_t requiredAlign,
                                                                        std::uint32_t &stagingOffset) {
    // Find the first worker that is not currently executing anything and has enough size for the transfer.
    // If no workers are available, we make a new one. If we're not allowed to make new ones, we wait until one of them
    // is available.
    TransferWorker *transferWorker = nullptr;
    std::uint32_t availableListIndex = 0;
    bool transferWorkerBusy = true;
    bool transferWorkerFull = true;
    {
        std::unique_lock<std::mutex> poolLock(m_TransferWorkerPoolMutex);

        // If no workers are available and we've reached the max pool capacity, wait until one of them becomes
        // available.
        const bool transferWorkerPoolFull = m_TransferWorkerPoolSize >= m_TransferWorkerPoolMaxSize;
        while (m_TransferWorkerPoolAvailableList.empty() && transferWorkerPoolFull) {
            m_TransferWorkerPoolCondition.wait(poolLock);
        }

        // Look at all available workers first.
        for (std::uint32_t i = 0; i < m_TransferWorkerPoolAvailableList.size(); i++) {
            const std::uint32_t workerIndex = m_TransferWorkerPoolAvailableList[i];
            TransferWorker *candidateWorker = m_TransferWorkerPool[workerIndex];
            candidateWorker->threadMutex.lock();

            // Figure out if the worker can fit the transfer.
            const std::uint32_t alignmentOffset =
                GetAlignmentOffset(candidateWorker->stagingBufferSizeInUse, requiredAlign);
            const std::uint32_t requiredSize = candidateWorker->stagingBufferSizeInUse + transferSize + alignmentOffset;
            const bool candidateWorkerBusy = candidateWorker->submitted;
            const bool candidateWorkerFull = requiredSize > candidateWorker->stagingBufferSizeAllocated;
            bool pickCandidate = false;
            if (!candidateWorkerBusy && !candidateWorkerFull) {
                // A worker that can fit the transfer and is not waiting for a previous execution is the best possible
                // candidate.
                pickCandidate = true;
            } else if (!candidateWorkerBusy) {
                // The worker can't fit the transfer but it's not currently doing anything.
                // We pick it as a possible candidate if the current one is busy.
                pickCandidate = transferWorkerBusy;
            } else if (!candidateWorkerFull) {
                // The worker can fit the transfer but it's currently executing previous work.
                // We pick it as a possible candidate if the current one is both busy and full.
                pickCandidate = transferWorkerBusy && transferWorkerFull;
            } else if (transferWorker == nullptr) {
                // The worker can't fit the transfer and it's currently executing work, so it's the worst candidate.
                // We only pick if no candidate has been picked yet.
                pickCandidate = true;
            }

            if (pickCandidate) {
                if (transferWorker != nullptr) {
                    // Release the lock for the worker that was picked previously.
                    transferWorker->threadMutex.unlock();
                }

                // Keep the lock active for this worker.
                transferWorker = candidateWorker;
                transferWorkerBusy = candidateWorkerBusy;
                transferWorkerFull = candidateWorkerFull;
                availableListIndex = i;

                if (!transferWorkerBusy && !transferWorkerFull) {
                    // Best possible candidate, stop searching early.
                    break;
                }
            } else {
                // Release the lock for the candidate.
                candidateWorker->threadMutex.unlock();
            }
        }

        if (transferWorker != nullptr) {
            // A worker was picked, remove it from the available list.
            m_TransferWorkerPoolAvailableList.erase(m_TransferWorkerPoolAvailableList.begin() + availableListIndex);
        } else {
            RUNIC_ASSERT_MSG(!transferWorkerPoolFull, "A transfer worker should never be created when the pool is full.");

            // No existing worker was picked, we create a new one.
            const std::uint32_t transferWorkerIndex = m_TransferWorkerPoolSize;
            ++m_TransferWorkerPoolSize;

            transferWorker = new TransferWorker;
            transferWorker->commandFence = m_Driver->FenceCreate();
            transferWorker->commandPool = m_Driver->CommandPoolCreate(m_TransferQueueFamily, CommandBufferType::Primary);
            transferWorker->commandBuffer = m_Driver->CommandBufferCreate(transferWorker->commandPool);
            transferWorker->index = transferWorkerIndex;
            m_TransferWorkerPool[transferWorkerIndex] = transferWorker;
            m_TransferWorkerOperationUsedByDraw[transferWorkerIndex] = 0;
            transferWorker->threadMutex.lock();
        }
    }

    if (transferWorker->submitted) {
        // Wait for the worker if the command buffer was submitted but it hasn't finished processing yet.
        WaitForTransferWorker(transferWorker);
    }

    std::uint32_t alignmentOffset = GetAlignmentOffset(transferWorker->stagingBufferSizeInUse, requiredAlign);
    transferWorker->maxTransferSize = std::max(transferWorker->maxTransferSize, transferSize);

    const std::uint32_t requiredSize = transferWorker->stagingBufferSizeInUse + transferSize + alignmentOffset;
    if (requiredSize > transferWorker->stagingBufferSizeAllocated) {
        // If there's not enough bytes to use on the staging buffer, we submit everything pending from the worker and
        // wait for the work to be finished.
        if (transferWorker->recording) {
            EndTransferWorker(transferWorker);
            SubmitTransferWorker(transferWorker);
        }

        if (transferWorker->submitted) {
            WaitForTransferWorker(transferWorker);
        }

        alignmentOffset = kNoAlignmentOffset;

        // If the staging buffer can't fit the transfer, we recreate the buffer.
        const std::uint32_t expectedBufferSize =
            std::max(transferWorker->maxTransferSize, kExpectedStagingBufferSizeMinimum);
        if (expectedBufferSize > transferWorker->stagingBufferSizeAllocated) {
            if (transferWorker->stagingBuffer) {
                m_Driver->BufferFree(transferWorker->stagingBuffer);
            }

            const std::uint32_t newStagingBufferSize = NextPowerOf2(expectedBufferSize);
            transferWorker->stagingBufferSizeAllocated = newStagingBufferSize;
            transferWorker->stagingBuffer = m_Driver->BufferCreate(
                newStagingBufferSize, DriverBufferUsage::TransferFrom, MemoryAllocationType::Cpu, m_FramesDrawn);
        }
    }

    // Add the alignment before storing the offset that will be returned.
    transferWorker->stagingBufferSizeInUse += alignmentOffset;

    // Store the offset to return and increment the current size.
    stagingOffset = transferWorker->stagingBufferSizeInUse;
    transferWorker->stagingBufferSizeInUse += transferSize;

    if (!transferWorker->recording) {
        // Begin the command buffer if the worker wasn't recording yet.
        m_Driver->CommandBufferBegin(transferWorker->commandBuffer);
        transferWorker->recording = true;
    }

    return transferWorker;
}

void RenderingDevice::ReleaseTransferWorker(TransferWorker *transferWorker) {
    transferWorker->threadMutex.unlock();

    m_TransferWorkerPoolMutex.lock();
    m_TransferWorkerPoolAvailableList.push_back(transferWorker->index);
    m_TransferWorkerPoolMutex.unlock();
    m_TransferWorkerPoolCondition.notify_one();
}

void RenderingDevice::EndTransferWorker(TransferWorker *transferWorker) {
    m_Driver->CommandBufferEnd(transferWorker->commandBuffer);
    transferWorker->recording = false;
}

void RenderingDevice::SubmitTransferWorker(TransferWorker *transferWorker,
                                           std::span<const DriverSemaphoreId> signalSemaphores) {
    (void)m_Driver->CommandQueueExecuteAndPresent(m_TransferQueue, {}, SpanOfOne(transferWorker->commandBuffer),
                                                  signalSemaphores, transferWorker->commandFence, {});

    for (std::size_t i = 0; i < signalSemaphores.size(); i++) {
        // Indicate the frame should wait on these semaphores before executing the main command buffer.
        m_Frames[m_Frame].semaphoresToWaitOn.push_back(signalSemaphores[i]);
    }

    transferWorker->submitted = true;

    {
        std::lock_guard<std::mutex> lock(transferWorker->operationsMutex);
        transferWorker->operationsSubmitted = transferWorker->operationsCounter;
    }
}

void RenderingDevice::WaitForTransferWorker(TransferWorker *transferWorker) {
    (void)m_Driver->FenceWait(transferWorker->commandFence);
    m_Driver->CommandPoolReset(transferWorker->commandPool);
    transferWorker->stagingBufferSizeInUse = 0;
    transferWorker->submitted = false;

    {
        std::lock_guard<std::mutex> lock(transferWorker->operationsMutex);
        transferWorker->operationsProcessed = transferWorker->operationsSubmitted;
    }

    FlushBarriersForTransferWorker(transferWorker);
}

void RenderingDevice::FlushBarriersForTransferWorker(TransferWorker *transferWorker) {
    // Caller must have already acquired the mutex for the worker.
    if (!transferWorker->textureBarriers.empty()) {
        std::lock_guard<std::mutex> transferWorkerLock(m_TransferWorkerPoolTextureBarriersMutex);
        for (std::size_t i = 0; i < transferWorker->textureBarriers.size(); i++) {
            m_TransferWorkerPoolTextureBarriers.push_back(transferWorker->textureBarriers[i]);
        }

        transferWorker->textureBarriers.clear();
    }
}

void RenderingDevice::CheckTransferWorkerOperation(std::uint32_t transferWorkerIndex,
                                                   std::uint64_t transferWorkerOperation) {
    TransferWorker *transferWorker = m_TransferWorkerPool[transferWorkerIndex];
    std::lock_guard<std::mutex> lock(transferWorker->operationsMutex);
    std::uint64_t &dstOperation = m_TransferWorkerOperationUsedByDraw[transferWorker->index];
    dstOperation = std::max(dstOperation, transferWorkerOperation);
}

void RenderingDevice::CheckTransferWorkerBuffer(Buffer *buffer) {
    if (buffer->transferWorkerIndex >= 0) {
        CheckTransferWorkerOperation(static_cast<std::uint32_t>(buffer->transferWorkerIndex),
                                     buffer->transferWorkerOperation);
        buffer->transferWorkerIndex = kNoTransferWorker;
    }
}

void RenderingDevice::CheckTransferWorkerTexture(Texture *texture) {
    if (texture->transferWorkerIndex >= 0) {
        CheckTransferWorkerOperation(static_cast<std::uint32_t>(texture->transferWorkerIndex),
                                     texture->transferWorkerOperation);
        texture->transferWorkerIndex = kNoTransferWorker;
    }
}

void RenderingDevice::CheckTransferWorkerVertexArray(VertexArray *vertexArray) {
    if (!vertexArray->transferWorkerIndices.empty()) {
        for (std::size_t i = 0; i < vertexArray->transferWorkerIndices.size(); i++) {
            CheckTransferWorkerOperation(static_cast<std::uint32_t>(vertexArray->transferWorkerIndices[i]),
                                         vertexArray->transferWorkerOperations[i]);
        }

        vertexArray->transferWorkerIndices.clear();
        vertexArray->transferWorkerOperations.clear();
    }
}

void RenderingDevice::CheckTransferWorkerIndexArray(IndexArray *indexArray) {
    if (indexArray->transferWorkerIndex >= 0) {
        CheckTransferWorkerOperation(static_cast<std::uint32_t>(indexArray->transferWorkerIndex),
                                     indexArray->transferWorkerOperation);
        indexArray->transferWorkerIndex = kNoTransferWorker;
    }
}

void RenderingDevice::SubmitTransferWorkers(DriverCommandBufferId drawCommandBuffer) {
    std::lock_guard<std::mutex> transferWorkerLock(m_TransferWorkerPoolMutex);
    for (std::uint32_t i = 0; i < m_TransferWorkerPoolSize; i++) {
        TransferWorker *worker = m_TransferWorkerPool[i];
        if (drawCommandBuffer) {
            std::lock_guard<std::mutex> lock(worker->operationsMutex);
            if (worker->operationsProcessed >= m_TransferWorkerOperationUsedByDraw[worker->index]) {
                // The operation used by the draw has already been processed, we don't need to wait on the worker.
                continue;
            }
        }

        {
            std::lock_guard<std::mutex> lock(worker->threadMutex);
            if (worker->recording) {
                const std::span<const DriverSemaphoreId> semaphores =
                    drawCommandBuffer ? SpanOfOne(m_Frames[m_Frame].transferWorkerSemaphores[i])
                                      : std::span<const DriverSemaphoreId>();
                EndTransferWorker(worker);
                SubmitTransferWorker(worker, semaphores);
            }

            if (drawCommandBuffer) {
                FlushBarriersForTransferWorker(worker);
            }
        }
    }
}

void RenderingDevice::SubmitTransferBarriers(DriverCommandBufferId drawCommandBuffer) {
    std::lock_guard<std::mutex> transferWorkerLock(m_TransferWorkerPoolTextureBarriersMutex);
    if (!m_TransferWorkerPoolTextureBarriers.empty()) {
        m_Driver->CommandPipelineBarrier(drawCommandBuffer, PipelineStages::Copy, PipelineStages::AllCommands, {}, {},
                                         m_TransferWorkerPoolTextureBarriers, {});
        m_TransferWorkerPoolTextureBarriers.clear();
    }
}

void RenderingDevice::WaitForTransferWorkers() {
    std::lock_guard<std::mutex> transferWorkerLock(m_TransferWorkerPoolMutex);
    for (std::uint32_t i = 0; i < m_TransferWorkerPoolSize; i++) {
        TransferWorker *worker = m_TransferWorkerPool[i];
        std::lock_guard<std::mutex> lock(worker->threadMutex);
        if (worker->submitted) {
            WaitForTransferWorker(worker);
        }
    }
}

void RenderingDevice::FreeTransferWorkers() {
    std::lock_guard<std::mutex> transferWorkerLock(m_TransferWorkerPoolMutex);
    for (std::uint32_t i = 0; i < m_TransferWorkerPoolSize; i++) {
        TransferWorker *worker = m_TransferWorkerPool[i];
        m_Driver->FenceFree(worker->commandFence);
        m_Driver->BufferFree(worker->stagingBuffer);
        m_Driver->CommandPoolFree(worker->commandPool);
        delete worker;
    }

    m_TransferWorkerPoolSize = 0;
}

/***********************/
/**** COMMAND GRAPH ****/
/***********************/

namespace {

// Godot's p_presented and p_present arguments of the frame calls.
constexpr bool kFramePresented = true;
constexpr bool kDontPresent = false;
// A frame records into one command buffer, unless driver workarounds split it.
constexpr std::uint32_t kFrameCommandBuffers = 1;
// Each chained command buffer waits on the one semaphore the previous one signals.
constexpr std::size_t kChainedWaitSemaphores = 1;

} // namespace

bool RenderingDevice::TextureMakeMutable(Texture *texture, Core::Rid textureId) {
    if (texture->drawTracker != nullptr) {
        // Texture already has a tracker.
        return false;
    } else {
        if (texture->owner.IsValid()) {
            // Texture has an owner.
            Texture *ownerTexture = m_TextureOwner.GetOrNull(texture->owner);
            RUNIC_ERR_FAIL_NULL_V(ownerTexture, false);

            if (ownerTexture->drawTracker != nullptr) {
                // Create a tracker for this dependency in particular.
                if (texture->sliceType == kNoTextureSliceType) {
                    // Shared texture.
                    texture->drawTracker = ownerTexture->drawTracker;
                    texture->drawTracker->referenceCount++;
                } else {
                    // Slice texture.
                    if (ownerTexture->sliceTrackers == nullptr) {
                        ownerTexture->sliceTrackers =
                            new std::unordered_map<Math::Rect2i, RenderGraph::ResourceTracker *, Math::Rect2iHash>();
                    }
                    const auto drawTrackerIterator = ownerTexture->sliceTrackers->find(texture->sliceRect);
                    RenderGraph::ResourceTracker *drawTracker = nullptr;
                    if (drawTrackerIterator != ownerTexture->sliceTrackers->end()) {
                        // Reuse the tracker at the matching rectangle.
                        drawTracker = drawTrackerIterator->second;
                    } else {
                        // Create a new tracker and store it on the map.
                        drawTracker = RenderGraph::ResourceTrackerCreate();
                        drawTracker->parent = ownerTexture->drawTracker;
                        drawTracker->textureDriverId = texture->driverId;
                        drawTracker->textureSize = Math::IVec2(texture->width, texture->height);
                        drawTracker->textureSubresources = texture->BarrierRange();
                        drawTracker->textureUsage = texture->usageFlags;
                        drawTracker->textureSliceOrDirtyRect = texture->sliceRect;
                        (*ownerTexture->sliceTrackers)[texture->sliceRect] = drawTracker;
                    }

                    texture->drawTracker = drawTracker;
                    texture->drawTracker->referenceCount++;
                }

                if (textureId.IsValid()) {
                    DependenciesMakeMutable(textureId, texture->drawTracker);
                }
            } else {
                // Delegate this to the owner instead, as it'll make all its dependencies mutable.
                TextureMakeMutable(ownerTexture, texture->owner);
            }
        } else {
            // Regular texture.
            texture->drawTracker = RenderGraph::ResourceTrackerCreate();
            texture->drawTracker->textureDriverId = texture->driverId;
            texture->drawTracker->textureSize = Math::IVec2(texture->width, texture->height);
            texture->drawTracker->textureSubresources = texture->BarrierRange();
            texture->drawTracker->textureUsage = texture->usageFlags;
            texture->drawTracker->isDiscardable = texture->isDiscardable;
            texture->drawTracker->referenceCount = 1;

            if (textureId.IsValid()) {
                if (texture->hasInitialData) {
                    // If the texture was initialized with initial data but wasn't made mutable from the start, assume
                    // the texture sampling usage.
                    texture->drawTracker->usage = RenderGraph::ResourceUsage::TextureSample;
                }

                DependenciesMakeMutable(textureId, texture->drawTracker);
            }
        }

        return true;
    }
}

bool RenderingDevice::BufferMakeMutable(Buffer *buffer, Core::Rid bufferId) {
    if (buffer->drawTracker != nullptr) {
        // Buffer already has a tracker.
        return false;
    } else {
        // Create a tracker for the buffer and make all its dependencies mutable.
        buffer->drawTracker = RenderGraph::ResourceTrackerCreate();
        buffer->drawTracker->bufferDriverId = buffer->driverId;
        if (bufferId.IsValid()) {
            DependenciesMakeMutable(bufferId, buffer->drawTracker);
        }

        return true;
    }
}

bool RenderingDevice::VertexArrayMakeMutable(VertexArray *vertexArray, Core::Rid resourceId,
                                             RenderGraph::ResourceTracker *resourceTracker) {
    if (!vertexArray->untrackedBuffers.contains(resourceId)) {
        // Vertex array thinks the buffer is already tracked or does not use it.
        return false;
    } else {
        // Vertex array is aware of the buffer but it isn't being tracked.
        vertexArray->drawTrackers.push_back(resourceTracker);
        vertexArray->untrackedBuffers.erase(resourceId);
        return true;
    }
}

bool RenderingDevice::IndexArrayMakeMutable(IndexArray *indexArray, RenderGraph::ResourceTracker *resourceTracker) {
    if (indexArray->drawTracker != nullptr) {
        // Index array already has a tracker.
        return false;
    } else {
        // Index array should assign the tracker from the buffer.
        indexArray->drawTracker = resourceTracker;
        return true;
    }
}

bool RenderingDevice::UniformSetMakeMutable(UniformSet *uniformSet, Core::Rid resourceId,
                                            RenderGraph::ResourceTracker *resourceTracker) {
    const auto e = uniformSet->untrackedUsage.find(resourceId);
    if (e == uniformSet->untrackedUsage.end()) {
        // Uniform set thinks the resource is already tracked or does not use it.
        return false;
    } else {
        // Uniform set has seen the resource but hasn't added its tracker yet.
        uniformSet->drawTrackers.push_back(resourceTracker);
        uniformSet->drawTrackersUsage.push_back(e->second);
        uniformSet->untrackedUsage.erase(e);
        return true;
    }
}

bool RenderingDevice::AccelerationStructureMakeMutable(AccelerationStructure *accelerationStructure,
                                                       Core::Rid resourceId,
                                                       RenderGraph::ResourceTracker *resourceTracker) {
    if (!accelerationStructure->untrackedBuffers.contains(resourceId)) {
        // Acceleration structure thinks the buffer is already tracked or does not use it.
        return false;
    } else {
        // Acceleration structure is aware of the buffer but it isn't being tracked.
        accelerationStructure->drawTrackers.push_back(resourceTracker);
        accelerationStructure->untrackedBuffers.erase(resourceId);
        return true;
    }
}

bool RenderingDevice::DependencyMakeMutable(Core::Rid id, Core::Rid resourceId,
                                            RenderGraph::ResourceTracker *resourceTracker) {
    if (m_TextureOwner.Owns(id)) {
        Texture *texture = m_TextureOwner.GetOrNull(id);
        return TextureMakeMutable(texture, id);
    } else if (m_VertexArrayOwner.Owns(id)) {
        VertexArray *vertexArray = m_VertexArrayOwner.GetOrNull(id);
        return VertexArrayMakeMutable(vertexArray, resourceId, resourceTracker);
    } else if (m_IndexArrayOwner.Owns(id)) {
        IndexArray *indexArray = m_IndexArrayOwner.GetOrNull(id);
        return IndexArrayMakeMutable(indexArray, resourceTracker);
    } else if (m_UniformSetOwner.Owns(id)) {
        UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(id);
        return UniformSetMakeMutable(uniformSet, resourceId, resourceTracker);
    } else if (m_AccelerationStructureOwner.Owns(id)) {
        AccelerationStructure *accelerationStructure = m_AccelerationStructureOwner.GetOrNull(id);
        return AccelerationStructureMakeMutable(accelerationStructure, resourceId, resourceTracker);
    } else {
        RUNIC_ASSERT_MSG(false, "Unknown resource type to make mutable.");
        return false;
    }
}

bool RenderingDevice::DependenciesMakeMutableRecursive(Core::Rid id, RenderGraph::ResourceTracker *resourceTracker) {
    bool madeMutable = false;
    const auto e = m_DependencyMap.find(id);
    if (e != m_DependencyMap.end()) {
        for (const Core::Rid rid : e->second) {
            madeMutable = DependencyMakeMutable(rid, id, resourceTracker) || madeMutable;
        }
    }

    return madeMutable;
}

bool RenderingDevice::DependenciesMakeMutable(Core::Rid id, RenderGraph::ResourceTracker *resourceTracker) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);
    return DependenciesMakeMutableRecursive(id, resourceTracker);
}

/**************************/
/**** FRAME MANAGEMENT ****/
/**************************/

void RenderingDevice::FreeRid(Core::Rid rid) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    FreeDependencies(rid); // Recursively erase dependencies first, to avoid potential API problems.
    FreeInternal(rid);
}

void RenderingDevice::FreeInternal(Core::Rid id) {
    // Godot keeps the names in its dev builds only (DEV_ENABLED); this port always does (D27).
    std::string resourceName;
    if (const auto nameIt = m_ResourceNames.find(id); nameIt != m_ResourceNames.end()) {
        resourceName = nameIt->second;
        m_ResourceNames.erase(nameIt);
    }

    // Push everything so it's disposed of next time this frame index is processed (means, it's safe to do it).
    if (m_TextureOwner.Owns(id)) {
        Texture *texture = m_TextureOwner.GetOrNull(id);
        CheckTransferWorkerTexture(texture);

        RenderGraph::ResourceTracker *drawTracker = texture->drawTracker;
        if (drawTracker != nullptr) {
            drawTracker->referenceCount--;
            if (drawTracker->referenceCount == 0) {
                RenderGraph::ResourceTrackerFree(drawTracker);

                if (texture->owner.IsValid() && (texture->sliceType != kNoTextureSliceType)) {
                    // If this was a texture slice, erase the tracker from the map.
                    Texture *ownerTexture = m_TextureOwner.GetOrNull(texture->owner);
                    if (ownerTexture != nullptr && ownerTexture->sliceTrackers != nullptr) {
                        ownerTexture->sliceTrackers->erase(texture->sliceRect);

                        if (ownerTexture->sliceTrackers->empty()) {
                            delete ownerTexture->sliceTrackers;
                            ownerTexture->sliceTrackers = nullptr;
                        }
                    }
                }
            }
        }

        m_Frames[m_Frame].texturesToDisposeOf.push_back(*texture);
        m_TextureOwner.Free(id);
    } else if (m_FramebufferOwner.Owns(id)) {
        Framebuffer *framebuffer = m_FramebufferOwner.GetOrNull(id);
        m_Frames[m_Frame].framebuffersToDisposeOf.push_back(*framebuffer);

        if (framebuffer->invalidatedCallback != nullptr) {
            framebuffer->invalidatedCallback(framebuffer->invalidatedCallbackUserdata);
        }

        m_FramebufferOwner.Free(id);
    } else if (m_SamplerOwner.Owns(id)) {
        const DriverSamplerId samplerDriverId = *m_SamplerOwner.GetOrNull(id);
        m_Frames[m_Frame].samplersToDisposeOf.push_back(samplerDriverId);
        m_SamplerOwner.Free(id);
    } else if (m_VertexBufferOwner.Owns(id)) {
        Buffer *vertexBuffer = m_VertexBufferOwner.GetOrNull(id);
        CheckTransferWorkerBuffer(vertexBuffer);

        RenderGraph::ResourceTrackerFree(vertexBuffer->drawTracker);
        m_Frames[m_Frame].buffersToDisposeOf.push_back(*vertexBuffer);
        m_VertexBufferOwner.Free(id);
    } else if (m_VertexArrayOwner.Owns(id)) {
        m_VertexArrayOwner.Free(id);
    } else if (m_IndexBufferOwner.Owns(id)) {
        IndexBuffer *indexBuffer = m_IndexBufferOwner.GetOrNull(id);
        CheckTransferWorkerBuffer(indexBuffer);

        RenderGraph::ResourceTrackerFree(indexBuffer->drawTracker);
        m_Frames[m_Frame].buffersToDisposeOf.push_back(*indexBuffer);
        m_IndexBufferOwner.Free(id);
    } else if (m_IndexArrayOwner.Owns(id)) {
        m_IndexArrayOwner.Free(id);
    } else if (m_ShaderOwner.Owns(id)) {
        Shader *shader = m_ShaderOwner.GetOrNull(id);
        if (shader->driverId) { // Not placeholder?
            m_Frames[m_Frame].shadersToDisposeOf.push_back(*shader);
        }
        m_ShaderOwner.Free(id);
    } else if (m_UniformBufferOwner.Owns(id)) {
        Buffer *uniformBuffer = m_UniformBufferOwner.GetOrNull(id);
        CheckTransferWorkerBuffer(uniformBuffer);

        RenderGraph::ResourceTrackerFree(uniformBuffer->drawTracker);
        m_Frames[m_Frame].buffersToDisposeOf.push_back(*uniformBuffer);
        m_UniformBufferOwner.Free(id);
    } else if (m_TextureBufferOwner.Owns(id)) {
        Buffer *textureBuffer = m_TextureBufferOwner.GetOrNull(id);
        CheckTransferWorkerBuffer(textureBuffer);

        RenderGraph::ResourceTrackerFree(textureBuffer->drawTracker);
        m_Frames[m_Frame].buffersToDisposeOf.push_back(*textureBuffer);
        m_TextureBufferOwner.Free(id);
    } else if (m_StorageBufferOwner.Owns(id)) {
        Buffer *storageBuffer = m_StorageBufferOwner.GetOrNull(id);
        CheckTransferWorkerBuffer(storageBuffer);

        RenderGraph::ResourceTrackerFree(storageBuffer->drawTracker);
        m_Frames[m_Frame].buffersToDisposeOf.push_back(*storageBuffer);
        m_StorageBufferOwner.Free(id);
    } else if (m_UniformSetOwner.Owns(id)) {
        UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(id);
        m_Frames[m_Frame].uniformSetsToDisposeOf.push_back(*uniformSet);
        // Godot reads the callback after freeing the RID, from the element its pool keeps; this port reads it before
        // (the same values) and calls it at the same point.
        const InvalidationCallback invalidatedCallback = uniformSet->invalidatedCallback;
        void *const invalidatedCallbackUserdata = uniformSet->invalidatedCallbackUserdata;
        m_UniformSetOwner.Free(id);

        if (invalidatedCallback != nullptr) {
            invalidatedCallback(invalidatedCallbackUserdata);
        }
    } else if (m_RenderPipelineOwner.Owns(id)) {
        RenderPipeline *pipeline = m_RenderPipelineOwner.GetOrNull(id);
        m_Frames[m_Frame].renderPipelinesToDisposeOf.push_back(*pipeline);
        m_RenderPipelineOwner.Free(id);
    } else if (m_ComputePipelineOwner.Owns(id)) {
        ComputePipeline *pipeline = m_ComputePipelineOwner.GetOrNull(id);
        m_Frames[m_Frame].computePipelinesToDisposeOf.push_back(*pipeline);
        m_ComputePipelineOwner.Free(id);
    } else if (m_AccelerationStructureOwner.Owns(id)) {
        AccelerationStructure *accelerationStructure = m_AccelerationStructureOwner.GetOrNull(id);
        if (accelerationStructure->type == AccelerationStructureType::BottomLevel) {
            BlasRemoveTlasDependencies(accelerationStructure, id);
        } else if (accelerationStructure->type == AccelerationStructureType::TopLevel) {
            TlasRemoveBlasDependencies(accelerationStructure, id);
        }
        RenderGraph::ResourceTrackerFree(accelerationStructure->drawTracker);
        m_Frames[m_Frame].accelerationStructuresToDisposeOf.push_back(*accelerationStructure);
        m_AccelerationStructureOwner.Free(id);
    } else if (m_RaytracingPipelineOwner.Owns(id)) {
        RaytracingPipeline *pipeline = m_RaytracingPipelineOwner.GetOrNull(id);
        m_Frames[m_Frame].raytracingPipelinesToDisposeOf.push_back(*pipeline);
        m_RaytracingPipelineOwner.Free(id);
    } else if (m_HitSbtOwner.Owns(id)) {
        HitShaderBindingTable *hitSbt = m_HitSbtOwner.GetOrNull(id);
        RenderGraph::ResourceTrackerFree(hitSbt->drawTracker);
        m_Frames[m_Frame].buffersToDisposeOf.push_back(*hitSbt);
        m_HitSbtOwner.Free(id);
    } else {
        // Godot names the resource in its dev builds only (DEV_ENABLED); this port always does (D27).
        RUNIC_ERR_PRINT("Attempted to free invalid ID: " + std::to_string(id.GetId()) + " " + resourceName);
    }

    m_FramesPendingResourcesForProcessing = static_cast<std::uint32_t>(m_Frames.size());
}

void RenderingDevice::TextureReplaceRid(TextureId oldTexture, TextureId newTexture) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);
    RUNIC_ERR_FAIL_COND(oldTexture == newTexture);

    Texture *oldTexturePtr = m_TextureOwner.GetOrNull(oldTexture);
    RUNIC_ERR_FAIL_NULL(oldTexturePtr);
    Texture *newTexturePtr = m_TextureOwner.GetOrNull(newTexture);
    RUNIC_ERR_FAIL_NULL(newTexturePtr);

    // We must snapshot the set because we'll be mutating the dependency map.
    std::vector<Core::Rid> dependentUniformSets;
    {
        const auto deps = m_DependencyMap.find(oldTexture);
        if (deps != m_DependencyMap.end()) {
            for (const Core::Rid &dep : deps->second) {
                if (m_UniformSetOwner.Owns(dep)) {
                    dependentUniformSets.push_back(dep);
                }
            }
        }
    }

    // For each dependent uniform set, re-create its driver-level descriptor set
    // with the new texture, then queue the old descriptor set for deferred deletion.
    for (const Core::Rid &usRid : dependentUniformSets) {
        UniformSet *us = m_UniformSetOwner.GetOrNull(usRid);
        RUNIC_ERR_CONTINUE(!us);

        if (us->boundUniforms.empty()) {
            // This uniform set wasn't created with stored bindings so it can't be patched.
            FreeRid(usRid);
            continue;
        }

        Shader *shader = m_ShaderOwner.GetOrNull(us->shaderId);
        if (!shader || !shader->driverId) {
            // Shader is gone; the uniform set is orphaned. Free like normal.
            FreeRid(usRid);
            continue;
        }

        // Patch the bound uniforms.
        bool patched = false;
        for (std::size_t i = 0; i < us->boundUniforms.size(); i++) {
            Uniform &u = us->boundUniforms[i];
            const std::uint32_t idCount = u.GetIdCount();
            for (std::uint32_t j = 0; j < idCount; j++) {
                if (u.GetId(j) == Core::Rid(oldTexture)) {
                    u.SetId(j, newTexture);
                    patched = true;
                }
            }
        }

        if (!patched) {
            // This set didn't actually reference the old texture. Skip.
            continue;
        }

        const std::span<const Uniform> uniformsView(us->boundUniforms.data(), us->boundUniforms.size());
        const UniformSetId newUsRid =
            UniformSetCreate(uniformsView, ShaderId(us->shaderId), us->shaderSet, us->isLinearPool);

        if (newUsRid.IsNull()) {
            RUNIC_ERR_PRINT("Failed to re-create uniform set during texture replacement.");
            continue;
        }

        UniformSet *newUs = m_UniformSetOwner.GetOrNull(newUsRid);
        RUNIC_ERR_CONTINUE(!newUs);

        // Create a temporary UniformSet with only the driver_id so it gets freed.
        UniformSet oldUsForDisposal;
        oldUsForDisposal.driverId = us->driverId;
        m_Frames[m_Frame].uniformSetsToDisposeOf.push_back(oldUsForDisposal);

        // Copy new data in.
        us->driverId = newUs->driverId;
        us->format = newUs->format;
        us->attachableTextures = newUs->attachableTextures;
        us->drawTrackers = newUs->drawTrackers;
        us->drawTrackersUsage = newUs->drawTrackersUsage;
        us->untrackedUsage = newUs->untrackedUsage;
        us->sharedTexturesToUpdate = newUs->sharedTexturesToUpdate;
        us->pendingClearTextures = newUs->pendingClearTextures;
        us->boundUniforms = newUs->boundUniforms;

        // Replace old texture dependency with new.
        ReplaceDependency(usRid, oldTexture, newTexture);

        // Update the UniformSetCacheRD entry if this set was created through the cache. Godot's cache always exists
        // beside its device; here the device can run without one (D58), so a missing cache is skipped.
        UniformSetCacheRd *const uniformSetCache = m_UniformSetCache;
        if (uniformSetCache != nullptr && uniformSetCache->IsCacheInvalidationCallback(us->invalidatedCallback)) {
            uniformSetCache->TextureReplacedInUniformSet(us->invalidatedCallbackUserdata, oldTexture, newTexture);
        }

        // Since the real driver id is used by the original set, clear the temporary set's driver id.
        newUs->driverId = DriverUniformSetId();

        // Remove its dependency entries and free the temporary RID.
        const auto revIt = m_ReverseDependencyMap.find(newUsRid);
        if (revIt != m_ReverseDependencyMap.end()) {
            for (const Core::Rid &depOn : revIt->second) {
                const auto fwd = m_DependencyMap.find(depOn);
                if (fwd != m_DependencyMap.end()) {
                    fwd->second.erase(newUsRid);
                }
            }
            m_ReverseDependencyMap.erase(revIt);
        }
        const auto fwdIt = m_DependencyMap.find(newUsRid);
        if (fwdIt != m_DependencyMap.end()) {
            m_DependencyMap.erase(fwdIt);
        }

        m_UniformSetOwner.Free(newUsRid);
    }

    FreeRid(oldTexture);

    m_FramesPendingResourcesForProcessing = static_cast<std::uint32_t>(m_Frames.size());
}

// The full list of resources that can be named is in the VkObjectType enum.
// We just expose the resources that are owned and can be accessed easily.
void RenderingDevice::SetResourceName(Core::Rid id, const std::string &name) {
    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    if (m_TextureOwner.Owns(id)) {
        Texture *texture = m_TextureOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Texture, texture->driverId.id, name);
    } else if (m_FramebufferOwner.Owns(id)) {
        // Framebuffer *framebuffer = m_FramebufferOwner.GetOrNull(id);
        // Not implemented for now as the relationship between Framebuffer and RenderPass is very complex.
    } else if (m_SamplerOwner.Owns(id)) {
        const DriverSamplerId samplerDriverId = *m_SamplerOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Sampler, samplerDriverId.id, name);
    } else if (m_VertexBufferOwner.Owns(id)) {
        Buffer *vertexBuffer = m_VertexBufferOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Buffer, vertexBuffer->driverId.id, name);
    } else if (m_IndexBufferOwner.Owns(id)) {
        IndexBuffer *indexBuffer = m_IndexBufferOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Buffer, indexBuffer->driverId.id, name);
    } else if (m_ShaderOwner.Owns(id)) {
        Shader *shader = m_ShaderOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Shader, shader->driverId.id, name);
    } else if (m_UniformBufferOwner.Owns(id)) {
        Buffer *uniformBuffer = m_UniformBufferOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Buffer, uniformBuffer->driverId.id, name);
    } else if (m_TextureBufferOwner.Owns(id)) {
        Buffer *textureBuffer = m_TextureBufferOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Buffer, textureBuffer->driverId.id, name);
    } else if (m_StorageBufferOwner.Owns(id)) {
        Buffer *storageBuffer = m_StorageBufferOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Buffer, storageBuffer->driverId.id, name);
    } else if (m_UniformSetOwner.Owns(id)) {
        UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::UniformSet, uniformSet->driverId.id, name);
    } else if (m_RenderPipelineOwner.Owns(id)) {
        RenderPipeline *pipeline = m_RenderPipelineOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Pipeline, pipeline->driverId.id, name);
    } else if (m_ComputePipelineOwner.Owns(id)) {
        ComputePipeline *pipeline = m_ComputePipelineOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Pipeline, pipeline->driverId.id, name);
    } else if (m_AccelerationStructureOwner.Owns(id)) {
        AccelerationStructure *accelerationStructure = m_AccelerationStructureOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::AccelerationStructure, accelerationStructure->driverId.id, name);
    } else if (m_RaytracingPipelineOwner.Owns(id)) {
        RaytracingPipeline *pipeline = m_RaytracingPipelineOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::RaytracingPipeline, pipeline->driverId.id, name);
    } else if (m_HitSbtOwner.Owns(id)) {
        HitShaderBindingTable *hitSbt = m_HitSbtOwner.GetOrNull(id);
        m_Driver->SetObjectName(ObjectType::Buffer, hitSbt->driverId.id, name);
    } else {
        RUNIC_ERR_PRINT("Attempted to name invalid ID: " + std::to_string(id.GetId()));
        return;
    }
    // Godot keeps the names in its dev builds only (DEV_ENABLED); this port always does (D27).
    m_ResourceNames[id] = name;
}

void RenderingDevice::DrawCommandBeginLabel(std::string_view labelName, const LabelColor &color) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    if (!m_Context->IsDebugUtilsEnabled()) {
        return;
    }

    m_DrawGraph.BeginLabel(std::span<const char>(labelName.data(), labelName.size()), color);
}

// Deprecated in Godot (kept while DISABLE_DEPRECATED is off, its default): labels are not inserted any more.
void RenderingDevice::DrawCommandInsertLabel(std::string, const LabelColor &) {
    RUNIC_WARN_PRINT("Deprecated. Inserting labels no longer applies due to command reordering.");
}

void RenderingDevice::DrawCommandEndLabel() {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    m_DrawGraph.EndLabel();
}

std::string RenderingDevice::GetDeviceVendorName() const { return Detail::GetDeviceVendorName(m_Device); }

std::string RenderingDevice::GetDeviceName() const { return m_Device.name; }

DeviceKind RenderingDevice::GetDeviceType() const { return m_Device.type; }

std::string RenderingDevice::GetDeviceApiName() const { return m_Driver->GetApiName(); }

bool RenderingDevice::IsCompositeAlphaSupported() const { return m_Driver->IsCompositeAlphaSupported(m_MainQueue); }

std::string RenderingDevice::GetDeviceApiVersion() const { return m_Driver->GetApiVersion(); }

std::string RenderingDevice::GetDevicePipelineCacheUuid() const { return m_Driver->GetPipelineCacheUuid(); }

DriverWorkarounds RenderingDevice::GetDriverWorkarounds() const { return m_Driver->GetDriverWorkarounds(); }

void RenderingDevice::SwapBuffers(bool present) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_RENDER_ZONE_GROUPED_FIRST(profileZone, "EndFrame");
    EndFrame();

    RUNIC_RENDER_ZONE_GROUPED(profileZone, "ExecuteFrame");
    ExecuteFrame(present);

    // Advance to the next frame and begin recording again.
    m_Frame = static_cast<int>((static_cast<std::size_t>(m_Frame) + 1) % m_Frames.size());

    RUNIC_RENDER_ZONE_GROUPED(profileZone, "BeginFrame");
    BeginFrame(kFramePresented);
}

void RenderingDevice::Submit() {
    RUNIC_ERR_RENDER_THREAD_GUARD();
    RUNIC_ERR_FAIL_COND_MSG(m_IsMainInstance, "Only local devices can submit and sync.");
    RUNIC_ERR_FAIL_COND_MSG(m_LocalDeviceProcessing, "device already submitted, call sync to wait until done.");

    EndFrame();
    ExecuteFrame(kDontPresent);
    m_LocalDeviceProcessing = true;
}

void RenderingDevice::Sync() {
    RUNIC_ERR_RENDER_THREAD_GUARD();
    RUNIC_ERR_FAIL_COND_MSG(m_IsMainInstance, "Only local devices can submit and sync.");
    RUNIC_ERR_FAIL_COND_MSG(!m_LocalDeviceProcessing, "sync can only be called after a submit");

    BeginFrame(kFramePresented);
    m_LocalDeviceProcessing = false;
}

void RenderingDevice::FreePendingResources(int frame) {
    // Free in dependency usage order, so nothing weird happens.
    // Pipelines.
    while (!m_Frames[frame].renderPipelinesToDisposeOf.empty()) {
        RenderPipeline *pipeline = &m_Frames[frame].renderPipelinesToDisposeOf.front();

        m_Driver->PipelineFree(pipeline->driverId);

        m_Frames[frame].renderPipelinesToDisposeOf.pop_front();
    }

    while (!m_Frames[frame].computePipelinesToDisposeOf.empty()) {
        ComputePipeline *pipeline = &m_Frames[frame].computePipelinesToDisposeOf.front();

        m_Driver->PipelineFree(pipeline->driverId);

        m_Frames[frame].computePipelinesToDisposeOf.pop_front();
    }

    while (!m_Frames[frame].raytracingPipelinesToDisposeOf.empty()) {
        RaytracingPipeline *pipeline = &m_Frames[frame].raytracingPipelinesToDisposeOf.front();

        m_Driver->BufferFree(pipeline->sbtBuffer.driverId);
        m_BufferMemory.fetch_sub(pipeline->sbtBuffer.size);

        m_Driver->RaytracingPipelineFree(pipeline->driverId);

        m_Frames[frame].raytracingPipelinesToDisposeOf.pop_front();
    }

    // Acceleration structures.
    while (!m_Frames[frame].accelerationStructuresToDisposeOf.empty()) {
        AccelerationStructure &accelerationStructure = m_Frames[frame].accelerationStructuresToDisposeOf.front();

        m_Driver->AccelerationStructureFree(accelerationStructure.driverId);

        if (accelerationStructure.scratchBuffer) {
            m_BufferMemory.fetch_sub(m_Driver->BufferGetAllocationSize(accelerationStructure.scratchBuffer));
            m_Driver->BufferFree(accelerationStructure.scratchBuffer);
        }

        if (!accelerationStructure.instanceBuffers.empty()) {
            const std::uint32_t instanceBufferSize =
                static_cast<std::uint32_t>(m_Driver->ApiTraitGet(ApiTrait::AccelerationStructureInstanceSize)) *
                accelerationStructure.maxInstanceCount;
            for (AccelerationStructure::InstanceBuffer &instanceBuffer : accelerationStructure.instanceBuffers) {
                m_Driver->BufferUnmap(instanceBuffer.driverId);
                m_Driver->BufferFree(instanceBuffer.driverId);
            }

            m_BufferMemory.fetch_sub(instanceBufferSize * accelerationStructure.instanceBuffers.size());
        }

        m_Frames[frame].accelerationStructuresToDisposeOf.pop_front();
    }

    // Uniform sets.
    while (!m_Frames[frame].uniformSetsToDisposeOf.empty()) {
        UniformSet *uniformSet = &m_Frames[frame].uniformSetsToDisposeOf.front();

        m_Driver->UniformSetFree(uniformSet->driverId);

        m_Frames[frame].uniformSetsToDisposeOf.pop_front();
    }

    // Shaders.
    while (!m_Frames[frame].shadersToDisposeOf.empty()) {
        Shader *shader = &m_Frames[frame].shadersToDisposeOf.front();

        m_Driver->ShaderFree(shader->driverId);

        m_Frames[frame].shadersToDisposeOf.pop_front();
    }

    // Samplers.
    while (!m_Frames[frame].samplersToDisposeOf.empty()) {
        const DriverSamplerId sampler = m_Frames[frame].samplersToDisposeOf.front();

        m_Driver->SamplerFree(sampler);

        m_Frames[frame].samplersToDisposeOf.pop_front();
    }

    // Framebuffers.
    while (!m_Frames[frame].framebuffersToDisposeOf.empty()) {
        Framebuffer *framebuffer = &m_Frames[frame].framebuffersToDisposeOf.front();
        m_DrawGraph.FramebufferCacheFree(m_Driver.get(), framebuffer->framebufferCache);
        m_Frames[frame].framebuffersToDisposeOf.pop_front();
    }

    // Textures.
    while (!m_Frames[frame].texturesToDisposeOf.empty()) {
        Texture *texture = &m_Frames[frame].texturesToDisposeOf.front();
        if (texture->bound) {
            RUNIC_WARN_PRINT("Deleted a texture while it was bound.");
        }

        TextureFreeSharedFallback(texture);

        m_TextureMemory.fetch_sub(m_Driver->TextureGetAllocationSize(texture->driverId));
        m_Driver->TextureFree(texture->driverId);

        m_Frames[frame].texturesToDisposeOf.pop_front();
    }

    // Buffers.
    while (!m_Frames[frame].buffersToDisposeOf.empty()) {
        Buffer &buffer = m_Frames[frame].buffersToDisposeOf.front();
        m_Driver->BufferFree(buffer.driverId);
        m_BufferMemory.fetch_sub(buffer.size);

        m_Frames[frame].buffersToDisposeOf.pop_front();
    }

    if (m_FramesPendingResourcesForProcessing > 0u) {
        --m_FramesPendingResourcesForProcessing;
    }
}

std::uint32_t RenderingDevice::GetFrameDelay() const { return static_cast<std::uint32_t>(m_Frames.size()); }

std::uint64_t RenderingDevice::GetMemoryUsage(MemoryType type) const {
    switch (type) {
    case MemoryType::Buffers: {
        return m_BufferMemory.load();
    }
    case MemoryType::Textures: {
        return m_TextureMemory.load();
    }
    case MemoryType::Total: {
        return m_Driver->GetTotalMemoryUsed();
    }
    default: {
        RUNIC_ASSERT(false);
        return 0;
    }
    }
}

void RenderingDevice::BeginFrame(bool presented) {
    RUNIC_RENDER_ZONE_GROUPED_FIRST(profileZone, "StallForFrame");
    // Before writing to this frame, wait for it to be finished.
    StallForFrame(static_cast<std::uint32_t>(m_Frame));

    if (kCommandPoolResetEnabled) {
        RUNIC_RENDER_ZONE_GROUPED(profileZone, "m_Driver->CommandPoolReset");
        const bool reset = m_Driver->CommandPoolReset(m_Frames[m_Frame].commandPool);
        RUNIC_ERR_FAIL_COND(!reset);
    }

    if (presented) {
        RUNIC_RENDER_ZONE_GROUPED(profileZone, "UpdatePerfReport");
        UpdatePerfReport();
        m_Driver->LinearUniformSetPoolsReset(m_Frame);
    }

    // Begin recording on the frame's command buffers.
    RUNIC_RENDER_ZONE_GROUPED(profileZone, "m_Driver->BeginSegment");
    m_Driver->BeginSegment(static_cast<std::uint32_t>(m_Frame), static_cast<std::uint32_t>(m_FramesDrawn++));
    RUNIC_RENDER_ZONE_GROUPED(profileZone, "m_Driver->CommandBufferBegin");
    m_Driver->CommandBufferBegin(m_Frames[m_Frame].commandBuffer);

    // Reset the graph.
    RUNIC_RENDER_ZONE_GROUPED(profileZone, "m_DrawGraph.Begin");
    m_DrawGraph.Begin();

    // Erase pending resources.
    RUNIC_RENDER_ZONE_GROUPED(profileZone, "FreePendingResources");
    FreePendingResources(m_Frame);

    // Advance staging buffers if used.
    if (m_UploadStagingBuffers.used) {
        m_UploadStagingBuffers.current =
            (m_UploadStagingBuffers.current + 1) % static_cast<int>(m_UploadStagingBuffers.blocks.size());
        m_UploadStagingBuffers.used = false;
    }

    if (m_DownloadStagingBuffers.used) {
        m_DownloadStagingBuffers.current =
            (m_DownloadStagingBuffers.current + 1) % static_cast<int>(m_DownloadStagingBuffers.blocks.size());
        m_DownloadStagingBuffers.used = false;
    }

    if (m_Frames[m_Frame].timestampCount) {
        m_Driver->TimestampQueryPoolGetResults(m_Frames[m_Frame].timestampPool, m_Frames[m_Frame].timestampCount,
                                               m_Frames[m_Frame].timestampResultValues.data());
        m_Driver->CommandTimestampQueryPoolReset(m_Frames[m_Frame].commandBuffer, m_Frames[m_Frame].timestampPool,
                                                 m_Frames[m_Frame].timestampCount);
        std::swap(m_Frames[m_Frame].timestampNames, m_Frames[m_Frame].timestampResultNames);
        std::swap(m_Frames[m_Frame].timestampCpuValues, m_Frames[m_Frame].timestampCpuResultValues);
    }

    m_Frames[m_Frame].timestampResultCount = m_Frames[m_Frame].timestampCount;
    m_Frames[m_Frame].timestampCount = 0;
    m_Frames[m_Frame].index = m_EngineFramesDrawn;
}

void RenderingDevice::EndFrame() {
    if (m_DrawList.active) {
        RUNIC_ERR_PRINT("Found open draw list at the end of the frame, this should never happen (further drawing will "
                        "likely not work).");
    }

    if (m_ComputeList.active) {
        RUNIC_ERR_PRINT("Found open compute list at the end of the frame, this should never happen (further compute "
                        "will likely not work).");
    }

    if (m_RaytracingList.active) {
        RUNIC_ERR_PRINT("Found open raytracing list at the end of the frame, this should never happen (further "
                        "raytracing will likely not work).");
    }

    // The command buffer must be copied into a stack variable as the driver workarounds can change the command buffer
    // in use.
    DriverCommandBufferId commandBuffer = m_Frames[m_Frame].commandBuffer;
    RUNIC_RENDER_ZONE_GROUPED_FIRST(profileZone, "SubmitTransferWorkers");
    SubmitTransferWorkers(commandBuffer);
    RUNIC_RENDER_ZONE_GROUPED(profileZone, "SubmitTransferBarriers");
    SubmitTransferBarriers(commandBuffer);

    // Godot reads these switches in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    const bool reorderCommands = m_DrawGraphReorderCommands;
    const bool fullBarriers = m_DrawGraphFullBarriers;

    RUNIC_RENDER_ZONE_GROUPED(profileZone, "m_DrawGraph.End");
    m_DrawGraph.End(reorderCommands, fullBarriers, commandBuffer, m_Frames[m_Frame].commandBufferPool);
    RUNIC_RENDER_ZONE_GROUPED(profileZone, "m_Driver->CommandBufferEnd");
    m_Driver->CommandBufferEnd(commandBuffer);
    RUNIC_RENDER_ZONE_GROUPED(profileZone, "m_Driver->EndSegment");
    m_Driver->EndSegment();
}

void RenderingDevice::ExecuteChainedCmds(bool presentSwapChain, DriverFenceId drawFence,
                                         DriverSemaphoreId dstDrawSemaphoreToSignal) {
    // Execute command buffers and use semaphores to wait on the execution of the previous one.
    // Normally there's only one command buffer, but driver workarounds can force situations where
    // there'll be more.
    std::uint32_t commandBufferCount = kFrameCommandBuffers;
    RenderGraph::CommandBufferPool &bufferPool = m_Frames[m_Frame].commandBufferPool;
    if (bufferPool.buffersUsed > 0) {
        commandBufferCount += bufferPool.buffersUsed;
        bufferPool.buffersUsed = 0;
    }

    thread_local std::vector<DriverSwapChainId> swapChains;
    swapChains.clear();

    // Instead of having just one command; we have potentially many (which had to be split due to an
    // Adreno workaround on mobile, only if the workaround is active). Thus we must execute all of them
    // and chain them together via semaphores as dependent executions.
    thread_local std::vector<DriverSemaphoreId> waitSemaphores;
    waitSemaphores = m_Frames[m_Frame].semaphoresToWaitOn;

    for (std::uint32_t i = 0; i < commandBufferCount; i++) {
        DriverCommandBufferId commandBuffer;
        DriverSemaphoreId signalSemaphore;
        DriverFenceId signalFence;
        if (i > 0) {
            commandBuffer = bufferPool.buffers[i - 1];
        } else {
            commandBuffer = m_Frames[m_Frame].commandBuffer;
        }

        if (i == (commandBufferCount - 1)) {
            // This is the last command buffer, it should signal the semaphore & fence.
            signalSemaphore = dstDrawSemaphoreToSignal;
            signalFence = drawFence;

            if (presentSwapChain) {
                // Just present the swap chains as part of the last command execution.
                swapChains = m_Frames[m_Frame].swapChainsToPresent;
            }
        } else {
            signalSemaphore = bufferPool.semaphores[i];
            // Semaphores always need to be signaled if it's not the last command buffer.
        }

        (void)m_Driver->CommandQueueExecuteAndPresent(
            m_MainQueue, waitSemaphores, SpanOfOne(commandBuffer),
            signalSemaphore ? SpanOfOne(signalSemaphore) : std::span<const DriverSemaphoreId>(), signalFence,
            swapChains);

        // Make the next command buffer wait on the semaphore signaled by this one.
        waitSemaphores.resize(kChainedWaitSemaphores);
        waitSemaphores[0] = signalSemaphore;
    }

    m_Frames[m_Frame].semaphoresToWaitOn.clear();
}

void RenderingDevice::ExecuteFrame(bool present) {
    // Check whether this frame should present the swap chains and in which queue.
    const bool frameCanPresent = present && !m_Frames[m_Frame].swapChainsToPresent.empty();
    const bool separatePresentQueue = m_MainQueue != m_PresentQueue;

    // The semaphore is required if the frame can be presented and a separate present queue is used;
    // since the separate queue will wait for that semaphore before presenting.
    const DriverSemaphoreId semaphore =
        (frameCanPresent && separatePresentQueue) ? m_Frames[m_Frame].semaphore : DriverSemaphoreId();
    const bool presentSwapChain = frameCanPresent && !separatePresentQueue;

    ExecuteChainedCmds(presentSwapChain, m_Frames[m_Frame].fence, semaphore);
    // Indicate the fence has been signaled so the next time the frame's contents need to be
    // used, the CPU needs to wait on the work to be completed.
    m_Frames[m_Frame].fenceSignaled = true;

    if (frameCanPresent) {
        if (separatePresentQueue) {
            // Issue the presentation separately if the presentation queue is different from the main queue.
            (void)m_Driver->CommandQueueExecuteAndPresent(m_PresentQueue, SpanOfOne(m_Frames[m_Frame].semaphore), {}, {},
                                                          {}, m_Frames[m_Frame].swapChainsToPresent);
        }

        m_Frames[m_Frame].swapChainsToPresent.clear();
    }
}

void RenderingDevice::StallForFrame(std::uint32_t frame) {
    thread_local std::vector<std::uint8_t> packedByteArray;

    if (m_Frames[frame].fenceSignaled) {
        RUNIC_RENDER_ZONE_GROUPED_FIRST(profileZone, "m_Driver->FenceWait");
        (void)m_Driver->FenceWait(m_Frames[frame].fence);
        m_Frames[frame].fenceSignaled = false;

        // Flush any pending requests for asynchronous buffer downloads.
        if (!m_Frames[frame].downloadBufferGetDataRequests.empty()) {
            RUNIC_RENDER_ZONE_GROUPED(profileZone, "flush asynchronous buffer downloads");
            for (std::size_t i = 0; i < m_Frames[frame].downloadBufferGetDataRequests.size(); i++) {
                const BufferGetDataRequest &request = m_Frames[frame].downloadBufferGetDataRequests[i];
                packedByteArray.resize(request.size);

                std::uint32_t arrayOffset = 0;
                for (std::uint32_t j = 0; j < request.frameLocalCount; j++) {
                    const std::uint32_t localIndex = request.frameLocalIndex + j;
                    const BufferCopyRegion &region = m_Frames[frame].downloadBufferCopyRegions[localIndex];
                    std::uint8_t *bufferData = m_Driver->BufferMap(m_Frames[frame].downloadBufferStagingBuffers[localIndex]);
                    std::memcpy(&packedByteArray[arrayOffset], &bufferData[region.dstOffset], region.size);
                    m_Driver->BufferUnmap(m_Frames[frame].downloadBufferStagingBuffers[localIndex]);
                    arrayOffset += static_cast<std::uint32_t>(region.size);
                }

                request.callback(packedByteArray);
            }

            m_Frames[frame].downloadBufferStagingBuffers.clear();
            m_Frames[frame].downloadBufferCopyRegions.clear();
            m_Frames[frame].downloadBufferGetDataRequests.clear();
        }

        // Flush any pending requests for asynchronous texture downloads.
        if (!m_Frames[frame].downloadTextureGetDataRequests.empty()) {
            RUNIC_RENDER_ZONE_GROUPED(profileZone, "flush asynchronous texture downloads");
            for (std::size_t i = 0; i < m_Frames[frame].downloadTextureGetDataRequests.size(); i++) {
                const TextureGetDataRequest &request = m_Frames[frame].downloadTextureGetDataRequests[i];
                const std::uint32_t textureSize =
                    ImageFormatRequiredSize(request.format, request.width, request.height, request.depth, request.mipmaps);
                packedByteArray.resize(textureSize);

                // Find the block size of the texture's format.
                std::uint32_t blockW = 0;
                std::uint32_t blockH = 0;
                FormatBlockDimensions(request.format, blockW, blockH);

                const std::uint32_t blockSize = FormatBlockByteSize(request.format);
                const std::uint32_t pixelSize = FormatPixelSize(request.format);
                const std::uint32_t regionSize = m_TextureDownloadRegionSizePx;

                for (std::uint32_t j = 0; j < request.frameLocalCount; j++) {
                    const std::uint32_t localIndex = request.frameLocalIndex + j;
                    const BufferTextureCopyRegion &region = m_Frames[frame].downloadBufferTextureCopyRegions[localIndex];
                    const std::uint32_t w = Stepify(request.width >> region.textureSubresource.mipmap, blockW);
                    const std::uint32_t h = Stepify(request.height >> region.textureSubresource.mipmap, blockH);
                    const std::uint32_t regionW =
                        std::min(regionSize, w - static_cast<std::uint32_t>(region.textureOffset.x));
                    const std::uint32_t regionH =
                        std::min(regionSize, h - static_cast<std::uint32_t>(region.textureOffset.y));

                    std::uint8_t *bufferData =
                        m_Driver->BufferMap(m_Frames[frame].downloadTextureStagingBuffers[localIndex]);
                    const std::uint8_t *readPtr = bufferData + region.bufferOffset;
                    std::uint8_t *writePtr =
                        packedByteArray.data() + m_Frames[frame].downloadTextureMipmapOffsets[localIndex];
                    std::uint32_t unitSize = pixelSize;
                    if (blockW != 1 || blockH != 1) {
                        unitSize = blockSize;
                    }

                    writePtr += ((static_cast<std::uint32_t>(region.textureOffset.y) / blockH) * (w / blockW) +
                                 (static_cast<std::uint32_t>(region.textureOffset.x) / blockW)) *
                                unitSize;
                    for (std::uint32_t y = regionH / blockH; y > 0; y--) {
                        std::memcpy(writePtr, readPtr, (regionW / blockW) * unitSize);
                        writePtr += (w / blockW) * unitSize;
                        readPtr += region.rowPitch;
                    }

                    m_Driver->BufferUnmap(m_Frames[frame].downloadTextureStagingBuffers[localIndex]);
                }

                request.callback(packedByteArray);
            }

            RUNIC_RENDER_ZONE_GROUPED(profileZone, "clear buffers");
            m_Frames[frame].downloadTextureStagingBuffers.clear();
            m_Frames[frame].downloadBufferTextureCopyRegions.clear();
            m_Frames[frame].downloadTextureMipmapOffsets.clear();
            m_Frames[frame].downloadTextureGetDataRequests.clear();
        }
    }
}

void RenderingDevice::StallForPreviousFrames() {
    for (std::uint32_t i = 0; i < m_Frames.size(); i++) {
        StallForFrame(i);
    }
}

void RenderingDevice::FlushAndStallForAllFrames(bool beginFrame) {
    StallForPreviousFrames();
    EndFrame();
    ExecuteFrame(kDontPresent);

    if (beginFrame) {
        BeginFrame();
    } else {
        StallForFrame(static_cast<std::uint32_t>(m_Frame));
    }
}

namespace {

// Godot's Engine::get_gpu_index (its --gpu-index command line argument): the GPU RUNIC_GPU names, -1 when it names
// none (D58).
constexpr std::int32_t kNoGpuIndex = -1;

std::int32_t GetGpuIndex() {
    const std::string name(kGpuIndexVariable);
    const std::string_view value = EnvironmentValue(name.c_str());
    if (value.empty()) {
        return kNoGpuIndex;
    }
    std::int32_t index = kNoGpuIndex;
    const auto [ptr, error] = std::from_chars(value.data(), value.data() + value.size(), index);
    if (error != std::errc() || ptr != value.data() + value.size()) {
        RUNIC_LOG_WARNING("RUNIC: render device: {}={} is not a GPU index; ignored", name, value);
        return kNoGpuIndex;
    }
    return index;
}

// Godot's OS::get_processor_count; the standard library may not know it (0), then one.
std::uint32_t GetProcessorCount() {
    constexpr std::uint32_t kUnknownProcessorCount = 1;
    const std::uint32_t count = std::thread::hardware_concurrency();
    return count != 0 ? count : kUnknownProcessorCount;
}

// Godot's OS::get_ticks_usec: microseconds on the process's monotonic clock (Godot counts from its start; the
// timestamps are only compared with each other).
std::uint64_t GetTicksUsec() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(Core::MonotonicNow().time_since_epoch()).count());
}

// Godot's String::validate_filename (core/string/ustring.cpp): the name without the bytes up to a space at its ends,
// each character a file name cannot hold replaced by '_'.
constexpr char kInvalidFilenameCharacters[] = {':', '/', '\\', '?', '*', '"', '|', '%', '<', '>'};
constexpr char kFilenameReplacement = '_';
constexpr unsigned char kLastEdgeCharacter = 32; // Godot's strip_edges drops every character up to the space

std::string ValidateFilename(std::string_view name) {
    std::size_t begin = 0;
    std::size_t end = name.size();
    while (begin < end && static_cast<unsigned char>(name[begin]) <= kLastEdgeCharacter) {
        begin++;
    }
    while (end > begin && static_cast<unsigned char>(name[end - 1]) <= kLastEdgeCharacter) {
        end--;
    }
    std::string result(name.substr(begin, end - begin));
    for (char &c : result) {
        if (std::find(std::begin(kInvalidFilenameCharacters), std::end(kInvalidFilenameCharacters), c) !=
            std::end(kInvalidFilenameCharacters)) {
            c = kFilenameReplacement;
        }
    }
    return result;
}

// Godot's replace_char(' ', '_') and to_lower on the device's name. Godot lowers every Unicode letter; this lowers
// ASCII letters (GPU names are ASCII), leaving other UTF-8 bytes as they are.
std::string PipelineCacheDeviceName(std::string_view deviceName) {
    constexpr char kSpace = ' ';
    std::string name = ValidateFilename(deviceName);
    for (char &c : name) {
        if (c == kSpace) {
            c = kFilenameReplacement;
        } else if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return name;
}

// The pipeline cache file's name: Godot's "pipelines.<rendering method>.<device>[.editor].cache" (Godot keeps it in
// user://vulkan/, the spec's folder here).
constexpr std::string_view kPipelineCacheFilePrefix = "pipelines.";
constexpr std::string_view kPipelineCacheNameSeparator = ".";
constexpr std::string_view kPipelineCacheEditorSuffix = ".editor";
constexpr std::string_view kPipelineCacheFileExtension = ".cache";

// Godot's print_header names the rendering method: "Forward Mobile" for mobile, "Forward+" for the rest.
constexpr std::string_view kForwardMobileName = "Forward Mobile";
constexpr std::string_view kForwardPlusName = "Forward+";

// A device without a window records one frame at a time; a presenting one at least two.
constexpr std::uint32_t kWindowlessFrameCount = 1;
constexpr std::uint32_t kMinPresentingFrameCount = 2;

// The staging buffers' sizes: Godot's settings in KiB and MiB, with Godot's minimums (4 KiB blocks, 1 MiB, and room
// for four blocks).
constexpr std::uint32_t kMinStagingBlockSizeKb = 4;
constexpr std::uint32_t kMinStagingBufferMaxSizeMb = 1;
constexpr std::uint32_t kMinStagingBlocks = 4;
constexpr std::uint32_t kBytesPerKb = 1024;
constexpr std::uint64_t kBytesPerMb = 1024 * 1024;
constexpr float kBytesPerMib = 1024.0f * 1024.0f;

// Godot's _free_rids reports one leaked RID in the singular.
constexpr std::size_t kSingleLeak = 1;

} // namespace

Core::Result<void> RenderingDevice::Initialize(ContextDriver *context, WindowId mainWindow,
                                               const RenderDeviceSpec &spec) {
    RUNIC_ERR_RENDER_THREAD_GUARD_V(ErrUnavailable());

    // Godot reads these from its project settings, command line, OS and Engine; the program gives them (D58).
    m_Spec = spec;
    m_WorkerPool = spec.workerPool;

    Core::Result<void> err;
    SurfaceId mainSurface;
    // Godot also requires the device to be its singleton (the first one made); Runic has none, so every device made
    // for a window is a main instance (D64).
    m_IsMainInstance = (mainWindow != kInvalidWindowId);
    if (mainWindow != kInvalidWindowId) {
        // Retrieve the surface from the main window if it was specified.
        mainSurface = context->SurfaceGetFromWindow(mainWindow);
        RUNIC_ERR_FAIL_COND_V(!mainSurface, ErrFailed());
    }

    m_Context = context;
    m_Driver = m_Context->DriverCreate();

    RUNIC_LOG_DEBUG("RUNIC: render device: Devices:");
    std::int32_t deviceIndex = GetGpuIndex();
    const std::uint32_t deviceCount = m_Context->DeviceGetCount();
    const bool deviceIndexOutOfRange = (deviceIndex >= std::int32_t(deviceCount));
    const bool detectDevice = (deviceIndex < 0) || deviceIndexOutOfRange;

    if (deviceIndexOutOfRange) {
        RUNIC_WARN_PRINT(std::format("The specified GPU index {} is out of range on this system (0-{}). Falling back "
                                     "to automatic device selection.",
                                     deviceIndex, static_cast<std::int64_t>(deviceCount) - 1));
    }

    const bool preferIntegrated = m_Spec.preference == DevicePreference::Integrated;
    std::uint32_t deviceTypeScore = 0;
    for (std::uint32_t i = 0; i < deviceCount; i++) {
        const ContextDriver::Device &deviceOption = m_Context->DeviceGet(i);
        const std::string &name = deviceOption.name;
        const std::string vendor = Detail::GetDeviceVendorName(deviceOption);
        const std::string type = GetDeviceTypeName(deviceOption);
        const bool presentSupported = mainSurface ? m_Context->DeviceSupportsPresent(i, mainSurface) : false;
        RUNIC_LOG_DEBUG("RUNIC: render device:   #{}: {} {} - {}, {}", i, vendor, name,
                        presentSupported ? "Supported" : "Unsupported", type);
        if (detectDevice && (presentSupported || !mainSurface)) {
            // If a window was specified, present must be supported by the device to be available as an option.
            // Assign a score for each type of device and prefer the device with the higher score.
            const std::uint32_t optionScore = GetDeviceTypeScore(deviceOption, preferIntegrated);
            if (optionScore > deviceTypeScore) {
                deviceIndex = static_cast<std::int32_t>(i);
                deviceTypeScore = optionScore;
            }
        }
    }

    RUNIC_ERR_FAIL_COND_V_MSG((deviceIndex < 0) || (deviceIndex >= std::int32_t(deviceCount)), ErrCantCreate(),
                              "None of the devices supports both graphics and present queues.");

    std::uint32_t frameCount = kWindowlessFrameCount;
    if (mainSurface) {
        frameCount = std::max(kMinPresentingFrameCount, m_Spec.frameQueueSize);
    }

    m_Frame = 0;
    m_MaxTimestampQueryElements = m_Spec.maxTimestampQueryElements;

    m_Device = m_Context->DeviceGet(static_cast<std::uint32_t>(deviceIndex));
    err = m_Driver->Initialize(static_cast<std::uint32_t>(deviceIndex), frameCount);
    RUNIC_ERR_FAIL_COND_V_MSG(!err, ErrFailed(), "Failed to initialize driver for device.");

    if (m_IsMainInstance) {
        // Only the singleton instance with a display should print this information.
        std::string_view renderingMethod;
        if (m_Spec.renderingMethod == kRenderingMethodMobile) {
            renderingMethod = kForwardMobileName;
        } else {
            renderingMethod = kForwardPlusName;
        }

        // Output our device version. Godot's Engine::print_header prints it unless --no-header; here it is logged.
        RUNIC_LOG_INFO("RUNIC: render device: {} {} - {} - Using Device #{}: {} - {}", GetDeviceApiName(),
                       GetDeviceApiVersion(), renderingMethod, deviceIndex, Detail::GetDeviceVendorName(m_Device),
                       m_Device.name);
    }

    // Pick the main queue family. It is worth noting we explicitly do not request the transfer bit, as apparently the
    // specification defines that the existence of either the graphics or compute bit implies that the queue can also
    // do transfer operations, but it is optional to indicate whether it supports them or not with the dedicated
    // transfer bit if either is set.
    CommandQueueFamilyBits mainQueueBits = {};
    mainQueueBits = mainQueueBits | CommandQueueFamilyBits::Graphics;
    mainQueueBits = mainQueueBits | CommandQueueFamilyBits::Compute;

    bool getSeparateQueues = kForceSeparatePresentQueue;
    if (!kForceSeparatePresentQueue) {
        // Needing to use a separate queue for presentation is an edge case that remains to be seen what hardware
        // triggers it at all.
        m_MainQueueFamily = m_Driver->CommandQueueFamilyGet(mainQueueBits, mainSurface);
        getSeparateQueues = !m_MainQueueFamily && mainSurface;
    }
    if (getSeparateQueues) {
        // If it was not possible to find a main queue that supports the surface, we attempt to get two different
        // queues instead.
        m_MainQueueFamily = m_Driver->CommandQueueFamilyGet(mainQueueBits);
        m_PresentQueueFamily = m_Driver->CommandQueueFamilyGet(CommandQueueFamilyBits{}, mainSurface);
        RUNIC_ERR_FAIL_COND_V(!m_PresentQueueFamily, ErrFailed());
    }

    RUNIC_ERR_FAIL_COND_V(!m_MainQueueFamily, ErrFailed());

    // Create the main queue.
    constexpr bool kIdentifyAsMainQueue = true;
    m_MainQueue = m_Driver->CommandQueueCreate(m_MainQueueFamily, kIdentifyAsMainQueue);
    RUNIC_ERR_FAIL_COND_V(!m_MainQueue, ErrFailed());

    m_TransferQueueFamily = m_Driver->CommandQueueFamilyGet(CommandQueueFamilyBits::Transfer);
    if (!m_TransferQueueFamily) {
        // Use main queue family if transfer queue family is not supported.
        m_TransferQueueFamily = m_MainQueueFamily;
    }

    // Create the transfer queue.
    m_TransferQueue = m_Driver->CommandQueueCreate(m_TransferQueueFamily);
    RUNIC_ERR_FAIL_COND_V(!m_TransferQueue, ErrFailed());

    if (m_PresentQueueFamily) {
        // Create the present queue.
        m_PresentQueue = m_Driver->CommandQueueCreate(m_PresentQueueFamily);
        RUNIC_ERR_FAIL_COND_V(!m_PresentQueue, ErrFailed());
    } else {
        // Use main queue as the present queue.
        m_PresentQueue = m_MainQueue;
        m_PresentQueueFamily = m_MainQueueFamily;
    }

    // Use the processor count as the max amount of transfer workers that can be created.
    m_TransferWorkerPoolMaxSize = GetProcessorCount();

    // Pre-allocate to avoid locking a mutex when indexing into them.
    m_TransferWorkerPool.resize(m_TransferWorkerPoolMaxSize);
    m_TransferWorkerOperationUsedByDraw.resize(m_TransferWorkerPoolMaxSize);

    m_Frames.resize(frameCount);

    // Create data for all the frames.
    bool frameFailed = false;
    for (std::uint32_t i = 0; i < m_Frames.size(); i++) {
        m_Frames[i].index = 0;

        // Create command pool, command buffers, semaphores and fences.
        m_Frames[i].commandPool = m_Driver->CommandPoolCreate(m_MainQueueFamily, CommandBufferType::Primary);
        if (!m_Frames[i].commandPool) {
            frameFailed = true;
            break;
        }
        m_Frames[i].commandBuffer = m_Driver->CommandBufferCreate(m_Frames[i].commandPool);
        if (!m_Frames[i].commandBuffer) {
            frameFailed = true;
            break;
        }
        m_Frames[i].semaphore = m_Driver->SemaphoreCreate();
        if (!m_Frames[i].semaphore) {
            frameFailed = true;
            break;
        }
        m_Frames[i].fence = m_Driver->FenceCreate();
        if (!m_Frames[i].fence) {
            frameFailed = true;
            break;
        }
        m_Frames[i].fenceSignaled = false;

        // Create query pool.
        m_Frames[i].timestampPool = m_Driver->TimestampQueryPoolCreate(m_MaxTimestampQueryElements);
        m_Frames[i].timestampNames.resize(m_MaxTimestampQueryElements);
        m_Frames[i].timestampCpuValues.resize(m_MaxTimestampQueryElements);
        m_Frames[i].timestampCount = 0;
        m_Frames[i].timestampResultNames.resize(m_MaxTimestampQueryElements);
        m_Frames[i].timestampCpuResultValues.resize(m_MaxTimestampQueryElements);
        m_Frames[i].timestampResultValues.resize(m_MaxTimestampQueryElements);
        m_Frames[i].timestampResultCount = 0;

        // Assign the main queue family and command pool to the command buffer pool.
        m_Frames[i].commandBufferPool.pool = m_Frames[i].commandPool;

        // Create the semaphores for the transfer workers.
        m_Frames[i].transferWorkerSemaphores.resize(m_TransferWorkerPoolMaxSize);
        for (std::uint32_t j = 0; j < m_TransferWorkerPoolMaxSize; j++) {
            m_Frames[i].transferWorkerSemaphores[j] = m_Driver->SemaphoreCreate();
            if (!m_Frames[i].transferWorkerSemaphores[j]) {
                frameFailed = true;
                break;
            }
        }
    }

    if (frameFailed) {
        // Clean up created data.
        for (std::uint32_t i = 0; i < m_Frames.size(); i++) {
            if (m_Frames[i].commandPool) {
                m_Driver->CommandPoolFree(m_Frames[i].commandPool);
            }
            if (m_Frames[i].semaphore) {
                m_Driver->SemaphoreFree(m_Frames[i].semaphore);
            }
            if (m_Frames[i].fence) {
                m_Driver->FenceFree(m_Frames[i].fence);
            }
            if (m_Frames[i].timestampPool) {
                m_Driver->TimestampQueryPoolFree(m_Frames[i].timestampPool);
            }
            for (std::uint32_t j = 0; j < m_Frames[i].transferWorkerSemaphores.size(); j++) {
                if (m_Frames[i].transferWorkerSemaphores[j]) {
                    m_Driver->SemaphoreFree(m_Frames[i].transferWorkerSemaphores[j]);
                }
            }
        }
        m_Frames.clear();
        RUNIC_ERR_FAIL_V_MSG(ErrFailed(), "Failed to create frame data.");
    }

    // Start from frame count, so everything else is immediately old.
    m_FramesDrawn = m_Frames.size();

    // Initialize recording on the first frame.
    m_Driver->BeginSegment(static_cast<std::uint32_t>(m_Frame), static_cast<std::uint32_t>(m_FramesDrawn++));
    m_Driver->CommandBufferBegin(m_Frames[0].commandBuffer);

    // Create draw graph and start it initialized as well.

    // Godot configures these in its debug builds only (DEBUG_ENABLED); this port always does (D27).
    ConfigureDrawGraphFlags();

    m_DrawGraph.Initialize(m_Driver.get(), &RenderPassCreateFromGraph, static_cast<std::uint32_t>(m_Frames.size()),
                           m_MainQueueFamily, kSecondaryCommandBuffersPerFrame, m_WorkerPool);
    m_DrawGraph.Begin();

    for (std::uint32_t i = 0; i < m_Frames.size(); i++) {
        // Reset all queries in a query pool before doing any operations with them..
        m_Driver->CommandTimestampQueryPoolReset(m_Frames[0].commandBuffer, m_Frames[i].timestampPool,
                                                 m_MaxTimestampQueryElements);
    }

    // Convert block size from KB.
    m_UploadStagingBuffers.blockSize = m_Spec.stagingBufferBlockSizeKb;
    m_UploadStagingBuffers.blockSize = std::max(kMinStagingBlockSizeKb, m_UploadStagingBuffers.blockSize);
    m_UploadStagingBuffers.blockSize *= kBytesPerKb;

    // Convert staging buffer size from MB.
    m_UploadStagingBuffers.maxSize = m_Spec.stagingBufferMaxSizeMb;
    m_UploadStagingBuffers.maxSize = std::max<std::uint64_t>(kMinStagingBufferMaxSizeMb, m_UploadStagingBuffers.maxSize);
    m_UploadStagingBuffers.maxSize *= kBytesPerMb;
    m_UploadStagingBuffers.maxSize = std::max<std::uint64_t>(
        m_UploadStagingBuffers.maxSize, std::uint64_t(m_UploadStagingBuffers.blockSize) * kMinStagingBlocks);

    // Copy the sizes to the download staging buffers.
    m_DownloadStagingBuffers.blockSize = m_UploadStagingBuffers.blockSize;
    m_DownloadStagingBuffers.maxSize = m_UploadStagingBuffers.maxSize;

    // Godot's Math::nearest_power_of_2_templated, which gives NextPowerOf2's value for a 32-bit number.
    m_TextureUploadRegionSizePx = m_Spec.textureUploadRegionSizePx;
    m_TextureUploadRegionSizePx = NextPowerOf2(m_TextureUploadRegionSizePx);

    m_TextureDownloadRegionSizePx = m_Spec.textureDownloadRegionSizePx;
    m_TextureDownloadRegionSizePx = NextPowerOf2(m_TextureDownloadRegionSizePx);

    // Ensure current staging block is valid and at least one per frame exists.
    m_UploadStagingBuffers.current = 0;
    m_UploadStagingBuffers.used = false;
    m_UploadStagingBuffers.usageBits = DriverBufferUsage::TransferFrom;

    m_DownloadStagingBuffers.current = 0;
    m_DownloadStagingBuffers.used = false;
    m_DownloadStagingBuffers.usageBits = DriverBufferUsage::TransferTo;

    for (std::uint32_t i = 0; i < m_Frames.size(); i++) {
        // Staging was never used, create the blocks.
        err = InsertStagingBlock(m_UploadStagingBuffers);
        RUNIC_ERR_FAIL_COND_V(!err, ErrFailed());

        err = InsertStagingBlock(m_DownloadStagingBuffers);
        RUNIC_ERR_FAIL_COND_V(!err, ErrFailed());
    }

    m_DrawList = DrawList();
    m_ComputeList = ComputeList();
    m_RaytracingList = RaytracingList();

    // Runic: the program names the folder Godot calls user://vulkan/; without one there is no cache file (D64).
    const bool projectPipelineCacheEnable = m_Spec.pipelineCacheEnable && !m_Spec.pipelineCachePath.empty();
    if (m_IsMainInstance && projectPipelineCacheEnable) {
        // Only the instance that is not a local device and is also the singleton is allowed to manage a pipeline
        // cache.
        std::string fileName = std::string(kPipelineCacheFilePrefix) + m_Spec.renderingMethod +
                               std::string(kPipelineCacheNameSeparator) + PipelineCacheDeviceName(m_Device.name);
        if (m_Spec.editorHint) {
            fileName += kPipelineCacheEditorSuffix;
        }
        fileName += kPipelineCacheFileExtension;
        m_PipelineCacheFilePath = m_Spec.pipelineCachePath / fileName;

        const std::vector<std::uint8_t> cacheData = LoadPipelineCache();
        m_PipelineCacheEnabled = m_Driver->PipelineCacheCreate(cacheData);
        if (m_PipelineCacheEnabled) {
            m_PipelineCacheSize = m_Driver->PipelineCacheQuerySize();
            RUNIC_LOG_DEBUG("RUNIC: render device: Startup PSO cache ({:.1f} MiB)",
                            static_cast<float>(m_PipelineCacheSize) / kBytesPerMib);
        }
    }

    // Find the best method available for VRS on the current hardware.
    VrsDetectMethod();

    return {};
}

std::vector<std::uint8_t> RenderingDevice::LoadPipelineCache() {
    std::error_code error;
    std::filesystem::create_directories(m_PipelineCacheFilePath.parent_path(), error);

    if (std::filesystem::exists(m_PipelineCacheFilePath, error)) {
        std::ifstream file(m_PipelineCacheFilePath, std::ios::binary);
        std::vector<std::uint8_t> fileData((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        return fileData;
    } else {
        return std::vector<std::uint8_t>();
    }
}

void RenderingDevice::UpdatePipelineCache(bool closing) {
    RUNIC_ERR_FAIL_COND(!m_PipelineCacheEnabled);

    ThreadSafeLock threadSafeMethod(m_ThreadSafe);

    {
        const bool stillSaving = m_PipelineCacheSaveTask != nullptr && !m_PipelineCacheSaveTask->IsDone();
        if (stillSaving) {
            if (closing) {
                m_WorkerPool->Wait(*m_PipelineCacheSaveTask);
                m_PipelineCacheSaveTask.reset();
            } else {
                // We can't save until the currently running save is done. We'll retry next time; worst case, we'll
                // save when exiting.
                return;
            }
        }
    }

    {
        const std::size_t newPipelinesCacheSize = m_Driver->PipelineCacheQuerySize();
        RUNIC_ERR_FAIL_COND(!newPipelinesCacheSize);
        const std::size_t difference = newPipelinesCacheSize - m_PipelineCacheSize;

        bool mustSave = false;

        if (closing) {
            mustSave = difference > 0;
        } else {
            const float saveInterval = m_Spec.pipelineCacheSaveChunkSizeMb;
            mustSave = difference > 0 && static_cast<float>(difference) / kBytesPerMib >= saveInterval;
        }

        if (mustSave) {
            m_PipelineCacheSize = newPipelinesCacheSize;
        } else {
            return;
        }
    }

    if (closing || m_WorkerPool == nullptr) {
        // Without a worker pool, Godot's background save runs here.
        SavePipelineCache(this);
    } else {
        m_PipelineCacheSaveTask = std::make_unique<Core::JobGroup>();
        const Core::Job saveJob{[](void *user, Core::WorkerIndex) { SavePipelineCache(user); }, this};
        m_WorkerPool->Submit(saveJob, *m_PipelineCacheSaveTask);
    }
}

void RenderingDevice::SavePipelineCache(void *data) {
    RenderingDevice *self = static_cast<RenderingDevice *>(data);

    self->m_ThreadSafe.lock();
    const std::vector<std::uint8_t> cacheBlob = self->m_Driver->PipelineCacheSerialize();
    self->m_ThreadSafe.unlock();

    if (cacheBlob.empty()) {
        return;
    }
    RUNIC_LOG_DEBUG("RUNIC: render device: Updated PSO cache ({:.1f} MiB)",
                    static_cast<float>(cacheBlob.size()) / kBytesPerMib);

    std::ofstream f(self->m_PipelineCacheFilePath, std::ios::binary | std::ios::trunc);
    if (f.is_open()) {
        f.write(reinterpret_cast<const char *>(cacheBlob.data()), static_cast<std::streamsize>(cacheBlob.size()));
    }
}

template <typename T> void RenderingDevice::FreeRids(T &owner, const char *type) {
    const std::vector<Core::Rid> owned = owner.GetOwnedList();
    if (owned.size()) {
        if (owned.size() == kSingleLeak) {
            RUNIC_WARN_PRINT(std::format("1 RID of type \"{}\" was leaked.", type));
        } else {
            RUNIC_WARN_PRINT(std::format("{} RIDs of type \"{}\" were leaked.", owned.size(), type));
        }
        for (const Core::Rid &rid : owned) {
            // Godot prints the names in its dev builds only (DEV_ENABLED); this port always does (D27).
            if (const auto name = m_ResourceNames.find(rid); name != m_ResourceNames.end()) {
                RUNIC_LOG_INFO("RUNIC: render device:  - {}", name->second);
            }
            FreeRid(rid);
        }
    }
}

void RenderingDevice::CaptureTimestamp(const std::string &name) {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    RUNIC_ERR_FAIL_COND_MSG(m_DrawList.active && m_DrawList.state.drawCount > 0,
                            "Capturing timestamps during draw list creation is not allowed. Offending timestamp was: " +
                                name);
    RUNIC_ERR_FAIL_COND_MSG(m_ComputeList.active && m_ComputeList.state.dispatchCount > 0,
                            "Capturing timestamps during compute list creation is not allowed. Offending timestamp "
                            "was: " +
                                name);
    RUNIC_ERR_FAIL_COND_MSG(m_RaytracingList.active && m_RaytracingList.state.traceCount > 0,
                            "Capturing timestamps during raytracing list creation is not allowed. Offending timestamp "
                            "was: " +
                                name);
    RUNIC_ERR_FAIL_COND_MSG(m_Frames[m_Frame].timestampCount >= m_MaxTimestampQueryElements,
                            std::format("Tried capturing more timestamps than the configured maximum ({}). You can "
                                        "increase this limit in the project settings under 'Debug/Settings' called "
                                        "'Max Timestamp Query Elements'.",
                                        m_MaxTimestampQueryElements));

    m_DrawGraph.AddCaptureTimestamp(m_Frames[m_Frame].timestampPool, m_Frames[m_Frame].timestampCount);

    m_Frames[m_Frame].timestampNames[m_Frames[m_Frame].timestampCount] = name;
    m_Frames[m_Frame].timestampCpuValues[m_Frames[m_Frame].timestampCount] = GetTicksUsec();
    m_Frames[m_Frame].timestampCount++;
}

std::uint64_t RenderingDevice::GetDriverResource(DriverResource resource, Core::Rid rid, std::uint64_t index) {
    static_cast<void>(index); // Godot takes it and reads no index either.
    constexpr std::uint64_t kNoResource = 0;
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kNoResource);

    std::uint64_t driverId = 0;
    switch (resource) {
    case DriverResource::LogicalDevice:
    case DriverResource::PhysicalDevice:
    case DriverResource::TopmostObject:
        break;
    case DriverResource::CommandQueue:
        driverId = m_MainQueue.id;
        break;
    case DriverResource::QueueFamily:
        driverId = m_MainQueueFamily.id;
        break;
    case DriverResource::Texture:
    case DriverResource::TextureView:
    case DriverResource::TextureDataFormat: {
        Texture *tex = m_TextureOwner.GetOrNull(rid);
        RUNIC_ERR_FAIL_NULL_V(tex, kNoResource);

        driverId = tex->driverId.id;
    } break;
    case DriverResource::Sampler: {
        DriverSamplerId *samplerDriverId = m_SamplerOwner.GetOrNull(rid);
        RUNIC_ERR_FAIL_NULL_V(samplerDriverId, kNoResource);

        driverId = (*samplerDriverId).id;
    } break;
    case DriverResource::UniformSet: {
        UniformSet *uniformSet = m_UniformSetOwner.GetOrNull(rid);
        RUNIC_ERR_FAIL_NULL_V(uniformSet, kNoResource);

        driverId = uniformSet->driverId.id;
    } break;
    case DriverResource::Buffer: {
        Buffer *buffer = nullptr;
        if (m_VertexBufferOwner.Owns(rid)) {
            buffer = m_VertexBufferOwner.GetOrNull(rid);
        } else if (m_IndexBufferOwner.Owns(rid)) {
            buffer = m_IndexBufferOwner.GetOrNull(rid);
        } else if (m_UniformBufferOwner.Owns(rid)) {
            buffer = m_UniformBufferOwner.GetOrNull(rid);
        } else if (m_TextureBufferOwner.Owns(rid)) {
            buffer = m_TextureBufferOwner.GetOrNull(rid);
        } else if (m_StorageBufferOwner.Owns(rid)) {
            buffer = m_StorageBufferOwner.GetOrNull(rid);
        }
        RUNIC_ERR_FAIL_NULL_V(buffer, kNoResource);

        driverId = buffer->driverId.id;
    } break;
    case DriverResource::ComputePipeline: {
        ComputePipeline *computePipeline = m_ComputePipelineOwner.GetOrNull(rid);
        RUNIC_ERR_FAIL_NULL_V(computePipeline, kNoResource);

        driverId = computePipeline->driverId.id;
    } break;
    case DriverResource::RenderPipeline: {
        RenderPipeline *renderPipeline = m_RenderPipelineOwner.GetOrNull(rid);
        RUNIC_ERR_FAIL_NULL_V(renderPipeline, kNoResource);

        driverId = renderPipeline->driverId.id;
    } break;
    default: {
        RUNIC_ERR_FAIL_V(kNoResource);
    } break;
    }

    return m_Driver->GetResourceNativeHandle(resource, driverId);
}

std::string RenderingDevice::GetDriverAndDeviceMemoryReport() const {
    return m_Context->GetDriverAndDeviceMemoryReport();
}

std::string RenderingDevice::GetTrackedObjectName(std::uint32_t typeIndex) const {
    return m_Context->GetTrackedObjectName(typeIndex);
}

std::uint64_t RenderingDevice::GetTrackedObjectTypeCount() const { return m_Context->GetTrackedObjectTypeCount(); }

std::uint64_t RenderingDevice::GetDriverTotalMemory() const { return m_Context->GetDriverTotalMemory(); }

std::uint64_t RenderingDevice::GetDriverAllocationCount() const { return m_Context->GetDriverAllocationCount(); }

std::uint64_t RenderingDevice::GetDriverMemoryByObjectType(std::uint32_t type) const {
    return m_Context->GetDriverMemoryByObjectType(type);
}

std::uint64_t RenderingDevice::GetDriverAllocsByObjectType(std::uint32_t type) const {
    return m_Context->GetDriverAllocsByObjectType(type);
}

std::uint64_t RenderingDevice::GetDeviceTotalMemory() const { return m_Context->GetDeviceTotalMemory(); }

std::uint64_t RenderingDevice::GetDeviceAllocationCount() const { return m_Context->GetDeviceAllocationCount(); }

std::uint64_t RenderingDevice::GetDeviceMemoryByObjectType(std::uint32_t type) const {
    return m_Context->GetDeviceMemoryByObjectType(type);
}

std::uint64_t RenderingDevice::GetDeviceAllocsByObjectType(std::uint32_t type) const {
    return m_Context->GetDeviceAllocsByObjectType(type);
}

std::uint32_t RenderingDevice::GetCapturedTimestampsCount() const {
    constexpr std::uint32_t kNoTimestamps = 0;
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kNoTimestamps);
    return m_Frames[m_Frame].timestampResultCount;
}

std::uint64_t RenderingDevice::GetCapturedTimestampsFrame() const {
    constexpr std::uint64_t kNoFrame = 0;
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kNoFrame);
    return m_Frames[m_Frame].index;
}

std::uint64_t RenderingDevice::GetCapturedTimestampGpuTime(std::uint32_t index) const {
    constexpr std::uint64_t kNoTime = 0;
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kNoTime);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(index, m_Frames[m_Frame].timestampResultCount, kNoTime);
    return m_Driver->TimestampQueryResultToTime(m_Frames[m_Frame].timestampResultValues[index]);
}

std::uint64_t RenderingDevice::GetCapturedTimestampCpuTime(std::uint32_t index) const {
    constexpr std::uint64_t kNoTime = 0;
    RUNIC_ERR_RENDER_THREAD_GUARD_V(kNoTime);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(index, m_Frames[m_Frame].timestampResultCount, kNoTime);
    return m_Frames[m_Frame].timestampCpuResultValues[index];
}

std::string RenderingDevice::GetCapturedTimestampName(std::uint32_t index) const {
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(index, m_Frames[m_Frame].timestampResultCount, std::string());
    return m_Frames[m_Frame].timestampResultNames[index];
}

std::uint64_t RenderingDevice::LimitGet(Limit limit) const { return m_Driver->LimitGet(limit); }

void RenderingDevice::Finalize() {
    RUNIC_ERR_RENDER_THREAD_GUARD();

    if (!m_Frames.empty()) {
        // Wait for all frames to have finished rendering.
        constexpr bool kDontBeginFrame = false;
        FlushAndStallForAllFrames(kDontBeginFrame);
    }

    // Wait for transfer workers to finish.
    SubmitTransferWorkers();
    WaitForTransferWorkers();

    // Delete everything the graph has created.
    m_DrawGraph.Finalize();

    // Free all resources.
    FreeRids(m_RenderPipelineOwner, "Pipeline");
    FreeRids(m_ComputePipelineOwner, "Compute");
    FreeRids(m_RaytracingPipelineOwner, "RaytracingPipeline");
    FreeRids(m_AccelerationStructureOwner, "AccelerationStructure");
    FreeRids(m_HitSbtOwner, "HitShaderBindingTable");
    FreeRids(m_UniformSetOwner, "UniformSet");
    FreeRids(m_TextureBufferOwner, "TextureBuffer");
    FreeRids(m_StorageBufferOwner, "StorageBuffer");
    FreeRids(m_UniformBufferOwner, "UniformBuffer");
    FreeRids(m_ShaderOwner, "Shader");
    FreeRids(m_IndexArrayOwner, "IndexArray");
    FreeRids(m_IndexBufferOwner, "IndexBuffer");
    FreeRids(m_VertexArrayOwner, "VertexArray");
    FreeRids(m_VertexBufferOwner, "VertexBuffer");
    FreeRids(m_FramebufferOwner, "Framebuffer");
    FreeRids(m_SamplerOwner, "Sampler");
    {
        // For textures it's a bit more difficult because they may be shared.
        const std::vector<Core::Rid> owned = m_TextureOwner.GetOwnedList();
        if (owned.size()) {
            if (owned.size() == kSingleLeak) {
                RUNIC_WARN_PRINT("1 RID of type \"Texture\" was leaked.");
            } else {
                RUNIC_WARN_PRINT(std::format("{} RIDs of type \"Texture\" were leaked.", owned.size()));
            }
            std::vector<Core::Rid> ownedNonShared;
            // Free shared first.
            for (const Core::Rid &textureRid : owned) {
                if (TextureIsShared(TextureId(textureRid))) {
                    // Godot prints the names in its dev builds only (DEV_ENABLED); this port always does (D27).
                    if (const auto name = m_ResourceNames.find(textureRid); name != m_ResourceNames.end()) {
                        RUNIC_LOG_INFO("RUNIC: render device:  - {}", name->second);
                    }
                    FreeRid(textureRid);
                } else {
                    ownedNonShared.push_back(textureRid);
                }
            }
            // Free non shared second, this will avoid an error trying to free unexisting textures due to dependencies.
            for (const Core::Rid &textureRid : ownedNonShared) {
                if (const auto name = m_ResourceNames.find(textureRid); name != m_ResourceNames.end()) {
                    RUNIC_LOG_INFO("RUNIC: render device:  - {}", name->second);
                }
                FreeRid(textureRid);
            }
        }
    }

    // Erase the transfer workers after all resources have been freed.
    FreeTransferWorkers();

    // Free everything pending.
    for (std::uint32_t i = 0; i < m_Frames.size(); i++) {
        const int f = static_cast<int>((static_cast<std::size_t>(m_Frame) + i) % m_Frames.size());
        FreePendingResources(f);
        m_Driver->CommandPoolFree(m_Frames[i].commandPool);
        m_Driver->TimestampQueryPoolFree(m_Frames[i].timestampPool);
        m_Driver->SemaphoreFree(m_Frames[i].semaphore);
        m_Driver->FenceFree(m_Frames[i].fence);

        RenderGraph::CommandBufferPool &bufferPool = m_Frames[i].commandBufferPool;
        for (std::uint32_t j = 0; j < bufferPool.buffers.size(); j++) {
            m_Driver->SemaphoreFree(bufferPool.semaphores[j]);
        }

        for (std::uint32_t j = 0; j < m_Frames[i].transferWorkerSemaphores.size(); j++) {
            m_Driver->SemaphoreFree(m_Frames[i].transferWorkerSemaphores[j]);
        }
    }

    if (m_PipelineCacheEnabled) {
        constexpr bool kClosing = true;
        UpdatePipelineCache(kClosing);
        m_Driver->PipelineCacheFree();
    }

    m_Frames.clear();

    for (std::size_t i = 0; i < m_UploadStagingBuffers.blocks.size(); i++) {
        m_Driver->BufferUnmap(m_UploadStagingBuffers.blocks[i].driverId);
        m_Driver->BufferFree(m_UploadStagingBuffers.blocks[i].driverId);
    }

    for (std::size_t i = 0; i < m_DownloadStagingBuffers.blocks.size(); i++) {
        m_Driver->BufferUnmap(m_DownloadStagingBuffers.blocks[i].driverId);
        m_Driver->BufferFree(m_DownloadStagingBuffers.blocks[i].driverId);
    }

    while (m_VertexFormats.size()) {
        const auto temp = m_VertexFormats.begin();
        m_Driver->VertexFormatFree(temp->second.driverId);
        m_VertexFormats.erase(temp);
    }

    for (auto &[id, format] : m_FramebufferFormats) {
        m_Driver->RenderPassFree(format.renderPass);
    }
    m_FramebufferFormats.clear();

    // Delete the swap chains created for the screens.
    for (const auto &[window, swapChain] : m_ScreenSwapChains) {
        m_Driver->SwapChainFree(swapChain);
    }

    m_ScreenSwapChains.clear();

    // Delete the command queues.
    if (m_PresentQueue) {
        if (m_MainQueue != m_PresentQueue) {
            // Only delete the present queue if it's unique.
            m_Driver->CommandQueueFree(m_PresentQueue);
        }

        m_PresentQueue = DriverCommandQueueId();
    }

    if (m_TransferQueue) {
        if (m_MainQueue != m_TransferQueue) {
            // Only delete the transfer queue if it's unique.
            m_Driver->CommandQueueFree(m_TransferQueue);
        }

        m_TransferQueue = DriverCommandQueueId();
    }

    if (m_MainQueue) {
        m_Driver->CommandQueueFree(m_MainQueue);
        m_MainQueue = DriverCommandQueueId();
    }

    // Delete the driver once everything else has been deleted (Godot's context->driver_free).
    if (m_Driver != nullptr) {
        m_Driver.reset();
    }

    // All these should be clear at this point.
    RUNIC_ERR_FAIL_COND(m_DependencyMap.size());
    RUNIC_ERR_FAIL_COND(m_ReverseDependencyMap.size());
}

void RenderingDevice::SetMaxFps(int maxFps) {
    for (const auto &[window, swapChain] : m_ScreenSwapChains) {
        m_Driver->SwapChainSetMaxFps(swapChain, maxFps);
    }
}

std::unique_ptr<RenderingDevice> RenderingDevice::CreateLocalDevice() {
    auto rd = std::make_unique<RenderingDevice>();
    // A local device reads the same settings (Godot's are global) and shares this device's context, which must
    // outlive it.
    if (!rd->Initialize(m_Context, kInvalidWindowId, m_Spec)) {
        return nullptr;
    }
    return rd;
}

bool RenderingDevice::HasFeature(const Feature feature) const {
    // Some features can be deduced from the capabilities without querying the driver and looking at the capabilities.
    switch (feature) {
    case Feature::Multiview: {
        const MultiviewCapabilities &multiviewCapabilities = m_Driver->GetMultiviewCapabilities();
        return multiviewCapabilities.isSupported && multiviewCapabilities.maxViewCount > kSingleView;
    }
    case Feature::AttachmentVrs: {
        const FragmentShadingRateCapabilities &fsrCapabilities = m_Driver->GetFragmentShadingRateCapabilities();
        const FragmentDensityMapCapabilities &fdmCapabilities = m_Driver->GetFragmentDensityMapCapabilities();
        // The VRS_METHOD_RASTERIZATION_RATE_MAP method is managed by the Metal rendering driver, so it doesn't
        // report the SUPPORTS_ATTACHMENT_VRS feature, to avoid VRS texture creation logic.
        return fsrCapabilities.attachmentSupported || fdmCapabilities.attachmentSupported;
    }
    default:
        return m_Driver->HasFeature(feature);
    }
}

// Godot's _bind_methods and the binders after it (the RD* resource wrappers and the _*_bind_compat_* functions) stay
// out (RunicDocs › Godot-derived code › Left behind; D55).

void RenderingDevice::MakeCurrent() { m_RenderThreadId = std::this_thread::get_id(); }

RenderingDevice::~RenderingDevice() { Finalize(); }

RenderingDevice::RenderingDevice() {
    // Godot's constructor also makes the first device its singleton; Runic has none (D58).
    m_RenderThreadId = std::this_thread::get_id();
}

} // namespace Runic::Renderer::Detail
