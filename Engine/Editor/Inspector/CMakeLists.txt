# Runic::Inspector (Editor, never shipped): the editor's inspectors over runtime modules and the Panels that draw them.
# EDT-3 (slice 11) starts it with the Physics Panel's model and the Physics Panel. ImGui is private. Contract:
# ARCHITECTURE.md.
runic_add_module(Inspector
    GROUP Editor
    PUBLIC_DEPS Runic::EditorUI Runic::Simulation
    PRIVATE_DEPS imgui::imgui)

# The Panel's tests run ImGui frames themselves.
if(TARGET RunicInspectorTests)
    target_link_libraries(RunicInspectorTests PRIVATE imgui::imgui)
endif()
