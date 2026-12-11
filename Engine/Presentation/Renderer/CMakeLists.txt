# Runic::Renderer (Presentation): Godot's renderer rewritten in Runic types, rung by rung. REN-1 (slice 2) starts it
# with the render device: the RenderingDevice, its render graph and the Vulkan driver, a swapchain per window. REN-2
# (slice 3) adds the shaders: Godot's shading language, preprocessor and compiler, GLSL to SPIR-V through glslang,
# reflection through SPIRV-Reflect, the pipeline cache, and the built-in shaders compiled at build time.
# Vulkan, volk, VMA, glslang and SPIRV-Reflect are private: no library type appears in a public header. Derived code
# keeps other modules' includes in Public/ and Source/Boundary/ (the configure-time boundary check).
# Contract: ARCHITECTURE.md.
runic_add_module(Renderer
    GROUP Presentation
    PUBLIC_DEPS Runic::Core Runic::Math
    PRIVATE_DEPS Runic::Window vulkan_headers volk vma glslang spirv_reflect)

# ---- the bake tool: GLSL in Godot's format to a header of SPIR-V, at build time (REN-2) ----------------------------
# It compiles the module's template and GLSL code itself (no window, device or Vulkan), so it builds before the
# Renderer it bakes for. Bake/README.md.
set(_runic_bake_sources
    Bake/Main.cpp
    Source/Shaders/GlslCompiler.cpp
    Source/Shaders/ShaderTemplate.cpp
    Source/Shaders/ShaderStrings.cpp)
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
#   Compiles <file.glsl> (Godot's .glsl format: #[vertex] and #[fragment], or #[compute], sections) to SPIR-V when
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

# The built-in shaders: Godot's GLSL, baked for the module itself (Source/Shaders/BuiltIn/README.md).
set(_runic_builtin_dir "${CMAKE_CURRENT_SOURCE_DIR}/Source/Shaders/BuiltIn")
runic_renderer_bake_shader(runic_renderer NAME blit SOURCE "${_runic_builtin_dir}/blit.glsl"
    HEADER RendererBuiltInShaders.hpp NAMESPACE Runic::Renderer::Detail
    VARIANTS NONE USE_LAYER "USE_LAYER,APPLY_LENS_DISTORTION")

# The graph's tests drive the private graph with a recording driver; the screen test resizes an SDL window. The
# shader tests read private headers and bake their own shaders; the material tests read their template at run time.
if(TARGET RunicRendererTests)
    target_link_libraries(RunicRendererTests PRIVATE Runic::Window SDL3::SDL3-static)
    target_include_directories(RunicRendererTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source"
        "${CMAKE_CURRENT_BINARY_DIR}/BakedShaders/runic_renderer")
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
