# Engine/Presentation/Renderer — Runic::Renderer

**Holds** (RunicDocs › Repositories, build targets and processes › Engine modules): Godot's renderer in Runic types —
Device, Shaders, Storage, Scene, Effects, Canvas, Terrain; debug layers and view modes; the presenter's storage path.
Group: Presentation · Headless: no · First package: REN-1 (slice 2).

**May depend on** (a ceiling; `cmake/RunicModuleCatalog.cmake` enforces it): Runic::Core, Runic::Math, Runic::Window,
Runic::Assets; Vulkan-Headers, volk and the Vulkan Memory Allocator (private).

## Reading order

The module follows RunicDocs › Godot-derived code › The boundary of every derived module. Start at the boundary:

1. `Public/RenderDevice.hpp` and `Public/RenderDeviceTypes.hpp` — the API the rest of the Engine calls.
2. `Source/Boundary/` — everything that enters or leaves: the window's Vulkan extensions and surfaces.
3. `Source/Device/RenderDevice.cpp` — Godot's RenderingDevice: resources, draw and compute lists, screens, frames.
4. `Source/Device/RenderGraph.cpp` — Godot's render graph: dependencies, levels, barriers, labels.
5. `Source/Device/DeviceDriver.hpp` and `Source/Drivers/Vulkan/` — the driver interface and its Vulkan driver.

## Folders

| Folder | Holds | Packages |
| --- | --- | --- |
| `Public/` | `RenderDevice.hpp` (the render device) and `RenderDeviceTypes.hpp` (formats, usages, handles, descriptions). No Vulkan types. | REN-1 |
| [`Source/Boundary/`](Source/Boundary/README.md) | The only files that include other modules (Runic::Window): instance extensions and surfaces. | REN-1 |
| [`Source/Device/`](Source/Device/README.md) | The render device, the render graph, the driver interface. | REN-1 |
| [`Source/Drivers/Vulkan/`](Source/Drivers/Vulkan/README.md) | Vulkan: the instance, GPU choice, validation and debug labels (context), and the driver. | REN-1 |
| `Tests/` | `RunicRendererTests`: the graph on a recording driver; the device on a GPU (a triangle, dependent dispatches, frames, a screen that is resized). | REN-1 |
| [`ARCHITECTURE.md`](ARCHITECTURE.md) | The module contract. | REN-1 |
| [`CMakeLists.txt`](CMakeLists.txt) | One `runic_add_module(...)` call; Vulkan private; the tests see `Source/`, the window and SDL. | REN-1 |

## Origin

Every derived file carries Godot's MIT header and a line naming its origin. Godot 4.7.2-stable (ed1daf0b):

| Runic file | Godot file |
| --- | --- |
| `Source/Device/DeviceDriver.hpp` | `servers/rendering/rendering_device_driver.h` |
| `Source/Device/RenderGraph.hpp`, `RenderGraph.cpp` | `servers/rendering/rendering_device_graph.h`, `.cpp` |
| `Source/Device/RenderDevice.cpp`, `DeviceResources.hpp` | `servers/rendering/rendering_device.h`, `.cpp` |
| `Source/Drivers/Vulkan/VulkanContext.hpp`, `.cpp` | `drivers/vulkan/rendering_context_driver_vulkan.h`, `.cpp` |
| `Source/Drivers/Vulkan/VulkanDriver.hpp`, `.cpp` | `drivers/vulkan/rendering_device_driver_vulkan.h`, `.cpp` |
