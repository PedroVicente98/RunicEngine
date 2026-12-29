#pragma once
/**************************************************************************/
/*  utilities.h                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/utilities.h; rewritten in Runic types.
// Godot's RendererRD::Utilities: what an instance's base is, freeing any storage's RID, an instance's dependencies on
// its base, the visibility notifiers, the device's timestamps, the per-frame update of the storages' dirty resources,
// and what the device offers (formats, memory, adapter, limits). A storage over the device and the storages it is
// given (no singletons, D109). Godot's Callable is a std::function; its call_deferred goes to a sink the program gives
// (its main thread's queue: D116), and runs at once without one. The storages of later checkpoints (lights, reflection
// probes and lightmaps: 3; voxel GI and fog volumes: 4; decals, particles and skeletons: 6) are named in place in each
// function. Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "Storage/RendererUtilities.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace Runic::Renderer::Detail {

class RenderingDevice;
class MaterialStorage;
class MeshStorage;
class TextureStorage;

/* VISIBILITY NOTIFIER */

struct VisibilityNotifier {
    Math::AABB aabb;
    std::function<void()> enterCallback;
    std::function<void()> exitCallback;
    Dependency dependency;
};

class Utilities : public RendererUtilities {
  private:
    RenderingDevice &m_Device;
    TextureStorage &m_TextureStorage;
    MaterialStorage &m_MaterialStorage;
    MeshStorage &m_MeshStorage;

    /* VISIBILITY NOTIFIER */

    mutable Core::RidOwner<VisibilityNotifier> m_VisibilityNotifierOwner;

    // Godot's Callable::call_deferred: the program's main thread queue (D116).
    std::function<void(std::function<void()>)> m_CallDeferred;

    /* MISC */

    // keep cached since it can be called form any thread
    std::uint64_t m_TextureMemCache = 0;
    std::uint64_t m_BufferMemCache = 0;
    std::uint64_t m_TotalMemCache = 0;

  public:
    Utilities(RenderingDevice &device, TextureStorage &textureStorage, MaterialStorage &materialStorage,
              MeshStorage &meshStorage);
    ~Utilities() override;
    Utilities(const Utilities &) = delete;
    Utilities &operator=(const Utilities &) = delete;

    // Where a deferred visibility notifier callback goes (Godot's MessageQueue, flushed on the main thread).
    void SetCallDeferredSink(std::function<void(std::function<void()>)> callDeferred) {
        m_CallDeferred = std::move(callDeferred);
    }

    /* INSTANCES */

    RSE::InstanceType GetBaseType(Core::Rid rid) const override;
    bool Free(Core::Rid rid) override;

    /* DEPENDENCIES */

    void BaseUpdateDependency(Core::Rid base, DependencyTracker *instance) override;

    /* VISIBILITY NOTIFIER */

    VisibilityNotifier *GetVisibilityNotifier(Core::Rid rid) { return m_VisibilityNotifierOwner.GetOrNull(rid); }
    bool OwnsVisibilityNotifier(Core::Rid rid) const { return m_VisibilityNotifierOwner.Owns(rid); }

    Core::Rid VisibilityNotifierAllocate() override;
    void VisibilityNotifierInitialize(Core::Rid notifier) override;
    void VisibilityNotifierFree(Core::Rid notifier) override;

    void VisibilityNotifierSetAabb(Core::Rid notifier, const Math::AABB &aabb) override;
    void VisibilityNotifierSetCallbacks(Core::Rid notifier, const std::function<void()> &enterCallbable,
                                        const std::function<void()> &exitCallable) override;

    Math::AABB VisibilityNotifierGetAabb(Core::Rid notifier) const override;
    void VisibilityNotifierCall(Core::Rid notifier, bool enter, bool deferred) override;

    /* TIMING */

    void CaptureTimestampsBegin() override;
    void CaptureTimestamp(const std::string &name) override;
    std::uint32_t GetCapturedTimestampsCount() const override;
    std::uint64_t GetCapturedTimestampsFrame() const override;
    std::uint64_t GetCapturedTimestampGpuTime(std::uint32_t index) const override;
    std::uint64_t GetCapturedTimestampCpuTime(std::uint32_t index) const override;
    std::string GetCapturedTimestampName(std::uint32_t index) const override;

    /* MISC */

    void UpdateDirtyResources() override;
    void SetDebugGenerateWireframes(bool /*generate*/) override {}

    bool HasOsFeature(const std::string &feature) const override;

    void UpdateMemoryInfo() override;

    std::uint64_t GetRenderingInfo(RSE::RenderingInfo info) override;

    std::string GetVideoAdapterName() const override;
    std::string GetVideoAdapterVendor() const override;
    DeviceKind GetVideoAdapterType() const override;
    std::string GetVideoAdapterApiVersion() const override;

    Math::IVec2 GetMaximumViewportSize() const override;
    std::uint32_t GetMaximumShaderVaryings() const override;
    std::uint64_t GetMaximumUniformBufferSize() const override;
};

} // namespace Runic::Renderer::Detail
