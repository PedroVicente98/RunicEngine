// See ImGuiDeviceRenderer.hpp. DevOverlay's ImGuiRenderer.cpp (DEV-1), with the viewports of a frame uploaded
// together and the panels' own textures beside ImGui's.

#include "Backend/ImGuiDeviceRenderer.hpp"

#include "EditorUIShaders.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <string>

namespace Runic::EditorUI::Detail {

namespace {

using namespace Runic::Renderer;

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kVerticesName = "editor ui vertices";
constexpr const char *kIndicesName = "editor ui indices";
constexpr const char *kTextureName = "editor ui texture";
constexpr const char *kSamplerName = "editor ui sampler";
constexpr const char *kPipelineName = "editor ui pipeline";

constexpr std::uint32_t kTextureSet = 0;
constexpr std::uint32_t kTextureBinding = 0;
constexpr std::uint32_t kTextureLayer = 0;
constexpr std::uint32_t kPositionLocation = 0;
constexpr std::uint32_t kUvLocation = 1;
constexpr std::uint32_t kColorLocation = 2;
constexpr std::uint32_t kVertexBinding = 0;
constexpr std::uint32_t kVertexStride = sizeof(ImDrawVert);
constexpr std::uint64_t kMinBufferBytes = 64 * 1024;
constexpr std::uint64_t kMinVertices = kMinBufferBytes / sizeof(ImDrawVert);
constexpr std::uint64_t kMinIndices = kMinBufferBytes / sizeof(ImDrawIdx);
constexpr std::uint32_t kColorAttachments = 1; // each viewport draws into its screen's one color target
constexpr std::size_t kRgbaBytes = 4;
constexpr unsigned char kWhite = 0xFF;
constexpr std::size_t kAlphaChannel = 3;
constexpr std::size_t kColorAttachment = 0;
static_assert(sizeof(ImDrawIdx) == sizeof(std::uint16_t), "the editor binds 16-bit indices");

struct PushConstants {
    float scale[2];
    float translate[2];
};

// ImGui's pixels as RGBA8: an Alpha8 texture becomes white with that alpha.
std::vector<std::uint8_t> RgbaPixels(ImTextureData &texture) {
    const std::size_t count = std::size_t(texture.Width) * std::size_t(texture.Height);
    std::vector<std::uint8_t> pixels(count * kRgbaBytes);
    const auto *source = static_cast<const unsigned char *>(texture.GetPixels());
    if (texture.Format == ImTextureFormat_RGBA32) {
        std::memcpy(pixels.data(), source, pixels.size());
        return pixels;
    }
    for (std::size_t i = 0; i < count; i++) {
        for (std::size_t channel = 0; channel < kAlphaChannel; channel++) {
            pixels[i * kRgbaBytes + channel] = kWhite;
        }
        pixels[i * kRgbaBytes + kAlphaChannel] = source[i];
    }
    return pixels;
}

} // namespace

ImGuiDeviceRenderer::ImGuiDeviceRenderer(RenderDevice &device) : m_Device(device) {}

ImGuiDeviceRenderer::~ImGuiDeviceRenderer() {
    FreeFrameIndexArrays();
    for (auto &[id, texture] : m_Textures) {
        FreeRidIfValid(m_Device, texture.set);
        if (texture.owned) {
            FreeRidIfValid(m_Device, texture.texture);
        }
    }
    for (auto &[format, pipeline] : m_Pipelines) {
        FreeRidIfValid(m_Device, pipeline);
    }
    FreeRidIfValid(m_Device, m_Vertices);
    FreeRidIfValid(m_Device, m_Indices);
    FreeRidIfValid(m_Device, m_Sampler);
    FreeRidIfValid(m_Device, m_Shader);
}

Core::Result<void> ImGuiDeviceRenderer::Initialize() {
    const std::optional<BakedShaderSource> shader = kEditorUi.Source();
    m_Shader = shader ? m_Device.ShaderCreateFromSpirv(shader->stages, shader->name) : ShaderId{};
    SamplerState sampler; // ImGui's backends: linear, clamped
    sampler.magFilter = SamplerFilter::Linear;
    sampler.minFilter = SamplerFilter::Linear;
    sampler.mipFilter = SamplerFilter::Linear;
    m_Sampler = m_Device.SamplerCreate(sampler);
    if (!m_Shader || !m_Sampler) {
        return Core::Fail("the editor's ImGui shader or sampler");
    }
    m_Device.SetResourceName(m_Sampler, kSamplerName);
    // ImDrawVert interleaved in one buffer: the three attributes share its binding.
    const auto attribute = [](std::uint32_t location, DataFormat format, std::uint32_t offset) {
        VertexAttribute described;
        described.binding = kVertexBinding;
        described.location = location;
        described.offset = offset;
        described.format = format;
        described.stride = kVertexStride;
        return described;
    };
    m_VertexFormat = m_Device.VertexFormatCreate({
        attribute(kPositionLocation, DataFormat::R32G32Sfloat, offsetof(ImDrawVert, pos)),
        attribute(kUvLocation, DataFormat::R32G32Sfloat, offsetof(ImDrawVert, uv)),
        attribute(kColorLocation, DataFormat::R8G8B8A8Unorm, offsetof(ImDrawVert, col)),
    });
    if (m_VertexFormat == kInvalidFormatId) {
        return Core::Fail("the editor's ImGui vertex format");
    }
    return {};
}

RenderPipelineId ImGuiDeviceRenderer::PipelineFor(FramebufferFormatId format) {
    if (const auto found = m_Pipelines.find(format); found != m_Pipelines.end()) {
        return found->second;
    }
    PipelineRasterizationState rasterization;
    rasterization.cullMode = CullMode::None;
    // ImGui_ImplVulkan_CreatePipeline's blending: straight alpha for the color, one minus it for the alpha.
    PipelineColorBlendState blend = PipelineColorBlendState::CreateDisabled(kColorAttachments);
    PipelineColorBlendState::Attachment &color = blend.attachments[kColorAttachment];
    color.enableBlend = true;
    color.srcColorBlendFactor = BlendFactor::SrcAlpha;
    color.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
    color.colorBlendOp = BlendOp::Add;
    color.srcAlphaBlendFactor = BlendFactor::One;
    color.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
    color.alphaBlendOp = BlendOp::Add;
    const RenderPipelineId pipeline =
        m_Device.RenderPipelineCreate(m_Shader, format, m_VertexFormat, PrimitiveTopology::Triangles, rasterization,
                                      PipelineMultisampleState(), PipelineDepthStencilState(), blend);
    if (pipeline) {
        m_Device.SetResourceName(pipeline, kPipelineName);
        m_Pipelines.emplace(format, pipeline);
    }
    return pipeline;
}

void ImGuiDeviceRenderer::FreeFrameIndexArrays() {
    for (IndexArrayId &indexArray : m_FrameIndexArrays) {
        FreeRidIfValid(m_Device, indexArray);
    }
    m_FrameIndexArrays.clear();
}

void ImGuiDeviceRenderer::UpdateTexture(ImTextureData &texture) {
    if (texture.Status == ImTextureStatus_WantDestroy) {
        DestroyTexture(texture);
        return;
    }
    if (texture.Status == ImTextureStatus_WantCreate) {
        TextureFormat format;
        format.format = DataFormat::R8G8B8A8Unorm;
        format.width = std::uint32_t(texture.Width);
        format.height = std::uint32_t(texture.Height);
        format.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate);
        Texture created;
        created.texture = m_Device.TextureCreate(format, TextureView(), {RgbaPixels(texture)});
        if (created.texture) {
            m_Device.SetResourceName(created.texture, kTextureName);
            created.set = SetFor(created.texture);
        }
        if (!created.set) {
            FreeRidIfValid(m_Device, created.texture);
            return; // ImGui asks again next frame
        }
        const std::uint64_t id = m_NextTextureId++;
        m_Textures.emplace(id, created);
        texture.SetTexID(ImTextureID(id));
        texture.SetStatus(ImTextureStatus_OK);
        return;
    }
    if (texture.Status == ImTextureStatus_WantUpdates) {
        // The whole texture again (imgui_impl_vulkan uploads UpdateRect; the device replaces a layer).
        const auto found = m_Textures.find(std::uint64_t(texture.GetTexID()));
        if (found != m_Textures.end() &&
            m_Device.TextureUpdate(found->second.texture, kTextureLayer, RgbaPixels(texture))) {
            texture.SetStatus(ImTextureStatus_OK);
        }
    }
}

UniformSetId ImGuiDeviceRenderer::SetFor(TextureId texture) {
    Uniform uniform;
    uniform.binding = kTextureBinding;
    uniform.uniformType = UniformType::SamplerWithTexture;
    uniform.AppendId(m_Sampler);
    uniform.AppendId(texture);
    return m_Device.UniformSetCreate(SpanOfOne(uniform), m_Shader, kTextureSet);
}

std::uint64_t ImGuiDeviceRenderer::Show(TextureId texture) {
    const UniformSetId set = SetFor(texture);
    if (!set) {
        return ImTextureID_Invalid;
    }
    const std::uint64_t id = m_NextTextureId++;
    m_Textures.emplace(id, Texture{texture, set, false});
    return id;
}

void ImGuiDeviceRenderer::Forget(std::uint64_t shown) {
    if (const auto found = m_Textures.find(shown); found != m_Textures.end() && !found->second.owned) {
        FreeRidIfValid(m_Device, found->second.set); // gone already when the panel freed its texture first
        m_Textures.erase(found);
    }
}

void ImGuiDeviceRenderer::DestroyTexture(ImTextureData &texture) {
    // The device frees a resource once no frame in flight uses it.
    if (const auto found = m_Textures.find(std::uint64_t(texture.GetTexID())); found != m_Textures.end()) {
        FreeRidIfValid(m_Device, found->second.set);
        FreeRidIfValid(m_Device, found->second.texture);
        m_Textures.erase(found);
    }
    texture.SetTexID(ImTextureID_Invalid);
    texture.SetStatus(ImTextureStatus_Destroyed);
}

void ImGuiDeviceRenderer::DestroyTextures(ImVector<ImTextureData *> &textures) {
    for (ImTextureData *texture : textures) {
        if (texture->RefCount == 1) {
            DestroyTexture(*texture);
        }
    }
}

bool ImGuiDeviceRenderer::Upload(ImVector<ImTextureData *> *textures, std::span<ImDrawData *const> viewports) {
    m_Uploaded.clear();
    FreeFrameIndexArrays(); // the last frame's commands are recorded: their index arrays are no longer needed
    if (textures != nullptr) {
        for (ImTextureData *texture : *textures) {
            if (texture->Status != ImTextureStatus_OK) {
                UpdateTexture(*texture);
            }
        }
    }

    // Every viewport's vertices and indices, every command list after the other.
    std::vector<ImDrawVert> vertices;
    std::vector<ImDrawIdx> indices;
    std::vector<std::pair<const ImDrawData *, Placement>> placements;
    for (const ImDrawData *data : viewports) {
        if (data == nullptr || data->TotalVtxCount <= 0 || data->DisplaySize.x <= 0.0f || data->DisplaySize.y <= 0.0f) {
            continue;
        }
        placements.push_back({data, {std::uint32_t(vertices.size()), std::uint32_t(indices.size())}});
        for (const ImDrawList *commands : data->CmdLists) {
            vertices.insert(vertices.end(), commands->VtxBuffer.begin(), commands->VtxBuffer.end());
            indices.insert(indices.end(), commands->IdxBuffer.begin(), commands->IdxBuffer.end());
        }
    }
    if (vertices.empty()) {
        return false;
    }
    if (m_VertexCapacity < vertices.size()) {
        FreeRidIfValid(m_Device, m_Vertices);
        m_VertexCapacity = std::max<std::uint64_t>(vertices.size() * 2, kMinVertices);
        m_Vertices = m_Device.VertexBufferCreate(std::uint32_t(m_VertexCapacity * sizeof(ImDrawVert)));
        if (m_Vertices) {
            m_Device.SetResourceName(m_Vertices, kVerticesName);
        }
    }
    if (m_IndexCapacity < indices.size()) {
        FreeRidIfValid(m_Device, m_Indices);
        m_IndexCapacity = std::max<std::uint64_t>(indices.size() * 2, kMinIndices);
        m_Indices = m_Device.IndexBufferCreate(std::uint32_t(m_IndexCapacity), IndexFormat::Uint16);
        if (m_Indices) {
            m_Device.SetResourceName(m_Indices, kIndicesName);
        }
    }
    if (!m_Vertices || !m_Indices ||
        !m_Device.BufferUpdate(m_Vertices, kBufferStart, std::uint32_t(vertices.size() * sizeof(ImDrawVert)),
                               vertices.data()) ||
        !m_Device.BufferUpdate(m_Indices, kBufferStart, std::uint32_t(indices.size() * sizeof(ImDrawIdx)),
                               indices.data())) {
        // Grown again next frame.
        FreeRidIfValid(m_Device, m_Vertices);
        FreeRidIfValid(m_Device, m_Indices);
        m_VertexCapacity = 0;
        m_IndexCapacity = 0;
        return false;
    }
    for (const auto &[data, placement] : placements) {
        m_Uploaded.emplace(data, placement);
    }
    return true;
}

ImGuiDeviceRenderer::Drawn ImGuiDeviceRenderer::Render(const ImDrawData &data, DrawListId list,
                                                       FramebufferFormatId format) {
    Drawn drawn;
    const float framebufferWidth = data.DisplaySize.x * data.FramebufferScale.x;
    const float framebufferHeight = data.DisplaySize.y * data.FramebufferScale.y;
    const auto placed = m_Uploaded.find(&data);
    if (placed == m_Uploaded.end() || framebufferWidth <= 0.0f || framebufferHeight <= 0.0f) {
        return drawn;
    }
    const RenderPipelineId pipeline = PipelineFor(format);
    if (!pipeline) {
        return drawn;
    }

    // ImGui_ImplVulkan_SetupRenderState: the display rectangle to clip space.
    PushConstants push;
    push.scale[0] = 2.0f / data.DisplaySize.x;
    push.scale[1] = 2.0f / data.DisplaySize.y;
    push.translate[0] = -1.0f - data.DisplayPos.x * push.scale[0];
    push.translate[1] = -1.0f - data.DisplayPos.y * push.scale[1];
    std::uint32_t globalVertex = placed->second.firstVertex;
    std::uint32_t globalIndex = placed->second.firstIndex;
    const ImDrawList *current = nullptr;
    const auto bindVertices = [&] {
        const std::uint64_t offset = std::uint64_t(globalVertex) * sizeof(ImDrawVert);
        m_Device.DrawListBindVertexBuffersFormat(list, m_VertexFormat, std::uint32_t(current->VtxBuffer.Size),
                                                 SpanOfOne(m_Vertices), SpanOfOne(offset));
    };
    const auto setUpRenderState = [&] {
        m_Device.DrawListBindRenderPipeline(list, pipeline);
        m_Device.DrawListSetPushConstant(list, &push, sizeof(push));
        if (current != nullptr && current->VtxBuffer.Size > 0) {
            bindVertices();
        }
    };
    setUpRenderState();

    const ImVec2 clipOffset = data.DisplayPos;
    const ImVec2 clipScale = data.FramebufferScale;
    const ImDrawCallback resetRenderState = ImGui::GetPlatformIO().DrawCallback_ResetRenderState;
    for (const ImDrawList *commands : data.CmdLists) {
        current = commands;
        if (commands->VtxBuffer.Size > 0) {
            bindVertices();
        }
        for (const ImDrawCmd &command : commands->CmdBuffer) {
            if (command.UserCallback != nullptr) {
                if (command.UserCallback == resetRenderState) {
                    setUpRenderState();
                } else {
                    command.UserCallback(commands, &command);
                }
                continue;
            }
            // The clip rectangle in framebuffer pixels, inside the framebuffer.
            const float minX = std::max((command.ClipRect.x - clipOffset.x) * clipScale.x, 0.0f);
            const float minY = std::max((command.ClipRect.y - clipOffset.y) * clipScale.y, 0.0f);
            const float maxX = std::min((command.ClipRect.z - clipOffset.x) * clipScale.x, framebufferWidth);
            const float maxY = std::min((command.ClipRect.w - clipOffset.y) * clipScale.y, framebufferHeight);
            if (maxX <= minX || maxY <= minY || command.ElemCount == 0) {
                continue;
            }
            // A panel's texture freed before Forget took its set with it (Godot's dependencies): nothing to draw.
            const auto texture = m_Textures.find(std::uint64_t(command.GetTexID()));
            if (texture == m_Textures.end() || !m_Device.UniformSetIsValid(texture->second.set)) {
                continue;
            }
            const IndexArrayId indices =
                m_Device.IndexArrayCreate(m_Indices, command.IdxOffset + globalIndex, command.ElemCount);
            if (!indices) {
                continue;
            }
            m_FrameIndexArrays.push_back(indices);
            m_Device.DrawListEnableScissor(list, Math::Rect{{minX, minY}, {maxX - minX, maxY - minY}});
            m_Device.DrawListBindUniformSet(list, texture->second.set, kTextureSet);
            m_Device.DrawListBindIndexArray(list, indices);
            m_Device.DrawListDraw(list, kUseIndices);
            drawn.commands++;
        }
        globalVertex += std::uint32_t(commands->VtxBuffer.Size);
        globalIndex += std::uint32_t(commands->IdxBuffer.Size);
    }
    m_Device.DrawListDisableScissor(list);
    drawn.vertices = globalVertex - placed->second.firstVertex;
    return drawn;
}

} // namespace Runic::EditorUI::Detail
