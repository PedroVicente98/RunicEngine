// Runic::Renderer's scene renderer (REN-3): the handles of the public SceneRenderer and the objects
// behind them (Godot's RenderingServer front of its storage and scene). Contract: ARCHITECTURE.md.
#include "SceneRenderer.hpp"

#include "Device/HandlePool.hpp"
#include "Scene/DebugLayerRenderer.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Scene/ScreenBlit.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/TextureStorage.hpp"

#include <array>
#include <format>
#include <memory>
#include <string>

namespace Runic::Renderer {

using Detail::HandlePool;
using Detail::SceneShaderForwardClustered;

struct SceneRenderer::Impl {
    struct Instance {
        MeshId mesh;
        Math::Mat4 transform{1.0f};
        MaterialId materialOverride;
    };
    struct Light {
        DirectionalLightSpec spec;
        Math::Mat4 transform{1.0f};
    };

    explicit Impl(RenderDevice &device)
        : device(device), textures(device), materials(device), meshes(device), sceneShader(device),
          forward(device, textures, materials, sceneShader), debugLayers(device, sceneShader, textures, meshes),
          blit(device) {
        layersVisible.fill(kLayerVisible);
    }

    // The members go in reverse order: materials and shaders before the storage they use.
    ~Impl() {
        renderTargets.Drain([&](RenderTargetId &id) { textures.Free(id); });
    }

    RenderDevice &device;
    Detail::TextureStorage textures;
    Detail::MaterialStorage materials;
    Detail::MeshStorage meshes;
    SceneShaderForwardClustered sceneShader;
    Detail::RenderForwardClustered forward;
    Detail::DebugLayerRenderer debugLayers;
    Detail::ScreenBlit blit;

    HandlePool<std::shared_ptr<SceneShaderForwardClustered::ShaderData>> shaderData;
    HandlePool<std::unique_ptr<SceneShaderForwardClustered::MaterialData>> materialData;
    HandlePool<Instance> instances;
    HandlePool<Light> lights;
    HandlePool<RenderTargetId> renderTargets; // the storage's handle, kept to free it
    EnvironmentSpec environment;
    RenderStats stats;
    std::array<bool, kDebugLayerCount> layersVisible{};
    ViewMode viewMode = ViewMode::Normal;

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
    auto impl = std::make_unique<Impl>(device);
    if (!impl->textures.Initialize()) {
        return Core::Fail("the scene renderer's default textures");
    }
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

Texture2DId SceneRenderer::CreateTexture2D(const ImageData &image) { return m_Impl->textures.CreateTexture2D(image); }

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
    return InstanceId{m_Impl->instances.Insert({mesh, transform, {}})};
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
    const RenderTargetId id = m_Impl->textures.CreateRenderTarget(size);
    if (!id) {
        return {};
    }
    return RenderTargetId{m_Impl->renderTargets.Insert(id)};
}

TextureId SceneRenderer::GetRenderTargetTexture(RenderTargetId target) const {
    const RenderTargetId *stored = m_Impl->renderTargets.Get(target.value);
    if (stored == nullptr) {
        return {};
    }
    const Detail::TextureStorage::RenderTarget *renderTarget = m_Impl->textures.GetRenderTarget(*stored);
    return renderTarget != nullptr ? renderTarget->color : TextureId{};
}

void SceneRenderer::Render(RenderTargetId target, const CameraSpec &camera) {
    Impl &d = *m_Impl;
    d.stats = {};
    const RenderTargetId *stored = d.renderTargets.Get(target.value);
    const Detail::TextureStorage::RenderTarget *renderTarget =
        stored != nullptr ? d.textures.GetRenderTarget(*stored) : nullptr;
    if (renderTarget == nullptr) {
        return;
    }
    std::vector<Detail::SceneCull::Instance> instances;
    d.instances.ForEach([&](std::uint64_t, const Impl::Instance &instance) {
        instances.push_back({d.meshes.GetMesh(instance.mesh), instance.transform, instance.materialOverride});
    });
    std::vector<Detail::SceneCull::Light> lights;
    d.lights.ForEach([&](std::uint64_t, const Impl::Light &light) { lights.push_back({light.spec, light.transform}); });
    Detail::RenderData data = Detail::SceneCull::Cull(instances, lights, camera, renderTarget->size, d.environment,
                                                      [&](MaterialId id) { return d.Material(id); });
    d.stats.visibleInstances = data.visibleInstances;
    d.stats.culledInstances = data.culledInstances;
    // RendererSceneRenderRD::render_scene: the unshaded and overdraw modes draw with no light.
    if (d.viewMode == ViewMode::Unshaded || d.viewMode == ViewMode::Overdraw) {
        data.lights.clear();
    }
    if (d.layersVisible[static_cast<std::size_t>(DebugLayer::Shapes)]) {
        d.debugLayers.AppendElements(camera, renderTarget->size, data.alpha, d.stats);
    }
    d.forward.Render(data, *renderTarget, d.viewMode, d.stats);
}

// ---- debug layers and view modes ----------------------------------------------------------------

void SceneRenderer::SetDebugGeometry(const RenderData::DebugGeometry &geometry,
                                     const RenderData::DebugMeshLibrary *library) {
    m_Impl->debugLayers.Set(geometry, library);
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

void SceneRenderer::BlitRenderTargetToScreen(DrawListId list, ScreenId screen, RenderTargetId target) {
    const TextureId texture = GetRenderTargetTexture(target);
    if (texture) {
        m_Impl->blit.Blit(list, screen, texture);
    }
}

const RenderStats &SceneRenderer::LastRenderStats() const { return m_Impl->stats; }

void SceneRenderer::Free(MaterialShaderId id) { m_Impl->shaderData.Remove(id.value); }
void SceneRenderer::Free(MaterialId id) { m_Impl->materialData.Remove(id.value); }
void SceneRenderer::Free(Texture2DId id) { m_Impl->textures.Free(id); }
void SceneRenderer::Free(MeshId id) { m_Impl->meshes.Free(id); }
void SceneRenderer::Free(InstanceId id) { m_Impl->instances.Remove(id.value); }
void SceneRenderer::Free(LightId id) { m_Impl->lights.Remove(id.value); }

void SceneRenderer::Free(RenderTargetId id) {
    if (std::optional<RenderTargetId> stored = m_Impl->renderTargets.Remove(id.value)) {
        if (const Detail::TextureStorage::RenderTarget *target = m_Impl->textures.GetRenderTarget(*stored)) {
            m_Impl->forward.ForgetRenderTarget(target->color);
            m_Impl->blit.Forget(target->color);
        }
        m_Impl->textures.Free(*stored);
    }
}

} // namespace Runic::Renderer
