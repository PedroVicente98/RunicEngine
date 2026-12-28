# BUILD-1 acceptance tests (contract: cmake/README.md).
#
# Added by the Engine when RUNIC_ENGINE_BUILD_TESTS is ON, or run on their own without configuring any
# Engine third party:
#   cmake -S tests/build -B build/build-tests -G Ninja && ctest --test-dir build/build-tests
#
# Every test configures a fixture under fixtures/ (or runs a check script) against this repository's
# cmake/ helpers.

cmake_minimum_required(VERSION 3.24)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(RunicEngineBuildTests LANGUAGES NONE)
    enable_testing()
endif()

get_filename_component(RUNIC_BUILD_TESTS_ENGINE "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(RUNIC_BUILD_TESTS_FIXTURES "${CMAKE_CURRENT_LIST_DIR}/fixtures")
set(RUNIC_BUILD_TESTS_WORK "${CMAKE_CURRENT_BINARY_DIR}/work")
set(RUNIC_BUILD_TESTS_CHECKS "${RUNIC_BUILD_TESTS_ENGINE}/cmake/checks")

# runic_fixture_test(<name> FIXTURE <dir> EXPECT <outcome> [REGEX <re>] [TEST_REGEX <re>]
#                    [ARGS <arg>...] [ABSENT <path>...] [LABEL <label>])
function(runic_fixture_test name)
    cmake_parse_arguments(T "" "FIXTURE;EXPECT;REGEX;TEST_REGEX;LABEL" "ARGS;ABSENT" ${ARGN})
    if(NOT T_LABEL)
        set(T_LABEL build)
    endif()
    string(REPLACE ";" "|" args "${T_ARGS}")
    string(REPLACE ";" "|" absent "${T_ABSENT}")
    add_test(NAME ${T_LABEL}.${name}
        COMMAND "${CMAKE_COMMAND}"
            "-DFIXTURE=${T_FIXTURE}"
            "-DWORK=${RUNIC_BUILD_TESTS_WORK}/${name}"
            "-DENGINE=${RUNIC_BUILD_TESTS_ENGINE}"
            "-DEXPECT=${T_EXPECT}"
            "-DEXPECT_REGEX=${T_REGEX}"
            "-DTEST_REGEX=${T_TEST_REGEX}"
            "-DARGS=${args}"
            "-DABSENT=${absent}"
            "-DGENERATOR=${CMAKE_GENERATOR}"
            -P "${CMAKE_CURRENT_LIST_DIR}/RunFixture.cmake")
    set_tests_properties(${T_LABEL}.${name} PROPERTIES LABELS "${T_LABEL}")
endfunction()

# runic_script_test(<name> SCRIPT <file> EXPECT <pass|fail> [REGEX <re>] [ARGS <-Dk=v>...])
function(runic_script_test name)
    cmake_parse_arguments(T "" "SCRIPT;EXPECT;REGEX" "ARGS" ${ARGN})
    string(REPLACE ";" "|" args "${T_ARGS}")
    add_test(NAME checks.${name}
        COMMAND "${CMAKE_COMMAND}"
            "-DSCRIPT=${T_SCRIPT}"
            "-DEXPECT=${T_EXPECT}"
            "-DEXPECT_REGEX=${T_REGEX}"
            "-DARGS=${args}"
            -P "${CMAKE_CURRENT_LIST_DIR}/RunScript.cmake")
    set_tests_properties(checks.${name} PROPERTIES LABELS checks)
endfunction()

set(F "${RUNIC_BUILD_TESTS_FIXTURES}")

# ---- runic_add_module: layout, targets, tests ----
runic_fixture_test(module_layout FIXTURE "${F}/module_layout" EXPECT pass
    REGEX "RUNIC: link checks passed"
    TEST_REGEX "AlphaValue\\.Answer")
runic_fixture_test(header_only_module FIXTURE "${F}/header_only_module" EXPECT pass)
runic_fixture_test(source_not_exported FIXTURE "${F}/source_not_exported" EXPECT build-fail
    REGEX "AlphaInternal\\.hpp")

# ---- runic_pinned_source_dir: a moved pin is used by a build tree that remembers the old one ----
runic_fixture_test(pinned_source_dir FIXTURE "${F}/pinned_source_dir" EXPECT pass
    REGEX "fixture: pinned source folders as expected"
    ARGS "-DFETCHCONTENT_SOURCE_DIR_MOVED:PATH=${F}/cpu_baseline"
         "-DFETCHCONTENT_SOURCE_DIR_NOTYET:PATH=${F}/cpu_baseline"
         "-DFETCHCONTENT_SOURCE_DIR_OVERRIDE:PATH=${RUNIC_BUILD_TESTS_WORK}/developer-folder"
         "-DFIXTURE_OVERRIDE_DIR=${RUNIC_BUILD_TESTS_WORK}/developer-folder")

# ---- catalog and dependency rules ----
runic_fixture_test(not_in_catalog FIXTURE "${F}/not_in_catalog" EXPECT configure-fail
    REGEX "RUNIC:[^\n]*Alpha[^\n]*catalog")
runic_fixture_test(forbidden_link FIXTURE "${F}/forbidden_link" EXPECT configure-fail
    REGEX "RUNIC:[^\n]*Beta[^\n]*Fixture::Alpha")
runic_fixture_test(public_third_party FIXTURE "${F}/public_third_party" EXPECT configure-fail
    REGEX "RUNIC:[^\n]*fixture_thirdparty[^\n]*PUBLIC")
runic_fixture_test(wrong_direction FIXTURE "${F}/wrong_direction" EXPECT configure-fail
    REGEX "RUNIC:[^\n]*Runic::Alpha[^\n]*RunicPlatform::Transport")
runic_fixture_test(interface_target FIXTURE "${F}/interface_target" EXPECT configure-fail
    REGEX "RUNIC: interface target[^\n]*Port[^\n]*Runic::Core")
# The opt-in native target (ECS-1: Runic::ECSNative): any module whose row allows the native target's module may
# link it PRIVATE, and configure lists every module that does.
runic_fixture_test(native_target FIXTURE "${F}/native_target" EXPECT pass
    REGEX "RUNIC: native target Fixture::AlphaNative \\(fixturelib, discouraged\\) is linked by: Fixture::Beta\n")
runic_fixture_test(native_target_public FIXTURE "${F}/native_target_public" EXPECT configure-fail
    REGEX "RUNIC: module Fixture::Beta links the native target Fixture::AlphaNative PUBLIC")
runic_fixture_test(native_target_not_allowed FIXTURE "${F}/native_target_not_allowed" EXPECT configure-fail
    REGEX "RUNIC: module Fixture::Beta links the native target Fixture::AlphaNative, but its catalog row does not allow Fixture::Alpha")

# ---- headless check ----
runic_fixture_test(headless_module FIXTURE "${F}/headless_module" EXPECT configure-fail
    REGEX "RUNIC: headless target Fixture::Alpha reaches presentation target fake_sdl through")
runic_fixture_test(headless_executable FIXTURE "${F}/headless_executable" EXPECT configure-fail
    REGEX "RUNIC: headless target FixtureServer reaches presentation target fake_sdl through")
runic_fixture_test(headless_executable_clean FIXTURE "${F}/headless_executable" EXPECT pass
    ARGS "-DFIXTURE_CLEAN=ON"
    REGEX "RUNIC: link checks passed")
runic_fixture_test(shipping_executable FIXTURE "${F}/shipping_executable" EXPECT configure-fail
    REGEX "RUNIC: shipping target FixtureClient reaches development target fake_imgui through fake_overlay")
runic_fixture_test(shipping_executable_clean FIXTURE "${F}/shipping_executable" EXPECT pass
    ARGS "-DFIXTURE_CLEAN=ON"
    REGEX "RUNIC: link checks passed")

# ---- BUILD-2: unique public header paths ----
set(P "${F}/public_header_paths")
runic_fixture_test(public_header_duplicate FIXTURE "${P}" EXPECT configure-fail
    REGEX "RUNIC: header path Shared/Name\\.hpp is exported by both Fixture::Alpha and Fixture::Beta:")
runic_fixture_test(public_header_duplicate_case FIXTURE "${P}" EXPECT configure-fail
    ARGS "-DFIXTURE_BETA=BetaCase"
    REGEX "RUNIC: header path Shared/Name\\.hpp is exported by both Fixture::Alpha and Fixture::Beta \\(as shared/name\\.hpp\\)")
runic_fixture_test(public_header_duplicate_interface FIXTURE "${P}" EXPECT configure-fail
    ARGS "-DFIXTURE_BETA=BetaPort"
    REGEX "RUNIC: header path Port/PortApi\\.hpp is exported by both Fixture::Port and Fixture::Beta:")
runic_fixture_test(public_header_unique FIXTURE "${P}" EXPECT pass
    ARGS "-DFIXTURE_BETA=BetaUnique"
    REGEX "RUNIC: public header paths are unique \\(3 headers\\)")

# ---- REN-1: derived code includes other modules only from Public/ and Source/Boundary/ ----
set(B "${F}/boundary_includes")
runic_fixture_test(boundary_include_leak FIXTURE "${B}" EXPECT configure-fail
    REGEX "RUNIC: derived code Fixture::Beta Source/Device/BetaDevice\\.cpp includes AlphaApi\\.hpp of Fixture::Alpha")
runic_fixture_test(boundary_include_clean FIXTURE "${B}" EXPECT pass
    ARGS "-DFIXTURE_BETA=BetaClean"
    REGEX "RUNIC: derived code includes no other module \\(1 files\\)")

# ---- BUILD-2: modules from the catalog ----
set(C "${F}/catalog_modules")
runic_fixture_test(catalog_modules FIXTURE "${C}" EXPECT pass
    REGEX "FIXTURE: targets \\[Alpha Beta Port Foundation\\]")
runic_fixture_test(catalog_modules_options FIXTURE "${C}" EXPECT pass
    ARGS "-DFIXTURE_PRESENTATION=ON" "-DFIXTURE_TOOLS=ON"
    REGEX "FIXTURE: targets \\[Alpha Beta View Forge Port Foundation Presentation Tools\\]")
runic_fixture_test(catalog_modules_allowlist FIXTURE "${C}" EXPECT pass
    ARGS "-DFIXTURE_PRESENTATION=ON" "-DFIXTURE_MODULES=View"
    REGEX "FIXTURE: targets \\[Alpha Beta View Foundation Presentation\\]")
runic_fixture_test(catalog_modules_none FIXTURE "${C}" EXPECT pass
    ARGS "-DFIXTURE_MODULES="
    REGEX "FIXTURE: targets \\[\\]")
runic_fixture_test(catalog_modules_stray FIXTURE "${C}" EXPECT configure-fail
    ARGS "-DFIXTURE_ROOT=Stray"
    REGEX "RUNIC: Stray/Foundation/Stray/CMakeLists\\.txt has no catalog row")

# ---- BUILD-2: third parties by need ----
set(T "${F}/third_party_need")
runic_fixture_test(third_party_by_need FIXTURE "${T}" EXPECT pass
    REGEX "RUNIC: third party fakelib configured \\(fake::lib\\)")
runic_fixture_test(third_party_unused FIXTURE "${T}" EXPECT pass
    ARGS "-DFIXTURE_USERS=Gamma"
    ABSENT "fakelib-configured.txt" "fakelib-build")
runic_fixture_test(third_party_not_in_row FIXTURE "${T}" EXPECT configure-fail
    ARGS "-DFIXTURE_USERS=Delta"
    REGEX "RUNIC: module Fixture::Delta links fakelib, which is neither")

# ---- CPU baseline (x86-64 GCC and Clang only) ----
if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND NOT CMAKE_HOST_WIN32)
    runic_fixture_test(cpu_baseline_default FIXTURE "${F}/cpu_baseline" EXPECT pass
        ARGS "-DFIXTURE_EXPECT_BASELINE=ON")
    runic_fixture_test(cpu_baseline_none FIXTURE "${F}/cpu_baseline" EXPECT pass
        ARGS "-DRUNIC_CPU_BASELINE=none")
endif()

# ---- the Engine itself: headless configure, no presentation library configured ----
# No godot-cpp build tree and no libgodot: no configuration of the Engine builds Godot (v5, slice 0).
runic_fixture_test(engine_headless_configure FIXTURE "${RUNIC_BUILD_TESTS_ENGINE}" EXPECT pass
    ARGS "-DRUNIC_ENGINE_ENABLE_PRESENTATION=OFF"
         "-DRUNIC_ENGINE_BUILD_TOOLS=OFF" "-DRUNIC_ENGINE_BUILD_TESTS=OFF"
    REGEX "RUNIC: link checks passed"
    ABSENT "godot-cpp" "godot" "bin/libgodot.linuxbsd.editor.x86_64.so")

# ---- scans ----
set(S "${F}/scan_tree")
runic_script_test(public_header_forbidden
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/PublicHeaderScan.cmake" EXPECT fail
    REGEX "RUNIC:[^\n]*AlphaWorld\\.hpp[^\n]*flecs"
    ARGS "-DROOT=${S}/public_forbidden" "-DCATALOG=${S}/public_forbidden/catalog.cmake")
runic_script_test(public_header_exception
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/PublicHeaderScan.cmake" EXPECT pass
    ARGS "-DROOT=${S}/public_exception" "-DCATALOG=${S}/public_exception/catalog.cmake")
runic_script_test(source_include_scan
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/SourceIncludeScan.cmake" EXPECT fail
    REGEX "RUNIC:[^\n]*Beta\\.cpp[^\n]*Alpha/Source"
    ARGS "-DROOT=${S}/source_include")
runic_script_test(docs_check_missing
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/DocsCheck.cmake" EXPECT fail
    REGEX "RUNIC:[^\n]*Alpha[^\n]*ARCHITECTURE\\.md"
    ARGS "-DROOT=${S}/docs_check" "-DCHANGED=${S}/docs_check/changes_code_only.txt")
runic_script_test(docs_check_complete
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/DocsCheck.cmake" EXPECT pass
    ARGS "-DROOT=${S}/docs_check" "-DCHANGED=${S}/docs_check/changes_with_docs.txt")

# ---- Only Runic::Math uses GLM (MATH-1) ----
runic_script_test(math_outside
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/MathScan.cmake" EXPECT fail
    REGEX "RUNIC:[^\n]*Alpha\\.cpp[^\n]*glm::length"
    ARGS "-DROOT=${S}/math_outside")

# ---- No module uses godot-cpp (v5: Godot is never linked) ----
runic_script_test(public_header_godot_outside
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/PublicHeaderScan.cmake" EXPECT fail
    REGEX "RUNIC:[^\n]*PhysicsView\\.cpp[^\n]*Godot"
    ARGS "-DROOT=${S}/godot_outside" "-DCATALOG=${S}/godot_outside/catalog.cmake")

# ---- Godot-derived files carry Godot's license header whole (RunicDocs › Godot-derived code; Phase B) ----
runic_script_test(godot_header_broken
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/GodotHeaderScan.cmake" EXPECT fail
    REGEX "RUNIC:[^\n]*Broken\\.hpp[^\n]*border line"
    ARGS "-DROOT=${S}/godot_header")

# ---- CI hardening: every Action pinned to a full commit SHA (security requirement of BUILD-1) ----
runic_script_test(workflow_pin_tag
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/WorkflowPinCheck.cmake" EXPECT fail
    REGEX "RUNIC:[^\n]*ci\\.yml:[0-9]+[^\n]*actions/checkout@v4"
    ARGS "-DROOT=${S}/workflow_tag")
runic_script_test(workflow_pin_sha
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/WorkflowPinCheck.cmake" EXPECT pass
    ARGS "-DROOT=${S}/workflow_sha")

# ---- this repository passes every scan ----
runic_script_test(repository_public_headers
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/PublicHeaderScan.cmake" EXPECT pass
    ARGS "-DROOT=${RUNIC_BUILD_TESTS_ENGINE}" "-DCATALOG=${RUNIC_BUILD_TESTS_ENGINE}/cmake/RunicModuleCatalog.cmake")
runic_script_test(repository_source_includes
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/SourceIncludeScan.cmake" EXPECT pass
    ARGS "-DROOT=${RUNIC_BUILD_TESTS_ENGINE}")
runic_script_test(repository_math
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/MathScan.cmake" EXPECT pass
    ARGS "-DROOT=${RUNIC_BUILD_TESTS_ENGINE}")
runic_script_test(repository_workflow_pins
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/WorkflowPinCheck.cmake" EXPECT pass
    ARGS "-DROOT=${RUNIC_BUILD_TESTS_ENGINE}")
runic_script_test(repository_godot_headers
    SCRIPT "${RUNIC_BUILD_TESTS_CHECKS}/GodotHeaderScan.cmake" EXPECT pass
    ARGS "-DROOT=${RUNIC_BUILD_TESTS_ENGINE}")

# ---- the catalog equals the Engine modules table in RunicDocs ----
include("${CMAKE_CURRENT_LIST_DIR}/CatalogSyncTest.cmake")
runic_add_catalog_sync_test(CATALOG "${RUNIC_BUILD_TESTS_ENGINE}/cmake/RunicModuleCatalog.cmake" TABLE engine
    ROOT "${RUNIC_BUILD_TESTS_ENGINE}")
