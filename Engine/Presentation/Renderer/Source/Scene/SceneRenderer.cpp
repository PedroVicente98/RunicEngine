/**************************************************************************/
/*  renderer_viewport.cpp                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_viewport.cpp (_configure_3d_render_buffers and _draw_3d's mesh LOD threshold), servers/rendering/renderer_scene_cull.cpp (render_camera's camera data); the rest is Runic's own front of the RenderingServer; rewritten in Runic types.
// Runic::Renderer's scene renderer (REN-3): the handles of the public SceneRenderer and the objects
// behind them (Godot's RenderingServer front of its storage and scene). Contract: ARCHITECTURE.md.
#include "SceneRenderer.hpp"

#include "Assert.hpp"
#include "Log.hpp"
#include "Scene/CellOffsets.hpp"
#include "Scene/DebugLayerRenderer.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneMath.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Scene/ScreenBlit.hpp"
#include "Scene/ShapeMeshes.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Shaders/ShaderLanguage.hpp"
#include "Shaders/ShaderPreprocessor.hpp"
#include "Shaders/ShaderTypes.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/HandlePool.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/RenderSceneBuffers.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/SurfaceArrays.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"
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

// RendererViewport::_configure_3d_render_buffers with a viewport's defaults: its bilinear scaling at a scale of 1 is no
// scaling, so the internal size is the target's; one view, no MSAA, screen-space antialiasing, TAA or debanding,
// Godot's FSR sharpness, no mipmap bias, 4x anisotropy.
constexpr std::uint32_t kViewportViewCount = 1;
constexpr float kViewportFsrSharpness = 0.2f;
constexpr float kViewportTextureMipmapBias = 0.0f;
constexpr bool kViewportUseTaa = false;
constexpr bool kViewportUseDebanding = false;
// RendererViewport's mesh_lod_threshold default, in pixels (_draw_3d divides it by the viewport's width), and an SDR
// window's output max value.
constexpr float kViewportMeshLodThreshold = 1.0f;
constexpr float kWindowOutputMaxValue = 1.0f;
// RendererSceneCull::render_camera's camera data for a Camera3D: its cull mask (the 20 layers), its kept height
// (vaspect is KEEP_WIDTH's), no TAA jitter or frame count; no reflection probe pass.
constexpr std::uint32_t kCameraCullMask = (1u << 20) - 1;
constexpr bool kCameraVaspect = false;
const Math::Vec2 kNoTaaJitter{0.0f};
constexpr float kNoTaaFrameCount = 0.0f;
constexpr int kNoReflectionProbePass = 0;
// The environment Phase A's EnvironmentSpec describes, as Godot's Environment resource gives it: the background color,
// the ambient light's color (with the resource's sky contribution, 1) and the reflections of the background.
constexpr float kAmbientSkyContribution = 1.0f;
// No viewport or compositor effect that uses motion vectors: RendererViewport counts its viewports (step 6, part 5),
// none until then; the compositor storage's count is read while it lives.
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

    explicit Impl(RenderDevice &device)
        : device(device), framebufferCache(device.GetRenderingDevice()), uniformSetCache(device.GetRenderingDevice()),
          textures(device.GetRenderingDevice(), framebufferCache), userResources(textures),
          materials(device.GetRenderingDevice(), textures), meshes(device.GetRenderingDevice()), userMeshes(meshes),
          utilities(device.GetRenderingDevice(), textures, materials, meshes), sceneShader(device),
          userMaterials(materials), cameraAttributes(std::string(kRenderingMethodForwardPlus)),
          forward(device, textures, materials, meshes, utilities, cameraAttributes, framebufferCache, sceneShader),
          debugLayers(forward, materials, textures, meshes), physicsLayer(forward, materials, textures, meshes),
          blit(device) {
        layersVisible.fill(kLayerVisible);
    }
    // The instances' geometry instances go before the forward renderer that made them and the meshes and materials they
    // depend on (Godot's instances are freed before the scene renderer); RendererCompositorRD::finalize: the texture
    // blit shader's material and shader go first.
    ~Impl() {
        instances.ForEach([&](std::uint64_t, Instance &instance) { FreeGeometry(instance); });
        // The compositor storage goes with the forward renderer, before the mesh storage that reads its count.
        meshes.SetMotionVectorsSources(NoMotionVectorUsers, NoMotionVectorUsers);
        renderBuffers.clear();
        if (environmentRid.IsValid()) {
            forward.Free(environmentRid);
        }
        textures.TexBlitShaderFree();
    }
    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;

    // The texture storage's textures and render targets the renderer's users made and have not freed (Godot's
    // RenderingServer leaves that to its users): freed when the renderer goes, after the materials and passes that use
    // them, before the storage.
    struct UserResources {
        explicit UserResources(Detail::TextureStorage &storage) : storage(storage) {}
        ~UserResources() {
            for (const Core::Rid &renderTarget : renderTargets) {
                storage.Free(renderTarget);
            }
            for (const Core::Rid &texture : textures2d) {
                storage.Free(texture);
            }
        }
        UserResources(const UserResources &) = delete;
        UserResources &operator=(const UserResources &) = delete;

        Detail::TextureStorage &storage;
        std::unordered_set<Core::Rid, Core::RidHash> textures2d;
        std::unordered_set<Core::Rid, Core::RidHash> renderTargets;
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

    // The members go in reverse order: materials and shaders before the storage they use, the framebuffer and
    // uniform set caches after the render targets and textures their framebuffers and sets hold.
    RenderDevice &device;
    Detail::FramebufferCacheRd framebufferCache; // Godot's FramebufferCacheRD singleton
    Detail::UniformSetCacheRd uniformSetCache;   // Godot's UniformSetCacheRD singleton
    Detail::TextureStorage textures;
    UserResources userResources;
    Detail::MaterialStorage materials;
    Detail::MeshStorage meshes;
    UserMeshes userMeshes;
    Detail::Utilities utilities; // Godot's RendererRD::Utilities over the storages
    SceneShaderForwardClustered sceneShader;
    UserMaterials userMaterials;
    Detail::RendererCameraAttributes cameraAttributes; // Godot's RSG::camera_attributes
    Detail::RenderForwardClustered forward;
    Detail::DebugLayerRenderer debugLayers;
    Detail::DebugLayerRenderer physicsLayer; // the physics geometry (slice 11)
    Detail::ScreenBlit blit;

    // A render target's 3D buffers (Godot's viewport render_buffers: made by render_buffers_create, configured again by
    // _configure_3d_render_buffers when the target's size changes), with the size they were configured for.
    struct TargetBuffers {
        std::shared_ptr<Detail::RenderSceneBuffers> buffers;
        Extent size;
    };
    std::unordered_map<Core::Rid, TargetBuffers, Core::RidHash> renderBuffers; // by render target

    HandlePool<Instance> instances;
    HandlePool<Light> lights;
    EnvironmentSpec environment;
    Core::Rid environmentRid; // the scene renderer's environment, as SetEnvironment last described it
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

    // A render target's 3D buffers for a frame: made by the first frame (render_buffers_create), configured again when
    // the target's size changed (RendererViewport::_configure_3d_render_buffers).
    std::shared_ptr<Detail::RenderSceneBuffers> BuffersFor(Core::Rid renderTarget, Extent size) {
        TargetBuffers &target = renderBuffers[renderTarget];
        if (!target.buffers) {
            target.buffers = forward.RenderBuffersCreate();
        } else if (target.size == size) {
            return target.buffers;
        }
        target.size = size;

        const Math::IVec2 targetSize(static_cast<int>(size.width), static_cast<int>(size.height));
        Detail::RenderSceneBuffersConfiguration config;
        config.SetRenderTarget(renderTarget);
        config.SetInternalSize(targetSize);
        config.SetTargetSize(targetSize);
        config.SetViewCount(kViewportViewCount);
        config.SetScaling3dMode(RSE::VIEWPORT_SCALING_3D_MODE_OFF);
        config.SetMsaa3d(RSE::VIEWPORT_MSAA_DISABLED);
        config.SetScreenSpaceAa(RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED);
        config.SetFsrSharpness(kViewportFsrSharpness);
        config.SetTextureMipmapBias(kViewportTextureMipmapBias);
        config.SetAnisotropicFilteringLevel(RSE::VIEWPORT_ANISOTROPY_4X);
        config.SetUseTaa(kViewportUseTaa);
        config.SetUseDebanding(kViewportUseDebanding);
        target.buffers->Configure(&config);
        return target.buffers;
    }

    // The texture a render target is shown with: its viewport texture (render_target_get_texture), whose view reads the
    // alpha as one when the target is not transparent.
    TextureId ViewportTexture(Core::Rid renderTarget) {
        return textures.TextureGetRdTexture(textures.RenderTargetGetTexture(renderTarget));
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
    // The texture storage makes its default textures as it is built (Godot's TextureStorage constructor).
    auto impl = std::make_unique<Impl>(device);
    // The material storage makes its default samplers as it is built (Godot's MaterialStorage constructor).
    if (!impl->materials.SamplersRdGetDefault().IsValid()) {
        return Core::Fail("the scene renderer's default samplers");
    }
    // RendererCompositorRD's constructor: the texture blit shader, then the scene renderer.
    impl->textures.TexBlitShaderInitialize(device, impl->materials);
    if (Core::Result<void> shader =
            impl->sceneShader.Init(impl->materials, Detail::RenderForwardClustered::SceneShaderDefines());
        !shader) {
        return Core::Fail("the scene shader: " + shader.GetError().message);
    }
    if (Core::Result<void> forward = impl->forward.Initialize(); !forward) {
        return Core::Fail("the forward renderer: " + forward.GetError().message);
    }
    // RendererCompositorRD's constructor: the scene renderer's init, once it is made.
    impl->forward.Init();
    // The mesh storage reads the compositor storage's count of the effects that need motion vectors, as Godot's reads
    // its singleton (D115).
    Detail::RendererCompositorStorage &compositors = impl->forward.GetCompositorStorage();
    impl->meshes.SetMotionVectorsSources(
        NoMotionVectorUsers, [&compositors] { return compositors.GetNumCompositorEffectsWithMotionVectors(); });
    impl->environmentRid = impl->forward.EnvironmentAllocate();
    impl->forward.EnvironmentInitialize(impl->environmentRid);
    impl->ApplyEnvironment();
    if (Core::Result<void> debug = impl->debugLayers.Initialize(); !debug) {
        return Core::Fail("the debug layers: " + debug.GetError().message);
    }
    if (Core::Result<void> physics = impl->physicsLayer.Initialize(); !physics) {
        return Core::Fail("the physics geometry layer: " + physics.GetError().message);
    }
    if (Core::Result<void> blit = impl->blit.Initialize(); !blit) {
        return Core::Fail("the screen blit: " + blit.GetError().message);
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
    Detail::ShaderPreprocessor preprocessor;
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
    // Godot's RenderingServer texture_2d_create: allocate, then initialize; none when the storage refused the image.
    const Core::Rid texture = m_Impl->textures.TextureAllocate();
    m_Impl->textures.Texture2dInitialize(texture, image);
    if (!m_Impl->textures.TextureGetRdTexture(texture)) {
        return {};
    }
    m_Impl->userResources.textures2d.insert(texture);
    return Texture2DId{texture.GetId()};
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
                                 (data.uvs.empty() || data.uvs.size() == count);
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
        if (!data.uvs.empty()) {
            arrays[RSE::ARRAY_TEX_UV] = std::vector<Math::Vec2>(data.uvs.begin(), data.uvs.end());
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
    // Godot's RenderingServer viewport: the render target is made, then sized; none when its color was refused.
    Detail::TextureStorage &textures = m_Impl->textures;
    const Core::Rid renderTarget = textures.RenderTargetCreate();
    textures.RenderTargetSetSize(renderTarget, int(size.width), int(size.height), kSingleView);
    if (!textures.RenderTargetGetRdTexture(renderTarget)) {
        textures.Free(renderTarget);
        return {};
    }
    m_Impl->userResources.renderTargets.insert(renderTarget);
    return RenderTargetId{renderTarget.GetId()};
}

TextureId SceneRenderer::GetRenderTargetTexture(RenderTargetId target) const {
    const Core::Rid renderTarget = Core::Rid::FromUint64(target.value);
    if (!m_Impl->userResources.renderTargets.contains(renderTarget)) {
        return {};
    }
    return m_Impl->ViewportTexture(renderTarget);
}

void SceneRenderer::Render(RenderTargetId target, const CameraSpec &camera) {
    Impl &d = *m_Impl;
    d.stats = {};
    const Core::Rid renderTarget = Core::Rid::FromUint64(target.value);
    if (!d.userResources.renderTargets.contains(renderTarget)) {
        return;
    }
    // RendererSceneCull::update: the scene renderer's update (the pipeline requirements), then update_dirty_instances,
    // which starts with Utilities::update_dirty_resources (the global shader uniforms, which can queue materials, the
    // queued materials, the dirty multimeshes).
    d.forward.Update();
    d.utilities.UpdateDirtyResources();
    const Math::IVec2 targetSize = d.textures.RenderTargetGetSize(renderTarget);
    const Extent size{std::uint32_t(targetSize.x), std::uint32_t(targetSize.y)};
    // REN-5: one offset per cell within the camera's reach, worked out in 64 bits from its origin; an instance is
    // its cell's offset plus its transform inside the cell. Instances in cells out of reach are culled here.
    d.cellOffsets.Begin(camera.origin, static_cast<double>(camera.zFar) + kCellReachMarginM);
    std::vector<Detail::SceneCull::Instance> &instances = d.visible;
    instances.clear();
    std::uint32_t outOfReach = 0;
    d.instances.ForEach([&](std::uint64_t, Impl::Instance &instance) {
        // A mesh the storage no longer owns draws nothing (Godot sets the instance's base to none when it goes).
        const Core::Rid mesh = Core::Rid::FromUint64(instance.mesh.value);
        if (!d.meshes.OwnsMesh(mesh)) {
            d.FreeGeometry(instance);
            return;
        }
        const Math::Vec3 *offset = d.cellOffsets.Offset(instance.cell);
        if (offset == nullptr) {
            ++outOfReach;
            return;
        }
        Math::Mat4 transform = instance.transform;
        transform[3] += Math::Vec4(*offset, 0.0f);
        d.SyncGeometry(instance, mesh, transform);
        if (instance.geometry != nullptr) {
            instances.push_back({instance.geometry, instance.geometryTransformedAabb});
        }
    });
    std::vector<Detail::SceneCull::Light> lights;
    d.lights.ForEach([&](std::uint64_t, const Impl::Light &light) { lights.push_back({light.spec, light.transform}); });
    Detail::CulledScene data = Detail::SceneCull::Cull(instances, lights, camera, size, d.environment);
    d.stats.visibleInstances = data.visibleInstances;
    d.stats.culledInstances = data.culledInstances + outOfReach;
    d.stats.cellOffsets = d.cellOffsets.Count();
    // RendererSceneRenderRD::render_scene: the unshaded and overdraw modes draw with no light.
    if (d.viewMode == ViewMode::Unshaded || d.viewMode == ViewMode::Overdraw) {
        data.lights.clear();
    }
    if (d.layersVisible[static_cast<std::size_t>(DebugLayer::Shapes)]) {
        d.debugLayers.AppendInstances(camera, size, data.instances, d.stats);
    }
    if (d.layersVisible[static_cast<std::size_t>(DebugLayer::Physics)]) {
        d.physicsLayer.AppendInstances(camera, size, data.instances, d.stats);
    }
    std::shared_ptr<Detail::RenderSceneBuffers> buffers = d.BuffersFor(renderTarget, size);

    // RendererSceneCull::render_camera's camera data; the viewport keeps the previous frame's (step 6, part 5): this
    // frame's until then.
    Detail::RendererSceneRender::CameraData cameraData;
    cameraData.SetCamera(data.camTransform, data.camProjection, Detail::IsOrthogonal(data.camProjection),
                         kCameraVaspect, kNoTaaJitter, kNoTaaFrameCount, kCameraCullMask);

    // The light storage's light instances come with checkpoint 3: the cull's directional lights stand for them during
    // the frame (D97).
    d.forward.SetDirectionalLightsStandIn(&data.lights);
    Detail::RenderingServerTypes::RenderInfo renderInfo;
    const std::vector<Core::Rid> none;
    d.forward.RenderScene(buffers, &cameraData, &cameraData, data.instances, none, none, none, none, none, none,
                          d.environmentRid, Core::Rid(), Core::Rid(), Core::Rid(), Core::Rid(), Core::Rid(),
                          Core::Rid(), kNoReflectionProbePass, kViewportMeshLodThreshold / float(size.width), nullptr,
                          0, nullptr, 0, kWindowOutputMaxValue, nullptr, &renderInfo);
    d.forward.SetDirectionalLightsStandIn(nullptr);

    // The render info Godot counted, as Phase A's stats, and the casters of the shadows drawn.
    const int *visible = renderInfo.info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE];
    d.stats.visible.objects += std::uint32_t(visible[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME]);
    d.stats.visible.primitives += std::uint32_t(visible[RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME]);
    d.stats.visible.drawCalls += std::uint32_t(visible[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME]);
    const int *shadow = renderInfo.info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW];
    d.stats.shadow.objects += std::uint32_t(shadow[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME]);
    d.stats.shadow.primitives += std::uint32_t(shadow[RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME]);
    d.stats.shadow.drawCalls += std::uint32_t(shadow[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME]);
    for (const Detail::RenderLight &light : data.lights) {
        if (light.shadow) {
            d.stats.shadowCasters += std::uint32_t(light.shadow->casters.size());
        }
    }
}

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
        const MeshSurfaceData surface{arrays.positions, arrays.normals, {}, {}, arrays.indices, {}};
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
    m_Impl->forward.SetDebugDrawMode(Impl::DebugDrawOf(mode));
}
ViewMode SceneRenderer::GetViewMode() const { return m_Impl->viewMode; }

void SceneRenderer::BlitRenderTargetToScreen(DrawListId list, WindowId screen, RenderTargetId target) {
    const TextureId texture = GetRenderTargetTexture(target);
    if (texture) {
        m_Impl->blit.Blit(list, screen, texture);
    }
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
}
void SceneRenderer::Free(Texture2DId id) {
    const Core::Rid texture = Core::Rid::FromUint64(id.value);
    if (m_Impl->userResources.textures2d.erase(texture) != 0) {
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
    const Core::Rid renderTarget = Core::Rid::FromUint64(id.value);
    if (m_Impl->userResources.renderTargets.erase(renderTarget) == 0) {
        return;
    }
    m_Impl->renderBuffers.erase(renderTarget);
    m_Impl->blit.Forget(m_Impl->ViewportTexture(renderTarget));
    m_Impl->textures.Free(renderTarget);
}

} // namespace Runic::Renderer
