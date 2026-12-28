# Runic::DevOverlay — module contract

Group: Presentation · Headless: **no** · Development builds only · Target: `Runic::DevOverlay` (`runic_devoverlay`) ·
Packages: DEV-1 (DEV-2 to DEV-4 later)

Source: RunicDocs › Architecture › Repositories, build targets and processes (Engine modules: Runic::DevOverlay);
Application and LayerStack (Engine) (`OnDevUI`, the overlays of a client); Debug drawing (Engine) (the debug layers
and the overlay, step 10); Render data, extraction and world UI (Debug layers come first); Tools (Engine) (Debug
layers, Renderer view modes); Client runtime (Development builds); Modules, work packages and the implementation
contract (DEV-1, DEV-4); Tools (Engine) (CPU timeline per thread). Status: **DEV-1 implemented** (Phase A, slice 5);
**DEV-4 implemented** (Phase A, slice 6: the trace window). The folder map is [README.md](README.md); the packages are
[RunicEngine#208](https://github.com/PedroVicente98/RunicEngine/issues/208) and
[RunicEngine#276](https://github.com/PedroVicente98/RunicEngine/issues/276).

## Purpose

The development overlay: Dear ImGui drawn over a client's screen in development builds. It shows the debug layer
toggles, the view modes and the renderer's counters, and gives every layer of the stack a place to draw its own
development UI (`Layer::OnDevUI`). Later packages add its pages (metrics and input, DEV-2), the command console
(DEV-3) and the CPU trace (DEV-4). It never ships.

## Public API

Namespace `Runic::DevOverlay`. No ImGui type appears in a public header.

| Header | Holds |
| --- | --- |
| `DevOverlayLayer.hpp` | `kScancodeF1`, `kScancodeF2`, `kScancodeF3`; `kDefaultWidth`, `kDefaultHeight`; `DevOverlaySpec` (device, screen, size without a screen, SceneRenderer, the CPU timeline, the toggle, debug-shapes and view-mode keys, visible); `DevOverlayFrame` (layers whose OnDevUI ran, the trace window's threads and zones, draw commands, vertices); `DevOverlayLayer` (`OnAttach`, `OnDetach`, `OnEvent`, `OnUpdate`, `Record` (on the screen, or on a framebuffer of a given format), `SetScreen`, `SetVisible`, `IsVisible`, `ToggleDebugLayer`, `NextViewMode`, `LastFrame`) |
| `DevOverlayLayer.hpp` (behavior, 18 December 2026) | Every overlay window stays inside the screen and no larger than it; the page fits its content; the trace window shows one frame for half a second (no flicker), with Pause; it spans the frame's work (Whole frame shows the wait for the display too) under a millisecond ruler, the threads' names in a column, and lists every zone in a table (start, time, share of the frame); each debug layer's switch says on hover what fills it |

A program pushes the layer with `PushOverlay`, above every layer, so its `OnUpdate` runs last: it opens the ImGui
frame, draws its page, calls `OnDevUI` on every layer bottom to top (`LayerContext::ForEachLayer`, DEV-1's addition to
Application) and closes the frame. The program's renderer then opens the screen's draw list, draws the scene (or blits
it, `SceneRenderer::BlitRenderTargetToScreen`) and calls `Record`, which draws the UI over it.

- **Keys** (scancodes, so the layout does not move them): F1 shows and hides the overlay; F2 shows and hides the
  Shapes debug layer; F3 cycles the view mode (Normal, Unshaded, Wireframe, Overdraw). They work while the overlay is
  hidden (F1 brings it back) and are handled: they go no further down the stack.
- **Input**: every input event reaches ImGui; one ImGui wants (the mouse over its window, the keyboard while a field
  has focus, text while a field takes it) is handled and stops at the overlay. ImGui decides at the start of a frame,
  so the event after the one that moved the mouse over its window is the first it takes. Hidden, it takes nothing.
- **Size**: the UI takes the spec's screen's size in pixels; mouse positions are window pixels (AppEvents). Without a
  screen (a texture, or no device): the spec's size, 1280 by 720 unless set.
- **The page** ("Runic"): the frame time, the debug layer toggles (one per `Renderer::DebugLayer`, each named in
  the overlay; a layer without a name fails to compile: Shapes, and since slice 11 Physics geometry), the view mode, and the SceneRenderer's last render
  info (visible, culled, shadow casters; objects, primitives and draw calls of the visible, shadow and debug passes;
  debug vertices). Without a SceneRenderer, the frame time only.
- **The trace window** ("Trace", DEV-4): with a `Core::CpuTimeline` in the spec, each update first ends the timeline's
  frame (`EndFrame`), so the window shows the application frame before it: a row per thread that joined the timeline
  (the main thread, the worker pool's workers), a line per zone depth, each zone a bar across the span shown (the
  longest stretch of work, `Detail::WorkSpan`, or the whole frame), under a millisecond ruler, coloured by its name, labelled where it is wide enough and named with its time on hover; zones a thread could not
  keep are counted on its row. Under the bars, a table lists every zone of the frame by thread and start, with its
  start, time and share of the frame. The window stands for the Metrics dock's trace window of RunicDocs (Tools) until the
  editor has that dock (EDT-2). Without a timeline, no window. The geometry is `Source/Overlay/TraceLayout`
  (`Detail::LayOutTrace`, `WorkSpan`, `RulerTicks`, `ListZones`), tested without ImGui.

## Owns

- ImGui's context (one per overlay), its style and its font atlas.
- ImGui's renderer on the RenderDevice: ImGui's texture requests (create, update, destroy: ImGui 1.92's protocol), one
  vertex and one index buffer grown as needed and refilled each frame, a pipeline per screen format, a scissor per
  command; its shader (`dev_overlay.glsl`, ImGui's Vulkan backend's inputs and math in the Renderer's GLSL format).
  Since the Renderer's REN-6 step 3 it calls Godot's device API: a vertex format of ImGui's vertex (three attributes of
  one interleaved binding), and an index array per command (Godot draws an index array whole), freed at the next
  upload; the screen is the main window's (`kMainWindowId`).
- AppEvents into ImGui's input queue, keys by USB HID usage.

## Does not own

- The debug layers, the view modes and the counters: the Renderer's (REN-4); the overlay calls `SceneRenderer`.
- What a layer draws in `OnDevUI`: the layer's.
- The window and its events (Window), the screen and its frame (the program, through the RenderDevice).
- The RunicEditor's ImGui (EDT-1): the editor has its own context, docking and viewports.

## Allowed dependencies

Runic::Application and Runic::Renderer (public: the layer and the spec's types); Dear ImGui (private, pinned in
`cmake/Dependencies.cmake`, marked presentation and development). Runic::Window is allowed by the row; DEV-1 needs it
only in its tests.

## Forbidden dependencies

Every module that is not in the row; any ImGui type in `Public/`. A headless target never reaches the module (its row
says Headless no), and with `RUNIC_ENGINE_DEVELOPMENT` off nothing configures it and no executable may reach it or
ImGui (`runic_mark_development`; configure fails with `RUNIC: shipping target … reaches development target …`).

## Threading and tick model

Main thread only, like every layer: events, `OnUpdate` and `Record` run on the thread that runs the stack. ImGui's
context is the overlay's own (`ImGui::SetCurrentContext` around each use), so two overlays, or the editor's context,
never share state.

## Data ownership

The overlay owns its ImGui context and the GPU resources of its renderer, freed when it is destroyed (the device frees
them once no frame in flight uses them). It holds the spec's device, screen, SceneRenderer and CPU timeline, which the program owns
and keeps alive longer than the overlay.

## Integration points

- Application (`Layer::OnDevUI`, `LayerContext::ForEachLayer`): DEV-1's interface change, made in Application in the
  same slice and recorded in its contract.
- Renderer: `RenderDevice` for the draw, `SceneRenderer` for the toggles, view modes and counters.
- Core (`CpuTimeline`, DEV-4): the zones, the macro `RUNIC_ZONE` and Tracy live in Core, so every thread of every
  process records them, headless servers included; DEV-4's interface change, made in Core in the same slice and
  recorded in its contract. The overlay only draws a timeline's frames.
- The programs: RunicClient pushes the overlay in development builds (`if(TARGET Runic::DevOverlay)`), and the
  RunicEditor does not (it has its own ImGui).
- The build: the catalog row's `DEVELOPMENT`, the root option `RUNIC_ENGINE_DEVELOPMENT` and the shipping check
  (`cmake/README.md`).

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| DEV-1 | Development overlay: ImGui as an overlay layer in development builds, with an OnDevUI hook on every layer; debug-layer toggles | The overlay toggles debug layers; a shipping build links no ImGui | **Implemented** (Phase A, slice 5): `RunicDevOverlayTests` (6 tests: `DevOverlay.*` without a GPU; `DevOverlayOnScreen.*` on SDL's offscreen window and into a texture whose pixels are checked, with the validation layer, synchronization included, clean on Intel (Mesa), NVIDIA and lavapipe), `build.shipping_executable` and `build.shipping_executable_clean` |
| DEV-4 | CPU timeline: zones through Runic macros on every thread, a per-thread trace window in the Metrics dock and Tracy for detailed captures, development builds only | A frame's zones per thread show in the trace window; a shipping build compiles the macros to nothing | **Implemented** (Phase A, slice 6): `RunicDevOverlayTests` adds `DevOverlayTrace.*` (3 tests: the window shows a frame's zones per thread; no timeline, no window; the layout across the frame's width); the recording, the macro and Tracy are Core's (`CpuTimeline.*`, `CpuTimelineShipping.*` in `RunicCoreTests`) |

## Future extensions

- The metrics and input pages and timed scripted input (DEV-2), the command console (DEV-3).
- The trace window: several frames, pause and zoom; the Metrics dock hosts it when the editor has one.
- High-DPI: the UI in pixels at a scale from the window's content scale.
- ImGui's partial texture updates (`UpdateRect`) once the device updates part of a texture; today the whole texture is
  uploaded again.
