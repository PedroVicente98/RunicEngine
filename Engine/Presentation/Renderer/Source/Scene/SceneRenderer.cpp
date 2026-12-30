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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_scene_cull.cpp (render_camera, _render_scene and _render_get_environment, for a camera per viewport and one scenario until checkpoint 2), servers/rendering/rendering_server_default.cpp (_init's order and _draw's frame); the rest is Runic's own front of the RenderingServer; rewritten in Runic types.
// Runic::Renderer's scene renderer (REN-3): the handles of the public SceneRenderer and the objects behind them
// (Godot's RenderingServer front of its compositor, storage, viewports and scene). Godot's RenderingServerDefault makes
// the camera attributes, the viewports and the rasterizer, and draws a frame between the rasterizer's begin_frame and
// end_frame; here the facade does, its viewports drawn when Render asks. Until checkpoint 2 brings RendererSceneCull,
// the facade stands for the scene cull's own calls the viewport makes (D136): a camera per viewport holding the
// CameraSpec Render was given, one scenario holding the facade's environment, and render_camera with Phase A's cull
// (cell offsets, the instances synced and culled, the debug layers, the directional lights' stand-in), whose camera
// data it builds and whose previous camera data the viewport keeps. Contract: ARCHITECTURE.md.
#include "SceneRenderer.hpp"

#include "Assert.hpp"
#include "Device/ErrorChecks.hpp"
#include "Log.hpp"
#include "RidOwner.hpp"
#include "Scene/CellOffsets.hpp"
#include "Scene/DebugLayerRenderer.hpp"
#include "Scene/Material.hpp"
#include "Scene/RaycastOcclusionCull.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/RendererCompositorRd.hpp"
#include "Scene/RendererViewport.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneMath.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Scene/ShapeMeshes.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Shaders/ShaderLanguage.hpp"
#include "Shaders/ShaderPreprocessor.hpp"
#include "Shaders/ShaderTypes.hpp"
#include "Storage/HandlePool.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/RenderSceneBuffers.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/SurfaceArrays.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/Utilities.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer {

using Detail::HandlePool;
using Detail::SceneShaderForwardClustered;

namespace {

constexpr std::string_view kErrorArea = "scene renderer";

// The presenter's material (REN-5): Godot's standard lit model with the shape's color, as RunicClient's scene uses.
constexpr const char *kShapeShaderPath = "engine:presenter_shape.gdshader";
constexpr const char *kShapeShaderCode = R"(shader_type spatial;
render_mode blend_mix, depth_draw_opaque, cull_back, diffuse_burley, specular_schlick_ggx;

uniform vec4 albedo : source_color = vec4(1.0);
uniform float roughness : hint_range(0.0, 1.0) = 0.8;

void fragment() {
	ALBEDO = albedo.rgb;
	ROUGHNESS = roughness;
}
)";
constexpr const char *kShapeAlbedo = "albedo";
constexpr float kChannelScale = 1.0f / 255.0f;
// An ImageData: four bytes a pixel (RGBA8), no mipmaps.
constexpr std::size_t kImageDataPixelBytes = 4;
constexpr bool kImageDataMipmaps = false;
constexpr float kOpaque = 1.0f; // shapes draw opaque, whatever their color's alpha
constexpr int kHighWordShift = 32;

// CreateMaterialShader: where a wrong shader_type is reported (its line cannot be told after preprocessing).
constexpr int kShaderTypeLine = 1;

// CreateMesh's surfaces are triangles: three corners each; a tangent is four floats (ARRAY_TANGENT: xyz and the
// binormal's sign).
constexpr std::size_t kTriangleCorners = 3;
constexpr std::size_t kTangentFloats = 4;

// A render cell's diagonal is shorter than two cells: what an instance near a cell's edge can reach past it.
constexpr double kCellReachMarginM = 2.0 * RenderData::kRenderCellSizeM;

// A user's viewport (Godot's Viewport node): active from the start, drawn only when Render asks (its update mode), into
// its render target; Render draws no screen (draw_viewports' swap), BlitRenderTargetToScreen does, with one blit.
constexpr bool kViewportActive = true;
constexpr bool kDrawNoScreens = false;
constexpr int kOneBlit = 1;
// RendererSceneCull::render_camera's camera data for a Camera3D: its cull mask (the 20 layers), its kept height
// (vaspect is KEEP_WIDTH's), no TAA jitter or frame count (a viewport the facade makes has no TAA, so its jitter phase
// count is 0); no reflection probe pass.
constexpr std::uint32_t kCameraCullMask = (1u << 20) - 1;
constexpr bool kCameraVaspect = false;
const Math::Vec2 kNoTaaJitter{0.0f};
constexpr float kNoTaaFrameCount = 0.0f;
constexpr int kNoReflectionProbePass = 0;
// The environment Phase A's EnvironmentSpec describes, as Godot's Environment resource gives it: the background color,
// the ambient light's color (with the resource's sky contribution, 1) and the reflections of the background.
constexpr float kAmbientSkyContribution = 1.0f;
// No viewport or compositor effect that uses motion vectors: what the mesh storage reads once the viewports and the
// compositor storage are going.
constexpr int kNoMotionVectorUsers = 0;
int NoMotionVectorUsers() { return kNoMotionVectorUsers; }

Color ColorOf(RenderData::PackedColor color) {
    return {static_cast<float>(RenderData::RedOf(color)) * kChannelScale,
            static_cast<float>(RenderData::GreenOf(color)) * kChannelScale,
            static_cast<float>(RenderData::BlueOf(color)) * kChannelScale, kOpaque};
}

// A capsule's mesh is made per diameter and height: their bits are its key.
std::uint64_t CapsuleKey(Math::Vec3 size) {
    return (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(size.x)) << kHighWordShift) |
           std::bit_cast<std::uint32_t>(size.y);
}

// Whether the storage made the texture its initializer was given. When it refused (an image it could not convert or
// decompress, data of the wrong size), the RID stays allocated and uninitialized, which the RID owner can neither free
// nor reuse: Godot's RenderingServer leaves it so, and reports it leaked at exit. A placeholder of the same type takes
// the RID here, so that it can be freed.
template <class Placeholder>
bool MadeOrFreed(Detail::TextureStorage &textures, Core::Rid texture, Placeholder placeholder) {
    if (textures.TextureGetRdTexture(texture)) {
        return true;
    }
    placeholder();
    textures.TextureFree(texture);
    return false;
}

RSE::TextureLayeredType ToLayeredType(TextureLayeredType type) {
    switch (type) {
    case TextureLayeredType::Array2D:
        return RSE::TEXTURE_LAYERED_2D_ARRAY;
    case TextureLayeredType::Cubemap:
        return RSE::TEXTURE_LAYERED_CUBEMAP;
    case TextureLayeredType::CubemapArray:
        return RSE::TEXTURE_LAYERED_CUBEMAP_ARRAY;
    }
    return RSE::TEXTURE_LAYERED_2D_ARRAY;
}

} // namespace

struct SceneRenderer::Impl {
    struct Instance {
        MeshId mesh;
        Math::Mat4 transform{1.0f}; // inside its cell
        MaterialId materialOverride;
        RenderData::RenderCell cell; // CreateInstance's: (0, 0, 0)
        // The forward renderer's geometry instance for the mesh (Godot's InstanceGeometryData), made by the first frame
        // that draws the instance, and what it was last given: the mesh, the override, the transform in the frame's
        // space and the mesh's AABB, with the transformed AABB the cull tests.
        Detail::RenderGeometryInstance *geometry = nullptr;
        MeshId geometryMesh;
        MaterialId geometryOverride;
        Math::Mat4 geometryTransform{1.0f};
        Math::AABB geometryAabb;
        Math::AABB geometryTransformedAabb;
    };
    // A shape the presenter made an instance for, as it was last applied (REN-5).
    struct PresentedShape {
        std::uint64_t instance = 0; // the handle in instances
        RenderData::ShapeInstance shape;
        std::uint64_t seen = 0; // the last whole comparison that found it
    };
    struct Light {
        DirectionalLightSpec spec;
        Math::Mat4 transform{1.0f};
    };

    // The compositor (Godot's rasterizer) made and initialized, with the camera attributes its scene renderer reads.
    Impl(RenderDevice &device, std::unique_ptr<Detail::RendererCameraAttributes> madeCameraAttributes,
         std::unique_ptr<Detail::RendererCompositorRd> madeCompositor)
        : device(device), cameraAttributes(std::move(madeCameraAttributes)), compositor(std::move(madeCompositor)),
          textures(compositor->GetTextureStorageRd()), materials(compositor->GetMaterialStorageRd()),
          meshes(compositor->GetMeshStorageRd()), utilities(compositor->GetUtilitiesRd()),
          forward(compositor->GetSceneRd()),
          occlusionCull({&textures, &utilities, &device.GetRenderingDevice().GetEngineFramesDrawn(),
                         device.GetRenderingDevice().GetWorkerPool()}),
          viewport(*compositor, textures, utilities, forward, device.GetRenderingDevice(), occlusionCull),
          userResources(textures, viewport, cameras), userMeshes(meshes), userMaterials(materials),
          resourceServer{materials,
                         textures,
                         utilities,
                         Detail::ShaderIncludeLoader(),
                         device.GetRenderingDevice().GetSpec().editorHint,
                         forward.IsUsingPhysicalLightUnits()},
          baseMaterials(resourceServer), debugLayers(forward, materials, textures, meshes, baseMaterials),
          physicsLayer(forward, materials, textures, meshes, baseMaterials) {
        layersVisible.fill(kLayerVisible);
    }
    // The instances' geometry instances go before the forward renderer that made them and the meshes and materials they
    // depend on (Godot's instances are freed before the scene renderer); the scenario before its owner. The members go
    // after: the users' resources, then the viewports, then the compositor (its finalize, then its storages).
    ~Impl() {
        instances.ForEach([&](std::uint64_t, Instance &instance) { FreeGeometry(instance); });
        // The viewports and the compositor storage go before the mesh storage that reads their counts.
        meshes.SetMotionVectorsSources(NoMotionVectorUsers, NoMotionVectorUsers);
        if (scenarioRid.IsValid()) {
            scenarios.Free(scenarioRid);
        }
        if (environmentRid.IsValid()) {
            forward.Free(environmentRid);
        }
    }
    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;

    // The stand-in's cameras (RendererSceneCull's Camera, checkpoint 2): the CameraSpec Render last gave a viewport's.
    using CameraOwner = Core::RidOwner<CameraSpec, false>;

    // The texture storage's textures and the viewports (each with its camera) the renderer's users made and have not
    // freed (Godot's RenderingServer leaves that to its users): freed when the renderer goes, after the materials and
    // passes that use them, before the viewports' owner and the compositor's storages.
    struct UserResources {
        UserResources(Detail::TextureStorage &storage, Detail::RendererViewport &viewport, CameraOwner &cameras)
            : storage(storage), viewport(viewport), cameras(cameras) {}
        ~UserResources() {
            for (const auto &[viewportRid, camera] : viewports) {
                viewport.Free(viewportRid);
                cameras.Free(camera);
            }
            for (const auto *textures : {&textures2d, &texturesLayered, &textures3d}) {
                for (const Core::Rid &texture : *textures) {
                    storage.Free(texture);
                }
            }
        }
        UserResources(const UserResources &) = delete;
        UserResources &operator=(const UserResources &) = delete;

        Detail::TextureStorage &storage;
        Detail::RendererViewport &viewport;
        CameraOwner &cameras;
        std::unordered_set<Core::Rid, Core::RidHash> textures2d;
        std::unordered_set<Core::Rid, Core::RidHash> texturesLayered;
        std::unordered_set<Core::Rid, Core::RidHash> textures3d;
        std::unordered_map<Core::Rid, Core::Rid, Core::RidHash> viewports; // each with its camera
    };

    // The mesh storage's meshes the renderer's users made (Godot's Mesh resources' RIDs) and have not freed: freed when
    // the renderer goes, after the debug layers' meshes, before the storage.
    struct UserMeshes {
        explicit UserMeshes(Detail::MeshStorage &storage) : storage(storage) {}
        ~UserMeshes() {
            for (const Core::Rid &mesh : meshes) {
                storage.MeshFree(mesh);
            }
        }
        UserMeshes(const UserMeshes &) = delete;
        UserMeshes &operator=(const UserMeshes &) = delete;

        Detail::MeshStorage &storage;
        std::unordered_set<Core::Rid, Core::RidHash> meshes;
    };

    // The material storage's shaders and materials the renderer's users made (Godot's Shader and Material resources'
    // RIDs) and have not freed, each material with its shader: freed when the renderer goes, the materials first,
    // before the scene shader their data belongs to.
    struct UserMaterials {
        explicit UserMaterials(Detail::MaterialStorage &storage) : storage(storage) {}
        ~UserMaterials() {
            for (const auto &[material, shader] : materials) {
                storage.MaterialFree(material);
            }
            for (const Core::Rid &shader : shaders) {
                storage.ShaderFree(shader);
            }
        }
        UserMaterials(const UserMaterials &) = delete;
        UserMaterials &operator=(const UserMaterials &) = delete;

        Detail::MaterialStorage &storage;
        std::unordered_set<Core::Rid> shaders;
        std::unordered_map<Core::Rid, Core::Rid> materials;
    };

    // The members go in reverse order (Godot's RenderingServerDefault::_finish: the rasterizer's finalize, then the
    // viewports, the rasterizer and the camera attributes): the users' materials and shaders before the meshes, the
    // meshes before the textures and viewports, those before the viewports' owner, and all before the compositor, whose
    // finalize frees the texture blit shader and its storages, the camera attributes last. Godot finalizes the
    // rasterizer before it deletes the viewports, whose owner its users have emptied by then; here the users' viewports
    // are freed with their render targets, then their owner goes, then the compositor.
    RenderDevice &device;
    std::unique_ptr<Detail::RendererCameraAttributes> cameraAttributes; // Godot's RSG::camera_attributes
    std::unique_ptr<Detail::RendererCompositorRd> compositor;           // Godot's RSG::rasterizer
    // The compositor's storages and scene renderer (Godot's RSG::texture_storage, material_storage, mesh_storage,
    // utilities and scene_render).
    Detail::TextureStorage &textures;
    Detail::MaterialStorage &materials;
    Detail::MeshStorage &meshes;
    Detail::Utilities &utilities;
    Detail::RenderForwardClustered &forward;
    // Godot's RendererSceneOcclusionCull singleton, which its raycast module makes (initialize_raycast_module) and
    // frees: before the viewports, whose buffers it keeps, after the storages its debug textures are in.
    Detail::RaycastOcclusionCull occlusionCull;
    Detail::RendererViewport viewport; // Godot's RSG::viewport
    // The scene cull's stand-in (D136): the cameras, and the scenarios with their environment.
    CameraOwner cameras;
    Core::RidOwner<Core::Rid, false> scenarios;
    UserResources userResources;
    UserMeshes userMeshes;
    UserMaterials userMaterials;
    // What Godot's scene resources reach through the server's singleton (D142), and BaseMaterial3D's statics, which
    // every BaseMaterial3D made with it shares (Godot's init_shaders and finish_shaders are its life): after the users'
    // materials, before every material Godot's resources make.
    Detail::ResourceServer resourceServer;
    Detail::BaseMaterial3D::Shared baseMaterials;
    Detail::DebugLayerRenderer debugLayers;
    Detail::DebugLayerRenderer physicsLayer; // the physics geometry (slice 11)
    // The users' StandardMaterial3Ds and ORMMaterial3Ds, by their server material: after the shared state they are made
    // with, so they go first.
    std::unordered_map<Core::Rid, std::unique_ptr<Detail::BaseMaterial3D>> baseMaterial3Ds;

    // Godot's get_rid on a BaseMaterial3D a mesh or an instance is given: the material writes its shader if a change
    // waits (as MeshInstance3D::set_material_override and ArrayMesh::surface_set_material ask for it).
    void GetMaterialRid(MaterialId material) {
        if (const auto found = baseMaterial3Ds.find(Core::Rid::FromUint64(material.value));
            found != baseMaterial3Ds.end()) {
            found->second->GetRid();
        }
    }

    HandlePool<Instance> instances;
    HandlePool<Light> lights;
    EnvironmentSpec environment;
    Core::Rid environmentRid; // the scene renderer's environment, as SetEnvironment last described it
    Core::Rid scenarioRid;    // the stand-in's scenario, whose environment is environmentRid
    RenderStats stats;
    std::array<bool, kDebugLayerCount> layersVisible{};
    ViewMode viewMode = ViewMode::Normal;

    // The presenter (REN-5).
    std::unordered_map<std::uint64_t, PresentedShape> presented; // by RenderInstanceId
    std::uint64_t presentedRevision = 0;                         // 0: the empty list
    std::uint64_t comparison = 0;                                // counts whole comparisons
    MaterialShaderId shapeShader;
    std::array<MeshId, RenderData::kShapeKindCount> unitMeshes{};
    std::unordered_map<std::uint64_t, MeshId> capsuleMeshes;
    std::unordered_map<RenderData::PackedColor, MaterialId> shapeMaterials;
    Detail::CellOffsets cellOffsets;
    std::vector<Detail::SceneCull::Instance> visible; // Render's, kept between frames

    static constexpr bool kLayerVisible = true; // every debug layer starts visible

    // A material override as the geometry instance takes it: the material storage's RID (none: the surfaces' own).
    // A material that is not the renderer's users' anymore, or whose shader did not compile, draws as the default
    // material does (_geometry_instance_add_surface).
    static Core::Rid MaterialRid(MaterialId id) { return id ? Core::Rid::FromUint64(id.value) : Core::Rid(); }

    // instance_set_base, instance_geometry_set_material_override and instance_set_transform for a frame: the geometry
    // instance for the instance's mesh (made again when the mesh changed), given the override and the transform in the
    // frame's space when they changed.
    void SyncGeometry(Instance &instance, Core::Rid mesh, const Math::Mat4 &transform) {
        const Math::AABB aabb = meshes.MeshGetAabb(mesh);
        if (instance.geometry == nullptr || instance.geometryMesh != instance.mesh) {
            FreeGeometry(instance);
            instance.geometry = forward.GeometryInstanceCreate(mesh);
            if (instance.geometry == nullptr) {
                return;
            }
            instance.geometryMesh = instance.mesh;
            instance.geometryOverride = instance.materialOverride;
            instance.geometryTransform = transform;
            instance.geometryAabb = aabb;
            instance.geometryTransformedAabb = Detail::SceneCull::TransformedAabb(transform, aabb);
            Detail::SceneCull::SetupGeometryInstance(*instance.geometry, MaterialRid(instance.materialOverride),
                                                     transform, aabb);
            return;
        }
        if (instance.geometryOverride != instance.materialOverride) {
            instance.geometryOverride = instance.materialOverride;
            instance.geometry->SetMaterialOverride(MaterialRid(instance.materialOverride));
        }
        if (instance.geometryTransform != transform || instance.geometryAabb != aabb) {
            instance.geometryTransform = transform;
            instance.geometryAabb = aabb;
            instance.geometryTransformedAabb = Detail::SceneCull::TransformedAabb(transform, aabb);
            instance.geometry->SetTransform(transform, aabb, instance.geometryTransformedAabb);
        }
    }

    // geometry_instance_free: the instance's geometry instance, if it has one.
    void FreeGeometry(Instance &instance) {
        if (instance.geometry != nullptr) {
            forward.GeometryInstanceFree(instance.geometry);
            instance.geometry = nullptr;
        }
    }

    // Removes an instance and frees its geometry instance.
    void RemoveInstance(std::uint64_t handle) {
        if (std::optional<Instance> removed = instances.Remove(handle)) {
            FreeGeometry(*removed);
        }
    }

    // The environment's settings from Phase A's EnvironmentSpec: a background color, the ambient light's color and the
    // background's reflections, the linear tonemapper with its exposure and white.
    void ApplyEnvironment() {
        forward.EnvironmentSetBackground(environmentRid, RSE::ENV_BG_COLOR);
        forward.EnvironmentSetBgColor(
            environmentRid,
            Color(environment.backgroundColor.x, environment.backgroundColor.y, environment.backgroundColor.z));
        forward.EnvironmentSetAmbientLight(
            environmentRid, Color(environment.ambientColor.x, environment.ambientColor.y, environment.ambientColor.z),
            RSE::ENV_AMBIENT_SOURCE_COLOR, environment.ambientEnergy, kAmbientSkyContribution,
            RSE::ENV_REFLECTION_SOURCE_BG);
        forward.EnvironmentSetTonemap(environmentRid, RSE::ENV_TONE_MAPPER_LINEAR, environment.exposure,
                                      environment.white);
    }

    // RendererSceneCull::render_camera and _render_scene for the stand-in's camera and scenario (D136), until
    // checkpoint 2 brings the cull: the cell offsets from the camera's origin (REN-5), the instances synced and culled
    // by Phase A's cull, the debug layers, the directional lights' stand-in, then the scene renderer's render_scene
    // with the environment _render_get_environment finds, the viewport's occluder debug texture and its previous camera
    // data, which this frame's then replaces. The facade's viewports have no TAA, so no jitter.
    void RenderCamera(const std::shared_ptr<Detail::RenderSceneBuffers> &renderBuffers, Core::Rid cameraRid,
                      Core::Rid scenario, Core::Rid viewportRid, Math::Vec2 viewportSize, float screenMeshLodThreshold,
                      Core::Rid shadowAtlas, float windowOutputMaxValue,
                      Detail::RenderingServerTypes::RenderInfo *renderInfo) {
        const CameraSpec *camera = cameras.GetOrNull(cameraRid);
        RUNIC_ERR_FAIL_NULL(camera);

        const Extent size{static_cast<std::uint32_t>(viewportSize.x), static_cast<std::uint32_t>(viewportSize.y)};
        // REN-5: one offset per cell within the camera's reach, worked out in 64 bits from its origin; an instance is
        // its cell's offset plus its transform inside the cell. Instances in cells out of reach are culled here.
        cellOffsets.Begin(camera->origin, static_cast<double>(camera->zFar) + kCellReachMarginM);
        std::vector<Detail::SceneCull::Instance> &culled = visible;
        culled.clear();
        std::uint32_t outOfReach = 0;
        instances.ForEach([&](std::uint64_t, Instance &instance) {
            // A mesh the storage no longer owns draws nothing (Godot sets the instance's base to none when it goes).
            const Core::Rid mesh = Core::Rid::FromUint64(instance.mesh.value);
            if (!meshes.OwnsMesh(mesh)) {
                FreeGeometry(instance);
                return;
            }
            const Math::Vec3 *offset = cellOffsets.Offset(instance.cell);
            if (offset == nullptr) {
                ++outOfReach;
                return;
            }
            Math::Mat4 transform = instance.transform;
            transform[3] += Math::Vec4(*offset, 0.0f);
            SyncGeometry(instance, mesh, transform);
            if (instance.geometry != nullptr) {
                culled.push_back({instance.geometry, instance.geometryTransformedAabb});
            }
        });
        std::vector<Detail::SceneCull::Light> sceneLights;
        lights.ForEach(
            [&](std::uint64_t, const Light &light) { sceneLights.push_back({light.spec, light.transform}); });
        Detail::CulledScene data = Detail::SceneCull::Cull(culled, sceneLights, *camera, size, environment);
        stats.visibleInstances = data.visibleInstances;
        stats.culledInstances = data.culledInstances + outOfReach;
        stats.cellOffsets = cellOffsets.Count();
        // RendererSceneRenderRD::render_scene: the unshaded and overdraw modes draw with no light.
        if (viewMode == ViewMode::Unshaded || viewMode == ViewMode::Overdraw) {
            data.lights.clear();
        }
        if (layersVisible[static_cast<std::size_t>(DebugLayer::Shapes)]) {
            debugLayers.AppendInstances(*camera, size, data.instances, stats);
        }
        if (layersVisible[static_cast<std::size_t>(DebugLayer::Physics)]) {
            physicsLayer.AppendInstances(*camera, size, data.instances, stats);
        }

        Detail::RendererSceneRender::CameraData cameraData;
        cameraData.SetCamera(data.camTransform, data.camProjection, Detail::IsOrthogonal(data.camProjection),
                             kCameraVaspect, kNoTaaJitter, kNoTaaFrameCount, kCameraCullMask);

        // _render_get_environment: the camera has none; the scenario's, if it is one.
        const Core::Rid *scenarioEnvironment = scenarios.GetOrNull(scenario);
        const Core::Rid sceneEnvironment = scenarioEnvironment != nullptr && forward.IsEnvironment(*scenarioEnvironment)
                                               ? *scenarioEnvironment
                                               : Core::Rid();

        // _render_scene: the viewport's occluder debug texture and previous camera data.
        const Core::Rid occludersTex = viewport.ViewportGetOccluderDebugTexture(viewportRid);
        const Detail::RendererSceneRender::CameraData *prevCameraData = viewport.ViewportGetPrevCameraData(viewportRid);

        // The light storage's light instances come with checkpoint 3: the cull's directional lights stand for them
        // during the frame (D97).
        forward.SetDirectionalLightsStandIn(&data.lights);
        const std::vector<Core::Rid> none;
        forward.RenderScene(renderBuffers, &cameraData, prevCameraData, data.instances, none, none, none, none, none,
                            none, sceneEnvironment, Core::Rid(), Core::Rid(), shadowAtlas, occludersTex, Core::Rid(),
                            Core::Rid(), kNoReflectionProbePass, screenMeshLodThreshold, nullptr, 0, nullptr, 0,
                            windowOutputMaxValue, nullptr, renderInfo);
        forward.SetDirectionalLightsStandIn(nullptr);

        viewport.ViewportSetPrevCameraData(viewportRid, &cameraData);

        // The casters of the shadows drawn.
        for (const Detail::RenderLight &light : data.lights) {
            if (light.shadow) {
                stats.shadowCasters += std::uint32_t(light.shadow->casters.size());
            }
        }
    }

    // RendererSceneRenderRD's debug draw mode for a view mode.
    static RSE::ViewportDebugDraw DebugDrawOf(ViewMode mode) {
        switch (mode) {
        case ViewMode::Unshaded:
            return RSE::VIEWPORT_DEBUG_DRAW_UNSHADED;
        case ViewMode::Wireframe:
            return RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME;
        case ViewMode::Overdraw:
            return RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW;
        case ViewMode::Normal:
            break;
        }
        return RSE::VIEWPORT_DEBUG_DRAW_DISABLED;
    }
};

SceneRenderer::SceneRenderer(std::unique_ptr<Impl> impl) : m_Impl(std::move(impl)) {}
SceneRenderer::~SceneRenderer() = default;

Core::Result<std::unique_ptr<SceneRenderer>> SceneRenderer::Create(RenderDevice &device) {
    // RenderingServerDefault::_init: the camera attributes, then the rasterizer, made (RendererCompositorRD's
    // constructor: the caches, the storages with their defaults, the texture blit shader and the scene renderer) and
    // initialized (the blit's shaders, quad and sampler), and the viewports (Godot makes their owner first: it reaches
    // the rasterizer only when it draws).
    auto cameraAttributes =
        std::make_unique<Detail::RendererCameraAttributes>(device.GetRenderingDevice().GetSpec().renderingMethod);
    Core::Result<std::unique_ptr<Detail::RendererCompositorRd>> compositor =
        Detail::RendererCompositorRd::Create(device, *cameraAttributes);
    if (!compositor) {
        return Core::Fail("the compositor: " + compositor.GetError().message);
    }
    if (Core::Result<void> initialized = compositor.Value()->Initialize(); !initialized) {
        return Core::Fail("the compositor: " + initialized.GetError().message);
    }
    auto impl = std::make_unique<Impl>(device, std::move(cameraAttributes), std::move(compositor.Value()));
    Impl &d = *impl;
    // Godot's Main: rendering/environment/defaults/default_clear_color.
    d.textures.SetDefaultClearColor(Detail::kDefaultClearColorSetting);
    // The mesh storage reads the viewports' count of those that need motion vectors and the compositor storage's of its
    // effects, as Godot's reads their singletons (D115).
    Detail::RendererCompositorStorage &compositors = d.forward.GetCompositorStorage();
    d.meshes.SetMotionVectorsSources([&d] { return d.viewport.GetNumViewportsWithMotionVectors(); },
                                     [&compositors] { return compositors.GetNumCompositorEffectsWithMotionVectors(); });
    d.environmentRid = d.forward.EnvironmentAllocate();
    d.forward.EnvironmentInitialize(d.environmentRid);
    d.ApplyEnvironment();
    // The scene cull's calls the viewports make, the facade's stand-in until checkpoint 2 (D136); the scenario's
    // visibility mask and render_empty_scene (for a canvas background, which the facade's environment never has) are
    // the cull's own: none until then.
    d.scenarioRid = d.scenarios.MakeRid(d.environmentRid);
    Detail::RendererViewport::RenderingMethodCalls scene;
    scene.isCamera = [&d](Core::Rid camera) { return d.cameras.Owns(camera); };
    scene.isScenario = [&d](Core::Rid scenario) { return d.scenarios.Owns(scenario); };
    scene.scenarioGetEnvironment = [&d](Core::Rid scenario) {
        const Core::Rid *environment = d.scenarios.GetOrNull(scenario);
        return environment != nullptr ? *environment : Core::Rid();
    };
    scene.renderCamera = [&d](const std::shared_ptr<Detail::RenderSceneBuffers> &renderBuffers, Core::Rid camera,
                              Core::Rid scenario, Core::Rid viewport, Math::Vec2 viewportSize, std::uint32_t,
                              float screenMeshLodThreshold, Core::Rid shadowAtlas, float windowOutputMaxValue,
                              Detail::RenderingServerTypes::RenderInfo *renderInfo) {
        d.RenderCamera(renderBuffers, camera, scenario, viewport, viewportSize, screenMeshLodThreshold, shadowAtlas,
                       windowOutputMaxValue, renderInfo);
    };
    d.viewport.SetRenderingMethodCalls(std::move(scene));
    if (Core::Result<void> debug = d.debugLayers.Initialize(); !debug) {
        return Core::Fail("the debug layers: " + debug.GetError().message);
    }
    if (Core::Result<void> physics = d.physicsLayer.Initialize(); !physics) {
        return Core::Fail("the physics geometry layer: " + physics.GetError().message);
    }
    return std::unique_ptr<SceneRenderer>(new SceneRenderer(std::move(impl)));
}

// ---- materials ---------------------------------------------------------------------------------

Core::Result<MaterialShaderId> SceneRenderer::CreateMaterialShader(const MaterialShaderSource &source) {
    Impl &d = *m_Impl;
    // Godot's Shader resource (scene/resources/shader.cpp, set_code): the preprocessor runs here, not in the storage.
    // When it fails, the code goes on as written and the shading language reports the error at the first directive
    // (D85; the editor's preprocessing, PreprocessForEditor, gives the preprocessor's own message).
    std::string preprocessedCode = source.code;
    Detail::ShaderPreprocessor preprocessor(d.resourceServer.includeLoader);
    preprocessor.Preprocess(source.code, source.path, preprocessedCode);
    // Try to get the shader type from the final, fully preprocessed shader code. Godot's resource takes any type (its
    // mode); the scene renderer draws spatial materials, so another fails here, where its path is known.
    const std::string type = Detail::ShaderLanguage::GetShaderType(preprocessedCode);
    const std::string &spatial = *std::next(Detail::ShaderTypes::Get().GetTypesList().begin(), Detail::SHADER_SPATIAL);
    if (type != spatial) {
        return Core::Fail(std::format("{}:{}: shader_type is \"{}\"; this material must be \"{}\"", source.path,
                                      kShaderTypeLine, type, spatial));
    }
    const Core::Rid shader = d.materials.ShaderAllocate();
    d.materials.ShaderInitialize(shader);
    d.materials.ShaderSetPathHint(shader, source.path);
    d.materials.ShaderSetCode(shader, preprocessedCode);
    // The storage compiled it (its scene shader data): the diagnostic of a code that did not compile, or of variants
    // the device refused.
    const auto *data = static_cast<const SceneShaderForwardClustered::ShaderData *>(d.materials.ShaderGetData(shader));
    if (data == nullptr || !data->IsValid()) {
        std::string message =
            data != nullptr && !data->diagnostic.message.empty()
                ? std::format("{}:{}: {}", data->diagnostic.file, data->diagnostic.line, data->diagnostic.message)
                : std::format("{}: the shader's variants did not compile", source.path);
        d.materials.ShaderFree(shader);
        return Core::Fail(std::move(message));
    }
    d.userMaterials.shaders.insert(shader);
    return MaterialShaderId{shader.GetId()};
}

void SceneRenderer::SetShaderIncludeLoader(MaterialShaderIncludeLoader loader) {
    if (!loader) {
        m_Impl->resourceServer.includeLoader = {};
        return;
    }
    m_Impl->resourceServer.includeLoader =
        [loader = std::move(loader)](std::string_view path,
                                     std::string_view includer) -> std::optional<Detail::ShaderSource> {
        std::optional<MaterialShaderInclude> file = loader(path, includer);
        if (!file) {
            return std::nullopt;
        }
        return Detail::ShaderSource{std::move(file->path), std::move(file->code)};
    };
}

MaterialId SceneRenderer::CreateMaterial(MaterialShaderId shader) {
    Impl &d = *m_Impl;
    const Core::Rid shaderRid = Core::Rid::FromUint64(shader.value);
    if (!d.userMaterials.shaders.contains(shaderRid)) {
        return {};
    }
    const Core::Rid material = d.materials.MaterialAllocate();
    d.materials.MaterialInitialize(material);
    d.materials.MaterialSetShader(material, shaderRid);
    d.userMaterials.materials.emplace(material, shaderRid);
    return MaterialId{material.GetId()};
}

Core::Result<void> SceneRenderer::SetMaterialParameter(MaterialId material, std::string_view name,
                                                       const ShaderValue &value) {
    Impl &d = *m_Impl;
    const auto found = d.userMaterials.materials.find(Core::Rid::FromUint64(material.value));
    if (found == d.userMaterials.materials.end()) {
        return Core::Fail("no such material");
    }
    const auto &[materialRid, shaderRid] = *found;
    if (!d.userMaterials.shaders.contains(shaderRid)) {
        return Core::Fail("the material's shader was freed");
    }
    // Godot's material_set_param takes any value; the facade checks what the inspector would: the uniform is one the
    // shader lists (get_shader_parameter_list), and the value of its property's type (a texture's is its RID).
    std::vector<Detail::PropertyInfo> parameters;
    d.materials.GetShaderParameterList(shaderRid, &parameters);
    const auto parameter = std::find_if(parameters.begin(), parameters.end(), [&](const Detail::PropertyInfo &info) {
        return info.name == name && (info.usage & Detail::PROPERTY_USAGE_GROUP) == 0;
    });
    if (parameter == parameters.end()) {
        return Core::Fail(std::format("the material's shader declares no uniform '{}'", name));
    }
    const ShaderValue::Type expected = parameter->type == ShaderValue::OBJECT ? ShaderValue::RID : parameter->type;
    if (value.GetType() != expected) {
        return Core::Fail(std::format("'{}' takes another type of value", name));
    }
    d.materials.MaterialSetParam(materialRid, std::string(name), value);
    return {};
}

namespace {

// Godot's StandardMaterial3D.new() or ORMMaterial3D.new(), then get_rid: the server material, made with the shader of
// the material's properties.
template <class Material3D>
MaterialId MakeBaseMaterial3D(Detail::BaseMaterial3D::Shared &shared,
                              std::unordered_map<Core::Rid, std::unique_ptr<Detail::BaseMaterial3D>> &made) {
    auto material = std::make_unique<Material3D>(shared);
    const Core::Rid rid = material->GetRid();
    made.emplace(rid, std::move(material));
    return MaterialId{rid.GetId()};
}

} // namespace

MaterialId SceneRenderer::CreateStandardMaterial3D() {
    return MakeBaseMaterial3D<Detail::StandardMaterial3D>(m_Impl->baseMaterials, m_Impl->baseMaterial3Ds);
}

MaterialId SceneRenderer::CreateOrmMaterial3D() {
    return MakeBaseMaterial3D<Detail::ORMMaterial3D>(m_Impl->baseMaterials, m_Impl->baseMaterial3Ds);
}

Core::Result<void> SceneRenderer::SetMaterialProperty(MaterialId material, std::string_view name,
                                                      const ShaderValue &value) {
    const auto found = m_Impl->baseMaterial3Ds.find(Core::Rid::FromUint64(material.value));
    if (found == m_Impl->baseMaterial3Ds.end()) {
        return Core::Fail("no such StandardMaterial3D or ORMMaterial3D");
    }
    // Godot's Object::set: the class's setter by name with its argument checks, then _set (the 3.x names).
    if (!found->second->Set(std::string(name), value)) {
        return Core::Fail(std::format("the material's property '{}' does not take this value", name));
    }
    return {};
}

// ---- textures and meshes ----------------------------------------------------------------------

Texture2DId SceneRenderer::CreateTexture2D(const ImageData &image) {
    if (image.size.width == 0 || image.size.height == 0 ||
        image.pixels.size() != std::size_t(image.size.width) * image.size.height * kImageDataPixelBytes) {
        return {};
    }
    const auto *bytes = reinterpret_cast<const std::uint8_t *>(image.pixels.data());
    Core::Result<Core::Image> rgba =
        Core::Image::FromData(image.size.width, image.size.height, kImageDataMipmaps, Core::ImageFormat::Rgba8,
                              std::vector<std::uint8_t>(bytes, bytes + image.pixels.size()));
    if (!rgba) {
        return {};
    }
    return CreateTexture2D(rgba.Value());
}

Texture2DId SceneRenderer::CreateTexture2D(const Core::Image &image) {
    Impl &d = *m_Impl;
    // Godot's RenderingServer texture_2d_create: allocate, then initialize; none when the storage refused the image.
    const Core::Rid texture = d.textures.TextureAllocate();
    d.textures.Texture2dInitialize(texture, image);
    if (!MadeOrFreed(d.textures, texture, [&] { d.textures.Texture2dPlaceholderInitialize(texture); })) {
        return {};
    }
    d.userResources.textures2d.insert(texture);
    return Texture2DId{texture.GetId()};
}

TextureLayeredId SceneRenderer::CreateTextureLayered(std::span<const Core::Image> layers, TextureLayeredType type) {
    Impl &d = *m_Impl;
    // Godot's RenderingServer texture_2d_layered_create: allocate, then initialize.
    const RSE::TextureLayeredType layeredType = ToLayeredType(type);
    const Core::Rid texture = d.textures.TextureAllocate();
    d.textures.Texture2dLayeredInitialize(texture, layers, layeredType);
    if (!MadeOrFreed(d.textures, texture,
                     [&] { d.textures.Texture2dLayeredPlaceholderInitialize(texture, layeredType); })) {
        return {};
    }
    d.userResources.texturesLayered.insert(texture);
    return TextureLayeredId{texture.GetId()};
}

Texture3DId SceneRenderer::CreateTexture3D(Core::ImageFormat format, int width, int height, int depth, bool mipmaps,
                                           std::span<const Core::Image> data) {
    Impl &d = *m_Impl;
    // Godot's RenderingServer texture_3d_create: allocate, then initialize.
    const Core::Rid texture = d.textures.TextureAllocate();
    d.textures.Texture3dInitialize(texture, format, width, height, depth, mipmaps, data);
    if (!MadeOrFreed(d.textures, texture, [&] { d.textures.Texture3dPlaceholderInitialize(texture); })) {
        return {};
    }
    d.userResources.textures3d.insert(texture);
    return Texture3DId{texture.GetId()};
}

MeshId SceneRenderer::CreateMesh(std::span<const MeshSurfaceData> surfaces) {
    Impl &d = *m_Impl;
    // The facade's contract, before Godot's packing (which reads the indices as they come): every surface has
    // positions, its other arrays as many, its indices within them, and whole triangles.
    if (surfaces.empty()) {
        return {};
    }
    for (const MeshSurfaceData &data : surfaces) {
        const std::size_t count = data.positions.size();
        const bool arraysAgree = count > 0 && (data.normals.empty() || data.normals.size() == count) &&
                                 (data.tangents.empty() || data.tangents.size() == count) &&
                                 (data.uvs.empty() || data.uvs.size() == count) &&
                                 (data.colors.empty() || data.colors.size() == count) &&
                                 (data.uv2s.empty() || data.uv2s.size() == count);
        const bool indicesFit =
            std::all_of(data.indices.begin(), data.indices.end(), [&](std::uint32_t i) { return i < count; });
        const std::size_t cornerCount = data.indices.empty() ? count : data.indices.size();
        if (!arraysAgree || !indicesFit || cornerCount % kTriangleCorners != 0) {
            return {};
        }
    }
    // RenderingServer::mesh_create, then ArrayMesh::add_surface_from_arrays for each surface: its arrays packed
    // (mesh_create_surface_data_from_arrays, no compression flags), the surface added with its material.
    const Core::Rid mesh = d.meshes.MeshAllocate();
    d.meshes.MeshInitialize(mesh);
    for (const MeshSurfaceData &data : surfaces) {
        Detail::SurfaceArrays arrays;
        arrays[RSE::ARRAY_VERTEX] = std::vector<Math::Vec3>(data.positions.begin(), data.positions.end());
        if (!data.normals.empty()) {
            arrays[RSE::ARRAY_NORMAL] = std::vector<Math::Vec3>(data.normals.begin(), data.normals.end());
        }
        if (!data.tangents.empty()) {
            std::vector<float> tangents;
            tangents.reserve(data.tangents.size() * kTangentFloats);
            for (const Math::Vec4 &tangent : data.tangents) {
                tangents.insert(tangents.end(), {tangent.x, tangent.y, tangent.z, tangent.w});
            }
            arrays[RSE::ARRAY_TANGENT] = std::move(tangents);
        }
        if (!data.colors.empty()) {
            arrays[RSE::ARRAY_COLOR] = std::vector<Color>(data.colors.begin(), data.colors.end());
        }
        if (!data.uvs.empty()) {
            arrays[RSE::ARRAY_TEX_UV] = std::vector<Math::Vec2>(data.uvs.begin(), data.uvs.end());
        }
        if (!data.uv2s.empty()) {
            arrays[RSE::ARRAY_TEX_UV2] = std::vector<Math::Vec2>(data.uv2s.begin(), data.uv2s.end());
        }
        if (!data.indices.empty()) {
            arrays[RSE::ARRAY_INDEX] = std::vector<std::int32_t>(data.indices.begin(), data.indices.end());
        }
        Detail::SurfaceData surface;
        if (const Core::Result<void> packed =
                Detail::MeshCreateSurfaceDataFromArrays(&surface, RSE::PRIMITIVE_TRIANGLES, arrays);
            !packed) {
            d.meshes.MeshFree(mesh);
            return {};
        }
        d.GetMaterialRid(data.material);
        surface.material = Core::Rid::FromUint64(data.material.value);
        const int surfacesBefore = d.meshes.MeshGetSurfaceCount(mesh);
        d.meshes.MeshAddSurface(mesh, surface);
        if (d.meshes.MeshGetSurfaceCount(mesh) == surfacesBefore) {
            d.meshes.MeshFree(mesh);
            return {};
        }
    }
    d.userMeshes.meshes.insert(mesh);
    return MeshId{mesh.GetId()};
}

Math::AABB SceneRenderer::GetMeshAABB(MeshId mesh) const {
    const Core::Rid rid = Core::Rid::FromUint64(mesh.value);
    return m_Impl->userMeshes.meshes.contains(rid) ? m_Impl->meshes.MeshGetAabb(rid) : Math::AABB{};
}

// ---- the scene -----------------------------------------------------------------------------------

InstanceId SceneRenderer::CreateInstance(MeshId mesh, const Math::Mat4 &transform) {
    if (!m_Impl->userMeshes.meshes.contains(Core::Rid::FromUint64(mesh.value))) {
        return {};
    }
    Impl::Instance instance;
    instance.mesh = mesh;
    instance.transform = transform;
    return InstanceId{m_Impl->instances.Insert(instance)};
}

InstanceId SceneRenderer::CreateInstance(MeshId mesh, RenderData::RenderCell cell, const Math::Mat4 &transform) {
    if (!m_Impl->userMeshes.meshes.contains(Core::Rid::FromUint64(mesh.value))) {
        return {};
    }
    Impl::Instance instance;
    instance.mesh = mesh;
    instance.transform = transform;
    instance.cell = cell;
    return InstanceId{m_Impl->instances.Insert(instance)};
}

void SceneRenderer::SetInstanceTransform(InstanceId instance, const Math::Mat4 &transform) {
    if (Impl::Instance *stored = m_Impl->instances.Get(instance.value)) {
        stored->transform = transform;
    }
}

void SceneRenderer::SetInstanceMaterialOverride(InstanceId instance, MaterialId material) {
    if (Impl::Instance *stored = m_Impl->instances.Get(instance.value)) {
        m_Impl->GetMaterialRid(material);
        stored->materialOverride = material;
    }
}

LightId SceneRenderer::CreateDirectionalLight(const DirectionalLightSpec &spec, const Math::Mat4 &transform) {
    return LightId{m_Impl->lights.Insert({spec, transform})};
}

void SceneRenderer::SetLightTransform(LightId light, const Math::Mat4 &transform) {
    if (Impl::Light *stored = m_Impl->lights.Get(light.value)) {
        stored->transform = transform;
    }
}

void SceneRenderer::SetEnvironment(const EnvironmentSpec &environment) {
    m_Impl->environment = environment;
    m_Impl->ApplyEnvironment();
}

// ---- render targets ---------------------------------------------------------------------------

RenderTargetId SceneRenderer::CreateRenderTarget(Extent size) {
    if (size.width == 0 || size.height == 0) {
        return {};
    }
    Impl &d = *m_Impl;
    // Godot's Viewport node: the viewport made (its render target with it) and sized; none when its color was refused.
    const Core::Rid viewportRid = d.viewport.ViewportAllocate();
    d.viewport.ViewportInitialize(viewportRid);
    d.viewport.ViewportSetSize(viewportRid, static_cast<int>(size.width), static_cast<int>(size.height),
                               static_cast<int>(kSingleView));
    if (!d.textures.RenderTargetGetRdTexture(d.viewport.ViewportGetRenderTarget(viewportRid))) {
        d.viewport.Free(viewportRid);
        return {};
    }
    // Active, drawn when Render asks, with the view mode, a camera of its own and the scenario.
    d.viewport.ViewportSetActive(viewportRid, kViewportActive);
    d.viewport.ViewportSetUpdateMode(viewportRid, RSE::VIEWPORT_UPDATE_DISABLED);
    d.viewport.ViewportSetDebugDraw(viewportRid, Impl::DebugDrawOf(d.viewMode));
    const Core::Rid camera = d.cameras.MakeRid(CameraSpec{});
    d.viewport.ViewportAttachCamera(viewportRid, camera);
    d.viewport.ViewportSetScenario(viewportRid, d.scenarioRid);
    d.userResources.viewports.emplace(viewportRid, camera);
    return RenderTargetId{viewportRid.GetId()};
}

TextureId SceneRenderer::GetRenderTargetTexture(RenderTargetId target) const {
    const Core::Rid viewportRid = Core::Rid::FromUint64(target.value);
    if (!m_Impl->userResources.viewports.contains(viewportRid)) {
        return {};
    }
    // viewport_get_texture: the render target's texture (render_target_get_texture), whose view reads the alpha as one
    // when the target is not transparent.
    return m_Impl->textures.TextureGetRdTexture(m_Impl->viewport.ViewportGetTexture(viewportRid));
}

void SceneRenderer::Render(RenderTargetId target, const CameraSpec &camera) {
    Impl &d = *m_Impl;
    d.stats = {};
    const Core::Rid viewportRid = Core::Rid::FromUint64(target.value);
    const auto user = d.userResources.viewports.find(viewportRid);
    if (user == d.userResources.viewports.end()) {
        return;
    }
    // RendererSceneCull::update: the scene renderer's update (the pipeline requirements), then update_dirty_instances,
    // which starts with Utilities::update_dirty_resources (the global shader uniforms, which can queue materials, the
    // queued materials, the dirty multimeshes).
    d.forward.Update();
    d.utilities.UpdateDirtyResources();
    // The viewport's camera sees the scene from camera (a Camera3D's transform and projection).
    *d.cameras.GetOrNull(user->second) = camera;
    // RendererViewport::draw_viewports, the viewport drawn once (its update mode) into its render target; no screen.
    d.viewport.ViewportSetUpdateMode(viewportRid, RSE::VIEWPORT_UPDATE_ONCE);
    d.viewport.DrawViewports(kDrawNoScreens);

    // The render info Godot counted, as Phase A's stats.
    const auto info = [&](RSE::ViewportRenderInfoType type, RSE::ViewportRenderInfo kind) {
        return static_cast<std::uint32_t>(d.viewport.ViewportGetRenderInfo(viewportRid, type, kind));
    };
    d.stats.visible.objects = info(RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME);
    d.stats.visible.primitives =
        info(RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME);
    d.stats.visible.drawCalls =
        info(RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME);
    d.stats.shadow.objects = info(RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW, RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME);
    d.stats.shadow.primitives =
        info(RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW, RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME);
    d.stats.shadow.drawCalls =
        info(RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW, RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME);
}

void SceneRenderer::BeginFrame(double frameStep) {
    Impl &d = *m_Impl;
    // Godot's scene tree calls its idle callbacks, BaseMaterial3D::flush_changes among them, before the server draws:
    // the materials whose properties changed since the last frame write their shaders.
    Detail::BaseMaterial3D::FlushChanges(d.baseMaterials);
    // RenderingServerDefault::_draw: the rasterizer's begin_frame, then TIMESTAMP_BEGIN.
    d.compositor->BeginFrame(frameStep);
    RUNIC_TIMESTAMP_BEGIN(d.utilities);
}

void SceneRenderer::EndFrame(bool present) { m_Impl->compositor->EndFrame(present); }

// ---- the presenter (REN-5) ------------------------------------------------------------------------

namespace {

bool SameShape(const RenderData::ShapeInstance &a, const RenderData::ShapeInstance &b) {
    return a.shape == b.shape && a.color == b.color && a.cell == b.cell && a.position == b.position &&
           a.rotation == b.rotation && a.size == b.size;
}

} // namespace

struct ShapePresenterAccess {
    using Impl = SceneRenderer::Impl;

    static MeshId MeshFor(SceneRenderer &renderer, SceneRenderer::Impl &d, const RenderData::ShapeInstance &shape) {
        if (shape.shape == RenderData::ShapeKind::Capsule) {
            const std::uint64_t key = CapsuleKey(shape.size);
            if (auto found = d.capsuleMeshes.find(key); found != d.capsuleMeshes.end()) {
                return found->second;
            }
            return d.capsuleMeshes[key] = Make(renderer, Detail::CapsuleMesh(shape.size.x, shape.size.y));
        }
        MeshId &unit = d.unitMeshes[static_cast<std::size_t>(shape.shape)];
        if (!unit) {
            unit = Make(renderer, Detail::UnitShapeMesh(shape.shape));
        }
        return unit;
    }

    static MaterialId MaterialFor(SceneRenderer &renderer, SceneRenderer::Impl &d, RenderData::PackedColor color) {
        if (auto found = d.shapeMaterials.find(color); found != d.shapeMaterials.end()) {
            return found->second;
        }
        if (!d.shapeShader) {
            Core::Result<MaterialShaderId> shader = renderer.CreateMaterialShader({kShapeShaderPath, kShapeShaderCode});
            if (!shader) {
                RUNIC_LOG_ERROR("RUNIC: renderer: the presenter's shape shader: {}", shader.GetError().message);
                return {}; // the default material
            }
            d.shapeShader = shader.Value();
        }
        const MaterialId material = renderer.CreateMaterial(d.shapeShader);
        if (const Core::Result<void> set = renderer.SetMaterialParameter(material, kShapeAlbedo, ColorOf(color));
            !set) {
            RUNIC_LOG_ERROR("RUNIC: renderer: the presenter's shape color: {}", set.GetError().message);
        }
        return d.shapeMaterials[color] = material;
    }

    static MeshId Make(SceneRenderer &renderer, const Detail::ShapeMeshArrays &arrays) {
        const MeshSurfaceData surface{arrays.positions, arrays.normals, {}, {}, arrays.indices, {}, {}, {}};
        return renderer.CreateMesh({&surface, 1});
    }

    // Writes a shape into its instance: only what changed since before (nullptr: everything).
    static void Apply(SceneRenderer &renderer, SceneRenderer::Impl &d, Impl::Instance &instance,
                      const RenderData::ShapeInstance &shape, const RenderData::ShapeInstance *before) {
        instance.cell = shape.cell;
        instance.transform = Detail::ShapeTransform(shape);
        if (before == nullptr || before->shape != shape.shape ||
            (shape.shape == RenderData::ShapeKind::Capsule && before->size != shape.size)) {
            instance.mesh = MeshFor(renderer, d, shape);
        }
        if (before == nullptr || before->color != shape.color) {
            instance.materialOverride = MaterialFor(renderer, d, shape.color);
        }
    }
};

ShapePresentStats SceneRenderer::PresentShapes(const RenderData::ShapeInstanceList &shapes) {
    Impl &d = *m_Impl;
    ShapePresentStats stats;
    if (shapes.Revision() == d.presentedRevision) {
        return stats; // already applied: nothing to read
    }
    stats.applied = true;
    const std::span<const RenderData::ShapeInstance> list = shapes.Instances();
    if (!shapes.LayoutChanged() && shapes.BaseRevision() == d.presentedRevision) {
        // Only the changed indices: every other shape is as it was.
        for (const std::uint32_t index : shapes.Changed()) {
            const RenderData::ShapeInstance &shape = list[index];
            const auto found = d.presented.find(shape.id.Value());
            RUNIC_ASSERT_MSG(found != d.presented.end(), "a changed shape the presenter never made");
            if (found == d.presented.end()) {
                continue;
            }
            Impl::Instance *instance = d.instances.Get(found->second.instance);
            ShapePresenterAccess::Apply(*this, d, *instance, shape, &found->second.shape);
            found->second.shape = shape;
            ++stats.updated;
        }
    } else {
        // A new layout, or a base this renderer did not apply: compare the whole list by ID.
        stats.comparedAll = true;
        const std::uint64_t comparison = ++d.comparison;
        for (const RenderData::ShapeInstance &shape : list) {
            auto [found, added] = d.presented.try_emplace(shape.id.Value());
            Impl::PresentedShape &presented = found->second;
            presented.seen = comparison;
            if (added) {
                Impl::Instance instance;
                ShapePresenterAccess::Apply(*this, d, instance, shape, nullptr);
                presented.instance = d.instances.Insert(instance);
                presented.shape = shape;
                ++stats.created;
            } else if (!SameShape(presented.shape, shape)) {
                ShapePresenterAccess::Apply(*this, d, *d.instances.Get(presented.instance), shape, &presented.shape);
                presented.shape = shape;
                ++stats.updated;
            }
        }
        for (auto it = d.presented.begin(); it != d.presented.end();) {
            if (it->second.seen != comparison) {
                d.RemoveInstance(it->second.instance);
                it = d.presented.erase(it);
                ++stats.freed;
            } else {
                ++it;
            }
        }
    }
    d.presentedRevision = shapes.Revision();
    return stats;
}

std::uint32_t SceneRenderer::PresentedShapeCount() const {
    return static_cast<std::uint32_t>(m_Impl->presented.size());
}

// ---- debug layers and view modes ----------------------------------------------------------------

void SceneRenderer::SetDebugGeometry(const RenderData::DebugGeometry &geometry,
                                     const RenderData::DebugMeshLibrary *library) {
    m_Impl->debugLayers.Set(geometry, library);
}

void SceneRenderer::SetPhysicsGeometry(const RenderData::DebugGeometry &geometry,
                                       const RenderData::DebugMeshLibrary *library) {
    m_Impl->physicsLayer.Set(geometry, library);
}

void SceneRenderer::SetDebugLayerVisible(DebugLayer layer, bool visible) {
    if (const auto index = static_cast<std::size_t>(layer); index < kDebugLayerCount) {
        m_Impl->layersVisible[index] = visible;
    }
}

bool SceneRenderer::IsDebugLayerVisible(DebugLayer layer) const {
    const auto index = static_cast<std::size_t>(layer);
    return index < kDebugLayerCount && m_Impl->layersVisible[index];
}

void SceneRenderer::SetViewMode(ViewMode mode) {
    m_Impl->viewMode = mode;
    // Every viewport draws with it (viewport_set_debug_draw); draw_viewports gives it to the scene renderer.
    for (const auto &[viewportRid, camera] : m_Impl->userResources.viewports) {
        m_Impl->viewport.ViewportSetDebugDraw(viewportRid, Impl::DebugDrawOf(mode));
    }
}
ViewMode SceneRenderer::GetViewMode() const { return m_Impl->viewMode; }

void SceneRenderer::BlitRenderTargetToScreen(DrawListId list, WindowId screen, RenderTargetId target) {
    Impl &d = *m_Impl;
    const Core::Rid viewportRid = Core::Rid::FromUint64(target.value);
    if (!d.userResources.viewports.contains(viewportRid)) {
        return;
    }
    // draw_viewports' blit of a viewport attached to the whole screen, into the caller's list.
    Detail::RenderingServerTypes::BlitToScreen blit;
    blit.renderTarget = d.viewport.ViewportGetRenderTarget(viewportRid);
    blit.dstRect.position = Math::IVec2(0);
    blit.dstRect.size = Math::IVec2(d.device.ScreenGetWidth(screen), d.device.ScreenGetHeight(screen));
    d.compositor->BlitRenderTargetsToScreenList(list, screen, &blit, kOneBlit);
}

const RenderStats &SceneRenderer::LastRenderStats() const { return m_Impl->stats; }

void SceneRenderer::Free(MaterialShaderId id) {
    const Core::Rid shader = Core::Rid::FromUint64(id.value);
    if (m_Impl->userMaterials.shaders.erase(shader) != 0) {
        m_Impl->materials.ShaderFree(shader);
    }
}
void SceneRenderer::Free(MaterialId id) {
    const Core::Rid material = Core::Rid::FromUint64(id.value);
    if (m_Impl->userMaterials.materials.erase(material) != 0) {
        m_Impl->materials.MaterialFree(material);
    }
    // A BaseMaterial3D frees its server material as it goes.
    m_Impl->baseMaterial3Ds.erase(material);
}
void SceneRenderer::Free(Texture2DId id) {
    const Core::Rid texture = Core::Rid::FromUint64(id.value);
    if (m_Impl->userResources.textures2d.erase(texture) != 0) {
        m_Impl->textures.Free(texture);
    }
}
void SceneRenderer::Free(TextureLayeredId id) {
    const Core::Rid texture = Core::Rid::FromUint64(id.value);
    if (m_Impl->userResources.texturesLayered.erase(texture) != 0) {
        m_Impl->textures.Free(texture);
    }
}
void SceneRenderer::Free(Texture3DId id) {
    const Core::Rid texture = Core::Rid::FromUint64(id.value);
    if (m_Impl->userResources.textures3d.erase(texture) != 0) {
        m_Impl->textures.Free(texture);
    }
}
void SceneRenderer::Free(MeshId id) {
    const Core::Rid mesh = Core::Rid::FromUint64(id.value);
    if (m_Impl->userMeshes.meshes.erase(mesh) != 0) {
        m_Impl->meshes.MeshFree(mesh);
    }
}
void SceneRenderer::Free(InstanceId id) { m_Impl->RemoveInstance(id.value); }
void SceneRenderer::Free(LightId id) { m_Impl->lights.Remove(id.value); }

void SceneRenderer::Free(RenderTargetId id) {
    Impl &d = *m_Impl;
    const auto user = d.userResources.viewports.find(Core::Rid::FromUint64(id.value));
    if (user == d.userResources.viewports.end()) {
        return;
    }
    // The viewport with its render target and 3D buffers, then its camera.
    d.viewport.Free(user->first);
    d.cameras.Free(user->second);
    d.userResources.viewports.erase(user);
}

} // namespace Runic::Renderer
