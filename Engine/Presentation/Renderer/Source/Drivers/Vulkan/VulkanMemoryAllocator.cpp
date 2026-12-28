// Runic: follows Godot Engine 4.8-stable (6b1d992), thirdparty/vulkan/vk_mem_alloc.cpp and drivers/vulkan/SCsub.

// The Vulkan Memory Allocator's implementation, compiled once for the Renderer. As in Godot's volk build
// (VMA_STATIC_VULKAN_FUNCTIONS 1), VMA calls the global Vulkan functions volk loaded for the instance, never a
// linked Vulkan library.

#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 1
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
// The driver makes VMA's check of the device's maxMemoryAllocationCount itself, through VMA's vkAllocateMemory, so it
// can skip it where Godot's patch to VMA does (VulkanDriver.cpp, AllocateMemoryCounted).
#define VMA_DEBUG_DONT_EXCEED_MAX_MEMORY_ALLOCATION_COUNT 0
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
