#pragma once

// Runic::Renderer's scene renderer (REN-3): Godot's storage (textures, materials, meshes, lights,
// render targets) and its Forward+ scene renderer (culling, the depth prepass, the opaque pass, the
// directional shadow, the tonemapper) in Runic types, on a RenderDevice. Godot reaches them through
// the RenderingServer and its RSG globals; here one SceneRenderer object holds them (the renderer
// context). Contract: ARCHITECTURE.md.
//
// Threads: the device's thread owns it and calls every function. Godot's shaders are Godot's: a
// material's code is in Godot's shading language and the scene shader is Godot's
// scene_forward_clustered.glsl.

#include "RenderDevice.hpp"
#include "Result.hpp"
#include "SceneTypes.hpp"

#include <memory>
#include <string_view>

namespace Runic::Renderer {

class SceneRenderer {
  public:
    // Builds the storage's defaults (default textures and samplers, the DFG lookup texture) and the
    // scene shader's fixed state on device, which must outlive it.
    static Core::Result<std::unique_ptr<SceneRenderer>> Create(RenderDevice &device);
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer &) = delete;
    SceneRenderer &operator=(const SceneRenderer &) = delete;

    // ---- materials ---------------------------------------------------------------------------
    // Compiles a spatial shader (Godot's shading language). A shader that does not compile fails
    // with "<path>:<line>: <message>".
    Core::Result<MaterialShaderId> CreateMaterialShader(const MaterialShaderSource &source);
    MaterialId CreateMaterial(MaterialShaderId shader);
    // Sets a uniform of the material's shader. Fails for a name the shader does not declare, or a
    // value of another type.
    Core::Result<void> SetMaterialParameter(MaterialId material, std::string_view name,
                                            const ShaderValue &value);

    // ---- textures and meshes ----------------------------------------------------------------
    Texture2DId CreateTexture2D(const ImageData &image);
    // Fails (none) for a surface whose arrays disagree in length or whose indices go past them.
    MeshId CreateMesh(std::span<const MeshSurfaceData> surfaces);
    Math::AABB GetMeshAABB(MeshId mesh) const;

    // ---- the scene ---------------------------------------------------------------------------
    InstanceId CreateInstance(MeshId mesh, const Math::Mat4 &transform);
    void SetInstanceTransform(InstanceId instance, const Math::Mat4 &transform);
    // Draws every surface of the instance with this material instead of the surface's own (Godot's
    // material_override); none removes it.
    void SetInstanceMaterialOverride(InstanceId instance, MaterialId material);
    LightId CreateDirectionalLight(const DirectionalLightSpec &spec, const Math::Mat4 &transform);
    void SetLightTransform(LightId light, const Math::Mat4 &transform);
    void SetEnvironment(const EnvironmentSpec &environment);

    // ---- render targets ----------------------------------------------------------------------
    RenderTargetId CreateRenderTarget(Extent size);
    // The target's color texture (R8G8B8A8, sRGB-encoded values): read it back, or sample it.
    TextureId GetRenderTargetTexture(RenderTargetId target) const;

    // Records the scene seen by camera into the target: cull, shadows, depth prepass, opaque pass,
    // background, tonemap. The device submits it with its frame (Flush or SwapBuffers).
    void Render(RenderTargetId target, const CameraSpec &camera);
    const RenderStats &LastRenderStats() const;

    void Free(MaterialShaderId id);
    void Free(MaterialId id);
    void Free(Texture2DId id);
    void Free(MeshId id);
    void Free(InstanceId id);
    void Free(LightId id);
    void Free(RenderTargetId id);

    struct Impl;

  private:
    explicit SceneRenderer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_Impl;
};

} // namespace Runic::Renderer
