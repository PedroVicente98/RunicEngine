# RunicClient: the Engine's own game-agnostic client, on the Engine's entry point. A composition root, not a module.
# Never shipped. Slice 0 builds it with no presentation; WIN-1 (slice 1) adds the window layer.
add_executable(RunicClient Main.cpp)
target_link_libraries(RunicClient PRIVATE Runic::Application)
runic_apply_toolchain(RunicClient)

if(RUNIC_ENGINE_BUILD_TESTS)
    add_test(NAME programs.runic_client
        COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND=$<TARGET_FILE:RunicClient>|--quit-after|60"
            "-DEXPECT=RUNIC: RunicClient started"
            -P "${PROJECT_SOURCE_DIR}/tests/programs/RunProgramCheck.cmake")
    set_tests_properties(programs.runic_client PROPERTIES LABELS programs TIMEOUT 60)
endif()
