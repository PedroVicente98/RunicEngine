# RunicClient: the Engine's own game-agnostic client, on the Engine's entry point. A composition root, not a module.
# Never shipped. Slice 1 puts the window layer (Runic::Window, SDL3) at the bottom of its stack; slice 5 draws a lit
# scene with debug shapes on it through Runic::Renderer, and the development overlay above it in development builds.
add_executable(RunicClient Main.cpp DebugSceneLayer.cpp)
target_link_libraries(RunicClient PRIVATE Runic::Application Runic::Window Runic::Renderer)
runic_apply_toolchain(RunicClient)
# The development overlay (DEV-1) and the layer's OnDevUI exist in development builds only (RUNIC_ENGINE_DEVELOPMENT).
if(TARGET Runic::DevOverlay)
    target_link_libraries(RunicClient PRIVATE Runic::DevOverlay imgui::imgui)
    target_compile_definitions(RunicClient PRIVATE RUNIC_CLIENT_DEV_OVERLAY=1)
endif()

if(RUNIC_ENGINE_BUILD_TESTS)
    # On SDL's offscreen video driver, so the check runs without a display.
    add_test(NAME programs.runic_client
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--quit-after|60"
            "-DEXPECT=RUNIC: RunicClient started|RUNIC: window opened [0-9]+x[0-9]+ pixels on offscreen"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
    # The debug scene on SDL's offscreen driver (a Vulkan headless surface): 60 frames drawn and presented, with the
    # development overlay in development builds. Skipped where no Vulkan GPU can present to it, unless
    # RUNIC_TEST_REQUIRE_GPU is set (CI sets it).
    set(_runic_client_draws "RUNIC: renderer: screen [0-9]+x[0-9]+|RUNIC: renderer: 60 frames drawn")
    if(TARGET Runic::DevOverlay)
        string(APPEND _runic_client_draws "|RUNIC: development overlay on")
    endif()
    add_test(NAME programs.runic_client_draws
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--quit-after|60"
            "-DEXPECT=${_runic_client_draws}"
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client_draws PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
    if(NOT DEFINED ENV{RUNIC_TEST_REQUIRE_GPU})
        set_tests_properties(programs.runic_client_draws PROPERTIES
            SKIP_REGULAR_EXPRESSION "RUNIC: renderer: no Vulkan device")
    endif()
    add_test(NAME programs.runic_client_headless
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--headless|--quit-after|10"
            "-DEXPECT=RUNIC: headless: no window"
            "-DFORBID=RUNIC: window opened"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client_headless PROPERTIES LABELS programs TIMEOUT 60)
endif()
