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
