# RunicEditor: the Engine's editor in ImGui, on the Engine's entry point. A composition root, not a module; never
# shipped. Slice 9 (EDT-1) opens it: the EditorUI shell with the Viewport, Log and About panels; EDT-2 adds the
# project manager's panel and the local world (a simulation in the editor) with the Outliner and the Inspector;
# SCENE-1 opens and saves that world as a .runicscene.
add_executable(RunicEditor Main.cpp EditorPanels.cpp LocalWorld.cpp)
target_link_libraries(RunicEditor PRIVATE Runic::Application Runic::Window Runic::Renderer Runic::EditorUI Runic::Inspector
    Runic::ProjectManager Runic::Scene Runic::Client Runic::Simulation Runic::Spatial Runic::ECS Runic::Math imgui::imgui)
runic_apply_toolchain(RunicEditor)

if(RUNIC_ENGINE_BUILD_TESTS)
    set(_runic_editor_layouts "${CMAKE_CURRENT_BINARY_DIR}/test_layouts")
    # The editor on SDL's offscreen driver (a Vulkan headless surface): 120 frames with the three panels docked and
    # drawn, the viewport's scene rendered into its render target, validation clean; since slice 11 the local world's
# bodies drawn as the server sees them (EDT-3's physics geometry layer). Skipped where no Vulkan GPU can
    # present to it, unless RUNIC_TEST_REQUIRE_GPU is set (CI sets it).
    add_test(NAME programs.runic_editor
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicEditor>|--play|--quit-after|120|--layouts|${_runic_editor_layouts}/offscreen"
            "-DEXPECT=RUNIC: RunicEditor started|RUNIC: editor: video driver offscreen|RUNIC: editor: local world with 8 entities|RUNIC: editor: 120 frames, up to [4-9] panels drawn, 0 panel window\\(s\\) of their own, [1-9][0-9]* viewport frames rendered|RUNIC: editor: the Outliner listed 8 entities|RUNIC: editor: the local world runs physics: 8 bodies|the server view drew up to [1-9][0-9]* line vertices|RUNIC: renderer: [0-9]+ frames drawn|RUNIC: Simulation layer ran 120 master ticks"
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_editor PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
    # A project opened at start (EDT-2): TestProject asks for Engine 0.0.1, so the version check's message shows.
    add_test(NAME programs.runic_editor_project
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicEditor>|--quit-after|30|--layouts|${_runic_editor_layouts}/project|--project|${CMAKE_CURRENT_SOURCE_DIR}/TestProject"
            "-DEXPECT=RUNIC: editor: project EngineTestProject opened .*This project asks for Engine 0\\.0\\.1; this is Engine ${RunicEngine_VERSION}\\.|RUNIC: editor: 30 frames"
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_editor_project PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
    # The local world as a scene (SCENE-1): a run with a new scene file writes it at exit, the next opens it again.
    set(_runic_editor_scene "${CMAKE_CURRENT_BINARY_DIR}/test_scene/Local.runicscene")
    add_test(NAME programs.runic_editor_scene_clean COMMAND "${CMAKE_COMMAND}" -E rm -f "${_runic_editor_scene}")
    set_tests_properties(programs.runic_editor_scene_clean PROPERTIES LABELS programs
        FIXTURES_SETUP runic_editor_scene_clean)
    add_test(NAME programs.runic_editor_scene_save
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicEditor>|--quit-after|20|--layouts|${_runic_editor_layouts}/scene|--scene|${_runic_editor_scene}|--save-scene-at-exit"
            "-DEXPECT=RUNIC: editor: local world with 8 entities|RUNIC: editor: scene saved: .*Local\\.runicscene \\(8 entities\\)"
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: |RUNIC: scene: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_editor_scene_save PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen" FIXTURES_REQUIRED runic_editor_scene_clean
        FIXTURES_SETUP runic_editor_scene_saved)
    add_test(NAME programs.runic_editor_scene_open
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicEditor>|--quit-after|20|--layouts|${_runic_editor_layouts}/scene|--scene|${_runic_editor_scene}|--save-scene-at-exit"
            "-DEXPECT=RUNIC: editor: scene .*Local\\.runicscene opened: 8 entities, 0 problem\\(s\\)|RUNIC: editor: the Outliner listed 8 entities|RUNIC: editor: scene saved: "
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: |RUNIC: scene: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_editor_scene_open PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen" FIXTURES_REQUIRED runic_editor_scene_saved)
    # A panel dragged out becomes its own window: on X11 (XWayland included), the About panel moved past the main
    # window's edge gets an OS window with its own swapchain. Needs a display: skipped without one (no X server), and
    # where no Vulkan GPU presents, unless RUNIC_TEST_REQUIRE_GPU is set.
    add_test(NAME programs.runic_editor_viewports
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicEditor>|--quit-after|60|--float-panel|--layouts|${_runic_editor_layouts}/x11"
            "-DEXPECT=RUNIC: editor: video driver x11, panels in their own windows on|RUNIC: editor: 1 panel window\\(s\\) of their own"
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_editor_viewports PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=x11")
    # No X server (a CI runner, a Wayland session without XWayland): the viewports check is skipped even when a GPU is
    # required, since it needs a display, not only a GPU.
    set(_runic_editor_no_gpu "the editor needs a Vulkan GPU|RUNIC: renderer: no Vulkan device")
    set(_runic_editor_no_display "SDL could not start its video")
    if(DEFINED ENV{RUNIC_TEST_REQUIRE_GPU})
        set_tests_properties(programs.runic_editor_viewports PROPERTIES
            SKIP_REGULAR_EXPRESSION "${_runic_editor_no_display}")
    else()
        set_tests_properties(programs.runic_editor programs.runic_editor_project programs.runic_editor_scene_save
            programs.runic_editor_scene_open PROPERTIES
            SKIP_REGULAR_EXPRESSION "${_runic_editor_no_gpu}")
        set_tests_properties(programs.runic_editor_viewports PROPERTIES
            SKIP_REGULAR_EXPRESSION "${_runic_editor_no_gpu}|${_runic_editor_no_display}")
    endif()
endif()
