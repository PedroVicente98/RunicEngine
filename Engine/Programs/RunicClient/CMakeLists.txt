# RunicClient: the Engine's own game-agnostic client, on the Engine's entry point. A composition root, not a module.
# Never shipped. Slice 1 puts the window layer (Runic::Window, SDL3) at the bottom of its stack; slice 2 draws a
# triangle on it through Runic::Renderer.
add_executable(RunicClient Main.cpp TriangleLayer.cpp)
target_link_libraries(RunicClient PRIVATE Runic::Application Runic::Window Runic::Renderer)
runic_apply_toolchain(RunicClient)
# The triangle's GLSL, compiled to SPIR-V at build time (REN-2): ClientShaders.hpp in the build tree.
runic_renderer_bake_shader(RunicClient NAME client_triangle SOURCE Shaders/triangle.glsl
    HEADER ClientShaders.hpp NAMESPACE RunicClient)

if(RUNIC_ENGINE_BUILD_TESTS)
    # On SDL's offscreen video driver, so the check runs without a display.
    add_test(NAME programs.runic_client
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--quit-after|60"
            "-DEXPECT=RUNIC: RunicClient started|RUNIC: window opened [0-9]+x[0-9]+ pixels on offscreen"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
    # The triangle on SDL's offscreen driver (a Vulkan headless surface): 60 frames drawn and presented. Skipped
    # where no Vulkan GPU can present to it, unless RUNIC_TEST_REQUIRE_GPU is set (CI sets it).
    add_test(NAME programs.runic_client_draws
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--quit-after|60"
            "-DEXPECT=RUNIC: renderer: screen [0-9]+x[0-9]+|RUNIC: renderer: 60 frames drawn"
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
