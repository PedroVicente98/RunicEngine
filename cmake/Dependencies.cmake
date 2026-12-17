include_guard(GLOBAL)

# The Engine's pinned headless third parties as recipes (cmake/RunicThirdParty.cmake, BUILD-2). Nothing is fetched
# here: a recipe runs once, when a configured module links its library. Every archive is pinned and SHA-256 checked. Sources live in external/<name>-<version>
# (git-ignored); generated files and compiled libraries stay in each consumer's build
# tree. Each recipe is a function, so upstream build options stay out of consumer directories.
#
# The library IDs are the ones catalog rows list (THIRD_PARTY) and the public-header exceptions name. A package that
# first links a library without a recipe adds its recipe here, pinned the same way.
#
# Presentation libraries (Vulkan headers, Dear ImGui, RmlUi...) join with the packages that first link them
# (WIN-1, REN-1, DEV-1...); Godot is never linked: its code is copied once and rewritten (RunicDocs › Godot-derived
# code).

# ---- Flecs 4.2.0: C++ bindings over the static C core (private to Runic::ECS) ----
function(_runic_recipe_flecs)
    set(FLECS_STATIC ON)
    set(FLECS_SHARED OFF)
    set(FLECS_TESTS OFF)
    set(FLECS_PIC ON)
    runic_fetch_archive(flecs FOLDER flecs-4.2.0
        URL https://codeload.github.com/SanderMertens/flecs/tar.gz/refs/tags/v4.2.0
        SHA256 4107b0a36aa25f80ddcd6f939451ccfe1bacafcccdd2695840a4a8c413d05b40)
endfunction()
runic_third_party_recipe(flecs TARGETS flecs::flecs_static FETCH _runic_recipe_flecs)

# ---- GLM 1.0.3: header-only mathematics (Math's approved public exception) ----
function(_runic_recipe_glm)
    set(GLM_BUILD_LIBRARY OFF)
    set(GLM_BUILD_TESTS OFF)
    set(GLM_BUILD_INSTALL OFF)
    runic_fetch_archive(glm FOLDER glm-1.0.3
        URL https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.3
        SHA256 6775e47231a446fd086d660ecc18bcd076531cfedd912fbd66e576b118607001)
endfunction()
runic_third_party_recipe(glm TARGETS glm::glm FETCH _runic_recipe_glm)

# ---- yyjson 0.12.0 (MIT): the JSON reader of the settings files (private to Runic::Core, CORE-8) ----
# RunicDocs decides JSON with a schema for every file written by hand or by the editor (8 December 2026) and names no
# library; yyjson is one C file with exact error positions and no exceptions. The recipe builds that file itself, so
# the library's own CMake project and its options stay out (SOURCE_SUBDIR points past it).
function(_runic_recipe_yyjson)
    runic_fetch_archive(yyjson FOLDER yyjson-0.12.0
        URL https://codeload.github.com/ibireme/yyjson/tar.gz/refs/tags/0.12.0
        SHA256 b16246f617b2a136c78d73e5e2647c6f1de1313e46678062985bdcf1f40bb75d
        SOURCE_SUBDIR src) # a folder without a CMakeLists.txt: only the sources are fetched
    FetchContent_GetProperties(yyjson SOURCE_DIR source)
    add_library(runic_yyjson STATIC "${source}/src/yyjson.c")
    target_include_directories(runic_yyjson SYSTEM PUBLIC "${source}/src")
    set_target_properties(runic_yyjson PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(yyjson::yyjson ALIAS runic_yyjson)
endfunction()
runic_third_party_recipe(yyjson TARGETS yyjson::yyjson FETCH _runic_recipe_yyjson)

# ---- Tracy 0.15.0 (BSD-3-Clause): the CPU timeline's detailed captures (private to Runic::Core, DEV-4) ----
# Development builds only (RunicDocs › Tools › CPU timeline per thread): Core links it when RUNIC_ENGINE_DEVELOPMENT is
# ON, and the shipping check proves no shipping executable reaches it. The client is built from its one translation
# unit, so the library's CMake project stays out. Its configuration: nothing runs until a program calls
# CpuTimeline::StartTracy (manual lifetime, delayed init: no thread, no socket in tests); then it listens on localhost
# only, announces nothing on the network, and sends zones only while the Tracy profiler is connected (on demand).
# Sampling, context switches, system tracing and the crash handler need privileges or take over signals: off.
function(_runic_recipe_tracy)
    runic_fetch_archive(tracy FOLDER tracy-0.15.0
        URL https://codeload.github.com/wolfpld/tracy/tar.gz/refs/tags/v0.15.0
        SHA256 3d57da54aa67d7875da1e8fecd0bd5957675cef73c27dd52bffb6ab8d290a5e6
        SOURCE_SUBDIR public) # a folder without a CMakeLists.txt: only the sources are fetched
    FetchContent_GetProperties(tracy SOURCE_DIR source)
    add_library(runic_tracy STATIC "${source}/public/TracyClient.cpp")
    target_include_directories(runic_tracy SYSTEM PUBLIC "${source}/public")
    target_compile_definitions(runic_tracy PUBLIC
        TRACY_ENABLE TRACY_ON_DEMAND TRACY_MANUAL_LIFETIME TRACY_DELAYED_INIT TRACY_ONLY_LOCALHOST TRACY_NO_BROADCAST
        TRACY_NO_SAMPLING TRACY_NO_CONTEXT_SWITCH TRACY_NO_SYSTEM_TRACING TRACY_NO_CRASH_HANDLER TRACY_NO_FRAME_IMAGE)
    find_package(Threads REQUIRED)
    target_link_libraries(runic_tracy PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    set_target_properties(runic_tracy PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(Tracy::TracyClient ALIAS runic_tracy)
endfunction()
runic_third_party_recipe(tracy TARGETS Tracy::TracyClient FETCH _runic_recipe_tracy DEVELOPMENT)

# ---- Jolt 5.6.0: headless static library in double precision (private to Runic::Physics) ----
# The architecture's pin (RunicDocs › Simulation core › Jolt rules), from PHYS-1 (slice 7): v5.6.0 with
# JPH_DOUBLE_PRECISION, so bodies sit at 64-bit world positions, and with RTTI. Jolt's asserts, floating-point
# exceptions, object stream and profiler are off. Its debug renderer, which Physics' debug view draws through (PHYS-3,
# slice 8), follows RUNIC_PHYSICS_DEBUG_VIEW: on unless a build turns it off (a shipping server, say).
# Its SIMD paths follow RUNIC_CPU_BASELINE: AVX2 and FMA on for x86-64-v3. Jolt creates no threads: Physics runs it
# on a single-threaded job system until PHYS-4 puts it on the Core worker pool.
option(RUNIC_PHYSICS_DEBUG_VIEW "Build Jolt with its debug renderer, for Physics' debug view (PHYS-3)" ON)
function(_runic_recipe_jolt)
    set(DOUBLE_PRECISION ON)
    set(USE_ASSERTS OFF)
    set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)
    set(ENABLE_OBJECT_STREAM OFF)
    # RTTI on, as in the Runic code that derives from Jolt's classes: one setting on both sides, and UBSan's vptr
    # check finds Jolt's type information.
    set(CPP_RTTI_ENABLED ON)
    set(OVERRIDE_CXX_FLAGS OFF)
    set(INTERPROCEDURAL_OPTIMIZATION OFF)
    set(ENABLE_ALL_WARNINGS OFF)
    set(ENABLE_INSTALL OFF)
    set(JPH_BUILD_SHARED_LIBS OFF)
    set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF)
    # Every configuration or none: Jolt's own switch for Debug and Release leaves RelWithDebInfo out.
    set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF)
    set(DEBUG_RENDERER_IN_DISTRIBUTION ${RUNIC_PHYSICS_DEBUG_VIEW})
    set(PROFILER_IN_DEBUG_AND_RELEASE OFF)
    set(PROFILER_IN_DISTRIBUTION OFF)
    _runic_cpu_baseline_applies(baseline)
    foreach(feature SSE4_1 SSE4_2 AVX AVX2 LZCNT TZCNT F16C FMADD)
        set(USE_${feature} ${baseline})
    endforeach()
    set(USE_AVX512 OFF)
    runic_fetch_archive(jolt FOLDER JoltPhysics-5.6.0
        URL https://codeload.github.com/jrouwe/JoltPhysics/tar.gz/refs/tags/v5.6.0
        SHA256 6e069ee0172478cc78182047aac87e5310ba14a67a53348ae14cc37801fd3f8e
        SOURCE_SUBDIR Build)
endfunction()
runic_third_party_recipe(jolt TARGETS Jolt FETCH _runic_recipe_jolt)

# ---- SDL 3.4.22: windows, input, text input with IME, gamepads (private to Runic::Window) ----
# RunicDocs › Decisions log › Window library (10 December 2026): SDL3 replaces GLFW for its input-method API (Chinese at
# launch). Built static with only the subsystems the Engine uses: video (windows, the Vulkan surface, text input, the
# hit test), joystick, gamepad, haptic (rumble), HIDAPI and sensor (gyro, touchpad, controller type). Audio, the 2D
# renderer, the GPU API, camera, power, dialogs and the tray are off (Godot's audio code and the Runic renderer cover
# those). OpenGL is off: the Renderer is Vulkan. On Linux, X11 and Wayland are both on, loaded at run time, with
# D-Bus, IBus and Fcitx for input methods.
function(_runic_recipe_sdl3)
    set(SDL_SHARED OFF)
    set(SDL_STATIC ON)
    set(SDL_TEST_LIBRARY OFF)
    set(SDL_TESTS OFF)
    set(SDL_EXAMPLES OFF)
    set(SDL_INSTALL OFF)
    set(SDL_UNINSTALL OFF)
    set(SDL_DISABLE_INSTALL ON)
    set(SDL_AUDIO OFF)
    set(SDL_RENDER OFF)
    set(SDL_GPU OFF)
    set(SDL_CAMERA OFF)
    set(SDL_POWER OFF)
    set(SDL_DIALOG OFF)
    set(SDL_TRAY OFF)
    set(SDL_VIDEO ON)
    set(SDL_JOYSTICK ON)
    set(SDL_HAPTIC ON)
    set(SDL_HIDAPI ON)
    set(SDL_SENSOR ON)
    set(SDL_VULKAN ON)
    set(SDL_OPENGL OFF)
    set(SDL_OPENGLES OFF)
    set(SDL_DBUS ON)
    set(SDL_IBUS ON)
    set(SDL_LIBURING OFF)
    runic_fetch_archive(sdl3 FOLDER SDL-release-3.4.22
        URL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-3.4.22
        SHA256 57f2e10625fcc9190e3393d1c28dc9162e86c72414c50fff679d3e3c3519c349)
endfunction()
runic_third_party_recipe(sdl3 TARGETS SDL3::SDL3-static FETCH _runic_recipe_sdl3 PRESENTATION)

# ---- Vulkan: headers, the volk loader and the Vulkan Memory Allocator (private to Runic::Renderer) ----
# RunicDocs › Godot-derived code › What we take: the libraries Godot bundles come from their own releases, pinned here.
# The headers and volk follow the same Vulkan SDK release; volk loads the Vulkan loader at run time, so nothing links
# libvulkan and a machine without Vulkan still starts (the Renderer reports that no device was found). VMA is
# header-only; its implementation is compiled once inside the Renderer.
function(_runic_recipe_vulkan_headers)
    set(VULKAN_HEADERS_ENABLE_MODULE OFF)
    set(VULKAN_HEADERS_ENABLE_TESTS OFF)
    set(VULKAN_HEADERS_ENABLE_INSTALL OFF)
    runic_fetch_archive(vulkan_headers FOLDER Vulkan-Headers-vulkan-sdk-1.4.363.0
        URL https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/refs/tags/vulkan-sdk-1.4.363.0
        SHA256 4a078be12bef21cfebc09d878b77a63cff9d68f899254a0b00d0e37ef73e7f7e)
endfunction()
runic_third_party_recipe(vulkan_headers TARGETS Vulkan::Headers FETCH _runic_recipe_vulkan_headers PRESENTATION)

function(_runic_recipe_volk)
    runic_require_third_party(vulkan_headers)
    get_filename_component(external "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../external" ABSOLUTE)
    set(VOLK_PULL_IN_VULKAN ON)
    set(VOLK_INSTALL OFF)
    set(VOLK_HEADERS_ONLY OFF)
    set(VULKAN_HEADERS_INSTALL_DIR "${external}/Vulkan-Headers-vulkan-sdk-1.4.363.0")
    runic_fetch_archive(volk FOLDER volk-vulkan-sdk-1.4.363.0
        URL https://codeload.github.com/zeux/volk/tar.gz/refs/tags/vulkan-sdk-1.4.363.0
        SHA256 1547d8d74395d4048fb3f4a6313da56db626e89b55db238d0d7e8944c8a645f3)
endfunction()
runic_third_party_recipe(volk TARGETS volk::volk FETCH _runic_recipe_volk PRESENTATION)

function(_runic_recipe_vma)
    set(VMA_ENABLE_INSTALL OFF)
    set(VMA_BUILD_DOCUMENTATION OFF)
    set(VMA_BUILD_SAMPLES OFF)
    runic_fetch_archive(vma FOLDER VulkanMemoryAllocator-3.5.0
        URL https://codeload.github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/tar.gz/refs/tags/v3.5.0
        SHA256 c5f3db848fca9cb9726b41f256cc3007773321fa92a86d1e0902e66474e8a9e3)
endfunction()
runic_third_party_recipe(vma TARGETS GPUOpen::VulkanMemoryAllocator FETCH _runic_recipe_vma PRESENTATION)

# ---- Shaders: glslang (GLSL to SPIR-V) and SPIRV-Reflect (private to Runic::Renderer, REN-2) ----
# The same Vulkan SDK release as the headers. glslang is built without its optimizer (no SPIRV-Tools), HLSL, tools or
# tests: the Renderer compiles GLSL at run time (material shaders) and at build time (the built-in shaders, through
# its own bake tool). SPIRV-Reflect reads a shader's uniform sets and push constants from its SPIR-V.
function(_runic_recipe_glslang)
    set(BUILD_EXTERNAL OFF)
    set(ENABLE_OPT OFF)
    set(ENABLE_HLSL OFF)
    set(ENABLE_GLSLANG_BINARIES OFF)
    set(ENABLE_GLSLANG_JS OFF)
    set(ENABLE_PCH OFF)
    set(GLSLANG_TESTS OFF)
    set(GLSLANG_ENABLE_INSTALL OFF)
    set(BUILD_SHARED_LIBS OFF)
    runic_fetch_archive(glslang FOLDER glslang-vulkan-sdk-1.4.363.0
        URL https://codeload.github.com/KhronosGroup/glslang/tar.gz/refs/tags/vulkan-sdk-1.4.363.0
        SHA256 cda24ec765e6d2845d106b7caa593f34127195a88524cf87821ff0088fb6edec)
endfunction()
runic_third_party_recipe(glslang TARGETS glslang::glslang glslang::glslang-default-resource-limits
    FETCH _runic_recipe_glslang PRESENTATION)

function(_runic_recipe_spirv_reflect)
    set(SPIRV_REFLECT_EXECUTABLE OFF)
    set(SPIRV_REFLECT_STATIC_LIB ON)
    set(SPIRV_REFLECT_INSTALL OFF)
    runic_fetch_archive(spirv_reflect FOLDER SPIRV-Reflect-vulkan-sdk-1.4.363.0
        URL https://codeload.github.com/KhronosGroup/SPIRV-Reflect/tar.gz/refs/tags/vulkan-sdk-1.4.363.0
        SHA256 e0b2914648ab2eac1c83851911199e73f868d966e183531e4c227a258ea07bc6)
endfunction()
runic_third_party_recipe(spirv_reflect TARGETS spirv-reflect-static FETCH _runic_recipe_spirv_reflect PRESENTATION)

# ---- font8x8 (public domain, Daniel Hepper): the 8x8 bitmap font of the debug text (private to Runic::Renderer) ----
# REN-4 draws DebugGeometry's text with it until the MSDF world labels exist (UI-2, slice 20; RunicDocs › Debug
# drawing names that path). Header-only C arrays, without a CMake project: the recipe makes the interface target.
function(_runic_recipe_font8x8)
    runic_fetch_archive(font8x8 FOLDER font8x8-8e279d2d864e79128e96188a6b9526cfa3fbfef9
        URL https://codeload.github.com/dhepper/font8x8/tar.gz/8e279d2d864e79128e96188a6b9526cfa3fbfef9
        SHA256 32af82ba8e43f1898c5301a368e51cf7371385c382f12c16241d30797ee2a5a4)
    FetchContent_GetProperties(font8x8 SOURCE_DIR source)
    add_library(runic_font8x8 INTERFACE)
    target_include_directories(runic_font8x8 SYSTEM INTERFACE "${source}")
    add_library(font8x8::font8x8 ALIAS runic_font8x8)
endfunction()
runic_third_party_recipe(font8x8 TARGETS font8x8::font8x8 FETCH _runic_recipe_font8x8 PRESENTATION)

# Dear ImGui (DEV-1): the development overlay, and the RunicEditor's UI from EDT-1. The docking branch's release;
# development builds only (RUNIC_ENGINE_DEVELOPMENT), so a shipping build never reaches it. The core and the demo
# window are compiled; ImGui's own backends are not (the overlay draws through the RenderDevice).
function(_runic_recipe_imgui)
    runic_fetch_archive(imgui FOLDER imgui-1.93.1-docking
        URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.93.1-docking
        SHA256 055a0b9023905e7ad9c0852706a7b19ca4cc8a34e56f4b25732edb9d8efda961)
    FetchContent_GetProperties(imgui SOURCE_DIR source)
    add_library(runic_imgui STATIC
        "${source}/imgui.cpp" "${source}/imgui_draw.cpp" "${source}/imgui_tables.cpp"
        "${source}/imgui_widgets.cpp" "${source}/imgui_demo.cpp")
    target_include_directories(runic_imgui SYSTEM PUBLIC "${source}")
    # ImGui's own math operators on ImVec2 (imgui.h), and no obsolete names.
    target_compile_definitions(runic_imgui PUBLIC IMGUI_DEFINE_MATH_OPERATORS IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
    set_target_properties(runic_imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(imgui::imgui ALIAS runic_imgui)
endfunction()
runic_third_party_recipe(imgui TARGETS imgui::imgui FETCH _runic_recipe_imgui PRESENTATION DEVELOPMENT)

# ImGui's SDL3 platform backend (EDT-1): the RunicEditor's windows, input and multi-viewport (each panel dragged out
# becomes an SDL window). Compiled from the pinned ImGui release above, against the pinned SDL3; the editor draws
# through the RenderDevice, so no ImGui renderer backend is compiled.
function(_runic_recipe_imgui_sdl3)
    runic_require_third_party(imgui sdl3)
    FetchContent_GetProperties(imgui SOURCE_DIR source)
    add_library(runic_imgui_sdl3 STATIC "${source}/backends/imgui_impl_sdl3.cpp")
    target_include_directories(runic_imgui_sdl3 SYSTEM PUBLIC "${source}/backends")
    target_link_libraries(runic_imgui_sdl3 PUBLIC imgui::imgui SDL3::SDL3-static)
    set_target_properties(runic_imgui_sdl3 PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(imgui::sdl3 ALIAS runic_imgui_sdl3)
endfunction()
runic_third_party_recipe(imgui_sdl3 TARGETS imgui::sdl3 FETCH _runic_recipe_imgui_sdl3 PRESENTATION DEVELOPMENT)

# ---- Lucide 1.94.0 (ISC): the RunicEditor's icon font (EDT-1) ----
# The font release's lucide.ttf, merged into the editor's text font. It is compiled into a static library as a byte
# array (the editor finds it without a file beside the program); codepoints.json names each icon's codepoint.
function(_runic_recipe_lucide)
    runic_fetch_archive(lucide FOLDER lucide-font-1.94.0
        URL https://github.com/lucide-icons/lucide/releases/download/1.94.0/lucide-font-1.94.0.zip
        SHA256 e389c505a888c9ef8efdf674a9012c6eaca6e73b44f3d03ad41bb8ce26121cf6)
    FetchContent_GetProperties(lucide SOURCE_DIR source)
    set(font "${source}/lucide.ttf")
    set(generated "${CMAKE_BINARY_DIR}/generated/lucide/LucideFont.cpp")
    if(NOT EXISTS "${generated}" OR "${font}" IS_NEWER_THAN "${generated}")
        file(READ "${font}" bytes HEX)
        string(LENGTH "${bytes}" digits)
        math(EXPR size "${digits} / 2")
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
        file(WRITE "${generated}"
            "// Generated from lucide.ttf (Lucide 1.94.0, ISC) by cmake/Dependencies.cmake.\n"
            "#include <cstddef>\n"
            "extern const unsigned char kRunicLucideFont[] = {${bytes}};\n"
            "extern const std::size_t kRunicLucideFontSize = ${size};\n")
    endif()
    add_library(runic_lucide STATIC "${generated}")
    set_target_properties(runic_lucide PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(lucide::font ALIAS runic_lucide)
endfunction()
runic_third_party_recipe(lucide TARGETS lucide::font FETCH _runic_recipe_lucide PRESENTATION DEVELOPMENT)
