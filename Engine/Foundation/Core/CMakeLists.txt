# Runic::Core (Foundation): the Engine's vocabulary — plain IDs, Result and asserts, logging hooks, time, the 64-bit
# world-space types (on Runic::Math) and fixed-capacity containers. Contract: ARCHITECTURE.md. CORE-1 (slice 1) starts it.
runic_add_module(Core
    GROUP Foundation
    PUBLIC_DEPS Runic::Math
    # CORE-8: the settings files' JSON, read only in Source/Config/SettingsJson.cpp. Mbed TLS: Godot's CryptoCore
    # (Source/Crypto, decision D79), an object library whose objects join Core's archive.
    PRIVATE_DEPS yyjson::yyjson mbedtls::mbedtls
    HEADLESS)

# The worker pool's threads (CORE-2). A system library, not a third party: PUBLIC, so every target that links Core
# links the platform's thread library where it is a separate one.
find_package(Threads REQUIRED)
target_link_libraries(runic_core PUBLIC Threads::Threads)

# Godot's OS::get_entropy (Source/Crypto/Entropy.cpp): the operating system's random number source, a system library.
if(WIN32)
    target_link_libraries(runic_core PUBLIC bcrypt)
elseif(APPLE)
    target_link_libraries(runic_core PUBLIC "-framework Security")
endif()

# The CPU timeline (DEV-4): RUNIC_ZONE records only in development builds, and only they link Tracy. The definition is
# PUBLIC, so every target that includes CpuTimeline.hpp compiles the macro the same way.
if(RUNIC_ENGINE_DEVELOPMENT)
    target_compile_definitions(runic_core PUBLIC RUNIC_DEVELOPMENT_BUILD=1)
    runic_require_third_party(tracy)
    target_link_libraries(runic_core PRIVATE Tracy::TracyClient)
    target_compile_definitions(runic_core PRIVATE RUNIC_CPU_TIMELINE_TRACY=1)
else()
    target_compile_definitions(runic_core PUBLIC RUNIC_DEVELOPMENT_BUILD=0)
endif()

# The engine's version and the commit the build comes from (Public/EngineVersion.hpp): what Godot's core/version.h
# and the version_hash.gen.cpp its build writes give (GODOT_VERSION_NUMBER, GODOT_VERSION_HASH), which Godot's shader
# cache names its files with (REN-6 checkpoint 1, step 4, decision D81). The number is RunicEngine's project version.
# The hash is written at every build, as Godot's: a target that always runs rewrites Generated/EngineVersion.cpp only
# when the text changed, so a build on the same commit compiles nothing. Outside a git checkout the hash is empty.
find_package(Git QUIET)
set(runic_core_version_source "${CMAKE_CURRENT_BINARY_DIR}/Generated/EngineVersion.cpp")
set(runic_core_version_script "${CMAKE_CURRENT_BINARY_DIR}/WriteEngineVersion.cmake")
file(WRITE "${runic_core_version_script}" [=[
set(hash "")
if(GIT_EXECUTABLE)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD WORKING_DIRECTORY "${SOURCE_DIR}"
        OUTPUT_VARIABLE hash OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE result ERROR_QUIET)
    if(NOT result EQUAL 0)
        set(hash "")
    endif()
endif()
set(text "// Generated at every build by Runic::Core's CMakeLists.txt: do not edit.
#include \"EngineVersion.hpp\"

namespace Runic::Core {

std::string_view EngineVersionNumber() { return \"${VERSION_NUMBER}\"; }

std::string_view EngineVersionHash() { return \"${hash}\"; }

} // namespace Runic::Core
")
set(old "")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" old)
endif()
if(NOT old STREQUAL text)
    file(WRITE "${OUTPUT}" "${text}")
endif()
]=])
add_custom_target(runic_core_engine_version
    COMMAND "${CMAKE_COMMAND}" "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}" "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DVERSION_NUMBER=${RunicEngine_VERSION}" "-DOUTPUT=${runic_core_version_source}"
        -P "${runic_core_version_script}"
    BYPRODUCTS "${runic_core_version_source}"
    COMMENT "Reading the engine's commit"
    VERBATIM)
target_sources(runic_core PRIVATE "${runic_core_version_source}")
add_dependencies(runic_core runic_core_engine_version)
