# Runic::Cooker (Tools, never shipped): a project's scenes and the Importer's assets into Runic's native cooked
# formats. COOK-1 starts it (v4's slice 9; reworked in slice 12 to read the Importer's output). Contract: ARCHITECTURE.md.
# It runs inside the RunicEditor and in runic-cook. Jolt is reached through Runic::Physics; scenes are read through
# Runic::Scene, the world transform's name comes from Runic::Spatial.
runic_add_module(Cooker
    GROUP Tools
    PUBLIC_DEPS Runic::Core Runic::Content Runic::Assets Runic::Importer
    PRIVATE_DEPS Runic::Physics Runic::Scene Runic::Spatial meshoptimizer::meshoptimizer)

if(TARGET RunicCookerTests)
    # The tests walk a character on what they cooked, as a runtime would: they build Physics bodies themselves. They
    # import the Importer's test region to cook it.
    target_link_libraries(RunicCookerTests PRIVATE Runic::Physics)
    target_compile_definitions(RunicCookerTests PRIVATE
        RUNIC_IMPORTER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../Importer/Tests/Data")
endif()
