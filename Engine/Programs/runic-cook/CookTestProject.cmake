# Copies the test project into the build tree with the Importer's test glTF, then cooks it twice with runic-cook: the
# first run imports and cooks, the second finds the source unchanged and cooks again. Used by programs.runic_cook.
#
#   cmake -DCOOK=<runic-cook> -DPROJECT=<TestProject> -DGLTF=<test_region.glb> -DOUT=<folder> -P CookTestProject.cmake
cmake_minimum_required(VERSION 3.24)
file(REMOVE_RECURSE "${OUT}")
file(COPY "${PROJECT}/" DESTINATION "${OUT}")
file(COPY "${GLTF}" DESTINATION "${OUT}/Content/TestRegion")
foreach(run first second)
    execute_process(COMMAND "${COOK}" --project "${OUT}" --namespace engine
        RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 300)
    message("${out}${err}")
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "runic-cook (${run} run) exited with ${result}")
    endif()
    set(${run}_log "${out}${err}")
endforeach()
foreach(expected
        "runic-cook: imported 1, unchanged 0, failed 0"
        "runic-cook: scene engine:world/test_region \\(2 placements\\)"
        "warning: .*Pillar"
        "runic-cook: cooked 1 scene\\(s\\): 1 mesh\\(es\\), 2 collision\\(s\\), 1 cell\\(s\\)")
    if(NOT first_log MATCHES "${expected}")
        message(FATAL_ERROR "the first run did not print: ${expected}")
    endif()
endforeach()
if(NOT second_log MATCHES "runic-cook: imported 0, unchanged 1, failed 0")
    message(FATAL_ERROR "the second run imported again")
endif()
foreach(file catalog.txt)
    if(NOT EXISTS "${OUT}/Build/Cooked/${file}")
        message(FATAL_ERROR "no ${file} in Build/Cooked")
    endif()
endforeach()
