# Runic::Renderer — module contract

Group: Presentation · Headless: **no** · Target: `Runic::Renderer` (`runic_renderer`) · Packages: REN-1 (then REN-2 to
REN-13)

Source: RunicDocs › Architecture › Repositories, build targets and processes (Engine modules: Runic::Renderer);
Godot-derived code (Engine) (The boundary of every derived module; What we take); Standalone runtime and editor
(Engine); Concurrency and names (threads that touch the GPU); Modules, work packages and the implementation contract
(REN-1); Development › Slice 2 · Render device. Status: **REN-1 implemented** (Phase A, slice 2). The folder map and the
Origin table are in [README.md](README.md); the package is
[RunicEngine#204](https://github.com/PedroVicente98/RunicEngine/issues/204).

## Purpose

The Engine's renderer: Godot 4.7.2's rendering code, copied once and rewritten in Runic types, rung by rung. REN-1 is
the first rung, the **render device**: Godot's RenderingDevice, its render graph and its Vulkan driver. Everything the
later rungs (shaders, storage, the scene renderer, effects, the canvas) draw goes through it.

## Public API

`RenderDevice.hpp`, `RenderDeviceTypes.hpp`, namespace `Runic::Renderer`:

- `RenderDevice::Create(RenderDeviceSpec)` opens Vulkan through the loader found at run time (volk), picks a GPU
  (discrete first, `RUNIC_GPU=<index>` to choose), turns on the validation layer (`Validation`: off, if available —
  the default in debug builds —, required) with synchronization validation, and VK_EXT_debug_utils for object names
  and command labels when the loader offers it. With `spec.window` the device presents to that window.
- Resources: `CreateBuffer`, `UpdateBuffer`, `GetBufferData`, `CreateTexture`, `GetTextureData`, `CreateShader` (SPIR-V
  plus the uniform set layout the caller describes until REN-2 reflects it), `CreateUniformSet`,
  `CreateRenderPipeline`, `CreateComputePipeline`, `CreateFramebuffer`, `Free`. Handles are typed (`BufferId`,
  `TextureId`…) and carry a generation: a freed handle names nothing. Every description has a `name` that reaches
  tools such as RenderDoc.
- Screens: `CreateScreen(Window&)` (one swapchain per window), `PrepareScreen` (acquire; rebuild after a resize),
  `GetScreenInfo`, `FreeScreen`.
- Lists: one draw list (`DrawListBeginForScreen`, `DrawListBegin`, bind pipeline, uniform set, vertex buffer, push
  constant, draw) or one compute list (bind, push constant, dispatch) open at a time; `BeginLabel`/`EndLabel`.
- Frames: `SwapBuffers` (end, submit, present, start the next frame) and `Flush` (submit and wait for the GPU).
- `Info()` (GPU name, API version, kind, validation and labels on) and `ValidationMessages()` (errors and warnings the
  layer reported; each is also logged).

## Owns

- The Vulkan instance, the debug messenger, the GPU choice, the device and its graphics-and-present queue.
- Every GPU object the device creates, its memory (VMA) and its deferred destruction: an object freed during a frame
  is destroyed when the GPU has finished every frame that could use it.
- The render graph: every command is recorded into it, never straight into a command buffer. It links each command to
  the commands before it that touch the same resources, computes the barriers (stages, access, image layouts), sorts
  the commands into levels and issues one grouped barrier per level, as Godot's does.
- Frames in flight (`framesInFlight`, 2 by default): a command pool, command buffer and fence per frame; the
  frame's staging buffers (one per upload in Stage A) are freed only after its fence.
- The render passes, one per framebuffer format and load action, kept for the device's life (every pass carries the
  same external dependency, so a pipeline made for a format draws into a screen of that format too).
- Swapchains: one per screen, rebuilt when the window's drawable size changes or Vulkan reports it out of date.

## Does not own

- The window, its events and its surface's lifetime rules (Runic::Window; the device destroys the surface it was
  given before the window closes, as the Window contract asks).
- Shader compilation and reflection (REN-2), textures from assets, meshes, materials and the scene renderer (REN-3 on),
  the render thread (REN-5).

## Allowed dependencies

Runic::Core, Runic::Math (public); Runic::Window (private, only from `Source/Boundary/`); Vulkan-Headers, volk and the
Vulkan Memory Allocator (private). Runic::Assets is allowed by the catalog and used from REN-3.

## Forbidden dependencies

Flecs, Jolt, the Simulation and every domain module: presentation reads only the extracted RenderFrame (from REN-5).
No Vulkan, volk or VMA type in `Public/`. Derived code (everything in `Source/` outside `Boundary/`) includes no other
module but Core and Math: `_runic_check_boundary_includes` fails configure otherwise.

## Threading and tick model

One thread owns a device and calls every function; until REN-5 it is the main thread (the threading page's P2). The
device never reads the wall clock. `GetBufferData`, `GetTextureData`, `Flush`, `FreeScreen`, a swapchain rebuild and the
wait at the start of a frame (for the frame `framesInFlight` frames back) are the only waits for the GPU.

## Data ownership

Descriptions are copied at creation (SPIR-V included). Readbacks return new byte vectors. `initialData` and
`UpdateBuffer` data are copied into staging memory at once; the copy into the buffer runs before the frame's later
commands that use it, ordered by the graph.

## Integration points

- RunicClient (Engine/Programs) creates a device for its window and draws a triangle with a shifting tint every frame
  (`TriangleLayer`), so a run shows the device, the swapchain and resizing working; with no Vulkan GPU it logs why
  and runs on (`programs.runic_client_draws`).
- REN-2 adds SPIR-V reflection and the build-time shader compiler; REN-3 adds samplers, sampled textures, index
  buffers, depth and the storage; REN-5 moves the device to the render thread.

## Godot-derived code

| Kept from Godot | Left for later rungs (Stage A) |
| --- | --- |
| The graph's algorithm: usages, trackers, adjacency, levels, the priority order inside a level, grouped barriers, labels per level with the kind of work | Texture slices and partial coverage, discardable attachments, secondary command buffers and the split swapchain command buffer, ray tracing and acceleration structures, timestamps, driver callbacks, workarounds |
| The device: handle owners, deferred frees per frame, staging buffers for uploads and downloads, draw and compute lists, `screen_prepare_for_drawing`, `swap_buffers`, frames in flight | Transfer workers, the pipeline cache, linear uniform set pools, vertex formats as objects, multiview, VRS, breadcrumbs |
| The Vulkan driver: the context (instance, messenger, GPU list), VMA, render passes and framebuffers, the swapchain with a present semaphore per image | Pipeline cache, dynamic buffers, immutable samplers, device fault reports, Swappy, every platform but Linux |

One change from Godot's algorithm: a buffer's first use in a frame graph that knows no earlier use (usage none) adds
no barrier, since there is nothing to wait for (textures still get their layout transition).

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| REN-1 | Render device: Godot's RenderingDevice, render graph and Vulkan driver in Runic types behind Source/Boundary/; a swapchain per window; GPU resource names and debug labels; the include check of derived code | A triangle draws, a compute dispatch runs and a resize survives with the Vulkan validation layers clean; derived code includes no other module | **Implemented** (Phase A, slice 2): `RunicRendererTests` (20 tests: `RenderGraphTest.*` on a recording driver; `RenderDevice.*` and `OffscreenScreen.*` on a GPU with validation and synchronization validation clean, skipped without one unless `RUNIC_TEST_REQUIRE_GPU` is set), `programs.runic_client_draws`, `build.boundary_include_*`; run on Intel (Mesa) and NVIDIA, and by hand on Wayland |

## Future extensions

- macOS (Metal) and Windows (Direct3D 12) drivers from Godot's (REN-13).
- A transfer queue and async compute, when the scene renderer measures a need.
