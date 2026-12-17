# RunicEngine. Contract of this build: cmake/README.md (BUILD-1 and BUILD-2, slice 0).
cmake_minimum_required(VERSION 3.24)
project(RunicEngine VERSION 0.1.0 LANGUAGES C CXX)

set_property(GLOBAL PROPERTY RUNIC_ENGINE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# ---- 1. What this configuration builds ----------------------------------------------------------------------
option(RUNIC_ENGINE_BUILD_TESTS "Module tests (GoogleTest), the BUILD-1 acceptance tests and the scans" ${PROJECT_IS_TOP_LEVEL})
option(RUNIC_ENGINE_ENABLE_PRESENTATION "Presentation modules (Window, Renderer, Text, UI, Audio...) and RunicClient" ${PROJECT_IS_TOP_LEVEL})
option(RUNIC_ENGINE_BUILD_TOOLS "Tools and editor modules: the Cooker, the Importer, the RunicEditor (never shipped)" ${PROJECT_IS_TOP_LEVEL})
option(RUNIC_ENGINE_DEVELOPMENT "A development build: the development overlay (DevOverlay), Dear ImGui, the CPU timeline's zones and Tracy; OFF ships none of them" ON)
option(RUNIC_ENGINE_BUILD_PROGRAMS "The Engine's own RunicServer, RunicClient and RunicBot (never shipped)" ${PROJECT_IS_TOP_LEVEL})
set(RUNIC_ENGINE_MODULES "ALL" CACHE STRING
    "Engine modules to configure: ALL, or module and interface-target names (plus what their catalog rows allow)")
if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

# ---- 2. Helpers, catalog, toolchain -------------------------------------------------------------------------
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(RunicModule)
set(RUNIC_MODULE_NAMESPACE Runic)
include(RunicModuleCatalog)
if(RUNIC_ENGINE_BUILD_TESTS)
    runic_enable_tests()
endif()

# ---- 3. Third parties ---------------------------------------------------------------------------------------
# Recipes only (BUILD-2): a library is fetched when a configured module links it. The transitional Runic::Runtime
# bundle went with slice 1 (decision D1), once RunicGame's executables linked per-module targets (GAME-0).
include(Dependencies)

# ---- 4. Modules (Engine/<Group>/<Module>/) and the Engine's programs (Engine/Programs/<Program>/) ---------
add_subdirectory(Engine)

# ---- 5. Tests: BUILD-1 acceptance tests and the scans --------------------------------------------------------
if(RUNIC_ENGINE_BUILD_TESTS AND PROJECT_IS_TOP_LEVEL AND NOT RUNIC_BUILD_TESTS_NESTED)
    add_subdirectory(tests/build)
endif()
