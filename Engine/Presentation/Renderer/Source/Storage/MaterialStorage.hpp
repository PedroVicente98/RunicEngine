#pragma once
/**************************************************************************/
/*  material_storage.h                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/material_storage.h, servers/rendering/rendering_server.cpp; rewritten in Runic types.

// Godot's RendererRD::MaterialStorage, whole (REN-6 checkpoint 1, step 5, part 5): the shaders and the materials, whose
// data each shader type's request functions make (the scene, the sky, the particles, the fog and the texture blit
// register theirs), a material's uniform buffer in std140 and its textures, the default samplers, the copy shaders'
// quad index array, and the global shader uniforms: their buffer and its dirty regions, the materials that read them,
// and the instance uniforms' slots. Godot's singleton becomes a storage the renderer context holds and passes by
// reference (D89, no globals): it is given the device, the texture storage (Godot's TextureStorage singleton) and the
// project settings it reads (Settings, which the program gives, as the device's: D58). A material's data reaches the
// storage that made it through a pointer the storage sets with its self (D109). Godot's StringName is a std::string,
// its Variant the typed shader value (ShaderValue.hpp), its HashMap and HashSet std::unordered_map and
// std::unordered_set, its List<RID> a std::list, its Mutex (recursive) a std::recursive_mutex, its request functions
// std::function, and Engine::is_editor_hint() the storage's editor hint, which the editor sets (D99). Godot's store_*
// helpers are SceneMath's (Scene/SceneMath.hpp), where the renderer takes them; its split_double exists only in
// double-precision builds, which the Renderer does not have (render cells keep coordinates small). The texture
// streaming module's material feedback (material_feedback_rid) comes with checkpoint 6. RenderingServer's
// global_shader_uniform_type_get_shader_datatype (rendering_server.cpp) is here, beside the global uniforms it maps.
// Contract: ARCHITECTURE.md.

#include "Color.hpp"
#include "Device/RenderingDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "ShaderValue.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderLanguage.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Storage/PipelineCacheRd.hpp"
#include "Storage/RendererMaterialStorage.hpp"
#include "Storage/RendererUtilities.hpp"
#include "Storage/SelfList.hpp"
#include "Storage/TextureStorage.hpp"

#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

class MaterialStorage : public RendererMaterialStorage {
  public:
    enum ShaderType {
        SHADER_TYPE_2D,
        SHADER_TYPE_3D,
        SHADER_TYPE_PARTICLES,
        SHADER_TYPE_SKY,
        SHADER_TYPE_FOG,
        SHADER_TYPE_TEXTURE_BLIT,
        SHADER_TYPE_MAX
    };

    // Godot's HashMap<StringName, ShaderLanguage::ShaderNode::Uniform>, HashMap<StringName, Variant> and
    // HashMap<StringName, HashMap<int, RID>>, which the storage and its users pass around.
    using Uniforms = std::unordered_map<std::string, ShaderLanguage::ShaderNode::Uniform>;
    using Parameters = std::unordered_map<std::string, ShaderValue>;
    using DefaultTextureParams = std::unordered_map<std::string, std::unordered_map<int, Core::Rid>>;

    // rendering/limits/global_shader_variables/buffer_size: its default, and the least the storage takes.
    static constexpr std::uint32_t kDefaultGlobalShaderVariablesBufferSize = 65536;
    static constexpr std::uint32_t kMinGlobalShaderVariablesBufferSize = 4096;

    // Godot's project settings the material storage reads, as the program gives them (D58), at Godot's defaults.
    struct Settings {
        // rendering/limits/global_shader_variables/buffer_size: the 16-byte slots of the global and instance uniforms.
        std::uint32_t globalShaderVariablesBufferSize = kDefaultGlobalShaderVariablesBufferSize;
        // rendering/textures/default_filters/use_nearest_mipmap_filter.
        bool useNearestMipmapFilter = false;
        // The project's shader_globals/<name> settings, each a dictionary of its type and value. Every entry here has
        // both, which Godot checks the dictionary for.
        struct ShaderGlobal {
            std::string name;
            std::string type;  // global_var_type_names: "bool" ... "samplerExternalOES"
            ShaderValue value; // the value of a type that is not a sampler
            std::string path;  // a sampler's value: its texture's path (empty: none)
        };
        std::vector<ShaderGlobal> shaderGlobals;
        // Godot's ResourceLoader::load for a sampler's path: the texture, or none when it does not load.
        std::function<Core::Rid(const std::string &path)> loadTexture;
    };

    struct ShaderData {
        enum BlendMode {
            BLEND_MODE_MIX,
            BLEND_MODE_ADD,
            BLEND_MODE_SUB,
            BLEND_MODE_MUL,
            BLEND_MODE_ALPHA_TO_COVERAGE,
            BLEND_MODE_PREMULTIPLIED_ALPHA,
            BLEND_MODE_DISABLED
        };

        std::string path;
        Uniforms uniforms;
        DefaultTextureParams defaultTextureParams;

        virtual void SetPathHint(const std::string &hint);
        virtual void SetDefaultTextureParameter(const std::string &name, Core::Rid texture, int index);
        virtual ShaderValue GetDefaultParameter(const std::string &parameter) const;
        virtual void GetShaderUniformList(std::vector<PropertyInfo> *paramList) const;
        virtual void GetInstanceParamList(std::vector<RendererMaterialStorage::InstanceShaderParam> *paramList) const;
        virtual bool IsParameterTexture(const std::string &param) const;

        virtual void SetCode(const std::string &code) = 0;
        virtual bool IsAnimated() const = 0;
        virtual bool CastsShadows() const = 0;
        virtual ShaderNativeSourceCode GetNativeSourceCode() const = 0;
        virtual std::pair<ShaderRd *, Core::Rid> GetNativeShaderAndVersion() const = 0;

        virtual ~ShaderData() {}

        static PipelineColorBlendState::Attachment BlendModeToBlendAttachment(BlendMode mode);
        static bool BlendModeUsesBlendAlpha(BlendMode mode);
    };

    struct MaterialData {
        std::vector<TextureStorage::RenderTarget *> renderTargetCache;

        void UpdateUniformBuffer(const Uniforms &uniforms, const std::uint32_t *uniformOffsets,
                                 const Parameters &parameters, std::uint8_t *buffer, std::uint32_t bufferSize,
                                 bool useLinearColor);
        void UpdateTextures(const Parameters &parameters, const DefaultTextureParams &defaultTextures,
                            const std::vector<ShaderCompiler::GeneratedCode::Texture> &textureUniforms,
                            Core::Rid *textures, bool useLinearColor, bool is3dMaterial);
        void SetAsUsed();
        Core::Rid GetDefaultTextureId(ShaderLanguage::DataType type, ShaderLanguage::ShaderNode::Uniform::Hint hint);

        virtual void SetRenderPriority(int priority) = 0;
        virtual void SetNextPass(Core::Rid pass) = 0;
        virtual bool UpdateParameters(const Parameters &parameters, bool uniformDirty, bool texturesDirty) = 0;
        virtual ~MaterialData();

        // to be used internally by update_parameters, in the most common configuration of material parameters
        bool UpdateParametersUniformSet(const Parameters &parameters, bool uniformDirty, bool texturesDirty,
                                        const Uniforms &uniforms, const std::uint32_t *uniformOffsets,
                                        const std::vector<ShaderCompiler::GeneratedCode::Texture> &textureUniforms,
                                        const DefaultTextureParams &defaultTextureParams, std::uint32_t uboSize,
                                        UniformSetId &uniformSet, ShaderId shader, std::uint32_t shaderUniformSet,
                                        bool useLinearColor, bool is3dMaterial);
        void FreeParametersUniformSet(UniformSetId uniformSet);

        Core::Rid materialFeedbackRid;

      private:
        friend class MaterialStorage;
        Core::Rid self;
        // Godot's MaterialStorage::get_singleton(): the storage that made this data, set with self (D109).
        MaterialStorage *storage = nullptr;
        std::optional<std::list<Core::Rid>::iterator> globalBufferE;
        std::optional<std::list<Core::Rid>::iterator> globalTextureE;
        std::uint64_t globalTexturesPass = 0;
        std::unordered_map<std::string, std::uint64_t> usedGlobalTextures;

        // internally by update_parameters_uniform_set
        static constexpr int kUniformBufferCount = 2;
        std::vector<std::uint8_t> uboData[kUniformBufferCount]; // 0: linear buffer; 1: sRGB buffer.
        BufferId uniformBuffer[kUniformBufferCount];            // 0: linear buffer; 1: sRGB buffer.
        std::vector<Core::Rid> textureCache;
    };

    struct Samplers {
        SamplerId rids[RSE::CANVAS_ITEM_TEXTURE_FILTER_MAX][RSE::CANVAS_ITEM_TEXTURE_REPEAT_MAX];
        float mipmapBias = 0.0f;
        bool useNearestMipmapFilter = false;
        int anisotropicFilteringLevel = 2;

        SamplerId GetSampler(RSE::CanvasItemTextureFilter filter, RSE::CanvasItemTextureRepeat repeat) const {
            return rids[filter][repeat];
        }

        template <typename Collection> void AppendUniforms(Collection &uniforms, int firstIndex) const;

        bool IsValid() const;
        bool IsNull() const;
    };

    /* Texture Blit Shader */

    struct TexBlitShaderData : public ShaderData {
        // One pipeline per count of outputs (tex_blit.glsl's variants: one to four).
        static constexpr int kPipelineCount = 4;

        bool valid;
        Core::Rid version;
        PipelineCacheRd pipelines[kPipelineCount];
        std::vector<ShaderCompiler::GeneratedCode::Texture> textureUniforms;
        std::vector<std::uint32_t> uboOffsets;
        std::uint32_t uboSize;
        std::string code;
        BlendMode blendMode;

        void SetCode(const std::string &code) override;
        bool IsAnimated() const override;
        bool CastsShadows() const override;
        ShaderNativeSourceCode GetNativeSourceCode() const override;
        std::pair<ShaderRd *, Core::Rid> GetNativeShaderAndVersion() const override;

        // Godot's TextureStorage singleton, whose texture blit shader compiles and holds this data's code.
        TextureStorage &textureStorage;

        explicit TexBlitShaderData(TextureStorage &textureStorage);
        ~TexBlitShaderData() override;
    };

    // Godot's _create_tex_blit_shader_funcs and _create_tex_blit_material_funcs reach these through the singleton;
    // the texture storage registers them as functions of this storage.
    ShaderData *CreateTexBlitShaderFunc();

    struct TexBlitMaterialData : public MaterialData {
        TexBlitShaderData *shaderData = nullptr;
        UniformSetId uniformSet;
        bool uniformSetUpdated;

        void SetRenderPriority(int /*priority*/) override {}
        void SetNextPass(Core::Rid /*pass*/) override {}
        bool UpdateParameters(const Parameters &parameters, bool uniformDirty, bool texturesDirty) override;
        ~TexBlitMaterialData() override;
    };

    MaterialData *CreateTexBlitMaterialFunc(ShaderData *shader);

    using ShaderDataRequestFunction = std::function<ShaderData *()>;
    using MaterialDataRequestFunction = std::function<MaterialData *(ShaderData *)>;

  private:
    RenderingDevice &m_Device;
    TextureStorage &m_TextureStorage;
    Settings m_Settings;

    // Godot's Engine::is_editor_hint(): whether the program is the editor (D99).
    bool m_EditorHint = false;

    /* Samplers */

    Samplers m_DefaultSamplers;

    /* Buffers */

    BufferId m_QuadIndexBuffer;
    IndexArrayId m_QuadIndexArray;

    /* GLOBAL SHADER UNIFORM API */

    struct GlobalShaderUniforms {
        enum { BUFFER_DIRTY_REGION_SIZE = 1024 };
        struct Variable {
            std::unordered_set<Core::Rid> textureMaterials; // materials using this

            // Godot leaves these unset until global_shader_parameter_add sets them (a texture never sets its
            // elements); they start empty here, so that copying one is defined.
            RSE::GlobalShaderParameterType type = RSE::GLOBAL_VAR_TYPE_MAX;
            ShaderValue value;
            ShaderValue override;
            std::int32_t bufferIndex = 0;    // for vectors
            std::int32_t bufferElements = 0; // for vectors
        };

        std::unordered_map<std::string, Variable> variables;

        struct Value {
            float x;
            float y;
            float z;
            float w;
        };

        struct ValueInt {
            std::int32_t x;
            std::int32_t y;
            std::int32_t z;
            std::int32_t w;
        };

        struct ValueUInt {
            std::uint32_t x;
            std::uint32_t y;
            std::uint32_t z;
            std::uint32_t w;
        };

        struct ValueUsage {
            std::uint32_t elements = 0;
        };

        std::list<Core::Rid> materialsUsingBuffer;
        std::list<Core::Rid> materialsUsingTexture;

        BufferId buffer;
        std::vector<Value> bufferValues;
        std::vector<ValueUsage> bufferUsage;
        std::unique_ptr<bool[]> bufferDirtyRegions;
        std::uint32_t bufferDirtyRegionCount = 0;

        std::uint32_t bufferSize;

        bool mustUpdateTextureMaterials = false;
        bool mustUpdateBufferMaterials = false;

        std::unordered_map<Core::Rid, std::int32_t> instanceBufferPos;

    } m_GlobalShaderUniforms;

    std::int32_t GlobalShaderUniformAllocate(std::uint32_t elements);
    void GlobalShaderUniformStoreInBuffer(std::int32_t index, RSE::GlobalShaderParameterType type,
                                          const ShaderValue &value);
    void GlobalShaderUniformMarkBufferDirty(std::int32_t index, std::int32_t elements);

    /* SHADER API */

    struct Material;

    struct Shader {
        std::recursive_mutex *mutex = nullptr;
        ShaderData *data = nullptr;
        std::string code;
        std::string pathHint;
        ShaderType type;
        DefaultTextureParams defaultTextureParameter;
        std::unordered_set<Material *> owners;
        bool embedded = false;
    };

    ShaderDataRequestFunction m_ShaderDataRequestFunc[SHADER_TYPE_MAX];
    mutable Core::RidOwner<Shader, true> m_ShaderOwner;
    std::unordered_set<Core::Rid> m_EmbeddedSet;
    std::recursive_mutex m_EmbeddedSetMutex;
    Shader *GetShader(Core::Rid rid) { return m_ShaderOwner.GetOrNull(rid); }

    /* MATERIAL API */

    struct Material {
        Core::Rid self;
        MaterialData *data = nullptr;
        Shader *shader = nullptr;
        // shortcut to shader data and type
        ShaderType shaderType = SHADER_TYPE_MAX;
        std::uint32_t shaderId = 0;
        bool uniformDirty = false;
        bool textureDirty = false;
        Parameters params;
        std::int32_t priority = 0;
        Core::Rid nextPass;
        SelfList<Material> updateElement;

        Dependency dependency;

        Material() : updateElement(this) {}
    };

    MaterialDataRequestFunction m_MaterialDataRequestFunc[SHADER_TYPE_MAX];
    mutable Core::RidOwner<Material, true> m_MaterialOwner;
    Material *GetMaterial(Core::Rid rid) { return m_MaterialOwner.GetOrNull(rid); }

    SelfList<Material>::List m_MaterialUpdateList;
    std::recursive_mutex m_MaterialUpdateListMutex;

    // Godot's _material_uniform_set_erased: userdata is the material's data (Godot gives its self, and reaches the
    // storage through the singleton).
    static void MaterialUniformSetErased(void *material);

  public:
    // With the project settings' defaults (a nested struct's initializers cannot be a default argument in its class).
    MaterialStorage(RenderingDevice &device, TextureStorage &textureStorage);
    MaterialStorage(RenderingDevice &device, TextureStorage &textureStorage, const Settings &settings);
    virtual ~MaterialStorage();
    MaterialStorage(const MaterialStorage &) = delete;
    MaterialStorage &operator=(const MaterialStorage &) = delete;

    // Godot's Engine::set_editor_hint, for the material storage.
    void SetEditorHint(bool editorHint) { m_EditorHint = editorHint; }
    bool GetEditorHint() const { return m_EditorHint; }

    bool Free(Core::Rid rid);

    /* Samplers */

    Samplers
    SamplersRdAllocate(float mipmapBias = 0.0f,
                       RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel = RSE::VIEWPORT_ANISOTROPY_4X) const;
    void SamplersRdFree(Samplers &samplers) const;
    SamplerId SamplerRdGetDefault(RSE::CanvasItemTextureFilter filter, RSE::CanvasItemTextureRepeat repeat) {
        return m_DefaultSamplers.GetSampler(filter, repeat);
    }
    const Samplers &SamplersRdGetDefault() const { return m_DefaultSamplers; }

    /* Buffers */

    IndexArrayId GetQuadIndexArray() { return m_QuadIndexArray; }

    /* GLOBAL SHADER UNIFORM API */

    // Godot's _update_global_shader_uniforms.
    void UpdateGlobalShaderUniforms();

    void GlobalShaderParameterAdd(const std::string &name, RSE::GlobalShaderParameterType type,
                                  const ShaderValue &value) override;
    void GlobalShaderParameterRemove(const std::string &name) override;
    std::vector<std::string> GlobalShaderParameterGetList() const override;

    void GlobalShaderParameterSet(const std::string &name, const ShaderValue &value) override;
    void GlobalShaderParameterSetOverride(const std::string &name, const ShaderValue &value) override;
    ShaderValue GlobalShaderParameterGet(const std::string &name) const override;
    RSE::GlobalShaderParameterType GlobalShaderParameterGetType(const std::string &name) const override;
    RSE::GlobalShaderParameterType GlobalShaderParameterGetTypeInternal(const std::string &name) const;

    void GlobalShaderParametersLoadSettings(bool loadTextures = true) override;
    void GlobalShaderParametersClear() override;

    std::int32_t GlobalShaderParametersInstanceAllocate(Core::Rid instance) override;
    void GlobalShaderParametersInstanceFree(Core::Rid instance) override;
    void GlobalShaderParametersInstanceUpdate(Core::Rid instance, int index, const ShaderValue &value,
                                              int flagsCount = 0) override;

    BufferId GlobalShaderUniformsGetStorageBuffer() const;

    // RenderingServer::global_shader_uniform_type_get_shader_datatype: the shading language's type of a global
    // shader parameter's (TYPE_MAX for none).
    static ShaderLanguage::DataType GlobalShaderUniformTypeGetShaderDatatype(RSE::GlobalShaderParameterType type);

    /* SHADER API */

    bool OwnsShader(Core::Rid rid) { return m_ShaderOwner.Owns(rid); }

    Core::Rid ShaderAllocate() override;
    void ShaderInitialize(Core::Rid shader, bool embedded = true) override;
    void ShaderFree(Core::Rid rid) override;

    void ShaderSetCode(Core::Rid shader, const std::string &code) override;
    void ShaderSetPathHint(Core::Rid shader, const std::string &path) override;
    std::string ShaderGetCode(Core::Rid shader) const override;
    void GetShaderParameterList(Core::Rid shader, std::vector<PropertyInfo> *paramList) const override;

    void ShaderSetDefaultTextureParameter(Core::Rid shader, const std::string &name, Core::Rid texture,
                                          int index) override;
    Core::Rid ShaderGetDefaultTextureParameter(Core::Rid shader, const std::string &name, int index) const override;
    ShaderValue ShaderGetParameterDefault(Core::Rid shader, const std::string &param) const override;
    void ShaderSetDataRequestFunction(ShaderType shaderType, ShaderDataRequestFunction function);
    ShaderData *ShaderGetData(Core::Rid shader) const;

    ShaderNativeSourceCode ShaderGetNativeSourceCode(Core::Rid shader) const override;
    void ShaderEmbeddedSetLock() override;
    const std::unordered_set<Core::Rid> &ShaderEmbeddedSetGet() const override;
    void ShaderEmbeddedSetUnlock() override;

    /* MATERIAL API */

    bool OwnsMaterial(Core::Rid rid) { return m_MaterialOwner.Owns(rid); }

    // Godot's _material_queue_update and _update_queued_materials.
    void MaterialQueueUpdate(Material *material, bool uniform, bool texture);
    void UpdateQueuedMaterials();

    Core::Rid MaterialAllocate() override;
    void MaterialInitialize(Core::Rid material) override;
    void MaterialFree(Core::Rid rid) override;

    void MaterialSetShader(Core::Rid material, Core::Rid shader) override;
    ShaderData *MaterialGetShaderData(Core::Rid material);

    void MaterialSetParam(Core::Rid material, const std::string &param, const ShaderValue &value) override;
    ShaderValue MaterialGetParam(Core::Rid material, const std::string &param) const override;

    void MaterialSetNextPass(Core::Rid material, Core::Rid nextMaterial) override;
    void MaterialSetRenderPriority(Core::Rid material, int priority) override;

    bool MaterialIsAnimated(Core::Rid material) override;
    bool MaterialCastsShadows(Core::Rid material) override;
    RSE::CullMode MaterialGetCullMode(Core::Rid material) const override;

    void MaterialGetInstanceShaderParameters(Core::Rid material, std::vector<InstanceShaderParam> *parameters) override;

    void MaterialUpdateDependency(Core::Rid material, DependencyTracker *instance) override;

    void MaterialSetDataRequestFunction(ShaderType shaderType, MaterialDataRequestFunction function);
    MaterialDataRequestFunction MaterialGetDataRequestFunction(ShaderType shaderType);

    std::uint32_t MaterialGetShaderId(Core::Rid rid) {
        Material *material = m_MaterialOwner.GetOrNull(rid);
        return material->shaderId;
    }

    MaterialData *MaterialGetData(Core::Rid rid, ShaderType shaderType) {
        Material *material = m_MaterialOwner.GetOrNull(rid);
        if (!material || material->shaderType != shaderType) {
            return nullptr;
        } else {
            return material->data;
        }
    }

    std::uint32_t NumMaterials() const { return m_MaterialOwner.GetRidCount(); }
};

} // namespace Runic::Renderer::Detail
