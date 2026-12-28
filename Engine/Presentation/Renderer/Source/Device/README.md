# Renderer › Source/Device

The render device, derived from Godot's `servers/rendering`. Filled by REN-1.

| File | Holds |
| --- | --- |
| `RenderingDevice.hpp`, `RenderingDevice.cpp` | Godot's whole `RenderingDevice` (REN-6): resources in RID owners with their dependencies, staging and transfer workers, uploads and readbacks, draw, compute and ray tracing lists, screens, frames in flight, deferred frees, the pipeline cache, the shader cache and container; private (namespace `Detail`). |
| `RenderDevice.cpp` | The public `RenderDevice` (REN-6): each function forwards to `RenderingDevice`; the device's creation for a window or offscreen (Godot's `DisplayServer` part), its windows, the validation report. |
| `RenderGraph.hpp`, `RenderGraph.cpp` | Godot's whole `RenderingDeviceGraph` (REN-6): commands, their dependencies, levels, grouped barriers, labels and secondary command buffers; with Runic's EDT-1 fix (every reader of a write carries the write's barrier). |
| `MultiUmaBuffer.hpp` | Godot's `MultiUmaBuffer` (REN-6): buffers the CPU writes every frame, one per upload within a frame. |
| `RenderingShaderLibrary.hpp` | Godot's `RenderingShaderLibrary` (REN-6): what a shader library offers the shader baker. |
| `ErrorChecks.hpp` | Godot's error macros for the derived code (`RUNIC_ERR_*`, decision D56), with Godot's text. |
| `ProfileZones.hpp` | Godot's profiling zones for the derived code (decision D60). |
| `DeviceDriver.hpp`, `DeviceDriver.cpp` | Godot's `rendering_device_driver` (REN-6): the whole driver interface the graph and the device call, its structures, the trait defaults. |
| `ContextDriver.hpp`, `ContextDriver.cpp` | Godot's `rendering_context_driver` (REN-6): devices, surfaces and the windows' surfaces, the driver's creation. |
| `ShaderContainer.hpp`, `ShaderContainer.cpp` | Godot's `rendering_shader_container` (REN-6): a shader's reflection and code from SPIR-V, to and from bytes. |
| `DeviceCommons.cpp` | Godot's `rendering_device_commons.cpp` (REN-6): the 232 formats' sizes, blocks, mipmaps, depth, stencil and planes, the name tables, the blend state helpers. |
