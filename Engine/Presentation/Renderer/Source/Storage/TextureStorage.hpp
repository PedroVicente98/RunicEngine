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
// proxies, drawables, textures over the device's own) with Godot's table of image formats to device formats, and the
// atlases' texture lists. Godot's file is shared by REN-6's parts (D97): checkpoint 1's step 5, part 3 brings the
// above; the render targets and their SDF come with part 4 (until then Phase A's render targets stay here, under "Phase
// A"), the canvas texture info, the texture blit shader and the drawable textures' blit and default material with the
// material storage (part 5), the drawable textures' mipmaps with the copy effects (checkpoint 5), the area light
// atlas's update with the lights (checkpoint 3), the decals, their atlas's update and their data with checkpoint 6.
// Godot's singleton becomes a storage the renderer context holds (no singletons): it is given the device. Godot's
// Ref<Image> is a Core::Image (D96), its HashMap and HashSet std::unordered_map and std::unordered_set, its Size2i a
// Math::IVec2, its Rect2 a Math::Rect, its TOOLS_ENABLED code is in development builds (D84), and
// Engine::is_editor_hint() is the storage's editor hint, which the editor sets. Contract: ARCHITECTURE.md.

#include "Device/RenderingDevice.hpp"
#include "Image.hpp"
#include "Rect.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "SceneTypes.hpp"
#include "Storage/HandlePool.hpp"
#include "Storage/RendererTextureStorage.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class LightStorage;
class MaterialStorage;

class TextureStorage : public RendererTextureStorage {
  public:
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

        // Godot's RenderTarget *render_target: Phase A's render targets have no texture of the storage yet (part 4).
        void *renderTarget = nullptr;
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

    // Godot's Engine::is_editor_hint(): whether the program is the editor (development builds keep a texture's image
    // for it).
    bool m_EditorHint = false;

    // Godot's Image::FORMAT_MAX: no image format.
    static constexpr Core::ImageFormat kImageFormatMax = Core::ImageFormat(Core::kImageFormatCount);

  public:
    explicit TextureStorage(RenderingDevice &device);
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

    void Texture2dAttachStreamingState(Core::Rid texture, Core::Rid streamingState) override;

    // ---- Phase A ---------------------------------------------------------------------------------
    // Phase A's render targets: the color texture the scene's tonemapper writes and its framebuffer, until part 4
    // brings Godot's (render_target_create and the rest).
    struct RenderTarget {
        Extent size;
        TextureId color; // R8G8B8A8 UNORM, sRGB-encoded values
        FramebufferId framebuffer;
    };

    RenderTargetId CreateRenderTarget(Extent size);
    const RenderTarget *GetRenderTarget(RenderTargetId id) const { return m_RenderTargets.Get(id.value); }
    void Free(RenderTargetId id);

  private:
    HandlePool<RenderTarget> m_RenderTargets;
};

} // namespace Runic::Renderer::Detail
