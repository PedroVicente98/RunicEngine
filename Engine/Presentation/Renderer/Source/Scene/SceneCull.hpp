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
// test per instance stands for Godot's BVH), each visible surface with the material it draws with, and for each
// directional light with a shadow its orthogonal shadow camera (_light_instance_setup_directional_shadow) and the
// casters inside the light's planes. Opaque surfaces go to the opaque list and the others to the alpha list (REN-4),
// each with its sorting depth. What it returns is what RenderForwardClustered draws.

#include "Rect.hpp"
#include "Rect2i.hpp"
#include "Scene/RendererSceneRender.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "SceneTypes.hpp"
#include "Storage/MeshStorage.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace Runic::Renderer::Detail {

// One surface of one instance, as the render lists hold it.
struct RenderSurface {
    void *surface = nullptr; // the mesh storage's surface (Godot's GeometryInstanceSurfaceDataCache::surface)
    SceneShaderForwardClustered::MaterialData *material = nullptr;
    Math::Mat4 transform{1.0f};
    bool mirror = false;          // the transform turns the surface inside out (a negative determinant)
    bool nonUniformScale = false; // INSTANCE_DATA_FLAGS_NON_UNIFORM_SCALE
    float depth = 0.0f;           // the camera's distance to the bounds' center (the alpha list's order)
    std::int32_t priority = 0;    // the material's render priority: higher draws later in the alpha list
};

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
    std::vector<RenderSurface> casters;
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
    std::vector<RenderSurface> opaque; // the visible opaque surfaces, in instance order
    std::vector<RenderSurface> alpha;  // the visible transparent surfaces, in instance order (sorted when drawn)
    std::vector<RenderLight> lights;   // the directional lights, at most kMaxDirectionalLights
    std::uint32_t visibleInstances = 0;
    std::uint32_t culledInstances = 0;
};

// What RenderSceneDataRD::update_ubo reads for one pass.
struct SceneDataInput {
    Math::Mat4 camProjection{1.0f};
    Math::Mat4 camTransform{1.0f};
    Math::Mat4 mainCamTransform{1.0f};
    bool flipY = true;
    float zNear = 0.0f;
    float zFar = 0.0f;
    float dualParaboloidSide = 0.0f;
    float opaquePrepassThreshold = 0.0f;
    bool shadowPass = false;
    bool pancakeShadows = false;
    std::uint32_t directionalLightCount = 0;
    Math::Vec2 directionalShadowPixelSize{0.0f};
    const EnvironmentSpec *environment = nullptr; // none: a shadow pass (the default clear color's ambient)
    bool opaqueRenderBuffers = false;
    bool unshaded = false; // the unshaded view mode: an ambient light of 1 (REN-4)
};

class SceneCull {
  public:
    static constexpr std::uint32_t kMaxDirectionalLights = RendererSceneRender::MAX_DIRECTIONAL_LIGHTS;
    static constexpr std::uint32_t kDirectionalShadowSize =
        4096; // rendering/lights_and_shadows/directional_shadow/size

    struct Instance {
        Core::Rid mesh; // the mesh storage's; one it no longer owns draws nothing
        Math::Mat4 transform{1.0f};
        MaterialId materialOverride;
    };
    struct Light {
        DirectionalLightSpec spec;
        Math::Mat4 transform{1.0f};
    };
    using MaterialResolver = std::function<SceneShaderForwardClustered::MaterialData *(MaterialId)>;

    // The frame's culled scene for a camera over a target of size, the instances' meshes in meshes.
    static CulledScene Cull(MeshStorage &meshes, const std::vector<Instance> &instances,
                            const std::vector<Light> &lights, const CameraSpec &camera, Extent size,
                            const EnvironmentSpec &environment, const MaterialResolver &materials);

    // Camera3D's projection (keep height): perspective with the vertical fov.
    static Math::Mat4 CameraProjection(const CameraSpec &camera, Extent size);
};

} // namespace Runic::Renderer::Detail
