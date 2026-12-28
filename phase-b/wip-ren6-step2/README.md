# wip-ren6-step2/ — REN-6 checkpoint 1, step 2, not built yet

Step 2 ports Godot 4.8's `rendering_device_driver_vulkan.cpp` (7,605 lines) with the driver interface and the rest of
its files; it builds only once the whole driver is there. Until then the work sits here, where no build reads it
(phase-b/README.md › Open items › Unbuilt work):

- `p1.cpp` to `p12.cpp`: the driver's `.cpp`, in Godot's order, one part per section of Godot's file (p12 ends at
  Godot's line 6354, the render pipelines). Concatenated, they become
  `Engine/Presentation/Renderer/Source/Drivers/Vulkan/VulkanDriver.cpp`.
- `overrides.txt`: the methods whose signatures the parts override, checked against `VulkanDriver.hpp`.
- `step2.patch`: every other change of the step, against `phase/b` before it (`git apply phase-b/wip-ren6-step2/step2.patch`):
  the driver interface (`DeviceDriver.hpp`, new `ContextDriver`), the shader container (`ShaderContainer`,
  `VulkanShaderContainer`), `VulkanHooks`, the rewritten `VulkanDriver.hpp`, the context, the allocator, the module's
  CMake and the four new pinned libraries (zstd, smol-v, re-spirv, Vulkan-Utility-Libraries).

The step's own commit applies the patch, adds `VulkanDriver.cpp` and removes this folder.
