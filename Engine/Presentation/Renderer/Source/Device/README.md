# Renderer › Source/Device

The render device, derived from Godot's `servers/rendering`. Filled by REN-1.

| File | Holds |
| --- | --- |
| `RenderDevice.cpp` | The device: the GPU choice, resources in handle pools, staging uploads and readbacks, draw and compute lists, screens, frames in flight, deferred frees. |
| `DeviceResources.hpp` | The device's private state (`RenderDevice::Impl`) and its resources. |
| `HandlePool.hpp` | The handle pool (Godot's RID owner): handles with a generation, the values behind them; the device's and the scene renderer's (REN-3). |
| `RenderGraph.hpp`, `RenderGraph.cpp` | The render graph: commands, their dependencies, levels, grouped barriers and labels. |
| `DeviceDriver.hpp`, `DeviceDriver.cpp` | Godot's `rendering_device_driver` (REN-6): the whole driver interface the graph and the device call, its structures, the trait defaults. |
| `ContextDriver.hpp`, `ContextDriver.cpp` | Godot's `rendering_context_driver` (REN-6): devices, surfaces and the windows' surfaces, the driver's creation. |
| `ShaderContainer.hpp`, `ShaderContainer.cpp` | Godot's `rendering_shader_container` (REN-6): a shader's reflection and code from SPIR-V, to and from bytes. |
| `DeviceCommons.cpp` | Godot's `rendering_device_commons.cpp` (REN-6): the 232 formats' sizes, blocks, mipmaps, depth, stencil and planes, the name tables, the blend state helpers. |
