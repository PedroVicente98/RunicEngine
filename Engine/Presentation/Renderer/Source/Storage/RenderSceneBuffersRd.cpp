/**************************************************************************/
/*  render_scene_buffers_rd.cpp                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.cpp; rewritten in Runic types.

// Godot's RenderSceneBuffersRD, as far as part 4 brings it: the nearest MSAA mode a device supports. The rest of the

// Godot's RenderSceneBuffersRD whole but for the VRS texture (the VRS effect, checkpoint 5), MetalFX (Apple's) and the
// ClassDB bindings. Contract: RenderSceneBuffersRd.hpp.

#include "Storage/RenderSceneBuffersRd.hpp"

#include "Device/ErrorChecks.hpp"
#include "HashFunctions.hpp"
#include "Image.hpp"
#include "Log.hpp"
#include "Storage/TextureStorage.hpp"

#include <algorithm>
#include <format>
#include <functional>
#include <string_view>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "render scene buffers";

// update_samplers: the negative mipmap bias that gives back the sharpness TAA or a temporal upscaler loses, and FXAA's.
constexpr float kTemporalMipmapBias = 0.5f;
constexpr float kFxaaMipmapBias = 0.25f;

// get_luminance_multiplier: the mobile renderer without HDR 2D scales HDR values by two to fit 0-2 range color values
// into a UNORM buffer.
constexpr float kNoLuminanceScale = 1.0f;
constexpr float kUnormLuminanceScale = 2.0f;

// create_texture's default arguments, which take the buffers' values when 0.
const Math::IVec2 kInternalSize = Math::IVec2(0, 0); // the buffers' internal size
constexpr std::uint32_t kLayerPerView = 0;           // one layer per view
constexpr std::uint32_t kNoMipmapsGiven = 0;         // one mipmap
constexpr std::uint32_t kFlatDepth = 1;
constexpr bool kUnique = true;
constexpr bool kDiscardable = true;

// The usage bit functions' arguments.
constexpr bool kNoResolve = false;
constexpr bool kMultisampled = true;
constexpr bool kSingleSample = false;

// configure_for_reflections: a reflection's buffers have one view and no FSR sharpening.
constexpr std::uint32_t kReflectionViewCount = 1;
constexpr float kReflectionFsrSharpness = 0.0f;

// allocate_blur_textures: the weight buffers when the buffers cannot be storage. The first writes its weight alone,
// the second with the full size blur texture, the last two (half size) with the half size one and the full size
// one's second mipmap.
constexpr DataFormat kWeightFormat = DataFormat::R16Sfloat;
constexpr std::uint32_t kWeightLayers = 1; // Our DOF effect handles one eye per turn
constexpr std::uint32_t kWeightAlone = 0;
constexpr std::uint32_t kWeightWithBlur0 = 1;
constexpr std::uint32_t kWeightWithBlur1 = 2;
constexpr std::uint32_t kWeightWithBlur0Mipmap1 = 3;
constexpr std::uint32_t kBlur0SecondMipmap = 1;
constexpr std::uint32_t kLastFullSizeWeight = kWeightWithBlur0;

constexpr std::uint32_t Usage(TextureUsage usage) { return TextureUsageBits(usage); }

} // namespace

std::size_t RenderSceneBuffersRd::NtKeyHash::operator()(const NtKey &val) const {
    std::uint32_t h = static_cast<std::uint32_t>(std::hash<std::string>{}(val.context));
    h = Core::HashMurmur3One32(static_cast<std::uint32_t>(std::hash<std::string>{}(val.bufferName)), h);
    return Core::HashFmix32(h);
}

std::size_t RenderSceneBuffersRd::NtSliceKeyHash::operator()(const NtSliceKey &val) const {
    std::uint32_t h = Core::HashMurmur3One32(val.layer);
    h = Core::HashMurmur3One32(val.layers, h);
    h = Core::HashMurmur3One32(val.mipmap, h);
    h = Core::HashMurmur3One32(val.mipmaps, h);
    h = Core::HashMurmur3One32(static_cast<std::uint32_t>(val.textureView.format), h);
    h = Core::HashMurmur3One32(static_cast<std::uint32_t>(val.textureView.swizzleR), h);
    h = Core::HashMurmur3One32(static_cast<std::uint32_t>(val.textureView.swizzleG), h);
    h = Core::HashMurmur3One32(static_cast<std::uint32_t>(val.textureView.swizzleB), h);
    h = Core::HashMurmur3One32(static_cast<std::uint32_t>(val.textureView.swizzleA), h);
    h = Core::HashMurmur3One32(static_cast<std::uint32_t>(val.sliceType), h);
    return Core::HashFmix32(h);
}

RenderSceneBuffersRd::RenderSceneBuffersRd(RenderingDevice &device, TextureStorage &textureStorage,
                                           MaterialStorage &materialStorage)
    : m_Device(device), m_TextureStorage(textureStorage), m_MaterialStorage(materialStorage) {}

RenderSceneBuffersRd::~RenderSceneBuffersRd() {
    Cleanup();

    m_DataBuffers.clear();
    m_DataBufferOrder.clear();

    m_MaterialStorage.SamplersRdFree(m_Samplers);
}

RenderSceneBuffersRd::NamedTexture &RenderSceneBuffersRd::NamedTextureFor(const NtKey &key) {
    const auto [it, added] = m_NamedTextures.try_emplace(key);
    if (added) {
        m_NamedTextureOrder.push_back(key);
    }
    return it->second;
}

void RenderSceneBuffersRd::UpdateSizes(NamedTexture &namedTexture) {
    RUNIC_ERR_FAIL_COND(!namedTexture.texture);

    namedTexture.sizes.resize(namedTexture.format.mipmaps);

    Math::IVec2 mipmapSize = Math::IVec2(namedTexture.format.width, namedTexture.format.height);
    for (std::uint32_t mipmap = 0; mipmap < namedTexture.format.mipmaps; mipmap++) {
        namedTexture.sizes[mipmap] = mipmapSize;

        mipmapSize = Math::Max(Math::IVec2(mipmapSize.x >> 1, mipmapSize.y >> 1), Math::IVec2(1, 1));
    }
}

void RenderSceneBuffersRd::FreeNamedTexture(NamedTexture &namedTexture) {
    if (namedTexture.texture) {
        m_Device.FreeRid(namedTexture.texture);
    }
    namedTexture.texture = TextureId();
    namedTexture.slices.clear(); // slices should be freed automatically as dependents...
}

void RenderSceneBuffersRd::UpdateSamplers() {
    float computedMipmapBias = m_TextureMipmapBias;

    if (m_UseTaa || (RSE::scaling_3d_mode_type(m_Scaling3dMode) == RSE::VIEWPORT_SCALING_3D_TYPE_TEMPORAL)) {
        // Use negative mipmap LOD bias when TAA or FSR2 is enabled to compensate for loss of sharpness.
        // This restores sharpness in still images to be roughly at the same level as without TAA,
        // but moving scenes will still be blurrier.
        computedMipmapBias -= kTemporalMipmapBias;
    }

    if (m_ScreenSpaceAa == RSE::VIEWPORT_SCREEN_SPACE_AA_FXAA) {
        // Use negative mipmap LOD bias when FXAA is enabled to compensate for loss of sharpness.
        // If both TAA and FXAA are enabled, combine their negative LOD biases together.
        computedMipmapBias -= kFxaaMipmapBias;
    }

    m_MaterialStorage.SamplersRdFree(m_Samplers);
    m_Samplers = m_MaterialStorage.SamplersRdAllocate(computedMipmapBias, m_AnisotropicFilteringLevel);
}

void RenderSceneBuffersRd::Cleanup() {
    // Free our data buffers (but don't destroy them)
    for (const std::string &name : m_DataBufferOrder) {
        m_DataBuffers.at(name)->FreeData();
    }

    // Clear our named textures
    for (const NtKey &key : m_NamedTextureOrder) {
        FreeNamedTexture(m_NamedTextures.at(key));
    }
    m_NamedTextures.clear();
    m_NamedTextureOrder.clear();

    // Clear weight_buffer / blur textures.
    for (WeightBuffers &weightBuffer : weightBuffers) {
        if (weightBuffer.weight) {
            m_Device.FreeRid(weightBuffer.weight);
            weightBuffer.weight = TextureId();
        }
    }

    // Godot frees MetalFX's spatial context here (METAL_ENABLED): not taken.
}

void RenderSceneBuffersRd::Configure(const RenderSceneBuffersConfiguration *config) {
    m_RenderTarget = config->GetRenderTarget();
    m_ForceHdr = m_TextureStorage.RenderTargetIsUsingHdr(m_RenderTarget);

    m_TargetSize = config->GetTargetSize();
    m_InternalSize = config->GetInternalSize();
    m_ViewCount = config->GetViewCount();

    m_Scaling3dMode = config->GetScaling3dMode();
    m_Msaa3d = GetNearestSupportedMsaa3d(m_Device, config->GetMsaa3d(), m_CanBeStorage);
    m_ScreenSpaceAa = config->GetScreenSpaceAa();

    m_FsrSharpness = config->GetFsrSharpness();
    m_TextureMipmapBias = config->GetTextureMipmapBias();
    m_AnisotropicFilteringLevel = config->GetAnisotropicFilteringLevel();
    m_UseTaa = config->GetUseTaa();
    m_UseDebanding = config->GetUseDebanding();

    RUNIC_ERR_FAIL_COND_MSG(m_ViewCount == 0, "Must have at least 1 view");

    m_VrsMode = m_TextureStorage.RenderTargetGetVrsMode(m_RenderTarget);

    UpdateSamplers();

    // cleanout any old buffers we had.
    Cleanup();

    // Create our color buffer.
    const bool resolveTarget = m_Msaa3d != RSE::VIEWPORT_MSAA_DISABLED;
    CreateTexture(kRbScopeBuffers, kRbTexColor, GetBaseDataFormat(),
                  GetColorUsageBits(resolveTarget, kSingleSample, m_CanBeStorage));

    // TODO: Detect when it is safe to use RD::TEXTURE_USAGE_TRANSIENT_BIT for RB_TEX_DEPTH, RB_TEX_COLOR_MSAA and/or
    // RB_TEX_DEPTH_MSAA. (it means we cannot sample from it, we cannot copy from/to it) to save VRAM (and maybe
    // performance too).

    // Create our depth buffer.
    CreateTexture(kRbScopeBuffers, kRbTexDepth, GetDepthFormat(m_Device, resolveTarget, kSingleSample, m_CanBeStorage),
                  GetDepthUsageBits(m_Device, resolveTarget, kSingleSample, m_CanBeStorage));

    // Create our MSAA buffers.
    if (m_Msaa3d == RSE::VIEWPORT_MSAA_DISABLED) {
        m_TextureSamples = TextureSamples::Samples1;
    } else {
        m_TextureSamples = MsaaToSamples(m_Msaa3d);
        CreateTexture(kRbScopeBuffers, kRbTexColorMsaa, GetBaseDataFormat(),
                      GetColorUsageBits(kNoResolve, kMultisampled, m_CanBeStorage), m_TextureSamples, kInternalSize,
                      kLayerPerView, kOneMipmap, kUnique, kDiscardable);
        CreateTexture(kRbScopeBuffers, kRbTexDepthMsaa,
                      GetDepthFormat(m_Device, kNoResolve, kMultisampled, m_CanBeStorage),
                      GetDepthUsageBits(m_Device, kNoResolve, kMultisampled, m_CanBeStorage), m_TextureSamples,
                      kInternalSize, kLayerPerView, kOneMipmap, kUnique, kDiscardable);
    }

    // VRS (note, our vrs object will only be set if VRS is supported)
    // Godot makes the VRS texture here (RB_SCOPE_VRS, RB_TEXTURE, get_vrs_format(), get_vrs_usage_bits(), sized by
    // vrs->get_vrs_texture_size(internal_size)) when the scene renderer gave the buffers its VRS effect and the render
    // target's VRS mode is on: it comes with the effect, checkpoint 5.

    // (re-)configure any named buffers
    for (const std::string &name : m_DataBufferOrder) {
        m_DataBuffers.at(name)->Configure(this);
    }
}

void RenderSceneBuffersRd::ConfigureForReflections(const Math::IVec2 reflectionSize) {
    // For now our render buffers for reflections are only used for effects/environment (Sky/Fog/Etc)
    // Possibly at some point move our entire reflection atlas buffer management into this class

    m_TargetSize = reflectionSize;
    m_InternalSize = reflectionSize;
    m_RenderTarget = Core::Rid();
    m_Scaling3dMode = RSE::VIEWPORT_SCALING_3D_MODE_OFF;
    m_FsrSharpness = kReflectionFsrSharpness;
    m_Msaa3d = RSE::VIEWPORT_MSAA_DISABLED;
    m_ScreenSpaceAa = RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED;
    m_UseTaa = false;
    m_UseDebanding = false;
    m_ViewCount = kReflectionViewCount;

    // cleanout any old buffers we had.
    Cleanup();

    // (re-)configure any named buffers
    for (const std::string &name : m_DataBufferOrder) {
        m_DataBuffers.at(name)->Configure(this);
    }
}

void RenderSceneBuffersRd::SetFsrSharpness(float fsrSharpness) { m_FsrSharpness = fsrSharpness; }

void RenderSceneBuffersRd::SetTextureMipmapBias(float textureMipmapBias) {
    m_TextureMipmapBias = textureMipmapBias;

    UpdateSamplers();
}

void RenderSceneBuffersRd::SetAnisotropicFilteringLevel(RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel) {
    m_AnisotropicFilteringLevel = anisotropicFilteringLevel;

    UpdateSamplers();
}

void RenderSceneBuffersRd::SetUseDebanding(bool useDebanding) { m_UseDebanding = useDebanding; }

// Godot's ensure_mfx (METAL_ENABLED): not taken.

// Named textures

bool RenderSceneBuffersRd::HasTexture(const std::string &context, const std::string &textureName) const {
    NtKey key(context, textureName);

    return m_NamedTextures.contains(key);
}

TextureId RenderSceneBuffersRd::CreateTexture(const std::string &context, const std::string &textureName,
                                              const DataFormat dataFormat, const std::uint32_t usageBits,
                                              const TextureSamples textureSamples, const Math::IVec2 textureSize,
                                              const std::uint32_t textureLayers, const std::uint32_t textureMipmaps,
                                              bool unique, bool discardable) {
    // Keep some useful data, we use default values when these are 0.
    Math::IVec2 size = textureSize == kInternalSize ? m_InternalSize : textureSize;
    std::uint32_t layers = textureLayers == kLayerPerView ? m_ViewCount : textureLayers;
    std::uint32_t mipmaps = textureMipmaps == kNoMipmapsGiven ? kOneMipmap : textureMipmaps;

    // Create our texture
    TextureFormat tf;
    tf.format = dataFormat;
    if (layers > 1) {
        tf.textureType = TextureType::Texture2DArray;
    }

    tf.width = static_cast<std::uint32_t>(size.x);
    tf.height = static_cast<std::uint32_t>(size.y);
    tf.depth = kFlatDepth;
    tf.arrayLayers = layers;
    tf.mipmaps = mipmaps;
    tf.usageBits = usageBits;
    tf.samples = textureSamples;
    tf.isDiscardable = discardable;

    return CreateTextureFromFormat(context, textureName, tf, TextureView(), unique);
}

// Godot's _create_texture_from_format takes the RD binds' RDTextureFormat and RDTextureView for ClassDB: not taken.

TextureId RenderSceneBuffersRd::CreateTextureFromFormat(const std::string &context, const std::string &textureName,
                                                        const TextureFormat &textureFormat, TextureView view,
                                                        bool unique) {
    // TODO p_unique, if p_unique is true, this is a texture that can be shared. This will be implemented later as an
    // optimization.

    NtKey key(context, textureName);

    // check if this is a known texture
    if (const auto found = m_NamedTextures.find(key); found != m_NamedTextures.end()) {
        return found->second.texture;
    }

    // Add a new entry..
    NamedTexture &namedTexture = NamedTextureFor(key);
    namedTexture.format = textureFormat;
    namedTexture.isUnique = unique;
    namedTexture.texture = m_Device.TextureCreate(textureFormat, view);

    m_Device.SetResourceName(namedTexture.texture, std::format("RenderBuffer {}/{}", context, textureName));

    UpdateSizes(namedTexture);

    // The rest is lazy created..

    return namedTexture.texture;
}

// Godot's _create_texture_view takes the RD binds' RDTextureView for ClassDB: not taken.

TextureId RenderSceneBuffersRd::CreateTextureView(const std::string &context, const std::string &textureName,
                                                  const std::string &viewName, TextureView view) {
    NtKey viewKey(context, viewName);

    // check if this is a known texture
    if (const auto found = m_NamedTextures.find(viewKey); found != m_NamedTextures.end()) {
        return found->second.texture;
    }

    NtKey key(context, textureName);

    RUNIC_ERR_FAIL_COND_V(!m_NamedTextures.contains(key), TextureId());

    NamedTexture &namedTexture = m_NamedTextures.at(key);
    NamedTexture &viewTexture = NamedTextureFor(viewKey);

    viewTexture.format = namedTexture.format;
    viewTexture.isUnique = namedTexture.isUnique;

    viewTexture.texture = m_Device.TextureCreateShared(view, namedTexture.texture);

    m_Device.SetResourceName(viewTexture.texture, std::format("RenderBuffer View {}/{}", context, viewName));

    // Godot sizes the texture it views again here (update_sizes(named_texture)), which leaves the view without sizes:
    // a slice size asked of the view read past them (Godot's bounds check crashes). The view is sized (P64).
    UpdateSizes(viewTexture);

    return viewTexture.texture;
}

TextureId RenderSceneBuffersRd::GetTexture(const std::string &context, const std::string &textureName) const {
    NtKey key(context, textureName);

    const auto found = m_NamedTextures.find(key);
    RUNIC_ERR_FAIL_COND_V(found == m_NamedTextures.end(), TextureId());

    return found->second.texture;
}

// Godot's _get_texture_format and _get_texture_slice_view return and take the RD binds' types for ClassDB: not taken.

const TextureFormat RenderSceneBuffersRd::GetTextureFormat(const std::string &context,
                                                           const std::string &textureName) const {
    NtKey key(context, textureName);

    const auto found = m_NamedTextures.find(key);
    RUNIC_ERR_FAIL_COND_V(found == m_NamedTextures.end(), TextureFormat());

    return found->second.format;
}

TextureId RenderSceneBuffersRd::GetTextureSlice(const std::string &context, const std::string &textureName,
                                                const std::uint32_t layer, const std::uint32_t mipmap,
                                                const std::uint32_t layers, const std::uint32_t mipmaps) {
    return GetTextureSliceView(context, textureName, layer, mipmap, layers, mipmaps, TextureView());
}

TextureId RenderSceneBuffersRd::GetTextureSliceView(const std::string &context, const std::string &textureName,
                                                    const std::uint32_t layer, const std::uint32_t mipmap,
                                                    const std::uint32_t layers, const std::uint32_t mipmaps,
                                                    TextureView view) {
    NtKey key(context, textureName);

    // check if this is a known texture
    const auto found = m_NamedTextures.find(key);
    RUNIC_ERR_FAIL_COND_V(found == m_NamedTextures.end(), TextureId());
    NamedTexture &namedTexture = found->second;
    RUNIC_ERR_FAIL_COND_V(!namedTexture.texture, TextureId());

    // check if we're in bounds
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(layer, namedTexture.format.arrayLayers, TextureId());
    RUNIC_ERR_FAIL_COND_V(layers == 0, TextureId());
    RUNIC_ERR_FAIL_COND_V(layer + layers > namedTexture.format.arrayLayers, TextureId());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(mipmap, namedTexture.format.mipmaps, TextureId());
    RUNIC_ERR_FAIL_COND_V(mipmaps == 0, TextureId());
    RUNIC_ERR_FAIL_COND_V(mipmap + mipmaps > namedTexture.format.mipmaps, TextureId());

    // asking the whole thing? just return the original
    TextureView defaultView = TextureView();
    TextureSliceType sliceType = (layers > 1 ? TextureSliceType::Slice2DArray : TextureSliceType::Slice2D);
    if (layer == kFirstLayer && mipmap == kBaseMipmap && namedTexture.format.arrayLayers == layers &&
        namedTexture.format.mipmaps == mipmaps && view == defaultView &&
        ((namedTexture.format.textureType == TextureType::Texture2D && sliceType == TextureSliceType::Slice2D) ||
         (namedTexture.format.textureType == TextureType::Texture2DArray &&
          sliceType == TextureSliceType::Slice2DArray))) {
        return namedTexture.texture;
    }

    // see if we have this
    NtSliceKey sliceKey(layer, layers, mipmap, mipmaps, view, sliceType);
    if (const auto foundSlice = namedTexture.slices.find(sliceKey); foundSlice != namedTexture.slices.end()) {
        return foundSlice->second;
    }

    // create our slice
    TextureId &slice = namedTexture.slices[sliceKey];
    slice =
        m_Device.TextureCreateSharedFromSlice(view, namedTexture.texture, layer, mipmap, mipmaps, sliceType, layers);

    m_Device.SetResourceName(slice,
                             std::format("RenderBuffer {}/{}, layer {}/{}, mipmap {}/{}, view {}/{}/{}/{}/{}", context,
                                         textureName, layer, layers, mipmap, mipmaps, static_cast<int>(view.format),
                                         static_cast<int>(view.swizzleR), static_cast<int>(view.swizzleG),
                                         static_cast<int>(view.swizzleB), static_cast<int>(view.swizzleA)));

    // and return our slice
    return slice;
}

Math::IVec2 RenderSceneBuffersRd::GetTextureSliceSize(const std::string &context, const std::string &textureName,
                                                      const std::uint32_t mipmap) {
    NtKey key(context, textureName);

    // check if this is a known texture
    const auto found = m_NamedTextures.find(key);
    RUNIC_ERR_FAIL_COND_V(found == m_NamedTextures.end(), Math::IVec2(0, 0));
    NamedTexture &namedTexture = found->second;
    RUNIC_ERR_FAIL_COND_V(!namedTexture.texture, Math::IVec2(0, 0));

    // check if we're in bounds
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(mipmap, namedTexture.format.mipmaps, Math::IVec2(0, 0));

    // return our size
    return namedTexture.sizes[mipmap];
}

void RenderSceneBuffersRd::ClearContext(const std::string &context) {
    std::vector<NtKey> toFree; // free these

    // Find all entries for our context, we don't want to free them yet or our loop fails.
    for (const NtKey &key : m_NamedTextureOrder) {
        if (key.context == context) {
            toFree.push_back(key);
        }
    }

    // Now free these and remove them from our textures
    for (NtKey &key : toFree) {
        FreeNamedTexture(m_NamedTextures.at(key));
        m_NamedTextures.erase(key);
        std::erase(m_NamedTextureOrder, key);
    }
}

// Allocate shared buffers
void RenderSceneBuffersRd::AllocateBlurTextures() {
    if (HasTexture(kRbScopeBuffers, kRbTexBlur0)) {
        // already allocated...
        return;
    }

    Math::IVec2 blurSize = m_InternalSize;
    if (RSE::scaling_3d_mode_type(m_Scaling3dMode) == RSE::VIEWPORT_SCALING_3D_TYPE_TEMPORAL) {
        // The blur texture should be as big as the target size when using an upscaler.
        blurSize = m_TargetSize;
    }

    std::uint32_t mipmapsRequired = Core::RequiredMipmaps(
        static_cast<std::uint32_t>(blurSize.x), static_cast<std::uint32_t>(blurSize.y), Core::ImageFormat::Rgbah);

    std::uint32_t usageBits = Usage(TextureUsage::Sampling | TextureUsage::CanCopyTo);
    if (m_CanBeStorage) {
        usageBits += Usage(TextureUsage::Storage);
    } else {
        usageBits += Usage(TextureUsage::ColorAttachment);
    }

    CreateTexture(kRbScopeBuffers, kRbTexBlur0, GetBaseDataFormat(), usageBits, TextureSamples::Samples1, blurSize,
                  m_ViewCount, mipmapsRequired);
    CreateTexture(kRbScopeBuffers, kRbTexBlur1, GetBaseDataFormat(), usageBits, TextureSamples::Samples1,
                  Math::IVec2(blurSize.x >> 1, blurSize.y >> 1), m_ViewCount, mipmapsRequired - 1);

    // TODO redo this:
    if (!m_CanBeStorage) {
        // create 4 weight textures, 2 full size, 2 half size

        TextureFormat tf;
        tf.format = kWeightFormat; // We could probably use DATA_FORMAT_R8_SNORM if we don't pre-multiply by blur_size
                                   // but that depends on whether we can remove DEPTH_GAP
        tf.width = static_cast<std::uint32_t>(blurSize.x);
        tf.height = static_cast<std::uint32_t>(blurSize.y);
        tf.textureType = TextureType::Texture2D;
        tf.arrayLayers = kWeightLayers; // Our DOF effect handles one eye per turn
        tf.usageBits = Usage(TextureUsage::Sampling | TextureUsage::CanCopyTo | TextureUsage::ColorAttachment);
        tf.mipmaps = kOneMipmap;
        for (std::uint32_t i = 0; i < kWeightBufferCount; i++) {
            // associated blur texture
            TextureId texture;
            if (i == kWeightWithBlur0) {
                texture = GetTextureSlice(kRbScopeBuffers, kRbTexBlur0, kFirstLayer, kBaseMipmap);
            } else if (i == kWeightWithBlur1) {
                texture = GetTextureSlice(kRbScopeBuffers, kRbTexBlur1, kFirstLayer, kBaseMipmap);
            } else if (i == kWeightWithBlur0Mipmap1) {
                texture = GetTextureSlice(kRbScopeBuffers, kRbTexBlur0, kFirstLayer, kBlur0SecondMipmap);
            }

            // create weight texture
            weightBuffers[i].weight = m_Device.TextureCreate(tf, TextureView());

            // create frame buffer
            std::vector<TextureId> fb;
            if (i != kWeightAlone) {
                fb.push_back(texture);
            }
            fb.push_back(weightBuffers[i].weight);
            weightBuffers[i].fb = m_Device.FramebufferCreate(fb);

            if (i == kLastFullSizeWeight) {
                // next 2 are half size
                tf.width = std::max(1u, tf.width >> 1);
                tf.height = std::max(1u, tf.height >> 1);
            }
        }
    }
}

// Data buffers

bool RenderSceneBuffersRd::HasCustomData(const std::string &name) { return m_DataBuffers.contains(name); }

void RenderSceneBuffersRd::SetCustomData(const std::string &name, std::shared_ptr<RenderBufferCustomDataRd> data) {
    if (data) {
        // Godot's data_buffers[p_name] = p_data: a new name comes last in the order, a known one keeps its place.
        if (!m_DataBuffers.contains(name)) {
            m_DataBufferOrder.push_back(name);
        }
        m_DataBuffers[name] = std::move(data);
    } else if (HasCustomData(name)) {
        m_DataBuffers.erase(name);
        std::erase(m_DataBufferOrder, name);
    }
}

std::shared_ptr<RenderBufferCustomDataRd> RenderSceneBuffersRd::GetCustomData(const std::string &name) const {
    const auto found = m_DataBuffers.find(name);
    RUNIC_ERR_FAIL_COND_V(found == m_DataBuffers.end(), std::shared_ptr<RenderBufferCustomDataRd>());

    std::shared_ptr<RenderBufferCustomDataRd> ret = found->second;

    return ret;
}

// Depth texture

bool RenderSceneBuffersRd::HasDepthTexture() {
    if (m_RenderTarget.IsNull()) {
        // not applicable when there is no render target (likely this is for a reflection probe)
        return false;
    }

    TextureId depth = m_TextureStorage.RenderTargetGetOverrideDepth(m_RenderTarget);
    if (depth) {
        return true;
    } else {
        return HasTexture(kRbScopeBuffers, kRbTexDepth);
    }
}

TextureId RenderSceneBuffersRd::GetDepthTexture() {
    if (m_RenderTarget.IsNull()) {
        // not applicable when there is no render target (likely this is for a reflection probe)
        return TextureId();
    }

    TextureId depth = m_TextureStorage.RenderTargetGetOverrideDepth(m_RenderTarget);
    if (depth) {
        return depth;
    } else {
        return GetTexture(kRbScopeBuffers, kRbTexDepth);
    }
}

TextureId RenderSceneBuffersRd::GetDepthTexture(const std::uint32_t layer) {
    TextureId depthSlice = m_TextureStorage.RenderTargetGetOverrideDepthSlice(m_RenderTarget, layer);
    if (depthSlice) {
        return depthSlice;
    } else {
        return GetTextureSlice(kRbScopeBuffers, kRbTexDepth, layer, kBaseMipmap);
    }
}

// Subsampled textures.

TextureId RenderSceneBuffersRd::GetColorSubsampled() {
    const bool useMsaa = (m_Msaa3d != RSE::VIEWPORT_MSAA_DISABLED);

    TextureFormat tf;
    tf.format = GetBaseDataFormat();
    if (m_ViewCount > 1) {
        tf.textureType = TextureType::Texture2DArray;
    }
    tf.width = static_cast<std::uint32_t>(m_InternalSize.x);
    tf.height = static_cast<std::uint32_t>(m_InternalSize.y);
    tf.arrayLayers = m_ViewCount;
    tf.usageBits = GetColorUsageBits(useMsaa, kSingleSample, m_CanBeStorage);
    tf.isSubsampled = true;

    return CreateTextureFromFormat(kRbScopeBuffers, kRbTexColorSubsampled, tf);
}

TextureId RenderSceneBuffersRd::GetColorMsaaSubsampled() {
    RUNIC_ERR_FAIL_COND_V(m_Msaa3d == RSE::VIEWPORT_MSAA_DISABLED, TextureId());

    TextureFormat tf;
    tf.format = GetBaseDataFormat();
    if (m_ViewCount > 1) {
        tf.textureType = TextureType::Texture2DArray;
    }
    tf.width = static_cast<std::uint32_t>(m_InternalSize.x);
    tf.height = static_cast<std::uint32_t>(m_InternalSize.y);
    tf.arrayLayers = m_ViewCount;
    tf.samples = MsaaToSamples(m_Msaa3d);
    tf.usageBits = GetColorUsageBits(kNoResolve, kMultisampled, m_CanBeStorage);
    tf.isDiscardable = true;
    tf.isSubsampled = true;

    return CreateTextureFromFormat(kRbScopeBuffers, kRbTexColorMsaaSubsampled, tf);
}

TextureId RenderSceneBuffersRd::GetDepthSubsampled() {
    const bool useMsaa = (m_Msaa3d != RSE::VIEWPORT_MSAA_DISABLED);

    TextureFormat tf;
    tf.format = GetDepthFormat(m_Device, useMsaa, kSingleSample, m_CanBeStorage);
    if (m_ViewCount > 1) {
        tf.textureType = TextureType::Texture2DArray;
    }
    tf.width = static_cast<std::uint32_t>(m_InternalSize.x);
    tf.height = static_cast<std::uint32_t>(m_InternalSize.y);
    tf.arrayLayers = m_ViewCount;
    tf.usageBits = GetDepthUsageBits(m_Device, useMsaa, kSingleSample, m_CanBeStorage);
    tf.isSubsampled = true;

    return CreateTextureFromFormat(kRbScopeBuffers, kRbTexDepthSubsampled, tf);
}

TextureId RenderSceneBuffersRd::GetDepthMsaaSubsampled() {
    RUNIC_ERR_FAIL_COND_V(m_Msaa3d == RSE::VIEWPORT_MSAA_DISABLED, TextureId());

    TextureFormat tf;
    tf.format = GetDepthFormat(m_Device, kNoResolve, kMultisampled, m_CanBeStorage);
    if (m_ViewCount > 1) {
        tf.textureType = TextureType::Texture2DArray;
    }
    tf.width = static_cast<std::uint32_t>(m_InternalSize.x);
    tf.height = static_cast<std::uint32_t>(m_InternalSize.y);
    tf.arrayLayers = m_ViewCount;
    tf.samples = MsaaToSamples(m_Msaa3d);
    tf.usageBits = GetDepthUsageBits(m_Device, kNoResolve, kMultisampled, m_CanBeStorage);
    tf.isDiscardable = true;
    tf.isSubsampled = true;

    return CreateTextureFromFormat(kRbScopeBuffers, kRbTexDepthMsaaSubsampled, tf);
}

// Upscaled texture.

void RenderSceneBuffersRd::EnsureUpscaled() {
    if (!HasUpscaledTexture()) {
        std::uint32_t usageBits = Usage(TextureUsage::Sampling) |
                                  (m_CanBeStorage ? Usage(TextureUsage::Storage) : Usage(TextureUsage::None)) |
                                  Usage(TextureUsage::ColorAttachment);
        usageBits |= Usage(TextureUsage::InputAttachment);
        CreateTexture(kRbScopeBuffers, kRbTexColorUpscaled, GetBaseDataFormat(), usageBits, TextureSamples::Samples1,
                      m_TargetSize);
    }
}

// Velocity texture.

void RenderSceneBuffersRd::EnsureVelocity() {
    if (!HasTexture(kRbScopeBuffers, kRbTexVelocity)) {
        const bool msaa = m_Msaa3d != RSE::VIEWPORT_MSAA_DISABLED;
        CreateTexture(kRbScopeBuffers, kRbTexVelocity, GetVelocityFormat(),
                      GetVelocityUsageBits(msaa, kSingleSample, m_CanBeStorage));

        if (msaa) {
            CreateTexture(kRbScopeBuffers, kRbTexVelocityMsaa, GetVelocityFormat(),
                          GetVelocityUsageBits(kNoResolve, msaa, m_CanBeStorage), m_TextureSamples, kInternalSize,
                          kLayerPerView, kOneMipmap, kUnique, kDiscardable);
        }
    }
}

bool RenderSceneBuffersRd::HasVelocityBuffer(bool hasMsaa) {
    if (hasMsaa) {
        return HasTexture(kRbScopeBuffers, kRbTexVelocityMsaa);
    } else {
        TextureId velocity = m_TextureStorage.RenderTargetGetOverrideVelocity(m_RenderTarget);
        if (velocity) {
            return true;
        } else {
            return HasTexture(kRbScopeBuffers, kRbTexVelocity);
        }
    }
}

TextureId RenderSceneBuffersRd::GetVelocityBuffer(bool getMsaa) {
    if (getMsaa) {
        if (!HasTexture(kRbScopeBuffers, kRbTexVelocityMsaa)) {
            return TextureId();
        } else {
            return GetTexture(kRbScopeBuffers, kRbTexVelocityMsaa);
        }
    } else {
        TextureId velocity = m_TextureStorage.RenderTargetGetOverrideVelocity(m_RenderTarget);
        if (velocity) {
            return velocity;
        } else if (!HasTexture(kRbScopeBuffers, kRbTexVelocity)) {
            return TextureId();
        } else {
            return GetTexture(kRbScopeBuffers, kRbTexVelocity);
        }
    }
}

TextureId RenderSceneBuffersRd::GetVelocityBuffer(bool getMsaa, std::uint32_t layer) {
    if (getMsaa) {
        return GetTextureSlice(kRbScopeBuffers, kRbTexVelocityMsaa, layer, kBaseMipmap);
    } else {
        TextureId velocitySlice = m_TextureStorage.RenderTargetGetOverrideVelocitySlice(m_RenderTarget, layer);
        if (velocitySlice) {
            return velocitySlice;
        } else {
            return GetTextureSlice(kRbScopeBuffers, kRbTexVelocity, layer, kBaseMipmap);
        }
    }
}

TextureId RenderSceneBuffersRd::GetVelocityDepthBuffer() {
    TextureId velocityDepth = m_TextureStorage.RenderTargetGetOverrideVelocityDepth(m_RenderTarget);
    return velocityDepth;
}

std::uint32_t RenderSceneBuffersRd::GetColorUsageBits(bool resolve, bool msaa, bool storage) {
    RUNIC_ASSERT((!resolve && !msaa) || (resolve != msaa));

    std::uint32_t usageBits =
        Usage(TextureUsage::Sampling | TextureUsage::ColorAttachment | TextureUsage::InputAttachment);
    if (msaa) {
        usageBits |= Usage(TextureUsage::CanCopyFrom);
    } else if (resolve) {
        usageBits |=
            Usage(TextureUsage::CanCopyTo) | (storage ? Usage(TextureUsage::Storage) : Usage(TextureUsage::None));
    } else {
        usageBits |= (storage ? Usage(TextureUsage::Storage) : Usage(TextureUsage::None));
    }

    return usageBits;
}

DataFormat RenderSceneBuffersRd::GetDepthFormat(RenderingDevice &device, bool resolve, bool msaa, bool storage) {
    if (resolve && (storage || !device.HasFeature(Feature::FramebufferDepthResolve))) {
        // Use R32 for resolve on Forward+ (p_storage == true), or if we don't support depth resolve.
        return DataFormat::R32Sfloat;
    } else {
        // Godot's preferred_formats[2]: the preferred format, then the other.
        const DataFormat preferredFormat = storage ? DataFormat::D32SfloatS8Uint : DataFormat::D24UnormS8Uint;
        const DataFormat otherFormat = storage ? DataFormat::D24UnormS8Uint : DataFormat::D32SfloatS8Uint;

        return device.TextureIsFormatSupportedForUsage(
                   preferredFormat, static_cast<TextureUsage>(GetDepthUsageBits(device, resolve, msaa, storage)))
                   ? preferredFormat
                   : otherFormat;
    }
}

RSE::ViewportMSAA RenderSceneBuffersRd::GetNearestSupportedMsaa(RenderingDevice &device, RSE::ViewportMSAA msaa,
                                                                DataFormat format, std::uint32_t usageBits) {
    if (msaa == RSE::VIEWPORT_MSAA_DISABLED) {
        return msaa;
    }

    TextureFormat tf;
    tf.format = format;
    tf.usageBits = usageBits;
    tf.samples = MsaaToSamples(msaa);
    TextureSamples samples = device.TextureGetNearestSupportedSamples(tf);
    // Godot's print_verbose, which prints when the verbose output is on: the debug level here.
    if (samples != tf.samples) {
        RUNIC_LOG_DEBUG("RUNIC: render scene buffers: MSAA {}x is not supported by the current hardware. Falling back "
                        "to {}x.",
                        1 << int(tf.samples), 1 << int(samples));
    }
    return SamplesToMsaa(samples);
}

RSE::ViewportMSAA RenderSceneBuffersRd::GetNearestSupportedMsaa3d(RenderingDevice &device, RSE::ViewportMSAA msaa,
                                                                  bool storage) {
    return GetNearestSupportedMsaa(device, msaa, GetDepthFormat(device, kNoResolve, kMultisampled, storage),
                                   GetDepthUsageBits(device, kNoResolve, kMultisampled, storage));
}

std::uint32_t RenderSceneBuffersRd::GetDepthUsageBits(RenderingDevice &device, bool resolve, bool msaa, bool storage) {
    RUNIC_ASSERT((!resolve && !msaa) || (resolve != msaa));

    std::uint32_t usageBits = Usage(TextureUsage::Sampling);
    if (msaa) {
        usageBits |= Usage(TextureUsage::DepthStencilAttachment | TextureUsage::CanCopyFrom);
    } else if (resolve) {
        usageBits |= Usage(TextureUsage::CanCopyTo);
        if (storage) {
            usageBits |= Usage(TextureUsage::Storage);
        } else if (device.HasFeature(Feature::FramebufferDepthResolve)) {
            // We're able to resolve depth in (sub)passes and we make use of this in our mobile renderer.
            usageBits |= Usage(TextureUsage::DepthResolveAttachment);
        }
    } else {
        usageBits |= Usage(TextureUsage::DepthStencilAttachment);
    }

    return usageBits;
}

DataFormat RenderSceneBuffersRd::GetVelocityFormat() { return DataFormat::R16G16Sfloat; }

std::uint32_t RenderSceneBuffersRd::GetVelocityUsageBits(bool resolve, bool msaa, bool storage) {
    return GetColorUsageBits(resolve, msaa, storage);
}

DataFormat RenderSceneBuffersRd::GetVrsFormat(RenderingDevice &device) { return device.VrsGetFormat(); }

std::uint32_t RenderSceneBuffersRd::GetVrsUsageBits() {
    return Usage(TextureUsage::ColorAttachment | TextureUsage::Sampling | TextureUsage::Storage |
                 TextureUsage::VrsAttachment);
}

float RenderSceneBuffersRd::GetLuminanceMultiplier() const {
    // On mobile renderer when not using HDR2D we need to scale HDR values by two
    // to fit 0-2 range color values into a UNORM buffer.
    return (m_ForceHdr || m_CanBeStorage) ? kNoLuminanceScale : kUnormLuminanceScale;
}

} // namespace Runic::Renderer::Detail
