/**************************************************************************/
/*  renderer_compositor_rd.cpp                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/renderer_compositor_rd.cpp; rewritten in Runic types.
// See ScreenBlit.hpp.

#include "Scene/ScreenBlit.hpp"

#include "RendererBuiltInShaders.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>

namespace Runic::Renderer::Detail {

namespace {

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kBlitIndicesName = "blit indices";
constexpr const char *kBlitSamplerName = "blit sampler";
constexpr const char *kBlitPipelineName = "blit pipeline";

// BlitPushConstant (std140, 96 bytes).
struct BlitPushConstant {
    float srcRect[4];
    float dstRect[4];
    float rotationSin;
    float rotationCos;
    float eyeCenter[2];
    float k1;
    float k2;
    float upscale;
    float aspectRatio;
    std::uint32_t layer;
    std::uint32_t sourceIsSrgb;
    std::uint32_t useDebanding;
    std::uint32_t targetColorSpace;
    float referenceMultiplier;
    float outputMaxValue;
    std::uint32_t pad[2];
};
constexpr std::size_t kBlitPushConstantBytes = 96;
static_assert(sizeof(BlitPushConstant) == kBlitPushConstantBytes, "BlitPushConstant's std140 size");

constexpr std::string_view kNormalMode = ""; // BLIT_MODE_NORMAL: no defines
constexpr std::uint32_t kSourceSet = 0;
constexpr std::uint32_t kSourceBinding = 0;
constexpr std::array<std::uint16_t, 6> kQuadIndices = {0, 1, 2, 0, 2, 3}; // the two triangles of the screen quad
constexpr std::uint32_t kQuadIndexOffset = 0;
constexpr std::array<float, 4> kWholeRect = {0.0f, 0.0f, 1.0f, 1.0f};     // position and size, normalized
constexpr std::uint32_t kSourceIsSrgb = 1; // an SDR render target holds sRGB values (not using HDR)
constexpr std::uint32_t kNoDebanding = 0;
constexpr std::uint32_t kColorSpaceSrgb = 1; // COLOR_SPACE_REC709_NONLINEAR_SRGB: Stage A's screens
constexpr float kReferenceMultiplier = 1.0f; // _compute_reference_multiplier for a nonlinear sRGB screen
constexpr float kOutputMaxValue = 1.0f;      // an SDR screen's maximum linear value

} // namespace

ScreenBlit::ScreenBlit(RenderDevice &device) : m_Device(device) {}

ScreenBlit::~ScreenBlit() {
    for (auto &[texture, set] : m_RenderTargetDescriptors) {
        if (m_Device.UniformSetIsValid(set)) {
            m_Device.FreeRid(set);
        }
    }
    for (auto &[format, pipeline] : m_PipelinesByFormat) {
        m_Device.FreeRid(pipeline);
    }
    if (m_Sampler) {
        m_Device.FreeRid(m_Sampler);
    }
    if (m_IndexBuffer) {
        m_Device.FreeRid(m_IndexBuffer); // the index array goes with it
    }
    if (m_Shader) {
        m_Device.FreeRid(m_Shader);
    }
}

Core::Result<void> ScreenBlit::Initialize() {
    const std::optional<BakedShaderSource> shader = kBlit.Source(kNormalMode);
    m_Shader = shader ? m_Device.ShaderCreateFromSpirv(shader->stages, shader->name) : ShaderId{};

    const auto *indexBytes = reinterpret_cast<const std::uint8_t *>(kQuadIndices.data());
    m_IndexBuffer = m_Device.IndexBufferCreate(static_cast<std::uint32_t>(kQuadIndices.size()), IndexFormat::Uint16,
                                               std::span(indexBytes, sizeof(kQuadIndices)));
    if (m_IndexBuffer) {
        m_Device.SetResourceName(m_IndexBuffer, kBlitIndicesName);
        m_Array =
            m_Device.IndexArrayCreate(m_IndexBuffer, kQuadIndexOffset, static_cast<std::uint32_t>(kQuadIndices.size()));
    }

    m_Sampler = m_Device.SamplerCreate(SamplerState()); // nearest, clamped
    if (m_Sampler) {
        m_Device.SetResourceName(m_Sampler, kBlitSamplerName);
    }
    if (!m_Shader || !m_Array || !m_Sampler) {
        return Core::Fail("the blit shader, its index array or its sampler");
    }
    return {};
}

void ScreenBlit::Blit(DrawListId list, WindowId screen, TextureId texture) {
    // _get_blit_pipelines_for_format: triangles, no vertex format, no depth, blending disabled.
    const FramebufferFormatId format = m_Device.ScreenGetFramebufferFormat(screen);
    auto pipeline = m_PipelinesByFormat.find(format);
    if (pipeline == m_PipelinesByFormat.end()) {
        const RenderPipelineId created = m_Device.RenderPipelineCreate(
            m_Shader, format, kInvalidId, PrimitiveTopology::Triangles, PipelineRasterizationState(),
            PipelineMultisampleState(), PipelineDepthStencilState(), PipelineColorBlendState::CreateDisabled());
        if (!created) {
            return;
        }
        m_Device.SetResourceName(created, kBlitPipelineName);
        pipeline = m_PipelinesByFormat.emplace(format, created).first;
    }

    auto set = m_RenderTargetDescriptors.find(texture);
    if (set == m_RenderTargetDescriptors.end() || !m_Device.UniformSetIsValid(set->second)) {
        Uniform source;
        source.uniformType = UniformType::SamplerWithTexture;
        source.binding = kSourceBinding;
        source.AppendId(m_Sampler);
        source.AppendId(texture);
        const UniformSetId created = m_Device.UniformSetCreate(SpanOfOne(source), m_Shader, kSourceSet);
        if (!created) {
            return;
        }
        set = m_RenderTargetDescriptors.insert_or_assign(texture, created).first;
    }

    m_Device.DrawListBindRenderPipeline(list, pipeline->second);
    m_Device.DrawListBindIndexArray(list, m_Array);
    m_Device.DrawListBindUniformSet(list, set->second, kSourceSet);

    BlitPushConstant push;
    std::memset(&push, 0, sizeof(push));
    // We need to invert the phone rotation.
    const int screenRotationDegrees = -m_Device.ScreenGetPreRotationDegrees(screen);
    const float screenRotation = static_cast<float>(screenRotationDegrees) * Math::kRadiansPerDegree;
    push.rotationCos = std::cos(screenRotation);
    push.rotationSin = std::sin(screenRotation);
    // Godot swaps the screen's size for a quarter turn to normalize the destination; the target covers the whole
    // screen here, so the rectangles stay whole.
    std::memcpy(push.srcRect, kWholeRect.data(), sizeof(push.srcRect));
    std::memcpy(push.dstRect, kWholeRect.data(), sizeof(push.dstRect));
    push.sourceIsSrgb = kSourceIsSrgb;
    push.useDebanding = kNoDebanding;
    push.targetColorSpace = kColorSpaceSrgb;
    push.referenceMultiplier = kReferenceMultiplier;
    push.outputMaxValue = kOutputMaxValue;

    m_Device.DrawListSetPushConstant(list, &push, sizeof(BlitPushConstant));
    m_Device.DrawListDraw(list, kUseIndices);
}

void ScreenBlit::Forget(TextureId texture) {
    if (const auto found = m_RenderTargetDescriptors.find(texture); found != m_RenderTargetDescriptors.end()) {
        if (m_Device.UniformSetIsValid(found->second)) {
            m_Device.FreeRid(found->second);
        }
        m_RenderTargetDescriptors.erase(found);
    }
}

} // namespace Runic::Renderer::Detail
