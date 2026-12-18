# RunicClient: the Engine's own game-agnostic client, on the Engine's entry point. A composition root, not a module.
# Never shipped. Slice 1 puts the window layer (Runic::Window, SDL3) at the bottom of its stack; slice 5 draws a lit
# scene with debug shapes on it through Runic::Renderer, and the development overlay above it in development builds.
add_executable(RunicClient Main.cpp DebugSceneLayer.cpp MovingEntities.cpp WalkScene.cpp SpatialScene.cpp CookedWorld.cpp)
# Slice 8 adds the moving-entities scene: a local simulation (Runic::Simulation) extracted by Runic::Client; slice 10 the
# walk scene, whose physics comes through the Simulation (Runic::Physics is its public dependency); slice 14 the spatial
# scene (Runic::Spatial's index, volumes and their debug drawing); slice 12 the cooked world (Runic::Assets reads it).
target_link_libraries(RunicClient PRIVATE Runic::Application Runic::Window Runic::Renderer Runic::Simulation
    Runic::Spatial Runic::Client Runic::Assets)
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
    # Slice 8: the moving entities drawn from the RenderFrame alone, 20 km from the world's origin: the walkers move
    # through commands, the presenter made the 21 shapes once and moves only the walkers, and validation stays clean.
    add_test(NAME programs.runic_client_moving
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--moving-entities|--quit-after|120"
            "-DEXPECT=RUNIC: moving entities: 16 walkers and 4 crates at \\(20000, 0, -15000\\)|RUNIC: presenter: [0-9]+ frames presented, 21 shapes held, 21 made, [1-9][0-9]* updated|RUNIC: moving entities: 16 walkers steered by [1-9][0-9]* commands"
            "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: "
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client_moving PROPERTIES LABELS programs TIMEOUT 60
        ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen")
    if(NOT DEFINED ENV{RUNIC_TEST_REQUIRE_GPU})
        set_tests_properties(programs.runic_client_moving PROPERTIES
            SKIP_REGULAR_EXPRESSION "RUNIC: renderer: no Vulkan device")
    endif()
    # Slice 10: the capsule walks on terrain 8,600 km out under keys pressed by the script layer (R, Space, R), through
    # the Input layer, the Commands phase and the physics bridge. Headless: the walk needs no GPU.
    add_test(NAME programs.runic_client_walk
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--walk|--walk-script|--headless|--quit-after|360"
            "-DEXPECT=RUNIC: walk script: key 21 pressed at frame 30|RUNIC: walk script: key 44 pressed at frame 120|RUNIC: walk scene: the capsule walked [0-9]+\\.[0-9] m on terrain 8602 km from the origin, jumps 1, marks 0, highest [0-9.]+ m, ends on the ground"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client_walk PROPERTIES LABELS programs TIMEOUT 60)
    # Slice 14 (WORLD-2): the spatial scene headless; every query matches testing every walker, walkers reach the cave.
    add_test(NAME programs.runic_client_spatial
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--spatial|--headless|--quit-after|300"
            "-DEXPECT=RUNIC: spatial scene: 150 walkers in [0-9]+ cells of [0-9]+ columns \\([0-9]+ cell changes\\), [1-9][0-9]* queries matched testing every walker \\([0-9]+ found, 0 differed\\), [1-9][0-9]* walker positions inside the cave, volumes 4 \\(3 rule areas, 1 need a Physics body, 1 indivisible\\)"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client_spatial PROPERTIES LABELS programs TIMEOUT 60)
    # Slice 12 (COOK-1, IMP-1): runic-cook's test project (programs.runic_cook writes it) drawn and walked: its meshes
    # through the renderer in their render cells 8,600 km out, the capsule on their cooked collision, on the original
    # placement and on the mirrored one. Needs the tools (runic-cook) and a Vulkan GPU, as the other drawing tests.
    if(RUNIC_ENGINE_BUILD_TOOLS)
        set(_runic_cooked "${CMAKE_BINARY_DIR}/runic-cook-test-project/Build/Cooked")
        foreach(_runic_case "cooked|-10,1,10" "cooked_mirrored|50,1,10")
            string(REPLACE "|" ";" _runic_case "${_runic_case}")
            list(GET _runic_case 0 _runic_name)
            list(GET _runic_case 1 _runic_spawn)
            add_test(NAME programs.runic_client_${_runic_name}
                COMMAND "${CMAKE_COMMAND}"
                    "-DCOMMAND=$<TARGET_FILE:RunicClient>|--cooked|${_runic_cooked}|--cooked-spawn|${_runic_spawn}|--walk-script|--quit-after|360"
                    "-DEXPECT=RUNIC: walk scene: [1-9][0-9]* cooked bodies from 1 cell\\(s\\)|RUNIC: cooked world: 1 meshes, 2 instances in their render cells|RUNIC: walk scene: the capsule walked [1-9][0-9]*\\.[0-9] m on cooked ground 8600 km from the origin, jumps 1, marks 0, highest [0-9.]+ m, ends on the ground|RUNIC: cooked world: up to [1-9][0-9]* instances visible"
                    "-DFORBID=RUNIC: renderer: validation reported|RUNIC: vulkan: "
                    -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
            set_tests_properties(programs.runic_client_${_runic_name} PROPERTIES LABELS programs TIMEOUT 60
                ENVIRONMENT "SDL_VIDEO_DRIVER=offscreen" FIXTURES_REQUIRED runic_cooked_test_project)
            if(NOT DEFINED ENV{RUNIC_TEST_REQUIRE_GPU})
                set_tests_properties(programs.runic_client_${_runic_name} PROPERTIES
                    SKIP_REGULAR_EXPRESSION "RUNIC: renderer: no Vulkan device")
            endif()
        endforeach()
    endif()
    add_test(NAME programs.runic_client_headless
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--headless|--quit-after|10"
            "-DEXPECT=RUNIC: headless: no window"
            "-DFORBID=RUNIC: window opened"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client_headless PROPERTIES LABELS programs TIMEOUT 60)
endif()
