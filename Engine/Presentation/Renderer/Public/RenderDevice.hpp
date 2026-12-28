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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device.h,
// servers/rendering/rendering_device_enums.h; rewritten in Runic types.
#pragma once

// Runic::Renderer's render device (REN-1): Godot's RenderingDevice in Runic types. It creates GPU
// buffers, textures, shaders, uniform sets, pipelines and framebuffers; records draw lists and
// compute lists into a render graph that orders them and places every barrier; and presents to one
// swapchain per window (a screen). The Vulkan driver, the graph and the frames in flight are
// private (Source/). Contract: ARCHITECTURE.md.
//
// Threads: one thread owns a device and calls every function (the main thread until REN-5 moves
// rendering to its own thread). Nothing here blocks except where a function says it waits for the
// GPU.

#include "RenderDeviceTypes.hpp"
#include "Result.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Window {
class Window;
}

namespace Runic::Renderer {

inline constexpr std::uint32_t kDefaultFramesInFlight = 2;
inline constexpr std::uint32_t kMaxFramesInFlight = 3;

// The Khronos validation layer (VK_LAYER_KHRONOS_validation) with synchronization validation.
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

// Godot's RenderingDeviceEnums::DeviceType (rendering_device_enums.h), in its order, which is
// VkPhysicalDeviceType's.
enum class DeviceKind : std::uint8_t { Other, Integrated, Discrete, Virtual, Cpu };

// Which GPU to use when several can draw. An environment variable overrides it for a run:
// RUNIC_GPU=<index in the order the log lists them>.
enum class DevicePreference : std::uint8_t { Discrete, Integrated };

inline constexpr std::string_view kGpuIndexVariable = "RUNIC_GPU";

struct RenderDeviceSpec {
    std::string applicationName = "RunicEngine";
    std::uint32_t framesInFlight = kDefaultFramesInFlight;
    Validation validation = kDefaultValidation;
    DevicePreference preference = DevicePreference::Discrete;
    // The window the device will present to, when it has one: its surface extensions are enabled
    // and the chosen GPU must present to it. A device without a window renders offscreen only.
    Window::Window *window = nullptr;
    // Where the pipeline cache is kept between runs (Godot's pipeline cache): loaded at Create when
    // it was saved by the same driver on the same GPU (any other file is ignored), saved by
    // SavePipelineCache and when the device is destroyed. Empty: no cache file.
    std::filesystem::path pipelineCachePath;
};

struct DeviceInfo {
    std::string name;       // "NVIDIA GeForce RTX 3050", "llvmpipe"...
    std::string apiVersion; // "1.4.357"
    DeviceKind kind = DeviceKind::Other;
    bool validation = false;  // the validation layer is on
    bool debugLabels = false; // VK_EXT_debug_utils: object names and command labels reach tools
    std::uint64_t pipelineCacheBytesLoaded = 0; // 0: no cache file, or one this GPU cannot use
};

// What the validation layer reported since the device was created (every message is also logged).
struct ValidationReport {
    std::uint32_t errors = 0;
    std::uint32_t warnings = 0;
    std::string firstMessage; // the first error or warning, for a test's failure message
};

struct ScreenInfo {
    Extent size;              // the swapchain's size in pixels
    FramebufferFormat format; // what a pipeline drawing to the screen uses
    std::uint32_t imageCount = 0;
    std::uint32_t resizes = 0; // swapchain rebuilds since CreateScreen
    std::uint64_t presents = 0;
};

class RenderDevice {
  public:
    // Opens Vulkan (through the loader found at run time), picks a GPU and creates the device.
    // Fails when no Vulkan loader or no GPU (that presents to spec.window, when given) is found.
    static Core::Result<std::unique_ptr<RenderDevice>> Create(const RenderDeviceSpec &spec);
    // Waits for the GPU, saves the pipeline cache, then frees every object still alive.
    ~RenderDevice();
    RenderDevice(const RenderDevice &) = delete;
    RenderDevice &operator=(const RenderDevice &) = delete;

    const DeviceInfo &Info() const;
    ValidationReport ValidationMessages() const;
    std::uint64_t FramesDrawn() const;

    // ---- resources: created at once, freed after the GPU has finished the frames that use them ----
    BufferId CreateBuffer(const BufferSpec &spec);
    // Copies data into the buffer through a staging buffer, ordered before the frame's later
    // commands that use it.
    Core::Result<void> UpdateBuffer(BufferId buffer, std::uint64_t offset,
                                    std::span<const std::byte> data);
    // Waits for the GPU (every recorded command runs first) and returns the buffer's contents.
    std::vector<std::byte> GetBufferData(BufferId buffer);

    TextureId CreateTexture(const TextureSpec &spec);
    // A view of texture (Godot's texture_create_shared): it shares the texture's memory, and the
    // texture outlives it. Fails (no texture) for a format not among the texture's viewFormats.
    TextureId CreateTextureView(TextureId texture, const TextureViewSpec &spec);
    // Replaces a layer's first mipmap (data as TextureSpec::initialData describes it), ordered
    // before the frame's later commands. The texture needs TextureUsage::CanUpdate.
    Core::Result<void> UpdateTexture(TextureId texture, std::uint32_t layer,
                                     std::span<const std::byte> data);
    // Waits for the GPU and returns a layer's first mipmap, rows packed (width × FormatPixelSize).
    std::vector<std::byte> GetTextureData(TextureId texture, std::uint32_t layer = 0);
    TextureSpec GetTextureSpec(TextureId texture) const; // the texture's own spec (no data)

    SamplerId CreateSampler(const SamplerSpec &spec);

    // Reflects the stages' SPIR-V for the shader's layout (uniform sets and push constants). Fails
    // (no shader, the reason logged) when the SPIR-V cannot be read or the stages disagree on a
    // binding.
    ShaderId CreateShader(const ShaderSpec &spec);
    ShaderLayout GetShaderLayout(ShaderId shader) const; // empty for no shader
    UniformSetId CreateUniformSet(std::span<const Uniform> uniforms, ShaderId shader,
                                  std::uint32_t setIndex);
    RenderPipelineId CreateRenderPipeline(const RenderPipelineSpec &spec);
    ComputePipelineId CreateComputePipeline(const ComputePipelineSpec &spec);
    FramebufferId CreateFramebuffer(const FramebufferSpec &spec);
    FramebufferFormat GetFramebufferFormat(FramebufferId framebuffer) const;

    void Free(BufferId id);
    void Free(TextureId id);
    void Free(ShaderId id);
    void Free(UniformSetId id);
    void Free(RenderPipelineId id);
    void Free(ComputePipelineId id);
    void Free(FramebufferId id);
    void Free(SamplerId id);

    // ---- screens: one swapchain per window (the window must outlive its screen) -----------------
    Core::Result<ScreenId> CreateScreen(Window::Window &window);
    // Acquires the screen's next image for this frame. When the window's size changed or the
    // swapchain went out of date, waits for the GPU and rebuilds the swapchain first. Fails while
    // the window has no area (minimized): skip drawing to it this frame.
    Core::Result<void> PrepareScreen(ScreenId screen);
    ScreenInfo GetScreenInfo(ScreenId screen) const;
    void FreeScreen(ScreenId screen); // waits for the GPU

    // ---- draw lists: one list open at a time, draw or compute ----------------------------------
    // Draws into the screen prepared this frame; its one color attachment is cleared.
    DrawListId DrawListBeginForScreen(ScreenId screen, const ClearColor &clear);
    // Draws into a framebuffer. The color attachments are loaded with load (cleared with
    // clearColors), the depth attachment with depthLoad (cleared to clearDepth). With a region, the
    // list draws only there (a shadow atlas's tile): the viewport and the scissor are the region.
    DrawListId DrawListBegin(FramebufferId framebuffer, AttachmentLoad load,
                             std::span<const ClearColor> clearColors, float clearDepth = 1.0f,
                             AttachmentLoad depthLoad = AttachmentLoad::Clear,
                             std::optional<Region> region = std::nullopt);
    void DrawListBindRenderPipeline(DrawListId list, RenderPipelineId pipeline);
    void DrawListBindUniformSet(DrawListId list, UniformSetId set, std::uint32_t setIndex);
    void DrawListBindVertexBuffer(DrawListId list, BufferId buffer, std::uint64_t offset = 0);
    // Binds buffers[i] at vertex binding i (offsets: one per buffer, or empty for zeros).
    void DrawListBindVertexBuffers(DrawListId list, std::span<const BufferId> buffers,
                                   std::span<const std::uint64_t> offsets = {});
    void DrawListBindIndexBuffer(DrawListId list, BufferId buffer, IndexFormat format,
                                 std::uint64_t offset = 0);
    // The depth bias of a pipeline made with depthBias (Godot's shadow pass sets it per light).
    void DrawListSetDepthBias(DrawListId list, float constantFactor, float slopeFactor);
    // Draws only inside rect (clipped to the list's region) until disabled (Godot's
    // draw_list_enable_scissor): an overlay's clipped widgets.
    void DrawListEnableScissor(DrawListId list, const Region &rect);
    void DrawListDisableScissor(DrawListId list);
    void DrawListSetPushConstant(DrawListId list, std::span<const std::byte> data);
    void DrawListDraw(DrawListId list, std::uint32_t vertexCount, std::uint32_t instanceCount = 1);
    void DrawListDrawIndexed(DrawListId list, std::uint32_t indexCount,
                             std::uint32_t instanceCount = 1, std::uint32_t firstIndex = 0);
    void DrawListEnd();

    ComputeListId ComputeListBegin();
    void ComputeListBindComputePipeline(ComputeListId list, ComputePipelineId pipeline);
    void ComputeListBindUniformSet(ComputeListId list, UniformSetId set, std::uint32_t setIndex);
    void ComputeListSetPushConstant(ComputeListId list, std::span<const std::byte> data);
    void ComputeListDispatch(ComputeListId list, std::uint32_t groupsX, std::uint32_t groupsY,
                             std::uint32_t groupsZ);
    void ComputeListEnd();

    // A named region of commands (RenderDoc, Nsight and the validation layers show it). Labels do
    // not nest across the graph's reordering: the graph closes and reopens them as Godot's does.
    void BeginLabel(std::string_view name, const LabelColor &color);
    void EndLabel();

    // ---- frames ---------------------------------------------------------------------------------
    // Ends the frame: the graph orders the recorded commands and places their barriers, the frame
    // is submitted and every screen prepared this frame is presented; then waits for the frame that
    // used this frame's slot framesInFlight frames ago and starts the next one.
    void SwapBuffers();
    // Submits what is recorded and waits until the GPU is idle (a test's or a tool's checkpoint).
    void Flush();

    // Writes the pipeline cache to spec.pipelineCachePath (with a header naming the GPU and driver,
    // as Godot's does). Succeeds without writing when the spec has no path.
    Core::Result<void> SavePipelineCache();

    struct Impl;

  private:
    explicit RenderDevice(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_Impl;
};

} // namespace Runic::Renderer
