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

// The render device's private state: its resources, kept in handle pools (Godot's RID owners), the
// frames in flight with what each must free once the GPU is done with it, the screens and the open
// draw or compute list.

#include "Device/RenderGraph.hpp"
#include "RenderDevice.hpp"

#include "Device/HandlePool.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace Runic::Renderer::Detail {

class VulkanContext;
class DeviceDriver;

struct DeviceBuffer {
    DriverBufferId driver;
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    std::unique_ptr<RenderGraph::ResourceTracker> tracker;
};

// A texture, or a view of one (owner set): a view shares its owner's memory and graph tracker
// (Stage A tracks whole textures) and is freed with it, as Godot frees a texture's dependents.
struct DeviceTexture {
    DriverTextureId driver;
    TextureSpec spec;                                      // a view's: its format, layers and mipmaps
    std::unique_ptr<RenderGraph::ResourceTracker> tracker; // an owner's
    TextureId owner;
    std::vector<TextureId> views;
    RenderGraph::ResourceTracker *Tracker(HandlePool<DeviceTexture> &pool) {
        if (!owner) {
            return tracker.get();
        }
        DeviceTexture *ownerTexture = pool.Get(owner.value);
        return ownerTexture != nullptr ? ownerTexture->tracker.get() : nullptr;
    }
};

struct DeviceSampler {
    DriverSamplerId driver;
};

struct DeviceShader {
    DriverShaderId driver;
    ShaderLayout layout; // reflected from the SPIR-V (REN-2)
    bool compute = false;
};

struct DeviceUniformSet {
    DriverUniformSetId driver;
    ShaderId shader;
    std::uint32_t setIndex = 0;
    std::vector<UniformBinding> layout; // the set's bindings in its shader: what a pipeline must match
    // The resources the set points at and how its shader uses them, resolved when the set is bound.
    struct Use {
        BufferId buffer;
        TextureId texture;
        RenderGraph::ResourceUsage usage = RenderGraph::ResourceUsage::None;
    };
    std::vector<Use> uses{};
};

struct DeviceRenderPipeline {
    DriverPipelineId driver;
    ShaderId shader;
    DriverShaderId driverShader;
    FramebufferFormat format;
};

struct DeviceComputePipeline {
    DriverPipelineId driver;
    ShaderId shader;
    DriverShaderId driverShader;
};

struct DeviceFramebuffer {
    DriverFramebufferId driver;
    std::vector<TextureId> attachments;
    FramebufferFormat format;
    Extent size;
};

struct DeviceScreen {
    Window::Window *window = nullptr;
    SurfaceId surface;
    DriverSwapChainId swapChain;
    DriverFramebufferId framebuffer; // acquired this frame, or none
    ScreenInfo info;
};

struct DeviceFrame {
    DriverCommandPoolId commandPool;
    DriverCommandBufferId commandBuffer;
    DriverFenceId fence;
    // Godot's frame semaphore: the main queue signals it when a separate queue presents the frame.
    DriverSemaphoreId semaphore;
    bool fenceSignaled = false;
    std::vector<ScreenId> screensToPresent;
    // What was freed while this frame was recorded; run once the frame's fence has signaled.
    std::vector<std::function<void()>> pendingFrees;
};

enum class OpenList : std::uint8_t { None, Draw, Compute };

struct RenderPassKey {
    std::vector<DataFormat> colors;
    DataFormat depth = DataFormat::Undefined;
    AttachmentLoad load = AttachmentLoad::Clear;
    AttachmentLoad depthLoad = AttachmentLoad::Clear;
    friend bool operator<(const RenderPassKey &a, const RenderPassKey &b) {
        return std::tie(a.colors, a.depth, a.load, a.depthLoad) < std::tie(b.colors, b.depth, b.load, b.depthLoad);
    }
};

} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {

struct RenderDevice::Impl {
    RenderDeviceSpec spec;
    DeviceInfo info;
    std::unique_ptr<Detail::VulkanContext> context;
    std::unique_ptr<Detail::DeviceDriver> driver;
    // Godot's queues: the main one draws, computes and copies; presentation may need a family of its own.
    Detail::DriverCommandQueueFamilyId mainQueueFamily;
    Detail::DriverCommandQueueId mainQueue;
    Detail::DriverCommandQueueFamilyId presentQueueFamily;
    Detail::DriverCommandQueueId presentQueue;
    // Godot's vertex formats: one per distinct layout, kept until the device goes.
    std::vector<std::pair<std::vector<VertexAttribute>, Detail::DriverVertexFormatId>> vertexFormats;
    std::unique_ptr<Detail::RenderGraph> graph;

    Detail::HandlePool<Detail::DeviceBuffer> buffers;
    Detail::HandlePool<Detail::DeviceTexture> textures;
    Detail::HandlePool<Detail::DeviceSampler> samplers;
    Detail::HandlePool<Detail::DeviceShader> shaders;
    Detail::HandlePool<Detail::DeviceUniformSet> uniformSets;
    Detail::HandlePool<Detail::DeviceRenderPipeline> renderPipelines;
    Detail::HandlePool<Detail::DeviceComputePipeline> computePipelines;
    Detail::HandlePool<Detail::DeviceFramebuffer> framebuffers;
    Detail::HandlePool<Detail::DeviceScreen> screens;
    std::map<Detail::RenderPassKey, Detail::DriverRenderPassId> renderPasses;
    bool pipelineCacheEnabled = false; // Godot's pipeline_cache_enabled

    std::vector<Detail::DeviceFrame> frames;
    std::uint32_t frame = 0;
    std::uint64_t framesDrawn = 0;

    // The surface made for spec.window before the GPU was chosen, kept for that window's screen.
    Window::Window *pendingWindow = nullptr;
    Detail::SurfaceId pendingSurface;

    Detail::OpenList openList = Detail::OpenList::None;
    std::uint64_t listCounter = 0;
    DrawListId drawList;
    ComputeListId computeList;
    FramebufferFormat drawListFormat;
    Detail::PixelRect drawListRegion; // the open list's region: a scissor stays inside it
    std::optional<RenderPipelineId> drawListPipeline;
    std::optional<ComputePipelineId> computeListPipeline;
};

} // namespace Runic::Renderer
