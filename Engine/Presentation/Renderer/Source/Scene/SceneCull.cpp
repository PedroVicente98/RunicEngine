/**************************************************************************/
/*  light_storage.cpp                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_cull.cpp, servers/rendering/renderer_rd/storage_rd/light_storage.cpp; rewritten in Runic types.
#include "Scene/SceneCull.hpp"

#include "Scene/SceneMath.hpp"

#include <algorithm>
#include <cmath>

namespace Runic::Renderer::Detail {

namespace {

constexpr float kMinShadowRange = 0.001f;        // max_distance stays past the near plane by this
constexpr float kShadowPancakeSize = 20.0f;      // LIGHT_PARAM_SHADOW_PANCAKE_SIZE's default
constexpr float kTexelBorder = 2.0f;             // a texel on each side of the shadow map
constexpr float kSnapTexels = 4.0f;              // the shadow camera moves in steps of 4 texels
constexpr float kFarCasterReach = 1e6f;          // casters beyond the far light plane still count
constexpr float kNonUniformScaleEpsilon = 1e-5f; // Godot's CMP_EPSILON for scale comparisons
constexpr int kSplitCount = 1;                   // LIGHT_DIRECTIONAL_SHADOW_ORTHOGONAL

// A plane Godot's way (normal, d), as a Math::Plane.
Math::Plane MakePlane(const Math::Vec3 &normal, float d) { return Math::Plane{normal, d}; }

// Frustum::intersects_aabb: a box is out when it lies entirely above one of the planes.
bool InsidePlanes(const Math::AABB &box, const std::array<Math::Plane, Math::Frustum::kPlaneCount> &planes) {
    for (const Math::Plane &plane : planes) {
        if (plane.SignedDistance(box.Support(-plane.normal)) > 0.0f) {
            return false;
        }
    }
    return true;
}

Math::AABB TransformedAABB(const Math::Mat4 &transform, const Math::AABB &box) {
    Math::AABB result{Math::TransformPoint(transform, box.Corner(0)), Math::Vec3(0.0f)};
    for (int i = 1; i < kFrustumCornerCount; i++) {
        result = result.Expanded(Math::TransformPoint(transform, box.Corner(i)));
    }
    return result;
}

// _get_directional_shadow_rect: the atlas split among the shadowed lights.
Math::Rect2i DirectionalShadowRect(int size, int shadowCount, int shadowIndex) {
    int splitH = 1;
    int splitV = 1;
    while (splitH * splitV < shadowCount) {
        if (splitH == splitV) {
            splitH <<= 1;
        } else {
            splitV <<= 1;
        }
    }
    Math::Rect2i rect;
    rect.size = {size / splitH, size / splitV};
    rect.position.x = rect.size.x * (shadowIndex % splitH);
    rect.position.y = rect.size.y * (shadowIndex / splitH);
    return rect;
}

// _light_instance_setup_directional_shadow for the orthogonal mode (one split).
// outPlanes: the light's frustum planes, which cull the casters.
DirectionalShadow SetupDirectionalShadow(const SceneCull::Light &light, const Math::Mat4 &camTransform,
                                         const Math::Mat4 &camProjection, float textureSize,
                                         std::array<Math::Plane, Math::Frustum::kPlaneCount> &outPlanes) {
    const Math::Mat4 lightTransform = Orthonormalized(light.transform); // scale does not count on lights
    float maxDistance = ZFar(camProjection);
    const float shadowMax = light.spec.shadowMaxDistance;
    if (shadowMax > 0.0f) {
        maxDistance = std::min(shadowMax, maxDistance);
    }
    maxDistance = std::max(maxDistance, ZNear(camProjection) + kMinShadowRange);
    const float minDistance = std::min(ZNear(camProjection), maxDistance);
    const float distances[kSplitCount + 1] = {minDistance, maxDistance};

    DirectionalShadow shadow;
    const int split = 0;
    constexpr bool kFlipFov = true; // the camera keeps its horizontal field of view
    const float aspect = Aspect(camProjection);
    const float fov = Fov(camProjection); // horizontal: set_perspective keeps it with flip_fov
    const Math::Mat4 cameraMatrix = Perspective(fov, aspect, distances[split], distances[split + 1], kFlipFov);
    const std::array<Math::Vec3, kFrustumCornerCount> endpoints = Endpoints(cameraMatrix, camTransform);

    const Math::Vec3 xVec = Math::Normalize(Math::Vec3(lightTransform[0]));
    const Math::Vec3 yVec = Math::Normalize(Math::Vec3(lightTransform[1]));
    const Math::Vec3 zVec = Math::Normalize(Math::Vec3(lightTransform[2]));
    float xMin = 0.0f, xMax = 0.0f, yMin = 0.0f, yMax = 0.0f, zMin = 0.0f, zMax = 0.0f;
    for (int j = 0; j < kFrustumCornerCount; j++) {
        const float dX = Math::Dot(xVec, endpoints[j]);
        const float dY = Math::Dot(yVec, endpoints[j]);
        const float dZ = Math::Dot(zVec, endpoints[j]);
        xMin = (j == 0 || dX < xMin) ? dX : xMin;
        xMax = (j == 0 || dX > xMax) ? dX : xMax;
        yMin = (j == 0 || dY < yMin) ? dY : yMin;
        yMax = (j == 0 || dY > yMax) ? dY : yMax;
        zMin = (j == 0 || dZ < zMin) ? dZ : zMin;
        zMax = (j == 0 || dZ > zMax) ? dZ : zMax;
    }
    Math::Vec3 center(0.0f);
    for (const Math::Vec3 &endpoint : endpoints) {
        center += endpoint;
    }
    center /= float(kFrustumCornerCount);
    float radius = 0.0f;
    for (const Math::Vec3 &endpoint : endpoints) {
        radius = std::max(radius, Math::Length(center - endpoint));
    }
    radius *= textureSize / (textureSize - kTexelBorder); // add a texel by each side
    const float zMinCam = Math::Dot(zVec, center) - radius;
    // Stage A's lights have no angular size: no soft shadow expansion.
    const float unit = radius * kSnapTexels / textureSize;
    const float xMaxCam = float(Snapped(Math::Dot(xVec, center) + radius, unit));
    const float xMinCam = float(Snapped(Math::Dot(xVec, center) - radius, unit));
    const float yMaxCam = float(Snapped(Math::Dot(yVec, center) + radius, unit));
    const float yMinCam = float(Snapped(Math::Dot(yVec, center) - radius, unit));

    outPlanes = {
        MakePlane(xVec, xMax),
        MakePlane(-xVec, -xMin),
        MakePlane(yVec, yMax),
        MakePlane(-yVec, -yMin),
        MakePlane(zVec, zMax + kFarCasterReach),
        MakePlane(-zVec, -zMin),
    };
    zMax = Math::Dot(zVec, center) + radius + kShadowPancakeSize;

    const float halfX = (xMaxCam - xMinCam) * kHalf;
    const float halfY = (yMaxCam - yMinCam) * kHalf;
    shadow.projection = Orthogonal(-halfX, halfX, -halfY, halfY, 0.0f, zMax - zMinCam);
    shadow.uvScale = {1.0f / (xMaxCam - xMinCam), 1.0f / (yMaxCam - yMinCam)};
    shadow.transform = lightTransform;
    shadow.transform[3] = Math::Vec4(xVec * (xMinCam + halfX) + yVec * (yMinCam + halfY) + zVec * zMax, 1.0f);
    shadow.zFar = zMax - zMinCam;
    shadow.split = distances[split + 1];
    shadow.shadowTexelSize = radius * 2.0f / textureSize;
    shadow.biasScale = zMax - zMinCam;
    shadow.rangeBegin = zMax - Math::Dot(zVec, Math::Vec3(camTransform[3]));
    return shadow;
}

bool NonUniformScale(const Math::Mat4 &transform) {
    const float x = Math::Length(Math::Vec3(transform[0]));
    const float y = Math::Length(Math::Vec3(transform[1]));
    const float z = Math::Length(Math::Vec3(transform[2]));
    return std::abs(x - y) > kNonUniformScaleEpsilon || std::abs(y - z) > kNonUniformScaleEpsilon;
}

} // namespace

Math::Mat4 SceneCull::CameraProjection(const CameraSpec &camera, Extent size) {
    const float aspect = float(size.width) / float(size.height);
    return Perspective(camera.fovDegrees, aspect, camera.zNear, camera.zFar, false);
}

CulledScene SceneCull::Cull(MeshStorage &meshes, const std::vector<Instance> &instances,
                            const std::vector<Light> &lights, const CameraSpec &camera, Extent size,
                            const EnvironmentSpec &environment, const MaterialResolver &materials) {
    CulledScene data;
    data.size = size;
    data.environment = environment;
    data.camTransform = camera.transform;
    data.camProjection = CameraProjection(camera, size);
    const Math::Frustum frustum = Math::Frustum::FromViewProjection(
        data.camProjection * AffineInverse(camera.transform), Math::ClipDepth::MinusOneToOne);

    // _geometry_instance_add_surface: each surface with its material (the override, the surface's,
    // else the default); the opaque ones in out, the others in alpha (none for a shadow pass).
    const Math::Vec3 cameraOrigin(camera.transform[3]);
    std::vector<RenderSurface> *const kShadowPass = nullptr; // a shadow pass has no alpha list
    auto surfacesOf = [&](const Instance &instance, const Math::AABB &aabb, std::vector<RenderSurface> &out,
                          std::vector<RenderSurface> *alpha) {
        const bool shadowPass = alpha == nullptr;
        const Math::Mat4 &t = instance.transform; // the basis's determinant, as a triple product
        const bool mirror = Math::Dot(Math::Cross(Math::Vec3(t[0]), Math::Vec3(t[1])), Math::Vec3(t[2])) < 0.0f;
        const bool nonUniform = NonUniformScale(instance.transform);
        // _fill_render_list: the distance from the camera to the transformed bounds' center.
        const float depth = Math::Length(TransformedAABB(instance.transform, aabb).Center() - cameraOrigin);
        // _geometry_instance_update: the mesh's surfaces and their materials (mesh_get_surface_count_and_materials).
        std::uint32_t surfaceCount = 0;
        const Core::Rid *surfaceMaterials = meshes.MeshGetSurfaceCountAndMaterials(instance.mesh, surfaceCount);
        for (std::uint32_t j = 0; j < surfaceCount; j++) {
            const MaterialId chosen =
                instance.materialOverride ? instance.materialOverride : MaterialId{surfaceMaterials[j].GetId()};
            SceneShaderForwardClustered::MaterialData *material = materials(chosen);
            if (material == nullptr) {
                material = materials(MaterialId{}); // a freed material: the default one
            }
            if (material == nullptr) {
                continue;
            }
            const RenderSurface element{
                meshes.MeshGetSurface(instance.mesh, j), material, instance.transform, mirror, nonUniform, depth};
            if (material->shaderData->UsesAlphaPass()) {
                if (!shadowPass) {
                    alpha->push_back(element);
                }
                continue;
            }
            if (shadowPass && !material->shaderData->CastsShadows()) {
                continue;
            }
            out.push_back(element);
        }
    };

    // The instances' bounds (the mesh storage's mesh_get_aabb), none for a mesh the storage no longer owns.
    std::vector<std::optional<Math::AABB>> bounds(instances.size());
    for (std::size_t i = 0; i < instances.size(); i++) {
        if (meshes.OwnsMesh(instances[i].mesh)) {
            bounds[i] = meshes.MeshGetAabb(instances[i].mesh);
        }
    }
    for (std::size_t i = 0; i < instances.size(); i++) {
        if (!bounds[i]) {
            continue;
        }
        if (frustum.Intersects(TransformedAABB(instances[i].transform, *bounds[i]))) {
            data.visibleInstances++;
            surfacesOf(instances[i], *bounds[i], data.opaque, &data.alpha);
        } else {
            data.culledInstances++;
        }
    }

    int shadowCount = 0;
    for (std::size_t i = 0; i < lights.size() && i < kMaxDirectionalLights; i++) {
        shadowCount += lights[i].spec.shadow ? 1 : 0;
    }
    int shadowIndex = 0;
    for (std::size_t i = 0; i < lights.size() && i < kMaxDirectionalLights; i++) {
        RenderLight light{lights[i].spec, lights[i].transform, std::nullopt};
        if (lights[i].spec.shadow) {
            const Math::Rect2i rect = DirectionalShadowRect(int(kDirectionalShadowSize), shadowCount, shadowIndex);
            // get_directional_light_shadow_size: the first rect's larger side.
            const Math::Rect2i first = DirectionalShadowRect(int(kDirectionalShadowSize), shadowCount, 0);
            const float textureSize = float(std::max(first.size.x, first.size.y));
            std::array<Math::Plane, Math::Frustum::kPlaneCount> planes;
            DirectionalShadow shadow =
                SetupDirectionalShadow(lights[i], data.camTransform, data.camProjection, textureSize, planes);
            shadow.atlasRect = rect;
            const float atlasSize = float(kDirectionalShadowSize);
            shadow.atlasRectNorm = {{float(rect.position.x) / atlasSize, float(rect.position.y) / atlasSize},
                                    {float(rect.size.x) / atlasSize, float(rect.size.y) / atlasSize}};
            for (std::size_t j = 0; j < instances.size(); j++) {
                if (bounds[j] && InsidePlanes(TransformedAABB(instances[j].transform, *bounds[j]), planes)) {
                    surfacesOf(instances[j], *bounds[j], shadow.casters, kShadowPass);
                }
            }
            light.shadow = std::move(shadow);
            shadowIndex++;
        }
        data.lights.push_back(std::move(light));
    }
    return data;
}

} // namespace Runic::Renderer::Detail
