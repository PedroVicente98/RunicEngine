#pragma once

// ImGui's renderer on the RenderDevice for the editor (EDT-1): DevOverlay's (DEV-1, after imgui_impl_vulkan's
// RenderDrawData, on Godot's device calls) extended to the editor's needs: every viewport's draw data of a frame is
// uploaded together, one vertex and one index buffer holding them all, and each viewport is recorded into its own
// screen's list; textures a panel shows (a viewport's render target) are registered beside ImGui's own. Each command
// draws through an index array over its range of the index buffer (made for the frame, freed at the next upload).

#include "RenderDevice.hpp"

#include <imgui.h>

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace Runic::EditorUI::Detail {

class ImGuiDeviceRenderer {
  public:
    explicit ImGuiDeviceRenderer(Renderer::RenderDevice &device);
    ~ImGuiDeviceRenderer();
    ImGuiDeviceRenderer(const ImGuiDeviceRenderer &) = delete;
    ImGuiDeviceRenderer &operator=(const ImGuiDeviceRenderer &) = delete;

    Core::Result<void> Initialize(); // the shader and the sampler

    // Honours ImGui's texture requests and copies every viewport's vertices and indices to the GPU, before the
    // frame's lists open (the device takes uploads only then). Returns whether anything can be drawn.
    bool Upload(ImVector<ImTextureData *> *textures, std::span<ImDrawData *const> viewports);
    struct Drawn {
        std::uint32_t commands = 0;
        std::uint32_t vertices = 0;
    };
    // Records one uploaded viewport's commands into list (open on a screen of that format).
    Drawn Render(const ImDrawData &data, Renderer::DrawListId list, Renderer::FramebufferFormatId format);

    // A texture of the caller's shown by ImGui::Image; the value is its ImTextureID.
    std::uint64_t Show(Renderer::TextureId texture);
    void Forget(std::uint64_t shown);

    void DestroyTextures(ImVector<ImTextureData *> &textures); // at shutdown

  private:
    struct Texture {
        Renderer::TextureId texture;
        Renderer::UniformSetId set;
        bool owned = true; // ImGui's; a panel's texture stays its own
    };
    struct Placement {
        std::uint32_t firstVertex = 0;
        std::uint32_t firstIndex = 0;
    };
    void UpdateTexture(ImTextureData &texture);
    void DestroyTexture(ImTextureData &texture);
    Renderer::UniformSetId SetFor(Renderer::TextureId texture);
    Renderer::RenderPipelineId PipelineFor(Renderer::FramebufferFormatId format);
    void FreeFrameIndexArrays();

    Renderer::RenderDevice &m_Device;
    Renderer::ShaderId m_Shader;
    Renderer::SamplerId m_Sampler;
    Renderer::VertexFormatId m_VertexFormat = Renderer::kInvalidFormatId;
    Renderer::BufferId m_Vertices;
    Renderer::BufferId m_Indices;
    std::uint64_t m_VertexCapacity = 0;                           // vertices
    std::uint64_t m_IndexCapacity = 0;                            // indices
    std::unordered_map<const ImDrawData *, Placement> m_Uploaded; // this frame's viewports
    std::unordered_map<Renderer::FramebufferFormatId, Renderer::RenderPipelineId> m_Pipelines;
    std::vector<Renderer::IndexArrayId> m_FrameIndexArrays; // the frame's commands', one each
    std::unordered_map<std::uint64_t, Texture> m_Textures; // by ImTextureID
    std::uint64_t m_NextTextureId = 1;                     // 0 is ImTextureID_Invalid
};

} // namespace Runic::EditorUI::Detail
