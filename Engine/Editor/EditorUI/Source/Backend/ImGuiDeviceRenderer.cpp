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
std::vector<std::byte> RgbaPixels(ImTextureData &texture) {
    const std::size_t count = std::size_t(texture.Width) * std::size_t(texture.Height);
    std::vector<std::byte> pixels(count * kRgbaBytes);
    const auto *source = static_cast<const unsigned char *>(texture.GetPixels());
    if (texture.Format == ImTextureFormat_RGBA32) {
        std::memcpy(pixels.data(), source, pixels.size());
        return pixels;
    }
    for (std::size_t i = 0; i < count; i++) {
        for (std::size_t channel = 0; channel < kAlphaChannel; channel++) {
            pixels[i * kRgbaBytes + channel] = std::byte{kWhite};
        }
        pixels[i * kRgbaBytes + kAlphaChannel] = std::byte{source[i]};
    }
    return pixels;
}

} // namespace

ImGuiDeviceRenderer::ImGuiDeviceRenderer(RenderDevice &device) : m_Device(device) {}

ImGuiDeviceRenderer::~ImGuiDeviceRenderer() {
    for (auto &[id, texture] : m_Textures) {
        m_Device.Free(texture.set);
        if (texture.owned) {
            m_Device.Free(texture.texture);
        }
    }
    for (auto &[format, pipeline] : m_Pipelines) {
        m_Device.Free(pipeline);
    }
    m_Device.Free(m_Vertices);
    m_Device.Free(m_Indices);
    m_Device.Free(m_Sampler);
    m_Device.Free(m_Shader);
}

Core::Result<void> ImGuiDeviceRenderer::Initialize() {
    const std::optional<ShaderSpec> shader = kEditorUi.Spec();
    m_Shader = shader ? m_Device.CreateShader(*shader) : ShaderId{};
    SamplerSpec sampler; // ImGui's backends: linear, clamped
    sampler.magFilter = SamplerFilter::Linear;
    sampler.minFilter = SamplerFilter::Linear;
    sampler.mipFilter = SamplerFilter::Linear;
    sampler.name = kSamplerName;
    m_Sampler = m_Device.CreateSampler(sampler);
    if (!m_Shader || !m_Sampler) {
        return Core::Fail("the editor's ImGui shader or sampler");
    }
    return {};
}

RenderPipelineId ImGuiDeviceRenderer::PipelineFor(const FramebufferFormat &format) {
    if (const auto found = m_Pipelines.find(format.colors); found != m_Pipelines.end()) {
        return found->second;
    }
    RenderPipelineSpec spec;
    spec.shader = m_Shader;
    spec.framebufferFormat = format;
    spec.cull = CullMode::None;
    spec.vertexLayout = {{
        {kPositionLocation, DataFormat::R32G32Sfloat, offsetof(ImDrawVert, pos), kVertexBinding, kVertexStride},
        {kUvLocation, DataFormat::R32G32Sfloat, offsetof(ImDrawVert, uv), kVertexBinding, kVertexStride},
        {kColorLocation, DataFormat::R8G8B8A8Unorm, offsetof(ImDrawVert, col), kVertexBinding, kVertexStride},
    }};
    // ImGui_ImplVulkan_CreatePipeline's blending: straight alpha for the color, one minus it for the alpha.
    spec.blend.assign(format.colors.size(), ColorBlend{});
    if (!spec.blend.empty()) {
        spec.blend[kColorAttachment] = {true,         BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha,
                                        BlendOp::Add, BlendFactor::One,      BlendFactor::OneMinusSrcAlpha,
                                        BlendOp::Add};
    }
    spec.name = kPipelineName;
    const RenderPipelineId pipeline = m_Device.CreateRenderPipeline(spec);
    if (pipeline) {
        m_Pipelines.emplace(format.colors, pipeline);
    }
    return pipeline;
}

void ImGuiDeviceRenderer::UpdateTexture(ImTextureData &texture) {
    if (texture.Status == ImTextureStatus_WantDestroy) {
        DestroyTexture(texture);
        return;
    }
    if (texture.Status == ImTextureStatus_WantCreate) {
        const std::vector<std::byte> pixels = RgbaPixels(texture);
        TextureSpec spec;
        spec.format = DataFormat::R8G8B8A8Unorm;
        spec.size = {std::uint32_t(texture.Width), std::uint32_t(texture.Height)};
        spec.usage = TextureUsage::Sampling | TextureUsage::CanUpdate;
        spec.name = kTextureName;
        spec.initialData = {pixels};
        Texture created;
        created.texture = m_Device.CreateTexture(spec);
        created.set = created.texture ? SetFor(created.texture) : UniformSetId{};
        if (!created.set) {
            m_Device.Free(created.texture);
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
            m_Device.UpdateTexture(found->second.texture, kTextureLayer, RgbaPixels(texture))) {
            texture.SetStatus(ImTextureStatus_OK);
        }
    }
}

UniformSetId ImGuiDeviceRenderer::SetFor(TextureId texture) {
    Uniform uniform;
    uniform.binding = kTextureBinding;
    uniform.type = UniformType::SamplerWithTexture;
    uniform.samplers = {m_Sampler};
    uniform.textures = {texture};
    return m_Device.CreateUniformSet(std::span(&uniform, 1), m_Shader, kTextureSet);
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
        m_Device.Free(found->second.set);
        m_Textures.erase(found);
    }
}

void ImGuiDeviceRenderer::DestroyTexture(ImTextureData &texture) {
    // The device frees a resource once no frame in flight uses it.
    if (const auto found = m_Textures.find(std::uint64_t(texture.GetTexID())); found != m_Textures.end()) {
        m_Device.Free(found->second.set);
        m_Device.Free(found->second.texture);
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
    const std::uint64_t vertexBytes = vertices.size() * sizeof(ImDrawVert);
    const std::uint64_t indexBytes = indices.size() * sizeof(ImDrawIdx);
    if (m_VertexCapacity < vertexBytes) {
        m_Device.Free(m_Vertices);
        m_VertexCapacity = std::max(vertexBytes * 2, kMinBufferBytes);
        m_Vertices =
            m_Device.CreateBuffer({m_VertexCapacity, BufferUsage::Vertex | BufferUsage::CopyTo, kVerticesName, {}});
    }
    if (m_IndexCapacity < indexBytes) {
        m_Device.Free(m_Indices);
        m_IndexCapacity = std::max(indexBytes * 2, kMinBufferBytes);
        m_Indices =
            m_Device.CreateBuffer({m_IndexCapacity, BufferUsage::Index | BufferUsage::CopyTo, kIndicesName, {}});
    }
    if (!m_Vertices || !m_Indices || !m_Device.UpdateBuffer(m_Vertices, 0, std::as_bytes(std::span(vertices))) ||
        !m_Device.UpdateBuffer(m_Indices, 0, std::as_bytes(std::span(indices)))) {
        // Grown again next frame.
        m_Device.Free(m_Vertices);
        m_Device.Free(m_Indices);
        m_Vertices = {};
        m_Indices = {};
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
                                                       const FramebufferFormat &format) {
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
    const auto setUpRenderState = [&] {
        m_Device.DrawListBindRenderPipeline(list, pipeline);
        m_Device.DrawListBindIndexBuffer(list, m_Indices, IndexFormat::Uint16);
        m_Device.DrawListSetPushConstant(list, std::as_bytes(std::span(&push, 1)));
        m_Device.DrawListBindVertexBuffer(list, m_Vertices, std::uint64_t(globalVertex) * sizeof(ImDrawVert));
    };
    setUpRenderState();

    const ImVec2 clipOffset = data.DisplayPos;
    const ImVec2 clipScale = data.FramebufferScale;
    const ImDrawCallback resetRenderState = ImGui::GetPlatformIO().DrawCallback_ResetRenderState;
    for (const ImDrawList *commands : data.CmdLists) {
        m_Device.DrawListBindVertexBuffer(list, m_Vertices, std::uint64_t(globalVertex) * sizeof(ImDrawVert));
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
            if (maxX <= minX || maxY <= minY) {
                continue;
            }
            const auto texture = m_Textures.find(std::uint64_t(command.GetTexID()));
            if (texture == m_Textures.end()) {
                continue;
            }
            m_Device.DrawListEnableScissor(list, Region{std::int32_t(minX),
                                                        std::int32_t(minY),
                                                        {std::uint32_t(maxX - minX), std::uint32_t(maxY - minY)}});
            m_Device.DrawListBindUniformSet(list, texture->second.set, kTextureSet);
            m_Device.DrawListDrawIndexed(list, command.ElemCount, 1, command.IdxOffset + globalIndex);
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
