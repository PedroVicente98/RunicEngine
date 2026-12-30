# Runic::Renderer (Presentation): Godot's renderer rewritten in Runic types, rung by rung. REN-1 (slice 2) starts it
# with the render device: the RenderingDevice, its render graph and the Vulkan driver, a swapchain per window. REN-2
# (slice 3) adds the shaders: Godot's shading language, preprocessor and compiler, GLSL to SPIR-V through glslang,
# reflection through SPIRV-Reflect, the pipeline cache, and the built-in shaders compiled at build time.
# Vulkan, volk, VMA, glslang and SPIRV-Reflect are private: no library type appears in a public header. Godot's image
# decompressors (its bcdec, etcpak and astcenc modules, REN-6 checkpoint 1, step 5) link bcdec, Godot's etcpak block
# decoders and astc-encoder, privately, and its occlusion culling (the raycast module, REN-6 checkpoint 2, step 2)
# links Embree, privately. Derived code keeps other modules' includes in Public/ and Source/Boundary/ (the
# configure-time boundary check).
# Contract: ARCHITECTURE.md.
runic_add_module(Renderer
    GROUP Presentation
    PUBLIC_DEPS Runic::Core Runic::Math
    PRIVATE_DEPS Runic::Window vulkan_headers volk vma glslang spirv_reflect font8x8 zstd smolv respv
        vulkan_utility bcdec etcpak_decode astcenc embree)
# Godot leaves out VMA's Win32 external memory for every Vulkan file (drivers/vulkan/SCsub): it depends on Windows APIs.
target_compile_definitions(runic_renderer PRIVATE VMA_EXTERNAL_MEMORY_WIN32=0)
# Godot builds all its code without fused multiply-adds (-ffp-contract=off: platform/linuxbsd/detect.py,
# platform/windows/detect.py), so Godot's arithmetic rounds as Godot's does; the Renderer's code and its tests build
# the same way (D157). The CPU baseline keeps FMA for the rest of the Engine.
set(_runic_renderer_godot_fp $<$<CXX_COMPILER_ID:GNU,Clang>:-ffp-contract=off>)
target_compile_options(runic_renderer PRIVATE ${_runic_renderer_godot_fp})
if(TARGET RunicRendererTests)
    target_compile_options(RunicRendererTests PRIVATE ${_runic_renderer_godot_fp})
endif()
# The debug text's font table is C (Source/Scene/DebugFont.c): the module's glob collects C++ only.
target_sources(runic_renderer PRIVATE Source/Scene/DebugFont.c)

# ---- the bake tool: GLSL in Godot's format to a header of SPIR-V, at build time (REN-2) ----------------------------
# It compiles the module's template and GLSL code itself (no window, device or Vulkan), so it builds before the
# Renderer it bakes for. Bake/README.md.
set(_runic_bake_sources
    Bake/Main.cpp
    Source/Shaders/GlslCompiler.cpp
    Source/Shaders/ShaderTemplate.cpp
    Source/Shaders/ShaderIncludeDb.cpp
    Source/Shaders/ShaderStrings.cpp
    Source/Device/DeviceCommons.cpp)
add_executable(runic_shader_bake ${_runic_bake_sources})
set_target_properties(runic_shader_bake PROPERTIES OUTPUT_NAME runic-shader-bake)
target_include_directories(runic_shader_bake PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/Source" "${CMAKE_CURRENT_SOURCE_DIR}/Public")
target_link_libraries(runic_shader_bake PRIVATE Runic::Core Runic::Math glslang::glslang
    glslang::glslang-default-resource-limits)
runic_apply_toolchain(runic_shader_bake)
runic_mark_presentation(runic_shader_bake)
set_property(GLOBAL PROPERTY RUNIC_RENDERER_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# runic_renderer_bake_shader(<target> NAME <name> SOURCE <file.glsl> HEADER <file.hpp> NAMESPACE <namespace>
#                            [VARIANTS <defines>...] [INCLUDE_DIRS <dir>...])
#   Compiles <file.glsl> (Godot's .glsl format: #[vertex] and #[fragment], #[compute], or ray tracing sections) to SPIR-V when
#   <target> builds, once per variant, and writes <file.hpp> (in the build tree, on <target>'s include path) with
#   `inline constexpr Runic::Renderer::BakedShader k<Name>` in <namespace>. A variant is a comma-separated list of
#   macros #VERSION_DEFINES defines, NONE for none (the default: one variant, NONE). #include "file" resolves beside
#   the including file, then in INCLUDE_DIRS. A GLSL error fails the build with its file and line.
function(runic_renderer_bake_shader target)
    cmake_parse_arguments(B "" "NAME;SOURCE;HEADER;NAMESPACE" "VARIANTS;INCLUDE_DIRS" ${ARGN})
    foreach(required NAME SOURCE HEADER NAMESPACE)
        if(NOT B_${required})
            runic_fatal("RUNIC: runic_renderer_bake_shader(${target}): ${required} is required")
        endif()
    endforeach()
    if(NOT B_VARIANTS)
        set(B_VARIANTS NONE)
    endif()
    get_filename_component(source "${B_SOURCE}" ABSOLUTE)
    set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/BakedShaders/${target}")
    set(header "${out_dir}/${B_HEADER}")
    set(args --name "${B_NAME}" --source "${source}" --output "${header}" --namespace "${B_NAMESPACE}"
        --depfile "${header}.d")
    foreach(variant IN LISTS B_VARIANTS)
        list(APPEND args --variant "${variant}")
    endforeach()
    foreach(dir IN LISTS B_INCLUDE_DIRS)
        get_filename_component(dir "${dir}" ABSOLUTE)
        list(APPEND args --include-dir "${dir}")
    endforeach()
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${out_dir}"
        COMMAND runic_shader_bake ${args}
        DEPENDS "${source}" runic_shader_bake
        DEPFILE "${header}.d"
        COMMENT "Baking shader ${B_NAME} (${B_HEADER})"
        VERBATIM)
    target_sources(${target} PRIVATE "${header}")
    target_include_directories(${target} PRIVATE "${out_dir}")
endfunction()

# runic_renderer_embed_sources(<target> SYMBOL <kName> HEADER <file.hpp> NAMESPACE <namespace> BASE_DIR <dir>
#                              FILES <file>...)
#   Writes <file.hpp> (build tree, on <target>'s include path) when <target> builds: `inline constexpr <kName>Entry
#   <kName>[]`, each file's path under BASE_DIR and its text (Bake/EmbedSources.cmake). The scene renderer reads its
#   GLSL template this way, to compile each material at run time.
function(runic_renderer_embed_sources target)
    cmake_parse_arguments(E "" "SYMBOL;HEADER;NAMESPACE;BASE_DIR" "FILES" ${ARGN})
    foreach(required SYMBOL HEADER NAMESPACE BASE_DIR FILES)
        if(NOT E_${required})
            runic_fatal("RUNIC: runic_renderer_embed_sources(${target}): ${required} is required")
        endif()
    endforeach()
    set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedSources/${target}")
    set(header "${out_dir}/${E_HEADER}")
    set(script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Bake/EmbedSources.cmake")
    list(JOIN E_FILES "|" files)
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${out_dir}"
        COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${header}" "-DNAMESPACE=${E_NAMESPACE}" "-DSYMBOL=${E_SYMBOL}"
            "-DBASE_DIR=${E_BASE_DIR}" "-DFILES=${files}" -P "${script}"
        DEPENDS ${E_FILES} "${script}"
        COMMENT "Embedding sources ${E_SYMBOL} (${E_HEADER})"
        VERBATIM)
    target_sources(${target} PRIVATE "${header}")
    target_include_directories(${target} PRIVATE "${out_dir}")
endfunction()

# The built-in shaders: Godot's GLSL, baked for the module itself (Source/Shaders/BuiltIn/README.md).
set(_runic_builtin_dir "${CMAKE_CURRENT_SOURCE_DIR}/Source/Shaders/BuiltIn")
runic_renderer_bake_shader(runic_renderer NAME blit SOURCE "${_runic_builtin_dir}/blit.glsl"
    HEADER RendererBuiltInShaders.hpp NAMESPACE Runic::Renderer::Detail
    VARIANTS NONE USE_LAYER "USE_LAYER,APPLY_LENS_DISTORTION")
runic_renderer_bake_shader(runic_renderer NAME tonemap SOURCE "${_runic_builtin_dir}/tonemap.glsl"
    HEADER RendererTonemapShaders.hpp NAMESPACE Runic::Renderer::Detail
    VARIANTS NONE USE_GLOW_FILTER_BICUBIC USE_1D_LUT "USE_GLOW_FILTER_BICUBIC,USE_1D_LUT")
runic_renderer_bake_shader(runic_renderer NAME integrate_dfg SOURCE "${_runic_builtin_dir}/integrate_dfg.glsl"
    HEADER RendererDfgShaders.hpp NAMESPACE Runic::Renderer::Detail)
runic_renderer_bake_shader(runic_renderer NAME best_fit_normal SOURCE "${_runic_builtin_dir}/best_fit_normal.glsl"
    HEADER RendererBestFitNormalShaders.hpp NAMESPACE Runic::Renderer::Detail)

# The area lights' lookup tables (Source/Storage/Ltc/README.md): Godot's LTC data, written as a header when the module
# builds (Bake/MakeLtcLut.cmake, as Godot's make_ltc_lut.py writes ltc_lut.gen.h).
set(_runic_ltc_dir "${CMAKE_CURRENT_SOURCE_DIR}/Source/Storage/Ltc")
set(_runic_ltc_out "${CMAKE_CURRENT_BINARY_DIR}/BakedData/runic_renderer")
set(_runic_ltc_header "${_runic_ltc_out}/RendererLtcLut.hpp")
set(_runic_ltc_script "${CMAKE_CURRENT_SOURCE_DIR}/Bake/MakeLtcLut.cmake")
add_custom_command(OUTPUT "${_runic_ltc_header}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_runic_ltc_out}"
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${_runic_ltc_header}" "-DNAMESPACE=Runic::Renderer::Detail"
        "-DLUT1=${_runic_ltc_dir}/ltc_lut1.dds" "-DLUT2=${_runic_ltc_dir}/ltc_lut2.dds" -P "${_runic_ltc_script}"
    DEPENDS "${_runic_ltc_dir}/ltc_lut1.dds" "${_runic_ltc_dir}/ltc_lut2.dds" "${_runic_ltc_script}"
    COMMENT "Writing the LTC lookup tables (RendererLtcLut.hpp)"
    VERBATIM)
target_sources(runic_renderer PRIVATE "${_runic_ltc_header}")
target_include_directories(runic_renderer PRIVATE "${_runic_ltc_out}")

# The scene shader (REN-3): Godot's scene_forward_clustered.glsl and its includes, kept as text and compiled with each
# material at run time (Source/Shaders/Scene/README.md).
set(_runic_scene_dir "${CMAKE_CURRENT_SOURCE_DIR}/Source/Shaders/Scene")
file(GLOB_RECURSE _runic_scene_sources CONFIGURE_DEPENDS "${_runic_scene_dir}/*.glsl")
runic_renderer_embed_sources(runic_renderer SYMBOL kSceneShaderSources HEADER RendererSceneShaderSources.hpp
    NAMESPACE Runic::Renderer::Detail BASE_DIR "${_runic_scene_dir}" FILES ${_runic_scene_sources})

# The graph's tests drive the private graph with a recording driver; the screen test resizes an SDL window. The
# shader tests read private headers and bake their own shaders; the material tests read their template at run time;
# the forward renderer's tests read the LTC tables it uploads; the occlusion culling's tests read its header, which
# names Embree's types.
if(TARGET RunicRendererTests)
    target_link_libraries(RunicRendererTests PRIVATE Runic::Window SDL3::SDL3-static embree::embree)
    target_include_directories(RunicRendererTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source"
        "${CMAKE_CURRENT_BINARY_DIR}/BakedShaders/runic_renderer" "${_runic_ltc_out}"
        "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedSources/runic_renderer")
    target_compile_definitions(RunicRendererTests PRIVATE
        RUNIC_RENDERER_TEST_SHADERS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Shaders")
    set(_runic_test_shaders "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Shaders")
    runic_renderer_bake_shader(RunicRendererTests NAME triangle SOURCE "${_runic_test_shaders}/triangle.glsl"
        HEADER RendererTestShaders.hpp NAMESPACE Runic::Renderer::Testing VARIANTS NONE HALF_BRIGHT)
    runic_renderer_bake_shader(RunicRendererTests NAME scale SOURCE "${_runic_test_shaders}/scale.glsl"
        HEADER RendererTestComputeShaders.hpp NAMESPACE Runic::Renderer::Testing)

    runic_renderer_bake_shader(RunicRendererTests NAME textured_quad
        SOURCE "${_runic_test_shaders}/textured_quad.glsl" HEADER RendererTestQuadShaders.hpp
        NAMESPACE Runic::Renderer::Testing)
    runic_renderer_bake_shader(RunicRendererTests NAME fill SOURCE "${_runic_test_shaders}/fill.glsl"
        HEADER RendererTestFillShaders.hpp NAMESPACE Runic::Renderer::Testing)
    target_compile_definitions(RunicRendererTests PRIVATE
        RUNIC_RENDERER_TEST_REFERENCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests/References")

    # A GLSL error fails the bake, naming its file and line (what fails the build of a target that bakes it).
    add_test(NAME renderer.shader_bake_reports_errors
        COMMAND runic_shader_bake --name engine_test_broken
            --source "${_runic_test_shaders}/Broken/broken.glsl"
            --output "${CMAKE_CURRENT_BINARY_DIR}/engine_test_broken.hpp" --namespace Runic::Testing)
    set_tests_properties(renderer.shader_bake_reports_errors PROPERTIES LABELS checks WILL_FAIL TRUE)
    add_test(NAME renderer.shader_bake_names_the_line
        COMMAND runic_shader_bake --name engine_test_broken
            --source "${_runic_test_shaders}/Broken/broken.glsl"
            --output "${CMAKE_CURRENT_BINARY_DIR}/engine_test_broken.hpp" --namespace Runic::Testing)
    set_tests_properties(renderer.shader_bake_names_the_line PROPERTIES LABELS checks
        PASS_REGULAR_EXPRESSION "broken\\.glsl:6: error: .*engine_test_undeclared")
endif()
