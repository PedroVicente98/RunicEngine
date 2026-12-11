cmake_minimum_required(VERSION 3.24)
project(FixtureBoundaryIncludes LANGUAGES CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../FixturePrologue.cmake")
# Beta holds derived code (it has Source/Boundary/) and may use Alpha. FIXTURE_BETA picks Beta's folder: BetaClean
# includes Alpha only from Source/Boundary/, BetaLeak also from Source/Device/.
if(NOT FIXTURE_BETA)
    set(FIXTURE_BETA BetaLeak)
endif()
runic_catalog_module(Alpha GROUP Foundation HEADLESS yes)
runic_catalog_module(Beta GROUP Foundation ALLOWS Fixture::Alpha HEADLESS yes)
add_subdirectory(Alpha)
add_subdirectory(${FIXTURE_BETA})
