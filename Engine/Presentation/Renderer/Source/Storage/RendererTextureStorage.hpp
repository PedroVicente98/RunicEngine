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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/texture_storage.h, servers/rendering/rendering_server_types.h; rewritten in Runic types.

// Godot's RendererTextureStorage, the interface the texture storage implements (TextureStorage.hpp), with the texture
// types of Godot's rendering_server_types (a file not taken whole: its logic comes with the technique that needs it).
// Godot's file is shared by REN-6's parts (D97): checkpoint 1's step 5, part 3 brings the default clear color, the
// canvas textures, the textures, the atlases' texture lists and the streaming state; part 5 the drawable textures'
// blit and default material, with the material storage; their mipmaps come with the copy effects (checkpoint 5), the
// decals with checkpoint 6; part 4 brings the render targets. Godot's Ref<Image> is a Core::Image (D96), its
// Vector<Ref<Image>> a span of them, its String a std::string, its Color a Math::Vec4, its Size2 a Math::Vec2, its
// Size2i and Point2i a Math::IVec2, its Rect2i a Math::Rect2i, and a device texture's RID a TextureId. Contract:
// ARCHITECTURE.md.

#include "Image.hpp"
#include "Math.hpp"
#include "Rect2i.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

/* TEXTURE API (Godot's RenderingServerTypes) */

typedef void (*TextureDetectCallback)(void *);
typedef void (*TextureDetectRoughnessCallback)(void *, const std::string &, RSE::TextureDetectRoughnessChannel);

struct TextureInfo {
    Core::Rid texture;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t depth;
    Core::ImageFormat format;
    std::int64_t bytes;
    std::string path;
    RSE::TextureType type;
};

class RendererTextureStorage {
  private:
    Math::Vec4 m_DefaultClearColor{0.0f, 0.0f, 0.0f, 1.0f}; // Godot's Color(): opaque black

  public:
    void SetDefaultClearColor(const Math::Vec4 &color) { m_DefaultClearColor = color; }

    Math::Vec4 GetDefaultClearColor() const { return m_DefaultClearColor; }

    /* Canvas Texture API */

    virtual Core::Rid CanvasTextureAllocate() = 0;
    virtual void CanvasTextureInitialize(Core::Rid rid) = 0;
    virtual void CanvasTextureFree(Core::Rid rid) = 0;

    virtual void CanvasTextureSetChannel(Core::Rid canvasTexture, RSE::CanvasTextureChannel channel,
                                         Core::Rid texture) = 0;
    virtual void CanvasTextureSetShadingParameters(Core::Rid canvasTexture, const Math::Vec4 &baseColor,
                                                   float shininess) = 0;

    virtual void CanvasTextureSetTextureFilter(Core::Rid item, RSE::CanvasItemTextureFilter filter) = 0;
    virtual void CanvasTextureSetTextureRepeat(Core::Rid item, RSE::CanvasItemTextureRepeat repeat) = 0;

    /* Texture API */

    virtual ~RendererTextureStorage() {}

    virtual Core::Rid TextureAllocate() = 0;
    virtual void TextureFree(Core::Rid rid) = 0;

    virtual void Texture2dInitialize(Core::Rid texture, const Core::Image &image) = 0;
    virtual void Texture2dLayeredInitialize(Core::Rid texture, std::span<const Core::Image> layers,
                                            RSE::TextureLayeredType layeredType) = 0;
    virtual void Texture3dInitialize(Core::Rid texture, Core::ImageFormat, int width, int height, int depth,
                                     bool mipmaps, std::span<const Core::Image> data) = 0;
    virtual void TextureExternalInitialize(Core::Rid texture, int width, int height, std::uint64_t externalBuffer) = 0;
    virtual void TextureProxyInitialize(Core::Rid texture,
                                        Core::Rid base) = 0; // all slices, then all the mipmaps, must be coherent
    virtual void TextureDrawableInitialize(Core::Rid texture, int width, int height, RSE::TextureDrawableFormat format,
                                           const Math::Vec4 &color, bool withMipmaps) = 0;

    virtual Core::Rid
    TextureCreateFromNativeHandle(RSE::TextureType type, Core::ImageFormat format, std::uint64_t nativeHandle,
                                  int width, int height, int depth, int layers = kOneLayer,
                                  RSE::TextureLayeredType layeredType = RSE::TEXTURE_LAYERED_2D_ARRAY) = 0;

    virtual void Texture2dUpdate(Core::Rid texture, const Core::Image &image, int layer = kFirstLayer) = 0;
    virtual void Texture3dUpdate(Core::Rid texture, std::span<const Core::Image> data) = 0;
    virtual void TextureExternalUpdate(Core::Rid proxy, int width, int height, std::uint64_t externalBuffer) = 0;
    virtual void TextureProxyUpdate(Core::Rid proxy, Core::Rid base) = 0;

    virtual void TextureDrawableBlitRect(std::span<const Core::Rid> textures, const Math::Rect2i &rect,
                                         Core::Rid material, const Math::Vec4 &modulate,
                                         std::span<const Core::Rid> sourceTextures, int toMipmap) = 0;

    // these two APIs can be used together or in combination with the others.
    virtual void Texture2dPlaceholderInitialize(Core::Rid texture) = 0;
    virtual void Texture2dLayeredPlaceholderInitialize(Core::Rid texture, RSE::TextureLayeredType layeredType) = 0;
    virtual void Texture3dPlaceholderInitialize(Core::Rid texture) = 0;

    virtual Core::Image Texture2dGet(Core::Rid texture) const = 0;
    virtual Core::Image Texture2dLayerGet(Core::Rid texture, int layer) const = 0;
    virtual std::vector<Core::Image> Texture3dGet(Core::Rid texture) const = 0;

    // texture_drawable_generate_mipmaps comes with the copy effects (checkpoint 5).
    virtual Core::Rid TextureDrawableGetDefaultMaterial() const = 0;

    virtual void TextureReplace(Core::Rid texture, Core::Rid byTexture) = 0;
    virtual void TextureReplaceCompatible(Core::Rid texture, Core::Rid byTexture) = 0;
    virtual void TextureSetSizeOverride(Core::Rid texture, int width, int height) = 0;

    virtual void TextureSetPath(Core::Rid texture, const std::string &path) = 0;
    virtual std::string TextureGetPath(Core::Rid texture) const = 0;

    virtual Core::ImageFormat TextureGetFormat(Core::Rid texture) const = 0;

    virtual void TextureSetDetect3dCallback(Core::Rid texture, TextureDetectCallback callback, void *userdata) = 0;
    virtual void TextureSetDetectNormalCallback(Core::Rid texture, TextureDetectCallback callback, void *userdata) = 0;
    virtual void TextureSetDetectRoughnessCallback(Core::Rid texture, TextureDetectRoughnessCallback callback,
                                                   void *userdata) = 0;

    virtual void TextureDebugUsage(std::vector<TextureInfo> *info) = 0;

    virtual void TextureSetForceRedrawIfVisible(Core::Rid texture, bool enable) = 0;

    virtual Math::Vec2 TextureSizeWithProxy(Core::Rid proxy) = 0;

    virtual void TextureRdInitialize(Core::Rid texture, const TextureId &rdTexture,
                                     const RSE::TextureLayeredType layerType = RSE::TEXTURE_LAYERED_2D_ARRAY) = 0;
    virtual TextureId TextureGetRdTexture(Core::Rid texture, bool srgb = false) const = 0;
    virtual std::uint64_t TextureGetNativeHandle(Core::Rid texture, bool srgb = false) const = 0;

    /* AREA LIGHT ATLAS API */
    virtual void TextureAddToAreaLightAtlas(Core::Rid texture) = 0;
    virtual void TextureRemoveFromAreaLightAtlas(Core::Rid texture) = 0;

    /* Decal API */
    virtual void TextureAddToDecalAtlas(Core::Rid texture, bool panoramaToDp = false) = 0;
    virtual void TextureRemoveFromDecalAtlas(Core::Rid texture, bool panoramaToDp = false) = 0;

    /* RENDER TARGET */

    virtual Core::Rid RenderTargetCreate() = 0;
    virtual void RenderTargetFree(Core::Rid rid) = 0;

    virtual void RenderTargetSetPosition(Core::Rid renderTarget, int x,
                                         int y) = 0; // Q change input to const Point2i &p_position ?
    virtual Math::IVec2 RenderTargetGetPosition(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetSize(Core::Rid renderTarget, int width, int height,
                                     std::uint32_t viewCount) = 0; // Q change input to const Size2i &p_size ?
    virtual Math::IVec2 RenderTargetGetSize(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetTransparent(Core::Rid renderTarget, bool isTransparent) = 0;
    virtual bool RenderTargetGetTransparent(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetDirectToScreen(Core::Rid renderTarget, bool directToScreen) = 0;
    virtual bool RenderTargetGetDirectToScreen(Core::Rid renderTarget) const = 0;
    virtual bool RenderTargetWasUsed(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetAsUnused(Core::Rid renderTarget) = 0;
    virtual void RenderTargetSetMsaa(Core::Rid renderTarget, RSE::ViewportMSAA msaa) = 0;
    virtual RSE::ViewportMSAA RenderTargetGetMsaa(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetMsaaNeedsResolve(Core::Rid renderTarget, bool needsResolve) = 0;
    virtual bool RenderTargetGetMsaaNeedsResolve(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetDoMsaaResolve(Core::Rid renderTarget) = 0;
    virtual void RenderTargetSetUseHdr(Core::Rid renderTarget, bool useHdr) = 0;
    virtual bool RenderTargetIsUsingHdr(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetUseDebanding(Core::Rid renderTarget, bool useDebanding) = 0;
    virtual bool RenderTargetIsUsingDebanding(Core::Rid renderTarget) const = 0;

    virtual void RenderTargetRequestClear(Core::Rid renderTarget, const Math::Vec4 &clearColor) = 0;
    virtual bool RenderTargetIsClearRequested(Core::Rid renderTarget) = 0;
    virtual Math::Vec4 RenderTargetGetClearRequestColor(Core::Rid renderTarget) = 0;
    virtual void RenderTargetDisableClearRequest(Core::Rid renderTarget) = 0;
    virtual void RenderTargetDoClearRequest(Core::Rid renderTarget) = 0;

    virtual void RenderTargetSetSdfSizeAndScale(Core::Rid renderTarget, RSE::ViewportSDFOversize size,
                                                RSE::ViewportSDFScale scale) = 0;
    virtual Math::Rect2i RenderTargetGetSdfRect(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetMarkSdfEnabled(Core::Rid renderTarget, bool enabled) = 0;

    virtual void RenderTargetSetVrsMode(Core::Rid renderTarget, RSE::ViewportVRSMode mode) = 0;
    virtual RSE::ViewportVRSMode RenderTargetGetVrsMode(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetVrsUpdateMode(Core::Rid renderTarget, RSE::ViewportVRSUpdateMode mode) = 0;
    virtual RSE::ViewportVRSUpdateMode RenderTargetGetVrsUpdateMode(Core::Rid renderTarget) const = 0;
    virtual void RenderTargetSetVrsTexture(Core::Rid renderTarget, Core::Rid texture) = 0;
    virtual Core::Rid RenderTargetGetVrsTexture(Core::Rid renderTarget) const = 0;

    // override color, depth and velocity buffers (depth and velocity only for 3D)
    virtual void RenderTargetSetOverride(Core::Rid renderTarget, TextureId colorTexture, TextureId depthTexture,
                                         TextureId velocityTexture, TextureId velocityDepthTexture) = 0;
    virtual TextureId RenderTargetGetOverrideColor(Core::Rid renderTarget) const = 0;
    virtual TextureId RenderTargetGetOverrideDepth(Core::Rid renderTarget) const = 0;
    virtual TextureId RenderTargetGetOverrideVelocity(Core::Rid renderTarget) const = 0;
    virtual TextureId RenderTargetGetOverrideVelocityDepth(Core::Rid renderTarget) const = 0;

    virtual void RenderTargetSetRenderRegion(Core::Rid renderTarget, const Math::Rect2i &renderRegion) = 0;
    virtual Math::Rect2i RenderTargetGetRenderRegion(Core::Rid renderTarget) const = 0;

    virtual void RenderTargetSetSubsampledEnabled(Core::Rid renderTarget, bool enabled) = 0;
    virtual bool RenderTargetIsSubsampledEnabled(Core::Rid renderTarget) const = 0;

    virtual void RenderTargetSetSubsampledAllowed(Core::Rid renderTarget, bool allowed) = 0;
    virtual bool RenderTargetIsSubsampledAllowed(Core::Rid renderTarget) const = 0;

    // get textures
    virtual Core::Rid RenderTargetGetTexture(Core::Rid renderTarget) = 0;

    // Motion vectors
    virtual void RenderTargetSetVelocityTargetSize(Core::Rid renderTarget, const Math::IVec2 &targetSize) = 0;
    virtual Math::IVec2 RenderTargetGetVelocityTargetSize(Core::Rid renderTarget) const = 0;

    // Texture Streaming
    virtual void Texture2dAttachStreamingState(Core::Rid texture, Core::Rid streamingState) = 0;

  protected:
    // Godot's defaults: a texture of one layer, updated at its first.
    static constexpr int kOneLayer = 1;
    static constexpr int kFirstLayer = 0;
};

} // namespace Runic::Renderer::Detail
