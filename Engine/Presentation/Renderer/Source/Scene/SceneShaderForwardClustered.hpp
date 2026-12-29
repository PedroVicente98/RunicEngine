#pragma once
/**************************************************************************/
/*  scene_shader_forward_clustered.cpp                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/scene_shader_forward_clustered.cpp; rewritten in Runic types.
// Godot's SceneShaderForwardClustered (REN-3): Godot's scene_forward_clustered.glsl as the template a spatial
// material's code goes into, the identifier actions Godot gives its compiler, a material's ShaderData (its render modes
// and usage flags, the depth and color variants, the pipelines made per key) and MaterialData (its uniform buffer and
// the material uniform set). Stage A compiles the depth and color variants with no color pass flags, and no ubershader:
// a pipeline is made, specialized, when a key is first drawn.

#include "RenderDevice.hpp"
#include "SceneTypes.hpp"
#include "Shaders/MaterialShader.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace Runic::Renderer::Detail {

class TextureStorage;

class SceneShaderForwardClustered {
  public:
    // RenderForwardClustered's uniform sets.
    static constexpr std::uint32_t kSceneUniformSet = 0;
    static constexpr std::uint32_t kRenderPassUniformSet = 1;
    static constexpr std::uint32_t kTransformsUniformSet = 2;
    static constexpr std::uint32_t kMaterialUniformSet = 3;

    enum PipelineVersion : std::uint8_t {
        PIPELINE_VERSION_DEPTH_PASS,
        PIPELINE_VERSION_COLOR_PASS,
        PIPELINE_VERSION_MAX
    };
    enum CullVariant : std::uint8_t { CULL_VARIANT_NORMAL, CULL_VARIANT_REVERSED, CULL_VARIANT_DOUBLE_SIDED };
    // RenderingServer::CullMode.
    enum MaterialCull : std::uint8_t { CULL_MODE_DISABLED, CULL_MODE_FRONT, CULL_MODE_BACK };
    enum BlendMode : std::uint8_t {
        BLEND_MODE_MIX,
        BLEND_MODE_ADD,
        BLEND_MODE_SUB,
        BLEND_MODE_MUL,
        BLEND_MODE_PREMULTIPLIED_ALPHA,
        BLEND_MODE_ALPHA_TO_COVERAGE
    };
    enum DepthDraw : std::uint8_t { DEPTH_DRAW_DISABLED, DEPTH_DRAW_OPAQUE, DEPTH_DRAW_ALWAYS };
    enum DepthTest : std::uint8_t { DEPTH_TEST_DISABLED, DEPTH_TEST_ENABLED, DEPTH_TEST_ENABLED_INVERTED };

    // What a pipeline is made for (Godot's PipelineKey, without the ubershader and the color pass
    // flags Stage A does not draw with; transparent is PIPELINE_COLOR_PASS_FLAG_TRANSPARENT).
    struct PipelineKey {
        PipelineVersion version = PIPELINE_VERSION_COLOR_PASS;
        CullMode cull = CullMode::None;
        PrimitiveTopology primitive = PrimitiveTopology::Triangles;
        FramebufferFormatId framebufferFormat = kInvalidFormatId;
        std::uint32_t colorAttachmentCount = 0; // the framebuffer format's color attachments
        bool constantNormal = false; // the surface's normal stream has stride 0
        bool constantUv = false;
        bool constantColor = true;
        bool transparent = false;  // the alpha pass: the material's blend, no depth write
        bool wireframe = false;    // the wireframe view mode
        std::uint32_t packed0 = 0; // the specialization constants
        std::uint32_t packed1 = 0;
        auto Tie() const {
            return std::tie(version, cull, primitive, framebufferFormat, colorAttachmentCount, constantNormal,
                            constantUv, constantColor, transparent, wireframe, packed0, packed1);
        }
        bool operator<(const PipelineKey &other) const { return Tie() < other.Tie(); }
    };

    struct ShaderData {
        ShaderData(RenderDevice &device, ShaderRd &shaderRd) : device(device), shaderRd(shaderRd) {}
        ~ShaderData();
        ShaderData(const ShaderData &) = delete;
        ShaderData &operator=(const ShaderData &) = delete;

        RenderDevice &device;
        // Godot's SceneShaderForwardClustered::singleton->shader: the scene shader's ShaderRD, and this material's
        // version of it, which owns a shader per variant.
        ShaderRd &shaderRd;
        Core::Rid version;
        // The variant's shader (version_get_shader).
        ShaderId Shader(PipelineVersion pipelineVersion) const;
        MaterialStorage::Uniforms uniforms;
        std::vector<ShaderCompiler::GeneratedCode::Texture> textureUniforms;
        std::vector<std::uint32_t> uboOffsets;
        std::uint32_t uboSize = 0;

        int blendMode = BLEND_MODE_MIX;
        int alphaAntialiasingMode = 0;
        int depthDraw = DEPTH_DRAW_OPAQUE;
        int depthTestDisabled = 0;
        int depthTestInverted = 0;
        int cullMode = CULL_MODE_BACK;
        DepthTest depthTest = DEPTH_TEST_ENABLED;
        bool unshaded = false, wireframe = false, usesParticleTrails = false, usesWorldCoordinates = false;
        bool usesAlpha = false, usesAlphaClip = false, usesAlphaAntialiasing = false, usesDepthPrepassAlpha = false;
        bool usesSss = false, usesTransmittance = false, usesDiscard = false, usesTime = false;
        bool usesRoughness = false, usesNormal = false, usesNormalMap = false, usesBentNormalMap = false;
        bool usesPointSize = false, usesTangent = false, writesModelviewOrProjection = false, usesVertex = false;
        bool usesPosition = false, writesTangent = false, usesZClipScale = false;
        bool usesScreenTexture = false, usesDepthTexture = false, usesNormalTexture = false;
        int stencilFlags = 0, stencilCompare = 0, stencilReference = -1;

        // Whether the material draws in the opaque passes (else in the alpha pass) and whether it
        // casts shadows (Godot's casts_shadows).
        bool IsOpaque() const;
        bool CastsShadows() const;
        // The material's cull mode for this variant (get_cull_mode_from_cull_variant).
        CullMode CullModeFor(CullVariant variant) const;
        // The surface's vertex buffers this variant reads, in the order its pipelines bind them
        // (mesh_surface_get_vertex_arrays_and_format with the variant's input mask).
        std::vector<BufferId> VertexStreams(PipelineVersion version, const MeshStorage::Surface &surface) const;
        // The vertex format of those streams (mesh_surface_get_vertex_format: the device keeps one per description).
        VertexFormatId VertexFormat(PipelineVersion version, bool constantNormal, bool constantUv,
                                    bool constantColor) const;
        // The pipeline for key, made the first time (none when the device refuses it).
        RenderPipelineId Pipeline(const PipelineKey &key);

      private:
        std::map<PipelineKey, RenderPipelineId> m_Pipelines;
    };

    struct MaterialData {
        MaterialData(RenderDevice &device) : device(device) {}
        ~MaterialData();
        MaterialData(const MaterialData &) = delete;
        MaterialData &operator=(const MaterialData &) = delete;

        RenderDevice &device;
        std::shared_ptr<ShaderData> shader;
        MaterialStorage::Parameters parameters;
        BufferId uniformBuffer;
        UniformSetId uniformSet; // set 3: the uniform buffer, then the textures
        bool dirty = true;
        // update_parameters_uniform_set: the buffer's bytes and the set, remade when dirty.
        bool Update(const TextureStorage &textures);
    };

    explicit SceneShaderForwardClustered(RenderDevice &device);
    ~SceneShaderForwardClustered();
    SceneShaderForwardClustered(const SceneShaderForwardClustered &) = delete;
    SceneShaderForwardClustered &operator=(const SceneShaderForwardClustered &) = delete;

    // init: the template, the compiler's actions, the default material, the transforms set.
    Core::Result<void> Initialize(const TextureStorage &textures);

    // ShaderData::set_code: translates source, reads its render modes, compiles both variants.
    Core::Result<std::shared_ptr<ShaderData>> CreateShaderData(const MaterialShaderSource &source);

    const std::shared_ptr<ShaderData> &DefaultShader() const { return m_DefaultShader; }
    MaterialData &DefaultMaterial() { return *m_DefaultMaterial; }
    MaterialData &OverdrawMaterial() { return *m_OverdrawMaterial; } // the overdraw view mode's (REN-4)
    UniformSetId DefaultTransformsSet() const { return m_DefaultTransformsSet; }

  private:
    RenderDevice &m_Device;
    // Godot's SceneForwardClusteredShaderRD shader: the template's ShaderRD, made by Initialize.
    std::unique_ptr<GeneratedShaderRd> m_Shader;
    ShaderCompiler::DefaultIdentifierActions m_Actions;
    std::shared_ptr<ShaderData> m_DefaultShader;
    std::unique_ptr<MaterialData> m_DefaultMaterial;
    std::shared_ptr<ShaderData> m_OverdrawShader;
    std::unique_ptr<MaterialData> m_OverdrawMaterial;
    BufferId m_DefaultTransformsBuffer;
    UniformSetId m_DefaultTransformsSet;
};

} // namespace Runic::Renderer::Detail
