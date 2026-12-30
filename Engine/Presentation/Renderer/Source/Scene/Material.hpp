#pragma once

/**************************************************************************/
/*  material.h                                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/material.h, core/math/math_funcs_binary.h (floor_log2, get_num_bits), core/templates/hashfuncs.h (hash_djb2_buffer); rewritten in Runic types.

// Godot's material resources (REN-6 checkpoint 1, step 6, part 6): Material, the base every material comes from (its
// server material, next pass and render priority); ShaderMaterial, which draws with a Shader resource
// (Scene/Shader.hpp) and the parameters given it; BaseMaterial3D, whose properties write a spatial shader in Godot's
// shading language
// (_update_shader), shared by every material with the same key; StandardMaterial3D and ORMMaterial3D, its two kinds;
// and PlaceholderMaterial. Slice 18's material editor edits them (EDT-25). The server is the ResourceServer the facade
// gives (D142), not Godot's singleton; BaseMaterial3D's statics are its Shared, one per renderer, which every
// BaseMaterial3D made with it shares (D142): its constructor is init_shaders, its destructor finish_shaders, and
// FlushChanges(Shared &) is Godot's flush_changes, which Godot's scene tree calls when idle and the facade calls at the
// start of each frame. Godot's object model (D143): Ref<Material> and Ref<Shader> are std::shared_ptrs, a
// Ref<Texture2D> is the texture storage's RID (the material does not own the texture), the meta "_stencil_owned" is a
// field, emit_changed and notify_property_list_changed are revisions that count the changes, and ClassDB's property
// registration (_bind_methods' ADD_GROUP, ADD_SUBGROUP, ADD_PROPERTY and ADD_PROPERTYI) is each class's property
// table, which GetPropertyList, Set and Get read in the order Godot's Object reads its class's (the ClassDB properties
// first, through the class's setter and getter, then _set and _get). A property whose value is an object (next_pass,
// shader) is listed but has no setter or getter by name: the typed functions set it. The method bindings, the
// GDVIRTUAL calls scripts override and the enum constants' bindings are not taken; Resource's own properties are not
// either (a material's path is its own). The parts Godot keeps while DISABLE_DEPRECATED is off (its default) are kept,
// as earlier ports did: ShaderMaterial's older parameter names, the PackedFloat32Array to PackedVector4Array conversion
// and StandardMaterial3D's 3.x names. _mark_initialized comes with CanvasItemMaterial (REN-7), texture streaming with
// checkpoint 6 and inspect_native_shader_code and get_argument_options with the material editor (slice 18), each
// named in place. Godot's HashMaps are std::unordered_maps: Godot's iterate in insertion order and these do not, which
// only changes the order of the server calls that set independent parameters. Contract: ARCHITECTURE.md.

#include "Color.hpp"
#include "Math.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "Scene/Shader.hpp"
#include "ShaderValue.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Storage/SelfList.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

// Godot's Math::floor_log2 and Math::get_num_bits: the bits a number needs (8 needs 4; to store 8 values, pass 8 - 1).
template <typename T> constexpr T FloorLog2(T x) { return x < 2 ? x : 1 + FloorLog2(x >> 1); }
template <typename T> constexpr T GetNumBits(T x) { return FloorLog2(x); }

// Godot's hash_djb2_buffer.
constexpr std::uint32_t kHashDjb2Seed = 5381;
inline std::uint32_t HashDjb2Buffer(const std::uint8_t *buff, int len, std::uint32_t prev = kHashDjb2Seed) {
    std::uint32_t hash = prev;

    for (int i = 0; i < len; i++) {
        hash = ((hash << 5) + hash) ^ buff[i]; /* hash * 33 + c */
    }

    return hash;
}

class Material;

// One of a class's properties, as Godot's ClassDB registers it (ADD_GROUP, ADD_SUBGROUP, ADD_PROPERTY and
// ADD_PROPERTYI, D143): its PropertyInfo (a group or subgroup has its usage and no setter or getter), the index the
// setter and getter take first (ADD_PROPERTYI) and the two. The setter is called with the value converted to its
// argument even when the value's type does not convert strictly to it, as Godot's bound methods are with
// DEBUG_ENABLED, and says whether it did.
struct MaterialProperty {
    PropertyInfo info;
    int index = -1;
    bool (*set)(Material &material, int index, const ShaderValue &value) = nullptr;
    ShaderValue (*get)(const Material &material, int index) = nullptr;
};

class Material {
  public:
    enum {
        RENDER_PRIORITY_MAX = RSE::MATERIAL_RENDER_PRIORITY_MAX,
        RENDER_PRIORITY_MIN = RSE::MATERIAL_RENDER_PRIORITY_MIN,
    };

  private:
    mutable Core::Rid m_Material;
    std::shared_ptr<Material> m_NextPass;
    int m_RenderPriority;

    enum {
        INIT_STATE_UNINITIALIZED,
        INIT_STATE_INITIALIZING,
        INIT_STATE_READY,
    } m_InitState = INIT_STATE_UNINITIALIZED;

    // inspect_native_shader_code: the editor's shader source visualizer (slice 18), named in place.

    std::string m_Path;                       // Resource::get_path
    bool m_StencilOwned = false;              // the meta "_stencil_owned" BaseMaterial3D's stencil effect sets
    std::uint64_t m_ChangedRevision = 0;      // Resource::emit_changed
    std::uint64_t m_PropertyListRevision = 0; // Object::notify_property_list_changed

  protected:
    ResourceServer &m_Server;

    void SetMaterial(Core::Rid material) const { m_Material = material; }
    Core::Rid GetMaterial() const { return m_Material; }
    virtual bool CanDoNextPass() const;
    virtual bool CanUseRenderPriority() const;

    void ValidateProperty(PropertyInfo &property) const;

    void MarkReady();
    // _mark_initialized: CanvasItemMaterial's (REN-7), named in place.

    void EmitChanged() { m_ChangedRevision++; }
    void NotifyPropertyListChanged() { m_PropertyListRevision++; }

    // GDCLASS's chains: each class's _validate_property (base first), _set (base first), _get (derived first), class
    // properties and _get_property_list (base first), _property_can_revert and _property_get_revert (derived first).
    virtual void ValidatePropertyV(PropertyInfo &property) const;
    virtual bool SetV(const std::string &name, const ShaderValue &value);
    virtual bool GetV(const std::string &name, ShaderValue &outRet) const;
    virtual void GetPropertyListV(std::vector<PropertyInfo> *list) const;
    virtual bool PropertyCanRevertV(const std::string &name) const;
    virtual bool PropertyGetRevertV(const std::string &name, ShaderValue &outProperty) const;
    // The class's properties (its ClassDB registration) and the first registered under a name in it or a base.
    virtual const MaterialProperty *FindProperty(const std::string &name) const;
    // Object::_get_property_list_inner: the class's category, then its properties, each validated.
    void GetPropertyListInner(std::vector<PropertyInfo> *list, const char *className,
                              const std::vector<MaterialProperty> &properties) const;

  public:
    static const std::vector<MaterialProperty> &ClassProperties();

    bool IsInitialized() const { return m_InitState == INIT_STATE_READY; }

    void SetNextPass(const std::shared_ptr<Material> &pass);
    std::shared_ptr<Material> GetNextPass() const;

    void SetRenderPriority(int priority);
    int GetRenderPriority() const;

    virtual Core::Rid GetRid() const;
    virtual Core::Rid GetShaderRid() const;
    virtual Shader::Mode GetShaderMode() const;

    virtual std::shared_ptr<Material> CreatePlaceholder() const;

    // Godot's Object: a property set and read by name, the property list (each class's category and properties, from
    // Material down) and the revert values the inspector offers.
    bool Set(const std::string &name, const ShaderValue &value);
    ShaderValue Get(const std::string &name, bool *outValid = nullptr) const;
    void GetPropertyList(std::vector<PropertyInfo> *list) const;
    bool PropertyCanRevert(const std::string &name) const;
    ShaderValue PropertyGetRevert(const std::string &name) const;

    // Resource::set_path and get_path.
    void SetPath(const std::string &path) { m_Path = path; }
    const std::string &GetPath() const { return m_Path; }
    // Object::set_meta("_stencil_owned") and has_meta("_stencil_owned").
    void SetStencilOwned(bool owned) { m_StencilOwned = owned; }
    bool IsStencilOwned() const { return m_StencilOwned; }
    // The server the resource was made with (the property setters read its texture storage).
    ResourceServer &GetResourceServer() const { return m_Server; }
    // How many times the resource emitted changed and its property list changed.
    std::uint64_t GetChangedRevision() const { return m_ChangedRevision; }
    std::uint64_t GetPropertyListRevision() const { return m_PropertyListRevision; }

    explicit Material(ResourceServer &server);
    virtual ~Material();
    Material(const Material &) = delete;
    Material &operator=(const Material &) = delete;
};

class ShaderMaterial : public Material {
    std::shared_ptr<Shader> m_Shader;

    mutable std::unordered_map<std::string, std::string> m_RemapCache;
    mutable std::unordered_map<std::string, ShaderValue> m_ParamCache;
    mutable std::mutex m_MaterialRidMutex;

  protected:
    bool SetInternal(const std::string &name, const ShaderValue &value);
    bool GetInternal(const std::string &name, ShaderValue &outRet) const;
    void GetPropertyListInternal(std::vector<PropertyInfo> *list) const;
    bool PropertyCanRevertInternal(const std::string &name) const;
    bool PropertyGetRevertInternal(const std::string &name, ShaderValue &outProperty) const;

    bool SetV(const std::string &name, const ShaderValue &value) override;
    bool GetV(const std::string &name, ShaderValue &outRet) const override;
    void GetPropertyListV(std::vector<PropertyInfo> *list) const override;
    bool PropertyCanRevertV(const std::string &name) const override;
    bool PropertyGetRevertV(const std::string &name, ShaderValue &outProperty) const override;
    const MaterialProperty *FindProperty(const std::string &name) const override;

    // get_argument_options (TOOLS_ENABLED): the editor's (slice 18), named in place.

    bool CanDoNextPass() const override;
    bool CanUseRenderPriority() const override;

    void CheckMaterialRid() const;

  public:
    static const std::vector<MaterialProperty> &ClassProperties();

    void SetShader(const std::shared_ptr<Shader> &shader);
    std::shared_ptr<Shader> GetShader() const;

    void SetShaderParameter(const std::string &param, const ShaderValue &value);
    ShaderValue GetShaderParameter(const std::string &param) const;

    Shader::Mode GetShaderMode() const override;

    Core::Rid GetRid() const override;
    Core::Rid GetShaderRid() const override;

    // Godot's _shader_changed, which Godot connects to the shader's changed signal in the editor only (set_shader):
    // the property list changed. Whoever watches the shader's revision (Shader::GetChangedRevision) calls it.
    void ShaderChanged();

    explicit ShaderMaterial(ResourceServer &server);
    ~ShaderMaterial() override;
};

class StandardMaterial3D;

class BaseMaterial3D : public Material {
  private:
    mutable std::mutex m_MaterialRidMutex;

  public:
    enum TextureParam {
        TEXTURE_ALBEDO,
        TEXTURE_METALLIC,
        TEXTURE_ROUGHNESS,
        TEXTURE_EMISSION,
        TEXTURE_NORMAL,
        TEXTURE_RIM,
        TEXTURE_CLEARCOAT,
        TEXTURE_FLOWMAP,
        TEXTURE_AMBIENT_OCCLUSION,
        TEXTURE_HEIGHTMAP,
        TEXTURE_SUBSURFACE_SCATTERING,
        TEXTURE_SUBSURFACE_TRANSMITTANCE,
        TEXTURE_BACKLIGHT,
        TEXTURE_REFRACTION,
        TEXTURE_DETAIL_MASK,
        TEXTURE_DETAIL_ALBEDO,
        TEXTURE_DETAIL_NORMAL,
        TEXTURE_ORM,
        TEXTURE_BENT_NORMAL,
        TEXTURE_MAX
    };

    enum TextureFilter {
        TEXTURE_FILTER_NEAREST,
        TEXTURE_FILTER_LINEAR,
        TEXTURE_FILTER_NEAREST_WITH_MIPMAPS,
        TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
        TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC,
        TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC,
        TEXTURE_FILTER_MAX
    };

    enum DetailUV { DETAIL_UV_1, DETAIL_UV_2, DETAIL_UV_MAX };

    enum Transparency {
        TRANSPARENCY_DISABLED,
        TRANSPARENCY_ALPHA,
        TRANSPARENCY_ALPHA_SCISSOR,
        TRANSPARENCY_ALPHA_HASH,
        TRANSPARENCY_ALPHA_DEPTH_PRE_PASS,
        TRANSPARENCY_MAX,
    };

    enum AlphaAntiAliasing {
        ALPHA_ANTIALIASING_OFF,
        ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE,
        ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE_AND_TO_ONE,
        ALPHA_ANTIALIASING_MAX
    };

    enum ShadingMode { SHADING_MODE_UNSHADED, SHADING_MODE_PER_PIXEL, SHADING_MODE_PER_VERTEX, SHADING_MODE_MAX };

    enum Feature {
        FEATURE_EMISSION,
        FEATURE_NORMAL_MAPPING,
        FEATURE_RIM,
        FEATURE_CLEARCOAT,
        FEATURE_ANISOTROPY,
        FEATURE_AMBIENT_OCCLUSION,
        FEATURE_HEIGHT_MAPPING,
        FEATURE_SUBSURFACE_SCATTERING,
        FEATURE_SUBSURFACE_TRANSMITTANCE,
        FEATURE_BACKLIGHT,
        FEATURE_REFRACTION,
        FEATURE_DETAIL,
        FEATURE_BENT_NORMAL_MAPPING,
        FEATURE_PARTICLES_ANIMATION,
        FEATURE_MAX
    };

    enum BlendMode {
        BLEND_MODE_MIX,
        BLEND_MODE_ADD,
        BLEND_MODE_SUB,
        BLEND_MODE_MUL,
        BLEND_MODE_PREMULT_ALPHA,
        BLEND_MODE_MAX
    };

    enum DepthDrawMode { DEPTH_DRAW_OPAQUE_ONLY, DEPTH_DRAW_ALWAYS, DEPTH_DRAW_DISABLED, DEPTH_DRAW_MAX };

    enum DepthTest { DEPTH_TEST_DEFAULT, DEPTH_TEST_INVERTED, DEPTH_TEST_MAX };

    enum CullMode { CULL_BACK, CULL_FRONT, CULL_DISABLED, CULL_MAX };

    enum Flags {
        FLAG_DISABLE_DEPTH_TEST,
        FLAG_ALBEDO_FROM_VERTEX_COLOR,
        FLAG_SRGB_VERTEX_COLOR,
        FLAG_USE_POINT_SIZE,
        FLAG_FIXED_SIZE,
        FLAG_BILLBOARD_KEEP_SCALE,
        FLAG_UV1_USE_TRIPLANAR,
        FLAG_UV2_USE_TRIPLANAR,
        FLAG_UV1_USE_WORLD_TRIPLANAR,
        FLAG_UV2_USE_WORLD_TRIPLANAR,
        FLAG_AO_ON_UV2,
        FLAG_EMISSION_ON_UV2,
        FLAG_ALBEDO_TEXTURE_FORCE_SRGB,
        FLAG_DONT_RECEIVE_SHADOWS,
        FLAG_DISABLE_AMBIENT_LIGHT,
        FLAG_USE_SHADOW_TO_OPACITY,
        FLAG_USE_TEXTURE_REPEAT,
        FLAG_INVERT_HEIGHTMAP,
        FLAG_SUBSURFACE_MODE_SKIN,
        FLAG_PARTICLE_TRAILS_MODE,
        FLAG_ALBEDO_TEXTURE_MSDF,
        FLAG_DISABLE_FOG,
        FLAG_DISABLE_SPECULAR_OCCLUSION,
        FLAG_USE_Z_CLIP_SCALE,
        FLAG_USE_FOV_OVERRIDE,
        FLAG_MAX
    };

    enum DiffuseMode { DIFFUSE_BURLEY, DIFFUSE_LAMBERT, DIFFUSE_LAMBERT_WRAP, DIFFUSE_TOON, DIFFUSE_MAX };

    enum SpecularMode { SPECULAR_SCHLICK_GGX, SPECULAR_TOON, SPECULAR_DISABLED, SPECULAR_MAX };

    enum BillboardMode { BILLBOARD_DISABLED, BILLBOARD_ENABLED, BILLBOARD_FIXED_Y, BILLBOARD_PARTICLES, BILLBOARD_MAX };

    enum TextureChannel {
        TEXTURE_CHANNEL_RED,
        TEXTURE_CHANNEL_GREEN,
        TEXTURE_CHANNEL_BLUE,
        TEXTURE_CHANNEL_ALPHA,
        TEXTURE_CHANNEL_GRAYSCALE,
        TEXTURE_CHANNEL_MAX
    };

    enum EmissionOperator { EMISSION_OP_ADD, EMISSION_OP_MULTIPLY, EMISSION_OP_MAX };

    enum DistanceFadeMode {
        DISTANCE_FADE_DISABLED,
        DISTANCE_FADE_PIXEL_ALPHA,
        DISTANCE_FADE_PIXEL_DITHER,
        DISTANCE_FADE_OBJECT_DITHER,
        DISTANCE_FADE_MAX
    };

    enum StencilMode {
        STENCIL_MODE_DISABLED,
        STENCIL_MODE_OUTLINE,
        STENCIL_MODE_XRAY,
        STENCIL_MODE_CUSTOM,
        STENCIL_MODE_MAX // Not an actual mode, just the amount of modes.
    };

    enum StencilFlags {
        STENCIL_FLAG_READ = 1,
        STENCIL_FLAG_WRITE = 2,
        STENCIL_FLAG_WRITE_DEPTH_FAIL = 4,

        STENCIL_FLAG_NUM_BITS = 3 // Not an actual mode, just the amount of bits.
    };

    enum StencilCompare {
        STENCIL_COMPARE_ALWAYS,
        STENCIL_COMPARE_LESS,
        STENCIL_COMPARE_EQUAL,
        STENCIL_COMPARE_LESS_OR_EQUAL,
        STENCIL_COMPARE_GREATER,
        STENCIL_COMPARE_NOT_EQUAL,
        STENCIL_COMPARE_GREATER_OR_EQUAL,
        STENCIL_COMPARE_MAX // Not an actual operator, just the amount of operators.
    };

  private:
    struct MaterialKey {
        // enum values
        std::uint64_t textureFilter : GetNumBits(TEXTURE_FILTER_MAX - 1);
        std::uint64_t detailUv : GetNumBits(DETAIL_UV_MAX - 1);
        std::uint64_t transparency : GetNumBits(TRANSPARENCY_MAX - 1);
        std::uint64_t alphaAntialiasingMode : GetNumBits(ALPHA_ANTIALIASING_MAX - 1);
        std::uint64_t shadingMode : GetNumBits(SHADING_MODE_MAX - 1);
        std::uint64_t blendMode : GetNumBits(BLEND_MODE_MAX - 1);
        std::uint64_t depthDrawMode : GetNumBits(DEPTH_DRAW_MAX - 1);
        std::uint64_t depthTest : GetNumBits(DEPTH_TEST_MAX - 1);
        std::uint64_t cullMode : GetNumBits(CULL_MAX - 1);
        std::uint64_t diffuseMode : GetNumBits(DIFFUSE_MAX - 1);
        std::uint64_t specularMode : GetNumBits(SPECULAR_MAX - 1);
        std::uint64_t billboardMode : GetNumBits(BILLBOARD_MAX - 1);
        std::uint64_t detailBlendMode : GetNumBits(BLEND_MODE_MAX - 1);
        std::uint64_t roughnessChannel : GetNumBits(TEXTURE_CHANNEL_MAX - 1);
        std::uint64_t emissionOp : GetNumBits(EMISSION_OP_MAX - 1);
        std::uint64_t distanceFade : GetNumBits(DISTANCE_FADE_MAX - 1);

        // stencil
        std::uint64_t stencilMode : GetNumBits(STENCIL_MODE_MAX - 1);
        std::uint64_t stencilFlags : STENCIL_FLAG_NUM_BITS;
        std::uint64_t stencilCompare : GetNumBits(STENCIL_COMPARE_MAX - 1);
        std::uint64_t stencilReference : 8;

        // booleans
        std::uint64_t invalidKey : 1;
        std::uint64_t deepParallax : 1;
        std::uint64_t grow : 1;
        std::uint64_t proximityFade : 1;
        std::uint64_t orm : 1;

        // flag bitfield
        std::uint32_t featureMask;
        std::uint32_t flags;

        MaterialKey() { std::memset(static_cast<void *>(this), 0, sizeof(MaterialKey)); }

        static std::uint32_t Hash(const MaterialKey &key) {
            return HashDjb2Buffer(reinterpret_cast<const std::uint8_t *>(&key), sizeof(MaterialKey));
        }
        bool operator==(const MaterialKey &key) const { return std::memcmp(this, &key, sizeof(MaterialKey)) == 0; }

        bool operator<(const MaterialKey &key) const { return std::memcmp(this, &key, sizeof(MaterialKey)) < 0; }
    };

    struct MaterialKeyHasher {
        std::size_t operator()(const MaterialKey &key) const { return MaterialKey::Hash(key); }
    };

    struct ShaderData {
        Core::Rid shader;
        int users = 0;
    };

    struct ShaderNames {
        std::string albedo;
        std::string specular;
        std::string metallic;
        std::string roughness;
        std::string emission;
        std::string emissionEnergy;
        std::string normalScale;
        std::string rim;
        std::string rimTint;
        std::string clearcoat;
        std::string clearcoatRoughness;
        std::string anisotropy;
        std::string heightmapScale;
        std::string subsurfaceScatteringStrength;
        std::string transmittanceColor;
        std::string transmittanceDepth;
        std::string transmittanceBoost;
        std::string backlight;
        std::string refraction;
        std::string pointSize;
        std::string uv1Scale;
        std::string uv1Offset;
        std::string uv2Scale;
        std::string uv2Offset;
        std::string particlesAnimHFrames;
        std::string particlesAnimVFrames;
        std::string particlesAnimLoop;
        std::string heightmapMinLayers;
        std::string heightmapMaxLayers;
        std::string heightmapFlip;
        std::string uv1BlendSharpness;
        std::string uv2BlendSharpness;
        std::string grow;
        std::string proximityFadeDistance;
        std::string msdfPixelRange;
        std::string msdfOutlineSize;
        std::string distanceFadeMin;
        std::string distanceFadeMax;
        std::string aoLightAffect;

        std::string metallicTextureChannel;
        std::string aoTextureChannel;
        std::string clearcoatTextureChannel;
        std::string rimTextureChannel;
        std::string heightmapTextureChannel;
        std::string refractionTextureChannel;

        std::array<std::string, TEXTURE_MAX> textureNames;

        std::string alphaScissorThreshold;
        std::string alphaHashScale;

        std::string alphaAntialiasingEdge;
        std::string albedoTextureSize;
        std::string zClipScale;
        std::string fovOverride;
    };

  public:
    // Godot's statics (D142), one per renderer: the shaders the materials share by key, the names of their
    // parameters, the materials whose shader waits for FlushChanges and the materials get_material_for_2d made. Its
    // constructor is Godot's init_shaders and its destructor finish_shaders; it outlives every BaseMaterial3D made
    // with it.
    class Shared {
      public:
        explicit Shared(ResourceServer &resourceServer);
        ~Shared();
        Shared(const Shared &) = delete;
        Shared &operator=(const Shared &) = delete;

        ResourceServer &server;

      private:
        friend class BaseMaterial3D;
        friend struct BaseMaterial3DTestAccess;

        std::unordered_map<MaterialKey, ShaderData, MaterialKeyHasher> shaderMap;
        std::mutex shaderMapMutex;

        std::mutex materialMutex;
        SelfList<BaseMaterial3D>::List dirtyMaterials;
        ShaderNames shaderNames;

        std::unordered_map<std::uint64_t, std::shared_ptr<StandardMaterial3D>>
            materialsFor2d; // used by Sprite3D, Label3D and other stuff
    };

  private:
    friend struct BaseMaterial3DTestAccess;

    Shared &m_Shared;

    MaterialKey m_CurrentKey;

    MaterialKey ComputeKey() const {
        MaterialKey mk;

        mk.detailUv = m_DetailUv;
        mk.blendMode = m_BlendMode;
        mk.depthDrawMode = m_DepthDrawMode;
        mk.depthTest = m_DepthTest;
        mk.cullMode = m_CullMode;
        mk.textureFilter = m_TextureFilter;
        mk.transparency = m_Transparency;
        mk.shadingMode = m_ShadingMode;
        mk.roughnessChannel = m_RoughnessTextureChannel;
        mk.detailBlendMode = m_DetailBlendMode;
        mk.diffuseMode = m_DiffuseMode;
        mk.specularMode = m_SpecularMode;
        mk.billboardMode = m_BillboardMode;
        mk.deepParallax = m_DeepParallax;
        mk.grow = m_GrowEnabled;
        mk.proximityFade = m_ProximityFadeEnabled;
        mk.distanceFade = m_DistanceFade;
        mk.emissionOp = m_EmissionOp;
        mk.alphaAntialiasingMode = m_AlphaAntialiasingMode;
        mk.orm = m_Orm;

        mk.stencilMode = m_StencilMode;
        mk.stencilFlags = std::uint64_t(m_StencilFlags);
        mk.stencilCompare = m_StencilCompare;
        mk.stencilReference = std::uint64_t(m_StencilReference);

        for (int i = 0; i < FEATURE_MAX; i++) {
            if (m_Features[i]) {
                mk.featureMask |= ((std::uint64_t)1 << i);
            }
        }

        for (int i = 0; i < FLAG_MAX; i++) {
            if (m_Flags[i]) {
                mk.flags |= ((std::uint64_t)1 << i);
            }
        }

        return mk;
    }

    SelfList<BaseMaterial3D> m_Element;

    void UpdateShader();
    void QueueShaderChange();
    void CheckMaterialRid();
    void MaterialSetParam(const std::string &name, const ShaderValue &value);

    bool m_Orm;
    Core::Rid m_ShaderRid;
    std::unordered_map<std::string, ShaderValue> m_PendingParams;

    Color m_Albedo;
    float m_Specular = 0.0f;
    float m_Metallic = 0.0f;
    float m_Roughness = 0.0f;
    Color m_Emission;
    float m_EmissionEnergyMultiplier = 1.0f;
    float m_EmissionIntensity = 1000.0f; // In nits, equivalent to indoor lighting.
    float m_NormalScale = 0.0f;
    float m_Rim = 0.0f;
    float m_RimTint = 0.0f;
    float m_Clearcoat = 0.0f;
    float m_ClearcoatRoughness = 0.0f;
    float m_Anisotropy = 0.0f;
    float m_HeightmapScale = 0.0f;
    float m_SubsurfaceScatteringStrength = 0.0f;
    Color m_TransmittanceColor;
    float m_TransmittanceDepth = 0.0f;
    float m_TransmittanceBoost = 0.0f;

    Color m_Backlight;
    float m_Refraction = 0.0f;
    float m_PointSize = 0.0f;
    float m_AlphaScissorThreshold = 0.0f;
    float m_AlphaHashScale = 0.0f;
    float m_AlphaAntialiasingEdge = 0.0f;
    bool m_GrowEnabled = false;
    float m_AoLightAffect = 0.0f;
    float m_Grow = 0.0f;
    int m_ParticlesAnimHFrames = 0;
    int m_ParticlesAnimVFrames = 0;
    bool m_ParticlesAnimLoop = false;
    Transparency m_Transparency = TRANSPARENCY_DISABLED;
    ShadingMode m_ShadingMode = SHADING_MODE_PER_PIXEL;

    TextureFilter m_TextureFilter = TEXTURE_FILTER_LINEAR_WITH_MIPMAPS;

    Math::Vec3 m_Uv1Scale{0.0f};
    Math::Vec3 m_Uv1Offset{0.0f};
    float m_Uv1TriplanarSharpness = 0.0f;

    Math::Vec3 m_Uv2Scale{0.0f};
    Math::Vec3 m_Uv2Offset{0.0f};
    float m_Uv2TriplanarSharpness = 0.0f;

    DetailUV m_DetailUv = DETAIL_UV_1;

    bool m_DeepParallax = false;
    int m_DeepParallaxMinLayers = 0;
    int m_DeepParallaxMaxLayers = 0;
    bool m_HeightmapParallaxFlipTangent = false;
    bool m_HeightmapParallaxFlipBinormal = false;

    bool m_ProximityFadeEnabled = false;
    float m_ProximityFadeDistance = 0.0f;

    float m_MsdfPixelRange = 4.f;
    float m_MsdfOutlineSize = 0.f;

    DistanceFadeMode m_DistanceFade = DISTANCE_FADE_DISABLED;
    float m_DistanceFadeMaxDistance = 0.0f;
    float m_DistanceFadeMinDistance = 0.0f;

    BlendMode m_BlendMode = BLEND_MODE_MIX;
    BlendMode m_DetailBlendMode = BLEND_MODE_MIX;
    DepthDrawMode m_DepthDrawMode = DEPTH_DRAW_OPAQUE_ONLY;
    DepthTest m_DepthTest = DEPTH_TEST_DEFAULT;
    CullMode m_CullMode = CULL_BACK;
    std::array<bool, FLAG_MAX> m_Flags = {};
    SpecularMode m_SpecularMode = SPECULAR_SCHLICK_GGX;
    DiffuseMode m_DiffuseMode = DIFFUSE_BURLEY;
    BillboardMode m_BillboardMode;
    EmissionOperator m_EmissionOp = EMISSION_OP_ADD;

    TextureChannel m_MetallicTextureChannel;
    TextureChannel m_RoughnessTextureChannel;
    TextureChannel m_AoTextureChannel;
    TextureChannel m_RefractionTextureChannel;

    AlphaAntiAliasing m_AlphaAntialiasingMode = ALPHA_ANTIALIASING_OFF;

    float m_ZClipScale = 1.0f;
    float m_FovOverride = 75.0f;

    StencilMode m_StencilMode = STENCIL_MODE_DISABLED;
    int m_StencilFlags = 0;
    StencilCompare m_StencilCompare = STENCIL_COMPARE_ALWAYS;
    int m_StencilReference = 1;

    Color m_StencilEffectColor;
    float m_StencilEffectOutlineThickness = 0.01f;

    std::array<bool, FEATURE_MAX> m_Features = {};

    std::array<Core::Rid, TEXTURE_MAX> m_Textures;

    void PrepareStencilEffect();
    std::shared_ptr<BaseMaterial3D> GetStencilNextPass() const;

  protected:
    void ValidateProperty(PropertyInfo &property) const;
    bool CanDoNextPass() const override { return true; }
    bool CanUseRenderPriority() const override { return true; }

    void ValidatePropertyV(PropertyInfo &property) const override;
    void GetPropertyListV(std::vector<PropertyInfo> *list) const override;
    const MaterialProperty *FindProperty(const std::string &name) const override;

  public:
    static const std::vector<MaterialProperty> &ClassProperties();

    void SetAlbedo(const Color &albedo);
    Color GetAlbedo() const;

    void SetSpecular(float specular);
    float GetSpecular() const;

    void SetMetallic(float metallic);
    float GetMetallic() const;

    void SetRoughness(float roughness);
    float GetRoughness() const;

    void SetEmission(const Color &emission);
    Color GetEmission() const;

    void SetEmissionEnergyMultiplier(float emissionEnergyMultiplier);
    float GetEmissionEnergyMultiplier() const;

    void SetEmissionIntensity(float emissionIntensity);
    float GetEmissionIntensity() const;

    void SetNormalScale(float normalScale);
    float GetNormalScale() const;

    void SetRim(float rim);
    float GetRim() const;

    void SetRimTint(float rimTint);
    float GetRimTint() const;

    void SetAoLightAffect(float aoLightAffect);
    float GetAoLightAffect() const;

    void SetClearcoat(float clearcoat);
    float GetClearcoat() const;

    void SetClearcoatRoughness(float clearcoatRoughness);
    float GetClearcoatRoughness() const;

    void SetAnisotropy(float anisotropy);
    float GetAnisotropy() const;

    void SetHeightmapScale(float heightmapScale);
    float GetHeightmapScale() const;

    void SetHeightmapDeepParallax(bool enable);
    bool IsHeightmapDeepParallaxEnabled() const;

    void SetHeightmapDeepParallaxMinLayers(int layer);
    int GetHeightmapDeepParallaxMinLayers() const;

    void SetHeightmapDeepParallaxMaxLayers(int layer);
    int GetHeightmapDeepParallaxMaxLayers() const;

    void SetHeightmapDeepParallaxFlipTangent(bool flip);
    bool GetHeightmapDeepParallaxFlipTangent() const;

    void SetHeightmapDeepParallaxFlipBinormal(bool flip);
    bool GetHeightmapDeepParallaxFlipBinormal() const;

    void SetSubsurfaceScatteringStrength(float subsurfaceScatteringStrength);
    float GetSubsurfaceScatteringStrength() const;

    void SetTransmittanceColor(const Color &color);
    Color GetTransmittanceColor() const;

    void SetTransmittanceDepth(float depth);
    float GetTransmittanceDepth() const;

    void SetTransmittanceBoost(float boost);
    float GetTransmittanceBoost() const;

    void SetBacklight(const Color &backlight);
    Color GetBacklight() const;

    void SetRefraction(float refraction);
    float GetRefraction() const;

    void SetPointSize(float pointSize);
    float GetPointSize() const;

    void SetTransparency(Transparency transparency);
    Transparency GetTransparency() const;

    void SetAlphaAntialiasing(AlphaAntiAliasing alphaAa);
    AlphaAntiAliasing GetAlphaAntialiasing() const;

    void SetAlphaAntialiasingEdge(float edge);
    float GetAlphaAntialiasingEdge() const;

    void SetShadingMode(ShadingMode shadingMode);
    ShadingMode GetShadingMode() const;

    void SetDetailUv(DetailUV detailUv);
    DetailUV GetDetailUv() const;

    void SetBlendMode(BlendMode mode);
    BlendMode GetBlendMode() const;

    void SetDetailBlendMode(BlendMode mode);
    BlendMode GetDetailBlendMode() const;

    void SetDepthDrawMode(DepthDrawMode mode);
    DepthDrawMode GetDepthDrawMode() const;

    void SetDepthTest(DepthTest func);
    DepthTest GetDepthTest() const;

    void SetCullMode(CullMode mode);
    CullMode GetCullMode() const;

    void SetDiffuseMode(DiffuseMode mode);
    DiffuseMode GetDiffuseMode() const;

    void SetSpecularMode(SpecularMode mode);
    SpecularMode GetSpecularMode() const;

    void SetFlag(Flags flag, bool enabled);
    bool GetFlag(Flags flag) const;

    void SetTexture(TextureParam param, Core::Rid texture);
    Core::Rid GetTexture(TextureParam param) const;
    // Used only for shader material conversion
    Core::Rid GetTextureByName(const std::string &name) const;

    void SetTextureFilter(TextureFilter filter);
    TextureFilter GetTextureFilter() const;

    void SetFeature(Feature feature, bool enabled);
    bool GetFeature(Feature feature) const;

    void SetUv1Scale(const Math::Vec3 &scale);
    Math::Vec3 GetUv1Scale() const;

    void SetUv1Offset(const Math::Vec3 &offset);
    Math::Vec3 GetUv1Offset() const;

    void SetUv1TriplanarBlendSharpness(float sharpness);
    float GetUv1TriplanarBlendSharpness() const;

    void SetUv2Scale(const Math::Vec3 &scale);
    Math::Vec3 GetUv2Scale() const;

    void SetUv2Offset(const Math::Vec3 &offset);
    Math::Vec3 GetUv2Offset() const;

    void SetUv2TriplanarBlendSharpness(float sharpness);
    float GetUv2TriplanarBlendSharpness() const;

    void SetBillboardMode(BillboardMode mode);
    BillboardMode GetBillboardMode() const;

    void SetParticlesAnimHFrames(int frames);
    int GetParticlesAnimHFrames() const;
    void SetParticlesAnimVFrames(int frames);
    int GetParticlesAnimVFrames() const;

    void SetParticlesAnimLoop(bool loop);
    bool GetParticlesAnimLoop() const;

    void SetGrowEnabled(bool enable);
    bool IsGrowEnabled() const;

    void SetGrow(float grow);
    float GetGrow() const;

    void SetAlphaScissorThreshold(float threshold);
    float GetAlphaScissorThreshold() const;

    void SetAlphaHashScale(float scale);
    float GetAlphaHashScale() const;

    void SetOnTopOfAlpha();

    void SetProximityFadeEnabled(bool enable);
    bool IsProximityFadeEnabled() const;

    void SetProximityFadeDistance(float distance);
    float GetProximityFadeDistance() const;

    void SetMsdfPixelRange(float range);
    float GetMsdfPixelRange() const;

    void SetMsdfOutlineSize(float size);
    float GetMsdfOutlineSize() const;

    void SetDistanceFade(DistanceFadeMode mode);
    DistanceFadeMode GetDistanceFade() const;

    void SetDistanceFadeMaxDistance(float distance);
    float GetDistanceFadeMaxDistance() const;

    void SetDistanceFadeMinDistance(float distance);
    float GetDistanceFadeMinDistance() const;

    void SetEmissionOperator(EmissionOperator op);
    EmissionOperator GetEmissionOperator() const;

    void SetStencilMode(StencilMode stencilMode);
    StencilMode GetStencilMode() const;

    void SetStencilFlags(int stencilFlags);
    int GetStencilFlags() const;

    void SetStencilCompare(StencilCompare op);
    StencilCompare GetStencilCompare() const;

    void SetStencilReference(int reference);
    int GetStencilReference() const;

    void SetStencilEffectColor(const Color &color);
    Color GetStencilEffectColor() const;

    void SetStencilEffectOutlineThickness(float outlineThickness);
    float GetStencilEffectOutlineThickness() const;

    void SetMetallicTextureChannel(TextureChannel channel);
    TextureChannel GetMetallicTextureChannel() const;
    void SetRoughnessTextureChannel(TextureChannel channel);
    TextureChannel GetRoughnessTextureChannel() const;
    void SetAoTextureChannel(TextureChannel channel);
    TextureChannel GetAoTextureChannel() const;
    void SetRefractionTextureChannel(TextureChannel channel);
    TextureChannel GetRefractionTextureChannel() const;

    void SetZClipScale(float zClipScale);
    float GetZClipScale() const;
    void SetFovOverride(float fovOverride);
    float GetFovOverride() const;

    static void FlushChanges(Shared &shared);

    static std::shared_ptr<Material> GetMaterialFor2d(Shared &shared, bool shaded, Transparency transparency,
                                                      bool doubleSided, bool billboard = false, bool billboardY = false,
                                                      bool msdf = false, bool noDepth = false, bool fixedSize = false,
                                                      TextureFilter filter = TEXTURE_FILTER_LINEAR_WITH_MIPMAPS,
                                                      AlphaAntiAliasing alphaAntialiasingMode = ALPHA_ANTIALIASING_OFF,
                                                      bool textureRepeat = false, Core::Rid *outShaderRid = nullptr);

    Core::Rid GetRid() const override;
    Core::Rid GetShaderRid() const override;

    Shader::Mode GetShaderMode() const override;

    BaseMaterial3D(Shared &shared, bool orm);
    ~BaseMaterial3D() override;
};

class StandardMaterial3D : public BaseMaterial3D {
  protected:
    // Kept for compatibility from 3.x to 4.0 (DISABLE_DEPRECATED is off, Godot's default).
    bool SetInternal(const std::string &name, const ShaderValue &value);
    bool SetV(const std::string &name, const ShaderValue &value) override;
    void GetPropertyListV(std::vector<PropertyInfo> *list) const override;

  public:
    explicit StandardMaterial3D(Shared &shared) : BaseMaterial3D(shared, false) {}
};

class ORMMaterial3D : public BaseMaterial3D {
  protected:
    void GetPropertyListV(std::vector<PropertyInfo> *list) const override;

  public:
    explicit ORMMaterial3D(Shared &shared) : BaseMaterial3D(shared, true) {}
};

class PlaceholderMaterial : public Material {
  protected:
    void GetPropertyListV(std::vector<PropertyInfo> *list) const override;

  public:
    Core::Rid GetShaderRid() const override { return Core::Rid(); }
    Shader::Mode GetShaderMode() const override { return Shader::MODE_CANVAS_ITEM; }

    explicit PlaceholderMaterial(ResourceServer &server) : Material(server) {}
};

} // namespace Runic::Renderer::Detail
