# Runic::Renderer (Presentation): Godot's renderer rewritten in Runic types, rung by rung. REN-1 (slice 2) starts it
# with the render device: the RenderingDevice, its render graph and the Vulkan driver, a swapchain per window.
# Vulkan, volk and VMA are private: no Vulkan type appears in a public header. Derived code keeps other modules'
# includes in Public/ and Source/Boundary/ (the configure-time boundary check). Contract: ARCHITECTURE.md.
runic_add_module(Renderer
    GROUP Presentation
    PUBLIC_DEPS Runic::Core Runic::Math
    PRIVATE_DEPS Runic::Window vulkan_headers volk vma)

# The graph's tests drive the private graph with a recording driver; the screen test resizes an SDL window.
if(TARGET RunicRendererTests)
    target_link_libraries(RunicRendererTests PRIVATE Runic::Window SDL3::SDL3-static)
    target_include_directories(RunicRendererTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")
endif()
