// The occlusion culling's private state its tests read (OcclusionCullTests, RendererViewportTests, SceneCullTests): the
// buffer's mips and frame, the jitter, a scenario's commit, instances, instance transforms and scenes, Embree's device
// and the build quality.
#pragma once

#include "Scene/RaycastOcclusionCull.hpp"
#include "Scene/RendererSceneOcclusionCull.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Runic::Renderer::Detail {

struct OcclusionCullTestAccess {
    using HZBuffer = RendererSceneOcclusionCull::HZBuffer;

    static const std::vector<Math::IVec2> &Sizes(const HZBuffer &buffer) { return buffer.m_Sizes; }
    static float *Mip(HZBuffer &buffer, std::size_t mip) { return buffer.m_Mips[mip]; }
    static std::uint64_t OcclusionFrame(const HZBuffer &buffer) { return buffer.m_OcclusionFrame; }

    static Math::Vec2 Jitter(RaycastOcclusionCull &cull, const Math::Rect &rect, const Math::IVec2 &bufferSize) {
        return cull.GetJitter(rect, bufferSize);
    }
    static bool CommitStarted(RaycastOcclusionCull &cull, Core::Rid scenario) {
        return cull.m_Scenarios.at(scenario).commitStarted;
    }
    // Waits until a scenario's commit jobs have run, as a later frame finds them (they run at once without a pool).
    static void FinishCommit(RaycastOcclusionCull &cull, Core::Rid scenario) {
        auto &found = cull.m_Scenarios.at(scenario);
        if (cull.m_Context.workerPool != nullptr) {
            cull.m_Context.workerPool->Wait(found.commitJobs);
        }
    }
    static int CurrentScene(RaycastOcclusionCull &cull, Core::Rid scenario) {
        return cull.m_Scenarios.at(scenario).currentSceneIdx;
    }
    static std::size_t InstanceCount(RaycastOcclusionCull &cull, Core::Rid scenario) {
        return cull.m_Scenarios.at(scenario).instances.size();
    }
    static bool HasScenario(const RaycastOcclusionCull &cull, Core::Rid scenario) {
        return cull.m_Scenarios.contains(scenario);
    }
    // The transform an occluder instance was given (SceneCullTests: the occluders' one float space, D161).
    static const Math::Mat4 &InstanceTransform(const RaycastOcclusionCull &cull, Core::Rid scenario,
                                               Core::Rid instance) {
        return cull.m_Scenarios.at(scenario).instances.at(instance).xform;
    }
    static bool HasDevice(const RaycastOcclusionCull &cull) { return cull.m_EbrDevice != nullptr; }
    static std::uint32_t EmbreeThreads(const RaycastOcclusionCull &cull) { return cull.m_EmbreeThreads; }
    static RSE::ViewportOcclusionCullingBuildQuality BuildQuality(const RaycastOcclusionCull &cull) {
        return cull.m_BuildQuality;
    }
};

} // namespace Runic::Renderer::Detail
