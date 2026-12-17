# Runic::Core (Foundation): the Engine's vocabulary — plain IDs, Result and asserts, logging hooks, time, the 64-bit
# world-space types (on Runic::Math) and fixed-capacity containers. Contract: ARCHITECTURE.md. CORE-1 (slice 1) starts it.
runic_add_module(Core
    GROUP Foundation
    PUBLIC_DEPS Runic::Math
    PRIVATE_DEPS yyjson::yyjson # CORE-8: the settings files' JSON, read only in Source/Config/SettingsJson.cpp
    HEADLESS)

# The worker pool's threads (CORE-2). A system library, not a third party: PUBLIC, so every target that links Core
# links the platform's thread library where it is a separate one.
find_package(Threads REQUIRED)
target_link_libraries(runic_core PUBLIC Threads::Threads)
