# Runic::Renderer — module contract

Group: Presentation · Headless: **no** · Target: `Runic::Renderer` (`runic_renderer`) · Packages: REN-1 to REN-5
(then REN-6 to REN-13)

Source: RunicDocs › Architecture › Repositories, build targets and processes (Engine modules: Runic::Renderer);
Godot-derived code (Engine) (The boundary of every derived module; What we take); Standalone runtime and editor
(Engine); Concurrency and names (threads that touch the GPU); Modules, work packages and the implementation contract
(REN-1 to REN-5); Render data, extraction and world UI (Debug layers first; RenderData in Core: camera-relative per cell; The
presenter); Client runtime (the renderer; precision); Debug drawing (Engine) (Drawing
DebugGeometry on the renderer); Development › Slice 2 · Render device, Slice 3 · Shaders, Slice 4 · First lit scene,
Slice 5 · Debug drawing and the overlay, Slice 8 · Moving entities. Status: **REN-1 implemented** (Phase A, slice 2); **REN-2 implemented**
(Phase A, slice 3); **REN-3 implemented** (Phase A, slice 4); **REN-4 implemented** (Phase A, slice 5); **REN-5 implemented** (Phase A, slice 8). The folder
map
and the Origin table are in [README.md](README.md); the packages are
[RunicEngine#204](https://github.com/PedroVicente98/RunicEngine/issues/204),
[RunicEngine#205](https://github.com/PedroVicente98/RunicEngine/issues/205),
[RunicEngine#206](https://github.com/PedroVicente98/RunicEngine/issues/206),
[RunicEngine#207](https://github.com/PedroVicente98/RunicEngine/issues/207) and
[RunicEngine#258](https://github.com/PedroVicente98/RunicEngine/issues/258).

## Purpose

The Engine's renderer: Godot 4.8's rendering code (Phase A ported 4.7.2; REN-14 brought its 4.8 changes), copied once
and rewritten in Runic types, rung by rung. REN-1 is
the first rung, the **render device**: Godot's RenderingDevice, its render graph and its Vulkan driver. Everything the
later rungs (storage, the scene renderer, effects, the canvas) draw goes through it. REN-2 is the second, the
**shaders**: Godot's shading language (its preprocessor, parser and GLSL compiler), GLSL to SPIR-V, the layout a
shader declares read from its SPIR-V, the pipeline cache, and the built-in GLSL compiled at build time. REN-3 is
the third, **storage and the scene renderer**: Godot's texture, material, mesh and light storage, render targets,
culling and the Forward+ path (depth prepass, opaque pass, directional shadow, tonemapper), drawing with Godot's own
scene shader (`scene_forward_clustered.glsl`) and checked against images the official Godot 4.8 binary renders of
the same scenes. REN-4 is the fourth, **debug drawing**: Core's DebugGeometry (CORE-3) drawn by the scene renderer's
debug layer, as Godot draws its editor gizmos (unshaded materials that take the vertex color, one depth-tested and one
drawn over the scene, in the transparent pass), the layer toggles, Godot's basic view modes and its render info.

## Public API

`RenderDevice.hpp`, `RenderDeviceTypes.hpp`, namespace `Runic::Renderer`. Since REN-6 checkpoint 1 (step 3) the device
is Godot 4.8's `RenderingDevice`, its public API one to one (PascalCase names, Godot's order and arguments; Godot's
default arguments are named constants such as `kBufferStart`, `kToBufferEnd`, `kSingleInstance`); each function
forwards to Godot's whole class, `Detail::RenderingDevice` (`Source/Device/RenderingDevice.*`, private):

- `RenderDevice::Create(RenderDeviceSpec)` does what Godot's DisplayServer does: it opens Vulkan through the loader
  found at run time (volk), makes the context, picks a GPU as Godot's `initialize` does (`RUNIC_GPU=<index>` as
  `--gpu-index`), turns on the validation layer (`Validation`: off, if available — the default in debug builds —,
  required) with synchronization validation, and VK_EXT_debug_utils for names and labels. With `spec.window` it first
  makes the window's surface and screen (`kMainWindowId`): that device is Godot's main instance, which presents
  (`SwapBuffers(kPresentScreens)`) and keeps the pipeline cache. A device without a window is one of Godot's local
  devices: it renders offscreen and `Submit` and `Sync` run its frames (`CreateLocalDevice` makes one on the same GPU).
  `WindowCreate` and `WindowDestroy` give further windows their surface and screen (Godot's `create_sub_window`).
- Resources, Godot's: buffers (`StorageBufferCreate`, `UniformBufferCreate`, `VertexBufferCreate`,
  `IndexBufferCreate`, `TextureBufferCreate`, `BufferUpdate`, `BufferCopy`, `BufferClear`, `BufferGetData`), textures
  (`TextureCreate`, `TextureCreateShared`, `TextureCreateSharedFromSlice`, `TextureUpdate`, `TextureGetData`,
  `TextureGetFormat`, copies, clears and resolves), samplers, vertex formats and arrays, index arrays, shaders
  (`ShaderCompileBinaryFromSpirv`, `ShaderCreateFromBytecode`, `ShaderCreateFromSpirv`; the layout is the shader
  container's reflection), uniform sets, render, compute and ray tracing pipelines, framebuffers and their formats,
  acceleration structures; `FreeRid` (which also frees what depends on the resource, as Godot's does) and
  `SetResourceName`. Handles are typed RIDs (`BufferId`, `TextureId`…, Core's `TypedRid`): a freed one names nothing.
- Screens: `ScreenPrepareForDrawing` (acquire; the window's size is read first and the swap chain made again when it
  changed), `ScreenGetWidth`, `ScreenGetHeight`, `ScreenGetFramebufferFormat`, `DrawListBeginForScreen`.
- Lists: draw lists (`DrawListBegin` with Godot's draw flags, clear values and region; bind pipeline, uniform set,
  vertex array or buffers, index array, push constant; draws and indirect draws; scissor), compute lists and ray
  tracing lists; `DrawCommandBeginLabel` and `DrawCommandEndLabel`.
- Frames: `SwapBuffers` (end, submit, present, begin the next frame), `Submit` and `Sync` (local devices),
  `GetFramesDrawn` (Godot's count: it starts at the frames in flight and counts every frame begun, the frame a swap
  chain's creation or resize flushes included), timestamps (`CaptureTimestamp`), and the device's queries
  (`GetDeviceName`, `GetDeviceApiVersion`, `GetDeviceType`, `LimitGet`, `HasFeature`, `GetMemoryUsage`…).
- Runic's additions: `ValidationMessages()` (whether the layer is on, and the errors and warnings it reported; each is
  also logged), `FreeRidIfValid` (frees a held RID the device still has, then clears it), `SpanOfOne` (Godot's
  `VectorView` of one value), `BytesOf` and `BytesOfValue`, `TextureUsageBits`.
- The pipeline cache is Godot's: only the main instance keeps one, in the folder `RenderDeviceSpec::pipelineCachePath`
  names (Godot's `user://vulkan/`; empty: none), in `pipelines.<method>.<device>[.editor].cache`; it is loaded when
  the driver accepts it, ignored otherwise, and saved when it has grown (in chunks while running, and at the end).
- `BakedShader.hpp` (REN-2): `BakedShader`, `BakedVariant`, `BakedStage`, what a header written by
  `runic_renderer_bake_shader` defines: SPIR-V per variant, `Find(defines)`, and `Source(defines)`, the stages and the
  name `ShaderCreateFromSpirv` takes.

The build-time half is CMake: `runic_renderer_bake_shader(<target> NAME SOURCE HEADER NAMESPACE [VARIANTS]
[INCLUDE_DIRS])` (the module's `CMakeLists.txt`) runs the bake tool, `runic-shader-bake` (`Bake/`), on a GLSL file in
Godot's format when the target builds and writes a header of SPIR-V; a GLSL error fails the build with its file and
line. The module bakes its built-in shaders (`Source/Shaders/BuiltIn/`) for itself; programs bake theirs.

REN-3 and REN-4 needed texture types, views and slices, samplers, index buffers, several vertex buffers, depth
attachments, pipeline states, specialization constants, the wireframe state and the scissor. Phase A added them to its
own device; since step 3 they are Godot's own calls (`TextureCreateShared`, `TextureCreateSharedFromSlice`,
`SamplerCreate`, `IndexArrayCreate`, `VertexFormatCreate`, `PipelineRasterizationState::wireframe`,
`DrawListEnableScissor`…).

`SceneRenderer.hpp`, `SceneTypes.hpp` (REN-3): one `SceneRenderer` on a device holds what Godot reaches through the
RenderingServer and its RSG globals (the renderer context):

- Materials: `CreateMaterialShader` (a spatial shader in Godot's shading language, kept by Godot's material storage
  since REN-6 step 5, part 5; a broken one, or one of another `shader_type`, fails with `path:line: message`; the files
  it includes come through `SetShaderIncludeLoader`), `CreateMaterial`, `SetMaterialParameter` (a `ShaderValue` of the
  uniform's property type: a `source_color` uniform takes a `Color`, a sampler a texture); Godot's StandardMaterial3D
  and ORMMaterial3D (`CreateStandardMaterial3D`, `CreateOrmMaterial3D`, `SetMaterialProperty` by the inspector's name,
  REN-6 checkpoint 1, step 7).
- `CreateTexture2D` (RGBA8 images, or any Core `Image` since REN-6 step 5, part 3), `CreateTextureLayered` and
  `CreateTexture3D` (REN-6 checkpoint 1, step 7), `CreateMesh` (surfaces from
  Godot's arrays, packed as Godot packs them, vertex colors and second UVs since step 7), `GetMeshAABB`.
- The scene: `CreateInstance` (a mesh and a transform), `SetInstanceTransform`, `SetInstanceMaterialOverride`,
  `CreateDirectionalLight` (orthogonal shadow), `SetLightTransform`, `SetEnvironment` (background color, ambient color,
  the linear tonemapper).
- `CreateRenderTarget` (a Godot viewport with its render target and camera, since REN-6 step 6, part 5),
  `GetRenderTargetTexture` (its viewport texture, whose alpha reads as one, since step 6, part 4),
  `Render(target, CameraSpec)` (the viewport drawn once through `draw_viewports`, recorded into the device's frame; a
  target of a pixel is not drawn), `BeginFrame(frameStep)` and `EndFrame(present)` (the rendering server's frame on the
  compositor: its clock, the timestamps' frame begin, the swap; since part 5),
  `LastRenderStats` (visible and culled instances, shadow casters, Godot's render info), `Free`. What a user made and
  did not free (textures, render targets) is freed with the renderer.
- REN-4: `SetDebugGeometry` (Core's `DebugGeometry`, with the `DebugMeshLibrary` its mesh instances name; copied,
  drawn by every following `Render`), `SetPhysicsGeometry` (slice 11: the physics geometry layer, Core's
  `RenderFrame::physics` as Physics draws it, drawn the same way and toggled apart), `SetDebugLayerVisible` /
  `IsDebugLayerVisible` (`DebugLayer::Shapes`, `DebugLayer::Physics`), `SetViewMode` / `GetViewMode` (`Normal`, `Unshaded`, `Wireframe`, `Overdraw`), the render info in
  `RenderStats` (objects, primitives and draw calls for the camera's passes, the shadow's and the debug layer's part;
  the debug vertices drawn), and `BlitRenderTargetToScreen` (a target drawn over a screen's open draw list, as Godot's
  `blit_render_targets_to_screen` does, so a program shows its scene and may draw an overlay in the same list).
- REN-5, the presenter and camera-relative cells:
  - `CameraSpec::origin`: the 64-bit place the scene's space starts at. The camera's transform and the debug geometry
    are relative to it; an instance keeps its render cell (Core's `RenderData::RenderCell`, 64 m) and its transform
    inside the cell, and `Render` adds one offset per visible cell, worked out in 64 bits from the origin. An instance
    made with `CreateInstance(mesh, transform)` lies in cell (0, 0, 0); `CreateInstance(mesh, cell, transform)` (added
    in slice 12 for RunicClient's cooked meshes) puts it in a cell, its transform relative to the cell's corner.
    Nothing is rebased: a camera that moves changes no instance. A mesh's triangles are clockwise seen from the front
    (Godot's); an instance whose transform mirrors draws with its winding flipped.
  - `PresentShapes(ShapeInstanceList)`: Core's shape instances straight into the instance storage, keyed by their
    `RenderInstanceId`; created, updated in place or freed by what the list's revision, base and changed indices say
    (`ShapePresentStats`); `PresentedShapeCount`. Shapes draw lit from a unit mesh per kind (a capsule's mesh per
    diameter and height) with one material per color.
  - `RenderStats::cellOffsets`: the cells given an offset in the last frame.

Material shaders (code in Godot's shading language) compile at run time inside the module, as Godot's do (REN-6
checkpoint 1, step 5, part 5): the facade does what Godot's `Shader` resource does (`Shader::set_code` preprocesses the
code; a preprocessor error goes on to the parser, which reports the first directive's line, D85), and Godot's material
storage (`Source/Storage/MaterialStorage`) keeps the shader and asks the scene shader for its data: its `set_code`
compiles the code with Godot's shader compiler (`Source/Shaders/ShaderCompiler`, REN-2) and Godot's `ShaderRD`
(`Source/Shaders/ShaderRd`, step 4) puts the translation into the scene shader's template and compiles each variant, as
Godot's `version_set_code` and `version_get_shader` do. A material that does not parse reports its file (an
`#include`d file when the error is there) and line; GLSL that does not compile logs Godot's "Error compiling" with the
numbered code, and the material fails. The storage also keeps the materials and their uniform sets (updated when the
frame begins, as Godot's `update_dirty_resources` does), the default samplers, the global shader uniforms and an
instance's uniforms in their buffer, and the texture blit's shader and default material, which a drawable texture's
blit uses.

## Owns

- The Vulkan instance, the debug messenger, the GPU choice, the device and its graphics-and-present queue.
- Every GPU object the device creates, its memory (VMA) and its deferred destruction: an object freed during a frame
  is destroyed when the GPU has finished every frame that could use it.
- The render graph: every command is recorded into it, never straight into a command buffer. It links each command to
  the commands before it that touch the same resources, computes the barriers (stages, access, image layouts), sorts
  the commands into levels and issues one grouped barrier per level, as Godot's does.
- The shader code (REN-2, `Source/Shaders/`): the preprocessor (macros, `#if` conditions, includes through a loader the
  caller gives), the parser with its built-ins per shader mode (`ShaderTypes`, built once and never changed) and
  warnings, the GLSL compiler of Godot's shading language, GLSL templates in Godot's `.glsl` format, glslang (GLSL to
  SPIR-V, Vulkan 1.1 and SPIR-V 1.3, no optimizer; initialized once per process) and SPIRV-Reflect (layouts). In
  development builds also the editor's side of the language: the preprocessor's errors, disabled regions and
  completion, and the parser's code completion and call hints (REN-6 checkpoint 1, step 4).
- Godot's device state (REN-6): the RID owners and the dependencies between resources, the staging buffers for
  uploads and downloads, the transfer workers, the linear uniform set pools, the framebuffer and vertex formats, the
  frames in flight (Godot's frame queue size, 2 by default: command buffers, fences, semaphores and the resources each
  frame frees once its fence has signaled), the shader cache, and the pipeline cache (one per main instance).
- The render passes and framebuffers Godot's framebuffer cache makes per framebuffer and its draw flags.
- Swap chains: one per screen (window), made on its first `ScreenPrepareForDrawing` and again when the window's size
  changes or Vulkan reports it out of date (each time after flushing every frame, as Godot does).
- The storage (REN-3, `Source/Storage/`): Godot's default textures and samplers, textures (Godot's texture storage since
  REN-6 checkpoint 1, step 5, part 3: 2D, layered and 3D textures, proxies, drawables, placeholders, canvas textures),
  shaders and materials (Godot's material storage since part 5: their uniform buffers and texture sets, the queue of
  their updates, the default samplers and a viewport's own, the global shader uniforms' buffer with the instances'
  slots in it, the texture blit's shader and default material), meshes and multimeshes (Godot's mesh storage since
  part 6: each surface's vertex, attribute, skin, index and blend shape buffers in Godot's packed format, a vertex array
  per shader input mask, its LODs and bounds; a multimesh's buffer, with its motion vectors, its CPU cache, its indirect
  commands and uniform sets), the visibility notifiers (Godot's RD utilities, part 6), render targets (Godot's since part 4: the color, its multisampled
  color, its views' slices, the back buffer and its mipmaps, the overrides' slices, the SDF's dummy texture, and their
  framebuffers from the framebuffer cache), and each render target's render buffers (Godot's scene buffers since part
  7: the internal color, the depth, the MSAA, velocity, upscaled and blur textures by context and name, with their
  slices and views, the samplers and the effects' custom data).
- The debug layer (REN-4, `Source/Scene/`): one mesh surface per batch and primitive refilled each frame from the
  DebugGeometry (packed as Godot's ImmediateMesh packs one: positions, then RGBA8 colors and uvs; since part 6), the text's quads with an 8×8 bitmap font, the cached
  debug meshes uploaded when the library's revision changes, the debug materials (Godot's gizmo materials, made by
  StandardMaterial3D since REN-6 checkpoint 1, step 6, part 6: unshaded, vertex color, one with depth test and one
  without), the overdraw material and the blit to a screen.
- The scene resources (REN-6 checkpoint 1, step 6, part 6, `Source/Scene/`): the `ResourceServer` the materials and
  shaders call and BaseMaterial3D's shared state (its shaders per key, the dirty list, the 2D materials), which the
  facade flushes as each frame begins.
- The presenter (REN-5, `Source/Scene/`): the map from `RenderInstanceId` to the instance it made, each shape as it
  was last applied, the last revision applied, the unit meshes per shape kind, the capsule meshes per size and the
  materials per color; and `CellOffsets`, the offset of each cell a frame uses.
- The scene renderer (REN-3, `Source/Scene/`): the handles of `SceneRenderer` (shaders, materials, instances, lights),
  the frustum culling of the view and of the sun's shadow (`SceneCull`), the scene shader with its variants and
  pipelines (`SceneShaderForwardClustered`), the scene data (Godot's `RenderSceneDataRD`, whole since step 6, part
  4), Godot's RD scene renderer (`RendererSceneRenderRd`: `render_scene`, the render buffers' creation, the post
  process and tonemap) and its Forward+ frame (`RenderForwardClustered`: the render buffers' data, the lookup textures,
  the base and pass uniform sets, the passes, the stand-in directional shadow atlas), the tonemapper
  (`Source/Effects/ToneMapper`).

## Does not own

- The window, its events and its surface's lifetime rules (Runic::Window; the device destroys the surface it was
  given before the window closes, as the Window contract asks).
- Assets (textures and meshes come in as data; loading them is the caller's), the render thread (REN-5), the
  presenter's change lists (REN-5). Global shader uniforms (an empty buffer is bound; step 5) and the shader editor
  itself (EDT), which asks this module for the completion. Omni and spot lights, sky, fog, GI, decals, particles, reflection probes, lightmaps and the post
  effects (REN-6); the parallel-split directional shadows (REN-6).

## Allowed dependencies

Runic::Core, Runic::Math (public); Runic::Window (private, only from `Source/Boundary/`); Vulkan-Headers, volk, the
Vulkan Memory Allocator, glslang and SPIRV-Reflect (private); font8x8 (private, public domain: the 8×8 bitmap font
of the debug text, REN-4); Godot's image decompressors' libraries (private, REN-6 checkpoint 1, step 5, D92): bcdec
(MIT or Unlicense, at Godot's commit), Godot's etcpak block decoders (`thirdparty/etcpak/DecodeRGB`, BSD-3-Clause,
pinned files, D94, over etcpak 2.1's tables) and astc-encoder 5.7.1 (Apache-2.0, the Importer's pin; its context takes
no parent); Embree 4.4.0 (private, Apache-2.0, Godot's pin, REN-6 checkpoint 2, step 2): the occlusion culling's ray
caster, built as Godot builds it. Runic::Assets is allowed by the catalog and used from REN-3.

## Forbidden dependencies

Flecs, Jolt, the Simulation and every domain module: presentation reads only the extracted RenderFrame (from REN-5).
No Vulkan, volk, VMA, glslang, SPIRV-Reflect or Embree type in `Public/`. Derived code (everything in `Source/` outside `Boundary/`) includes no other
module but Core and Math: `_runic_check_boundary_includes` fails configure otherwise.

## Threading and tick model

One thread owns a device and calls every function: the main thread in Stage A (the threading page's P2), REN-5's
presenter included (`PresentShapes` runs on that thread, between frames). The
device never reads the wall clock. `BufferGetData` and `TextureGetData` (which flush and wait, as Godot's do), `Sync`,
a swap chain's creation or resize, the device's destruction and the wait at the start of a frame (for the frame the
frame queue reuses) are the only waits for the GPU. With `RenderDeviceSpec::workerPool` (Core's `WorkerPool`, Godot's
WorkerThreadPool) the graph records its secondary command buffers and the pipeline cache is saved on the pool's
workers; without one, on the calling thread.
The shader code holds no shared mutable state: a preprocessor, parser or compiler object belongs to one thread, and
several threads may each compile their own (the built-in tables are built once, thread-safely; glslang is initialized
once per process). Translating never touches the device. `ShaderRd` is Godot's: a version's groups compile as group
tasks on the device's worker pool (the variants of a group in parallel, Godot's WorkerThreadPool), each version has its
own mutex, and the shaders are made through the device's thread-safe calls; the thread that waits for a version (the
device's thread) drives the pool, which Core's pool allows one thread at a time. Without a pool every variant compiles
on the calling thread. The cache folders and the embedded-version set are statics, as Godot's are. The occlusion
culling's work runs on the device's pool as Godot's runs on WorkerThreadPool: the camera's rays, a large mesh's vertex
transforms and many instances' updates in group tasks, the rays a tile a task; a scenario's scene is built by jobs of the
pool that join Embree's commit (`rtcJoinCommitScene`), as many as Embree's device has threads (Godot's: the processors
but two) and the pool has threads besides the driving one, while the frames go on with the last scene built; Embree
starts no thread of its own (D159). Without a pool, or with a pool of one worker, it all runs on the calling thread, the
build at once. A `SceneRenderer` belongs to its device's thread: every call,
`Render` included, is made there; `Render` records into the device's frame and waits for nothing.

## Data ownership

Descriptions are copied at creation (SPIR-V included). A baked shader's SPIR-V is the program's read-only data; a
`ShaderRd` version owns its variants' shaders and their container bytes (freed with `VersionFree`; a version still
alive when its `ShaderRd` goes logs Godot's "were never freed" and is freed), and a material's shader data owns its
version.
Readbacks return new byte vectors. A resource's initial data and `BufferUpdate` and `TextureUpdate` data are copied into
staging memory at once (or, for a buffer the CPU can map, written directly, as Godot does); the copy into the resource
runs before the frame's later commands that use it, ordered by the graph. The scene renderer copies what it is given (mesh arrays into GPU buffers,
images into textures, parameters into the material), and a material keeps its shader alive while it uses it.

## Integration points

- RunicClient (Engine/Programs) creates a device and a SceneRenderer for its window (`DebugSceneLayer`, slice 5): a
  lit scene with the debug shapes over it, rendered to a target and blitted to the screen, the development overlay
  drawn into the same screen list, so a run shows the device, the swapchain, resizing, the scene, the debug layers and
  the view modes working; with no Vulkan GPU it logs why and runs on (`programs.runic_client_draws`).
- The development overlay (DEV-1, Runic::DevOverlay) bakes its shader with `runic_renderer_bake_shader` (REN-2), draws
  through the RenderDevice, and toggles the debug layers and view modes through `SceneRenderer`.
- REN-3's and REN-6's reference scenes (`Tests/References/`): a Godot project per scene that the official Godot 4.8
  binary renders (`render_reference.sh`, on lavapipe under an X server such as Xvfb), writing the reference image, its
  raw pixels and `scene.txt`, every number the Runic test builds the same scene from (`Tests/ReferenceScene.hpp` reads
  them and compares the images). The match is 99% of the pixels
  within 8/255 on every channel (the owner's tolerance, 2026-12-11).
- REN-4 draws debug geometry through the scene renderer; REN-5 feeds it the presenter's change lists: a client
  program reads the newest RenderFrame (Core's `RenderFrameExchange`), calls `PresentShapes(frame.shapes)` and
  `Render` with the frame's camera, its origin the frame's; reading frames on a render thread of its own comes with
  the package that moves rendering there (an open item); REN-6 adds Godot's other lights and effects to the same passes.

## Godot-derived code

| Kept from Godot | Left for later rungs (Stage A) |
| --- | --- |
| The graph, whole (REN-6 checkpoint 1, step 3): usages, trackers, adjacency, levels, the priority order inside a level, grouped barriers, labels per level with the kind of work, texture slices and partial coverage, discardable attachments, secondary command buffers and the split swap chain command buffer, ray tracing and acceleration structures, timestamps, driver callbacks, workarounds | Nothing |
| The device, whole (step 3): RID owners and dependencies, deferred frees per frame, staging buffers, transfer workers, linear uniform set pools, vertex formats and index arrays as objects, draw, compute and ray tracing lists, screens, `swap_buffers`, local devices, frames in flight, multiview, VRS, breadcrumbs, the shader and pipeline caches; the uniform set cache, `MultiUmaBuffer`, the shader library interface and the shader include database | Godot's script bindings (`_bind_methods` and the `RD*` resource wrappers): Runic has no scripting of the device |
| The driver interface and the Vulkan driver, whole (REN-6 checkpoint 1, step 2): the context, the device and its extensions, VMA, buffers (dynamic and persistent ones too), textures and their shared slices, samplers, vertex formats, barriers, fences and semaphores, queues and pools, swap chains, shaders from Godot's container with re-spirv, uniform sets and their linear pools, transfers, render passes and subpasses, pipelines and their cache, compute, ray tracing, timestamps, labels, breadcrumbs and the device fault report | Android's Swappy and pre-rotation (Godot compiles them only on Android); the device's use of the rest (step 3) |
| The storage and the scene renderer (REN-3): the dependency tracker, the framebuffer and pipeline caches and the forward ids whole (REN-6 checkpoint 1, step 5); Godot's image decompressors (its bcdec, etcpak and astcenc modules) whole, on Core's Image (step 5, part 2); Godot's texture storage and its base, the textures whole, with every default texture and Godot's format tables (step 5, part 3); Godot's render targets whole but for the canvas's SDF and the back buffer's copy effects, with the render buffers' MSAA helpers (step 5, part 4); Godot's material storage whole with its base, the global and instance uniforms and the scene shader's ShaderData and MaterialData (step 5, part 5); Godot's mesh storage whole with its base, the RenderingServer's surface packing, the transform interpolator and the RD utilities, but for the skeletons and mesh instances (step 5, part 6); Godot's render scene buffers whole, with their configuration and the custom data's base, and the render scene data but for its `update_ubo` (step 5, part 7); the directional light and its shadow atlas, the render scene data and buffers, RenderForwardClustered's render lists, depth prepass, opaque and shadow passes, the DFG integration, the tonemapper; Godot's scene shader whole, on Godot's pipeline hash map (step 6, part 1); RenderForwardClustered's geometry instances with their surface caches and dependencies, the pipelines compiled ahead per surface and mesh, Godot's render lists with their sorts, instance data and repeats (multimeshes and the mesh LODs included), the render list template with the ubershader fallback, `_setup_environment` and the render pass uniform set, the shadow passes, the light storage's format functions (step 6, part 3); Godot's RD scene renderer, the forward renderer's frame (`_render_scene` and its passes, the render buffers' data, the lookup textures, the base set), `update_ubo` and the tonemapper (step 6, part 4); Godot's compositor (`RendererCompositorRD`) and viewports (`RendererViewport`) whole but for what their own rows name (step 6, part 5); Godot's material resources whole: Material, ShaderMaterial, BaseMaterial3D with StandardMaterial3D and ORMMaterial3D, PlaceholderMaterial and the Shader resource (step 6, part 6); Godot's DynamicBVH and BinSortedArray whole, with the math the culling calls, bit for bit (REN-6 checkpoint 2, step 1); Godot's occlusion culling whole, the base with its depth buffer and the raycast module's on Embree 4.4.0, the viewports' buffers on it (step 2); Godot's scene cull whole but its frame: cameras, scenarios, instances and their bases, the pairing, visibility ranges and parents, the dirty-instance update, `update` and `free`, the cull queries, on a pair of trees per render cell (step 3, D160) | RendererSceneCull's frame (`render_camera`, the visibility and scene culls, the directional shadows: Phase A's frustum test per instance stands for it until checkpoint 2, step 5) and the light culler (step 4), the parallel-split shadows, omni and spot lights with the cluster builder (an empty cluster buffer is bound), MSAA in the scene passes, decals, GI, sky, fog, particles, blend shapes, skeletons and mesh instances (checkpoint 6), the scene cull's use of the occlusion buffers (step 5), the alpha-scissor path (transparent materials draw from REN-4); the viewports' canvases (REN-7) and shadow atlas (checkpoint 3); the materials' `_mark_initialized` (REN-7), texture streaming (checkpoint 6), `inspect_native_shader_code`, `get_argument_options` and configuration warnings (slice 18); XR and the Compatibility renderer are excluded |
| The debug drawing (REN-4): the editor gizmos' materials, StandardMaterial3Ds made as `create_material` makes them since step 6, part 6 (unshaded, vertex color as albedo in sRGB, transparency, both faces, no fog, `no_depth_test` for the overlay), the alpha pass for transparent elements sorted back to front, Godot's overdraw material and its black clear, the unshaded mode (no lights, an ambient light of 1), the wireframe raster state, the render info counted per render list, the blit to a screen | Godot's other 25 view modes (lighting, normal buffer, GI and the cluster views), its MSDF text for labels (the Text module's; a bitmap font stands for it), gizmo handles and picking (the editor's), thick lines as quads |
| The shading language (REN-2): the preprocessor, the parser with its constant folding, built-ins and warnings, the GLSL compiler, glslang's settings, the reflection of uniform sets and push constants, the pipeline cache's header; ShaderRD whole (REN-6 checkpoint 1, step 4): `glsl_builders.py`'s sections and includes, the stage templates, variants and groups, versions compiled as group tasks, placeholders, the shader cache on disk in Godot's format, the native source code; the editor's side in development builds (step 4, part 3): the preprocessor's editor entry and the parser's code completion with Godot's `EditorLanguage` types | Global shader uniforms (step 5), the SPIR-V container formats of other drivers, the shader include resource (a loader the caller gives stands for it), the compressed embedded code of Godot's generated headers (D82) |

One change from Godot's algorithm (EDT-1, kept in the 4.8 port): every reader of a write in the frame carries the
write's memory dependency itself. Godot's graph gives it to the first reader only, and a later reader that depends on
less sorts into an earlier level, ahead of that barrier (Phase A found it in the editor's two screens, which read one
uploaded index buffer; `RenderGraphTest.EveryReaderOfAWriteWaitsForItEvenWhenReorderedFirst`). Phase A also left out
the barrier before a resource's first use (from no access); the 4.8 port keeps Godot's
(`RenderGraphTest.AResourcesFirstUseStartsItsLevelWithABarrierFromNoAccess`).

Changes in the shader code (REN-2), each a bug or a dependency Godot has and Runic does not:

- The preprocessor's conditions run on Godot's Expression (REN-6 checkpoint 1, step 7, part 3), with what only the
  scripts' Expression reaches left out (D153), ASCII identifiers (D154) and Godot's undefined integer arithmetic as
  x86-64 gives it (D155). Phase A's own evaluator, which fixed Godot's lost `^` and `~`, is gone: the bug is Godot's
  again (P96).
- Constant folding of `mat4 * vec4` reads the matrix from the left operand; Godot reads it from the vector.
- Godot builds the set of global built-in functions as the first parser is created and clears it as the last is
  destroyed (not thread-safe); here it is built once. `ShaderTypes` is a constant table, not a singleton the
  RenderingServer creates.
- Godot's renderer queries (low-end, XR, the rendering method, the device's varying limit) are constants: one Vulkan
  Forward+ renderer, no low-end path, no XR yet, 31 varyings.
- The compiler returns its error (file, line, message) instead of printing the shader's lines around it.
- Shader text is UTF-8 bytes (`std::string`); identifiers and numbers are ASCII, as Godot's grammar requires.
- Godot's enumerator names (`TK_*`, `TYPE_*`, `OP_*`, `SHADER_*`) stay, so the derived code reads like Godot's; the
  tables of built-ins, keywords and modes keep their literal names and values as data rows.

Changes in the storage and the scene renderer (REN-3), each a part Stage A does not need or a Godot setting it fixes:

- The scene depth is `D32Sfloat`: Godot's `D32_SFLOAT_S8_UINT` without the stencil, which nothing in Stage A reads.
- The light culler (`RendererSceneCull`'s light cull pass, which trims a light's casters further) is not run: a sun's
  casters are the instances inside its shadow camera's planes, as Godot finds them before that pass.
- Instances are drawn one by one (no repeat instancing of equal elements); the render list's sort keys stay.
  Transparent materials draw in the alpha pass from REN-4.
- A uniform set binds to any pipeline whose shader declares the same layout for that set (Godot's rule), and a set
  made from more uniforms than a shader declares keeps only those it declares, as Godot's ignores the rest. Shader
  reflection now reads the vertex inputs (`ShaderLayout::vertexInputMask`): a variant's pipeline takes only the vertex
  streams it reads, bound in order (Godot's vertex format per variant).
- Godot's project settings are constants with their default values (`RenderForwardClustered.cpp`): the roughness
  limiter on (0.25, 0.18), hard directional shadows (4 penumbra samples), soft-low positional ones, the linear
  tonemapper; the light settings Stage A's lights do not take (fade start 0.8, opacity 1, transmittance bias 0.05,
  range 5) are Light3D's defaults. One shadow pass is recorded per shadowed light.
- The best fit normal texture and the area lights' LTC tables are Godot's since REN-6 (checkpoint 1, step 6, part 4):
  the first computed at start by Godot's compute shader, the second uploaded from Godot's data.
- Godot's tables of the scene shader (the built-in renames, usage and render-mode defines) keep their literal names as
  data rows, as the shader language's tables do (REN-2), rather than a named constant per row.

Changes in the debug layer and the view modes (REN-4):

- The debug text is drawn with font8x8's 8×8 bitmap glyphs (public domain, pinned in `cmake/Dependencies.cmake`),
  billboarded at 16 pixels a glyph: RunicDocs › Debug drawing names the MSDF label path, which arrives with the world
  labels (UI-2, slice 20). **Open question for the owner**: keep the bitmap font until UI-2, or draw text another way.
- Debug geometry goes to Godot's alpha pass as gizmos do, but its streams are refilled every frame from Core's
  DebugGeometry instead of being meshes of gizmo instances; a batch's elements sort at depth 0 (drawn last among their
  priority), the overlay batch at a higher priority than the world one. Mesh storage gains Godot's color attribute
  (RGBA8, location 3; a white default buffer otherwise), line surfaces and surfaces without an index array.
- The render info counts Godot's three numbers per list as `_fill_instance_data` does (an element is an object and a
  draw call, its surface's primitives), the camera's lists in `visible` and each shadow pass's in `shadow`;
  `debug` and `debugVertices` are Runic's, the part of `visible` the debug layer adds.
- The render graph adds a memory dependency on the previous frame's write when a frame first uses a resource the
  previous frame wrote last (Godot adds only the execution dependency): the scene's per-frame buffers are rewritten
  every frame, and Godot's are copies per frame in flight, which Stage A's are not. The device gains Godot's wireframe
  raster state (where the GPU has `fillModeNonSolid`), a draw list's scissor and the `DstColor` blend factor (for
  `blend_mul`); the draw-list checks name their pipeline argument.
- Found by EDT-1 (slice 9): every reader of a frame's write carries the write's memory dependency itself
  (`ResourceTracker::writeAccess`). Godot gives it only to the first reader, or to one whose usage changes, from the
  access before it; but the levels sort commands by their dependencies alone, so a later reader that depends on less
  runs at an earlier level, ahead of that barrier. The editor drew two screens from one uploaded index buffer; the
  main screen's list also sampled the viewport's render target and sorted late, and the panel window's list read the
  indices with no barrier (synchronization validation: read after write). `RenderGraphTest.EveryReaderOfAWriteWaitsForItEvenWhenReorderedFirst`
  reproduces it on the recording driver. Readers in one level still share one barrier.

## The device's common types (REN-6 checkpoint 1, step 1)

Godot's `rendering_device_commons.h` and `.cpp` are ported whole: `Public/RenderDeviceTypes.hpp` holds every enum
and state of the header in Runic names, and `Source/Device/DeviceCommons.cpp` the format queries and name tables of
the `.cpp`.

- **Formats:** Godot's 232 data formats in its order (`DataFormat`, Vulkan's formats in Runic case), with
  `Undefined` in the place of `DATA_FORMAT_MAX`; the Vulkan driver maps them through Godot's `RD_TO_VK_FORMAT`. The
  size queries are Godot's: `FormatPixelSize`, `FormatBlockDimensions`, `FormatBlockByteSize`,
  `FormatPixelsShifted`, `ImageFormatRequiredSize`, `ImageRequiredMipmaps`, `FormatHasDepth`, `FormatHasStencil`,
  `FormatPlaneCount`, `FormatVertexSize`, and the names (`FormatName`, `TextureTypeName`, `ShaderStageName`). Godot's
  quirks stay: `D32_SFLOAT_S8_UINT` has 5 bytes ("// ?" in Godot), the unsupported ASTC sizes count as 4 x 4 blocks,
  and an unhandled format reports itself and counts 1 byte. `FormatBytes` and `IsDepthFormat` are gone.
- **Enums in Godot's order and values:** texture types (1D and 1D arrays added), samples, usage bits (at Godot's
  positions: storage atomic, CPU read, input and VRS attachments, transient, depth resolve added), swizzles, slice
  types, sampler repeat (mirror clamp to edge) and the six border colors, the shader stages (tessellation and ray
  tracing) with `ShaderStages` at `1 << stage`, the shader languages and SPIR-V versions, the 13 uniform types, the
  11 primitives, the stencil and logic operations, the 19 blend factors (equal to Vulkan's), pipeline types, dynamic
  states, the acceleration structure flags, driver resources, limits, features, subgroup operations and the driver
  workarounds.
- **States:** `PipelineRasterizationState`, `PipelineMultisampleState`, `PipelineDepthStencilState` and
  `PipelineColorBlendState` (with `CreateDisabled` and `CreateBlend`), as Godot has them; `SamplerSpec` gains
  `unnormalizedUvw`.
- **Not taken:** `VectorView` (Godot's view over its containers is `std::span` here), the class's `Object` base, and
  Godot's deprecated Vulkan aliases of `DriverResource`.
- **Later in the checkpoint:** the render pipeline takes these states in step 3 (`rendering_device`), where it keeps
  its flattened `RenderPipelineSpec` until then. The device makes the new uniform types (texel buffers, input
  attachments, dynamic buffers, acceleration structures) in steps 2 and 3. `ShaderUniform`'s length and texture
  format and `ShaderReflection`'s other fields (fragment outputs, pipeline type, multiview, dynamic buffers, compute
  local size, specialization constants by stage) come with `rendering_shader_container` in step 3.
- **Check:** `Tests/DeviceCommonsTests.cpp` (6 tests) checks the tables against Godot 4.8's values, read from its
  source: they are data, so Godot's table is the reference.

## The driver interface and the Vulkan driver (REN-6 checkpoint 1, step 2)

Godot's driver layer is ported whole: `rendering_device_driver.h` and `.cpp` (`Source/Device/DeviceDriver.hpp` and
`.cpp`: every method of the interface, its structures and Godot's trait defaults), `rendering_context_driver`
(`Source/Device/ContextDriver`), `rendering_shader_container` (`Source/Device/ShaderContainer`, which the Vulkan
container needs, ahead of step 3), and `drivers/vulkan`: `rendering_context_driver_vulkan` (`VulkanContext`),
`rendering_device_driver_vulkan` (`VulkanDriver`, Godot's 7,605 lines in its order), `rendering_shader_container_vulkan`
(`VulkanShaderContainer`), `vulkan_hooks` (`VulkanHooks`) and `godot_vulkan.h` (volk and the Vulkan headers).

- **Libraries:** the shader container compresses with zstd and smol-v, re-spirv specializes SPIR-V before the driver
  does (Godot's `RESPV_ENABLED`), and the Vulkan-Utility-Libraries give `vk_enum_string_helper.h` (pinned in
  `cmake/Dependencies.cmake`, private to the module; THIRD_PARTY_NOTICES.md).
- **Ray tracing is in:** acceleration structures (BLAS and TLAS, their builds and scratch sizes), ray tracing
  pipelines, shader binding tables and trace rays, behind Godot's switch (`kVulkanRaytracingEnabled`, on). Godot 4.8
  uses them only through the RenderingDevice API; no renderer effect traces rays yet.
- **Godot's switches are constants:** `PRINT_NATIVE_COMMANDS`, `RECORD_PIPELINE_STATISTICS` (with its CSV file),
  `RESPV_VERBOSE` and the other `#if` blocks are `constexpr` flags with Godot's values, so the code of both branches is
  compiled and kept.
- **Runic's differences, each for a reason:** errors are `Core::Result` or an empty ID with the message logged
  (`ERR_*`); the breadcrumbs (with `--accurate-breadcrumbs` as `VulkanContextSpec::accurateBreadcrumbs`) and the
  device fault report are in every build, not only in Godot's debug builds; debug utils are always asked for (names and
  labels for tools, and the messenger that counts validation messages); `vmaCalculateLazilyAllocatedBytes`, which
  Godot adds to its copy of VMA, is the same sum through VMA's public API (third-party code is never edited); and a
  device without a window (tests, tools) asks for no surface or swap chain extension, which Godot, always with a
  window, asks for unconditionally. Android's Swappy and its pre-rotation, which Godot compiles only on Android, are
  left as Godot's no-ops.
- **Godot's bugs stay:** `render_pipeline_create` leaks the shader modules re-spirv made when it returns early on an
  error, as in Godot (RunicDocs › Active development problems, P3).
- **The device and the graph follow the interface** (step 3 ports them whole): the device chooses the GPU as Godot's
  `initialize` does (the type score, the user's preference between integrated and discrete, `RUNIC_GPU` as
  `--gpu-index`), makes the main queue (and a present queue when no family presents), gives each frame a semaphore
  for a separate present queue (`_execute_frame`), makes shaders through the driver's shader container and its bytes
  (`shader_compile_binary_from_spirv`, then `shader_create_from_bytecode`), uniform sets from Godot's bound uniforms
  (a sampler with a texture as sampler and texture IDs), render passes from attachments and one subpass, pipelines
  from Godot's states with a vertex format per layout, and every buffer as a copy source and destination, as Godot's
  buffer functions do. The pipeline cache is Godot's: made only with `pipelineCachePath`, its size recorded at startup
  (`DeviceInfo::pipelineCacheSize`, replacing the bytes loaded) and saved when it has grown. The graph calls Godot's
  commands (uniform sets as spans, push constants as words, viewports and scissors as spans, the acceleration
  structure barriers), and its trackers carry Godot's subresource range.
- **Removed:** `DrawListSetDepthBias` and `RenderPipelineSpec::depthBias`, Phase A's dynamic depth bias: Godot has
  none (a pipeline's rasterization state holds its bias), and nothing called it.
- **Done in step 3:** the device takes the container's reflection, as Godot's `shader_create_from_bytecode` does, and
  Phase A's `Shaders/ShaderReflection.cpp` is gone with the device's other Phase A shapes (`RenderPipelineSpec`, the
  screens' image count).
- **Check:** the step adds no test of its own; the device, graph and scene tests run on Godot's driver, with the GPU
  and the validation layer required. `Tests/RecordingDriver.hpp` implements the whole interface.

## The device and the graph whole (REN-6 checkpoint 1, step 3)

Godot's `rendering_device.h` and `.cpp` are ported whole into `Source/Device/RenderingDevice` (every function in
Godot's order, with its checks and messages), `rendering_device_graph` whole into `RenderGraph`, with
`uniform_set_cache_rd` (`Source/Storage/UniformSetCacheRd`), `multi_uma_buffer.h` (`MultiUmaBuffer.hpp`),
`rendering_shader_library.h` (`RenderingShaderLibrary.hpp`) and `shader_include_db` (`Source/Shaders/ShaderIncludeDb`).
`Public/RenderDevice.hpp` is Godot's public API, one to one, forwarding to it (decision D55); Phase A's device
(`DeviceResources.hpp`, the device's handle pool, `RenderPipelineSpec`, `ShaderLayout` and `Shaders/ShaderReflection`,
`Flush`, `CreateScreen`, `Info()`) is gone.

- **Runic's differences, each for a reason:** errors are `Core::Result` or an empty RID with Godot's message logged
  (`ErrorChecks.hpp`, D56); profiling zones are `ProfileZones.hpp` (D60); Godot's WorkerThreadPool is Core's
  `WorkerPool`, given in the spec (none: on the calling thread); the include database is one registry per process
  (D57); there is no singleton, so the device made for a window is the main instance (D64); the device's creation and
  its windows are Godot's DisplayServer part (`Create`, `WindowCreate`, `WindowDestroy`), and a screen reads its
  window's size before it prepares (Godot's DisplayServer tells the context of a resize); the graph keeps Runic's EDT-1
  fix (above). Godot's settings the device reads (project settings, the command line, OS and Engine queries) are
  `RenderDeviceSpec` fields with Godot's defaults (D58; `GODOT_RG_*` are `RUNIC_RG_REORDER` and
  `RUNIC_RG_FULL_BARRIERS`), and the frame number Godot reads from its Engine singleton is given by the caller
  (`SetEngineFramesDrawn`, D61). Godot's `HashSet` iterates in insertion order and `std::unordered_set` does not: only
  the order in which dependents are freed differs.
- **Godot's bugs stay** (RunicDocs › Godot parity table): `VertexDescriptionKey` ignores a binding's index (in `==` and
  the hash); `FramebufferFormatKey::operator<` ignores the depth resolve attachment; `_render_pass_create` sets a
  resolve attachment's load operation by its unremapped index before the unused check (an unused one stops the
  program, as Godot's `LocalVector` does) and pushes the preserve attachments and the fragment density map reference
  unremapped; `framebuffer_format_create_empty` returns 0, not `INVALID_ID`, when its render pass fails, and so does
  `draw_list_begin_for_screen` without a surface; `hit_sbt_range_alloc` returns `ERR_UNAVAILABLE` as a range;
  `screen_get_pre_rotation_degrees` returns `ERR_CANT_CREATE` as degrees without a swap chain; trace rays and compute
  dispatches read the bound uniform set without a null check. Godot's `TextureStorage` writes `make_half_float(1.0f)`
  into its default depth texture, whose format is 16-bit unorm: the texture reads about 0.234, not 1.0.
- **Godot's behavior the tests now show:** a resource's first use starts its level with a barrier from no access;
  `GetFramesDrawn` counts the frames a swap chain's creation or resize flushes; a depth attachment takes no initial
  data (the default depth texture is made empty and then updated with Godot's `make_half_float(1.0f)`, as Godot does);
  specialization constants are checked against the shader's types (`sc_emulate_point_size` is a bool); a draw whose
  vertex count does not fit the pipeline's primitive is refused — which found a Phase A bug: the debug layer's streams
  drew their lines as triangles on a stream's first frame (the upload made the surface again after its primitive was
  set).
- **The callers moved to Godot's calls in the same step** (decision D65, a change outside the module's package scope
  recorded as such): the storage, the scene shader and Forward+ passes (Godot 4.8's draw flags per pass, the tonemap
  pipeline made per framebuffer format, as Godot's `PipelineCacheRD`), the debug layer and the blit; DevOverlay's and
  EditorUI's ImGui renderers (a vertex format of ImGui's vertex, an index array per command freed at the next upload,
  a pipeline per framebuffer format); RunicClient and the RunicEditor.
- **Tests rewritten on Godot's API:** `RenderDevice.*`, `DeviceResources.*`, `OffscreenScreen.*`,
  `PipelineCache.*` (on an offscreen window: only a window's device keeps a cache, checked through its file),
  `MaterialShader.DrawsWithItsUniforms`, `BakedShader.*` and `ShaderReflection.*` (through the shader container), and
  `RenderGraphTest.*` (Godot's graph reports no statistics: the levels are read from the labels Godot gives each
  level). The other tests read back with `TextureGetData` and `BufferGetData`, and a windowless device runs its frames
  with `Submit` and `Sync`.
- **Check:** `RunicRendererTests` (110 tests), `RunicDevOverlayTests` (10) and `RunicEditorUITests` (17) pass with the
  GPU and the validation layer (synchronization validation included) required on Intel (Mesa); the first lit scene
  still matches Godot 4.8's image on 99.997% of the pixels.

## The shader variants and their cache (REN-6 checkpoint 1, step 4)

Godot's `shader_rd.h` and `.cpp` are ported whole into `Source/Shaders/ShaderRd` (every function in Godot's order,
with its checks and messages), and the part of Godot's build that turns a `.glsl` file into a ShaderRD class
(`glsl_builders.py`: `include_file_in_rd_header`, `build_rd_header`) into `BuildRdShaderCode`
(`Source/Shaders/ShaderTemplate`). Phase A's template (`ShaderTemplate::Parse` and `Build`) and its material compile
(`BuildMaterialVariant`, `CompileMaterialShader`) are gone (decision D83).

- **The split (D82):** `ShaderTemplate` holds the half of ShaderRD that needs no device: the stage templates cut at
  their markers (`_add_stage`) and the code a variant gets (`_build_variant_code`, `_build_variant_stage_sources`);
  `ShaderRd` holds the rest and owns a `ShaderTemplate`. The bake tool (`runic-shader-bake`) runs the same two halves
  ahead of time, so a baked shader's stages are the ones `ShaderRd` would compile (the ten baked headers came out
  byte for byte the same). Godot's build generates a class per `.glsl` file; `GeneratedShaderRd` stands for those
  classes, built from `BuildRdShaderCode`'s result at run time (Runic embeds the files as text).
- **What Godot reads from elsewhere:** the engine's version and commit under Godot's labels in the base hash (Core's
  `EngineVersion.hpp`, D81), the SHA-256 and SHA-1 texts (Core's `CryptoCore`, D79), the rendering driver's name
  (`RenderDeviceSpec::renderingDriver`, Godot's `OS::get_current_rendering_driver_name`), whether SPIR-V carries debug
  information (`generateSpirvDebugInfo`, D58), and the WorkerThreadPool (the device's `WorkerPool`).
- **Godot's bugs stay** (Active development, P34 and P35): `version_set_raytracing_code` takes no lock and does not wait for
  running compiles; a second `initialize` sets up the cache only with a user folder, and `_initialize_cache` returns
  without a user folder, so a cache in the resource folder alone is never read; a failed `_initialize_cache` folder
  stops the loop over the groups; a group that fails frees every group's variants while other groups may still be
  compiling; `compile_stages` names only compute, vertex and fragment ("Compute " with its trailing space). Two are
  avoided without changing what Godot does: `version_free` reads the freed version's mutex (Runic reads it first), and
  the flag a failed cached variant clears is written from several tasks (an atomic here). Godot's build reads the line
  after an `#include` without cutting its comment or looking for a section header in it (P35).
- **Runic's difference, for a reason:** the stages carry `#line` directives where their lines jump (an include, a
  marker), so glslang's errors name the file and line they come from (REN-2's Done when); Godot's build writes none
  and relies on the numbered code `compile_stages` prints, which Runic prints too (D83).
- **The scene shader** (`SceneShaderForwardClustered`) makes its ShaderRD from the scene template and creates a version
  per material (`version_create`, `version_set_code`, `version_get_shader`), as Godot's does; a material's shader data
  frees its version.
- **Tests:** `ShaderTemplate.*` (13: the sections, comments and includes as Godot's build reads them, the class name,
  the version defines, ray tracing sections, a built-in include put in where the stage is cut), `ShaderRd.*` (8, on
  the GPU: variants that run, a group compiled into its placeholders when enabled, a disabled variant, code that does
  not compile, the native source code, the cache file's format, a version saved to the cache and loaded from it, the
  variants on a four-thread pool), `MaterialShader.*` (6, the draw through a ShaderRD version, a preprocessor error
  reported at its directive).

Part 3, the editor's side of the language (Godot's `TOOLS_ENABLED` code):

- **The preprocessor's two entry points:** Godot 4.8 splits `preprocess` in two, and so does Runic:
  `Preprocess(code, filename, result, includes)`, the runtime's (Godot's `Shader::set_code` calls it; on an error the
  result is left as it was), and `PreprocessForEditor` (the error with its include positions, the regions the
  conditions disable, the completion at the cursor: directives, pragmas, `defined` and the defines in a condition,
  include paths through a function the caller gives). `PrepareState` is Godot's `_prepare_state` (the built-in
  `CURRENT_RENDERER` defines), `CreateDefine` its `create_define`.
- **The parser's code completion:** `ShaderLanguage::Complete` is Godot's `complete` whole: the keywords of the
  cursor's context, then the shader types, the render and stencil modes not yet set, the entry points not yet
  written, a struct's members, what an identifier can name (block variables above the cursor, arguments, built-ins of
  the function, constants, varyings, uniforms, functions, stage functions, built-in functions not restricted there),
  the call hint of the call the cursor is in (overloads one per line, the argument at the cursor marked), a vector's
  components with their axis colors, and a uniform's hints. Godot's `get_warnings_ptr` is `GetWarnings` (the list
  rather than its first element). The completion types are Godot's `EditorLanguage` (`EditorLanguage.hpp`).
- **Development builds (D84):** Godot compiles this code in editor builds (`TOOLS_ENABLED`); Runic compiles it with
  `RUNIC_DEVELOPMENT_BUILD` (Core's flag: the RunicEditor and the development programs are development builds), so a
  shipping build carries none of it.
- **Runic types (D86):** the cursor is the byte 0xFF (Godot's U+FFFF; UTF-8 text never holds that byte), and the call
  hint marks its argument with the same byte. The parser's maps are unordered here, so the options of an identifier
  come sorted by name (Godot's come in the order they were found; its editor sorts them). An option's
  `default_value` (a Variant that only GDScript fills) is not kept, and the include completion is a `std::function`.
- **A material's preprocessor error (D85):** the material path does what `Shader::set_code` does (Phase A's
  `TranslateMaterialShader` did; since part 5 of step 5 the facade's `CreateMaterialShader` does): when the
  preprocessor fails, the code goes on as written and the parser reports the first directive ("Tokenizer: Unknown
  character #35: '#'") at its line. Phase A gave the preprocessor's message; the editor's preprocessing gives it.
- **Godot's bugs stay (P38):** `create_define` is never called; `preprocess_for_editor` adds the defines to the
  completion options without checking that the caller asked for options (only code with the editor's cursor sets the
  flag that does it).
- **Phase A's slip, fixed (P39):** Godot's `String::size()` counts the null that ends a text, and the preprocessor reads
  up to it: the null ends a directive on the last line as a line feed does. Phase A read the size as the length, so
  `#define X 1` on a file's last line without a line feed defined X as nothing, and `#define X ##` there was accepted.
  `SizeWithTerminator` (`ShaderStrings`) stands for Godot's `size()` where the preprocessor reads it.
- **Tests:** Godot's nine preprocessor tests (`tests/servers/rendering/test_shader_preprocessor.cpp`, each under its
  name: `SimpleDefines`, `AvoidMergingAdjacentTokens`, `ComplexDefines`, `Concatenation`, `NestedConcatenation`,
  `ConcatenationSortingNetwork`, `JoinsLineContinuations`, `UndefinedBehavior`, `InvalidConcatenations`); the runtime
  entry (`AnErrorLeavesTheResultAsItWas`, `ListsTheFilesItIncluded`, `ADirectiveOnTheLastLineKeepsItsBody`); the
  editor's (`ReportsAnErrorWithItsLine`, `GivesTheEditorTheRegionsAConditionDisables`, `CompletesADirective`,
  `CompletesAConditionWithTheDefines`, `CompletesAPragmaAndAnIncludePath`); `ShaderLanguageCompletion.*` (10: shader
  types, render modes, entry points, identifiers, struct members, vector components, a user function's and a
  built-in's call hint, uniform hints, context keywords).

## The storage (REN-6 checkpoint 1, step 5)

Godot's storage replaces Phase A's in seven parts (provisional, D90), each read whole, built, checked and committed on
its own. The large files are shared with later checkpoints (RunicDocs › Godot port map): a function that calls a later
checkpoint's module comes with that checkpoint (copy effects: 5; lights and the area light atlas: 3; fog and GI: 4;
decals, particles, skeletons and texture streaming: 6; the canvas: REN-7), and this section names each one.

1. The foundations: Godot's RenderingServer enums, the dependency tracker, the framebuffer and pipeline caches, the
   forward ids.
2. Godot's `Image` where the runtime reaches it (the texture storage reads, converts and decompresses images).
3. `texture_storage`: textures, with its base.
4. `texture_storage`: render targets.
5. `material_storage` with its base: shaders, materials, samplers, the global and instance shader uniforms
   (`instance_uniforms`), the shading language's Variant helpers on Runic's typed shader value, `variant_converters`.
6. `mesh_storage` with its base (the multimesh interpolation) and `rendering_server.cpp`'s surface packing; the
   storage's `utilities`.
7. `render_scene_buffers_rd`, `render_scene_data_rd`, `render_buffer_custom_data_rd` and their bases
   (`render_data_rd` and its base go to step 6, D118).

Part 1, the foundations:

- **Godot's RenderingServer enums, whole** (`Public/RenderingServerEnums.hpp`, D87): public, as the device's enums are,
  since the public API takes Godot's settings as the port reaches them; Godot's `RSE` macro is a namespace alias.
  Godot's deprecated `Features` enum ("never actually used", kept for script compatibility) stays out.
- **Godot's storage utilities, whole** (`Storage/RendererUtilities`): `Dependency` and `DependencyTracker` (an instance
  hears of a change or a deletion of what it depends on, and keeps only what it named in its last update) and the
  `RendererUtilities` interface. Godot's storage bases stay interfaces the RD classes implement (D88); a base's methods
  for a later checkpoint come with it. Godot's `TIMESTAMP_BEGIN` and `RENDER_TIMESTAMP` take the utilities (no
  globals). Godot's `HashMap` and `HashSet` iterate in insertion order and the standard containers do not: only the
  order in which trackers hear of a change differs.
- **The framebuffer and pipeline caches, whole** (`Storage/FramebufferCacheRd`, `Storage/PipelineCacheRd`): Godot's
  singletons become objects the renderer context holds (D89, RunicDocs: the RSG globals become the renderer context);
  a framebuffer cache entry names its cache, as the uniform set cache's do, and `PipelineCacheRd::Setup` takes the
  device. Godot's `DEBUG_ENABLED` check of an unused variant runs in every build (D27).
- **The forward ids** (`Storage/ForwardIdStorage.hpp`): Godot's base, which gives none; the clustered renderer's comes
  with it (checkpoint 3).
- **Godot's bugs stay (P40):** the framebuffer cache's pass hash and comparison skip the input attachments, so two
  multipass framebuffers that differ only there share one; `PipelineCacheRD::update_shader` calls `setup` without the
  base specialization constants, which drops them.
- **Tests:** `StorageDependencies.*` (4: a change reaches every tracker; an update keeps only what it named; a
  deletion reaches the trackers and forgets them; a destroyed tracker leaves its dependencies),
  `FramebufferCacheRd.GivesOneFramebufferPerSetOfTextures` and `PipelineCacheRd.GivesOnePipelinePerVersion` (on a GPU
  with the validation layer).

Part 2, Godot's `Image` where the runtime reaches it:

- **Godot's Image moves to Core** (D91), where Godot keeps it, from the Importer, which the Renderer may not link
  (Core's `ARCHITECTURE.md` lists what came and what part 2 added: decompression, `fill`, `convert_ra_rgba8_to_rg`, the
  3D validation, the static mipmap offsets).
- **Godot's codec hooks are a table** (`Core::ImageCodecs`, D93): Godot's modules set Image's static function pointers
  at startup; here the caller passes the table (RunicDocs: no globals). The Importer's `ImageCompressors()` gives the
  compressors (Godot sets them in editor builds), this module's `Detail::ImageDecompressors()` the decompressors (Godot
  sets them in every build), which the texture storage hands to `Image::Decompress` (part 3).
- **Godot's decompressors, whole** (`Source/ImageCodecs/`, D92): `ImageDecompressBcdec.cpp` (modules/bcdec: DXT1,
  DXT3, DXT5 and RA_AS_RG to RGBA8, RGTC to R8 and RG8, BC6H to RGBH, BC7 to RGBA8), `ImageDecompressEtcpak.cpp`
  (modules/etcpak's `_decompress_etc`: ETC1, ETC2 and EAC to RGBA8, with Godot's block decoders), and
  `ImageDecompressAstcenc.cpp` (modules/astcenc's `_decompress_astc`: LDR to RGBA8, HDR to RGBAH). A level that is not
  whole blocks decodes through a block-sized buffer (Godot's "safe" path); the RA_AS_RG formats swizzle after. Godot's
  `print_verbose` timings log at the debug level; Godot's `ERR_BREAK_MSG` joins the error checks.
- **Tests:** `ImageDecompress.*` (9: whole levels and mipmaps; a level that is not whole blocks keeps each block in
  place; RGTC; DXT5's RA as RG; BC7 and BC6H; ETC1 and ETC2 with Godot's decoders; EAC; ASTC void-extent blocks, LDR,
  8x8 over 6x6 and HDR; an uncompressed image has no decompressor), from blocks made by hand.

Part 3, `texture_storage`: textures, with its base:

- **Godot's base** (`Storage/RendererTextureStorage.hpp`, D88): Godot's `RendererTextureStorage` interface, which
  `TextureStorage` implements, with `TextureInfo` from `rendering_server_types.h`. Its file and the texture storage's
  are shared with later parts (D97): the render targets come with part 4, the canvas texture info, the texture blit shader and the drawable textures' blit and
  default material with the material storage (part 5), the drawable textures' mipmaps with the copy effects
  (checkpoint 5), the area light atlas's update with the lights (checkpoint 3), the decals, their atlas's update and
  their data with checkpoint 6. Each place names what comes later.
- **Godot's texture storage** (`Storage/TextureStorage`): every default texture in Godot's order (the 2D ones, the
  depth texture, the multimesh buffer, the unsigned one, the cubemaps and cubemap arrays, 3D, the 2D arrays, the decal
  and area light atlases' first textures, VRS) and Godot's placeholders (its magenta and black checkerboard; the 3D one
  alternates it with its quarter turn); canvas textures; 2D, layered (arrays, cubemaps, cubemap arrays) and 3D
  textures from images and back, their updates, proxies, drawable textures, `texture_replace` and
  `texture_replace_compatible`, the size override, path and callbacks, the debug usage, textures over the device's own
  (`texture_rd_initialize`) and over a native image, the streaming state's attach; Godot's two format tables whole
  (`_validate_texture_format`, which converts what the device cannot sample and decompresses what it cannot read, and
  `_texture_format_from_rd`); the atlases' texture lists.
- **Runic's differences, each for a reason:** Godot's `Ref<Image>` is a `Core::Image` value and a null one an empty
  image; `_validate_texture_format` returns the image or the converted copy, which the caller holds (D96). Godot's
  singleton is a storage built over the device, which the scene renderer holds (D99, no globals); Godot's
  `Engine::is_editor_hint()` is the storage's editor hint (`SetEditorHint`), its `TOOLS_ENABLED` code is in
  development builds (D84), and `texture_rd_get_default` is const (the scene shaders read it). The decompressors are
  this module's `Detail::ImageDecompressors()` (D93). The facade's `CreateTexture2D` also takes a `Core::Image` (the
  `ImageData` form makes an RGBA8 one), and it and the debug layer's font make their texture as Godot's
  RenderingServer does (allocate, then initialize, D99). Phase A named its default textures for the GPU debugger;
  Godot names none, nor does the port now.
- **Godot's half floats move into Core** (D98, Core's `HalfFloat.hpp`), with `rotate_90` for the 3D placeholder: the
  texture storage writes `make_half_float` (the depth texture's 1.0, the RGB10A2 expansion), and Core's Image now uses
  Godot's too, which truncate where Core's own rounded.
- **Godot's bugs stay (P43):** `texture_create_from_native_handle` maps RGBAF to the three-channel R32G32B32 SFLOAT,
  and nothing frees the device texture it wraps the native image in (the device reports it as it ends); over an image
  whose format has an sRGB view, that view hands Vulkan an image view usage of 0, which the validation layer reports
  (Godot's Vulkan driver leaves the usage of an image it did not make at 0; D100); `texture_debug_usage` leaves each
  `TextureInfo`'s texture unset; `texture_3d_initialize` leaves the texture's layer count unset.
- **Tests:** `TextureStorage.*` (12, on a GPU with the validation layer: the default textures' formats and shapes; 2D
  textures of every uncompressed format and back, their sRGB view, mipmaps, updates and an empty image refused;
  layered textures, cubemaps and their counts; 3D textures with and without mipmaps, converted and refused; proxies;
  `texture_replace` and `texture_replace_compatible`; the placeholders; drawable textures and Godot's limits; textures
  over the device's own and over a native image; the debug usage, size override and the atlases' lists; canvas
  textures' callbacks; the editor's kept image in development builds). Godot makes its default textures to be sampled
  and updated, not read back, so their colours are checked by the scene renderer's reference scenes.

Part 4, `texture_storage`: render targets:

- **Godot's render targets, whole** (`Storage/TextureStorage`, its base's render target interface in
  `Storage/RendererTextureStorage.hpp`): Godot's `RenderTarget` and its framebuffer, `_clear_render_target`,
  `_update_render_target` (the color in Godot's format and usage with its sRGB view possible, the multisampled color
  and the resolve, the array of views, the texture of the storage that shows it, its proxies), the back buffer and its
  mipmaps, every setting (size and views, transparency, HDR, debanding, MSAA and its resolve, clear requests, the
  overrides and their per-layer slices, the render region, subsampling, VRS, the 2D uniform sets, direct to screen
  and the position, which this renderer ignores as Godot's does), the SDF's rect, flags and dummy texture, the static
  color format, usage and nearest MSAA. Godot's `free()` frees render targets, and its texture of a render target is
  the render target's to free.
- **What comes later, named in place (D90, D101):** the SDF's allocation, framebuffer and processing run the canvas's
  SDF shader (`canvas_sdf.glsl`, REN-7), and the back buffer's copy, clear and mipmaps run the copy effects
  (checkpoint 5). Godot's `render_target_get_back_buffer_uniform_set` is declared and defined nowhere, so it is not
  here.
- **RenderSceneBuffersRD's MSAA helpers come forward** (`Storage/RenderSceneBuffersRd`, D102): `msaa_to_samples`,
  `samples_to_msaa` and `get_nearest_supported_msaa`, which the render targets call; the rest of the file comes with
  part 7. Godot's `print_verbose` logs at the debug level.
- **The framebuffer cache is the storage's** (D103): Godot's `RenderTarget::get_framebuffer` reads the cache's
  singleton; the storage is built over the device and the cache, which the scene renderer holds (before the storage,
  so it goes after the render targets whose framebuffers it holds).
- **Phase A's render targets give way** (P48): the scene renderer makes Godot's render target and sizes it for one view
  (as Godot's viewports do), the forward renderer keys its render buffers by the render target and makes them again
  when its size changes (as Godot configures its render buffers again), and the tonemapper writes the render target's
  framebuffer. The color is the same RGBA8, now with Godot's usage (storage, no update) and its sRGB view possible.
- **The scene renderer frees what its users leave** (D104, P47): the textures and render targets a user made and did
  not free go with the renderer, after the materials and passes that use them, before the storage (Phase A's did so;
  part 3's textures had stopped).
- **Color::srgb_to_linear in Godot's arithmetic** (`Scene/SceneMath.hpp`): the offset's sum and scale in double, as
  Godot writes them; the clear request of an HDR render target converts its color so, its alpha kept.
- **Godot's bugs stay (P46):** a new render target's view count is left unset until its size is set;
  `_clear_render_target` keeps the velocity depth override, which the other overrides lose; `render_target_free` does
  not check its render target.
- **Tests:** `TextureStorage.RenderTarget*` (7, on a GPU with the validation layer: the color's format, usage and
  views, the texture that shows it, transparency and HDR; clear requests in RGBA8 and HDR, read back; the nearest MSAA,
  the multisampled color, its clear and resolve; the overrides and their slices; the back buffer; Godot's settings, the
  SDF's rect and dummy texture; the texture's proxies through a resize).

Part 5, `material_storage`: shaders, materials, samplers and the shader uniforms:

- **Godot's material storage, whole** (`Storage/MaterialStorage`, its base `Storage/RendererMaterialStorage.hpp`): the
  default samplers (every filter and repeat with Godot's mipmap bias and anisotropy) and a viewport's own set; the
  global shader uniforms (add, remove, list, set, override, get, type, the project's list, `global_shader_parameters_load_settings`)
  and their buffer of 16-byte slots, updated by Godot's dirty regions, with an instance's slots in it; shaders (code,
  path hint, the embedded set, the parameter list and defaults, the default textures of a uniform, the native source
  code) and materials (shader, parameters, next pass, render priority, `is_animated`, `casts_shadows`, the cull mode,
  `material_update_dependency`) with the queue of their updates; the shader and material data bases with Godot's
  std140 filling (`_fill_std140_variant_ubo_value`, `_fill_std140_ubo_value`, `_fill_std140_ubo_empty`), the texture
  uniforms' defaults and `update_parameters_uniform_set`; the texture blit's shader and material data. What a later
  checkpoint brings is named in place (texture streaming's feedback: checkpoint 6).
- **Godot's instance uniforms, whole** (`Storage/InstanceUniforms`): an instance's uniforms from its materials, their
  slots in the global buffer, their values, defaults and property list (Godot's `RendererMaterialStorage` passed per
  call, D109).
- **Godot's Variant as a typed shader value** (D105, `Public/ShaderValue.hpp`, `Shaders/ShaderValue.cpp`): Godot's
  whole type list, with the constructors, conversions and comparison the storage and the shading language read;
  RunicDocs' "typed shader value for uniforms". It replaces Phase A's `std::variant`. The shading language's Variant
  helpers (`constant_value_to_variant`, `get_default_datatype_value`, `uniform_to_property_info`) and
  `variant_converters` (`Storage/VariantConverters.hpp`) take it; `PropertyInfo` (D108, `Shaders/PropertyInfo.hpp`)
  describes a parameter; Godot's `Color` (D106, `Public/Color.hpp`) is the Renderer's type where a value tells a color
  from a vector (the device's clear colors and the texture storage keep `Math::Vec4`); Godot's `Vector4i` is Math's
  `IVec4` (D107, a change outside the module, recorded as such); `SelfList` (`Storage/SelfList.hpp`).
- **No singletons** (D109): the storage is an object the scene renderer holds, built over the device and the texture
  storage with Godot's project settings as values (D58: the global buffer's size, the nearest-mipmap setting, the
  project's global uniforms); the request functions are `std::function`s the scene shader and the texture storage
  register; a material's data knows its storage as it knows its `self`; Godot's `Engine::is_editor_hint()` is
  `SetEditorHint` (D99); Godot's mutex is a recursive mutex.
- **The global uniforms' type in the compiler** (D110): Godot's `_get_global_shader_uniform_type` reads the storage the
  compiler is given (`ShaderCompiler::SetMaterialStorage`), and only with the editor hint, as Godot's; the compiler
  prints Godot's compile error (each file's code with the error's line marked) and keeps the diagnostic for the
  facade. `RenderingServer::global_shader_uniform_type_get_shader_datatype` is the storage's.
- **The texture blit comes forward from step 6** (D111): `tex_blit.glsl` and `samplers_inc.glsl`
  (`Shaders/Scene/`), the texture storage's blit shader with its compiler, default shader and default material, a
  drawable texture's blit (`texture_drawable_blit_rect`) and default material, and `canvas_texture_get_info`, which
  the material storage's texture uniforms read. The blit's time comes from a total-time source the compositor gives
  (step 6; 0 until then); the uniform set cache is the one registered with the device (the scene renderer makes it,
  as Godot's compositor does); the decal atlas's mark is named for checkpoint 6 and the drawable mipmaps for
  checkpoint 5. `SceneShaderSources` (Runic's) loads an embedded scene source for both shaders.
- **The scene path on the storage** (D112): the scene shader's shader and material data derive from the storage's
  (Godot's `set_code` with the compiler under its mutex, `is_animated`, `casts_shadows`, the native code,
  `update_parameters` through `update_parameters_uniform_set`), registered for spatial shaders; its default and
  overdraw shaders and materials are the storage's. The facade's `CreateMaterialShader` is Godot's `Shader` resource:
  it preprocesses, refuses a `shader_type` other than spatial at line 1, and gives the code to a storage shader;
  `SetMaterialParameter` takes a value of the uniform's property type (a `source_color` uniform takes a `Color`, a
  sampler a texture; RunicClient's colors moved with it). `Render` updates the global uniforms and the queued
  materials before culling, the two steps of Godot's `update_dirty_resources` this part has (part 6 brings it whole).
  A user's materials are freed before their shaders and before the scene shader; the texture blit's shader is freed
  first, as Godot's `finalize` does. Phase A's `MaterialShader` is gone; its tests translate through the compiler.
- **Godot's bugs stay:** a `bvec` default's flags are read from its scalars as integers whose bytes the parser leaves
  unset; they are read as booleans here (P49). `constant_value_to_variant` transposes `mat2` and `mat3` defaults (P50).
  The roughness texture's detection condition holds for every hint (P51). With a global buffer whose size is not a
  multiple of the region's 1024 slots, the last region's update runs past the buffer and the device refuses it (P52).
  `material_casts_shadows` returns true for a shader that casts no shadows and has no next pass (P53).
- **A Godot bug fixed** (P54): when a slice of a texture took its parent's previous-frame stages, the parent kept the
  access it recorded in that frame, and a later barrier of the whole texture named that access without its stages (a
  drawable texture blitted, read back, blitted and read back again: the validation layer reports it). The parent's
  access is cleared there, so such a barrier takes Godot's own failsafe for an unknown access across slices
  (`Device/RenderGraph.cpp`, `Runic (REN-6)`).
- **Tests:** `MaterialStorage.*` (7, on a GPU with the validation layer: the global uniforms in their buffer, with
  overrides and freed slots; the default samplers and a viewport's; a texture blit shader's parameters, defaults and
  material, freed under its material; a drawable texture's blit with the default material, a rect, a modulate and a
  material of its own; a shader reading a global uniform before and after it changes; the canvas texture info; an
  instance's uniforms and their slots), `SceneRenderer.*` (3 more: a shader of another type fails at line 1, a
  preprocessor error names its directive, a material outlives its shader),
  `DeviceResources.ASliceDrawnAfterAReadbackKeepsItsBarriersValid` (P54); `MaterialShader.*` translate through the
  compiler; the first lit scene still matches Godot 4.8's image.

Part 6, `mesh_storage` with its base, the surface packing and the utilities:

- **Godot's mesh storage, whole** (`Storage/MeshStorage`, its base `Storage/RendererMeshStorage`): meshes (a surface
  from Godot's `SurfaceData`: its vertex, attribute, skin and index buffers, Godot's padding for a normal without a
  tangent and its trim on the way back, the storage-buffer surfaces, a version of the vertex array per shader input
  mask and per motion vectors, LODs with their index arrays and Godot's choice by edge length, bone bounds, blend
  shapes in their buffer and mode, materials and their cache, custom bounds, the path, shadow meshes and their owners,
  region updates, the debug usage) and multimeshes (the 3D and 2D transforms, colors and custom data, the CPU cache
  with Godot's dirty regions of 512 instances and the whole upload past 32 of them, motion vectors in a buffer of two
  halves, the indirect draw commands, visible instances, custom bounds, the 3D and 2D uniform sets). The base keeps
  `storage/mesh_storage.cpp`'s multimesh physics interpolation (the previous and current ticks, fast and high quality,
  the tick and frame updates, Godot's warnings). What checkpoint 6 brings is named in place: the skeletons, the mesh
  instances (blend shapes and skinning run on them), the skeleton shader and the skeleton's part of a mesh's bounds.
- **The RenderingServer's surface packing** (`Storage/SurfaceArrays`, D113): `mesh_create_surface_data_from_arrays`,
  `_surface_set_data`, `mesh_surface_make_offsets_from_format`, `_get_array_from_surface`,
  `mesh_create_arrays_from_surface_data`, `mesh_add_surface_from_arrays`, `mesh_surface_get_arrays`,
  `mesh_surface_get_blend_shape_arrays`, `mesh_surface_get_lods` and `fix_surface_compatibility` with the surface
  upgrade, whole. Godot's `Array` of Variants is `SurfaceArrays`, an array of `SurfaceArray`, a variant of the typed
  vectors Godot's arrays hold; an element of another type converts as Godot's Variant converts it (through the shader
  value). Godot's `Dictionary` of LODs is `SurfaceLods`.
- **Godot's transform interpolator, whole** (`Scene/TransformInterpolator`, D114), which the multimesh interpolation
  calls; it sits with `Scene/SceneMath.hpp`, which gains the pieces of Godot's core math the Renderer alone calls
  (octahedral decoding, a basis's axis and angle, `Transform3D::xform(AABB)`, `lerp`).
- **Godot's RD utilities, whole** (`Storage/Utilities`): what a RID is (`get_base_type`), `free` in Godot's order, the
  dependencies an instance takes (a multimesh's mesh too), the visibility notifiers, `update_dirty_resources` (the
  global uniforms, the queued materials, the dirty multimeshes), the timestamps (through the device), the memory info,
  the video adapter, the texture compression features and the limits. The storages of later checkpoints (lights,
  reflection probes, decals, particles, fog, GI, light maps) are named in place in each of them. Godot's
  `Callable::call_deferred` of a notifier goes through a sink the program sets (its main thread queue, D116), and runs
  at once without one.
- **The engine's state as sources** (D115): Godot's frame counter (`RendererCompositorRD::frame`, which starts at 1),
  the viewports' and compositor effects' motion vector counts, `Engine::is_in_physics_frame` and the physics
  interpolation fraction are functions the program sets; the compositor, the viewports and the main loop come later,
  and until then the frame is 1 and nothing uses motion vectors.
- **The scene path on the storage:** the forward renderer draws a surface through the mesh storage
  (`mesh_surface_get_vertex_arrays_and_format` with the shader version's input mask, Godot's `get_vertex_input_mask`
  cached per version, the pipeline keyed by the surface's vertex format and primitive, `mesh_surface_get_index_array`)
  and counts its render info with Godot's `_indices_to_primitives`; culling reads a mesh's bounds and surfaces from the
  storage; the facade's `CreateMesh` packs its arrays with the surface packing; the debug layer's streams are surfaces
  packed as Godot's `ImmediateMesh::surface_end` packs one, updated by region while their vertex count holds and made
  again when it changes; `Render` runs the utilities' `update_dirty_resources`. Phase A's mesh storage and its
  `VertexStreams` are gone.
- **Godot's bugs stay:** `_test_basis` takes its needed-normalize flag by value, so a scaled first basis gives slerp
  where the reverse gives scaled slerp (P58).
- **Godot bugs fixed** (each marked in place): the high quality's 3D swizzle ran for a 2D multimesh too, reading and
  writing past an instance's eight floats (past the buffer for the last one); a 2D multimesh lerps (P57). A shadow
  mesh kept its owners after resetting their shadow mesh, so an owner freed later was written through on the shadow
  mesh's next change, and one that took another shadow mesh lost it then; the owners are dropped with the reset
  (P59). The uvs' preprocessing read a converted array after freeing it; the converted arrays live as long as their
  pointers (P60). `mesh_add_surface` leaked a surface it refused; the surface is freed (P61).
- **Tests:** `SurfaceArrays.*` (3: compressed attributes back within their precision, Vector3 uvs, bones, weights and a
  custom format), `MeshStorage.*` (6, on a GPU with the validation layer: Godot's packing and back; the padding of a
  normal without a tangent; a vertex array per input mask and per motion vectors; 16- and 32-bit indices; materials,
  bounds, removal, the path and the dependencies; shadow meshes, blend shapes and LODs), `MultiMesh.*` (7: Godot's 3D
  and 2D layout and bounds; colors, custom data, a whole buffer and visible instances; the indirect draw command;
  motion vectors through the frames; dirty regions that leave the rest of the buffer; the physics interpolation at both
  qualities; a 2D multimesh at high quality, P57), `TransformInterpolator.FindsTheMethodAndInterpolates` (P58 among
  them), `Utilities.*` (4: base types, dependencies and frees; visibility notifiers at once and through the sink; the
  device's features, memory and limits; timestamps); the scene renderer's tests and the first lit scene unchanged.

Part 7, the render scene buffers and data:

- **Godot's render scene buffers, whole** (`Storage/RenderSceneBuffersRd`, its bases `Storage/RenderSceneBuffers` and
  `Storage/RenderBufferCustomDataRd`): the configuration a viewport sets (render target, internal and target sizes,
  views, 3D scaling, MSAA, screen-space antialiasing, FSR sharpness, mipmap bias, anisotropy, TAA, debanding);
  `configure` makes the internal color in the preferred format (sampled, a color and input attachment, storage where
  the renderer can use it, a copy target when MSAA resolves into it), the depth (D32 with stencil for Forward+, or D24
  with stencil where the device does not take it, the other way round for the mobile renderer; with MSAA, R32 resolved
  by a shader for Forward+ or where the device cannot resolve depth), the multisampled color and depth (discardable), and the samplers with the antialiasing's mipmap bias (TAA and temporal upscalers take 0.5,
  FXAA 0.25); named textures by context and name, made from a format or as views of another, with their slices and
  slice views made once and the sizes of their mipmaps; `clear_context`; the blur textures (storage, or color
  attachments with Godot's four weight buffers); the effects' custom data, freed when the buffers are cleaned and
  configured once the textures are made, in the order it was set; the upscaled, velocity and override textures (the
  render target's come first); the reflection probes' configuration; Godot's usage-bit, format and MSAA helpers. The
  VRS texture and `set_vrs` come with VRS (checkpoint 5), named in place.
- **Godot's render scene data** (`Storage/RenderSceneDataRd`, its base `Storage/RenderSceneData`): the camera, its
  views and the frame's state the scene renderer fills; the projection with Godot's depth correction and TAA jitter
  (`Scene/SceneMath.hpp` gains `add_jitter_offset`); the scene data uniform buffer's layout (Godot's `UBO`, 2864
  bytes, this frame's and the previous one's). `update_ubo` comes with the scene renderer in step 6 (D117): it reads the
  scene renderer (the shadow kernels, the roughness limiter), the environment and the sky (checkpoint 4), the light
  storage (checkpoint 3) and the camera attributes (checkpoint 5). `render_data_rd` and its base go to step 6 as well
  (D118): their fields are the scene renderer's and the cull's types.
- **The forward renderer's buffers are Godot's** (D119): a render target's buffers are a `RenderSceneBuffersRD` made as
  `render_buffers_create` makes them (storage, Godot's 512 cluster elements, RGBA16F) and configured as a viewport
  configures its own (one view, no scaling, MSAA or antialiasing, Godot's FSR sharpness, 4x anisotropy), again when
  the target is resized; the scene's color and depth are their internal color and depth, so the depth is D32 with
  stencil, or D24 with stencil, where Phase A had D32. `set_vrs` and `setup_render_buffer_data`'s custom data come with
  VRS (checkpoint 5), this renderer (step 6) and GI (checkpoint 4), named in place.
- **Godot bug fixed** (marked in place): `create_texture_view` sized the texture it views again instead of the view, so
  a view's slice size read an empty list, where Godot's bounds check fails (P64).
- **Godot's bug stays:** `cleanup` and `clear_context` free a viewed texture first, which frees its views, and then the
  view again, which the device reports as an invalid ID; only extensions make views (P65).
- **Not taken:** the script bindings (`_bind_methods`, the `_create_texture_from_format`, `_create_texture_view`,
  `_get_texture_format` and `_get_texture_slice_view` wrappers, `render_scene_buffers_rd.compat.inc`), MetalFX (Metal
  only), the `REAL_T_IS_DOUBLE` fields.
- **Tests:** `RenderSceneBuffers.*` (9, on a GPU with the validation layer: Godot's color and depth for a render target,
  made again at another size; the MSAA textures and the resolved ones, velocity with MSAA; the samplers' mipmap bias
  per antialiasing and the setters that keep the textures; named textures, slices, slice views and contexts; a view's
  sizes and its freeing, P64 and P65; blur textures and weight buffers; the custom data's order; the render target's
  overrides, velocity and the upscaled texture; Godot's usage bits and formats), `RenderSceneData.*` (2: the
  projection with the depth correction and jitter, the views and their bounds; the uniform buffer's size); the scene
  renderer's tests and the first lit scene unchanged.

## The scene renderer (REN-6 checkpoint 1, step 6)

Step 6 ports Godot's clustered forward scene renderer whole, in six parts from the bottom up, as step 5 did (D120,
D125): the scene shader; the scene renderer's interface and data; the forward renderer's instances, pipelines and
lists; the frame; the compositor and the viewport; the material resources.

Part 1, the scene shader and its pipelines:

- **Godot's scene shader, whole** (`Scene/SceneShaderForwardClustered`, from `scene_shader_forward_clustered.h` and
  `.cpp`): the 50 variants in Godot's four groups (the base group's depth passes, color passes and their ubershaders
  compiled at start; the advanced, multiview and advanced multiview groups when a feature enables them); the
  specialization constants packed where the shaders unpack them, and the ubershader's push constant; the shader data's
  `set_code` with every render mode, stencil mode and usage flag, the compiler under the scene shader's mutex; the
  pipeline key and its hash (Godot's: the whole 64-bit vertex format, the framebuffer format's low 32 bits);
  `_create_pipeline` with Godot's blend, depth, stencil, multisample and rasterization states per pass, the point size
  emulation and the specialization constants; the vertex input mask of each version, cached; the default, overdraw and
  debug shadow splits shaders and materials; the default transforms buffer and its set, the material feedback buffer,
  the shadow sampler the base set binds (linear, compared GREATER); the shader list that `set_default_specialization`
  clears; the pipeline compilations per source.
- **Godot's pipeline hash map** (`Shaders/PipelineHashMapRd.hpp`, from `pipeline_hash_map_rd.h`, brought forward from
  checkpoint 7 with the shader that holds its pipelines in one, D121): a shader's pipelines by the hash of their key,
  each compiled once, as a job on the device's worker pool (on the calling thread without one) or waited for; Godot's
  task priorities are dropped (Core's pool has none), and a finished task is waited for before it is freed (P68).
- **The forward renderer's side of it** (`Scene/RenderForwardClustered`, whole in parts 3 and 4): Godot's uniform set
  numbers (the scene shader is its friend, as in Godot); the scene shader's defines, as Godot's constructor writes them,
  with the project settings at their defaults (`USE_DOUBLE_PRECISION` is not written: Runic's math is single precision);
  `_update_shader_quality_settings`' default specialization (decals and projectors with mipmaps, the shadow sample
  counts, bicubic lightmaps, fog without the legacy blending); `_render_list_template`'s pipeline choice (the version,
  the transparent color pass flag, the cull mode of the element's cull variant, the primitive, the vertex format the
  shader's input mask asks for, the framebuffer format, the default specialization), the specialized pipeline waited
  for, where Godot draws with the ubershader until it is ready (part 3, with the per-element specialization bits). A
  pass's instances are in Godot's `SceneState::instance_buffer`, a `MultiUmaBuffer` bound as the dynamic storage buffer
  the scene shader declares, grown as `grow_instance_buffer` grows it (D123): a pass written twice in a frame writes its
  next buffer.
- **Phase A's slips fixed by the rewrite:** the compiler's actions rename `PI`, `TAU` and `E` to their values, as
  Godot's do (P69); the default shader's code is Godot's to the line; the material data has no field Godot lacks; the
  pipelines carry no debug name Godot does not give them.
- **Runic's differences:** Godot's anonymous bit-field structs are named (`bits0`, `bits1`, D38); the project settings
  `init` reads are a `Settings` at Godot's defaults (D58); XR is excluded (desktop only), so XR never enables the
  multiview group.
- **No device has a worker pool yet** (the programs and the tests make theirs without one), so ShaderRD's variants and
  the hash map's pipelines compile on the calling thread, where Godot's compile on its worker thread pool. The base
  group compiles eight variants per material where Phase A compiled two: a scene shader's start takes 3.2 s in a debug
  build where it took 0.8 s, and the Renderer's debug tests 232 s where they took 73 s (an open item in
  `phase-b/README.md`).
- **Tests:** `SceneShader.*` (7: the specialization bits where the shaders unpack them; the pipeline key's hash, which
  every field changes; the defines the renderer gives; on a GPU with the validation layer: the base group, the three
  default materials, buffers and sampler; a material using `PI`, `TAU` and `E`; a shader's pipelines compiled once
  until the default specialization changes; on a four-thread pool, a pipeline compiled in the background, taken into
  the map, and one still compiling when the map is cleared); the scene renderer's tests and the first lit scene
  unchanged.

Part 2, the scene renderer's interface and data (no GPU code):

- **Godot's scene render interface, whole** (`Scene/RendererSceneRender`, from `renderer_scene_render.h` and `.cpp`):
  every call a renderer implements (geometry instances, the pipelines per mesh, SDFGI, skies, the environment's quality
  settings, the soft shadow filters, fog volumes, VoxelGI, `render_scene` and `render_material`, the bakes, freeing,
  the filters, the update); Godot's limits (8 directional lights, 4 cascades, 2 render views); the shadow, SDFGI and
  SDFGI update data `render_scene` takes; the camera data and `set_camera`; and the environment and compositor calls
  Godot's interface implements itself, by forwarding them to the storages it holds. Godot's
  `RenderingServerTypes::RenderInfo` is declared there, in its namespace (Phase A's public `RenderInfo` keeps its
  name).
- **Godot's environment, camera attributes and compositor storages, whole** (`Storage/RendererEnvironmentStorage`,
  `Storage/RendererCameraAttributes`, `Storage/RendererCompositorStorage`, from `storage/environment_storage`,
  `storage/camera_attributes_storage` and `storage/compositor_storage`; brought forward from checkpoint 5, D126): an
  environment's every setting with Godot's defaults, and Godot's fallbacks for a missing one (where they differ from
  the defaults too); the white and the tonemapper's parameters (Reinhard, Filmic, ACES, AgX; the AgX toe and slope in
  double, as Godot's unqualified `pow` computes them); the brightness through the sRGB transfer function; the glow's
  seven levels; the warnings Godot prints when the rendering method lacks an effect, once each and in every build
  (D27), the method being the device's (D58). The camera attributes: the depth of field and its global quality, bokeh
  shape and jitter, the exposure, the auto exposure with its version (Godot's static counter is a member). The
  compositor effects with their callbacks and flags, the count of enabled effects that need motion vectors, and the
  compositors listing their effects by callback type.
- **Godot's geometry instance** (`Scene/RenderGeometryInstance`, from `renderer_geometry_instance.h` and `.cpp`): the
  interface the cull drives and the base every renderer's instance builds on: the transform's mirror, non-uniform
  scale and LOD scale, the fade, the transparency's forced alpha, the setters that mark the instance (and its
  dependencies) dirty, and Godot's data with its dependency tracker.
- **Godot's render data** (`Storage/RenderData.hpp` and `Storage/RenderDataRd.hpp`, from `storage/render_data.h` and
  `render_data_rd.h`): what a compositor effect reads of a frame, and what the RD renderer hands between its passes.
  `render_data.cpp` holds only the script bindings and is not taken.
- **Nothing but the tests uses them yet:** Phase A's cull hands the forward renderer a `CulledScene` (Phase A's
  `RenderData`, renamed for Godot's) until part 4 puts the frame on Godot's `render_scene`; Phase A's frame takes its
  environment from the storage in part 4, when `RenderSceneDataRD::update_ubo` reads it (D117), and the mesh storage's
  count of compositor effects with motion vectors is wired to the compositor storage then. Phase A's
  `kMaxDirectionalLights` and `kMaxRenderViews` now take their values from Godot's interface.
- **Runic's differences:** RIDs and their owners are Core's; `Transform3D` and `Projection` are `Math::Mat4`;
  `PagedArray`, `TypedArray` and `Vector` are `std::vector`; a compositor effect's `Callable` is a `std::function`
  taking the callback type and the render data; images are Core's `Image` (D96); Godot's singletons are the members
  the interface holds (D58). `set_multiview_camera` is XR's and is not taken (XR is excluded: desktop only).
- **Tests:** `EnvironmentStorage.*` (8: the defaults; the setters; the fallbacks of a missing environment; the white
  per tonemapper; the tonemapper's parameters against Godot's formulas computed apart; the brightness; the seven glow
  levels; a setting another method lacks, still stored), `CameraAttributes.*` (3: the exposure; the depth of field;
  the auto exposure's version), `CompositorStorage.*` (2: the count of effects with motion vectors through flags,
  enabling and freeing; a compositor's effects by type and state, the callback, a freed effect leaving it),
  `SceneRenderInterface.*` (2: the forwarding; the camera data), `GeometryInstance.*` (3: the transform; what marks
  the instance dirty; the transparency) and `RenderData.*` (1), none on a GPU.

Part 3, the forward renderer's instances, pipelines, lists and shadow passes (`Scene/RenderForwardClustered`, from
`render_forward_clustered.h` and `.cpp`):

- **Godot's geometry instances:** `geometry_instance_create` for a mesh or a multimesh (particles with checkpoint 6),
  each with the dependency tracker whose callbacks mark it dirty when its mesh, multimesh or a material changes and
  drop it when one is freed; `_geometry_instance_update` builds its surface caches from the override, the surface
  materials, each material's next passes and the overlay, each with Godot's pass flags (depth, opaque, alpha, shadow),
  its sort key (surface, geometry, material and shader ids, priority, cull variant, primitive) and the shared shadow
  material Godot substitutes; the transform keeps the previous one for the frame's motion vectors (a teleport resets
  it); the lightmap capture, the voxel GI pairing and the softshadow pairing are stored for the passes to come. Godot's
  paged allocators hold the instances and their caches.
- **The pipelines compiled ahead:** `_mesh_compile_pipelines_for_surface` compiles every pipeline a surface can need
  (each color pass variant the project's settings allow, the depth and shadow passes, the multiview and advanced
  groups once enabled) on the device's pool or on the calling thread; `mesh_generate_pipelines` waits for them unless
  asked to compile in the background. The global requirements come from the project settings (16-bit shadows, the 3D
  MSAA) and the light storage (`_update_global_pipeline_data_requirements_from_*`), and
  `_update_dirty_geometry_pipelines` compiles again when they change.
- **Godot's render lists:** the opaque, motion, alpha and secondary lists sorted by Godot's `SortArray`
  (`Storage/SortArray.hpp`, from `core/templates/sort_array.h`: an introsort, its comparison checked in every build,
  D27) by key, by depth, and by priority then reverse depth; `_fill_render_list` with the mesh LODs, the depth from the
  near plane or the instance's center, and Godot's render info; `_fill_instance_data` writes each element's instance
  data and the repeat runs that draw equal surfaces as one instanced call; `_render_list_template` picks each
  element's pipeline and draws with the ubershader while the specialized one compiles in the background.
- **`_setup_environment` and `_setup_render_pass_uniform_set`, Godot's:** the bindings whose storages come later take
  Godot's defaults (the light storage's atlases with checkpoint 3, GI and the screen-space effects with checkpoint 4);
  the scene data's `update_ubo` is still Phase A's stand-in (D117), and Godot's slip in it is kept: the previous frame's
  per-view projections are this frame's (P73).
- **The shadow passes:** `_render_shadow_begin`, `_render_shadow_append` (each pass a slice of the secondary list,
  with its scene data and uniform buffer), `_render_shadow_process` and `_render_shadow_end`.
- **Brought forward (D128):** the light storage's static format functions (`Storage/LightStorage`, from
  `storage_rd/light_storage.h` and `.cpp`; the rest is checkpoint 3's) and `RenderBufferDataForwardClustered`'s, which
  the pipeline compilation names framebuffer formats with.
- **Phase A's frame through Godot's lists (D129), until part 4 ports `_render_scene`:** the scene renderer keeps a
  geometry instance per scene instance, set up as Godot's `instance_set_base` sets one up and freed before its mesh;
  the cull hands those instances over; the debug layers draw through pooled geometry instances, the overlay batch's
  priority set on its material. The frame follows Godot's order (the setup, the lists, the requirements, the clear,
  the depth prepass, the shadows cleared once and appended, the lights, the opaque and alpha passes), and its counts
  are Godot's render info: a draw call per repeat run, a shadow caster per instance. Overdraw, unshaded and wireframe
  reach the lists and passes through `set_debug_draw_mode`.
- **Runic's differences (D127):** Godot reaches the renderer through its singleton; each geometry instance holds the
  renderer that made it. The rasterizer's frame number is a source the renderer is given (`kInitialFrameNumber` until
  the compositor gives it, part 5), and the rendering server's redraw request a sink (none until part 5).
- **Tests:** `RenderForwardClustered.*` (5, on a GPU with the validation layer, reaching the private state through
  `RenderForwardClusteredTestAccess`, D130): a surface cache's passes, sort key and materials through an override, a
  next pass, an overlay and a cleared mesh; the opaque repeats, the alpha order and Godot's render info; two shadow
  passes as slices of the secondary list, drawn; the pipeline requirements, the pipelines compiled ahead and the
  renderer's answers; a move against a teleport by the frame number. The scene renderer's, debug layers' and
  presenter's tests and the first lit scene are unchanged (99.997% of the pixels within 8/255).

Part 4, the frame (`Scene/RendererSceneRenderRd`, from `renderer_scene_render_rd.h` and `.cpp`; the rest of
`Scene/RenderForwardClustered`; `Effects/ToneMapper`, from `effects/tone_mapper.h` and `.cpp`):

- **Godot's RD scene renderer** (`RendererSceneRenderRd`): `render_scene` (the render data from the camera data, the
  instances, the environment, the compositor and the shadow and SDFGI work; the render buffers' state: the target,
  its transparency, region and clear request; the scene data with Godot's depth correction, TAA jitter, LOD multiplier
  and threshold and the time; then the renderer's `_render_scene`), `_render_buffers_post_process_and_tonemap` through
  the tonemapper (exposure, white, the tonemapper's parameters, the adjustments, sRGB conversion when the target is not
  HDR, the views), `render_buffers_create` with the renderer's custom data, `init` with the project's settings (the max
  cluster elements, the forward ids, the built-in includes, the depth of field's quality, the roughness limiter, the
  soft shadow filters and their Vogel kernels, the volumetric fog's size and filter, the decal, projector and lightmap
  filters, material debanding, the tonemapper), the environment queries the scene data reads,
  `environment_bake_panorama`, `bake_render_uv2`, `_debug_draw_can_use_effects` and `free`. What reaches the sky, GI,
  the fog, the light storage, the effects (depth of field, auto exposure, glow, FSR, SMAA), the particles and the decals
  is named in place and waits for its checkpoint (D97); the 32 interface calls whose whole body is a later module's go
  from the interface until that module comes (D131).
- **The forward renderer's frame:** `_render_scene` whole in Godot's order (the setup of the render data and the
  buffers, the lists, the requirements, the depth prepass and its resolves, `_pre_opaque_render`'s shadows and lights,
  the opaque, motion, sky and transparent passes, the post-sky compositor effects, the separate specular's merge, the
  MSAA resolves, the copies for SSIL and SSR, the post process and tonemap, the debug draws, the render info), each
  later module's call named in place (the sky's setup and draw, GI and VoxelGI, the SSAO, SSIL, SSR, SSCS and SSS
  effects, the volumetric fog, TAA and FSR2, the debug effects: checkpoints 4 and 5). The render buffers' data
  (`RenderBufferDataForwardClustered`): the specular, normal-roughness and VoxelGI textures, made when a pass asks for
  them, and the color-only, color pass, depth, specular-only and velocity-only framebuffers from the framebuffer cache;
  its cluster builder comes with checkpoint 3, an empty buffer of the builder's size standing for it. The constructor's
  GPU state: the lightmap and capture buffers, the shadow sampler, the best fit normal texture (Godot's compute shader,
  `best_fit_normal.glsl`, baked) and the DFG table, `_update_shader_quality_settings` and the pipeline requirements.
  `_update_render_base_uniform_set` with Godot's LTC tables as textures (D134), freed by `base_uniforms_changed` when
  a quality setting the shaders read changes. `_setup_environment` through `RenderSceneDataRD::update_ubo`, now whole
  (D117). The material, UV2, SDFGI and particle collider passes (`_render_material`, `_render_uv2`, `_render_sdfgi`,
  `_render_particle_collider_heightfield`) and the SDFGI pass's uniform set.
- **Stand-ins until checkpoint 3:** the light storage's directional lights and their shadow atlas. The scene renderer
  hands the cull's directional lights to the forward renderer before each `render_scene`
  (`SetDirectionalLightsStandIn`); `_pre_opaque_render` draws their shadows into the stand-in atlas, as Godot's light
  instances would, and fills the directional light buffer. The light storage's lightmap array version is its initial
  one (0), so the base set is made once. GI's SDFGI and VoxelGI uniform buffers stand in until checkpoint 4.
- **Godot's tonemapper** (`Effects/ToneMapper`, brought forward from checkpoint 5, D132): its push constant, settings
  and `tonemapper()`, which takes its uniform sets from the uniform set cache and draws one triangle with its
  variant's pipeline; the four variants that are not multiview are baked (`tonemap.glsl`), the multiview ones disabled
  as Godot disables them without XR. Phase A's tonemapper, render buffers and frame are gone.
- **The scene renderer on the frame (D135):** `SceneRenderer` holds the camera attributes (Godot's
  `RSG::camera_attributes`), makes the forward renderer with them and the framebuffer cache, and calls `init` once the
  GPU state is made. It keeps each render target's 3D buffers from `render_buffers_create`, configured as Godot's
  viewport configures them and again when the target's size changes, and one environment from its `EnvironmentSpec`
  (a color background, the ambient light's color and energy, the background's reflections, the linear tonemapper with
  the exposure and white). `Render` culls, builds the camera data as `render_camera` does (one view, a Camera3D's 20
  cull layers, no TAA jitter; the previous frame's camera is this frame's until the viewport keeps it, part 5) and
  calls `render_scene` with the mesh LOD threshold `_draw_3d` gives (1 over the width); the mesh storage reads the
  compositor storage's count of the effects that need motion vectors. Those lines carry Godot's header
  (`renderer_viewport.cpp`, `renderer_scene_cull.cpp`) until `RendererViewport` comes (part 5).
- **What a target shows:** as in Godot, the opaque pass clears the alpha to 0 where nothing is drawn (for transparent
  viewports) and the tonemapper keeps it; a target is shown through its viewport texture (`render_target_get_texture`),
  whose view reads the alpha as one when the target is not transparent, so the editor's panel and the blit draw it
  opaque. The first lit scene's test reads the image as Godot's capture does: `texture_2d_get` converts a target that
  is not transparent to RGB8.
- **Runic's differences:** Godot's singletons are the members the renderers hold (D89, D127): the camera attributes, the
  framebuffer cache, the tonemapper; `ERR_FAIL_INDEX_MSG` joins the error checks (D133). A storage texture or a
  uniform buffer of Godot's cannot be copied from: the tests that read them have the shader, or `update_ubo`, write
  into ones that can.
- **Tests:** `RenderForwardClustered.*` (12: part 3's five, and the lookup textures and the base set (the best fit
  normal texture against the shader's search on the CPU, the DFG table's format, the LTC tables byte for byte, the
  base set freed by a filter change and made again); the soft shadow filters' samples, radii and Vogel kernels, and the
  filters; the debug draws that take no effects; the render buffers' data and its framebuffers; the UV2 bake; the
  panorama bake; the scene UBO from an environment, unshaded and without one) and
  `SceneRenderer.TheTonemapperScalesTheSceneByTheExposure`; the interface's test drops the 32 calls. The first lit
  scene on Godot's frame: 99.997% of the pixels within 8/255, the largest difference 100/255, as before; the Renderer's
  debug tests take 304 s for 266 tests.

Part 5, the compositor and the viewports (`Scene/RendererCompositor` and `Scene/RendererCompositorRd`, from
`renderer_compositor.h`, `.cpp`, `renderer_rd/renderer_compositor_rd.h`, `.cpp` and `rendering_server_types.h`;
`Scene/RendererViewport`, from `renderer_viewport.h` and `.cpp`):

- **Godot's compositor** (`RendererCompositorRd`): its constructor makes and owns the uniform set and framebuffer
  caches, the shader cache's settings, the texture, material and mesh storages, the utilities, the texture blit shader
  and the scene renderer (Forward+, with its scene shader); `initialize` makes the blit's shaders (one per mode, baked),
  quad and sampler. The frame: `begin_frame` counts the frames from 1 and keeps the step and the time, rolled over each
  hour and given to the scene renderer; `end_frame` swaps the screens. `blit_render_targets_to_screen` draws each
  target's rect with its lens distortion, the screen's rotation, the target's sRGB and debanding, and the HDR reference
  multiplier and output range; `set_boot_image_with_stretch` draws the boot image with its stretch
  (`get_splash_stretched_screen_rect`) on the screen cleared to its color, presents it and frees what it made;
  `finalize` frees the storages, the scene renderer and the blit. Runic's differences: `Create` and `Initialize` report
  what the device refused (Godot prints it and goes on); the shader cache's folder is the device spec's
  `shaderCachePath` (empty: no cache), as Runic has no `user://` or `res://`; `BlitRenderTargetsToScreenList` blits into
  a list the caller opened and ends, so the debug overlay draws after it (Runic's own); GL's `create`, `make_current`
  and `is_viable` are excluded. The canvas, light storage, particles and fog it makes come with their modules.
- **Godot's viewports** (`RendererViewport`), whole but for what waits: each viewport's render target, size, update and
  clear modes, scaling, MSAA, screen-space AA, TAA, debanding, forced motion vectors, mesh LOD threshold, debug draw,
  transparency, HDR 2D, the SDF and VRS settings (passed to the render target), the 3D render buffers made at its first
  3D draw and configured with Godot's fallbacks (no scaling at a spatial scale of 1, Mobile's and Compatibility's
  limits, MetalFX's features and limits, no upscaler for downsampling or when none is available, TAA given up for a
  temporal upscaler) and jitter phases, the count of viewports that need motion vectors (the mesh storage reads it,
  D115), the previous camera (the first of each frame), the parents and the draw order (children first), the screens
  they are attached to, the environment's inheritance, the occlusion culling's settings, the render info and the
  measured times; `draw_viewports` decides what each pass draws (update modes, the screens' rects, the parents drawn,
  more than a pixel), clears each viewport (Godot's default clear color, transparent, or not), draws its camera through
  the scene cull's calls, and blits the screens' viewports when it swaps. Godot's `WARN_PRINT_ONCE` statics are flags
  per viewport object. What waits is named in place: the canvases and their 2D lights, SDF and layers (REN-7: until
  then Godot's path without a canvas, which only marks the SDF off), the occlusion culling's buffers (checkpoint 2; its
  settings are kept), the shadow atlas (checkpoint 3; its size is kept); the Compatibility renderer's window and XR are
  excluded. `viewport_set_use_xr` and the canvas calls are left out; `viewport_set_vflip` and
  `_resize_occlusion_culling_buffer` are declared by Godot and never defined.
- **The scene cull's calls (D136):** the viewports reach `RSG::scene` (a camera, a scenario, its environment, the
  scenario's visibility mask, `render_empty_scene`, `render_camera`) through `RenderingMethodCalls`, which the server
  gives; one not given is the cull's "nothing there". Until checkpoint 2 the facade gives them: a camera per viewport,
  one scenario holding its environment, and `render_camera` with Phase A's cull (Godot's scene cull, whose state step 3
  ports, takes them at step 5).
- **The facade on them (D136, replacing D135):** `SceneRenderer::Create` makes the server's parts in `_init`'s order
  (the camera attributes, the compositor made and initialized, the viewports) and sets Main's default clear color; a
  render target is a viewport with its camera in the scenario; `Render` draws it once (`VIEWPORT_UPDATE_ONCE`, then
  `draw_viewports` without a swap), so a target of a pixel is not drawn, as in Godot; `BeginFrame` and `EndFrame` are
  `_draw`'s `begin_frame` (with the timestamps' frame begin) and `end_frame`. RunicClient calls both; the RunicEditor
  calls `BeginFrame` (EditorUI swaps). The facade frees its viewports, then the viewports, then the compositor (Godot
  finalizes the compositor first; Runic's viewports free their render targets in the texture storage the compositor
  owns). Phase A's `ScreenBlit` is gone: Godot's blit draws the targets, and drops its uniform sets through the
  dependency cascade.
- **Godot's render timestamps** (a gap of part 3, fixed here): the forward renderer captures 44 of Godot's 50 and the RD
  scene renderer its `Tonemap`; the other six (the omni lights' cube shadows, the depth for SSAO and SSIL, and
  `_process_ssao`, `_ssil`, `_ssr`, `_sscs`) and the scene renderer's other four (depth of field, auto exposure, glow,
  SMAA) sit in the code they time, which comes with checkpoints 3 and 5. `RUNIC_RENDER_TIMESTAMP` takes any text.
- **A memory-safety fix:** the texture storage's default clear color was left unset until Main set it; it starts as
  Godot's `Color()`, opaque black.
- **Tests:** `RendererCompositorRd.*` (the frame's clock and its roll-over, the reference multiplier),
  `RenderingServerTypes.TheSplashRectFollowsTheStretchMode`, `RendererViewport.*` (12: the render target, the render
  buffers' fallbacks and jitter, the motion vectors' count, the previous camera, the draw order, the update modes, the
  clears, the screens' viewports, the environment's inheritance, the occlusion settings, the scene cull's calls with the
  render info, the measured times), `CompositorScreen.*` (a screen's viewport blitted by the pass, the boot image) and
  `OffscreenScreen.TheSceneRenderersFrameBeginsAndEndsOnTheCompositor`. The first lit scene through the viewport:
  99.997% of the pixels within 8/255, the largest difference 100/255, as before.

Part 6, Godot's material resources (`Scene/Material`, from `scene/resources/material.h` and `.cpp`; `Scene/Shader`, from
`scene/resources/shader.h` and `.cpp`):

- **Godot's materials, whole** (`Material`, `ShaderMaterial`, `BaseMaterial3D`, `StandardMaterial3D`, `ORMMaterial3D`,
  `PlaceholderMaterial`): a material's server material, next pass (a chain that comes back to the material is refused)
  and render priority; ShaderMaterial's shader and parameters (set, read, erased by a nil value or a null texture,
  Godot's older `param/`, `shader_param/` and `shader_uniform/` names remapped, the server's material made when first
  asked for with the parameters set so far), its property list in the shader's groups and subgroups, capitalized as
  Godot's editor shows them, and the revert values from the shader's defaults; BaseMaterial3D's every property and
  `_update_shader` whole, which writes the spatial shader of a material's key in Godot's shading language and shares it
  with every material of that key (counted by its users, freed by the last), the changes queued in the dirty list until
  `flush_changes`, the stencil modes' owned next pass (outline and x-ray), `get_material_for_2d` (one material per
  combination of its settings) and StandardMaterial3D's Godot 3.x names. The Shader resource: the mode its `shader_type`
  gives, the preprocessor run at the resource's level so the files its code includes are known (a changed include
  compiles the shader again through `DependencyChanged`), the server's shader made when first asked for, the default
  textures of its samplers and its parameter list without them.
- **The server (D142):** Godot's scene resources call the RenderingServer singleton; these are given a `ResourceServer`:
  the material and texture storages, the utilities that free, the include loader, and the editor hint and physical light
  units the resources read. BaseMaterial3D's statics are its `Shared`, one per renderer: its constructor is
  `init_shaders`, its destructor `finish_shaders`. The facade makes both and calls `FlushChanges` as each frame begins
  (Godot's scene tree calls `flush_changes` when idle).
- **Godot's object model (D143):** a `Ref<Material>` or `Ref<Shader>` is a `std::shared_ptr`, a `Ref<Texture2D>` the
  texture storage's RID (the material does not own the texture); ClassDB's property registration is each class's
  property table, which `Set`, `Get` and `GetPropertyList` read in the order Godot's Object reads its class's (the
  table's properties through their setters and getters, then `_set` and `_get`), with Godot's argument checks (a value
  whose type does not convert strictly is reported, and the setter still takes it converted; a texture must be a 2D
  texture of the storage); `emit_changed` and `notify_property_list_changed` are revisions that count the changes; the
  meta `_stencil_owned` is a field. A property whose value is an object (`next_pass`, `shader`) is listed and set by its
  typed function only. The method bindings, the GDVIRTUAL calls and Resource's own properties are not taken. What Godot
  keeps while `DISABLE_DEPRECATED` is off (its default) is kept, as the earlier parts did: the older parameter names,
  the `PackedFloat32Array` to `PackedVector4Array` conversion and the 3.x names.
- **Named in place:** `_mark_initialized` (with CanvasItemMaterial, REN-7), texture streaming (checkpoint 6),
  `inspect_native_shader_code`, `get_argument_options` and the configuration warnings (the material editor, slice 18).
  The shader's NOTE line names `RunicEngine <version>` where Godot's names `Godot Engine 4.8.stable`.
- **Godot's quirk, kept (P87):** StandardMaterial3D's `_set` reports any name it does not know as set, after warning
  that no Godot 3.x name matched it.
- **A freed texture (P88):** Godot's `Ref<Texture>` keeps a texture alive and knows its class; a RID does not, and the
  texture storage's `texture_get_type` answers 2D for a RID it does not own. The setters by name and ShaderMaterial's
  class check of a texture parameter ask the storage whether it still owns the RID first: a freed texture is no texture,
  of no class. The storage's getters never read a freed slot (its owner checks each RID).
- **The debug layer on them:** the debug layer's gizmo and text materials are StandardMaterial3Ds made as
  `EditorNode3DGizmoPlugin::create_material` makes a gizmo's (unshaded, alpha blending, both faces, no fog, the sRGB
  vertex color as albedo), the text's with the font as its albedo texture, nearest and not repeated; its hand-copied
  shader code is gone.
- **Tests:** `MaterialResources.*` (10): the shader, the parameters' values, the property list and the next pass of 52
  configurations of StandardMaterial3D and ORMMaterial3D (every shading, transparency and blend mode, feature, texture,
  billboard, stencil mode and Godot 3.x name the configurations set) equal to what the official Godot 4.8 binary gives
  (`Tests/References/standard_materials`; the NOTE line aside), each shader compiled by the scene shader; a
  ShaderMaterial's grouped property list, values and revert values against Godot's; the shared shaders, the dirty list,
  the 2D materials, the stencil passes, the next pass's loop, the Shader resource's mode, includes and default textures,
  ShaderMaterial's parameters, and `Set` and `Get` by name. The debug layer's tests pass on its new materials.
## The checkpoint's reference scenes (REN-6 checkpoint 1, step 7)

Step 7 goes in three parts (provisional, D145): the texture scene, the material scene, then the checkpoint's last files
checked whole (D152), the parity rows and the issue; the meshes with LODs go to checkpoint 2's scenes, where RunicDocs'
port map checks the LOD selection. Each scene is a Godot project in `Tests/References/` that the official Godot 4.8
binary renders on lavapipe, and a test that builds the same scene through the facade from what Godot wrote of it and
compares the images within the owner's tolerance (99% of the pixels within 8/255 on every channel).

### Part 1, the texture scene

- **The scene** (`Tests/References/textures`): each of Godot's 49 image formats and its other texture types on a quad,
  unshaded. A format's quad shows its color and its alpha, read through its sRGB view and through its linear view (the
  integer formats through an unsigned sampler, over 65535); the mipmaps' quad has the sampler pick levels 0 to 3; the 2D
  array's three layers, the cube map's six faces, the cube map array's two cubes and the 3D texture's four slices. The
  compressed formats are Godot's compressors' output (on the CPU); the formats no compressor writes take the blocks of
  a format of the same block size (DXT3 is DXT1's color blocks with the alpha in 4 bits). `textures.bin` holds every
  image's bytes as Godot holds them, which the test uploads unchanged, so the comparison checks the storage's format
  table with its swizzles, sRGB views and conversions, the decompressors (ETC and ASTC are decompressed on lavapipe and
  on the desktop GPUs) and the sampling of each type. Runic's image equals Godot's on lavapipe (largest difference
  0/255) and is within 4/255 of it on NVIDIA.
- **Godot's bug kept (P91):** Godot's etcpak decompressor knows neither ETC2_R11S, ETC2_RG11S nor ETC2_RGB8A1, so on a
  device that cannot sample them the storage refuses their images (Godot's own run logs the same errors) and their
  quads draw the default white texture; the test expects exactly those three refused on such a device.
- **The facade's layered and 3D textures (D146):** `CreateTextureLayered` (Godot's `texture_2d_layered_create`: a 2D
  array, a cube map or an array of cube maps) and `CreateTexture3D` (`texture_3d_create`), with `TextureLayeredId` and
  `Texture3DId`, which a `ShaderValue` takes as their RIDs, and their `Free`.
- **A refused texture leaves no RID (P92):** when the storage refuses an image, the RID it was given stays allocated and
  uninitialized, which the RID owner can neither free nor reuse (Godot's RenderingServer leaves it so, and reports it
  leaked at exit); the facade gives it a placeholder of the same type and frees it. `CreateTexture2D` had the leak
  since step 5, part 3.
- **Tests:** `ReferenceScenes.TexturesMatchGodotsImage`; `SceneRenderer.ATextureTheStorageRefusesLeavesNoRidBehind`.
  The reference scenes' common parts (reading what render.gd writes, the lines every scene file shares, the comparison)
  are `Tests/ReferenceScene.hpp`, which the first lit scene's test uses too.

### Part 2, the material scene

- **The scene** (`Tests/References/materials`): StandardMaterial3D's and ORMMaterial3D's features, a feature or two a
  cell, ten columns by seven rows at 1280x720: the shading, diffuse and specular modes; albedo, metallic, roughness, ORM,
  normal, bent normal and height maps, deep parallax; emission, rim, clearcoat, anisotropy with its flowmap, ambient
  occlusion and backlight, on the first or the second UV; the detail layer's four blend modes; triplanar and world
  triplanar mapping; MSDF; the texture filters and repeat; the transparency modes, the blend modes and the cull modes;
  no depth test, the depth draw modes, grow, fixed size, the billboard modes, the z clip scale and the FOV override;
  the distance fade modes; the stencil outline and x-ray; the render priority; shadow to opacity, shadows not received
  and the ambient light disabled. Spheres and quads in front of a wall, under a sun with an orthogonal shadow; the
  textures are Godot's bytes, mipmaps included, as in the texture scene. The test sets each material's properties by
  name in the order render.gd set them, and compares the whole image and each cell on its own (99% of a cell's pixels
  within 8/255, so that a wrong cell cannot hide within the whole image's tolerance). Runic's image is within 3/255 of
  Godot's on lavapipe; on NVIDIA it is within 3/255 of Godot's own NVIDIA image, and 99.5% of it within 8/255 of the
  reference.
- **Left out of the scene (D151):** what reads the screen or the depth texture (refraction, proximity fade) and
  subsurface scattering come with later checkpoints' scenes; alpha antialiasing needs MSAA, and anisotropic filtering
  is the device's own; point size and particle trails need points and particles, which the facade's meshes do not draw.
- **A cell that is each GPU's own (P94):** Godot's alpha hash (`hash_3d`) multiplies the sine of large numbers by 10^4,
  so its pattern follows the GPU's sine: Godot's own images of the cell on NVIDIA and on lavapipe have 64.5% of its
  pixels within the tolerance. Its cell is the last, where its shadow falls into no other cell, and it is compared within
  the whole image only.
- **The facade's StandardMaterial3D and ORMMaterial3D (D148):** `CreateStandardMaterial3D`, `CreateOrmMaterial3D` and
  `SetMaterialProperty` (Godot's `Object::set` by the inspector's name, with Godot's argument checks; a texture by its
  handle). The renderer owns the materials (by their server material, freed with `Free`); a change waits for
  `BeginFrame`, which flushes them (Godot's `flush_changes`), or until a mesh or an instance is given the material (Godot's
  `get_rid` there).
- **The meshes' vertex colors and second UVs (D149):** `MeshSurfaceData::colors` and `uv2s` (Godot's `ARRAY_COLOR` and
  `ARRAY_TEX_UV2`), after the material so the fields before keep their places; the positional initializers in this
  module and RunicClient's debug scene give them.
- **Shaders that include files (D150, P93):** `SetShaderIncludeLoader` gives the renderer a loader for the files a
  material shader `#include`s (Godot's ResourceLoader), which the preprocessor and the Shader resources read; without
  one an include does not resolve, and the shader fails at its line.
- **Tests:** `ReferenceScenes.MaterialsMatchGodotsImage`; `SceneRenderer.AMaterialShaderIncludesFilesThroughTheLoader`;
  `SceneRenderer.AStandardMaterialTakesItsPropertiesByName`. `ReferenceScene.hpp` gained the light's line, the meshes'
  colors and second UVs, and the regions compared on their own.

### Part 3, the checkpoint's last files

- **Ten files checked whole (D152):** the scene shader and its include (`scene_forward_clustered.glsl`,
  `scene_forward_clustered_inc.glsl`), `blit.glsl`, `integrate_dfg.glsl`, `half_inc.glsl`, `oct_inc.glsl` and
  `scene_data_inc.glsl` are Godot 4.8's text but for the license header; `ShaderTypes` is Godot's statements but for
  Runic's names (a diff of the normalized statements), with Godot's entry counts in every shader mode; `ShaderWarnings`
  is Godot's functions, its flags a constant table instead of Godot's map filled on first use. `ShaderExpression` was
  not Godot's (P95): Phase A had written its own evaluator of 64-bit integers.
- **The conditions on Godot's Expression (P95, rewritten):** `Expression` is Godot's parser and execution, and
  `ShaderExpression` Godot's tokenizer on it; a condition's values are typed as Godot's Variant (`ExpressionValue`:
  nil, booleans, integers, and the text an evaluator writes with its error), with the rows of Godot's operator table
  for them. What Godot does is done here: `defined(X)` becomes `true` or `false`, and a boolean neither compares with nor
  adds to an integer, so `defined(A) == 1` is an evaluation error; an identifier is a member of an instance that is
  never passed, so it fails; a division by zero at the root leaves the evaluator's error text as the value, which the
  preprocessor takes as true; `&&` and `||` evaluate both sides; what follows a whole expression is ignored. Godot's
  integer parsers came with it: `ToInt`, `HexToInt` and `BinToInt` in `ShaderStrings`, whole.
- **Godot's bugs, kept:** the tokenizer reads on past `^` and `~`, so the operator is lost and the expression ends at
  the value before it (`6 ^ 3` is 6, `~0` is 0; P96); `to_int` checks for overflow only from the 20th digit, so a
  19-digit number past int64's range wraps (P97).
- **Left out (D153):** what only Expression's own tokenizer reaches, which serves the scripts' Expression class the
  Engine does not have: that tokenizer (strings, floating-point numbers, the built-in functions and types, `self`,
  `in`, `**`, `$` inputs), the dictionaries, arrays, constructors, built-in function calls, indexing and member access
  its tokens make, and the operators' rows for texts and the other Variant types.
- **Identifiers are ASCII (D154):** the module's rule for shader text; a byte past ASCII is an unexpected character.
  Godot reads a Unicode identifier, which then fails to execute: both refuse the condition, with other messages.
- **Godot's undefined integer arithmetic (D155):** a 64-bit overflow wraps, a shift count is taken modulo 64
  (`1 << 64` is 1) and a power out of int64's range is the smallest value: what Godot's x86-64 builds give, which
  C++ leaves undefined.
- **The reference** (`Tests/References/shader_conditions`): 101 conditions, each in a `#if` and in a `#elif`, and the
  code Godot 4.8's binary made of each; Runic's preprocessor makes the same code of all 202, or fails where Godot
  failed.
- **Tests:** `ShaderPreprocessor.DecidesConditionsAsGodot48Does`; `ShaderExpression.FollowsGodotsPriorities`,
  `LosesCaretAndTildeAsGodotDoes`, `TypesTheValuesAsGodotsVariantDoes`, `GivesAnEvaluatorsErrorTextAtTheRoot`,
  `RefusesWhatItCannotParseOrExecute`, `ReadsNumbersAsGodotsStringDoes`.

## The scene culling's foundations (REN-6 checkpoint 2, step 1)

What the occlusion culler (step 2), the scene cull (steps 3 and 5) and the light culler (step 4, D158) build on. Nothing
calls the tree or the array yet: Phase A's cull stays until step 5, and takes its frustum's corners from Godot's
`get_endpoints` now.

- **DynamicBVH whole** (`Scene/DynamicBvh`): Godot's dynamic tree of boxes, which the scene cull keeps its instances in
  (a pair per cell from step 4): insert, update (a box within Godot's `is_equal_approx` of the old one is no update),
  remove, the bottom-up, top-down and incremental optimizations, the box, convex and ray queries, the leaf and depth
  counts, the index. Godot's `LocalVector` and `List` are `std::vector`s, its `PagedAllocator` Core's, and the query
  stack Godot takes with `alloca` (128 nodes, then a vector that doubles) a `std::array` of the same size. Bullet's
  notice stays with it, as Godot has it.
- **Godot's bug, kept (P98):** `clear()` frees the nodes but leaves the leaf count as it was, so `get_leaf_count` counts
  leaves that are gone (`DynamicBvh.ClearEmptiesTheTreeButKeepsGodotsLeafCountAndTheIndexIsSetOnlyEmpty`).
- **BinSortedArray whole** (`Scene/BinSortedArray.hpp`): Godot's array sorted into bins, the highest bin first, each
  element told its index as it moves (`UpdateIdx`, Godot's `_update_idx`); the scene cull keeps the instances with a
  visibility range in one, binned by the depth of their visibility dependencies. Godot keeps it on a `PagedArray`, which is a `std::vector` here as in checkpoint 1
  (`PagedArray`, `TypedArray` and `Vector` are `std::vector`), so its `set_page_pool` has nothing to set and the array
  stays in the Renderer.
- **The math the culling calls** (`Scene/SceneMath.hpp`): Projection's `set_orthogonal` with an aspect, `set_frustum`
  both ways, `get_projection_planes`, `get_endpoints` (the planes intersected three at a time, as Godot does),
  `get_viewport_half_extents`; Vector3's normalization (a division: a zero vector stays zero), `get_any_perpendicular`
  and unary minus; Plane's `normalized` and `intersect_3`; Basis's `inverse` with its check of a zero determinant,
  `orthonormalized` and `looking_at`; Transform3D's point and plane transforms, `inverse`, `affine_inverse`,
  `orthonormalized`, `looking_at` and `set_look_at`; AABB's `has_surface`, `get_longest_axis_size`, `grow_by`,
  `project_range_in_plane` and `quantize`; `Math::fposmodp`; Geometry3D's `compute_convex_mesh_points`. The checks Godot
  makes under `MATH_CHECKS` (debug builds) run in every build, as D27 has it.
- **Godot's arithmetic, bit for bit (D157):** Godot builds all its code without fused multiply-adds
  (`-ffp-contract=off`, `platform/linuxbsd/detect.py`, `platform/windows/detect.py`); the Engine's x86-64-v3 baseline
  has FMA, which the compilers use where they may and which rounds otherwise. The Renderer and its tests build as Godot
  does (`CMakeLists.txt`). SceneMath keeps Godot's steps in double (`get_fovy`, `set_perspective`), its float
  `deg_to_rad` and `rad_to_deg` (the factor computed in float), its normalization by a division, the order of its
  operations in the point and plane transforms, and its unary minus (GLM's `-v` is `0 - v`, which gives +0 where Godot's
  gives -0).
- **The reference** (`Tests/References/scene_math`): 133 cases Godot 4.8's binary computed (perspective, orthogonal and
  frustum projections and their values, their planes and endpoints under three cameras, convex mesh points, point, plane
  and box transforms, the inverses, `looking_at`, normalization, the AABB functions); SceneMath gives the same bits for
  every number.
- **Reported to Math** (its package's change, not the Renderer's): Math's `AABB::Grown` adds the amount to the size
  twice (two roundings) where Godot's `grow_by` adds twice the amount; `Basis::Orthonormalized` normalizes with GLM's
  inverse square root where Godot divides by the length; `Basis::Inverse` lacks Godot's check of a zero determinant; and
  Math builds with fused multiply-adds. SceneMath has Godot's own of each the culling calls.
- **Tests:** `SceneMath.GivesGodot48sResultsBitForBit`; Godot's own tests of them (`test_projection.cpp`,
  `test_aabb.cpp`, `test_geometry_3d.cpp`): `SceneMath.GodotsPerspectiveFrustumAndOrthoTests`,
  `GodotsValuesExtractionTests`, `GodotsPlanesHalfExtentsEndpointsAndLodTests`, `GodotsAabbTests`,
  `GodotsComputeConvexMeshPointsTest`; what no script reaches (`QuantizeMovesTheCornersOutToMultiplesOfTheUnit`,
  `ProjectRangeInPlaneGivesTheBoxsDistancesFromThePlane`, `SetLookAtAndTheChecksGodotsMathChecksMake`). Godot has no
  test of DynamicBVH or BinSortedArray: `DynamicBvh.*` (5) check its queries against a search of every leaf through
  inserts, moves, removals, the optimizations and a tree deeper than the query stack, and `BinSortedArray.*` (2) its
  bins through random inserts, moves and removals.

## The occlusion culling (REN-6 checkpoint 2, step 2)

Godot's occlusion culling whole: the base (`Scene/RendererSceneOcclusionCull`), with the depth buffer whose test the
scene cull makes, and the raycast module's (`Scene/RaycastOcclusionCull`), which the scene renderer makes and keeps as
Godot's raycast module makes it at its scene level (`initialize_raycast_module`), in place of the base the scene cull
would otherwise make. Nothing culls with it yet: the scene cull's `render_camera` updates the buffers and `_scene_cull`
tests the instances against them (step 5), and its scenarios and instances come with step 3; the viewports add, place,
size and remove their buffers now, and give the occluders' debug texture.

- **The depth buffer** (`HZBuffer`): Godot's chain of mips, each half the one before (at least a pixel a side) down to
  1x1, each pixel the farthest depth of the 2x2 below it (with the next row and column under an odd side); a box's test
  (its nearest point against the depths sampled around the rectangle it covers, at the mip its size picks, at most 512
  samples, any farther depth showing it); the occlusion timers, which keep a box the rays saw shown for nine frames when
  the jitter is on; the debug texture, the depths on a log scale of the rays' reach in an L8 image the texture storage
  makes once and then updates.
- **The raycast culling:** occluders (meshes) placed in scenarios as instances, each instance's vertices transformed
  (by a group task past 1,024 vertices) and its triangles shared with Embree; a scene for each scenario, double-buffered:
  the update after a change builds the next scene and the rays keep the last until it is built, so a change reaches the
  rays one update later at the soonest (many changed instances are updated an instance a task, past 128 a thread). A
  buffer for each viewport that culls occlusion casts a ray from the camera through each pixel of its depth buffer
  (parallel rays from the near plane for an orthogonal camera), 5% past the far plane, in tiles of 4x4 rays
  (`rtcIntersect16`, coherent), with the projection jittered over nine frames by two thirds of a pixel at most.
- **The viewports** (Godot's `renderer_viewport.cpp`, checkpoint 1's): turning the culling on adds the viewport's buffer
  on its scenario, turning it off or freeing the viewport removes it, a new scenario is given to it, and a draw sizes it
  from the viewport's aspect, the rays per thread and the pool's threads, between one depth pixel for every 32x32 of
  the viewport's pixels and one for every 2x2 (Godot's comment says 16x16; its arithmetic and Runic's divide by 32x32);
  `ViewportSetOcclusionCullingBuildQuality` is the culling's `set_build_quality`.
- **Embree 4.4.0** (Apache-2.0, Godot's pin, commit ff93817), built as Godot's `modules/raycast/SCsub` builds its copy
  (`cmake/Dependencies.cmake`): the same 44 sources, the SSE2 kernels only, the internal tasking system, triangles,
  ray packets, filter functions and one instance level, configured as Godot's copies of `rtcore_config.h`, `config.h`
  and `hash.h` are (compared: the same settings); optimized in every build of GCC and Clang, its warnings off, with
  Godot's code generation flags (`-fno-strict-aliasing`, `-fwrapv`, no fused multiply-adds, SSE4.2 and POPCNT, the
  others). Of Godot's six patches, the config one is the configuration above, the explicit includes are given to every
  source (`-include`), and the Emscripten and MinGW ones touch nothing built here; the first turns Embree's exceptions
  into `abort()` because Godot builds without exceptions. Runic builds with them and edits no third-party code, so an
  Embree error (an allocation that fails, a bad argument) is caught at Embree's API and kept as its device's error where
  Godot's build stops the process.
- **Embree's threads on Core's pool (D159):** Godot's commit thread calls `rtcCommitScene`, which builds with Embree's
  own threads (the device's `threads=`: the processors but two, at least one). Core's pool is the Engine's one pool
  (no library owns threads), so the commit is jobs of the pool joining the build instead (`rtcJoinCommitScene`), as many
  as the device has threads and the pool has threads besides the driving one (Embree's scheduler takes at most twice
  its threads in joiners); the device keeps Godot's `threads=` (it sizes Embree's task split) and never starts a thread
  (`RaycastOcclusionCull.EmbreeStartsNoThreadOfItsOwn` counts the process's threads; with Godot's call it finds 13 more
  on 16 processors). The scenario reads the jobs' group where Godot reads its `commit_done`. While the build runs it
  takes those workers from the frame's other jobs, and a job still queued when the driving thread waits for something
  else is run by it, which then waits for the build: the measurements of step 6 include scenes whose occluders move.
- **What else is Runic's:** the singletons are the culling's `Context` (the texture storage and utilities for the debug
  texture, the frame counter the device is given, the device's worker pool; a pointer left null is what the culling
  then goes without); Godot's project settings `bvh_build_quality` and `jitter_projection` are the culling's `Settings`
  at Godot's defaults (high, on), `occlusion_rays_per_thread` the viewport's (512); WorkerThreadPool's group tasks are
  the pool's `ParallelFor`, an element a chunk; `HashMap`, `HashSet` and `LocalVector` are the standard containers, so
  the only order that differs is that of a scene's geometries (their ids, which nothing reads); the transformed
  vertices' padding (one vertex more, which Embree's last SSE load reads) is zeroed where Godot's is left as it was.
  The thread that first builds a scene gets flush-to-zero and denormals-are-zero, as in Godot (P103, provisional).
- **Godot's bugs, kept:** `_is_occluded` starts the rectangle's maximum at `FLT_MIN` (the smallest positive float, not
  the lowest), so a box wholly left of or below the view is tested at its edge pixels instead of off it (P100; the scene
  cull tests only boxes in the frustum); a buffer's debug texture is freed only by `clear()` and `resize()`, so a
  removed buffer leaves it in the texture storage, and `clear()` keeps its id, which the next resize frees again (a
  stale id, nothing happens) (P101); the jitter's frame count is cut to a signed 32 bits, so past 2^31 frames most
  phases are negative and give no jitter (P104). Godot's `commit_done` is a plain flag one thread writes while another
  reads it (a data race); the jobs' group is atomic, so the race is gone (P102). Kept as Godot has them, unused:
  `sort_rays`' parameters and `CameraRayThreadData::buffer_size`.
- **Tests:** Godot has none. `OcclusionCullBuffer.*` (5): the mip chain of odd and even sizes, the farthest depth kept
  at each level, the occlusion test of boxes (behind, before, beside, holding the camera, across the near plane, a wide
  one at a coarse mip), the orthogonal camera, the timers with the jitter on and off. `RaycastOcclusionCull.*` (7): the
  nine jitter phases and the 32-bit cut, the rays against a wall (each pixel's distance, perspective and orthogonal),
  the scene one update late, every way of splitting the work on a pool of four against the calling thread alone, a
  scenario's changes (moved, disabled, enabled, a new mesh, removed and placed again, removed, a freed occluder, the
  build quality), the refusals, and Embree starting no thread. `RendererViewport.AViewportCullingOcclusionHasAnOcclusionBuffer`
  on the GPU: the buffer's scenario and sizes, the build quality, the debug texture made and updated as the rays move
  (read back), P101, and a freed viewport's buffer gone.

## The scene cull's state (REN-6 checkpoint 2, step 3)

Godot's scene cull (`Scene/RendererSceneCull`) whole but its frame: cameras, scenarios and instances; an instance's
base, transform, box and settings; the scenario's trees and flat arrays; the pairing; visibility ranges and parents;
the dirty-instance update, `update` and `free`; Godot's cull queries and the occluders. Only its tests make one yet: the
viewports call Phase A's cull through the facade until step 5 brings the frame (`render_camera`, `_render_scene`, the
visibility and scene culls, the directional shadows) and puts the facade on this one; the light culler is step 4.

- **The cells (D160; RunicDocs › Godot-derived code › Culling per cell):** a place is a render cell (64 m) and a
  position relative to its corner, so the transform calls take the cell with the transform (`InstanceSetTransform`,
  `CameraSetTransform`). A scenario keeps a pair of Godot's DynamicBVHs per cell (the geometry in one; the lights,
  probes, volumes and notifiers in the other), each in its cell's space, made when a leaf first enters the cell and
  freed when both trees are empty, with a list per tree of the cells that have leaves and of those that have a
  far-reaching one. An instance's leaf is filed in its cell's tree; a leaf whose box reaches more than a cell
  (`kNearCellReach`) past its own cell on an axis is far-reaching. Godot's flat arrays stay one per scenario, each
  entry naming the cell its bounds are relative to (its leaf's), so that the frame moves each cell into the camera's
  space once (step 5).
- **The cells a shape visits:** the pairing and Godot's box and ray queries take a shape in one cell's space and
  visit, once each, the cells whose trees can hold what meets it: the cells around it, as far as the near reach goes,
  looked up in the scenario's map (or, when that range holds more cells than have leaves, the cells with leaves
  walked), and every cell with a far-reaching leaf. The shape is moved into a visited cell's space by the cells'
  distance, worked out in double (exact for any two cells a float tells apart, without overflow at the ends of the
  cells' range), and the tree tests its root bounds first. The convex query walks the cells with leaves, its planes and
  points moved into each one's space. A shape with no number in it meets nothing.
- **An instance's boxes keep their cell:** Godot leaves an instance whose basis has no volume where its leaf and arrays
  were, but works its box out anyway, so an instance knows the cell its leaf is filed in and the cell its boxes are in.
  The previous box, which Godot compares with the new one to quantize a moving leaf, is moved into the new cell first.
- **The optimization (D162, provisional):** Godot's `update` gives each scenario's two trees `update_iterations_per_frame`
  (10) incremental passes a frame; here they go to one cell's pair a frame, the cells taking turns. Every cell's
  passes each frame would cost about 36 ms a frame over a world 10 km across; step 6 measures it.
- **The occluders (D161, provisional):** the occlusion culling keeps a scenario in one float space, so an occluder's
  transform reaches it with its cell's corner added, in double; step 5 gives it the camera in the same space.
- **What else is Runic's:** the singletons are the scene cull's `Context` (the utilities, the mesh and material
  storages, the compositor for the frame number, the occlusion culling, Core's pool; without an occlusion culling the
  scene cull uses Godot's dummy one, and without a pool its threaded work runs on the calling thread), Godot's project
  settings its `Settings` at Godot's defaults. The calls Godot's scene cull only forwards to the scene renderer (its
  `PASS` macros) are the scene renderer's, which the Engine calls directly (D136); XR is excluded (the parity table's
  XR row). `HashSet` and `HashMap` are the standard unordered containers, so only the order in which a geometry's
  lights, probes and decals are paired differs (step 5 reads it); `ObjectID` is an `ObjectId` (0 is none).
- **What waits (D97), named in place in Godot's order:** the light storage's lights and their instances, the reflection
  probes and their atlas, the lightmaps and their captures (checkpoint 3); the voxel GI and the fog volumes
  (checkpoint 4); the particles and their collisions, the decals, the mesh instances and the skeletons (checkpoint 6).
  Until then the utilities report none of those bases, so their branches do not run, and a base the utilities do not
  report leaves the instance without one, with Godot's error once.
- **Godot's bugs:** `instance_geometry_set_lightmap` casts any instance's base data as a lightmap's; Runic looks the
  lightmap up first and refuses an instance that is not one before anything changes (P106, a memory-safety fix). Kept:
  a visibility parent refused for closing a cycle leaves the depths its walk raised (Godot undoes the link without
  walking again; a depth too high only sorts an entry earlier) (P107); attaching a skeleton to a multimesh's instance
  asks the mesh storage whether that multimesh needs a mesh instance, which prints the storage's error (P108). An empty
  convex stops the process as Godot's `&p_convex[0]` does, and a shadow's dirty count below 0 as its `DEV_ASSERT` does
  (D27).
- **Tests:** Godot has none. `SceneCullCells.*` (5, on the CPU): the distance between cells at the ends of the range,
  the far-reaching boxes, 400 random queries against 300 leaves (the cells visited are exactly those in reach and the
  far ones, each once and with its shift, every cell with a leaf that meets the query among them, by lookup and by
  walk), the cells' lists and their freeing, the optimization's turns. `RendererSceneCull.*` (11, on the GPU with the
  validation layer): an instance filed in its cell and moved with it (far and near again, hidden and shown, freed);
  the box, ray and convex queries across cells and from different cells, with a far-reaching box, a notifier and a
  multimesh; a light paired across cells, unpaired when it moves away, paired again from the geometry's side, kept
  apart by its cull mask; visibility ranges and parents (the cell of a range, the depths, the refused cycle, P107);
  a degenerate transform; an occluder in one float space; the geometry flags through a new layer mask; a freed mesh,
  a freed scenario, an unknown base and P106; the viewport masks; the cameras; `update`'s turns.

## The 4.7.2 to 4.8 changes (REN-14)

REN-14 took Godot 4.8's changes to every file the Renderer derives from (RunicDocs › Godot port map): the diff of each
file where Runic took the code it touches. The eight shaders of the scene path merge cleanly by three-way merge
(Runic's copy, Godot 4.7.2, Godot 4.8); the C++ was taken hunk by hunk. Every origin line names 4.8-stable (6b1d992).
The reference image was rendered again by the official Godot 4.8 binary.

| Godot 4.8 change | Here |
| --- | --- |
| Scene shaders: reflections from the background color, the compressed AABB and material feedback per instance, the contact-shadow index per directional light, renumbered scene flags, the shadow split and fade fixes, the bicubic filter and streaming includes (new files) | Merged unchanged (`Source/Shaders/Scene/`, `BuiltIn/integrate_dfg.glsl`) |
| `render_forward_clustered.cpp`, `render_scene_data_rd.cpp`, `light_storage.cpp`: the reflection color (sRGB background × energy, `SCENE_DATA_FLAGS_USE_REFLECTION_COLOR`), the instance and light data above, the split taken only up to the last one, the bias scaled by at least 1, the fade from the last split, the LTC tables as textures, the DFG table in `R16G16_SFLOAT`, the contact-shadow binding (37) | Ported (`Scene/RenderForwardClustered.cpp`); contact shadows are off (Godot's default), so binding 37 gets the black 2D array |
| `scene_shader_forward_clustered.cpp`, `shader_compiler.cpp`, `shader_types.cpp`: `streaming_lod`, the `DISCARD`, `DEPTH` and `STREAMING_LOD` usage defines, the depth render-mode defines, stencil-mode defines, the multi-bounce, streaming and depth-prepass defines, global uniform access by function, `PI`/`TAU`/`E` as constants in every mode, `premul_alpha` for texture blits, `STREAMING_LOD` | Ported |
| `shader_language.cpp`: the `no_storage` and `no_editor` hints (a uniform's property usage), constants folded through their initializer's values, `==`/`!=` on structs not folded, booleans and folded integer expressions converted in vector constructors (`convert_operator`, `convert_scalar`, `convert_boolean_scalar`), a struct may not take a function's name, a unary operator's operand reduced, the constant array node owned by the parser, `FunctionInfo`'s initializers; the `mat4 * vec4` fold Godot fixed was already fixed here | Ported (`ShaderLanguage.*`, 4 tests) |
| `shader_preprocessor.cpp`: line continuations consumed where they stand (whitespace before a `\` no longer swallowed) | Ported, with Godot's new test (`ShaderPreprocessor.JoinsLineContinuations`) |
| `rendering_shader_container.cpp`, `rendering_device.cpp`: each image binding's texture type from SPIR-V, checked against every texture a uniform set binds to it | Ported (`UniformBinding::textureType`, `DeviceResources.AUniformSetRefusesATextureOfAnotherType`); a 1D image has no Runic texture type and is refused |
| `rendering_device_graph.cpp`, `rendering_device_driver.h`: the trait "textures require layout transitions" (a change of a texture's usage is a write only where images have layouts) | Ported (`DeviceDriver::TexturesRequireLayoutTransitions`, true on Vulkan; `RenderGraphTest.AChangeOfTextureUsageIsAWriteOnlyWhereTexturesHaveLayouts`) |
| `rendering_device.cpp`: GPU-mappable buffers (ReBAR or UMA) written directly at creation; `rendering_device_driver_vulkan.cpp` finds the memory type | Not taken: Runic has no transfer workers (`_buffer_initialize`); slice 14b |
| `rendering_device.cpp`: multisample textures must be 2D, the nearest supported sample count; `texture_storage.cpp`: the nearest supported MSAA | Ported: the device's with the device whole (REN-6 checkpoint 1, steps 1 to 3), the texture storage's with its render targets (step 5, part 4) |
| `rendering_device.cpp`: a compute pipeline with another push-constant size invalidates every bound set | Not taken: Runic's compute list keeps no bound-set state to invalidate |
| `rendering_device.cpp`: storage use of index buffers, the bound uniforms kept for `texture_replace`, the verbose image-format check, the graph's reorder and barrier switches from project settings, ray tracing | Not taken: Runic has one buffer kind, no `texture_replace`, no SPIR-V format table, constants for the switches; ray tracing is slice 14b |
| `rendering_device_graph.cpp`: the parent early exit for slices, separate copy-engine clears, the NVIDIA store-op workaround, rasterization rate maps, compute-pass and group hooks | Not taken: no texture slices, copy-engine clears or discardable attachments (slice 14b); the rest is Metal's |
| `rendering_device_driver_vulkan.cpp`, `rendering_context_driver_vulkan.cpp`: ray query and SPIR-V 1.4, the PowerVR Rogue creation lock, the debug-marker name type, the messenger's object filter, Swappy, the AMD integrated-GPU allocation count | Not taken: ray tracing is slice 14b; Runic creates shaders and pipelines on one thread, names through debug utils only and prints no objects; Swappy is Android's. The AMD flag needs Godot's patch to VMA (`thirdparty/vulkan/patches/0004`), and third-party code is never edited: an open item |
| `shader_rd.cpp`: cached variants loaded in parallel, compressed embedded code | Cached variants: ported with ShaderRD whole (REN-6 checkpoint 1, step 4). Compressed code: not taken, Runic embeds its `.glsl` files as text (D82) |
| `material_storage.cpp`, `mesh_storage.cpp`, `texture_storage.cpp`, `rendering_server.cpp`: texture streaming feedback, `samplerExternalOES` defaults (Runic's default branch already covers it), multimesh, storage-buffer surfaces, decals, `texture_replace`, 3D textures, format validation, the surface decoder's fix, new project settings | Not taken in REN-14: none of these was in the code Runic took; `texture_storage.cpp`'s `texture_replace`, 3D textures and format validation came with Godot's texture storage (REN-6 checkpoint 1, step 5, part 3), `material_storage.cpp`'s `samplerExternalOES` default and the streaming states it gathers with Godot's material storage (part 5), and `mesh_storage.cpp`'s multimesh and storage-buffer surfaces and `rendering_server.cpp`'s surface decoder with its fix with Godot's mesh storage and surface packing (part 6); streaming itself is REN-6 checkpoint 6 |
| `renderer_scene_cull.cpp`: XR projections on the camera, the light culler's cascades, inactive particles | Not taken: XR is excluded; the light culler and particles are slice 14b |
| `material.cpp`: particle animation outside particle billboards, the refraction and proximity-fade fixes, streaming feedback for triplanar | Not taken in REN-14 (the gizmo and label materials used none of them); taken with Godot's material resources (REN-6 checkpoint 1, step 6, part 6) but the streaming feedback, which comes with texture streaming (checkpoint 6) |
| `renderer_compositor_rd.cpp`, `projection.cpp` | Nothing to take: one blit mode here; the combined projection is XR's |
| `ustring.cpp`, `ustring.h`: renames and refactors; `num_scientific` moved to grisu2 (`thirdparty/grisu2`) | Not taken (provisional, Phase B open items): `ShaderStrings` already prints the shortest text that reads back as the same float through `std::format`; the two can differ in notation, never in value |

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| REN-1 | Render device: Godot's RenderingDevice, render graph and Vulkan driver in Runic types behind Source/Boundary/; a swapchain per window; GPU resource names and debug labels; the include check of derived code | A triangle draws, a compute dispatch runs and a resize survives with the Vulkan validation layers clean; derived code includes no other module | **Implemented** (Phase A, slice 2): `RunicRendererTests` (20 tests: `RenderGraphTest.*` on a recording driver; `RenderDevice.*` and `OffscreenScreen.*` on a GPU with validation and synchronization validation clean, skipped without one unless `RUNIC_TEST_REQUIRE_GPU` is set), `programs.runic_client_draws`, `build.boundary_include_*`; run on Intel (Mesa) and NVIDIA, and by hand on Wayland |
| REN-2 | Shaders: Godot's shader language, preprocessor and compiler in Runic types; the built-in GLSL compiled to SPIR-V at build time; a pipeline cache; compiler errors with their line | Every built-in shader compiles at build time; a material shader compiles at run time and a broken one reports its line | **Implemented** (Phase A, slice 3): 37 tests in `RunicRendererTests` (`GlslCompiler.*`, `ShaderTemplate.*`, `ShaderExpression.*`, `ShaderPreprocessor.*`, `ShaderLanguage.*`, `ShaderCompiler.*`, `MaterialShader.*`, `BakedShader.*`, `ShaderReflection.*`, `PipelineCache.*`; the GPU ones with validation clean on Intel (Mesa), NVIDIA and lavapipe), `renderer.shader_bake_reports_errors` and `renderer.shader_bake_names_the_line`, the build itself (the built-in, test and RunicClient shaders are baked) |
| REN-3 | Storage and the scene renderer: meshes, materials, textures, lights and render targets; culling and the Forward+ path; reference scenes rendered by Godot 4.7.2 as the check | A cube on a plane with a sun shadow matches Godot 4.7.2's image of the same scene within the tolerance | **Implemented** (Phase A, slice 4): `SceneRenderer.*` (6 tests: the reference match, culling, material errors and parameters, mesh bounds, render targets) and `DeviceResources.*` (5) in `RunicRendererTests`, with validation clean on Intel (Mesa), NVIDIA and lavapipe; the first lit scene matches Godot's image on 99.997% of the pixels on Intel and NVIDIA and on all of them on lavapipe (the tolerance asks 99%) |
| REN-4 | Debug drawing on the Runic renderer: Core's DebugGeometry (CORE-3) drawn batched with depth-tested and overlay materials; toggled layers; the basic view modes (wireframe, overdraw, unshaded) and the draw counters | Every debug shape and text draws batched in one frame; layers and view modes toggle; the counters show objects, primitives and draw calls | **Implemented** (Phase A, slice 5): `DebugLayerTest.*` (11 tests since slice 11) (shapes and text batched, depth and overlay, opacity, text, cached meshes, a hidden layer, the physics geometry as its own layer (slice 11, for EDT-3), the three view modes, the render info), the render info of the first lit scene in `SceneRenderer.*`, `DeviceResources.DrawsOnlyInsideTheScissor` and `AWireframePipelineDrawsEdges`, `OffscreenScreen.ShowsASceneRendererTarget`; 81 tests in `RunicRendererTests` pass with validation (synchronization included) clean on Intel (Mesa), NVIDIA and lavapipe |
| REN-5 | Presenter into the renderer: the presenter's change lists go straight into storage by RenderInstanceId; instances keep 64-bit positions per cell, with one camera-relative offset per visible cell each frame; no rebase | 50,000 static instances cost nothing per frame unless they change; a 20 km walk shows no jitter and no hitch; the cost per changed instance is measured and recorded | **Implemented** (Phase A, slice 8): `CellOffsets.*` (3) and `Presenter.*` (10) in `Tests/PresenterTests.cpp` pass with validation clean (slice 12 added a mesh instance in its cell 8,600 km out and mirrored, drawing as at the origin); RunicClient's `programs.runic_client_moving` draws the moving entities 20 km out from the RenderFrame alone, and `programs.runic_client_cooked` draws cooked meshes in their cells. Measurements below |
| REN-14 | Godot 4.8: the 4.7.2 to 4.8 changes of every file the Renderer derives from | Each change in the code Runic took is ported or named with its slice; the first lit scene matches Godot 4.8's image within the tolerance | **Implemented** (Phase B, slice 14a): the table above; 7 new tests; the first lit scene against Godot 4.8's image: 100% of the pixels within 8/255 on lavapipe (largest difference 1/255), 99.997% on NVIDIA |
| REN-6 | Godot 4.8's rendering whole, in seven checkpoints (RunicDocs › Godot port map › REN-6) | Each checkpoint's Godot files are ported whole and its reference scenes match Godot 4.8 within the tolerance | **In progress** (Phase B, slice 14b): checkpoint 1, steps 1 to 4 (the device's common types, the driver interface and the Vulkan driver, the device and the graph, ShaderRD and the shader editor's side, whole) and step 5 (the storage: its foundations, Godot's Image in Core with its decompressors, the texture storage's textures and render targets, the material storage, the mesh storage with the surface packing and the utilities, the render scene buffers and data) done; step 6 (the scene renderer, in six parts: the scene shader, the interface and data, the forward renderer's instances, pipelines, lists and shadow passes, the frame, the compositor and the viewports, Godot's material resources) done; step 7 (the checkpoint's reference scenes, in three parts: the texture scene, the material scene, the checkpoint's last files checked whole with the preprocessor's conditions on Godot's Expression) done: checkpoint 1 is done. Checkpoint 2 (scene culling, in six steps, D156, D158): step 1 (the foundations: DynamicBVH and BinSortedArray whole, the math the culling calls bit for bit with Godot 4.8) done; step 2 (the occlusion culling whole on Embree 4.4.0, its scenes built by the pool's threads, D159) done; step 3 (the scene cull's state, on a pair of trees per render cell, D160 to D162) done; the steps are in RunicEngine's `phase-b/README.md` |

## Measurements (REN-5)

Release build (the `shipping` preset), Intel RPL-S integrated GPU, 17 December 2026; `Presenter.*` prints them:

| What | Measured | RunicDocs' estimate |
| --- | --- | --- |
| Presenting a frame of 50,000 shapes that did not change | 0.24 to 0.36 µs (the list's revision is compared; nothing else is read) | "cost nothing" |
| Presenting one changed shape (10,000 moved per frame, 20 frames) | 12.6 to 14.0 ns | 100 to 200 ns, against Godot's 800 to 1,100 ns |
| A 20 km walk in 250 m steps past a post every 100 m (81 frames) | 376 to 396 µs per frame, the slowest 844 to 904 µs, no instance sent again | no rebase, no hitch (the v4 rebase cost 39 ms) |

## Future extensions

- macOS (Metal) and Windows (Direct3D 12) drivers from Godot's (REN-13).
- A transfer queue and async compute, when the scene renderer measures a need.
