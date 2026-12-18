# runic-cook: headless cooking, a plain command-line program on Runic::Importer and Runic::Cooker. A composition root,
# not a module; never shipped. Created by COOK-1 and IMP-1 (slice 12): a project's Content/ imported into Build/Cache,
# its World/*.runicscene cooked into Build/Cooked.
add_executable(runic-cook Main.cpp)
target_link_libraries(runic-cook PRIVATE Runic::Importer Runic::Cooker Runic::Content)
runic_apply_toolchain(runic-cook)

if(RUNIC_ENGINE_BUILD_TESTS)
    # Slice 12: the test project (the Importer's test region placed twice, once mirrored) imports and cooks; a second
    # run finds the source unchanged. RunicClient's and RunicServer's --cooked tests read what it writes.
    set(RUNIC_COOK_TEST_PROJECT "${CMAKE_BINARY_DIR}/runic-cook-test-project" CACHE INTERNAL "")
    add_test(NAME programs.runic_cook
        COMMAND "${CMAKE_COMMAND}" "-DCOOK=$<TARGET_FILE:runic-cook>"
            "-DPROJECT=${CMAKE_CURRENT_SOURCE_DIR}/TestProject"
            "-DGLTF=${PROJECT_SOURCE_DIR}/Engine/Tools/Importer/Tests/Data/test_region.glb"
            "-DOUT=${RUNIC_COOK_TEST_PROJECT}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/CookTestProject.cmake")
    set_tests_properties(programs.runic_cook PROPERTIES LABELS programs TIMEOUT 300 FIXTURES_SETUP runic_cooked_test_project)
endif()
