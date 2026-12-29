// Runic::Renderer's scene renderer (REN-3): the handles of the public SceneRenderer and the objects
// behind them (Godot's RenderingServer front of its storage and scene). Contract: ARCHITECTURE.md.
#include "SceneRenderer.hpp"

#include "Assert.hpp"
#include "Log.hpp"
#include "Scene/CellOffsets.hpp"
#include "Scene/DebugLayerRenderer.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Scene/ScreenBlit.hpp"
#include "Scene/ShapeMeshes.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/HandlePool.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/TextureStorage.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <memory>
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

// A render cell's diagonal is shorter than two cells: what an instance near a cell's edge can reach past it.
constexpr double kCellReachMarginM = 2.0 * RenderData::kRenderCellSizeM;

Math::Vec4 ColorOf(RenderData::PackedColor color) {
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
        : device(device), framebufferCache(device.GetRenderingDevice()),
          textures(device.GetRenderingDevice(), framebufferCache), userResources(textures), materials(device),
          meshes(device), sceneShader(device), forward(device, textures, materials, sceneShader),
          debugLayers(device, sceneShader, textures, meshes), physicsLayer(device, sceneShader, textures, meshes),
          blit(device) {
        layersVisible.fill(kLayerVisible);
    }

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

    // The members go in reverse order: materials and shaders before the storage they use, the framebuffer cache
    // after the render targets whose framebuffers it holds.
    RenderDevice &device;
    Detail::FramebufferCacheRd framebufferCache; // Godot's FramebufferCacheRD singleton
    Detail::TextureStorage textures;
    UserResources userResources;
    Detail::MaterialStorage materials;
    Detail::MeshStorage meshes;
    SceneShaderForwardClustered sceneShader;
    Detail::RenderForwardClustered forward;
    Detail::DebugLayerRenderer debugLayers;
    Detail::DebugLayerRenderer physicsLayer; // the physics geometry (slice 11)
    Detail::ScreenBlit blit;

    HandlePool<std::shared_ptr<SceneShaderForwardClustered::ShaderData>> shaderData;
    HandlePool<std::unique_ptr<SceneShaderForwardClustered::MaterialData>> materialData;
    HandlePool<Instance> instances;
    HandlePool<Light> lights;
    EnvironmentSpec environment;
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

    SceneShaderForwardClustered::MaterialData *Material(MaterialId id) {
        if (!id) {
            return &sceneShader.DefaultMaterial();
        }
        auto *material = materialData.Get(id.value);
        return material != nullptr ? material->get() : nullptr;
    }
};

SceneRenderer::SceneRenderer(std::unique_ptr<Impl> impl) : m_Impl(std::move(impl)) {}
SceneRenderer::~SceneRenderer() = default;

Core::Result<std::unique_ptr<SceneRenderer>> SceneRenderer::Create(RenderDevice &device) {
    // The texture storage makes its default textures as it is built (Godot's TextureStorage constructor).
    auto impl = std::make_unique<Impl>(device);
    if (!impl->materials.Initialize()) {
        return Core::Fail("the scene renderer's default samplers");
    }
    if (Core::Result<void> shader = impl->sceneShader.Initialize(impl->textures); !shader) {
        return Core::Fail("the scene shader: " + shader.GetError().message);
    }
    if (Core::Result<void> forward = impl->forward.Initialize(); !forward) {
        return Core::Fail("the forward renderer: " + forward.GetError().message);
    }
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
    Core::Result<std::shared_ptr<SceneShaderForwardClustered::ShaderData>> data =
        m_Impl->sceneShader.CreateShaderData(source);
    if (!data) {
        return data.GetError();
    }
    return MaterialShaderId{m_Impl->shaderData.Insert(std::move(data).Value())};
}

MaterialId SceneRenderer::CreateMaterial(MaterialShaderId shader) {
    auto *data = m_Impl->shaderData.Get(shader.value);
    if (data == nullptr) {
        return {};
    }
    auto material = std::make_unique<SceneShaderForwardClustered::MaterialData>(m_Impl->device);
    material->shader = *data;
    return MaterialId{m_Impl->materialData.Insert(std::move(material))};
}

Core::Result<void> SceneRenderer::SetMaterialParameter(MaterialId material, std::string_view name,
                                                       const ShaderValue &value) {
    auto *data = m_Impl->materialData.Get(material.value);
    if (data == nullptr) {
        return Core::Fail("no such material");
    }
    SceneShaderForwardClustered::MaterialData &m = **data;
    const auto uniform = m.shader->uniforms.find(std::string(name));
    if (uniform == m.shader->uniforms.end()) {
        return Core::Fail(std::format("the material's shader declares no uniform '{}'", name));
    }
    if (!Detail::MaterialStorage::ParameterFits(uniform->second, value)) {
        return Core::Fail(std::format("'{}' takes another type of value", name));
    }
    m.parameters[std::string(name)] = value;
    m.dirty = true;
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
    return m_Impl->meshes.CreateMesh(surfaces);
}

Math::AABB SceneRenderer::GetMeshAABB(MeshId mesh) const {
    const Detail::MeshStorage::Mesh *stored = m_Impl->meshes.GetMesh(mesh);
    return stored != nullptr ? stored->aabb : Math::AABB{};
}

// ---- the scene -----------------------------------------------------------------------------------

InstanceId SceneRenderer::CreateInstance(MeshId mesh, const Math::Mat4 &transform) {
    if (m_Impl->meshes.GetMesh(mesh) == nullptr) {
        return {};
    }
    return InstanceId{m_Impl->instances.Insert({mesh, transform, {}, {}})};
}

InstanceId SceneRenderer::CreateInstance(MeshId mesh, RenderData::RenderCell cell, const Math::Mat4 &transform) {
    if (m_Impl->meshes.GetMesh(mesh) == nullptr) {
        return {};
    }
    return InstanceId{m_Impl->instances.Insert({mesh, transform, {}, cell})};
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

void SceneRenderer::SetEnvironment(const EnvironmentSpec &environment) { m_Impl->environment = environment; }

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
    return m_Impl->textures.RenderTargetGetRdTexture(renderTarget);
}

void SceneRenderer::Render(RenderTargetId target, const CameraSpec &camera) {
    Impl &d = *m_Impl;
    d.stats = {};
    const Core::Rid renderTarget = Core::Rid::FromUint64(target.value);
    if (!d.userResources.renderTargets.contains(renderTarget)) {
        return;
    }
    const Math::IVec2 targetSize = d.textures.RenderTargetGetSize(renderTarget);
    const Extent size{std::uint32_t(targetSize.x), std::uint32_t(targetSize.y)};
    // REN-5: one offset per cell within the camera's reach, worked out in 64 bits from its origin; an instance is
    // its cell's offset plus its transform inside the cell. Instances in cells out of reach are culled here.
    d.cellOffsets.Begin(camera.origin, static_cast<double>(camera.zFar) + kCellReachMarginM);
    std::vector<Detail::SceneCull::Instance> &instances = d.visible;
    instances.clear();
    std::uint32_t outOfReach = 0;
    d.instances.ForEach([&](std::uint64_t, const Impl::Instance &instance) {
        const Math::Vec3 *offset = d.cellOffsets.Offset(instance.cell);
        if (offset == nullptr) {
            ++outOfReach;
            return;
        }
        Math::Mat4 transform = instance.transform;
        transform[3] += Math::Vec4(*offset, 0.0f);
        instances.push_back({d.meshes.GetMesh(instance.mesh), transform, instance.materialOverride});
    });
    std::vector<Detail::SceneCull::Light> lights;
    d.lights.ForEach([&](std::uint64_t, const Impl::Light &light) { lights.push_back({light.spec, light.transform}); });
    Detail::RenderData data = Detail::SceneCull::Cull(instances, lights, camera, size, d.environment,
                                                      [&](MaterialId id) { return d.Material(id); });
    d.stats.visibleInstances = data.visibleInstances;
    d.stats.culledInstances = data.culledInstances + outOfReach;
    d.stats.cellOffsets = d.cellOffsets.Count();
    // RendererSceneRenderRD::render_scene: the unshaded and overdraw modes draw with no light.
    if (d.viewMode == ViewMode::Unshaded || d.viewMode == ViewMode::Overdraw) {
        data.lights.clear();
    }
    if (d.layersVisible[static_cast<std::size_t>(DebugLayer::Shapes)]) {
        d.debugLayers.AppendElements(camera, size, data.alpha, d.stats);
    }
    if (d.layersVisible[static_cast<std::size_t>(DebugLayer::Physics)]) {
        d.physicsLayer.AppendElements(camera, size, data.alpha, d.stats);
    }
    d.forward.Render(data, renderTarget, d.viewMode, d.stats);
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
                d.instances.Remove(it->second.instance);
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

void SceneRenderer::SetViewMode(ViewMode mode) { m_Impl->viewMode = mode; }
ViewMode SceneRenderer::GetViewMode() const { return m_Impl->viewMode; }

void SceneRenderer::BlitRenderTargetToScreen(DrawListId list, WindowId screen, RenderTargetId target) {
    const TextureId texture = GetRenderTargetTexture(target);
    if (texture) {
        m_Impl->blit.Blit(list, screen, texture);
    }
}

const RenderStats &SceneRenderer::LastRenderStats() const { return m_Impl->stats; }

void SceneRenderer::Free(MaterialShaderId id) { m_Impl->shaderData.Remove(id.value); }
void SceneRenderer::Free(MaterialId id) { m_Impl->materialData.Remove(id.value); }
void SceneRenderer::Free(Texture2DId id) {
    const Core::Rid texture = Core::Rid::FromUint64(id.value);
    if (m_Impl->userResources.textures2d.erase(texture) != 0) {
        m_Impl->textures.Free(texture);
    }
}
void SceneRenderer::Free(MeshId id) { m_Impl->meshes.Free(id); }
void SceneRenderer::Free(InstanceId id) { m_Impl->instances.Remove(id.value); }
void SceneRenderer::Free(LightId id) { m_Impl->lights.Remove(id.value); }

void SceneRenderer::Free(RenderTargetId id) {
    const Core::Rid renderTarget = Core::Rid::FromUint64(id.value);
    if (m_Impl->userResources.renderTargets.erase(renderTarget) == 0) {
        return;
    }
    m_Impl->forward.ForgetRenderTarget(renderTarget);
    m_Impl->blit.Forget(m_Impl->textures.RenderTargetGetRdTexture(renderTarget));
    m_Impl->textures.Free(renderTarget);
}

} // namespace Runic::Renderer
