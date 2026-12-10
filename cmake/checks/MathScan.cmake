# Math scan (MATH-1; "No other module defines math types": RunicDocs › Godot-derived code › Runic::Math).
#
#   cmake -DROOT=<repository> -P MathScan.cmake
#
# Fails when a file outside the Math module includes a GLM header or names glm:: in its code. Every other module
# uses GLM's types and functions under their Runic names (Runic::Math, Math.hpp).
cmake_minimum_required(VERSION 3.24)
if(NOT DEFINED ROOT)
    message(FATAL_ERROR "MathScan: -DROOT=... is required")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/ScanCommon.cmake")

set(_math_module "Math")
get_filename_component(ROOT "${ROOT}" ABSOLUTE)
runic_scan_files("${ROOT}" files)
set(errors "")
foreach(file IN LISTS files)
    runic_scan_module_of("${file}" own)
    if(own STREQUAL _math_module)
        continue()
    endif()
    runic_scan_includes("${ROOT}/${file}" includes)
    foreach(inc IN LISTS includes)
        if(inc MATCHES "^glm/")
            list(APPEND errors
                "RUNIC: ${file}: includes \"${inc}\"; only Runic::Math includes GLM, use Math.hpp and the Runic names")
        endif()
    endforeach()
    runic_scan_code("${ROOT}/${file}" code)
    if(code MATCHES "glm::([A-Za-z_0-9]+)")
        list(APPEND errors
            "RUNIC: ${file}: names glm::${CMAKE_MATCH_1}; only Runic::Math uses GLM, use its Runic name (Math.hpp)")
    endif()
endforeach()

if(errors)
    runic_scan_fail("${errors}")
endif()
list(LENGTH files count)
message(STATUS "RUNIC: math scan passed (${count} files)")
