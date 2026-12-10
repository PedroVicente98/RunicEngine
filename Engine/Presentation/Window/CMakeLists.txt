# Runic::Window (Presentation): an OS window on SDL3, its input and text input turned into AppEvents, gamepads,
# cursors, the hit test of the editor's title bar and the Vulkan surface; the window layer at the bottom of a client's
# stack. WIN-1 (slice 1) starts it. SDL3 is private: no SDL type appears in a public header. Contract: ARCHITECTURE.md.
runic_add_module(Window
    GROUP Presentation
    PUBLIC_DEPS Runic::Application
    PRIVATE_DEPS SDL3::SDL3-static)

# The tests feed SDL events to the private event translation, so they see SDL and Source/.
if(TARGET RunicWindowTests)
    target_link_libraries(RunicWindowTests PRIVATE SDL3::SDL3-static)
    target_include_directories(RunicWindowTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")
endif()
