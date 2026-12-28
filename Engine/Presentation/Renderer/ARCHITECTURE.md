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

`RenderDevice.hpp`, `RenderDeviceTypes.hpp`, namespace `Runic::Renderer`:

- `RenderDevice::Create(RenderDeviceSpec)` opens Vulkan through the loader found at run time (volk), picks a GPU
  (discrete first, `RUNIC_GPU=<index>` to choose), turns on the validation layer (`Validation`: off, if available —
  the default in debug builds —, required) with synchronization validation, and VK_EXT_debug_utils for object names
  and command labels when the loader offers it. With `spec.window` the device presents to that window.
- Resources: `CreateBuffer`, `UpdateBuffer`, `GetBufferData`, `CreateTexture`, `GetTextureData`, `CreateShader` (SPIR-V
  stages; the layout, `ShaderLayout`, is reflected from them and `GetShaderLayout` returns it), `CreateUniformSet`,
  `CreateRenderPipeline`, `CreateComputePipeline`, `CreateFramebuffer`, `Free`. Handles are typed (`BufferId`,
  `TextureId`…) and carry a generation: a freed handle names nothing. Every description has a `name` that reaches
  tools such as RenderDoc.
- Screens: `CreateScreen(Window&)` (one swapchain per window), `PrepareScreen` (acquire; rebuild after a resize),
  `GetScreenInfo`, `FreeScreen`.
- Lists: one draw list (`DrawListBeginForScreen`, `DrawListBegin`, bind pipeline, uniform set, vertex buffer, push
  constant, draw) or one compute list (bind, push constant, dispatch) open at a time; `BeginLabel`/`EndLabel`.
- Frames: `SwapBuffers` (end, submit, present, start the next frame) and `Flush` (submit and wait for the GPU).
- `Info()` (GPU name, API version, kind, validation and labels on, pipeline cache bytes loaded) and
  `ValidationMessages()` (errors and warnings the layer reported; each is also logged).
- The pipeline cache (REN-2): `RenderDeviceSpec::pipelineCachePath` names the file; `Create` loads it when its header
  (Godot's: size, hash, vendor, device, driver version, the pipeline cache UUID) matches this GPU and driver and ignores
  it otherwise; `SavePipelineCache()` writes it, and so does the destructor.
- `BakedShader.hpp` (REN-2): `BakedShader`, `BakedVariant`, `BakedStage`, what a header written by
  `runic_renderer_bake_shader` defines: SPIR-V per variant, `Find(defines)` and `Spec(defines)` for `CreateShader`.

The build-time half is CMake: `runic_renderer_bake_shader(<target> NAME SOURCE HEADER NAMESPACE [VARIANTS]
[INCLUDE_DIRS])` (the module's `CMakeLists.txt`) runs the bake tool, `runic-shader-bake` (`Bake/`), on a GLSL file in
Godot's format when the target builds and writes a header of SPIR-V; a GLSL error fails the build with its file and
line. The module bakes its built-in shaders (`Source/Shaders/BuiltIn/`) for itself; programs bake theirs.

REN-4 adds a pipeline's `wireframe` state and a draw list's scissor (`DrawListEnableScissor`,
`DrawListDisableScissor`; Godot's `draw_list_enable_scissor`) for the view modes and an overlay's clipped widgets.

REN-3 adds to the device what the scene renderer needs, Godot's RenderingDevice features: texture types (2D, 2D
array, 3D, cube), layers, mipmaps and views (`CreateTextureView`, an sRGB view of RGBA8 memory or a slice),
`UpdateTexture`, `GetTextureSpec`, samplers (`CreateSampler`, comparison included), uniforms of samplers, textures and
arrays of them, index buffers and `DrawListDrawIndexed`, several vertex buffers (`DrawListBindVertexBuffers`, vertex
attributes with their binding, stride and frequency), depth attachments with their own load and clear value, a draw
region, pipeline states (front face, depth compare, depth clamp and bias, color blending) and specialization constants.

`SceneRenderer.hpp`, `SceneTypes.hpp` (REN-3): one `SceneRenderer` on a device holds what Godot reaches through the
RenderingServer and its RSG globals (the renderer context):

- Materials: `CreateMaterialShader` (a spatial shader in Godot's shading language; a broken one fails with
  `path:line: message`), `CreateMaterial`, `SetMaterialParameter` (a `ShaderValue` checked against the uniform's type).
- `CreateTexture2D` (RGBA8 images), `CreateMesh` (surfaces from Godot's arrays, packed as Godot packs them),
  `GetMeshAABB`.
- The scene: `CreateInstance` (a mesh and a transform), `SetInstanceTransform`, `SetInstanceMaterialOverride`,
  `CreateDirectionalLight` (orthogonal shadow), `SetLightTransform`, `SetEnvironment` (background color, ambient color,
  the linear tonemapper).
- `CreateRenderTarget`, `GetRenderTargetTexture`, `Render(target, CameraSpec)` (recorded into the device's frame),
  `LastRenderStats` (visible and culled instances, shadow casters, Godot's render info), `Free`.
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

Material shaders (code in Godot's shading language) compile at run time inside the module (`Source/Shaders/`,
`CompileMaterialShader`): REN-2 builds and tests the path with a test template; REN-3's scene renderer is its first
user and brings the real templates and identifier actions. A material that does not parse reports its file (an
`#include`d file when the error is there) and line.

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
  SPIR-V, Vulkan 1.1 and SPIR-V 1.3, no optimizer; initialized once per process) and SPIRV-Reflect (layouts).
- The pipeline cache: one `VkPipelineCache` per device, every pipeline created through it.
- Frames in flight (`framesInFlight`, 2 by default): a command pool, command buffer and fence per frame; the
  frame's staging buffers (one per upload in Stage A) are freed only after its fence.
- The render passes, one per framebuffer format and load action, kept for the device's life (every pass carries the
  same external dependency, so a pipeline made for a format draws into a screen of that format too).
- Swapchains: one per screen, rebuilt when the window's drawable size changes or Vulkan reports it out of date.
- The storage (REN-3, `Source/Storage/`): Godot's default textures and samplers, textures, materials (their uniform
  buffers and texture sets, compiled through the scene shader's template), meshes (vertex and index buffers in Godot's
  packed format, bounds), render targets.
- The debug layer (REN-4, `Source/Scene/`): one vertex buffer per batch and primitive refilled each frame from the
  DebugGeometry (positions and colors uploaded as they are), the text's quads with an 8×8 bitmap font, the cached
  debug meshes uploaded when the library's revision changes, the debug materials (Godot's gizmo materials: unshaded,
  vertex color, one with depth test and one without), the overdraw material and the blit to a screen.
- The presenter (REN-5, `Source/Scene/`): the map from `RenderInstanceId` to the instance it made, each shape as it
  was last applied, the last revision applied, the unit meshes per shape kind, the capsule meshes per size and the
  materials per color; and `CellOffsets`, the offset of each cell a frame uses.
- The scene renderer (REN-3, `Source/Scene/`): the handles of `SceneRenderer` (shaders, materials, instances, lights),
  the frustum culling of the view and of the sun's shadow (`SceneCull`), the scene shader with its variants and
  pipelines (`SceneShaderForwardClustered`), the scene data, the render buffers per render target, the directional
  shadow atlas, Godot's Forward+ passes and their uniform sets, the DFG lookup texture and the tonemapper
  (`RenderForwardClustered`).

## Does not own

- The window, its events and its surface's lifetime rules (Runic::Window; the device destroys the surface it was
  given before the window closes, as the Window contract asks).
- Assets (textures and meshes come in as data; loading them is the caller's), the render thread (REN-5), the
  presenter's change lists (REN-5). Global shader uniforms (an empty buffer is bound) and the shader editor's code
  completion (EDT). Omni and spot lights, sky, fog, GI, decals, particles, reflection probes, lightmaps and the post
  effects (REN-6); the parallel-split directional shadows (REN-6).

## Allowed dependencies

Runic::Core, Runic::Math (public); Runic::Window (private, only from `Source/Boundary/`); Vulkan-Headers, volk, the
Vulkan Memory Allocator, glslang and SPIRV-Reflect (private); font8x8 (private, public domain: the 8×8 bitmap font
of the debug text, REN-4). Runic::Assets is allowed by the catalog and used from REN-3.

## Forbidden dependencies

Flecs, Jolt, the Simulation and every domain module: presentation reads only the extracted RenderFrame (from REN-5).
No Vulkan, volk, VMA, glslang or SPIRV-Reflect type in `Public/`. Derived code (everything in `Source/` outside `Boundary/`) includes no other
module but Core and Math: `_runic_check_boundary_includes` fails configure otherwise.

## Threading and tick model

One thread owns a device and calls every function: the main thread in Stage A (the threading page's P2), REN-5's
presenter included (`PresentShapes` runs on that thread, between frames). The
device never reads the wall clock. `GetBufferData`, `GetTextureData`, `Flush`, `FreeScreen`, a swapchain rebuild and the
wait at the start of a frame (for the frame `framesInFlight` frames back) are the only waits for the GPU.
The shader code holds no shared mutable state: a preprocessor, parser or compiler object belongs to one thread, and
several threads may each compile their own (the built-in tables are built once, thread-safely; glslang is initialized
once per process). Compiling never touches the device. A `SceneRenderer` belongs to its device's thread: every call,
`Render` included, is made there; `Render` records into the device's frame and waits for nothing.

## Data ownership

Descriptions are copied at creation (SPIR-V included). A baked shader's SPIR-V is the program's read-only data; a
material's compile result owns its SPIR-V until `CreateShader` copies it. Readbacks return new byte vectors. `initialData` and
`UpdateBuffer` data are copied into staging memory at once; the copy into the buffer runs before the frame's later
commands that use it, ordered by the graph. The scene renderer copies what it is given (mesh arrays into GPU buffers,
images into textures, parameters into the material), and a material keeps its shader alive while it uses it.

## Integration points

- RunicClient (Engine/Programs) creates a device and a SceneRenderer for its window (`DebugSceneLayer`, slice 5): a
  lit scene with the debug shapes over it, rendered to a target and blitted to the screen, the development overlay
  drawn into the same screen list, so a run shows the device, the swapchain, resizing, the scene, the debug layers and
  the view modes working; with no Vulkan GPU it logs why and runs on (`programs.runic_client_draws`).
- The development overlay (DEV-1, Runic::DevOverlay) bakes its shader with `runic_renderer_bake_shader` (REN-2), draws
  through the RenderDevice, and toggles the debug layers and view modes through `SceneRenderer`.
- REN-3's reference scenes (`Tests/References/`): a Godot project per scene that the official Godot 4.8 binary
  renders (`render_reference.sh`, on lavapipe under an X server such as Xvfb), writing the reference image, its raw
  pixels and `scene.txt`, every number the Runic test builds the same scene from. The match is 99% of the pixels
  within 8/255 on every channel (the owner's tolerance, 2026-12-11).
- REN-4 draws debug geometry through the scene renderer; REN-5 feeds it the presenter's change lists: a client
  program reads the newest RenderFrame (Core's `RenderFrameExchange`), calls `PresentShapes(frame.shapes)` and
  `Render` with the frame's camera, its origin the frame's; reading frames on a render thread of its own comes with
  the package that moves rendering there (an open item); REN-6 adds Godot's other lights and effects to the same passes.

## Godot-derived code

| Kept from Godot | Left for later rungs (Stage A) |
| --- | --- |
| The graph's algorithm: usages, trackers, adjacency, levels, the priority order inside a level, grouped barriers, labels per level with the kind of work | Texture slices and partial coverage, discardable attachments, secondary command buffers and the split swapchain command buffer, ray tracing and acceleration structures, timestamps, driver callbacks, workarounds |
| The device: handle owners, deferred frees per frame, staging buffers for uploads and downloads, draw and compute lists, `screen_prepare_for_drawing`, `swap_buffers`, frames in flight | Transfer workers, linear uniform set pools, vertex formats as objects, multiview, VRS, breadcrumbs |
| The driver interface and the Vulkan driver, whole (REN-6 checkpoint 1, step 2): the context, the device and its extensions, VMA, buffers (dynamic and persistent ones too), textures and their shared slices, samplers, vertex formats, barriers, fences and semaphores, queues and pools, swap chains, shaders from Godot's container with re-spirv, uniform sets and their linear pools, transfers, render passes and subpasses, pipelines and their cache, compute, ray tracing, timestamps, labels, breadcrumbs and the device fault report | Android's Swappy and pre-rotation (Godot compiles them only on Android); the device's use of the rest (step 3) |
| The storage and the scene renderer (REN-3): Godot's default textures and samplers, texture and render target storage, material storage with the scene shader's ShaderData and MaterialData, mesh storage with Godot's vertex packing, the directional light and its shadow atlas, the render scene data and buffers, RenderForwardClustered's render lists, depth prepass, opaque and shadow passes, the scene shader unchanged, the DFG integration, the tonemapper | RendererSceneCull's BVH (a frustum test per instance stands for it), the parallel-split shadows, omni and spot lights with the cluster builder (an empty cluster buffer is bound), the ubershader and background pipeline compiles, MSAA, decals, GI, sky, fog, particles, multimesh, skeletons and blend shapes, LODs, occlusion culling, the material's next pass, the alpha-scissor path (transparent materials draw from REN-4) |
| The debug drawing (REN-4): the editor gizmos' material settings (unshaded, vertex color as albedo in sRGB, transparency, `no_depth_test` for the overlay), the alpha pass for transparent elements sorted back to front, Godot's overdraw material and its black clear, the unshaded mode (no lights, an ambient light of 1), the wireframe raster state, the render info counted per render list, the blit to a screen | Godot's other 25 view modes (lighting, normal buffer, GI and the cluster views), its MSDF text for labels (the Text module's; a bitmap font stands for it), gizmo handles and picking (the editor's), thick lines as quads |
| The shading language (REN-2): the preprocessor, the parser with its constant folding, built-ins and warnings, the GLSL compiler, ShaderRD's templates and variants, glslang's settings, the reflection of uniform sets and push constants, the pipeline cache's header | The editor's code completion, global shader uniforms, ShaderRD's shader cache on disk and its groups, the SPIR-V container formats of other drivers, the shader include resource (a loader the caller gives stands for it) |

One change from Godot's algorithm: a buffer's first use in a frame graph that knows no earlier use (usage none) adds
no barrier, since there is nothing to wait for (textures still get their layout transition).

Changes in the shader code (REN-2), each a bug or a dependency Godot has and Runic does not:

- The preprocessor's `#if` evaluates 64-bit integers with Godot Expression's operator priorities (`ShaderExpression`),
  instead of Godot's Expression over Variants; Godot's tokenizer loses `^` and `~` (it breaks out of its switch
  without returning the token), here they work. Floating-point conditions are refused, as Godot refuses them.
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
- The normal-roughness texture's best-fit normals and the area lights' LTC tables are bound as default textures: only
  the passes later rungs add (REN-6) read them.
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
- **Left for step 3:** the device still keeps Phase A's shader layout from `Shaders/ShaderReflection.cpp` (the part of
  `rendering_shader_container` that slice 2 ported) for its uniform sets and pipelines, next to the container's own
  reflection. Step 3's `rendering_device` takes the container's reflection, as Godot's `shader_create_from_bytecode`
  does, and that file goes; the device's other Phase A shapes (`RenderPipelineSpec`, the screens' image count, which
  Godot's driver does not report, so the device records the count it asked for) go with it.
- **Check:** the step adds no test of its own; the device, graph and scene tests run on Godot's driver, with the GPU
  and the validation layer required. `Tests/RecordingDriver.hpp` implements the whole interface.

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
| `rendering_device.cpp`: multisample textures must be 2D, the nearest supported sample count; `texture_storage.cpp`: the nearest supported MSAA | Not taken: no MSAA yet (slice 14b) |
| `rendering_device.cpp`: a compute pipeline with another push-constant size invalidates every bound set | Not taken: Runic's compute list keeps no bound-set state to invalidate |
| `rendering_device.cpp`: storage use of index buffers, the bound uniforms kept for `texture_replace`, the verbose image-format check, the graph's reorder and barrier switches from project settings, ray tracing | Not taken: Runic has one buffer kind, no `texture_replace`, no SPIR-V format table, constants for the switches; ray tracing is slice 14b |
| `rendering_device_graph.cpp`: the parent early exit for slices, separate copy-engine clears, the NVIDIA store-op workaround, rasterization rate maps, compute-pass and group hooks | Not taken: no texture slices, copy-engine clears or discardable attachments (slice 14b); the rest is Metal's |
| `rendering_device_driver_vulkan.cpp`, `rendering_context_driver_vulkan.cpp`: ray query and SPIR-V 1.4, the PowerVR Rogue creation lock, the debug-marker name type, the messenger's object filter, Swappy, the AMD integrated-GPU allocation count | Not taken: ray tracing is slice 14b; Runic creates shaders and pipelines on one thread, names through debug utils only and prints no objects; Swappy is Android's. The AMD flag needs Godot's patch to VMA (`thirdparty/vulkan/patches/0004`), and third-party code is never edited: an open item |
| `shader_rd.cpp`: cached variants loaded in parallel, compressed embedded code | Not taken: no shader cache on disk (slice 14b); Runic embeds its shaders as text |
| `material_storage.cpp`, `mesh_storage.cpp`, `texture_storage.cpp`, `rendering_server.cpp`: texture streaming feedback, `samplerExternalOES` defaults (Runic's default branch already covers it), multimesh, storage-buffer surfaces, decals, `texture_replace`, 3D textures, format validation, the surface decoder's fix, new project settings | Not taken: none of these is in the code Runic took; streaming is REN-6 checkpoint 6 |
| `renderer_scene_cull.cpp`: XR projections on the camera, the light culler's cascades, inactive particles | Not taken: XR is excluded; the light culler and particles are slice 14b |
| `material.cpp`: particle animation outside particle billboards, the refraction and proximity-fade fixes, streaming feedback for triplanar | Not taken: the gizmo and label materials use none of them |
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
| REN-6 | Godot 4.8's rendering whole, in seven checkpoints (RunicDocs › Godot port map › REN-6) | Each checkpoint's Godot files are ported whole and its reference scenes match Godot 4.8 within the tolerance | **In progress** (Phase B, slice 14b): checkpoint 1, step 1 (the device's common types) done; the steps are in RunicEngine's `phase-b/README.md` |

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
