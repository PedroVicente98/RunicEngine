# Runic::EditorUI (Editor, never shipped): the RunicEditor's shell in ImGui's docking branch: the theme tokens read
# from a JSON file, the Lucide icon font, the Inter and JetBrains Mono text fonts, the panel API, dock layouts saved per user, multi-viewport through ImGui's
# SDL3 backend, and an ImGui renderer on the RenderDevice. EDT-1 (slice 9) starts it. ImGui, SDL and yyjson are
# private: no library type appears in a public header. Contract: ARCHITECTURE.md.
runic_add_module(EditorUI
    GROUP Editor
    PUBLIC_DEPS Runic::Application Runic::Window Runic::Renderer
    PRIVATE_DEPS imgui::imgui imgui::sdl3 SDL3::SDL3-static yyjson::yyjson lucide::font inter::font
        jetbrains_mono::font)

# The editor's ImGui shader, baked to SPIR-V at build time by the Renderer's bake tool.
runic_renderer_bake_shader(runic_editorui NAME editor_ui SOURCE Source/Shaders/editor_ui.glsl
    HEADER EditorUIShaders.hpp NAMESPACE Runic::EditorUI::Detail)

if(TARGET RunicEditorUITests)
    # The tests read what a panel sees through ImGui's own API.
    target_link_libraries(RunicEditorUITests PRIVATE imgui::imgui)
endif()
