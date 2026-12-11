# Renderer › Source/Device

The render device, derived from Godot's `servers/rendering`. Filled by REN-1.

| File | Holds |
| --- | --- |
| `RenderDevice.cpp` | The device: the GPU choice, resources in handle pools, staging uploads and readbacks, draw and compute lists, screens, frames in flight, deferred frees. |
| `DeviceResources.hpp` | The device's private state (`RenderDevice::Impl`), its resources and the handle pool. |
| `RenderGraph.hpp`, `RenderGraph.cpp` | The render graph: commands, their dependencies, levels, grouped barriers and labels. |
| `DeviceDriver.hpp` | The driver interface the graph and the device call; the barrier vocabulary. |
| `DataFormats.cpp` | Format sizes. |
