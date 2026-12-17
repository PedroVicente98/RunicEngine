# Runic::Importer (Tools, never shipped): a project's glTF and images into Build/Cache, with a .runicmeta beside every
# source. IMP-1 (slice 12) starts it. Contract: ARCHITECTURE.md. Godot's Image code is rewritten in Runic types; its
# compressors (etcpak, ConvectionKernels, astc-encoder) and loaders (libpng, libjpeg-turbo) are linked as Godot links
# them, privately; glTF comes through fastgltf and meshoptimizer, the .runicmeta through yyjson.
runic_add_module(Importer
    GROUP Tools
    PUBLIC_DEPS Runic::Core Runic::Content Runic::Assets
    PRIVATE_DEPS fastgltf::fastgltf meshoptimizer::meshoptimizer PNG::PNG libjpeg-turbo::turbojpeg etcpak::etcpak
                 cvtt::cvtt astcenc::astcenc yyjson::yyjson)

if(TARGET RunicImporterTests)
    target_compile_definitions(RunicImporterTests PRIVATE
        RUNIC_IMPORTER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data")
endif()
