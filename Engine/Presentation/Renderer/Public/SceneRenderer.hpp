#pragma once

// Runic::Renderer's scene renderer (REN-3, REN-4): Godot's compositor, storage (textures, materials, meshes, lights,
// render targets), viewports and Forward+ scene renderer (culling, the depth prepass, the opaque pass, the directional
// shadow, the tonemapper) in Runic types, on a RenderDevice. Godot reaches them through the RenderingServer and its RSG
// globals; here one SceneRenderer object holds them (the renderer context). REN-4 adds the debug layers, the view modes
// and the render info. Contract: ARCHITECTURE.md.
//
// Threads: the device's thread owns it and calls every function. Godot's shaders are Godot's: a
// material's code is in Godot's shading language and the scene shader is Godot's
// scene_forward_clustered.glsl.

#include "Image.hpp"
#include "RenderData/DebugGeometry.hpp"
#include "RenderData/DebugMeshes.hpp"
#include "RenderData/RenderCell.hpp"
#include "RenderData/ShapeInstances.hpp"
#include "RenderDevice.hpp"
#include "Result.hpp"
#include "SceneTypes.hpp"
#include "ShaderValue.hpp"

#include <memory>
#include <string_view>

namespace Runic::Renderer {

class SceneRenderer {
  public:
    // Builds the compositor (Godot's rasterizer: the storage's defaults, default textures and samplers, the DFG lookup
    // texture, the scene shader's fixed state, the screen blit) on device, which must outlive it.
    static Core::Result<std::unique_ptr<SceneRenderer>> Create(RenderDevice &device);

    // ---- the frame ---------------------------------------------------------------------------
    // Godot's RenderingServer::draw is a frame: the compositor's begin_frame (the frame number, the time the shaders
    // read, which goes back to 0 every hour, and the step since the last frame, in seconds), then the viewports drawn,
    // then its end_frame, which swaps the device's buffers (present: the screens drawn this frame are shown). Render
    // and BlitRenderTargetToScreen go between them.
    void BeginFrame(double frameStep);
    void EndFrame(bool present);
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer &) = delete;
    SceneRenderer &operator=(const SceneRenderer &) = delete;

    // ---- materials ---------------------------------------------------------------------------
    // Compiles a spatial shader (Godot's shading language). A shader that does not compile fails
    // with "<path>:<line>: <message>".
    Core::Result<MaterialShaderId> CreateMaterialShader(const MaterialShaderSource &source);
    // Where the shaders made after it, and the Shader resources the renderer makes, find the files they #include
    // (Godot's ResourceLoader). None by default: an #include then fails to resolve.
    void SetShaderIncludeLoader(MaterialShaderIncludeLoader loader);
    MaterialId CreateMaterial(MaterialShaderId shader);
    // Sets a uniform of the material's shader. Fails for a name the shader does not declare, or a
    // value of another type.
    Core::Result<void> SetMaterialParameter(MaterialId material, std::string_view name,
                                            const ShaderValue &value);
    // Godot's StandardMaterial3D and ORMMaterial3D (BaseMaterial3D): a material whose properties write its shader. A
    // change waits for the next BeginFrame (Godot's flush_changes), or until a mesh or an instance is given the
    // material.
    MaterialId CreateStandardMaterial3D();
    MaterialId CreateOrmMaterial3D();
    // Sets a property of a StandardMaterial3D or ORMMaterial3D by its name in Godot's inspector (Godot's Object::set; a
    // texture's value is its handle). Fails for another material, and for a value the property's setter reports (one
    // whose type does not convert, which Godot's setter still takes converted); an unknown name fails on an
    // ORMMaterial3D, and on a StandardMaterial3D only warns, as Godot's 3.x remap reports it set.
    Core::Result<void> SetMaterialProperty(MaterialId material, std::string_view name, const ShaderValue &value);

    // ---- textures and meshes ----------------------------------------------------------------
    Texture2DId CreateTexture2D(const ImageData &image);
    // Godot's texture_2d_create: any image format; one the device cannot sample is converted (or decompressed) the
    // way Godot's texture storage converts it. None when the storage refuses the image.
    Texture2DId CreateTexture2D(const Core::Image &image);
    // Godot's texture_2d_layered_create: one image per layer (a 2D array's layers, a cube map's faces, an array of cube
    // maps' faces), all of one size, format and mipmaps. None when the storage refuses them.
    TextureLayeredId CreateTextureLayered(std::span<const Core::Image> layers, TextureLayeredType type);
    // Godot's texture_3d_create: depth slices of width x height in format; with mipmaps, each level's slices follow the
    // level before's, as Godot's Image::validate_3d_image wants them. None when the storage refuses them.
    Texture3DId CreateTexture3D(Core::ImageFormat format, int width, int height, int depth, bool mipmaps,
                                std::span<const Core::Image> data);
    // Fails (none) for a surface whose arrays disagree in length or whose indices go past them.
    MeshId CreateMesh(std::span<const MeshSurfaceData> surfaces);
    Math::AABB GetMeshAABB(MeshId mesh) const;

    // ---- the scene ---------------------------------------------------------------------------
    InstanceId CreateInstance(MeshId mesh, const Math::Mat4 &transform);
    // An instance in a render cell (REN-5): transform is relative to the cell's corner (RenderData::OffsetInCell), so
    // a mesh placed thousands of kilometres out keeps full precision, as the presenter's shapes do. A transform that
    // mirrors (a negative determinant) is drawn with its winding flipped, as Godot does.
    InstanceId CreateInstance(MeshId mesh, RenderData::RenderCell cell, const Math::Mat4 &transform);
    void SetInstanceTransform(InstanceId instance, const Math::Mat4 &transform);
    // Draws every surface of the instance with this material instead of the surface's own (Godot's
    // material_override); none removes it.
    void SetInstanceMaterialOverride(InstanceId instance, MaterialId material);
    LightId CreateDirectionalLight(const DirectionalLightSpec &spec, const Math::Mat4 &transform);
    void SetLightTransform(LightId light, const Math::Mat4 &transform);
    void SetEnvironment(const EnvironmentSpec &environment);

    // ---- render targets ----------------------------------------------------------------------
    // Godot's viewport with its render target, made and sized for one view, drawn by Render; none for an empty size.
    RenderTargetId CreateRenderTarget(Extent size);
    // The target's viewport texture (R8G8B8A8, sRGB-encoded values; the RD texture of Godot's
    // render_target_get_texture): a view of its color whose alpha reads as one, the target not being transparent.
    // Sample it, or read it back (the bytes keep the color's alpha, 0 where nothing was drawn, as Godot's do).
    TextureId GetRenderTargetTexture(RenderTargetId target) const;

    // Draws the target's viewport (Godot's draw_viewports for it): the scene seen by camera into its render target,
    // cleared to Godot's default clear color: cell offsets from camera.origin (REN-5), cull, shadows, depth prepass,
    // opaque pass, background, tonemap. A target one pixel wide or high is not drawn, as Godot's are not. The device
    // submits it with its frame (EndFrame, or the device's Flush or SwapBuffers).
    void Render(RenderTargetId target, const CameraSpec &camera);
    const RenderStats &LastRenderStats() const;

    // ---- the presenter (REN-5) ---------------------------------------------------------------
    // Applies a frame's shape instances (Core's ShapeInstanceList) straight to the instance storage, keyed by their
    // RenderInstanceId: a shape seen for the first time becomes an instance, one that changed is updated in place,
    // one no longer listed is freed. A list whose revision was the last applied is not read; one whose base was the
    // last applied is read only at its changed indices; any other is compared whole. Each shape keeps its render
    // cell, so a camera that moves changes nothing here. Shapes are drawn lit with one material per color, from a
    // unit mesh per kind (a capsule's mesh per diameter and height, never scaled into an ellipsoid).
    ShapePresentStats PresentShapes(const RenderData::ShapeInstanceList &shapes);
    // The instances the presenter holds.
    std::uint32_t PresentedShapeCount() const;

    // ---- debug layers and view modes (REN-4) -------------------------------------------------
    // The debug shapes every following Render draws, until replaced: Core's DebugGeometry (lines,
    // triangles and text in their two batches, cached mesh instances), its positions in the scene's
    // space. Copied; the meshes are read from library when an instance names one (its revision
    // decides when they upload again). WorldDepth geometry is depth-tested against the scene,
    // Overlay geometry is drawn over it; both are unshaded, take the vertex color with its alpha
    // and draw batched: one draw per batch and primitive, one per cached mesh instance.
    void SetDebugGeometry(const RenderData::DebugGeometry &geometry,
                          const RenderData::DebugMeshLibrary *library = nullptr);
    // The physics geometry layer's own geometry (slice 11; RunicDocs › Render data › Physics geometry):
    // collision bodies and shapes as Physics extracts them, drawn as SetDebugGeometry's are (its
    // Overlay batch over the scene: "see what the server sees") and toggled apart as
    // DebugLayer::Physics.
    void SetPhysicsGeometry(const RenderData::DebugGeometry &geometry,
                            const RenderData::DebugMeshLibrary *library = nullptr);
    void SetDebugLayerVisible(DebugLayer layer, bool visible); // every layer starts visible
    bool IsDebugLayerVisible(DebugLayer layer) const;
    void SetViewMode(ViewMode mode);
    ViewMode GetViewMode() const;

    // Draws the target's color over the whole of a draw list opened on screen this frame (DrawListBeginForScreen), with
    // the compositor's blit (Godot's blit_render_targets_to_screen); the caller may draw more into the list (an
    // overlay) before ending it.
    void BlitRenderTargetToScreen(DrawListId list, WindowId screen, RenderTargetId target);

    void Free(MaterialShaderId id);
    void Free(MaterialId id);
    void Free(Texture2DId id);
    void Free(TextureLayeredId id);
    void Free(Texture3DId id);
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
