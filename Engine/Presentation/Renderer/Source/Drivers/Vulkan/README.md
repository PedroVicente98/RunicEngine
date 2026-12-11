# Renderer › Source/Drivers/Vulkan

The Vulkan driver, derived from Godot's `drivers/vulkan`. Filled by REN-1. Vulkan comes through volk (the loader is
opened at run time) and memory through the Vulkan Memory Allocator.

| File | Holds |
| --- | --- |
| `VulkanContext.hpp`, `.cpp` | The instance, the validation layer and its messenger, the GPU list and choice, surfaces. |
| `VulkanDriver.hpp`, `.cpp` | The device, its queue, memory, buffers, textures, shaders, pipelines, render passes, swapchains, commands, names and labels. |
| `VulkanMemoryAllocator.cpp` | VMA's implementation, compiled once. |
