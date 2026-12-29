#pragma once
/**************************************************************************/
/*  renderer_geometry_instance.h                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_geometry_instance.h; rewritten in Runic types.

// Godot's RenderGeometryInstance, the interface the scene cull drives a renderer's geometry instance through (its
// materials, transform, LOD, fade, GI and pairings), and RenderGeometryInstanceBase, the part every renderer shares:
// the settings it keeps and its rarely used data. The forward renderer's geometry instances derive from it (step 6,
// part 3); the scene cull, checkpoint 2's, drives them. It comes with step 6, part 2, ahead of checkpoint 2: the scene
// renderer's interface and the forward renderer need it. A Godot Transform3D is a Math::Mat4 (SceneMath.hpp), its
// Rect2 a Math::Rect, its Vector a std::vector; the base's data is owned by a std::unique_ptr where Godot allocates
// and frees it by hand. Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Color.hpp"
#include "Math.hpp"
#include "Rect.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "Storage/RendererUtilities.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace Runic::Renderer::Detail {

// API definition for our RenderGeometryInstance class so we can expose this through GDExtension in the near future
class RenderGeometryInstance {
  public:
    virtual ~RenderGeometryInstance() {}

    virtual void MarkDirty() = 0;

    virtual void SetSkeleton(Core::Rid skeleton) = 0;
    virtual void SetMaterialOverride(Core::Rid materialOverride) = 0;
    virtual void SetMaterialOverlay(Core::Rid overlay) = 0;
    virtual void SetSurfaceMaterials(const std::vector<Core::Rid> &materials) = 0;
    virtual void SetMeshInstance(Core::Rid meshInstance) = 0;
    virtual void SetTransform(const Math::Mat4 &transform, const Math::AABB &aabb,
                              const Math::AABB &transformedAabb) = 0;
    virtual void SetPivotData(float sortingOffset, bool useAabbCenter) = 0;
    virtual void SetLodBias(float lodBias) = 0;
    virtual void SetLayerMask(std::uint32_t layerMask) = 0;
    virtual void SetFadeRange(bool enableNear, float nearBegin, float nearEnd, bool enableFar, float farBegin,
                              float farEnd) = 0;
    virtual void SetParentFadeAlpha(float alpha) = 0;
    virtual void SetTransparency(float transparency) = 0;
    virtual void SetUseBakedLight(bool enable) = 0;
    virtual void SetUseDynamicGi(bool enable) = 0;
    virtual void SetUseLightmap(Core::Rid lightmapInstance, const Math::Rect &lightmapUvScale,
                                int lightmapSliceIndex) = 0;
    virtual void SetLightmapCapture(const Color *sh9) = 0;
    virtual void SetInstanceShaderUniformsOffset(std::int32_t offset) = 0;
    virtual void SetCastDoubleSidedShadows(bool enable) = 0;

    virtual void ResetMotionVectors() = 0;

    virtual Math::Mat4 GetTransform() = 0;
    virtual Math::AABB GetAabb() = 0;

    virtual void ClearLightInstances() = 0;
    virtual void PairLightInstance(const Core::Rid lightInstance, RSE::LightType lightType,
                                   std::uint32_t placementIdx) = 0;
    virtual void PairReflectionProbeInstances(const Core::Rid *reflectionProbeInstances,
                                              std::uint32_t reflectionProbeInstanceCount) = 0;
    virtual void PairDecalInstances(const Core::Rid *decalInstances, std::uint32_t decalInstanceCount) = 0;
    virtual void PairVoxelGiInstances(const Core::Rid *voxelGiInstances, std::uint32_t voxelGiInstanceCount) = 0;

    virtual void SetSoftshadowProjectorPairing(bool softshadow, bool projector) = 0;
};

// Base implementation of RenderGeometryInstance shared by internal renderers.
class RenderGeometryInstanceBase : public RenderGeometryInstance {
  public:
    static constexpr std::int32_t kNoShaderUniforms = -1; // shader_uniforms_offset of an instance without any

    // setup
    std::uint32_t baseFlags = 0;
    std::uint32_t flagsCache = 0;

    // used during rendering
    float depth = 0.0f;

    Core::Rid meshInstance;

    Math::Mat4 transform{1.0f};
    bool mirror = false;
    Math::AABB transformedAabb;
    bool nonUniformScale = false;
    float lodModelScale = 1.0f;
    float lodBias = 0.0f;
    float sortingOffset = 0.0f;
    bool useAabbCenter = true;

    std::uint32_t layerMask = 1;

    bool fadeNear = false;
    float fadeNearBegin = 0.0f;
    float fadeNearEnd = 0.0f;
    bool fadeFar = false;
    float fadeFarBegin = 0.0f;
    float fadeFarEnd = 0.0f;

    float parentFadeAlpha = 1.0f;
    float forceAlpha = 1.0f;

    std::int32_t shaderUniformsOffset = kNoShaderUniforms;

    struct Data {
        // data used less often goes into regular heap
        Core::Rid base;
        // Godot declares it without a value; the forward renderer sets it when it makes the instance.
        RSE::InstanceType baseType = RSE::INSTANCE_NONE;

        Core::Rid skeleton;
        std::vector<Core::Rid> surfaceMaterials;
        Core::Rid materialOverride;
        Core::Rid materialOverlay;
        Math::AABB aabb;

        bool useBakedLight = false;
        bool useDynamicGi = false;
        bool castDoubleSidedShadows = false;
        bool dirtyDependencies = false;

        DependencyTracker dependencyTracker;
    };

    std::unique_ptr<Data> data;

    void SetSkeleton(Core::Rid skeleton) override;
    void SetMaterialOverride(Core::Rid materialOverride) override;
    void SetMaterialOverlay(Core::Rid overlay) override;
    void SetSurfaceMaterials(const std::vector<Core::Rid> &materials) override;
    void SetMeshInstance(Core::Rid meshInstanceRid) override;
    void SetTransform(const Math::Mat4 &transformValue, const Math::AABB &aabb,
                      const Math::AABB &transformedAabbValue) override;
    void SetPivotData(float sortingOffsetValue, bool useAabbCenterValue) override;
    void SetLodBias(float lodBiasValue) override;
    void SetLayerMask(std::uint32_t layerMaskValue) override;
    void SetFadeRange(bool enableNear, float nearBegin, float nearEnd, bool enableFar, float farBegin,
                      float farEnd) override;
    void SetParentFadeAlpha(float alpha) override;
    void SetTransparency(float transparency) override;
    void SetUseBakedLight(bool enable) override;
    void SetUseDynamicGi(bool enable) override;
    void SetInstanceShaderUniformsOffset(std::int32_t offset) override;
    void SetCastDoubleSidedShadows(bool enable) override;

    void ResetMotionVectors() override;

    Math::Mat4 GetTransform() override;
    Math::AABB GetAabb() override;
};

} // namespace Runic::Renderer::Detail
