#pragma once

// ImGui's renderer backend on the RenderDevice (DEV-1): the texture requests of ImGui 1.92+ (create, update,
// destroy), one vertex and one index buffer grown as needed and refilled each frame, a pipeline per framebuffer
// format (alpha blending, no cull, no depth; one color attachment), a scissor per command. It follows
// imgui_impl_vulkan's RenderDrawData with Godot's device calls in place of Vulkan's: the vertex buffer is bound at each
// command list's offset (no vertex offset in the draw call), each command draws through an index array over its range
// of the index buffer (made for the frame, freed at the next upload), and textures go away when ImGui asks, once no
// frame in flight uses them.

#include "RenderDevice.hpp"

#include <imgui.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Runic::DevOverlay::Detail {

class ImGuiRenderer {
  public:
    explicit ImGuiRenderer(Renderer::RenderDevice &device);
    ~ImGuiRenderer();
    ImGuiRenderer(const ImGuiRenderer &) = delete;
    ImGuiRenderer &operator=(const ImGuiRenderer &) = delete;

    // The shader and the sampler.
    Core::Result<void> Initialize();

    // Honours the draw data's texture requests and copies its vertices and indices to the GPU. The device
    // takes uploads only while no list is open, so this runs before the frame's lists (the overlay's
    // OnUpdate). Returns whether the frame can be drawn.
    bool Upload(ImDrawData &data);
    // Records the uploaded frame's commands into list (open on a screen or a framebuffer of that format).
    struct Drawn {
        std::uint32_t commands = 0;
        std::uint32_t vertices = 0;
    };
    Drawn Render(ImDrawData &data, Renderer::DrawListId list, Renderer::FramebufferFormatId format);

    // Frees every texture ImGui still holds (at shutdown).
    void DestroyTextures(ImVector<ImTextureData *> &textures);

  private:
    struct Texture {
        Renderer::TextureId texture;
        Renderer::UniformSetId set;
    };
    void UpdateTexture(ImTextureData &texture);
    void DestroyTexture(ImTextureData &texture);
    Renderer::RenderPipelineId PipelineFor(Renderer::FramebufferFormatId format);
    void FreeFrameIndexArrays();

    Renderer::RenderDevice &m_Device;
    Renderer::ShaderId m_Shader;
    Renderer::SamplerId m_Sampler;
    Renderer::VertexFormatId m_VertexFormat = Renderer::kInvalidFormatId;
    Renderer::BufferId m_Vertices;
    Renderer::BufferId m_Indices;
    std::uint64_t m_VertexCapacity = 0; // vertices
    std::uint64_t m_IndexCapacity = 0;  // indices
    bool m_Uploaded = false; // the last Upload's frame is on the GPU and not yet drawn
    std::unordered_map<Renderer::FramebufferFormatId, Renderer::RenderPipelineId> m_Pipelines;
    std::vector<Renderer::IndexArrayId> m_FrameIndexArrays; // the last Render's, one per command
    std::unordered_map<std::uint64_t, Texture> m_Textures; // by ImTextureID
    std::uint64_t m_NextTextureId = 1;                     // 0 is ImTextureID_Invalid
};

} // namespace Runic::DevOverlay::Detail
