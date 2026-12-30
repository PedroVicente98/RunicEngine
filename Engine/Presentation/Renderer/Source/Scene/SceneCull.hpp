#pragma once
/**************************************************************************/
/*  renderer_scene_cull.cpp                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_cull.cpp; rewritten in Runic types.
// RendererSceneCull's part of a frame (REN-3): the camera's projection, the instances inside its frustum (a frustum
// test per instance stands for Godot's BVH), and for each directional light with a shadow its orthogonal shadow camera
// (_light_instance_setup_directional_shadow) and the instances inside the light's planes. Each instance is drawn
// through its geometry instance, which the forward renderer makes for its mesh (Godot's instance_set_base); what the
// cull returns is those geometry instances, which RenderForwardClustered sorts into its render lists (D129).

#include "Rect.hpp"
#include "Rect2i.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "SceneTypes.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace Runic::Renderer::Detail {

// A shadow cascade (Godot's cull.shadows[i].cascades[j] and the light instance's shadow transform).
struct DirectionalShadow {
    Math::Mat4 projection{1.0f}; // the orthogonal shadow camera
    Math::Mat4 transform{1.0f};  // light space to world
    float zFar = 0.0f;
    float split = 0.0f;
    float shadowTexelSize = 0.0f;
    float biasScale = 0.0f;
    float rangeBegin = 0.0f;
    Math::Vec2 uvScale{0.0f};
    Math::Rect2i atlasRect;   // pixels of the directional shadow atlas
    Math::Rect atlasRectNorm; // the same rectangle in 0..1
    std::vector<RenderGeometryInstance *> casters; // the instances inside the light's planes (Godot's instances)
};

struct RenderLight {
    DirectionalLightSpec spec;
    Math::Mat4 transform{1.0f};
    std::optional<DirectionalShadow> shadow;
};

// What Phase A's cull hands the forward renderer for a frame; Godot's render_scene arguments (the camera data, the
// culled instances and lights) take its place with the frame (step 6, part 4).
struct CulledScene {
    Extent size;
    Math::Mat4 camTransform{1.0f};
    Math::Mat4 camProjection{1.0f};
    EnvironmentSpec environment;
    std::vector<RenderGeometryInstance *> instances; // the visible instances, in instance order (Godot's p_instances)
    std::vector<RenderLight> lights;                 // the directional lights, at most kMaxDirectionalLights
    std::uint32_t visibleInstances = 0;
    std::uint32_t culledInstances = 0;
};

class SceneCull {
  public:
    static constexpr std::uint32_t kMaxDirectionalLights = RendererSceneRender::MAX_DIRECTIONAL_LIGHTS;
    static constexpr std::uint32_t kDirectionalShadowSize =
        4096; // rendering/lights_and_shadows/directional_shadow/size

    // An instance the cull tests: its geometry instance and its bounds in the frame's space (Godot's
    // Instance::transformed_aabb, which set_transform gives the geometry instance too).
    struct Instance {
        RenderGeometryInstance *geometry = nullptr;
        Math::AABB transformedAabb;
    };
    struct Light {
        DirectionalLightSpec spec;
        Math::Mat4 transform{1.0f};
    };

    // The frame's culled scene for a camera over a target of size.
    static CulledScene Cull(const std::vector<Instance> &instances, const std::vector<Light> &lights,
                            const CameraSpec &camera, Extent size, const EnvironmentSpec &environment);

    // instance_set_base for a mesh: what Godot's RendererSceneCull gives a geometry instance it has just made, from
    // the Instance's defaults (no skeleton, no overlay, the mesh's own surface materials, layer 1, the AABB's center as
    // the pivot, a LOD bias of 1, opaque, baked light on and dynamic GI off, no lightmap, no instance uniforms, single
    // sided shadows), with the material override and the transform Phase A's instance has.
    static void SetupGeometryInstance(RenderGeometryInstance &geometry, Core::Rid materialOverride,
                                      const Math::Mat4 &transform, const Math::AABB &aabb);

    // AABB::xform: the box that holds box once transformed (_update_instance's transformed_aabb).
    static Math::AABB TransformedAabb(const Math::Mat4 &transform, const Math::AABB &box);

    // Camera3D's projection (keep height): perspective with the vertical fov.
    static Math::Mat4 CameraProjection(const CameraSpec &camera, Extent size);
};

} // namespace Runic::Renderer::Detail
