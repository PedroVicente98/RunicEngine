#pragma once
/**************************************************************************/
/*  scene_shader_forward_clustered.h                                      */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/forward_clustered/scene_shader_forward_clustered.h; rewritten in Runic types.
// Godot's SceneShaderForwardClustered (REN-3; whole since REN-6 checkpoint 1, step 6, part 1): the scene shader's
// ShaderRD with Godot's 50 variants in four groups (the base group is compiled from the start, the others when a
// feature asks for them), the compiler with Godot's identifier actions, a material's ShaderData (its render modes and
// usage flags, its pipelines in Godot's pipeline hash map, made per key on the device's worker pool) and MaterialData
// (the material uniform set), the default, overdraw and debug shadow splits materials, the default transforms set, the
// material feedback buffer and the shadow sampler. Godot's singleton is the object the material storage's request
// functions call (no singletons, D58); the project settings Godot reads are a Settings struct at Godot's defaults.

#include "HashFunctions.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Shaders/PipelineHashMapRd.hpp"
#include "Shaders/ShaderCommon.hpp"
#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/SelfList.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

// Godot's RD::POLYGON_CULL_MAX: a pipeline key's cull mode before it is chosen.
inline constexpr CullMode kPolygonCullMax = static_cast<CullMode>(kCullModeCount);

// The project settings SceneShaderForwardClustered::Init reads (Godot's GLOBAL_GET), at Godot's defaults (outside the
// class, so that Init can default it).
struct SceneShaderForwardClusteredSettings {
    // rendering/driver/depth_prepass/enable.
    bool depthPrepassEnable = true;
    // rendering/shading/overrides/force_lambert_over_burley.
    bool forceLambertOverBurley = false;
    // rendering/shading/overrides/force_vertex_shading.
    bool forceVertexShading = false;
};

class SceneShaderForwardClustered {
  public:
    enum ShaderGroup {
        SHADER_GROUP_BASE, // Always compiled at the beginning.
        SHADER_GROUP_ADVANCED,
        SHADER_GROUP_MULTIVIEW,
        SHADER_GROUP_ADVANCED_MULTIVIEW,
    };

    // Not an enum because these values are constants that are processed as numbers
    // to arrive at a unique version for a particular shader.
    struct ShaderVersion {
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS = 0;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_DP = 1;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS = 2;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI = 3;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_MULTIVIEW = 4;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW = 5;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW = 6;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_WITH_MATERIAL = 7;
        static constexpr std::uint16_t SHADER_VERSION_DEPTH_PASS_WITH_SDF = 8;
        static constexpr std::uint16_t SHADER_VERSION_COLOR_PASS = 9;
    };

    enum ShaderColorPassFlags {
        SHADER_COLOR_PASS_FLAG_UBERSHADER = 1 << 0,
        SHADER_COLOR_PASS_FLAG_SEPARATE_SPECULAR = 1 << 1,
        SHADER_COLOR_PASS_FLAG_LIGHTMAP = 1 << 2,
        SHADER_COLOR_PASS_FLAG_MULTIVIEW = 1 << 3,
        SHADER_COLOR_PASS_FLAG_MOTION_VECTORS = 1 << 4,
        SHADER_COLOR_PASS_FLAG_COUNT = 1 << 5
    };

    enum PipelineVersion {
        PIPELINE_VERSION_DEPTH_PASS,
        PIPELINE_VERSION_DEPTH_PASS_DP,
        PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS,
        PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI,
        PIPELINE_VERSION_DEPTH_PASS_WITH_MATERIAL,
        PIPELINE_VERSION_DEPTH_PASS_WITH_SDF,
        PIPELINE_VERSION_DEPTH_PASS_MULTIVIEW,
        PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_MULTIVIEW,
        PIPELINE_VERSION_DEPTH_PASS_WITH_NORMAL_AND_ROUGHNESS_AND_VOXEL_GI_MULTIVIEW,
        PIPELINE_VERSION_COLOR_PASS,
        PIPELINE_VERSION_MAX
    };

    enum PipelineColorPassFlags {
        PIPELINE_COLOR_PASS_FLAG_TRANSPARENT = 1 << 0,       // Can't combine with SEPARATE_SPECULAR.
        PIPELINE_COLOR_PASS_FLAG_SEPARATE_SPECULAR = 1 << 1, // Can't combine with TRANSPARENT.
        PIPELINE_COLOR_PASS_FLAG_LIGHTMAP = 1 << 2,
        PIPELINE_COLOR_PASS_FLAG_MULTIVIEW = 1 << 3,
        PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS = 1 << 4,
        PIPELINE_COLOR_PASS_FLAG_OPTIONS = 5,
        PIPELINE_COLOR_PASS_FLAG_COMBINATIONS = 1 << PIPELINE_COLOR_PASS_FLAG_OPTIONS,
    };

    // The widths of the bit-fields below, as scene_forward_clustered.glsl unpacks them: a switch, a shadow sample
    // count and a polygon cull mode.
    static constexpr int kSwitchBits = 1;
    static constexpr int kSampleCountBits = 6;
    static constexpr int kCullModeBits = 2;

    // Godot names the bits of a packed word in an anonymous struct inside a union, which -Wpedantic refuses: here each
    // struct is named (bits0, bits1), as RenderPassClearValue's (D38), with Godot's layout.
    struct ShaderSpecialization {
        struct Packed0Bits {
            std::uint32_t useForwardGi : kSwitchBits;
            std::uint32_t useLightProjector : kSwitchBits;
            std::uint32_t useLightSoftShadows : kSwitchBits;
            std::uint32_t useDirectionalSoftShadows : kSwitchBits;
            std::uint32_t decalUseMipmaps : kSwitchBits;
            std::uint32_t projectorUseMipmaps : kSwitchBits;
            std::uint32_t useDepthFog : kSwitchBits;
            std::uint32_t useLightmapBicubicFilter : kSwitchBits;
            std::uint32_t softShadowSamples : kSampleCountBits;
            std::uint32_t penumbraShadowSamples : kSampleCountBits;
            std::uint32_t directionalSoftShadowSamples : kSampleCountBits;
            std::uint32_t directionalPenumbraShadowSamples : kSampleCountBits;
        };

        struct Packed1Bits {
            std::uint32_t multimesh : kSwitchBits;
            std::uint32_t multimeshFormat2d : kSwitchBits;
            std::uint32_t multimeshHasColor : kSwitchBits;
            std::uint32_t multimeshHasCustomData : kSwitchBits;
            std::uint32_t fogUseLegacyBlending : kSwitchBits;
            std::uint32_t clusterHasAreaLight : kSwitchBits;
            std::uint32_t useLightmapSpecular : kSwitchBits;
            std::uint32_t materialFeedback : kSwitchBits;
        };

        union {
            std::uint32_t packed0;
            Packed0Bits bits0;
        };

        union {
            std::uint32_t packed1;
            Packed1Bits bits1;
        };

        std::uint32_t packed2;
    };

    struct UbershaderConstants {
        struct Packed0Bits {
            std::uint32_t cullMode : kCullModeBits;
        };

        union {
            std::uint32_t packed0;
            Packed0Bits bits0;
        };
    };

    struct ShaderData : public MaterialStorage::ShaderData {
        enum DepthDraw { DEPTH_DRAW_DISABLED, DEPTH_DRAW_OPAQUE, DEPTH_DRAW_ALWAYS };

        enum DepthTest {
            DEPTH_TEST_DISABLED,
            DEPTH_TEST_ENABLED,
            DEPTH_TEST_ENABLED_INVERTED,
        };

        enum CullVariant {
            CULL_VARIANT_NORMAL,
            CULL_VARIANT_REVERSED,
            CULL_VARIANT_DOUBLE_SIDED,
            CULL_VARIANT_MAX

        };

        enum AlphaAntiAliasing {
            ALPHA_ANTIALIASING_OFF,
            ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE,
            ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE_AND_TO_ONE
        };

        enum StencilFlags {
            STENCIL_FLAG_READ = 1,
            STENCIL_FLAG_WRITE = 2,
            STENCIL_FLAG_WRITE_DEPTH_FAIL = 4,
        };

        enum StencilCompare {
            STENCIL_COMPARE_LESS,
            STENCIL_COMPARE_EQUAL,
            STENCIL_COMPARE_LESS_OR_EQUAL,
            STENCIL_COMPARE_GREATER,
            STENCIL_COMPARE_NOT_EQUAL,
            STENCIL_COMPARE_GREATER_OR_EQUAL,
            STENCIL_COMPARE_ALWAYS,
            STENCIL_COMPARE_MAX // Not an actual operator, just the amount of operators.
        };

        struct PipelineKey {
            // Runic: the formats start invalid (Godot leaves them unset until _render_list_template fills them).
            VertexFormatId vertexFormatId = kInvalidFormatId;
            FramebufferFormatId framebufferFormatId = kInvalidFormatId;
            CullMode cullMode = kPolygonCullMax;
            RSE::PrimitiveType primitiveType = RSE::PRIMITIVE_MAX;
            PipelineVersion version = PipelineVersion::PIPELINE_VERSION_MAX;
            std::uint32_t colorPassFlags = 0;
            ShaderSpecialization shaderSpecialization = {};
            std::uint32_t wireframe = false;
            std::uint32_t ubershader = false;

            std::uint32_t Hash() const {
                // Godot hashes the 64-bit vertex format whole and the framebuffer format's low 32 bits.
                std::uint32_t h = Core::HashMurmur3One64(static_cast<std::uint64_t>(vertexFormatId));
                h = Core::HashMurmur3One32(static_cast<std::uint32_t>(framebufferFormatId), h);
                h = Core::HashMurmur3One32(static_cast<std::uint32_t>(cullMode), h);
                h = Core::HashMurmur3One32(static_cast<std::uint32_t>(primitiveType), h);
                h = Core::HashMurmur3One32(static_cast<std::uint32_t>(version), h);
                h = Core::HashMurmur3One32(colorPassFlags, h);
                h = Core::HashMurmur3One32(shaderSpecialization.packed0, h);
                h = Core::HashMurmur3One32(shaderSpecialization.packed1, h);
                h = Core::HashMurmur3One32(shaderSpecialization.packed2, h);
                h = Core::HashMurmur3One32(wireframe, h);
                h = Core::HashMurmur3One32(ubershader, h);
                return Core::HashFmix32(h);
            }
        };

        // Godot's SceneShaderForwardClustered::singleton: the scene shader whose request function made this data.
        SceneShaderForwardClustered &sceneShader;

        void CreatePipeline(PipelineKey pipelineKey);
        PipelineHashMapRd<PipelineKey, ShaderData, void (ShaderData::*)(PipelineKey)> pipelineHashMap;

        Core::Rid version;

        static constexpr std::uint32_t VERTEX_INPUT_MASKS_SIZE =
            ShaderVersion::SHADER_VERSION_COLOR_PASS * 2 + SHADER_COLOR_PASS_FLAG_COUNT;
        std::atomic<std::uint64_t> vertexInputMasks[VERTEX_INPUT_MASKS_SIZE] = {};

        std::vector<ShaderCompiler::GeneratedCode::Texture> textureUniforms;

        std::vector<std::uint32_t> uboOffsets;
        std::uint32_t uboSize = 0;

        std::string code;

        DepthDraw depthDraw = DEPTH_DRAW_OPAQUE;
        DepthTest depthTest = DEPTH_TEST_ENABLED;

        int blendMode = BLEND_MODE_MIX;
        int depthTestDisabledi = 0;
        int depthTestInvertedi = 0;
        int alphaAntialiasingMode = ALPHA_ANTIALIASING_OFF;

        bool usesPointSize = false;
        bool usesAlpha = false;
        bool usesBlendAlpha = false;
        bool usesAlphaClip = false;
        bool usesAlphaAntialiasing = false;
        bool usesDepthPrepassAlpha = false;
        bool usesDiscard = false;
        bool usesRoughness = false;
        bool usesNormal = false;
        bool usesTangent = false;
        bool writesTangent = false;
        bool usesParticleTrails = false;
        bool usesNormalMap = false;
        bool usesBentNormalMap = false;
        bool wireframe = false;

        bool unshaded = false;
        bool usesVertex = false;
        bool usesPosition = false;
        bool usesSss = false;
        bool usesTransmittance = false;
        bool usesScreenTexture = false;
        bool usesDepthTexture = false;
        bool usesNormalTexture = false;
        bool usesTime = false;
        bool usesVertexTime = false;
        bool usesFragmentTime = false;
        bool writesModelviewOrProjection = false;
        bool usesWorldCoordinates = false;
        bool usesScreenTextureMipmaps = false;
        bool usesZClipScale = false;
        RSE::CullMode cullMode = RSE::CULL_MODE_DISABLED;

        bool stencilEnabled = false;
        std::uint32_t stencilFlags = 0;
        StencilCompare stencilCompare = STENCIL_COMPARE_LESS;
        std::uint32_t stencilReference = 0;

        std::uint64_t lastPass = 0;
        std::uint32_t index = 0;

        // Runic: where the last SetCode's compile failed (the renderer's users get it; Godot prints it).
        ShaderDiagnostic diagnostic;

        bool UsesAlphaPass() const {
            const bool hasReadScreenAlpha = usesScreenTexture || usesDepthTexture || usesNormalTexture;
            const bool hasBaseAlpha = (usesAlpha && (!usesAlphaClip || usesAlphaAntialiasing)) || hasReadScreenAlpha;
            const bool hasBlendAlpha = usesBlendAlpha;
            const bool hasAlpha = hasBaseAlpha || hasBlendAlpha;
            const bool noDepthDraw = depthDraw == DEPTH_DRAW_DISABLED;
            const bool noDepthTest = depthTest != DEPTH_TEST_ENABLED;
            return hasAlpha || hasReadScreenAlpha || noDepthDraw || noDepthTest;
        }

        bool UsesDepthInAlphaPass() const {
            const bool noDepthDraw = depthDraw == DEPTH_DRAW_DISABLED;
            const bool noDepthTest = depthTest != DEPTH_TEST_ENABLED;
            return (usesDepthPrepassAlpha || usesAlphaAntialiasing) && !(noDepthDraw || noDepthTest);
        }

        bool UsesSharedShadowMaterial() const {
            const bool backfaceCulling = cullMode == RSE::CULL_MODE_BACK;
            return !usesParticleTrails && !writesModelviewOrProjection && !usesVertex && !usesPosition &&
                   !usesDiscard && !usesDepthPrepassAlpha && !usesAlphaClip && !usesAlphaAntialiasing &&
                   backfaceCulling && !usesPointSize && !usesWorldCoordinates && !wireframe && !usesZClipScale &&
                   !stencilEnabled;
        }

        void SetCode(const std::string &code) override;

        bool IsAnimated() const override;
        bool CastsShadows() const override;
        ShaderNativeSourceCode GetNativeSourceCode() const override;
        std::pair<ShaderRd *, Core::Rid> GetNativeShaderAndVersion() const override;
        std::uint16_t GetShaderVersion(PipelineVersion pipelineVersion, std::uint32_t colorPassFlags,
                                       bool ubershader) const;
        ShaderId GetShaderVariantInternal(std::uint16_t shaderVersion) const;
        void ClearVertexInputMaskCache();
        ShaderId GetShaderVariant(PipelineVersion pipelineVersion, std::uint32_t colorPassFlags, bool ubershader) const;
        std::uint64_t GetVertexInputMask(PipelineVersion pipelineVersion, std::uint32_t colorPassFlags,
                                         bool ubershader);
        CullMode GetCullModeFromCullVariant(CullVariant cullVariant);
        bool IsValid() const;

        SelfList<ShaderData> shaderListElement;
        explicit ShaderData(SceneShaderForwardClustered &sceneShader);
        ~ShaderData() override;
        ShaderData(const ShaderData &) = delete;
        ShaderData &operator=(const ShaderData &) = delete;
    };

    SelfList<ShaderData>::List shaderList;

    // Godot's _create_shader_func; the material storage's request function calls it (Godot's static
    // _create_shader_funcs, through the singleton).
    MaterialStorage::ShaderData *CreateShaderFunc();

    struct MaterialData : public MaterialStorage::MaterialData {
        ShaderData *shaderData = nullptr;
        UniformSetId uniformSet;
        std::uint64_t lastPass = 0;
        std::uint32_t index = 0;
        Core::Rid nextPass;
        std::uint8_t priority = 0; // Runic: a value before SetRenderPriority (Godot leaves it unset)
        void SetRenderPriority(int priority) override;
        void SetNextPass(Core::Rid pass) override;
        bool UpdateParameters(const MaterialStorage::Parameters &parameters, bool uniformDirty,
                              bool texturesDirty) override;
        ~MaterialData() override;
    };

    // Godot's _create_material_func, called as CreateShaderFunc is.
    MaterialStorage::MaterialData *CreateMaterialFunc(ShaderData *shader);

    // Godot's SceneForwardClusteredShaderRD: the template's ShaderRD, made by Init (Runic builds the code from the
    // template when the program runs; Godot's build generates it).
    std::unique_ptr<GeneratedShaderRd> shader;
    ShaderCompiler compiler;
    bool emulatePointSize = false;
    bool depthPrepassEnabled = false;

    Core::Rid defaultShader;
    Core::Rid defaultMaterial;
    Core::Rid overdrawMaterialShader;
    Core::Rid overdrawMaterial;
    Core::Rid debugShadowSplitsMaterialShader;
    Core::Rid debugShadowSplitsMaterial;
    ShaderId defaultShaderRd;
    ShaderId defaultMultiviewShaderRd; // This is lazily initialized, use "GetDefaultShaderRd" instead.
    ShaderId defaultShaderSdfgiRd;

    BufferId defaultVec4XformBuffer;
    UniformSetId defaultVec4XformUniformSet;
    BufferId defaultMaterialFeedbackBuffer;

    SamplerId shadowSampler;

    UniformSetId defaultMaterialUniformSet;
    ShaderData *defaultMaterialShaderPtr = nullptr;

    UniformSetId overdrawMaterialUniformSet;
    ShaderData *overdrawMaterialShaderPtr = nullptr;

    UniformSetId debugShadowSplitsMaterialUniformSet;
    ShaderData *debugShadowSplitsMaterialShaderPtr = nullptr;

    ShaderSpecialization defaultSpecialization = {};

    std::uint32_t pipelineCompilations[RSE::PIPELINE_SOURCE_MAX] = {};

    using Settings = SceneShaderForwardClusteredSettings;

    explicit SceneShaderForwardClustered(RenderDevice &device);
    ~SceneShaderForwardClustered();
    SceneShaderForwardClustered(const SceneShaderForwardClustered &) = delete;
    SceneShaderForwardClustered &operator=(const SceneShaderForwardClustered &) = delete;

    // init, with the defines RenderForwardClustered gives every variant. The material storage outlives the scene
    // shader, which frees its materials and shaders when it goes. Runic: a template, compiler or device fault stops
    // here with where it failed (Godot goes on).
    Core::Result<void> Init(MaterialStorage &materialStorage, const std::string &defines,
                            const Settings &settings = {});
    void SetDefaultSpecialization(const ShaderSpecialization &specialization);
    void EnableMultiviewShaderGroup();
    void EnableAdvancedShaderGroup(bool needsMultiview = false);
    bool IsMultiviewShaderGroupEnabled() const;
    bool IsAdvancedShaderGroupEnabled(bool multiview) const;
    std::uint32_t GetPipelineCompilations(RSE::PipelineSource source);
    ShaderId GetDefaultShaderRd(bool isMultiview = false);

  private:
    RenderDevice &m_Device;
    // Godot's RendererRD::MaterialStorage::get_singleton(): the storage Init was given.
    MaterialStorage *m_MaterialStorage = nullptr;
    // Godot's singleton_mutex (a recursive Mutex): the compiler, the shader list and the pipeline compilations are
    // shared by every shader's data.
    std::recursive_mutex m_SingletonMutex;
};

} // namespace Runic::Renderer::Detail
