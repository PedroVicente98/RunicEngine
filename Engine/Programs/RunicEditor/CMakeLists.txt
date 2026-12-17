# RunicEditor: the Engine's editor in ImGui, on the Engine's entry point. A composition root, not a module; never
# shipped. Slice 9 (EDT-1) opens it: the EditorUI shell with the Viewport, Log and About panels.
add_executable(RunicEditor Main.cpp EditorPanels.cpp)
target_link_libraries(RunicEditor PRIVATE Runic::Application Runic::Window Runic::Renderer Runic::EditorUI
    imgui::imgui)
runic_apply_toolchain(RunicEditor)

if(RUNIC_ENGINE_BUILD_TESTS)
    set(_runic_editor_layouts "${CMAKE_CURRENT_BINARY_DIR}/test_layouts")
    # The editor on SDL's offscreen driver (a Vulkan headless surface): 120 frames with the three panels docked and
    # drawn, the viewport's scene rendered into its render target, validation clean. Skipped where no Vulkan GPU can
    # present to it, unless RUNIC_TEST_REQUIRE_GPU is set (CI sets it).
    add_test(NAME programs.runic_editor
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicEditor>|--quit-after|120|--layouts|${_runic_editor_layouts}/offscreen"
            "-DEXPECT=RUNIC: RunicEditor started|RUNIC: editor: video driver offscreen|RUNIC: editor: 120 frames, up to 3 panels drawn, 0 panel window\\(s\\) of their own, [1-9][0-9]* viewport frames rendered|RUNIC: renderer: [0-9]+ frames drawn"
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_editor PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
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
        set_tests_properties(programs.runic_editor PROPERTIES SKIP_REGULAR_EXPRESSION "${_runic_editor_no_gpu}")
        set_tests_properties(programs.runic_editor_viewports PROPERTIES
            SKIP_REGULAR_EXPRESSION "${_runic_editor_no_gpu}|${_runic_editor_no_display}")
    endif()
endif()
