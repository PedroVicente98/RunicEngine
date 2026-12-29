/**************************************************************************/
/*  renderer_geometry_instance.cpp                                        */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_geometry_instance.cpp, core/math/basis.cpp (get_scale_abs); rewritten in Runic types.

// Godot's RenderGeometryInstanceBase: the setters, which mark the instance dirty (and its dependencies, for what
// changes them) as Godot's do, and the transform's mirror, non-uniform scale and LOD model scale. Contract:
// RenderGeometryInstance.hpp.

#include "Scene/RenderGeometryInstance.hpp"

#include "Basis.hpp"

#include <algorithm>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

// Below this ratio of the smallest axis scale to the largest, a transform's scale is not uniform.
constexpr double kUniformScaleRatio = 0.999;
// force_alpha's range.
constexpr double kTransparentAlpha = 0.0;
constexpr double kOpaqueAlpha = 1.0;
constexpr int kBasisColumns = 3;

} // namespace

void RenderGeometryInstanceBase::SetSkeleton(Core::Rid skeleton) {
    data->skeleton = skeleton;

    MarkDirty();
    data->dirtyDependencies = true;
}

void RenderGeometryInstanceBase::SetMaterialOverride(Core::Rid materialOverride) {
    data->materialOverride = materialOverride;

    MarkDirty();
    data->dirtyDependencies = true;
}

void RenderGeometryInstanceBase::SetMaterialOverlay(Core::Rid overlay) {
    data->materialOverlay = overlay;

    MarkDirty();
    data->dirtyDependencies = true;
}

void RenderGeometryInstanceBase::SetSurfaceMaterials(const std::vector<Core::Rid> &materials) {
    data->surfaceMaterials = materials;

    MarkDirty();
    data->dirtyDependencies = true;
}

void RenderGeometryInstanceBase::SetMeshInstance(Core::Rid meshInstanceRid) {
    meshInstance = meshInstanceRid;

    MarkDirty();
}

void RenderGeometryInstanceBase::SetTransform(const Math::Mat4 &transformValue, const Math::AABB &aabb,
                                              const Math::AABB &transformedAabbValue) {
    transform = transformValue;
    const Math::Basis basis = Math::Basis::FromMat3(Math::Mat3(transformValue));
    mirror = basis.Determinant() < 0;
    data->aabb = aabb;
    transformedAabb = transformedAabbValue;

    // Basis::get_scale_abs: the length of each column.
    Math::Vec3 modelScaleVec{0.0f};
    for (int column = 0; column < kBasisColumns; ++column) {
        modelScaleVec[column] = Math::Length(basis.Column(column));
    }
    // handle non uniform scale here

    float maxScale = std::max(modelScaleVec.x, std::max(modelScaleVec.y, modelScaleVec.z));
    float minScale = std::min(modelScaleVec.x, std::min(modelScaleVec.y, modelScaleVec.z));
    nonUniformScale = maxScale > 0.0f && double(minScale / maxScale) < kUniformScaleRatio;

    lodModelScale = maxScale;
}

void RenderGeometryInstanceBase::SetPivotData(float sortingOffsetValue, bool useAabbCenterValue) {
    sortingOffset = sortingOffsetValue;
    useAabbCenter = useAabbCenterValue;
}

void RenderGeometryInstanceBase::SetLodBias(float lodBiasValue) { lodBias = lodBiasValue; }

void RenderGeometryInstanceBase::SetLayerMask(std::uint32_t layerMaskValue) { layerMask = layerMaskValue; }

void RenderGeometryInstanceBase::SetFadeRange(bool enableNear, float nearBegin, float nearEnd, bool enableFar,
                                              float farBegin, float farEnd) {
    fadeNear = enableNear;
    fadeNearBegin = nearBegin;
    fadeNearEnd = nearEnd;
    fadeFar = enableFar;
    fadeFarBegin = farBegin;
    fadeFarEnd = farEnd;
}

void RenderGeometryInstanceBase::SetParentFadeAlpha(float alpha) { parentFadeAlpha = alpha; }

void RenderGeometryInstanceBase::SetTransparency(float transparency) {
    // Godot's CLAMP of the double 1.0 - transparency.
    forceAlpha = float(std::clamp(1.0 - double(transparency), kTransparentAlpha, kOpaqueAlpha));
}

void RenderGeometryInstanceBase::SetUseBakedLight(bool enable) {
    data->useBakedLight = enable;

    MarkDirty();
}

void RenderGeometryInstanceBase::SetUseDynamicGi(bool enable) {
    data->useDynamicGi = enable;

    MarkDirty();
}

void RenderGeometryInstanceBase::SetInstanceShaderUniformsOffset(std::int32_t offset) {
    shaderUniformsOffset = offset;

    MarkDirty();
}

void RenderGeometryInstanceBase::SetCastDoubleSidedShadows(bool enable) {
    data->castDoubleSidedShadows = enable;

    MarkDirty();
}

void RenderGeometryInstanceBase::ResetMotionVectors() {}

Math::Mat4 RenderGeometryInstanceBase::GetTransform() { return transform; }

Math::AABB RenderGeometryInstanceBase::GetAabb() { return data->aabb; }

} // namespace Runic::Renderer::Detail
