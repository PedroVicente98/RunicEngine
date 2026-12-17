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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/renderer_rd/renderer_compositor_rd.cpp; rewritten in Runic types.
// See ScreenBlit.hpp.

#include "Scene/ScreenBlit.hpp"

#include "RendererBuiltInShaders.hpp"

#include <array>
#include <cstring>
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
constexpr std::array<float, 4> kWholeRect = {0.0f, 0.0f, 1.0f, 1.0f};     // position and size, normalized
constexpr float kNoRotation = 0.0f;                                       // the screen's pre-rotation: none
constexpr float kRotationCos = 1.0f;                                      // cos of no rotation
constexpr std::uint32_t kSourceIsSrgb = 1; // an SDR render target holds sRGB values (not using HDR)
constexpr std::uint32_t kNoDebanding = 0;
constexpr std::uint32_t kColorSpaceSrgb = 1; // COLOR_SPACE_REC709_NONLINEAR_SRGB: Stage A's screens
constexpr float kReferenceMultiplier = 1.0f; // _compute_reference_multiplier for a nonlinear sRGB screen
constexpr float kOutputMaxValue = 1.0f;      // an SDR screen's maximum linear value

} // namespace

ScreenBlit::ScreenBlit(RenderDevice &device) : m_Device(device) {}

ScreenBlit::~ScreenBlit() {
    for (auto &[texture, set] : m_Sets) {
        m_Device.Free(set);
    }
    for (auto &[format, pipeline] : m_Pipelines) {
        m_Device.Free(pipeline);
    }
    m_Device.Free(m_Sampler);
    m_Device.Free(m_Indices);
    m_Device.Free(m_Shader);
}

Core::Result<void> ScreenBlit::Initialize() {
    const std::optional<ShaderSpec> shader = kBlit.Spec(kNormalMode);
    m_Shader = shader ? m_Device.CreateShader(*shader) : ShaderId{};
    m_Indices = m_Device.CreateBuffer(
        {sizeof(kQuadIndices), BufferUsage::Index, kBlitIndicesName, std::as_bytes(std::span(kQuadIndices))});
    SamplerSpec sampler; // RD::SamplerState(): nearest, clamped
    sampler.name = kBlitSamplerName;
    m_Sampler = m_Device.CreateSampler(sampler);
    if (!m_Shader || !m_Indices || !m_Sampler) {
        return Core::Fail("the blit shader, its index buffer or its sampler");
    }
    return {};
}

void ScreenBlit::Blit(DrawListId list, ScreenId screen, TextureId texture) {
    const FramebufferFormat format = m_Device.GetScreenInfo(screen).format;
    auto pipeline = m_Pipelines.find(format.colors);
    if (pipeline == m_Pipelines.end()) {
        // _get_blit_pipelines_for_format: triangles, no depth, blending disabled.
        RenderPipelineSpec spec;
        spec.shader = m_Shader;
        spec.framebufferFormat = format;
        spec.blend.assign(format.colors.size(), ColorBlend{});
        spec.name = kBlitPipelineName;
        const RenderPipelineId created = m_Device.CreateRenderPipeline(spec);
        if (!created) {
            return;
        }
        pipeline = m_Pipelines.emplace(format.colors, created).first;
    }
    auto set = m_Sets.find(texture.value);
    if (set == m_Sets.end()) {
        Uniform source;
        source.binding = kSourceBinding;
        source.type = UniformType::SamplerWithTexture;
        source.samplers = {m_Sampler};
        source.textures = {texture};
        const UniformSetId created = m_Device.CreateUniformSet(std::span(&source, 1), m_Shader, kSourceSet);
        if (!created) {
            return;
        }
        set = m_Sets.emplace(texture.value, created).first;
    }

    BlitPushConstant push;
    std::memset(&push, 0, sizeof(push));
    std::memcpy(push.srcRect, kWholeRect.data(), sizeof(push.srcRect));
    std::memcpy(push.dstRect, kWholeRect.data(), sizeof(push.dstRect)); // the target covers the screen
    push.rotationSin = kNoRotation;
    push.rotationCos = kRotationCos;
    push.sourceIsSrgb = kSourceIsSrgb;
    push.useDebanding = kNoDebanding;
    push.targetColorSpace = kColorSpaceSrgb;
    push.referenceMultiplier = kReferenceMultiplier;
    push.outputMaxValue = kOutputMaxValue;

    m_Device.DrawListBindRenderPipeline(list, pipeline->second);
    m_Device.DrawListBindIndexBuffer(list, m_Indices, IndexFormat::Uint16);
    m_Device.DrawListBindUniformSet(list, set->second, kSourceSet);
    m_Device.DrawListSetPushConstant(list, std::as_bytes(std::span(&push, 1)));
    m_Device.DrawListDrawIndexed(list, std::uint32_t(kQuadIndices.size()));
}

void ScreenBlit::Forget(TextureId texture) {
    if (const auto found = m_Sets.find(texture.value); found != m_Sets.end()) {
        m_Device.Free(found->second);
        m_Sets.erase(found);
    }
}

} // namespace Runic::Renderer::Detail
