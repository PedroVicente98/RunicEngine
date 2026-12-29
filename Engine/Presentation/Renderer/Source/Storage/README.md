# Renderer › Source/Storage

Godot's storage on the device (REN-3), derived from `servers/rendering/renderer_rd/storage_rd/` (the origin of each
file is in the module's README). The scene renderer keeps one of each.

| File | Holds |
| --- | --- |
| `RendererTextureStorage.hpp` | Godot's `RendererTextureStorage` (REN-6): the interface the texture storage implements, with Godot's `TextureInfo`. |
| `TextureStorage.hpp`, `.cpp` | Godot's texture storage (REN-6, step 5, part 3): every default texture and the placeholders, canvas textures, 2D, layered and 3D textures from images and back, proxies, drawables, textures over the device's own or a native image, Godot's format tables, the atlases' texture lists; Godot's render targets (part 4): their color and its views, MSAA, clear requests, overrides, back buffer and settings, the canvas's SDF and the back buffer's copy effects waiting for their modules; the texture blit (part 5): its shader and default material, a drawable texture's blit, the canvas texture info. |
| `RendererMaterialStorage.hpp` | Godot's `RendererMaterialStorage` (REN-6): the interface the material storage implements, with the instance shader parameter. |
| `MaterialStorage.hpp`, `.cpp` | Godot's material storage whole (REN-6, step 5, part 5): the default samplers and a viewport's own; the global shader uniforms, their buffer and the instances' slots in it; shaders, materials, their parameters and the queue of their updates; the shader and material data bases (the std140 uniform buffer, the textures and their defaults) and the texture blit's. |
| `InstanceUniforms.hpp`, `.cpp` | Godot's `InstanceUniforms` whole (REN-6): an instance's uniforms from its materials, their slots in the global buffer and their values. |
| `VariantConverters.hpp` | Godot's `variant_converters.h` (REN-6): a shader value's items and arrays in the std140 layout's types. |
| `SelfList.hpp` | Godot's `SelfList` (REN-6): the intrusive list the material storage queues its updates on. |
| `UniformSetCacheRd.hpp`, `.cpp` | Godot's `UniformSetCacheRD` whole (REN-6): uniform sets keyed by shader, set and uniforms, made on first request and dropped when the device frees what they use. |
| `RenderSceneBuffersRd.hpp`, `.cpp` | Godot's `RenderSceneBuffersRD` as far as part 4 brings it (REN-6): the MSAA helpers the render targets call; the rest comes with part 7. |
| `FramebufferCacheRd.hpp`, `.cpp` | Godot's `FramebufferCacheRD` whole (REN-6): framebuffers keyed by their textures, views and passes, made on first request and dropped when the device frees a texture they use. |
| `PipelineCacheRd.hpp`, `.cpp` | Godot's `PipelineCacheRD` whole (REN-6): one shader's render pipelines, one per vertex format, framebuffer format, wireframe, pass and boolean specialization. |
| `RendererUtilities.hpp`, `.cpp` | Godot's storage utilities whole (REN-6): `Dependency` and `DependencyTracker` (an instance hears of a change or deletion of what it depends on) and the `RendererUtilities` interface. |
| `ForwardIdStorage.hpp` | Godot's `ForwardIDStorage` whole (REN-6): the ids a forward renderer gives the lights, probes and decals it clusters; this base gives none. |
| `HandlePool.hpp` | Phase A's handle pool for the storage's and the scene renderer's own records (meshes, instances, lights; textures and materials are the storages' RIDs since parts 3 and 5); it moved here from the device in REN-6 step 3 and goes when steps 5 and 6 port Godot's storage and scene renderer, whose RID owners replace it. |
| `MeshStorage.hpp`, `.cpp` | Meshes: surfaces packed as Godot packs them (positions, octahedral normals and tangents, uvs, 16- or 32-bit indices), their bounds and the vertex layout each surface gives. |

Filled by REN-3; REN-6 (checkpoint 1, step 3) adds the uniform set cache and moves the handle pool here; step 5 ports Godot's storage, in parts (part 1: the dependency tracker, the framebuffer and pipeline caches, the forward ids; part 3: the texture storage and its base; part 4: the render targets, with the render buffers' MSAA helpers; part 5: the material storage and its base, the
instance uniforms, the texture blit).
