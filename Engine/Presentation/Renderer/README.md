# Engine/Presentation/Renderer — Runic::Renderer

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): Godot's renderer in Runic types —
Device, Shaders, Storage, Scene, Effects, Canvas, Terrain; debug layers and view modes; the presenter's storage path.
Group: Presentation · Headless: no · First package: REN-1 (slice 2).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Runic::Core, Runic::Math, Runic::Window,
Runic::Assets; Vulkan-Headers, volk, the Vulkan Memory Allocator, glslang and SPIRV-Reflect (private).

## Reading order

The module follows RunicDocs › Godot-derived code › The boundary of every derived module. Start at the boundary:

1. `Public/RenderDevice.hpp` and `Public/RenderDeviceTypes.hpp` — the API the rest of the Engine calls.
2. `Source/Boundary/` — everything that enters or leaves: the window's Vulkan extensions and surfaces.
3. `Source/Device/RenderDevice.cpp` — Godot's RenderingDevice: resources, draw and compute lists, screens, frames.
4. `Source/Device/RenderGraph.cpp` — Godot's render graph: dependencies, levels, barriers, labels.
5. `Source/Device/DeviceDriver.hpp` and `Source/Drivers/Vulkan/` — the driver interface and its Vulkan driver.
6. `Public/BakedShader.hpp`, then `Source/Shaders/` — shaders (REN-2): `MaterialShader.hpp` is the path a material
   takes (preprocessor, parser, compiler, template, glslang); `Bake/` and `CMakeLists.txt` the build-time path.

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `RenderDevice.hpp` (the render device), `RenderDeviceTypes.hpp` (formats, usages, handles, descriptions, shader layouts), `BakedShader.hpp` (shaders compiled at build time), `SceneRenderer.hpp` and `SceneTypes.hpp` (the storage and the scene renderer). No Vulkan types. | REN-1, REN-2, REN-3 |
| [`Source/Boundary/`](Source/Boundary/README.md) | The only files that include other modules (Runic::Window): instance extensions and surfaces. | REN-1 |
| [`Source/Device/`](Source/Device/README.md) | The render device, the render graph, the driver interface. | REN-1 |
| [`Source/Drivers/Vulkan/`](Source/Drivers/Vulkan/README.md) | Vulkan: the instance, GPU choice, validation and debug labels (context), and the driver. | REN-1 |
| [`Source/Shaders/`](Source/Shaders/README.md) | Godot's shading language (preprocessor, parser, GLSL compiler), GLSL templates, glslang, reflection, material shaders. | REN-2 |
| [`Source/Shaders/BuiltIn/`](Source/Shaders/BuiltIn/README.md) | The built-in GLSL, baked at build time. | REN-2 |
| [`Bake/`](Bake/README.md) | `runic-shader-bake`, the build-time tool behind `runic_renderer_bake_shader`. | REN-2 |
| `Tests/` | `RunicRendererTests`: the graph on a recording driver; the device on a GPU (a triangle, dependent dispatches, frames, a screen that is resized); the shader code (GLSL, templates, the preprocessor, the parser and compiler, materials drawn on a GPU, baked shaders and their layouts, the pipeline cache); the device's REN-3 additions (views, samplers, arrays, indexed and multi-buffer draws, depth, specialization constants) and the scene renderer against Godot's image. `Tests/Shaders/` holds the GLSL the tests bake and the material tests' template. | REN-1, REN-2, REN-3 |
| [`Tests/References/`](Tests/References/README.md) | Reference scenes: Godot projects the official Godot 4.7.2 binary renders (`render_reference.sh`), with the image, its raw pixels and the scene's numbers. | REN-3 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | REN-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call; Vulkan, glslang and SPIRV-Reflect private; the bake tool and `runic_renderer_bake_shader`; the built-in and test bakes; the tests see `Source/`, the window and SDL. | REN-1, REN-2 |

## Origin

Every derived file carries Godot's MIT header and a line naming its origin. Godot 4.7.2-stable (ed1daf0b):

| Runic file | Godot file |
| --- | --- |
| `Source/Device/DeviceDriver.hpp` | `servers/rendering/rendering_device_driver.h` |
| `Source/Device/RenderGraph.hpp`, `RenderGraph.cpp` | `servers/rendering/rendering_device_graph.h`, `.cpp` |
| `Source/Device/RenderDevice.cpp`, `DeviceResources.hpp` | `servers/rendering/rendering_device.h`, `.cpp` |
| `Source/Drivers/Vulkan/VulkanContext.hpp`, `.cpp` | `drivers/vulkan/rendering_context_driver_vulkan.h`, `.cpp` |
| `Source/Drivers/Vulkan/VulkanDriver.hpp`, `.cpp` | `drivers/vulkan/rendering_device_driver_vulkan.h`, `.cpp` |
| `Source/Shaders/ShaderLanguage.hpp`, `.cpp` | `servers/rendering/shader_language.h`, `.cpp` |
| `Source/Shaders/ShaderCompiler.hpp`, `.cpp` | `servers/rendering/shader_compiler.h`, `.cpp` |
| `Source/Shaders/ShaderPreprocessor.hpp`, `.cpp` | `servers/rendering/shader_preprocessor.h`, `.cpp` |
| `Source/Shaders/ShaderExpression.hpp`, `.cpp` | `servers/rendering/shader_expression.h`, `.cpp` (with `core/math/expression.cpp`'s priorities) |
| `Source/Shaders/ShaderTypes.hpp`, `.cpp` | `servers/rendering/shader_types.h`, `.cpp` |
| `Source/Shaders/ShaderWarnings.hpp`, `.cpp` | `servers/rendering/shader_warnings.h`, `.cpp` |
| `Source/Shaders/ShaderStrings.hpp`, `.cpp` | `core/string/ustring.h`, `.cpp` (the helpers the shader code calls) |
| `Source/Shaders/ShaderTemplate.hpp`, `.cpp` | `servers/rendering/renderer_rd/shader_rd.h`, `.cpp` and `glsl_builders.py` |
| `Source/Shaders/GlslCompiler.hpp`, `.cpp` | `modules/glslang/register_types.cpp` |
| `Source/Shaders/ShaderReflection.hpp`, `.cpp` | `servers/rendering/rendering_shader_container.cpp` (`reflect_spirv`) |
| `Source/Shaders/MaterialShader.hpp`, `.cpp` | `servers/rendering/renderer_rd/storage_rd/material_storage.cpp` (`ShaderData::set_code`) |
| `Source/Shaders/BuiltIn/blit.glsl` | `servers/rendering/renderer_rd/shaders/blit.glsl` (unchanged) |
