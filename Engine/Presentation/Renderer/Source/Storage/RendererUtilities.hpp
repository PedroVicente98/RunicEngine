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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/utilities.h; rewritten in Runic types.

// Godot's storage utilities, whole: Dependency (what an instance depends on: a mesh, a material, a skeleton... tells
// its trackers when it changes or is deleted), DependencyTracker (an instance's side of it) and RendererUtilities, the
// interface the storage's utilities implement (RendererRD::Utilities, Storage/Utilities.hpp). Godot's HashMap and
// HashSet are std::unordered_map and std::unordered_set: Godot's iterate in insertion order and these do not, so only
// the order in which trackers hear of a change differs. Godot's Callable is a std::function, its String a std::string,
// its Size2i a Math::IVec2. Godot's TIMESTAMP_BEGIN and RENDER_TIMESTAMP read RSG::utilities; here they take the
// utilities (no globals). Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Math.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace Runic::Renderer::Detail {

class DependencyTracker;

class Dependency {
  public:
    enum DependencyChangedNotification {
        DEPENDENCY_CHANGED_AABB,
        DEPENDENCY_CHANGED_MATERIAL,
        DEPENDENCY_CHANGED_MESH,
        DEPENDENCY_CHANGED_MULTIMESH,
        DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES,
        DEPENDENCY_CHANGED_PARTICLES,
        DEPENDENCY_CHANGED_PARTICLES_INSTANCES,
        DEPENDENCY_CHANGED_DECAL,
        DEPENDENCY_CHANGED_SKELETON_DATA,
        DEPENDENCY_CHANGED_SKELETON_BONES,
        DEPENDENCY_CHANGED_LIGHT,
        DEPENDENCY_CHANGED_LIGHT_SOFT_SHADOW_AND_PROJECTOR,
        DEPENDENCY_CHANGED_REFLECTION_PROBE,
        DEPENDENCY_CHANGED_CULL_MASK,
    };

    void ChangedNotify(DependencyChangedNotification notification);
    void DeletedNotify(const Core::Rid &rid);

    ~Dependency();

  private:
    friend class DependencyTracker;
    std::unordered_map<DependencyTracker *, std::uint32_t> m_Instances;
};

class DependencyTracker {
  public:
    void *userdata = nullptr;
    typedef void (*ChangedCallback)(Dependency::DependencyChangedNotification, DependencyTracker *);
    typedef void (*DeletedCallback)(const Core::Rid &, DependencyTracker *);

    ChangedCallback changedCallback = nullptr;
    DeletedCallback deletedCallback = nullptr;

    void UpdateBegin() { // call before updating dependencies
        m_InstanceVersion++;
    }

    void UpdateDependency(
        Dependency *dependency) { // called internally, can't be used directly, use update functions in Storage
        m_Dependencies.insert(dependency);
        dependency->m_Instances[this] = m_InstanceVersion;
    }

    void UpdateEnd(); // call after updating dependencies

    void Clear() { // clear all dependencies
        for (Dependency *e : m_Dependencies) {
            Dependency *dep = e;
            dep->m_Instances.erase(this);
        }
        m_Dependencies.clear();
    }

    ~DependencyTracker() { Clear(); }

  private:
    friend class Dependency;
    std::uint32_t m_InstanceVersion = 0;
    std::unordered_set<Dependency *> m_Dependencies;
};

class RendererUtilities {
  public:
    virtual ~RendererUtilities() {}

    /* INSTANCES */

    virtual RSE::InstanceType GetBaseType(Core::Rid rid) const = 0;
    virtual bool Free(Core::Rid rid) = 0;

    /* DEPENDENCIES */

    virtual void BaseUpdateDependency(Core::Rid base, DependencyTracker *instance) = 0;

    /* VISIBILITY NOTIFIER */

    virtual Core::Rid VisibilityNotifierAllocate() = 0;
    virtual void VisibilityNotifierInitialize(Core::Rid notifier) = 0;
    virtual void VisibilityNotifierFree(Core::Rid notifier) = 0;

    virtual void VisibilityNotifierSetAabb(Core::Rid notifier, const Math::AABB &aabb) = 0;
    virtual void VisibilityNotifierSetCallbacks(Core::Rid notifier, const std::function<void()> &enterCallbable,
                                                const std::function<void()> &exitCallable) = 0;

    virtual Math::AABB VisibilityNotifierGetAabb(Core::Rid notifier) const = 0;
    virtual void VisibilityNotifierCall(Core::Rid notifier, bool enter, bool deferred) = 0;

    /* TIMING */

    bool capturingTimestamps = false;

#define RUNIC_TIMESTAMP_BEGIN(m_utilities)                                                                             \
    {                                                                                                                  \
        if ((m_utilities).capturingTimestamps)                                                                         \
            (m_utilities).CaptureTimestampsBegin();                                                                    \
    }

#define RUNIC_RENDER_TIMESTAMP(m_utilities, m_text)                                                                    \
    {                                                                                                                  \
        if ((m_utilities).capturingTimestamps)                                                                         \
            (m_utilities).CaptureTimestamp(std::string(m_text));                                                       \
    }

    virtual void CaptureTimestampsBegin() = 0;
    virtual void CaptureTimestamp(const std::string &name) = 0;
    virtual std::uint32_t GetCapturedTimestampsCount() const = 0;
    virtual std::uint64_t GetCapturedTimestampsFrame() const = 0;
    virtual std::uint64_t GetCapturedTimestampGpuTime(std::uint32_t index) const = 0;
    virtual std::uint64_t GetCapturedTimestampCpuTime(std::uint32_t index) const = 0;
    virtual std::string GetCapturedTimestampName(std::uint32_t index) const = 0;

    /* MISC */

    virtual void UpdateDirtyResources() = 0;
    virtual void SetDebugGenerateWireframes(bool generate) = 0;

    virtual bool HasOsFeature(const std::string &feature) const = 0;

    virtual void UpdateMemoryInfo() = 0;

    virtual std::uint64_t GetRenderingInfo(RSE::RenderingInfo info) = 0;
    virtual std::string GetVideoAdapterName() const = 0;
    virtual std::string GetVideoAdapterVendor() const = 0;
    virtual DeviceKind GetVideoAdapterType() const = 0;
    virtual std::string GetVideoAdapterApiVersion() const = 0;

    virtual Math::IVec2 GetMaximumViewportSize() const = 0;
    virtual std::uint32_t GetMaximumShaderVaryings() const = 0;
    virtual std::uint64_t GetMaximumUniformBufferSize() const = 0;
};

} // namespace Runic::Renderer::Detail
