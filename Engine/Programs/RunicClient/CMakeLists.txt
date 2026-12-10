# RunicClient: the Engine's own game-agnostic client, on the Engine's entry point. A composition root, not a module.
# Never shipped. Slice 1 puts the window layer (Runic::Window, SDL3) at the bottom of its stack.
add_executable(RunicClient Main.cpp)
target_link_libraries(RunicClient PRIVATE Runic::Application Runic::Window)
runic_apply_toolchain(RunicClient)

if(RUNIC_ENGINE_BUILD_TESTS)
    # On SDL's offscreen video driver, so the check runs without a display.
    add_test(NAME programs.runic_client
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--quit-after|60"
            "-DEXPECT=RUNIC: RunicClient started|RUNIC: window opened [0-9]+x[0-9]+ pixels on offscreen"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
    add_test(NAME programs.runic_client_headless
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--headless|--quit-after|10"
            "-DEXPECT=RUNIC: headless: no window"
            "-DFORBID=RUNIC: window opened"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client_headless PROPERTIES LABELS programs TIMEOUT 60)
endif()
