#pragma once

/**************************************************************************/
/*  texture_storage.h                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/texture_storage.h; rewritten in Runic types.

// Godot's RendererRD::TextureStorage: the default textures, the canvas textures, the textures (2D, layered, 3D,
// proxies, drawables, textures over the device's own) with Godot's table of image formats to device formats, the
// atlases' texture lists and the render targets. Godot's file is shared by REN-6's parts (D97): checkpoint 1's step 5,
// part 3 brings the textures, part 4 the render targets, part 5 (with the material storage) the canvas texture info,
// the texture blit shader and the drawable textures' blit and default material; the drawable textures' mipmaps and
// the render targets' back buffer effects come with the copy effects (checkpoint 5), the area light atlas's
// update with the lights (checkpoint 3), the decals, their atlas's update and their data with checkpoint 6, the render
// targets' signed distance field with the canvas's SDF shader (REN-7). Godot's singleton becomes a storage the renderer
// context holds (no singletons): it is given the device and the framebuffer cache. Godot's Ref<Image> is a Core::Image
// (D96), its HashMap and HashSet std::unordered_map and std::unordered_set, its Size2i and Point2i a Math::IVec2, its
// Rect2 a Math::Rect, its Rect2i a Math::Rect2i, its TOOLS_ENABLED code is in development builds (D84), and
// Engine::is_editor_hint() is the storage's editor hint, which the editor sets. Contract: ARCHITECTURE.md.

#include "Device/RenderingDevice.hpp"
#include "HashFunctions.hpp"
#include "Image.hpp"
#include "Rect.hpp"
#include "Rect2i.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Storage/RendererTextureStorage.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

class FramebufferCacheRd;
class LightStorage;
class MaterialStorage;

class TextureStorage : public RendererTextureStorage {
  public:
    static constexpr int BLIT_TEXTURE_SAMPLERS_BINDING_FIRST_INDEX = 5;
    // The texture blit shader's uniform sets: its textures (and the global shader uniforms), and its material's (Godot
    // names them in texture_drawable_blit_rect and writes the material's as a number elsewhere).
    static constexpr std::uint32_t kTexBlitTextureSet = 0;
    static constexpr std::uint32_t kTexBlitMaterialSet = 1;

    enum DefaultRDTexture {
        DEFAULT_RD_TEXTURE_WHITE,
        DEFAULT_RD_TEXTURE_BLACK,
        DEFAULT_RD_TEXTURE_TRANSPARENT,
        DEFAULT_RD_TEXTURE_NORMAL,
        DEFAULT_RD_TEXTURE_ANISO,
        DEFAULT_RD_TEXTURE_DEPTH,
        DEFAULT_RD_TEXTURE_MULTIMESH_BUFFER,
        DEFAULT_RD_TEXTURE_CUBEMAP_BLACK,
        DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_BLACK,
        DEFAULT_RD_TEXTURE_CUBEMAP_WHITE,
        DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_WHITE,
        DEFAULT_RD_TEXTURE_CUBEMAP_TRANSPARENT,
        DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_TRANSPARENT,
        DEFAULT_RD_TEXTURE_3D_WHITE,
        DEFAULT_RD_TEXTURE_3D_BLACK,
        DEFAULT_RD_TEXTURE_3D_TRANSPARENT,
        DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE,
        DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK,
        DEFAULT_RD_TEXTURE_2D_ARRAY_TRANSPARENT,
        DEFAULT_RD_TEXTURE_2D_ARRAY_NORMAL,
        DEFAULT_RD_TEXTURE_2D_ARRAY_DEPTH,
        DEFAULT_RD_TEXTURE_2D_UINT,
        DEFAULT_RD_TEXTURE_VRS,
        DEFAULT_RD_TEXTURE_MAX
    };

    enum TextureType { TYPE_2D, TYPE_LAYERED, TYPE_3D };

    struct CanvasTextureInfo {
        TextureId diffuse;
        TextureId normal;
        TextureId specular;
        SamplerId sampler;
        Math::IVec2 size{};
        Math::Vec4 specularColor{};

        bool useNormal = false;
        bool useSpecular = false;

        bool IsValid() const { return diffuse.IsValid(); }
        bool IsNull() const { return diffuse.IsNull(); }
    };

    typedef void (*InvalidationCallback)(bool deleted, void *userdata);

  private:
    friend class LightStorage;
    friend class MaterialStorage;

    RenderingDevice &m_Device;

    TextureId m_DefaultRdTextures[DEFAULT_RD_TEXTURE_MAX];

    /* Canvas Texture API */

    struct CanvasTextureCache {
        TextureId diffuse;
        TextureId normal;
        TextureId specular;
    };

    class CanvasTexture {
      public:
        Core::Rid diffuse;
        Core::Rid normalMap;
        Core::Rid specular;
        Math::Vec4 specularColor = Math::Vec4(1, 1, 1, 1);
        float shininess = 1.0;

        RSE::CanvasItemTextureFilter textureFilter = RSE::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT;
        RSE::CanvasItemTextureRepeat textureRepeat = RSE::CANVAS_ITEM_TEXTURE_REPEAT_DEFAULT;
        CanvasTextureCache infoCache[2];

        InvalidationCallback invalidatedCallback = nullptr;
        void *invalidatedCallbackUserdata = nullptr;

        Math::IVec2 sizeCache = Math::IVec2(1, 1);
        bool useNormalCache = false;
        bool useSpecularCache = false;

        void ClearCache();
        ~CanvasTexture();
    };

    Core::RidOwner<CanvasTexture, true> m_CanvasTextureOwner;

    /* Texture API */

    struct RenderTarget;

    class Texture {
      public:
        TextureType type;
        RSE::TextureLayeredType layeredType = RSE::TEXTURE_LAYERED_2D_ARRAY;
        RSE::TextureDrawableFormat drawableType = RSE::TEXTURE_DRAWABLE_FORMAT_RGBA8;

        Renderer::TextureType rdType;
        TextureId rdTexture;
        TextureId rdTextureSrgb;
        DataFormat rdFormat;
        DataFormat rdFormatSrgb;
        std::vector<TextureId> cachedRdSlices;

        TextureView rdView;

        Core::ImageFormat format;
        Core::ImageFormat validatedFormat;

        int width;
        int height;
        int depth;
        int layers;
        int mipmaps;

        int height2d;
        int width2d;

        struct BufferSlice3D {
            Math::IVec2 size{};
            std::uint32_t offset = 0;
            std::uint32_t bufferSize = 0;
        };
        std::vector<BufferSlice3D> bufferSlices3d;
        std::uint32_t bufferSize3d = 0;

        RenderTarget *renderTarget = nullptr;
        bool isRenderTarget;
        bool isProxy;

        // Godot's Ref<Image> image_cache_2d (editor builds; here development builds): none until the editor reads it.
        std::optional<Core::Image> imageCache2d;
        std::string path;

        Core::Rid proxyTo;
        std::vector<Core::Rid> proxies;

        std::unordered_set<Core::Rid> lightmapUsers;

        TextureDetectCallback detect3dCallback = nullptr;
        void *detect3dCallbackUd = nullptr;

        TextureDetectCallback detectNormalCallback = nullptr;
        void *detectNormalCallbackUd = nullptr;

        TextureDetectRoughnessCallback detectRoughnessCallback = nullptr;
        void *detectRoughnessCallbackUd = nullptr;

        CanvasTexture *canvasTexture = nullptr;

        Core::Rid streamingState;

        void Cleanup(RenderingDevice &device);
    };

    // Textures can be created from threads, so this RID_Owner is thread safe.
    mutable Core::RidOwner<Texture, true> m_TextureOwner;
    Texture *GetTexture(Core::Rid rid) { return m_TextureOwner.GetOrNull(rid); }

    struct TextureToRDFormat {
        DataFormat format;
        DataFormat formatSrgb;
        TextureSwizzle swizzleR;
        TextureSwizzle swizzleG;
        TextureSwizzle swizzleB;
        TextureSwizzle swizzleA;
        TextureToRDFormat() {
            format = DataFormat::Undefined;
            formatSrgb = DataFormat::Undefined;
            swizzleR = TextureSwizzle::R;
            swizzleG = TextureSwizzle::G;
            swizzleB = TextureSwizzle::B;
            swizzleA = TextureSwizzle::A;
        }
    };

    // Godot returns its Ref<Image>: the image itself when the device samples its format, else a converted duplicate,
    // which here the caller holds in converted (D96).
    const Core::Image &ValidateTextureFormat(const Core::Image &image, TextureToRDFormat &rFormat,
                                             Core::Image &converted);
    void Texture2dUpdateInternal(Core::Rid texture, const Core::Image &image, int layer = kFirstLayer,
                                 bool immediate = false);

    struct TextureFromRDFormat {
        Core::ImageFormat imageFormat;
        DataFormat rdFormat;
        DataFormat rdFormatSrgb;
        TextureSwizzle swizzleR;
        TextureSwizzle swizzleG;
        TextureSwizzle swizzleB;
        TextureSwizzle swizzleA;
        TextureFromRDFormat() {
            imageFormat = kImageFormatMax;
            rdFormat = DataFormat::Undefined;
            rdFormatSrgb = DataFormat::Undefined;
            swizzleR = TextureSwizzle::R;
            swizzleG = TextureSwizzle::G;
            swizzleB = TextureSwizzle::B;
            swizzleA = TextureSwizzle::A;
        }
    };

    void TextureFormatFromRd(DataFormat rdFormat, TextureFromRDFormat &rFormat);

    /* AREA LIGHT ATLAS API */

    // The atlas's texture list and its default texture; its update (update_area_light_atlas, the copy effects) comes
    // with the lights, checkpoint 3.
    struct AreaLightAtlas {
        struct Texture {
            int users;
            Math::Rect uvRect;
        };

        struct SortItem {
            Core::Rid texture;
            Math::IVec2 pixelSize{};
            Math::IVec2 size{};
            Math::IVec2 pos{};

            bool operator<(const SortItem &item) const {
                // sort larger to smaller
                if (size.y == item.size.y) {
                    return size.x > item.size.x;
                } else {
                    return size.y > item.size.y;
                }
            }
        };

        std::unordered_map<Core::Rid, Texture> textures;
        bool dirty = true;
        int mipmaps = 8;

        TextureId texture;
        struct MipMap {
            FramebufferId fb;
            TextureId texture;
            Math::IVec2 size{};
        };
        std::vector<MipMap> textureMipmaps;

        Math::IVec2 size{};
    } m_AreaLightAtlas;

    /* DECAL API */

    // The atlas's texture list and its default texture; the decals, the atlas's update and the decal data come with
    // checkpoint 6.
    struct DecalAtlas {
        struct Texture {
            int panoramaToDpUsers;
            int users;
            Math::Rect uvRect;
            bool drawn = false;
        };

        struct SortItem {
            Core::Rid texture;
            Math::IVec2 pixelSize{};
            Math::IVec2 size{};
            Math::IVec2 pos{};

            bool operator<(const SortItem &item) const {
                // sort larger to smaller
                if (size.y == item.size.y) {
                    return size.x > item.size.x;
                } else {
                    return size.y > item.size.y;
                }
            }
        };

        std::unordered_map<Core::Rid, Texture> textures;
        bool dirty = true;
        bool drawDirty = false;
        int mipmaps = 5;

        TextureId texture;
        TextureId textureSrgb;
        struct MipMap {
            FramebufferId fb;
            TextureId texture;
            Math::IVec2 size{};
        };
        std::vector<MipMap> textureMipmaps;

        Math::IVec2 size{};
    } m_DecalAtlas;

    /* RENDER TARGET API */

    static constexpr Math::Vec4 kDefaultColor{0.0f, 0.0f, 0.0f, 1.0f}; // Godot's Color(): opaque black

    struct RenderTarget {
        Math::IVec2 size{};
        std::uint32_t viewCount;
        TextureId color;
        std::vector<TextureId> colorSlices;
        TextureId colorMultisample; // Needed when 2D MSAA is enabled.

        RSE::ViewportMSAA msaa = RSE::VIEWPORT_MSAA_DISABLED; // 2D MSAA mode
        bool msaaNeedsResolve = false;                        // 2D MSAA needs resolved

        // used for retrieving from CPU
        DataFormat colorFormat = DataFormat::R4G4UnormPack8;
        DataFormat colorFormatSrgb = DataFormat::R4G4UnormPack8;
        Core::ImageFormat imageFormat = Core::ImageFormat::L8;

        bool isTransparent = false;
        bool useHdr = false;
        bool useDebanding = false;

        bool sdfEnabled = false;

        TextureId backbuffer; // used for effects
        FramebufferId backbufferFb;
        TextureId backbufferMipmap0;

        std::vector<TextureId> backbufferMipmaps;

        UniformSetId framebufferUniformSet;
        UniformSetId backbufferUniformSet;

        TextureId sdfBufferWrite;
        FramebufferId sdfBufferWriteFb;
        TextureId sdfBufferProcess[2];
        TextureId sdfBufferRead;
        UniformSetId sdfBufferProcessUniformSets[2];
        RSE::ViewportSDFOversize sdfOversize = RSE::VIEWPORT_SDF_OVERSIZE_120_PERCENT;
        RSE::ViewportSDFScale sdfScale = RSE::VIEWPORT_SDF_SCALE_50_PERCENT;
        Math::IVec2 processSize{};

        // VRS
        RSE::ViewportVRSMode vrsMode = RSE::VIEWPORT_VRS_DISABLED;
        RSE::ViewportVRSUpdateMode vrsUpdateMode = RSE::VIEWPORT_VRS_UPDATE_ONCE;
        Core::Rid vrsTexture;

        Math::Rect2i renderRegion;
        bool subsampledEnabled = false;
        bool subsampledAllowed = true;

        // overridden textures
        struct RTOverridden {
            TextureId color;
            TextureId depth;
            TextureId velocity;
            TextureId velocityDepth;

            // In a multiview scenario, which is the most likely where we
            // override our destination textures, we need to obtain slices
            // for each layer of these textures.
            // These are likely changing every frame as we loop through
            // texture chains hence we add a cache to manage these slices.
            // For this we define a key using the RID of the texture and
            // the layer for which we create a slice.
            struct SliceKey {
                TextureId rid;
                std::uint32_t layer = 0;

                bool operator==(const SliceKey &val) const { return (rid == val.rid) && (layer == val.layer); }

                static std::uint32_t Hash(const SliceKey &val) {
                    std::uint32_t h = val.rid.Hash(); // Godot's hash_one_uint64 on the RID's id
                    h = Core::HashMurmur3One32(val.layer, h);
                    return Core::HashFmix32(h);
                }

                SliceKey() {}
                SliceKey(TextureId newRid, std::uint32_t newLayer) {
                    rid = newRid;
                    layer = newLayer;
                }
            };
            // Godot's HashMap takes the key's hash function as its hasher.
            struct SliceKeyHasher {
                std::size_t operator()(const SliceKey &key) const { return SliceKey::Hash(key); }
            };

            mutable std::unordered_map<SliceKey, TextureId, SliceKeyHasher> cachedSlices;
        } overridden;

        // texture generated for this owner (nor RD).
        Core::Rid texture;
        bool wasUsed;

        // clear request
        bool clearRequested;
        Math::Vec4 clearColor = kDefaultColor;

        // Godot's get_framebuffer, which reads the framebuffer cache's singleton: here it is given the cache.
        FramebufferId GetFramebuffer(FramebufferCacheRd &framebufferCache);
    };

    mutable Core::RidOwner<RenderTarget> m_RenderTargetOwner;
    RenderTarget *GetRenderTarget(Core::Rid rid) const { return m_RenderTargetOwner.GetOrNull(rid); }

    void ClearRenderTarget(RenderTarget *rt);
    void UpdateRenderTarget(RenderTarget *rt);
    void CreateRenderTargetBackbuffer(RenderTarget *rt);
    // Godot's _render_target_allocate_sdf runs the canvas's SDF shader (RenderTargetSDF, canvas_sdf.glsl): it comes
    // with the canvas (REN-7), with the shader.
    void RenderTargetClearSdf(RenderTarget *rt);
    Math::Rect2i RenderTargetGetSdfRectInternal(const RenderTarget *rt) const;

    // Godot's RenderTargetSDF (the canvas's SDF shader and its pipelines) comes with the canvas (REN-7).

    struct TextureBlitShader {
        // Godot's TexBlitShaderRD, tex_blit.glsl's ShaderRD: TexBlitShaderInitialize makes it.
        std::unique_ptr<GeneratedShaderRd> shader;
        ShaderCompiler compiler;

        bool initialized = false;
        Core::Rid defaultShader;
        Core::Rid defaultMaterial;
        Core::Rid defaultShaderVersion;
    } m_TexBlitShader;

    struct TexBlitPushConstant {
        float offset[2];             // 8 - 8
        float size[2];               // 8 - 16
        float modulate[4];           // 16 - 32
        float pad[2];                // 8 - 40
        std::uint32_t convertToSrgb; // 4 - 44
        float time;                  // 4 - 48
        // 128 is the max size of a push constant. We can replace "pad" but we can't add any more.
    };

    // Godot's MaterialStorage::get_singleton(), which TexBlitShaderInitialize gives (no singletons, D89).
    MaterialStorage *m_MaterialStorage = nullptr;
    // Godot's RSG::rasterizer->get_total_time(): the renderer compositor's (step 6) total time, which its owner gives;
    // 0 until then, as the compositor's time starts.
    std::function<double()> m_TotalTime;

    // Godot's FramebufferCacheRD singleton, which the render targets' framebuffers come from.
    FramebufferCacheRd &m_FramebufferCache;

    // Godot's Engine::is_editor_hint(): whether the program is the editor (development builds keep a texture's image
    // for it).
    bool m_EditorHint = false;

    // Godot's Image::FORMAT_MAX: no image format.
    static constexpr Core::ImageFormat kImageFormatMax = Core::ImageFormat(Core::kImageFormatCount);

  public:
    // Godot's _tex_blit_shader_initialize, given the device the blit's ShaderRD compiles with and the material storage
    // (Godot's singleton) it registers the texture blit shader type with and keeps; and _tex_blit_shader_free, which
    // has to be a separate call from the storage's destruction because it frees materials and shaders.
    void TexBlitShaderInitialize(RenderDevice &device, MaterialStorage &materialStorage);
    void TexBlitShaderFree();
    // The renderer compositor's get_total_time (step 6), read by the drawable textures' blit.
    void SetTotalTimeSource(std::function<double()> totalTime) { m_TotalTime = std::move(totalTime); }

    TextureStorage(RenderingDevice &device, FramebufferCacheRd &framebufferCache);
    virtual ~TextureStorage();
    TextureStorage(const TextureStorage &) = delete;
    TextureStorage &operator=(const TextureStorage &) = delete;

    // Godot's texture_rd_get_default, const here: the scene shaders read the defaults through a const storage. The
    // multimesh buffer's slot holds a texture buffer, as in Godot, whose RIDs are untyped.
    TextureId TextureRdGetDefault(DefaultRDTexture texture) const { return m_DefaultRdTextures[texture]; }

    // Godot's Engine::set_editor_hint, for the texture storage.
    void SetEditorHint(bool editorHint) { m_EditorHint = editorHint; }

    bool Free(Core::Rid rid);

    /* Canvas Texture API */

    bool OwnsCanvasTexture(Core::Rid rid) { return m_CanvasTextureOwner.Owns(rid); }

    Core::Rid CanvasTextureAllocate() override;
    void CanvasTextureInitialize(Core::Rid rid) override;
    void CanvasTextureFree(Core::Rid rid) override;

    void CanvasTextureSetChannel(Core::Rid canvasTexture, RSE::CanvasTextureChannel channel,
                                 Core::Rid texture) override;
    void CanvasTextureSetShadingParameters(Core::Rid canvasTexture, const Math::Vec4 &baseColor,
                                           float shininess) override;

    void CanvasTextureSetTextureFilter(Core::Rid item, RSE::CanvasItemTextureFilter filter) override;
    void CanvasTextureSetTextureRepeat(Core::Rid item, RSE::CanvasItemTextureRepeat repeat) override;

    CanvasTextureInfo CanvasTextureGetInfo(Core::Rid texture, RSE::CanvasItemTextureFilter baseFilter,
                                           RSE::CanvasItemTextureRepeat baseRepeat, bool useSrgb, bool textureIsData);
    void CanvasTextureSetInvalidationCallback(Core::Rid canvasTexture, InvalidationCallback callback, void *userdata);

    /* Texture API */

    bool OwnsTexture(Core::Rid rid) const { return m_TextureOwner.Owns(rid); }

    Core::Rid TextureAllocate() override;
    void TextureFree(Core::Rid rid) override;

    void Texture2dInitialize(Core::Rid texture, const Core::Image &image) override;
    void Texture2dLayeredInitialize(Core::Rid texture, std::span<const Core::Image> layers,
                                    RSE::TextureLayeredType layeredType) override;
    void Texture3dInitialize(Core::Rid texture, Core::ImageFormat, int width, int height, int depth, bool mipmaps,
                             std::span<const Core::Image> data) override;
    void TextureExternalInitialize(Core::Rid texture, int width, int height, std::uint64_t externalBuffer) override;
    void TextureProxyInitialize(Core::Rid texture,
                                Core::Rid base) override; // all slices, then all the mipmaps, must be coherent
    void TextureDrawableInitialize(Core::Rid texture, int width, int height, RSE::TextureDrawableFormat format,
                                   const Math::Vec4 &color, bool withMipmaps) override;

    Core::Rid
    TextureCreateFromNativeHandle(RSE::TextureType type, Core::ImageFormat format, std::uint64_t nativeHandle,
                                  int width, int height, int depth, int layers = kOneLayer,
                                  RSE::TextureLayeredType layeredType = RSE::TEXTURE_LAYERED_2D_ARRAY) override;

    void Texture2dUpdate(Core::Rid texture, const Core::Image &image, int layer = kFirstLayer) override;
    void Texture3dUpdate(Core::Rid texture, std::span<const Core::Image> data) override;
    void TextureExternalUpdate(Core::Rid texture, int width, int height, std::uint64_t externalBuffer) override;
    void TextureProxyUpdate(Core::Rid proxy, Core::Rid base) override;

    void TextureDrawableBlitRect(std::span<const Core::Rid> textures, const Math::Rect2i &rect, Core::Rid material,
                                 const Math::Vec4 &modulate, std::span<const Core::Rid> sourceTextures,
                                 int toMipmap) override;

    Core::Image texture2dPlaceholder;
    std::vector<Core::Image> texture2dArrayPlaceholder;
    std::vector<Core::Image> cubemapPlaceholder;
    std::vector<Core::Image> texture3dPlaceholder;

    // these two APIs can be used together or in combination with the others.
    void Texture2dPlaceholderInitialize(Core::Rid texture) override;
    void Texture2dLayeredPlaceholderInitialize(Core::Rid texture, RSE::TextureLayeredType layeredType) override;
    void Texture3dPlaceholderInitialize(Core::Rid texture) override;

    Core::Image Texture2dGet(Core::Rid texture) const override;
    Core::Image Texture2dLayerGet(Core::Rid texture, int layer) const override;
    std::vector<Core::Image> Texture3dGet(Core::Rid texture) const override;

    // texture_drawable_generate_mipmaps comes with the copy effects (checkpoint 5).
    Core::Rid TextureDrawableGetDefaultMaterial() const override;

    void TextureReplace(Core::Rid texture, Core::Rid byTexture) override;
    void TextureReplaceCompatible(Core::Rid texture, Core::Rid byTexture) override;
    void TextureSetSizeOverride(Core::Rid texture, int width, int height) override;

    void TextureSetPath(Core::Rid texture, const std::string &path) override;
    std::string TextureGetPath(Core::Rid texture) const override;

    Core::ImageFormat TextureGetFormat(Core::Rid texture) const override;

    void TextureSetDetect3dCallback(Core::Rid texture, TextureDetectCallback callback, void *userdata) override;
    void TextureSetDetectNormalCallback(Core::Rid texture, TextureDetectCallback callback, void *userdata) override;
    void TextureSetDetectRoughnessCallback(Core::Rid texture, TextureDetectRoughnessCallback callback,
                                           void *userdata) override;

    void TextureDebugUsage(std::vector<TextureInfo> *info) override;

    void TextureSetForceRedrawIfVisible(Core::Rid texture, bool enable) override;

    Math::Vec2 TextureSizeWithProxy(Core::Rid proxy) override;

    void TextureRdInitialize(Core::Rid texture, const TextureId &rdTexture,
                             const RSE::TextureLayeredType layerType = RSE::TEXTURE_LAYERED_2D_ARRAY) override;

    TextureId TextureGetRdTexture(Core::Rid texture, bool srgb = false) const override;
    std::uint64_t TextureGetNativeHandle(Core::Rid texture, bool srgb = false) const override;

    // internal usage
    TextureType TextureGetType(Core::Rid texture) {
        TextureStorage::Texture *tex = m_TextureOwner.GetOrNull(texture);
        if (tex == nullptr) {
            return TYPE_2D;
        }

        return tex->type;
    }

    int TextureGetLayers(Core::Rid texture) {
        TextureStorage::Texture *tex = m_TextureOwner.GetOrNull(texture);
        if (tex == nullptr) {
            return kOneLayer;
        }

        return tex->layers;
    }

    Math::IVec2 Texture2dGetSize(Core::Rid texture) {
        if (texture.IsNull()) {
            return Math::IVec2();
        }
        TextureStorage::Texture *tex = m_TextureOwner.GetOrNull(texture);

        if (!tex) {
            return Math::IVec2();
        }
        return Math::IVec2(tex->width2d, tex->height2d);
    }

    /* AREA LIGHT API */

    TextureId AreaLightAtlasGetTexture() const;

    void AreaLightAtlasMarkDirtyOnTexture(Core::Rid texture);
    void AreaLightAtlasRemoveTexture(Core::Rid texture);

    void TextureAddToAreaLightAtlas(Core::Rid texture) override;
    void TextureRemoveFromAreaLightAtlas(Core::Rid texture) override;

    /* DECAL API */

    TextureId DecalAtlasGetTexture() const;
    TextureId DecalAtlasGetTextureSrgb() const;

    void DecalAtlasMarkDirtyOnTexture(Core::Rid texture);
    void DecalAtlasMarkDrawOnTexture(Core::Rid texture);
    void DecalAtlasRemoveTexture(Core::Rid texture);

    void TextureAddToDecalAtlas(Core::Rid texture, bool panoramaToDp = false) override;
    void TextureRemoveFromDecalAtlas(Core::Rid texture, bool panoramaToDp = false) override;

    /* RENDER TARGET API */

    bool OwnsRenderTarget(Core::Rid rid) const { return m_RenderTargetOwner.Owns(rid); }

    Core::Rid RenderTargetCreate() override;
    void RenderTargetFree(Core::Rid rid) override;

    void RenderTargetSetPosition(Core::Rid renderTarget, int x, int y) override;
    Math::IVec2 RenderTargetGetPosition(Core::Rid renderTarget) const override;
    void RenderTargetSetSize(Core::Rid renderTarget, int width, int height, std::uint32_t viewCount) override;
    Math::IVec2 RenderTargetGetSize(Core::Rid renderTarget) const override;
    void RenderTargetSetTransparent(Core::Rid renderTarget, bool isTransparent) override;
    bool RenderTargetGetTransparent(Core::Rid renderTarget) const override;
    void RenderTargetSetDirectToScreen(Core::Rid renderTarget, bool directToScreen) override;
    bool RenderTargetGetDirectToScreen(Core::Rid renderTarget) const override;
    bool RenderTargetWasUsed(Core::Rid renderTarget) const override;
    void RenderTargetSetAsUnused(Core::Rid renderTarget) override;
    void RenderTargetSetMsaa(Core::Rid renderTarget, RSE::ViewportMSAA msaa) override;
    RSE::ViewportMSAA RenderTargetGetMsaa(Core::Rid renderTarget) const override;
    void RenderTargetSetMsaaNeedsResolve(Core::Rid renderTarget, bool needsResolve) override;
    bool RenderTargetGetMsaaNeedsResolve(Core::Rid renderTarget) const override;
    void RenderTargetDoMsaaResolve(Core::Rid renderTarget) override;
    void RenderTargetSetUseHdr(Core::Rid renderTarget, bool useHdr) override;
    bool RenderTargetIsUsingHdr(Core::Rid renderTarget) const override;
    void RenderTargetSetUseDebanding(Core::Rid renderTarget, bool useDebanding) override;
    bool RenderTargetIsUsingDebanding(Core::Rid renderTarget) const override;

    // Godot's render_target_copy_to_back_buffer, render_target_clear_back_buffer and
    // render_target_gen_back_buffer_mipmaps run the copy effects: they come with them (checkpoint 5). Godot declares
    // render_target_get_back_buffer_uniform_set and defines it nowhere.

    void RenderTargetRequestClear(Core::Rid renderTarget, const Math::Vec4 &clearColor) override;
    bool RenderTargetIsClearRequested(Core::Rid renderTarget) override;
    Math::Vec4 RenderTargetGetClearRequestColor(Core::Rid renderTarget) override;
    void RenderTargetDisableClearRequest(Core::Rid renderTarget) override;
    void RenderTargetDoClearRequest(Core::Rid renderTarget) override;

    void RenderTargetSetSdfSizeAndScale(Core::Rid renderTarget, RSE::ViewportSDFOversize size,
                                        RSE::ViewportSDFScale scale) override;
    TextureId RenderTargetGetSdfTexture(Core::Rid renderTarget);
    // Godot's render_target_get_sdf_framebuffer and render_target_sdf_process run the canvas's SDF shader: they come
    // with the canvas (REN-7).
    Math::Rect2i RenderTargetGetSdfRect(Core::Rid renderTarget) const override;
    void RenderTargetMarkSdfEnabled(Core::Rid renderTarget, bool enabled) override;
    bool RenderTargetIsSdfEnabled(Core::Rid renderTarget) const;

    void RenderTargetSetVrsMode(Core::Rid renderTarget, RSE::ViewportVRSMode mode) override;
    RSE::ViewportVRSMode RenderTargetGetVrsMode(Core::Rid renderTarget) const override;
    void RenderTargetSetVrsUpdateMode(Core::Rid renderTarget, RSE::ViewportVRSUpdateMode mode) override;
    RSE::ViewportVRSUpdateMode RenderTargetGetVrsUpdateMode(Core::Rid renderTarget) const override;
    void RenderTargetSetVrsTexture(Core::Rid renderTarget, Core::Rid texture) override;
    Core::Rid RenderTargetGetVrsTexture(Core::Rid renderTarget) const override;

    void RenderTargetSetOverride(Core::Rid renderTarget, TextureId colorTexture, TextureId depthTexture,
                                 TextureId velocityTexture, TextureId velocityDepthTexture) override;
    TextureId RenderTargetGetOverrideColor(Core::Rid renderTarget) const override;
    TextureId RenderTargetGetOverrideDepth(Core::Rid renderTarget) const override;
    TextureId RenderTargetGetOverrideDepthSlice(Core::Rid renderTarget, const std::uint32_t layer) const;
    TextureId RenderTargetGetOverrideVelocity(Core::Rid renderTarget) const override;
    TextureId RenderTargetGetOverrideVelocitySlice(Core::Rid renderTarget, const std::uint32_t layer) const;
    TextureId RenderTargetGetOverrideVelocityDepth(Core::Rid renderTarget) const override;

    void RenderTargetSetRenderRegion(Core::Rid renderTarget, const Math::Rect2i &renderRegion) override;
    Math::Rect2i RenderTargetGetRenderRegion(Core::Rid renderTarget) const override;

    void RenderTargetSetSubsampledEnabled(Core::Rid renderTarget, bool enabled) override;
    bool RenderTargetIsSubsampledEnabled(Core::Rid renderTarget) const override;

    void RenderTargetSetSubsampledAllowed(Core::Rid renderTarget, bool allowed) override;
    bool RenderTargetIsSubsampledAllowed(Core::Rid renderTarget) const override;

    Core::Rid RenderTargetGetTexture(Core::Rid renderTarget) override;

    void RenderTargetSetVelocityTargetSize([[maybe_unused]] Core::Rid renderTarget,
                                           [[maybe_unused]] const Math::IVec2 &targetSize) override {}
    Math::IVec2 RenderTargetGetVelocityTargetSize([[maybe_unused]] Core::Rid renderTarget) const override {
        return Math::IVec2(0, 0);
    }

    FramebufferId RenderTargetGetRdFramebuffer(Core::Rid renderTarget);
    TextureId RenderTargetGetRdTexture(Core::Rid renderTarget);
    TextureId RenderTargetGetRdTextureSlice(Core::Rid renderTarget, std::uint32_t layer);
    TextureId RenderTargetGetRdTextureMsaa(Core::Rid renderTarget);
    TextureId RenderTargetGetRdBackbuffer(Core::Rid renderTarget);
    FramebufferId RenderTargetGetRdBackbufferFramebuffer(Core::Rid renderTarget);

    UniformSetId RenderTargetGetFramebufferUniformSet(Core::Rid renderTarget);
    UniformSetId RenderTargetGetBackbufferUniformSet(Core::Rid renderTarget);

    void RenderTargetSetFramebufferUniformSet(Core::Rid renderTarget, UniformSetId uniformSet);
    void RenderTargetSetBackbufferUniformSet(Core::Rid renderTarget, UniformSetId uniformSet);

    static DataFormat RenderTargetGetColorFormat(bool useHdr, bool srgb);
    static std::uint32_t RenderTargetGetColorUsageBits(bool msaa);
    // Godot's static reads the device's singleton: here it is given the device.
    static RSE::ViewportMSAA RenderTargetGetNearestSupportedMsaa(RenderingDevice &device, RSE::ViewportMSAA msaa,
                                                                 bool useHdr);

    void Texture2dAttachStreamingState(Core::Rid texture, Core::Rid streamingState) override;
};

} // namespace Runic::Renderer::Detail
