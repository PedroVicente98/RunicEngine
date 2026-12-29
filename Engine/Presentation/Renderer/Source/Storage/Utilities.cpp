/**************************************************************************/
/*  utilities.cpp                                                         */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/utilities.cpp; rewritten in Runic types.
#include "Storage/Utilities.hpp"

#include "Device/ErrorChecks.hpp"
#include "Device/RenderingDevice.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/TextureStorage.hpp"

namespace Runic::Renderer::Detail {

namespace {

constexpr const char *kErrorArea = "utilities";

// capture_timestamps_begin's first timestamp.
constexpr const char *kFrameBeginTimestamp = "Frame Begin";
// has_os_feature's texture compression features.
constexpr const char *kFeatureRgtc = "rgtc";
constexpr const char *kFeatureS3tc = "s3tc";
constexpr const char *kFeatureBptc = "bptc";
constexpr const char *kFeatureEtc2 = "etc2";
constexpr const char *kFeatureAstc = "astc";
constexpr const char *kFeatureAstcHdr = "astc_hdr";

} // namespace

Utilities::Utilities(RenderingDevice &device, TextureStorage &textureStorage, MaterialStorage &materialStorage,
                     MeshStorage &meshStorage)
    : m_Device(device), m_TextureStorage(textureStorage), m_MaterialStorage(materialStorage),
      m_MeshStorage(meshStorage) {}

Utilities::~Utilities() {}

/* INSTANCES */

RSE::InstanceType Utilities::GetBaseType(Core::Rid rid) const {
    if (m_MeshStorage.OwnsMesh(rid)) {
        return RSE::INSTANCE_MESH;
    }
    if (m_MeshStorage.OwnsMultimesh(rid)) {
        return RSE::INSTANCE_MULTIMESH;
    }
    // The reflection probes (checkpoint 3), the decals (checkpoint 6), the voxel GI (checkpoint 4), the lights and the
    // lightmaps (checkpoint 3), the particles and their collisions (checkpoint 6) and the fog volumes (checkpoint 4),
    // in Godot's order between these.
    if (OwnsVisibilityNotifier(rid)) {
        return RSE::INSTANCE_VISIBLITY_NOTIFIER;
    }

    return RSE::INSTANCE_NONE;
}

bool Utilities::Free(Core::Rid rid) {
    // The light storage's (checkpoint 3) is asked first.
    if (m_MaterialStorage.Free(rid)) {
        return true;
    } else if (m_MeshStorage.Free(rid)) {
        return true;
        // The particles storage's (checkpoint 6).
    } else if (m_TextureStorage.Free(rid)) {
        return true;
        // The voxel GI (checkpoint 4) and the fog volumes (checkpoint 4).
    } else if (OwnsVisibilityNotifier(rid)) {
        VisibilityNotifierFree(rid);
        return true;
    } else {
        return false;
    }
}

/* DEPENDENCIES */

void Utilities::BaseUpdateDependency(Core::Rid base, DependencyTracker *instance) {
    if (m_MeshStorage.OwnsMesh(base)) {
        Dependency *dependency = m_MeshStorage.MeshGetDependency(base);
        instance->UpdateDependency(dependency);
    } else if (m_MeshStorage.OwnsMultimesh(base)) {
        Dependency *dependency = m_MeshStorage.MultimeshGetDependency(base);
        instance->UpdateDependency(dependency);

        Core::Rid mesh = m_MeshStorage.MultimeshGetMesh(base);
        if (mesh.IsValid()) {
            BaseUpdateDependency(mesh, instance);
        }
        // The reflection probes (checkpoint 3), the decals (checkpoint 6), the voxel GI (checkpoint 4), the lightmaps
        // and the lights (checkpoint 3), the particles and their collisions (checkpoint 6) and the fog volumes
        // (checkpoint 4), in Godot's order between these.
    } else if (OwnsVisibilityNotifier(base)) {
        VisibilityNotifier *vn = GetVisibilityNotifier(base);
        instance->UpdateDependency(&vn->dependency);
    }
}

/* VISIBILITY NOTIFIER */

Core::Rid Utilities::VisibilityNotifierAllocate() { return m_VisibilityNotifierOwner.AllocateRid(); }

void Utilities::VisibilityNotifierInitialize(Core::Rid notifier) { m_VisibilityNotifierOwner.InitializeRid(notifier); }

void Utilities::VisibilityNotifierFree(Core::Rid notifier) {
    VisibilityNotifier *vn = m_VisibilityNotifierOwner.GetOrNull(notifier);
    vn->dependency.DeletedNotify(notifier);
    m_VisibilityNotifierOwner.Free(notifier);
}

void Utilities::VisibilityNotifierSetAabb(Core::Rid notifier, const Math::AABB &aabb) {
    VisibilityNotifier *vn = m_VisibilityNotifierOwner.GetOrNull(notifier);
    RUNIC_ERR_FAIL_NULL(vn);
    vn->aabb = aabb;
    vn->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
}

void Utilities::VisibilityNotifierSetCallbacks(Core::Rid notifier, const std::function<void()> &enterCallbable,
                                               const std::function<void()> &exitCallable) {
    VisibilityNotifier *vn = m_VisibilityNotifierOwner.GetOrNull(notifier);
    RUNIC_ERR_FAIL_NULL(vn);
    vn->enterCallback = enterCallbable;
    vn->exitCallback = exitCallable;
}

Math::AABB Utilities::VisibilityNotifierGetAabb(Core::Rid notifier) const {
    const VisibilityNotifier *vn = m_VisibilityNotifierOwner.GetOrNull(notifier);
    RUNIC_ERR_FAIL_NULL_V(vn, Math::AABB());
    return vn->aabb;
}

void Utilities::VisibilityNotifierCall(Core::Rid notifier, bool enter, bool deferred) {
    VisibilityNotifier *vn = m_VisibilityNotifierOwner.GetOrNull(notifier);
    RUNIC_ERR_FAIL_NULL(vn);

    // Callable::call_deferred: the sink, or at once without one (D116).
    auto callDeferred = [this](const std::function<void()> &callback) {
        if (m_CallDeferred) {
            m_CallDeferred(callback);
        } else {
            callback();
        }
    };

    if (enter) {
        if (vn->enterCallback) {
            if (deferred) {
                callDeferred(vn->enterCallback);
            } else {
                vn->enterCallback();
            }
        }
    } else {
        if (vn->exitCallback) {
            if (deferred) {
                callDeferred(vn->exitCallback);
            } else {
                vn->exitCallback();
            }
        }
    }
}

/* TIMING */

void Utilities::CaptureTimestampsBegin() { m_Device.CaptureTimestamp(kFrameBeginTimestamp); }

void Utilities::CaptureTimestamp(const std::string &name) { m_Device.CaptureTimestamp(name); }

std::uint32_t Utilities::GetCapturedTimestampsCount() const { return m_Device.GetCapturedTimestampsCount(); }

std::uint64_t Utilities::GetCapturedTimestampsFrame() const { return m_Device.GetCapturedTimestampsFrame(); }

std::uint64_t Utilities::GetCapturedTimestampGpuTime(std::uint32_t index) const {
    return m_Device.GetCapturedTimestampGpuTime(index);
}

std::uint64_t Utilities::GetCapturedTimestampCpuTime(std::uint32_t index) const {
    return m_Device.GetCapturedTimestampCpuTime(index);
}

std::string Utilities::GetCapturedTimestampName(std::uint32_t index) const {
    return m_Device.GetCapturedTimestampName(index);
}

/* MISC */

void Utilities::UpdateDirtyResources() {
    m_MaterialStorage.UpdateGlobalShaderUniforms(); // must do before materials, so it can queue them for update
    m_MaterialStorage.UpdateQueuedMaterials();
    m_MeshStorage.UpdateDirtyMultimeshes();
    // The mesh storage's _update_dirty_skeletons (checkpoint 6), the texture storage's decal_atlas_redraw_textures and
    // update_decal_atlas (checkpoint 6) and update_area_light_atlas (checkpoint 3).
}

bool Utilities::HasOsFeature(const std::string &feature) const {
    // Godot returns false without a device; the utilities always have one here.

    if (feature == kFeatureRgtc &&
        m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc5UnormBlock, TextureUsage::Sampling)) {
        return true;
    }

    // Godot skips s3tc on Android and Apple's embedded platforms, which Runic does not build for.
    if (feature == kFeatureS3tc &&
        m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc1RgbUnormBlock, TextureUsage::Sampling)) {
        return true;
    }

    if (feature == kFeatureBptc &&
        m_Device.TextureIsFormatSupportedForUsage(DataFormat::Bc7UnormBlock, TextureUsage::Sampling)) {
        return true;
    }

    if (feature == kFeatureEtc2 &&
        m_Device.TextureIsFormatSupportedForUsage(DataFormat::Etc2R8G8B8UnormBlock, TextureUsage::Sampling)) {
        return true;
    }

    if (feature == kFeatureAstc &&
        m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc4x4UnormBlock, TextureUsage::Sampling)) {
        return true;
    }

    if (feature == kFeatureAstcHdr &&
        m_Device.TextureIsFormatSupportedForUsage(DataFormat::Astc4x4SfloatBlock, TextureUsage::Sampling)) {
        return true;
    }

    return false;
}

void Utilities::UpdateMemoryInfo() {
    m_TextureMemCache = m_Device.GetMemoryUsage(MemoryType::Textures);
    m_BufferMemCache = m_Device.GetMemoryUsage(MemoryType::Buffers);
    m_TotalMemCache = m_Device.GetMemoryUsage(MemoryType::Total);
}

std::uint64_t Utilities::GetRenderingInfo(RSE::RenderingInfo info) {
    if (info == RSE::RENDERING_INFO_TEXTURE_MEM_USED) {
        return m_TextureMemCache;
    } else if (info == RSE::RENDERING_INFO_BUFFER_MEM_USED) {
        return m_BufferMemCache;
    } else if (info == RSE::RENDERING_INFO_VIDEO_MEM_USED) {
        return m_TotalMemCache;
    }
    return 0;
}

std::string Utilities::GetVideoAdapterName() const { return m_Device.GetDeviceName(); }

std::string Utilities::GetVideoAdapterVendor() const { return m_Device.GetDeviceVendorName(); }

DeviceKind Utilities::GetVideoAdapterType() const { return m_Device.GetDeviceType(); }

std::string Utilities::GetVideoAdapterApiVersion() const { return m_Device.GetDeviceApiVersion(); }

Math::IVec2 Utilities::GetMaximumViewportSize() const {
    RenderingDevice &device = m_Device;

    int maxX = int(device.LimitGet(Limit::MaxViewportDimensionsX));
    int maxY = int(device.LimitGet(Limit::MaxViewportDimensionsY));
    return Math::IVec2(maxX, maxY);
}

std::uint32_t Utilities::GetMaximumShaderVaryings() const {
    return std::uint32_t(m_Device.LimitGet(Limit::MaxShaderVaryings));
}

std::uint64_t Utilities::GetMaximumUniformBufferSize() const { return m_Device.LimitGet(Limit::MaxUniformBufferSize); }

} // namespace Runic::Renderer::Detail
