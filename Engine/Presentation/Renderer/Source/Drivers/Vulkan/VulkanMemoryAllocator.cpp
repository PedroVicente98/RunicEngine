// The Vulkan Memory Allocator's implementation, compiled once for the Renderer. Its functions come from
// volk through VmaVulkanFunctions (VulkanDriver::Initialize), never from a linked Vulkan library.

#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
