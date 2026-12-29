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
| `RenderSceneBuffers.hpp` | Godot's `RenderSceneBuffers` and `RenderSceneBuffersConfiguration` (REN-6, step 5, part 7): what a viewport sets on its render buffers. |
| `RenderSceneBuffersRd.hpp`, `.cpp` | Godot's `RenderSceneBuffersRD` whole (REN-6; the MSAA helpers since part 4, the rest since part 7): a render target's internal color, depth, MSAA, velocity, upscaled and blur textures, named by context and kept with their slices and views, the samplers with the antialiasing's mipmap bias, the effects' custom data, the render target's overrides. |
| `RenderBufferCustomDataRd.hpp` | Godot's `RenderBufferCustomDataRD` (REN-6, step 5, part 7): what an effect keeps in the render buffers, told when they are configured and freed. |
| `RenderSceneData.hpp` | Godot's `RenderSceneData` (REN-6, step 5, part 7): the camera and views a frame renders, as effects read them. |
| `RenderSceneDataRd.hpp`, `.cpp` | Godot's `RenderSceneDataRD` (REN-6, step 5, part 7): the camera, views and frame state the scene renderer fills, the projection with Godot's depth correction and TAA jitter, the scene data uniform buffer's layout and size; `update_ubo` comes with the scene renderer (step 6). |
| `FramebufferCacheRd.hpp`, `.cpp` | Godot's `FramebufferCacheRD` whole (REN-6): framebuffers keyed by their textures, views and passes, made on first request and dropped when the device frees a texture they use. |
| `PipelineCacheRd.hpp`, `.cpp` | Godot's `PipelineCacheRD` whole (REN-6): one shader's render pipelines, one per vertex format, framebuffer format, wireframe, pass and boolean specialization. |
| `RendererUtilities.hpp`, `.cpp` | Godot's storage utilities whole (REN-6): `Dependency` and `DependencyTracker` (an instance hears of a change or deletion of what it depends on) and the `RendererUtilities` interface. |
| `ForwardIdStorage.hpp` | Godot's `ForwardIDStorage` whole (REN-6): the ids a forward renderer gives the lights, probes and decals it clusters; this base gives none. |
| `RendererMeshStorage.hpp`, `.cpp` | Godot's `RendererMeshStorage` (REN-6): the interface the mesh storage implements, with the multimesh physics interpolation (the previous and current ticks, fast and high quality) that Godot's base keeps. |
| `MeshStorage.hpp`, `.cpp` | Godot's mesh storage (REN-6, step 5, part 6): meshes (surfaces and their vertex, attribute, skin, index and blend shape buffers, a vertex array per input mask, LODs, bounds, materials, shadow meshes, region updates) and multimeshes (transforms, colors and custom data with Godot's dirty regions, motion vectors, indirect draws, visible instances); the skeletons and mesh instances wait for checkpoint 6. |
| `SurfaceArrays.hpp`, `.cpp` | The RenderingServer's surface packing (REN-6, step 5, part 6): a surface's arrays (Godot's `Array` of Variants as typed vectors) to Godot's `SurfaceData` and back, with compression, blend shapes, LODs, bones and the custom formats; Godot's `SurfaceData` and `MeshInfo`. |
| `Utilities.hpp`, `.cpp` | Godot's RD utilities whole (REN-6, step 5, part 6): what a RID is, freeing it, the dependencies an instance takes, the visibility notifiers, the update of the dirty resources, the timestamps, the memory info, the video adapter, the texture compression features and the limits. |
| `HandlePool.hpp` | Phase A's handle pool for the scene renderer's own records (instances and lights; textures, materials and meshes are the storages' RIDs since parts 3, 5 and 6); it moved here from the device in REN-6 step 3 and goes when step 6 ports Godot's scene renderer, whose RID owners replace it. |

Filled by REN-3; REN-6 (checkpoint 1, step 3) adds the uniform set cache and moves the handle pool here; step 5 ports Godot's storage, in parts (part 1: the dependency tracker, the framebuffer and pipeline caches, the forward ids; part 3: the texture storage and its base; part 4: the render targets, with the render buffers' MSAA helpers; part 5: the material storage and its base, the
instance uniforms, the texture blit; part 6: the mesh storage and its base, the surface packing, the utilities; part 7:
the render scene buffers and scene data with their bases and the custom data's base).
