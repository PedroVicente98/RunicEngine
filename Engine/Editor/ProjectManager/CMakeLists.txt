# Runic::ProjectManager (Editor, never shipped): the project model (the .runicproject, New from a template, Open,
# the Engine version check, recent projects) and the project manager's panel in the EditorUI shell. EDT-2 (slice 9)
# starts it. yyjson and ImGui are private. Contract: ARCHITECTURE.md.
runic_add_module(ProjectManager
    GROUP Editor
    PUBLIC_DEPS Runic::Core Runic::EditorUI
    PRIVATE_DEPS yyjson::yyjson imgui::imgui)

# The Engine's version (the root project's) and where its templates are: a new project points back at this checkout.
target_compile_definitions(runic_projectmanager PRIVATE
    RUNIC_ENGINE_VERSION="${RunicEngine_VERSION}"
    RUNIC_ENGINE_SOURCE_DIR="${RunicEngine_SOURCE_DIR}")
