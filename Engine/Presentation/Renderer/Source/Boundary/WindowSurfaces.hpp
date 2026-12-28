#pragma once

// The boundary with Runic::Window (RunicDocs › Godot-derived code › The boundary of every derived module):
// the only functions of the Renderer that reach the window. They take the window by reference and
// hand back Vulkan handles and plain sizes; WindowSurfaces.cpp is the one file that includes Window.hpp.

#include "Math.hpp"
#include "RenderDeviceTypes.hpp"
#include "Result.hpp"

#include <volk.h>

#include <vector>

namespace Runic::Window {
class Window;
}

namespace Runic::Renderer::Detail {

// The instance extensions a surface on a window needs (the window system must be running).
std::vector<const char *> WindowSurfaceExtensions();
// A surface for the window on the instance; the caller destroys it.
Core::Result<VkSurfaceKHR> CreateWindowSurface(const Window::Window &window, VkInstance instance);
// The window's drawable size in pixels: what its swapchain should be (Godot's DisplayServer gives the context a
// window's size as a Size2i).
Math::IVec2 WindowDrawableSize(const Window::Window &window);

} // namespace Runic::Renderer::Detail
