# Renderer › Source/Drivers/Vulkan

The Vulkan driver, derived from Godot's `drivers/vulkan`. Filled by REN-1. Vulkan comes through volk (the loader is
opened at run time) and memory through the Vulkan Memory Allocator.

| File | Holds |
| --- | --- |
| `VulkanContext.hpp`, `.cpp` | Godot's `rendering_context_driver_vulkan` (REN-6): the instance and its extensions, the validation layer and its messenger, the devices, surfaces, the memory report. |
| `VulkanDriver.hpp`, `.cpp` | Godot's `rendering_device_driver_vulkan` whole (REN-6): the device and its extensions, memory, buffers, textures, samplers, barriers, queues, swap chains, shaders, uniform sets, transfers, render passes, pipelines, compute, ray tracing, queries, labels, breadcrumbs. |
| `VulkanShaderContainer.hpp`, `.cpp` | Godot's `rendering_shader_container_vulkan` (REN-6): SPIR-V compressed with smol-v and zstd in the shader container. |
| `VulkanHooks.hpp`, `.cpp` | Godot's `vulkan_hooks`: where a host can create the instance and device itself. |
| `VulkanMemoryAllocator.cpp` | VMA's implementation, compiled once. |
