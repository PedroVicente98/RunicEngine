# Slice 2 · Render device

Package: REN-1 ([#204](https://github.com/PedroVicente98/RunicEngine/issues/204)). Slice issue
[#316](https://github.com/PedroVicente98/RunicEngine/issues/316). Done on 10 December 2026, on `phase/a`: contract
`dcac53d`, code `b6047c8`.

## What was built

- **RunicClient draws a triangle in its window.** The triangle layer sits between the window layer and the event log.
  It opens a render device on the window, makes a screen (its swapchain) and draws a triangle every frame. The
  triangle's tint shifts over time through a uniform buffer updated each frame.
  - A resize rebuilds the swapchain; a minimized window skips drawing.
  - With no Vulkan GPU the client logs why and runs on; `--headless` draws nothing.
- **Runic::Renderer's first rung (REN-1).** Godot 4.7.2's RenderingDevice, render graph and Vulkan driver, rewritten
  in Runic types:
  - **The render graph.** Every command is recorded into it. It links each command to the earlier commands that
    touch the same resources, sorts them into levels, orders each level (copies, then texture copies, draws and
    compute), issues one grouped barrier per level and puts a label on each level naming its kind of work.
  - **The device.** Typed handles with generations (a freed handle names nothing), staging uploads and readbacks,
    one draw list or one compute list at a time, screens, two frames in flight, and frees deferred until the GPU is
    done with every frame that could use the object.
  - **The Vulkan driver.** It loads Vulkan at run time (volk) and allocates memory through VMA. It covers buffers,
    textures, shaders, uniform sets, pipelines, render passes, swapchains (a present semaphore per image), barriers,
    object names and command labels.
  - **Validation.** The validation layer is on when available (the default in debug builds), with synchronization
    validation, so it checks the graph's barriers. Every message is logged and counted, and the tests fail on any.
- **The boundary include check.** Configure fails when derived code (anything in a module's `Source/` outside
  `Boundary/`) includes another module's header. Core and Math are allowed. Two build tests pin the check, and
  `Source/Boundary/WindowSurfaces.cpp` is the only Renderer file that includes Window.
- **CI runs the GPU tests on lavapipe.** CI installs Mesa's CPU Vulkan driver and the validation layer, and sets
  `RUNIC_TEST_REQUIRE_GPU` and `RUNIC_TEST_REQUIRE_VALIDATION`, so a missing GPU or layer fails the tests instead of
  skipping them.

## How the code is organized

| Where | What |
| --- | --- |
| `Engine/Presentation/Renderer/Public/RenderDevice.hpp`, `RenderDeviceTypes.hpp` | The API. No Vulkan type. |
| `…/Renderer/Source/Boundary/WindowSurfaces.{hpp,cpp}` | The window's extensions, surface and drawable size (the only Window include) |
| `…/Renderer/Source/Device/RenderDevice.cpp`, `DeviceResources.hpp` | The device (from `rendering_device.cpp`, `.h`) |
| `…/Renderer/Source/Device/RenderGraph.{hpp,cpp}` | The graph (from `rendering_device_graph.cpp`, `.h`) |
| `…/Renderer/Source/Device/DeviceDriver.hpp` | The driver interface (from `rendering_device_driver.h`) |
| `…/Renderer/Source/Drivers/Vulkan/VulkanContext.{hpp,cpp}` | Instance, validation, GPU list, surfaces (from `rendering_context_driver_vulkan`) |
| `…/Renderer/Source/Drivers/Vulkan/VulkanDriver.{hpp,cpp}` | The Vulkan driver (from `rendering_device_driver_vulkan`) |
| `…/Renderer/Tests/` | 20 tests: the graph on a recording driver (13), the device and a screen on a GPU (7) |
| `cmake/RunicChecks.cmake` (`_runic_check_boundary_includes`), `tests/build/fixtures/boundary_includes/` | The include check and its fixtures |
| `Engine/Programs/RunicClient/TriangleLayer.{hpp,cpp}`, `ClientShaders.hpp` | The client's triangle |

Every derived file starts with Godot's MIT header and a line naming the file it comes from; the module's README has
the Origin table.

## How to read it

1. `Renderer/ARCHITECTURE.md`, then `Public/RenderDevice.hpp`.
2. `Tests/RenderDeviceTests.cpp`: `DrawsATriangleIntoATexture` and `RunsComputeDispatchesThatDependOnEachOther` show
   the API in use.
3. `Source/Device/RenderDevice.cpp`: follow `SwapBuffers` (end the frame, submit and present, begin the next) and
   `UpdateBuffer` (staging, then a copy command in the graph).
4. `Source/Device/RenderGraph.cpp`: `AddCommandToGraph` (dependencies and barriers), then `End` (levels, the order
   inside a level, the grouped barriers). `Tests/RenderGraphTests.cpp` pins each rule on a recording driver.
5. `Source/Drivers/Vulkan/VulkanDriver.cpp`: `SwapChainResize`, `SwapChainAcquireFramebuffer` and
   `QueueExecuteAndPresent` for the swapchain.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug   # 537 tests
./build/debug/bin/RunicClient                         # the triangle; resize the window, close it to exit
RUNIC_GPU=0 ./build/debug/bin/RunicClient             # choose the GPU by its index in the log
SDL_VIDEO_DRIVER=offscreen ./build/debug/bin/RunicClient --quit-after 60
RUNIC_TEST_REQUIRE_GPU=1 RUNIC_TEST_REQUIRE_VALIDATION=1 ./build/debug/bin/RunicRendererTests
```

Without a system validation layer the GPU tests run with validation off. To turn it on, install
`vulkan-validation-layers`, or point `VK_ADD_LAYER_PATH` at an unpacked one.

## Decisions taken in the slice

1. **Contract changes after its commit.** These came up while writing the code:
   - `UniformBinding::writable`: a storage binding the shader only reads. Without it, every storage binding counted
     as a write and serialized dispatches that only read a buffer.
   - The graph's destructor is out of line, because its sort type is private to the `.cpp`.
   - The recording driver's calls got a constructor.
   - The screen test now frees `SDL_GetWindows`' array (ASan found the leak).
2. **The device's private steps are file-local functions over `RenderDevice::Impl`** (BeginFrame, EndFrame,
   ExecuteFrame, the render pass cache, the list checks). Godot has them as private members. Here the public header
   names none of the private types.
3. **Every render pass carries the same external dependency** (the wait for the acquired swapchain image).
   - Passes that differ in dependencies are incompatible, and validation reported it.
   - A pipeline is made with the offscreen pass of its formats, so it now draws into a screen of those formats too.
4. **The GPU choice.** Discrete first, then integrated, virtual and CPU; `RUNIC_GPU=<index>` overrides it.
   - A GPU that cannot present to the window is skipped. On this machine, the NVIDIA GPU cannot present to SDL's
     offscreen (headless) surface.
   - A device without a window enables no swapchain extension.
5. **Stage A simplifications, each named in the contract's Godot-derived table:**
   - One staging buffer per upload, freed with the frame. Godot reuses staging blocks.
   - One descriptor pool per uniform set. Godot pools sets by layout.
   - The caller describes a shader's uniform sets until REN-2 reflects SPIR-V.
6. **RunicClient carries its triangle's SPIR-V** (`ClientShaders.hpp`, the same shaders as the tests). REN-2 compiles
   shaders at build time and replaces both copies.
7. **Named values in derived code.** Godot's `-1` indices became `kNoGraphIndex` and `kNoGraphFrame`. The counts
   passed to Vulkan (`kOneItem`) and its offsets and first indices are named too. Vulkan structures start from
   `VulkanStruct<T>(sType)`, which also keeps `-Wmissing-field-initializers` quiet.
8. **Program check with a skip.** `programs.runic_client_draws` is skipped when the client logs "no Vulkan device",
   unless `RUNIC_TEST_REQUIRE_GPU` was set when CMake configured (CI sets it).

## Verification

- debug, ci-gcc and ci-clang (warnings as errors): 537 tests. headless: 463. asan and tsan: 417 each. The Renderer is
  presentation, so it is not in the headless presets.
- The Renderer's tests under ASan and UBSan (an ad hoc build): no error. The leaks reported are in dbus and the Vulkan
  drivers' own libraries, apart from the test's leak fixed above.
- GPU tests with validation and synchronization validation clean on Intel RPL-S (Mesa), NVIDIA RTX 3050 and lavapipe
  (Mesa 26.3.1), three runs each.
- RunicClient by hand on Wayland, on both GPUs: 120 frames, no validation message. Two things were not checked by
  hand: an interactive resize (the offscreen test covers resizing), and the picture itself (I did not take a
  screenshot of your desktop).

## Open items for the owner

- **Look at the triangle:** run `./build/debug/bin/RunicClient` and resize the window. Expect a centered triangle with
  a slowly shifting tint on a dark background.
- The threading design's P2 (render on the main thread until REN-5) is what the device assumes; it stays provisional
  (slice 1, decision 1).

## Hours

About 4.5 hours:

| Work | Time |
| --- | --- |
| Godot sources read, design of the module and its boundary | 0.7 h |
| Contract: headers, tests, include check, recipes | 1.3 h |
| Graph, device and Vulkan driver | 1.6 h |
| Validation, sanitizer, lavapipe and clang runs and their fixes | 0.6 h |
| RunicClient, CI, docs and this note | 0.3 h |
