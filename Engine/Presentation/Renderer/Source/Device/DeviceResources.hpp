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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/rendering_device.h; rewritten in Runic types.

// The render device's private state: its resources, kept in handle pools (Godot's RID owners), the
// frames in flight with what each must free once the GPU is done with it, the screens and the open
// draw or compute list.

#include "Device/RenderGraph.hpp"
#include "RenderDevice.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace Runic::Renderer::Detail {

class VulkanContext;
class VulkanDriver;

// Slots with generations: a handle is (generation << 32) | (slot + 1), so 0 is never a handle and a
// freed slot's old handles stop resolving.
template <class T> class HandlePool {
  public:
    std::uint64_t Insert(T value) {
        std::uint32_t slot = 0;
        if (!m_Free.empty()) {
            slot = m_Free.back();
            m_Free.pop_back();
        } else {
            slot = static_cast<std::uint32_t>(m_Slots.size());
            m_Slots.emplace_back();
        }
        m_Slots[slot].value = std::move(value);
        return (static_cast<std::uint64_t>(m_Slots[slot].generation) << kGenerationShift) | (slot + 1);
    }

    T *Get(std::uint64_t handle) {
        Slot *slot = Find(handle);
        return slot != nullptr ? &*slot->value : nullptr;
    }
    const T *Get(std::uint64_t handle) const { return const_cast<HandlePool *>(this)->Get(handle); }

    std::optional<T> Remove(std::uint64_t handle) {
        Slot *slot = Find(handle);
        if (slot == nullptr) {
            return std::nullopt;
        }
        std::optional<T> value = std::move(slot->value);
        slot->value.reset();
        slot->generation++;
        m_Free.push_back(static_cast<std::uint32_t>((handle & kSlotMask) - 1));
        return value;
    }

    // Removes every value, oldest slot first.
    template <class F> void Drain(F &&f) {
        for (Slot &slot : m_Slots) {
            if (slot.value) {
                f(*slot.value);
                slot.value.reset();
            }
        }
    }

  private:
    static constexpr unsigned kGenerationShift = 32;
    static constexpr std::uint64_t kSlotMask = 0xFFFFFFFFull;
    struct Slot {
        std::optional<T> value;
        std::uint32_t generation = 1;
    };
    Slot *Find(std::uint64_t handle) {
        const std::uint64_t index = handle & kSlotMask;
        if (index == 0 || index > m_Slots.size()) {
            return nullptr;
        }
        Slot &slot = m_Slots[index - 1];
        if (!slot.value || slot.generation != (handle >> kGenerationShift)) {
            return nullptr;
        }
        return &slot;
    }
    std::vector<Slot> m_Slots;
    std::vector<std::uint32_t> m_Free;
};

struct DeviceBuffer {
    DriverBufferId driver;
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    std::unique_ptr<RenderGraph::ResourceTracker> tracker;
};

struct DeviceTexture {
    DriverTextureId driver;
    TextureSpec spec;
    std::unique_ptr<RenderGraph::ResourceTracker> tracker;
};

struct DeviceShader {
    DriverShaderId driver;
    std::vector<std::vector<UniformBinding>> uniformSets;
    std::uint32_t pushConstantBytes = 0;
    bool compute = false;
};

struct DeviceUniformSet {
    DriverUniformSetId driver;
    ShaderId shader;
    std::uint32_t setIndex = 0;
    // The resources the set points at and how its shader uses them, resolved when the set is bound.
    struct Use {
        BufferId buffer;
        TextureId texture;
        RenderGraph::ResourceUsage usage = RenderGraph::ResourceUsage::None;
    };
    std::vector<Use> uses;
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
    friend bool operator<(const RenderPassKey &a, const RenderPassKey &b) {
        return std::tie(a.colors, a.depth, a.load) < std::tie(b.colors, b.depth, b.load);
    }
};

} // namespace Runic::Renderer::Detail

namespace Runic::Renderer {

struct RenderDevice::Impl {
    RenderDeviceSpec spec;
    DeviceInfo info;
    std::unique_ptr<Detail::VulkanContext> context;
    std::unique_ptr<Detail::VulkanDriver> driver;
    std::unique_ptr<Detail::RenderGraph> graph;

    Detail::HandlePool<Detail::DeviceBuffer> buffers;
    Detail::HandlePool<Detail::DeviceTexture> textures;
    Detail::HandlePool<Detail::DeviceShader> shaders;
    Detail::HandlePool<Detail::DeviceUniformSet> uniformSets;
    Detail::HandlePool<Detail::DeviceRenderPipeline> renderPipelines;
    Detail::HandlePool<Detail::DeviceComputePipeline> computePipelines;
    Detail::HandlePool<Detail::DeviceFramebuffer> framebuffers;
    Detail::HandlePool<Detail::DeviceScreen> screens;
    std::map<Detail::RenderPassKey, Detail::DriverRenderPassId> renderPasses;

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
    std::optional<RenderPipelineId> drawListPipeline;
    std::optional<ComputePipelineId> computeListPipeline;
};

} // namespace Runic::Renderer
