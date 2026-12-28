# REN-6 checkpoint 1, step 3, so far (no build reads this folder)

Step 3 ports Godot 4.8's device whole: `rendering_device` (h 1,833 + cpp 10,239 lines), `rendering_device_graph`,
`rendering_shader_container`, `rendering_shader_library`, `multi_uma_buffer`, and what they include. It builds only once
every caller of Phase A's device (the Renderer's storage, scene and tests, the DevOverlay, the editor and the programs)
moves to it, so the work so far is kept here (phase-b/README.md › Open items › Unbuilt work is a patch on `phase/b`).
The step's own commit copies these files to their places, applies the patch and removes this folder.

- `PLAN.md`: the step's decisions (D50 to D64), its progress and the Godot bugs it keeps.
- `tree/`: the new files, each with Godot's MIT header and its origin line, and where each goes:
  `RenderingDevice.hpp/.cpp`, `RenderGraph.hpp/.cpp`, `ErrorChecks.hpp`, `ProfileZones.hpp` → `Source/Device/`;
  `RenderDevice.hpp` → `Public/` (the public types; the facade class is still to write); `ShaderIncludeDb.hpp/.cpp`
  → `Source/Shaders/`; `UniformSetCacheRd.hpp/.cpp` → `Source/Storage/`.
- `step3.patch`: the step's changes to existing files and its new files elsewhere: Core's `Rid.hpp`, `RidOwner.hpp`,
  `HashFunctions.hpp`, `PagedAllocator.hpp`, `SpinLock.hpp` with their tests, Math's `Rect2i.hpp`, the Renderer's
  public types, the driver interface (`SpanOfOne`) and the Vulkan driver's types, the GLSL compiler's entry point.
- `mit_*.txt`: Godot's MIT header with each file's name, which the new files start with.

Status (28 December 2026): Godot's `rendering_device.cpp` is ported whole (its 10,239 lines in Godot's order, in nine
parts), with the graph, the shader include database and the uniform set cache; every part compiles with the Renderer's
flags and no warning. Still to do in this step: Godot's `VersatileResource` pool in the driver (D63),
`multi_uma_buffer` and `rendering_shader_library`, the public facade, the callers, the build, the tests on the three
presets, the docs.
