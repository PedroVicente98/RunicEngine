#pragma once

/**************************************************************************/
/*  render_scene_buffers_rd.h                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h; rewritten in Runic types.

// Godot's RenderSceneBuffersRD: a viewport's render buffers. Its named textures (by context and name, with lazy slices
// and views) hold the 3D color and depth, their MSAA, upscaled, subsampled, velocity and blur textures and the textures
// the renderer's effects make; its custom data holds the renderer's and the effects' own (RenderBufferCustomDataRd);
// its samplers carry the mipmap bias that fits its antialiasing. A storage over the device, the texture storage (the
// render target's HDR, VRS mode and overrides) and the material storage (the samplers), which Godot reads as
// singletons (D109); Godot's static functions that read the device are given it. Godot's StringName is a std::string,
// its HashMap a std::unordered_map with the insertion order Godot's iterates in kept where it shows (freeing the
// textures, configuring and freeing the custom data), its Ref a std::shared_ptr, its Size2i a Math::IVec2. The VRS
// texture comes with the VRS effect (checkpoint 5), named in place; MetalFX (METAL_ENABLED) is Apple's, not taken with
// Godot's Metal driver; the ClassDB bindings, their RD types (rendering_device_binds) and
// render_scene_buffers_rd.compat.inc are not taken, and the functions Godot binds for extensions are public here.
// Contract: ARCHITECTURE.md.

#include "Assert.hpp"
#include "Device/RenderingDevice.hpp"
#include "Math.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/RenderBufferCustomDataRd.hpp"
#include "Storage/RenderSceneBuffers.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

class TextureStorage;

inline constexpr const char *kRbScopeBuffers = "render_buffers";
inline constexpr const char *kRbScopeVrs = "VRS";

inline constexpr const char *kRbTexture = "texture";
inline constexpr const char *kRbTexColor = "color";
inline constexpr const char *kRbTexColorMsaa = "color_msaa";
inline constexpr const char *kRbTexColorUpscaled = "color_upscaled";
inline constexpr const char *kRbTexColorSubsampled = "color_subsampled";
inline constexpr const char *kRbTexColorMsaaSubsampled = "color_msaa_subsampled";
inline constexpr const char *kRbTexDepth = "depth";
inline constexpr const char *kRbTexDepthMsaa = "depth_msaa";
inline constexpr const char *kRbTexDepthSubsampled = "depth_subsampled";
inline constexpr const char *kRbTexDepthMsaaSubsampled = "depth_msaa_subsampled";
inline constexpr const char *kRbTexVelocity = "velocity";
inline constexpr const char *kRbTexVelocityMsaa = "velocity_msaa";

inline constexpr const char *kRbTexBlur0 = "blur_0";
inline constexpr const char *kRbTexBlur1 = "blur_1";

inline constexpr const char *kRbTexBackColor = "back_color";
inline constexpr const char *kRbTexBackDepth = "back_depth";

class RenderSceneBuffersRd : public RenderSceneBuffers {
  public:
    // What the texture functions' default arguments mean: a slice's first layer and mipmap, one layer, one mipmap.
    static constexpr std::uint32_t kFirstLayer = 0;
    static constexpr std::uint32_t kBaseMipmap = 0;
    static constexpr std::uint32_t kOneLayer = 1;
    static constexpr std::uint32_t kOneMipmap = 1;
    static constexpr std::size_t kWeightBufferCount = 4; // 2 full size, 2 half size

  private:
    RenderingDevice &m_Device;
    TextureStorage &m_TextureStorage;
    MaterialStorage &m_MaterialStorage;

    bool m_CanBeStorage = true;
    bool m_ForceHdr = false;
    std::uint32_t m_MaxClusterElements = 512;
    DataFormat m_PreferredDataFormat = DataFormat::Undefined; // Godot's DATA_FORMAT_MAX
    // Godot's RendererRD::VRS *vrs, set by the scene renderer when the device has VRS: with the effect, checkpoint 5.
    std::uint64_t m_AutoExposureVersion = 1;
    RSE::ViewportVRSMode m_VrsMode = RSE::VIEWPORT_VRS_DISABLED;

    // Our render target represents our final destination that we display on screen.
    Core::Rid m_RenderTarget;
    Math::IVec2 m_TargetSize = Math::IVec2(0, 0);
    std::uint32_t m_ViewCount = 1;

    // The internal size of the textures we render 3D to in case we render at a lower resolution and upscale
    Math::IVec2 m_InternalSize = Math::IVec2(0, 0);
    RSE::ViewportScaling3DMode m_Scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_OFF;
    float m_FsrSharpness = 0.2f;
    float m_TextureMipmapBias = 0.0f;
    RSE::ViewportAnisotropicFiltering m_AnisotropicFilteringLevel = RSE::VIEWPORT_ANISOTROPY_4X;

    // MetalFX's spatial context (METAL_ENABLED): not taken.

    // Aliasing settings
    RSE::ViewportMSAA m_Msaa3d = RSE::VIEWPORT_MSAA_DISABLED;
    RSE::ViewportScreenSpaceAA m_ScreenSpaceAa = RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED;
    bool m_UseTaa = false;
    bool m_UseDebanding = false;
    TextureSamples m_TextureSamples = TextureSamples::Samples1;

    // Named Textures

    struct NtKey {
        std::string context;
        std::string bufferName;

        bool operator==(const NtKey &val) const { return (context == val.context) && (bufferName == val.bufferName); }

        NtKey() = default;
        NtKey(const std::string &contextName, const std::string &textureName)
            : context(contextName), bufferName(textureName) {}
    };
    struct NtKeyHash {
        std::size_t operator()(const NtKey &val) const;
    };

    struct NtSliceKey {
        std::uint32_t layer = 0;
        std::uint32_t layers = 0;
        std::uint32_t mipmap = 0;
        std::uint32_t mipmaps = 0;
        TextureView textureView;
        TextureSliceType sliceType = TextureSliceType::Slice2D;

        bool operator==(const NtSliceKey &val) const {
            return (layer == val.layer) && (layers == val.layers) && (mipmap == val.mipmap) &&
                   (mipmaps == val.mipmaps) && (textureView == val.textureView) && (sliceType == val.sliceType);
        }

        NtSliceKey() = default;
        NtSliceKey(std::uint32_t sliceLayer, std::uint32_t sliceLayers, std::uint32_t sliceMipmap,
                   std::uint32_t sliceMipmaps, TextureView view, TextureSliceType type)
            : layer(sliceLayer), layers(sliceLayers), mipmap(sliceMipmap), mipmaps(sliceMipmaps), textureView(view),
              sliceType(type) {}
    };
    struct NtSliceKeyHash {
        std::size_t operator()(const NtSliceKey &val) const;
    };

    struct NamedTexture {
        // Cache the data used to create our texture
        TextureFormat format;
        bool isUnique = false; // If marked as unique, we return it into our pool

        // Our texture objects, slices are lazy (i.e. only created when requested).
        TextureId texture;
        mutable std::unordered_map<NtSliceKey, TextureId, NtSliceKeyHash> slices;
        std::vector<Math::IVec2> sizes;
    };

    mutable std::unordered_map<NtKey, NamedTexture, NtKeyHash> m_NamedTextures;
    std::vector<NtKey> m_NamedTextureOrder; // the order Godot's HashMap iterates in: the order they were added
    // Godot's named_textures[key], which adds a missing key.
    NamedTexture &NamedTextureFor(const NtKey &key);
    void UpdateSizes(NamedTexture &namedTexture);
    void FreeNamedTexture(NamedTexture &namedTexture);

    // Data buffers
    mutable std::unordered_map<std::string, std::shared_ptr<RenderBufferCustomDataRd>> m_DataBuffers;
    std::vector<std::string> m_DataBufferOrder; // the order Godot's HashMap iterates in: the order they were added

    // Samplers.
    MaterialStorage::Samplers m_Samplers;

    void UpdateSamplers();

  public:
    RenderSceneBuffersRd(RenderingDevice &device, TextureStorage &textureStorage, MaterialStorage &materialStorage);
    ~RenderSceneBuffersRd() override;

    // info from our renderer
    void SetCanBeStorage(const bool canBeStorage) { m_CanBeStorage = canBeStorage; }
    bool GetCanBeStorage() const { return m_CanBeStorage; }
    void SetMaxClusterElements(const std::uint32_t maxElements) { m_MaxClusterElements = maxElements; }
    std::uint32_t GetMaxClusterElements() { return m_MaxClusterElements; }
    void SetPreferredDataFormat(const DataFormat preferredDataFormat) { m_PreferredDataFormat = preferredDataFormat; }
    DataFormat GetPreferredDataFormat() const { return m_PreferredDataFormat; }
    DataFormat GetBaseDataFormat() const { return m_ForceHdr ? DataFormat::R16G16B16A16Sfloat : m_PreferredDataFormat; }
    float GetLuminanceMultiplier() const;
    // set_vrs: with the VRS effect, checkpoint 5.
    RSE::ViewportVRSMode GetVrsMode() { return m_VrsMode; }

    void Cleanup();
    void Configure(const RenderSceneBuffersConfiguration *config) override;
    void ConfigureForReflections(const Math::IVec2 reflectionSize);
    void SetFsrSharpness(float fsrSharpness) override;
    void SetTextureMipmapBias(float textureMipmapBias) override;
    void SetAnisotropicFilteringLevel(RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel) override;
    void SetUseDebanding(bool useDebanding) override;

    // ensure_mfx and get_mfx_spatial_context (METAL_ENABLED): not taken.

    // Named Textures

    bool HasTexture(const std::string &context, const std::string &textureName) const;
    TextureId CreateTexture(const std::string &context, const std::string &textureName, const DataFormat dataFormat,
                            const std::uint32_t usageBits,
                            const TextureSamples textureSamples = TextureSamples::Samples1,
                            const Math::IVec2 textureSize = Math::IVec2(0, 0), const std::uint32_t textureLayers = 0,
                            const std::uint32_t textureMipmaps = 1, bool unique = true, bool discardable = false);
    TextureId CreateTextureFromFormat(const std::string &context, const std::string &textureName,
                                      const TextureFormat &textureFormat, TextureView view = TextureView(),
                                      bool unique = true);
    TextureId CreateTextureView(const std::string &context, const std::string &textureName, const std::string &viewName,
                                TextureView view = TextureView());
    TextureId GetTexture(const std::string &context, const std::string &textureName) const;
    const TextureFormat GetTextureFormat(const std::string &context, const std::string &textureName) const;
    TextureId GetTextureSlice(const std::string &context, const std::string &textureName, const std::uint32_t layer,
                              const std::uint32_t mipmap, const std::uint32_t layers = 1,
                              const std::uint32_t mipmaps = 1);
    TextureId GetTextureSliceView(const std::string &context, const std::string &textureName, const std::uint32_t layer,
                                  const std::uint32_t mipmap, const std::uint32_t layers = 1,
                                  const std::uint32_t mipmaps = 1, TextureView view = TextureView());
    Math::IVec2 GetTextureSliceSize(const std::string &context, const std::string &textureName,
                                    const std::uint32_t mipmap);

    void ClearContext(const std::string &context);

    // Allocate shared buffers
    void AllocateBlurTextures();

    // Custom data
    bool HasCustomData(const std::string &name);
    void SetCustomData(const std::string &name, std::shared_ptr<RenderBufferCustomDataRd> data);
    std::shared_ptr<RenderBufferCustomDataRd> GetCustomData(const std::string &name) const;

    // Getters

    Core::Rid GetRenderTarget() const { return m_RenderTarget; }
    std::uint32_t GetViewCount() const { return m_ViewCount; }
    Math::IVec2 GetInternalSize() const { return m_InternalSize; }
    Math::IVec2 GetTargetSize() const { return m_TargetSize; }
    RSE::ViewportScaling3DMode GetScaling3dMode() const { return m_Scaling3dMode; }
    float GetFsrSharpness() const { return m_FsrSharpness; }
    RSE::ViewportMSAA GetMsaa3d() const { return m_Msaa3d; }
    TextureSamples GetTextureSamples() const { return m_TextureSamples; }
    RSE::ViewportScreenSpaceAA GetScreenSpaceAa() const { return m_ScreenSpaceAa; }
    bool GetUseTaa() const { return m_UseTaa; }
    bool GetUseDebanding() const { return m_UseDebanding; }

    std::uint64_t GetAutoExposureVersion() const { return m_AutoExposureVersion; }
    void SetAutoExposureVersion(const std::uint64_t autoExposureVersion) {
        m_AutoExposureVersion = autoExposureVersion;
    }

    // For our internal textures we provide some easy access methods.

    bool HasInternalTexture() const { return HasTexture(kRbScopeBuffers, kRbTexColor); }
    TextureId GetInternalTexture() const { return GetTexture(kRbScopeBuffers, kRbTexColor); }
    TextureId GetInternalTexture(const std::uint32_t layer) {
        return GetTextureSlice(kRbScopeBuffers, kRbTexColor, layer, kBaseMipmap);
    }
    TextureId GetInternalTextureReactive(const std::uint32_t layer) {
        TextureView alphaOnlyView;
        alphaOnlyView.swizzleR = TextureSwizzle::A;
        alphaOnlyView.swizzleG = TextureSwizzle::A;
        alphaOnlyView.swizzleB = TextureSwizzle::A;
        alphaOnlyView.swizzleA = TextureSwizzle::A;
        return GetTextureSliceView(kRbScopeBuffers, kRbTexColor, layer, kBaseMipmap, kOneLayer, kOneMipmap,
                                   alphaOnlyView);
    }
    TextureId GetColorMsaa() const { return GetTexture(kRbScopeBuffers, kRbTexColorMsaa); }
    TextureId GetColorMsaa(std::uint32_t layer) {
        return GetTextureSlice(kRbScopeBuffers, kRbTexColorMsaa, layer, kBaseMipmap);
    }

    bool HasDepthTexture();
    TextureId GetDepthTexture();
    TextureId GetDepthTexture(const std::uint32_t layer);

    TextureId GetDepthMsaa() const { return GetTexture(kRbScopeBuffers, kRbTexDepthMsaa); }
    TextureId GetDepthMsaa(std::uint32_t layer) {
        return GetTextureSlice(kRbScopeBuffers, kRbTexDepthMsaa, layer, kBaseMipmap);
    }

    TextureId GetColorSubsampled();
    TextureId GetColorMsaaSubsampled();
    TextureId GetDepthSubsampled();
    TextureId GetDepthMsaaSubsampled();

    // back buffer (color)
    TextureId GetBackBufferTexture() const {
        // Prefer returning the dedicated backbuffer color texture if it was created. Return the reused blur texture
        // otherwise.
        if (HasTexture(kRbScopeBuffers, kRbTexBackColor)) {
            return GetTexture(kRbScopeBuffers, kRbTexBackColor);
        } else if (HasTexture(kRbScopeBuffers, kRbTexBlur0)) {
            return GetTexture(kRbScopeBuffers, kRbTexBlur0);
        } else {
            return TextureId();
        }
    }

    // Upscaled.
    void EnsureUpscaled();

    bool HasUpscaledTexture() const { return HasTexture(kRbScopeBuffers, kRbTexColorUpscaled); }
    TextureId GetUpscaledTexture() const { return GetTexture(kRbScopeBuffers, kRbTexColorUpscaled); }
    TextureId GetUpscaledTexture(const std::uint32_t layer) {
        return GetTextureSlice(kRbScopeBuffers, kRbTexColorUpscaled, layer, kBaseMipmap);
    }

    // Velocity, currently only used by TAA (Clustered) but we'll be using this in other places soon too.

    void EnsureVelocity();
    bool HasVelocityBuffer(bool hasMsaa);
    TextureId GetVelocityBuffer(bool getMsaa);
    TextureId GetVelocityBuffer(bool getMsaa, std::uint32_t layer);

    TextureId GetVelocityDepthBuffer();

    // Samplers adjusted with the mipmap bias that is best fit for the configuration of these render buffers.

    MaterialStorage::Samplers GetSamplers() const { return m_Samplers; }

    static TextureSamples MsaaToSamples(RSE::ViewportMSAA msaa) {
        switch (msaa) {
        case RSE::VIEWPORT_MSAA_DISABLED:
            return TextureSamples::Samples1;
        case RSE::VIEWPORT_MSAA_2X:
            return TextureSamples::Samples2;
        case RSE::VIEWPORT_MSAA_4X:
            return TextureSamples::Samples4;
        case RSE::VIEWPORT_MSAA_8X:
            return TextureSamples::Samples8;
        default:
            RUNIC_ASSERT(false && "Unknown MSAA option.");
            return TextureSamples::Samples1;
        }
    }

    static RSE::ViewportMSAA SamplesToMsaa(TextureSamples samples) {
        switch (samples) {
        case TextureSamples::Samples1:
            return RSE::VIEWPORT_MSAA_DISABLED;
        case TextureSamples::Samples2:
            return RSE::VIEWPORT_MSAA_2X;
        case TextureSamples::Samples4:
            return RSE::VIEWPORT_MSAA_4X;
        case TextureSamples::Samples8:
            return RSE::VIEWPORT_MSAA_8X;
        default:
            RUNIC_ASSERT(false && "Unknown sample count.");
            return RSE::VIEWPORT_MSAA_DISABLED;
        }
    }

    static std::uint32_t GetColorUsageBits(bool resolve, bool msaa, bool storage);
    static DataFormat GetDepthFormat(RenderingDevice &device, bool resolve, bool msaa, bool storage);
    static RSE::ViewportMSAA GetNearestSupportedMsaa(RenderingDevice &device, RSE::ViewportMSAA msaa, DataFormat format,
                                                     std::uint32_t usageBits);
    static RSE::ViewportMSAA GetNearestSupportedMsaa3d(RenderingDevice &device, RSE::ViewportMSAA msaa, bool storage);
    static std::uint32_t GetDepthUsageBits(RenderingDevice &device, bool resolve, bool msaa, bool storage);
    static DataFormat GetVelocityFormat();
    static std::uint32_t GetVelocityUsageBits(bool resolve, bool msaa, bool storage);
    static DataFormat GetVrsFormat(RenderingDevice &device);
    static std::uint32_t GetVrsUsageBits();

    // Godot binds these for extensions (get_color_texture, get_color_layer, get_depth_texture, get_depth_layer,
    // get_velocity_texture, get_velocity_layer); Runic has no bindings, so they are public here. For color and depth as
    // exposed to extensions:
    // - we need separately named functions to access the layer,
    // - we don't output an error for missing buffers but just return an empty RID.
    TextureId GetColorTexture(bool msaa = false) {
        if (msaa) {
            if (HasTexture(kRbScopeBuffers, kRbTexColorMsaa)) {
                return GetTexture(kRbScopeBuffers, kRbTexColorMsaa);
            } else {
                return TextureId();
            }
        } else if (HasInternalTexture()) {
            return GetInternalTexture();
        } else {
            return TextureId();
        }
    }

    TextureId GetColorLayer(const std::uint32_t layer, bool msaa = false) {
        if (msaa) {
            if (HasTexture(kRbScopeBuffers, kRbTexColorMsaa)) {
                return GetTextureSlice(kRbScopeBuffers, kRbTexColorMsaa, layer, kBaseMipmap);
            } else {
                return TextureId();
            }
        } else if (HasInternalTexture()) {
            return GetInternalTexture(layer);
        } else {
            return TextureId();
        }
    }

    // Godot's _get_depth_texture, the twin of get_depth_texture.
    TextureId GetDepthTextureInternal(bool msaa = false) {
        if (msaa) {
            if (HasTexture(kRbScopeBuffers, kRbTexDepthMsaa)) {
                return GetTexture(kRbScopeBuffers, kRbTexDepthMsaa);
            } else {
                return TextureId();
            }
        } else if (HasDepthTexture()) {
            return GetDepthTexture();
        } else {
            return TextureId();
        }
    }

    TextureId GetDepthLayer(const std::uint32_t layer, bool msaa = false) {
        if (msaa) {
            if (HasTexture(kRbScopeBuffers, kRbTexDepthMsaa)) {
                return GetTextureSlice(kRbScopeBuffers, kRbTexDepthMsaa, layer, kBaseMipmap);
            } else {
                return TextureId();
            }
        } else if (HasDepthTexture()) {
            return GetDepthTexture(layer);
        } else {
            return TextureId();
        }
    }

    TextureId GetVelocityTexture(bool msaa = false) {
        if (HasVelocityBuffer(msaa)) {
            return GetVelocityBuffer(msaa);
        } else {
            return TextureId();
        }
    }

    TextureId GetVelocityLayer(const std::uint32_t layer, bool msaa = false) {
        if (HasVelocityBuffer(msaa)) {
            return GetVelocityBuffer(msaa, layer);
        } else {
            return TextureId();
        }
    }

    // Everything after this needs to be re-evaluated, this is all old implementation
    struct WeightBuffers {
        TextureId weight;
        FramebufferId fb; // FB with both texture and weight writing into one level lower
    };

    // 2 full size, 2 half size
    WeightBuffers weightBuffers[kWeightBufferCount]; // Only used in raster
};

} // namespace Runic::Renderer::Detail
