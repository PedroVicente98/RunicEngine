# @RUNIC_GAME_NAME@: a game on RunicEngine, made from the runic-mmo template. The Engine is a source build found by the
# path @RUNIC_GAME_NAME@.runicproject names (engine.path); -DRUNIC_ENGINE_DIR=<folder> overrides it.
cmake_minimum_required(VERSION 3.24)
project(@RUNIC_GAME_NAME@ LANGUAGES C CXX)

option(@RUNIC_GAME_NAME@_BUILD_CLIENT "Build the client side (the Engine's presentation modules)" ON)
option(@RUNIC_GAME_NAME@_BUILD_EDITOR "Also build the Engine's tools in this tree (the RunicEditor)" OFF)
if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()
set(RUNIC_ENGINE_ENABLE_PRESENTATION ${@RUNIC_GAME_NAME@_BUILD_CLIENT} CACHE BOOL "The Engine's presentation modules")
set(RUNIC_ENGINE_BUILD_TOOLS ${@RUNIC_GAME_NAME@_BUILD_EDITOR} CACHE BOOL "The Engine's tools and the RunicEditor")
set(RUNIC_ENGINE_BUILD_TESTS OFF CACHE BOOL "The Engine's own tests run in the Engine")

# engine.path, read from the project file on every configure, so the file stays the one place it is written.
set(_project_file "${CMAKE_CURRENT_SOURCE_DIR}/@RUNIC_GAME_NAME@.runicproject")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_project_file}")
file(READ "${_project_file}" _project)
string(JSON _engine_path GET "${_project}" engine path)
if(NOT RUNIC_ENGINE_DIR)
    set(RUNIC_ENGINE_DIR "${_engine_path}")
endif()
get_filename_component(RUNIC_ENGINE_DIR "${RUNIC_ENGINE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
unset(_project)
unset(_engine_path)
unset(_project_file)
if(NOT EXISTS "${RUNIC_ENGINE_DIR}/cmake/RunicModule.cmake")
    message(FATAL_ERROR "RunicEngine was not found at '${RUNIC_ENGINE_DIR}': fix engine.path in "
        "@RUNIC_GAME_NAME@.runicproject or pass -DRUNIC_ENGINE_DIR=/path/to/RunicEngine.")
endif()
add_subdirectory("${RUNIC_ENGINE_DIR}" "${CMAKE_BINARY_DIR}/dependencies/engine")

list(APPEND CMAKE_MODULE_PATH "${RUNIC_ENGINE_DIR}/cmake")
include(RunicModule)
set(RUNIC_MODULE_NAMESPACE @RUNIC_GAME_NAME@)

# The game's modules live in Source/<Module>/ (Shared, Server, Client, Editor, as the .runicproject lists them). The
# editor and the programs load them in development once game modules exist in the Engine (GMOD-1).
