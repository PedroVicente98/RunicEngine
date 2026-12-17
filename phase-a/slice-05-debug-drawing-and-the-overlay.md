# Slice 5 · Debug drawing and the overlay

Packages: CORE-3 ([#18](https://github.com/PedroVicente98/RunicEngine/issues/18)), REN-4
([#207](https://github.com/PedroVicente98/RunicEngine/issues/207)), DEV-1
([#208](https://github.com/PedroVicente98/RunicEngine/issues/208)). Slice issue
[#319](https://github.com/PedroVicente98/RunicEngine/issues/319). Done on 17 December 2026, on `phase/a`:

| Package | Commits |
| --- | --- |
| CORE-3 | review `885bf27` (kept as built) |
| REN-4 | contract `f7aa79e`, code `9889030` |
| DEV-1 | contract `acac049`, code `25a92a9`, RunicClient and the `shipping` preset `f615ef1` |

## What was built

- **CORE-3 kept.** v4's RenderData foundation already meets the Done when: a lock-free three-slot frame exchange,
  DebugGeometry streams that upload without conversion, every DebugDraw shape as lines and triangles, cached debug
  meshes. REN-4 is its first reader on the Runic renderer. The preview's shape instances (made for Godot's presenter,
  not in RunicDocs) leave with slice 8's CLI-1.
- **REN-4: debug drawing on the scene renderer**, as Godot draws its gizmos:
  - `SceneRenderer::SetDebugGeometry` takes Core's DebugGeometry. Each batch and primitive (lines, triangles) is one
    vertex buffer, refilled each frame, and one draw.
  - The materials are the ones StandardMaterial3D writes for a gizmo: unshaded, sRGB vertex color, alpha blend,
    both faces. The WorldDepth batch is depth-tested; the Overlay batch has no depth test and draws on top.
  - Both batches go through Godot's alpha pass, sorted back to front. Transparent materials now draw there too
    (REN-3 drew opaque only).
  - Text is billboarded quads of 8×8 glyphs (font8x8) at 16 pixels per glyph (see the open question below).
  - Cached debug meshes upload again when the library's revision changes.
  - **View modes** (Godot's viewport debug draws): Unshaded (no lights, ambient 1), Wireframe (the raster state's
    line mode), Overdraw (every surface additive with Godot's overdraw material over black).
  - **Render info** as Godot counts it: objects, primitives and draw calls for the visible and shadow lists, plus the
    debug part and its vertices.
  - **Layer toggles**: `SetDebugLayerVisible` (Stage A has one layer, Shapes).
  - **The blit**: `BlitRenderTargetToScreen` (Godot's `blit_render_targets_to_screen`) draws a target into a screen
    list that is already open, so an overlay can follow it in the same list.
  - Device additions: the wireframe raster state, a draw-list scissor, the DstColor blend factor. Mesh storage
    gains a color stream, line surfaces and unindexed surfaces.
  - The render graph now orders a frame's first use of a resource after the previous frame's write. Synchronization
    validation found that hazard.
- **DEV-1: the development overlay** (`Runic::DevOverlay`, new module) on Dear ImGui 1.93.1-docking (pinned with its
  SHA-256):
  - `DevOverlayLayer` is pushed above every layer. Each frame it draws its page: the frame time, the debug layer
    toggles, the view mode and the render info. Then it calls `OnDevUI` on every layer, bottom to top.
  - Input arrives as AppEvents through a USB HID key table. An event ImGui wants stops at the overlay. F1 shows and
    hides it, F2 toggles the shapes, F3 cycles the view mode.
  - ImGui's renderer runs on the RenderDevice and follows imgui_impl_vulkan: ImGui 1.92's texture protocol, buffers
    that grow as needed, a scissor per command. Its shader is baked at build time.
  - Application gains `Layer::OnDevUI` (RunicDocs' Layer already has it) and `LayerContext::ForEachLayer`. This
    change to Application is DEV-1's and is recorded in Application's contract.
  - **Shipping builds**: the root option `RUNIC_ENGINE_DEVELOPMENT` (on by default) and a `DEVELOPMENT` flag on the
    catalog row. When the option is off, DevOverlay and ImGui are not configured, and a new configure check fails
    when any executable reaches a development target: `RUNIC: shipping target … reaches development target …`. The
    `build.shipping_executable` fixtures test the check. The new `shipping` preset makes the Done when repeatable:
    its RunicClient has no ImGui symbol.
- **RunicClient shows the slice.** The triangle layer gives way to `DebugSceneLayer`:
  - a lit cube on a plane under a sun with its shadow;
  - the debug shapes over it: grid, axes, capsule, sphere, arc volume, box, a ray turning with time, a filled triangle
    and a pane with opacity, labels, and a title on top;
  - an orbit camera, the overlay, and the layer's own `OnDevUI` window;
  - `--screenshot <file.ppm>` writes the scene's last frame.

RunicClient's scene (`--screenshot`, Intel, the scene target without the overlay), and the overlay's page drawn
into a texture by `DevOverlayOnScreen.ItsPageCoversTheTopLeftOfATexture`:

![RunicClient's debug scene](slice-05-scene.png)

![The overlay's page](slice-05-overlay-page.png)

## How the code is organized

| Where | What |
| --- | --- |
| `Renderer/Source/Scene/DebugLayerRenderer` | DebugGeometry into GPU buffers, the four gizmo materials, text quads, cached meshes, the debug counters |
| `Renderer/Source/Scene/DebugFont.c` | font8x8's table, compiled as C (its bytes above 0x7F are narrowing errors in C++) |
| `Renderer/Source/Scene/ScreenBlit` | Godot's blit of a render target to a screen |
| `Renderer/Source/Scene/RenderForwardClustered` | The alpha pass, the view modes, the render info |
| `Renderer/Source/Scene/SceneCull` | Opaque and alpha lists, the alpha depth and priority |
| `DevOverlay/Public/DevOverlayLayer.hpp` | The overlay's API: spec, keys, Record, the last frame's counts |
| `DevOverlay/Source/Overlay/DevOverlayLayer.cpp` | The frame: the page, every layer's OnDevUI, the upload; the keys |
| `DevOverlay/Source/Overlay/ImGuiInput.cpp` | AppEvents into ImGui |
| `DevOverlay/Source/Overlay/ImGuiRenderer.cpp` | ImGui's textures and draw lists on the RenderDevice |
| `cmake/RunicChecks.cmake` (step 4), `RunicModule.cmake`, `RunicThirdParty.cmake` | The shipping check, the `DEVELOPMENT` row and recipe flags |
| `Engine/Programs/RunicClient/DebugSceneLayer.cpp` | The slice's runnable result |

## How to read it

1. `Renderer/ARCHITECTURE.md`: "Changes in the debug layer and the view modes (REN-4)".
2. `Renderer/Tests/DebugLayerTests.cpp`: what every debug feature must do, one test each.
3. `Source/Scene/DebugLayerRenderer.cpp`, then the alpha pass in `RenderForwardClustered.cpp` (`Render`).
4. `DevOverlay/ARCHITECTURE.md`, then `DevOverlayLayer.cpp` (`OnUpdate`, `Record`), then `ImGuiRenderer.cpp`.
5. `Engine/Programs/RunicClient/DebugSceneLayer.cpp`: how a program puts them together.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug    # 610 tests
./build/debug/bin/RunicClient                    # the scene; F1 overlay, F2 shapes, F3 view mode; right drag, wheel
./build/debug/bin/RunicClient --quit-after 120 --screenshot scene.ppm   # the scene's last frame to a file
cmake --preset shipping && cmake --build --preset shipping    # a shipping build: no DevOverlay, no ImGui
```

GPU tests with validation: `RUNIC_TEST_REQUIRE_GPU=1 RUNIC_TEST_REQUIRE_VALIDATION=1 ./build/debug/bin/RunicRendererTests`
and `./build/debug/bin/RunicDevOverlayTests` (`RUNIC_GPU=<index>` picks the GPU).

## Decisions taken in the slice

1. **Debug shapes go through Godot's alpha pass**, the way Godot draws gizmos with StandardMaterial3D, instead of a
   separate debug pass. Transparent materials come in with it.
2. **The render graph orders a frame's first use after the previous frame's write.** Godot avoids the hazard with
   per-frame copies; the Runic graph adds a memory dependency only when the previous access wrote, so reads after
   reads stay barrier-free.
3. **The overlay uploads in OnUpdate and draws in Record.** The device takes uploads only while no list is open, and
   Record runs inside the program's screen list. A pixel test found this: the font texture was empty.
4. **ImGui runs in its own context per overlay**, made current around each use, so the editor's context (EDT-1) never
   shares state with it.
5. **The shipping check walks every executable** of the build (not only the registered roots), because any program
   may link the overlay by mistake.
6. **A `shipping` preset** (release, development and tools off) proves DEV-1's "a shipping build links no ImGui" on
   demand. CI does not run it yet; adding it to the workflow is left for your OK (see below).

## Verification

- debug, ci-gcc and ci-clang (warnings as errors): every test passes; headless, asan and tsan: every test passes;
  shipping configures, builds and passes its tests. The counts are in the table below.
- The Renderer's GPU tests (81) and the DevOverlay's (6) with validation, synchronization included, clean on Intel
  RPL-S (Mesa), NVIDIA RTX 3050 and lavapipe.
- RunicClient on SDL's offscreen driver with validation: 120 frames, no message. Its screenshot was checked by eye
  by me (cube, shadow, grid, shapes, opacity, labels, the title on top). So was the overlay's page, drawn into a
  texture.
- Not checked: the overlay and the scene on your display, with the mouse and keys (the test guide covers them).

| Preset | Tests |
| --- | --- |
| debug, ci-gcc, ci-clang | 610 each |
| headless | 467 |
| asan, tsan | 419 each |
| shipping | 560 (release; no DevOverlay tests); its warnings are glslang's own at release optimization |

## Open items for the owner

- **Debug text** uses font8x8's bitmap glyphs. RunicDocs › Debug drawing says text uses "the MSDF label path", which
  arrives with UI-2 (slice 20). Keep the bitmap font until then, or draw text another way?
- **CI**: should the `shipping` preset join the workflow (configure and build), so every push proves a shipping build
  links no ImGui?
- **High-DPI**: the overlay works in pixels at scale 1; on a scaled display its text is small until a later package
  reads the window's content scale (listed in DevOverlay's future extensions).
- The named-values question of slices 3 and 4 still stands.

## Hours

About 8 hours over 17 December 2026 (an estimate: the sessions were interrupted by a usage limit):

| Work | Time |
| --- | --- |
| Godot's gizmo materials, alpha pass, view modes, render info and blit read; ImGui 1.93's backend protocol read | 1.5 h |
| REN-4 contract and code, the graph hazard, three devices | 3.0 h |
| DEV-1: Application hook, build switch and shipping check, the module, the pixel test and its fix | 2.5 h |
| RunicClient's scene, presets, docs and this note | 1.0 h |
