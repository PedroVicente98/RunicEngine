// The boundary with Runic::Window: the window's Vulkan extensions, surface and size, in the Renderer's
// types. The rest of the module never includes Window.hpp.

#include "Boundary/WindowSurfaces.hpp"

#include "Window.hpp"

namespace Runic::Renderer::Detail {

std::vector<const char *> WindowSurfaceExtensions() {
    const std::span<const char *const> extensions = Window::Window::RequiredVulkanInstanceExtensions();
    return {extensions.begin(), extensions.end()};
}

Core::Result<VkSurfaceKHR> CreateWindowSurface(const Window::Window &window, VkInstance instance) {
    auto surface = window.CreateVulkanSurface(static_cast<Window::VulkanInstanceHandle>(instance));
    if (!surface) {
        return surface.GetError();
    }
    return reinterpret_cast<VkSurfaceKHR>(surface.Value());
}

Math::IVec2 WindowDrawableSize(const Window::Window &window) {
    const Window::PixelSize size = window.DrawableSize();
    return {static_cast<int>(size.width), static_cast<int>(size.height)};
}

} // namespace Runic::Renderer::Detail
