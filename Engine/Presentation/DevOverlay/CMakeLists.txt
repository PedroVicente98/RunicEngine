# Runic::DevOverlay (Presentation, development builds only): Dear ImGui as an overlay layer, with the OnDevUI hook of
# every layer and the debug layer toggles. DEV-1 (slice 5) starts it. ImGui is private: no ImGui type appears in a
# public header. Its catalog row is DEVELOPMENT, so a shipping build (RUNIC_ENGINE_DEVELOPMENT OFF) never configures
# it. Contract: ARCHITECTURE.md.
runic_add_module(DevOverlay
    GROUP Presentation
    PUBLIC_DEPS Runic::Application Runic::Renderer
    PRIVATE_DEPS imgui::imgui)

# The overlay's shader, baked to SPIR-V at build time by the Renderer's bake tool.
runic_renderer_bake_shader(runic_devoverlay NAME dev_overlay SOURCE Source/Shaders/dev_overlay.glsl
    HEADER DevOverlayShaders.hpp NAMESPACE Runic::DevOverlay::Detail)

# The GPU tests draw on SDL's offscreen window.
if(TARGET RunicDevOverlayTests)
    target_link_libraries(RunicDevOverlayTests PRIVATE Runic::Window)
    # The trace window's geometry (DEV-4) is tested directly, without ImGui: the tests see Source/.
    target_include_directories(RunicDevOverlayTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")
endif()
