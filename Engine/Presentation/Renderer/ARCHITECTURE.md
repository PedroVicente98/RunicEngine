# Runic::Renderer — module contract

Group: Presentation · Headless: **no** · Target: `Runic::Renderer` (`runic_renderer`) · Packages: REN-1, REN-2 (then
REN-3 to REN-13)

Source: RunicDocs › Architecture › Repositories, build targets and processes (Engine modules: Runic::Renderer);
Godot-derived code (Engine) (The boundary of every derived module; What we take); Standalone runtime and editor
(Engine); Concurrency and names (threads that touch the GPU); Modules, work packages and the implementation contract
(REN-1, REN-2); Development › Slice 2 · Render device, Slice 3 · Shaders. Status: **REN-1 implemented** (Phase A, slice
2); **REN-2 implemented** (Phase A, slice 3). The folder map and the Origin table are in [README.md](README.md); the
packages are [RunicEngine#204](https://github.com/PedroVicente98/RunicEngine/issues/204) and
[RunicEngine#205](https://github.com/PedroVicente98/RunicEngine/issues/205).

## Purpose

The Engine's renderer: Godot 4.7.2's rendering code, copied once and rewritten in Runic types, rung by rung. REN-1 is
the first rung, the **render device**: Godot's RenderingDevice, its render graph and its Vulkan driver. Everything the
later rungs (storage, the scene renderer, effects, the canvas) draw goes through it. REN-2 is the second, the
**shaders**: Godot's shading language (its preprocessor, parser and GLSL compiler), GLSL to SPIR-V, the layout a
shader declares read from its SPIR-V, the pipeline cache, and the built-in GLSL compiled at build time.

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

## Does not own

- The window, its events and its surface's lifetime rules (Runic::Window; the device destroys the surface it was
  given before the window closes, as the Window contract asks).
- Textures from assets, meshes, materials and the scene renderer with its shader templates (REN-3 on), the render
  thread (REN-5). Global shader uniforms (Godot's material storage) and the shader editor's code completion (EDT).

## Allowed dependencies

Runic::Core, Runic::Math (public); Runic::Window (private, only from `Source/Boundary/`); Vulkan-Headers, volk, the
Vulkan Memory Allocator, glslang and SPIRV-Reflect (private). Runic::Assets is allowed by the catalog and used from
REN-3.

## Forbidden dependencies

Flecs, Jolt, the Simulation and every domain module: presentation reads only the extracted RenderFrame (from REN-5).
No Vulkan, volk, VMA, glslang or SPIRV-Reflect type in `Public/`. Derived code (everything in `Source/` outside `Boundary/`) includes no other
module but Core and Math: `_runic_check_boundary_includes` fails configure otherwise.

## Threading and tick model

One thread owns a device and calls every function; until REN-5 it is the main thread (the threading page's P2). The
device never reads the wall clock. `GetBufferData`, `GetTextureData`, `Flush`, `FreeScreen`, a swapchain rebuild and the
wait at the start of a frame (for the frame `framesInFlight` frames back) are the only waits for the GPU.
The shader code holds no shared mutable state: a preprocessor, parser or compiler object belongs to one thread, and
several threads may each compile their own (the built-in tables are built once, thread-safely; glslang is initialized
once per process). Compiling never touches the device.

## Data ownership

Descriptions are copied at creation (SPIR-V included). A baked shader's SPIR-V is the program's read-only data; a
material's compile result owns its SPIR-V until `CreateShader` copies it. Readbacks return new byte vectors. `initialData` and
`UpdateBuffer` data are copied into staging memory at once; the copy into the buffer runs before the frame's later
commands that use it, ordered by the graph.

## Integration points

- RunicClient (Engine/Programs) creates a device for its window and draws a triangle with a shifting tint every frame
  (`TriangleLayer`), so a run shows the device, the swapchain and resizing working; with no Vulkan GPU it logs why
  and runs on (`programs.runic_client_draws`).
- RunicClient bakes its triangle's GLSL with `runic_renderer_bake_shader` (REN-2).
- REN-3 adds samplers, sampled textures (uniform sets of them: layouts already name them), index buffers, depth, the
  storage, and the scene renderer's templates on `CompileMaterialShader`; REN-5 moves the device to the render thread.

## Godot-derived code

| Kept from Godot | Left for later rungs (Stage A) |
| --- | --- |
| The graph's algorithm: usages, trackers, adjacency, levels, the priority order inside a level, grouped barriers, labels per level with the kind of work | Texture slices and partial coverage, discardable attachments, secondary command buffers and the split swapchain command buffer, ray tracing and acceleration structures, timestamps, driver callbacks, workarounds |
| The device: handle owners, deferred frees per frame, staging buffers for uploads and downloads, draw and compute lists, `screen_prepare_for_drawing`, `swap_buffers`, frames in flight | Transfer workers, linear uniform set pools, vertex formats as objects, multiview, VRS, breadcrumbs |
| The Vulkan driver: the context (instance, messenger, GPU list), VMA, render passes and framebuffers, the swapchain with a present semaphore per image | Dynamic buffers, immutable samplers, device fault reports, Swappy, every platform but Linux |
| The shading language (REN-2): the preprocessor, the parser with its constant folding, built-ins and warnings, the GLSL compiler, ShaderRD's templates and variants, glslang's settings, the reflection of uniform sets and push constants, the pipeline cache's header | The editor's code completion, global shader uniforms, ShaderRD's shader cache on disk and its groups, the SPIR-V container formats of other drivers, specialization constants and vertex input reflection, the shader include resource (a loader the caller gives stands for it) |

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

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| REN-1 | Render device: Godot's RenderingDevice, render graph and Vulkan driver in Runic types behind Source/Boundary/; a swapchain per window; GPU resource names and debug labels; the include check of derived code | A triangle draws, a compute dispatch runs and a resize survives with the Vulkan validation layers clean; derived code includes no other module | **Implemented** (Phase A, slice 2): `RunicRendererTests` (20 tests: `RenderGraphTest.*` on a recording driver; `RenderDevice.*` and `OffscreenScreen.*` on a GPU with validation and synchronization validation clean, skipped without one unless `RUNIC_TEST_REQUIRE_GPU` is set), `programs.runic_client_draws`, `build.boundary_include_*`; run on Intel (Mesa) and NVIDIA, and by hand on Wayland |
| REN-2 | Shaders: Godot's shader language, preprocessor and compiler in Runic types; the built-in GLSL compiled to SPIR-V at build time; a pipeline cache; compiler errors with their line | Every built-in shader compiles at build time; a material shader compiles at run time and a broken one reports its line | **Implemented** (Phase A, slice 3): 37 tests in `RunicRendererTests` (`GlslCompiler.*`, `ShaderTemplate.*`, `ShaderExpression.*`, `ShaderPreprocessor.*`, `ShaderLanguage.*`, `ShaderCompiler.*`, `MaterialShader.*`, `BakedShader.*`, `ShaderReflection.*`, `PipelineCache.*`; the GPU ones with validation clean on Intel (Mesa), NVIDIA and lavapipe), `renderer.shader_bake_reports_errors` and `renderer.shader_bake_names_the_line`, the build itself (the built-in, test and RunicClient shaders are baked) |

## Future extensions

- macOS (Metal) and Windows (Direct3D 12) drivers from Godot's (REN-13).
- A transfer queue and async compute, when the scene renderer measures a need.
