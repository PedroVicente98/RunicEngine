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
        RUNIC_IMPORTER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Data"
        RUNIC_IMPORTER_TEST_REFERENCES="${CMAKE_CURRENT_SOURCE_DIR}/Tests/References")
endif()

# ImporterMesh (IMP-4) is Godot's float arithmetic bit for bit: no fused multiply-add where Godot's x86-64 build has none.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(Source/Gltf/ImporterMesh.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
endif()
