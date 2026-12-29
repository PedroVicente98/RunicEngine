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
// material's code goes into, the compiler Godot gives its identifier actions, a material's ShaderData (its render modes
// and usage flags, the depth and color variants, the pipelines made per key) and MaterialData (the material uniform
// set), which the material storage asks for a spatial shader and material (REN-6 checkpoint 1, step 5, part 5: Godot's
// request functions; the default and overdraw materials are the storage's). Stage A compiles the depth and color
// variants with no color pass flags, and no ubershader: a pipeline is made, specialized, when a key is first drawn.
// Godot's debug shadow splits material, its shader list and the rest of Godot's file come with step 6 (the scene
// renderer).

#include "RenderDevice.hpp"
#include "SceneTypes.hpp"
#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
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
    // The blend modes are the material storage's (MaterialStorage::ShaderData::BlendMode), as in Godot.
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

    struct ShaderData : public MaterialStorage::ShaderData {
        explicit ShaderData(SceneShaderForwardClustered &sceneShader);
        ~ShaderData() override;
        ShaderData(const ShaderData &) = delete;
        ShaderData &operator=(const ShaderData &) = delete;

        // Godot's SceneShaderForwardClustered::singleton: its ShaderRD (the template), whose version of it this
        // material's is (it owns a shader per variant), and its compiler.
        SceneShaderForwardClustered &sceneShader;
        RenderDevice &device;
        Core::Rid version;
        // The variant's shader (version_get_shader).
        ShaderId Shader(PipelineVersion pipelineVersion) const;
        std::vector<ShaderCompiler::GeneratedCode::Texture> textureUniforms;
        std::vector<std::uint32_t> uboOffsets;
        std::uint32_t uboSize = 0;
        std::string code;

        int blendMode = BLEND_MODE_MIX;
        int alphaAntialiasingMode = 0;
        int depthDraw = DEPTH_DRAW_OPAQUE;
        int depthTestDisabled = 0;
        int depthTestInverted = 0;
        // RenderingServer::CullMode (RSE::CullMode's values).
        int cullMode = RSE::CULL_MODE_BACK;
        DepthTest depthTest = DEPTH_TEST_ENABLED;
        bool unshaded = false, wireframe = false, usesParticleTrails = false, usesWorldCoordinates = false;
        bool usesAlpha = false, usesAlphaClip = false, usesAlphaAntialiasing = false, usesDepthPrepassAlpha = false;
        bool usesBlendAlpha = false;
        bool usesSss = false, usesTransmittance = false, usesDiscard = false, usesTime = false;
        bool usesRoughness = false, usesNormal = false, usesNormalMap = false, usesBentNormalMap = false;
        bool usesPointSize = false, usesTangent = false, writesModelviewOrProjection = false, usesVertex = false;
        bool usesPosition = false, writesTangent = false, usesZClipScale = false;
        bool usesScreenTextureMipmaps = false, usesScreenTexture = false, usesDepthTexture = false;
        bool usesNormalTexture = false, usesVertexTime = false, usesFragmentTime = false;
        bool stencilEnabled = false;
        int stencilFlags = 0, stencilCompare = 0, stencilReference = -1;

        // Where the last SetCode's compile failed (Runic: the renderer's users get it; Godot prints it).
        ShaderDiagnostic diagnostic;

        void SetCode(const std::string &code) override;
        bool IsAnimated() const override;
        bool CastsShadows() const override;
        ShaderNativeSourceCode GetNativeSourceCode() const override;
        std::pair<ShaderRd *, Core::Rid> GetNativeShaderAndVersion() const override;
        bool IsValid() const;

        // Whether the material draws in the opaque passes (else in the alpha pass): uses_alpha_pass, negated.
        bool IsOpaque() const;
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
        void ClearPipelines();
        std::map<PipelineKey, RenderPipelineId> m_Pipelines;
    };

    struct MaterialData : public MaterialStorage::MaterialData {
        ShaderData *shaderData = nullptr;
        UniformSetId uniformSet; // set 3: the uniform buffer, then the textures
        bool uniformSetUpdated = false;
        std::uint64_t lastPass = 0;
        std::uint32_t index = 0;
        Core::Rid nextPass;
        std::uint8_t priority = 0;

        void SetRenderPriority(int priority) override;
        void SetNextPass(Core::Rid pass) override;
        bool UpdateParameters(const MaterialStorage::Parameters &parameters, bool uniformDirty,
                              bool texturesDirty) override;
        ~MaterialData() override;
    };

    explicit SceneShaderForwardClustered(RenderDevice &device);
    ~SceneShaderForwardClustered();
    SceneShaderForwardClustered(const SceneShaderForwardClustered &) = delete;
    SceneShaderForwardClustered &operator=(const SceneShaderForwardClustered &) = delete;

    // init: the template, the compiler and its actions, the request functions the material storage asks for a
    // spatial shader's and material's data, the default and overdraw materials, the transforms set. The storage
    // outlives the scene shader, which frees its materials and shaders when it goes.
    Core::Result<void> Initialize(MaterialStorage &materialStorage);

    // Godot's _create_shader_func and _create_material_func.
    MaterialStorage::ShaderData *CreateShaderFunc();
    MaterialStorage::MaterialData *CreateMaterialFunc(ShaderData *shader);

    // The default material's shader data, the default and the overdraw materials' data (the overdraw view mode's,
    // REN-4), and the default material.
    ShaderData *DefaultShader() const;
    MaterialData *DefaultMaterial() const;
    MaterialData *OverdrawMaterial() const;
    Core::Rid DefaultMaterialRid() const { return m_DefaultMaterial; }
    UniformSetId DefaultTransformsSet() const { return m_DefaultTransformsSet; }

  private:
    RenderDevice &m_Device;
    MaterialStorage *m_MaterialStorage = nullptr;
    // Godot's SceneForwardClusteredShaderRD shader: the template's ShaderRD, made by Initialize.
    std::unique_ptr<GeneratedShaderRd> m_Shader;
    ShaderCompiler::DefaultIdentifierActions m_Actions;
    ShaderCompiler m_Compiler;
    // Godot's singleton_mutex (a recursive one): the compiler is shared by every shader's data.
    std::recursive_mutex m_SingletonMutex;
    Core::Rid m_DefaultShader;
    Core::Rid m_DefaultMaterial;
    Core::Rid m_OverdrawMaterialShader;
    Core::Rid m_OverdrawMaterial;
    BufferId m_DefaultTransformsBuffer;
    UniformSetId m_DefaultTransformsSet;
};

} // namespace Runic::Renderer::Detail
