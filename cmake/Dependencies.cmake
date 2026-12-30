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

# ---- Mbed TLS 4.1.2 (Apache-2.0): Godot's CryptoCore (hashes, AES, random bytes, base64), private to Runic::Core ----
# Godot 4.8's own version (thirdparty/README.md), built as Godot's core builds it without its mbedtls module: the
# "light" set of core/crypto/SCsub (the PSA core and the built-in drivers for MD5, SHA-1, SHA-256, AES and CTR-DRBG)
# under Godot's configuration, rewritten as Core's Source/Crypto/RunicPsaConfig.h and RunicMbedtlsConfig.h (with
# threading_alt.h). The official release file is fetched: it carries TF-PSA-Crypto and the generated files, which the
# GitHub tag archive does not. An object library: its objects go into Core's archive, where the platform functions
# Core gives Mbed TLS (zeroize, entropy, mutexes: Source/Crypto/MbedtlsPlatform.cpp) and the library resolve each other,
# as in Godot's core (decision D79).
function(_runic_recipe_mbedtls)
    runic_fetch_archive(mbedtls FOLDER mbedtls-4.1.2
        URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-4.1.2/mbedtls-4.1.2.tar.bz2
        SHA256 392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(mbedtls SOURCE_DIR source)
    set(psa "${source}/tf-psa-crypto")
    set(files core/psa_crypto core/psa_crypto_client core/psa_crypto_driver_wrappers_no_static core/psa_crypto_random
        core/psa_crypto_slot_management utilities/base64 utilities/constant_time platform/threading extras/md
        drivers/builtin/src/aes drivers/builtin/src/ctr_drbg drivers/builtin/src/cipher drivers/builtin/src/cipher_wrap
        drivers/builtin/src/entropy drivers/builtin/src/entropy_poll drivers/builtin/src/md5
        drivers/builtin/src/psa_crypto_cipher drivers/builtin/src/psa_crypto_hash drivers/builtin/src/psa_crypto_rsa
        drivers/builtin/src/psa_util_internal drivers/builtin/src/sha1 drivers/builtin/src/sha256)
    list(TRANSFORM files PREPEND "${psa}/")
    list(TRANSFORM files APPEND ".c")
    get_filename_component(config "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../Engine/Foundation/Core/Source/Crypto"
        ABSOLUTE)
    add_library(runic_mbedtls OBJECT ${files})
    target_include_directories(runic_mbedtls SYSTEM PUBLIC "${config}" "${source}/include" "${psa}/include"
        "${psa}/drivers/builtin/include")
    target_include_directories(runic_mbedtls PRIVATE "${psa}/core" "${psa}/dispatch" "${psa}/extras"
        "${psa}/platform" "${psa}/utilities" "${psa}/drivers/builtin/src")
    target_compile_definitions(runic_mbedtls PUBLIC "TF_PSA_CRYPTO_CONFIG_FILE=\"RunicPsaConfig.h\""
        "MBEDTLS_CONFIG_FILE=\"RunicMbedtlsConfig.h\"" RUNIC_MBEDTLS_LIGHT)
    set_target_properties(runic_mbedtls PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(mbedtls::mbedtls ALIAS runic_mbedtls)
endfunction()
runic_third_party_recipe(mbedtls TARGETS mbedtls::mbedtls FETCH _runic_recipe_mbedtls)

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
# renderer, the GPU API, camera, power and the tray are off (Godot's audio code and the Runic renderer cover
# those). Dialogs are on since 18 December 2026: the editor's file dialogs (the xdg portal or zenity on Linux). OpenGL is off: the Renderer is Vulkan. On Linux, X11 and Wayland are both on, loaded at run time, with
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
    set(SDL_DIALOG ON)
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

# vk_enum_string_helper.h, from the Vulkan-Utility-Libraries of the same SDK release (as Godot takes it): the names
# of Vulkan's enums in validation messages. Only that header is used; the library is not built.
function(_runic_recipe_vulkan_utility)
    runic_require_third_party(vulkan_headers)
    runic_fetch_archive(vulkan_utility FOLDER Vulkan-Utility-Libraries-vulkan-sdk-1.4.363.0
        URL https://codeload.github.com/KhronosGroup/Vulkan-Utility-Libraries/tar.gz/refs/tags/vulkan-sdk-1.4.363.0
        SHA256 a5308b62e3bac84cf45c4d7dd5b830aabace4847fdb71f4fd7db3be034c2bebf
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(vulkan_utility SOURCE_DIR source)
    add_library(runic_vulkan_utility INTERFACE)
    target_include_directories(runic_vulkan_utility SYSTEM INTERFACE "${source}/include")
    target_link_libraries(runic_vulkan_utility INTERFACE Vulkan::Headers)
    add_library(vulkan_utility::enum_string_helper ALIAS runic_vulkan_utility)
endfunction()
runic_third_party_recipe(vulkan_utility TARGETS vulkan_utility::enum_string_helper FETCH _runic_recipe_vulkan_utility
    PRESENTATION)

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

# The libraries Godot's shader container and Vulkan driver use, at Godot 4.8's versions (thirdparty/README.md):
# Zstandard 1.5.7 (BSD-3-Clause) compresses the container's code, with the sources Godot's core/SCsub builds (the
# x86-64 assembly decoder left out: ZSTD_DISABLE_ASM, so no assembler is needed); smol-v (MIT) encodes the SPIR-V in
# it; re-spirv (MIT) optimizes a shader's SPIR-V once its specialization constants are known, against the SPIR-V
# headers SPIRV-Reflect carries (its own SPIRV-Headers submodule is not in the archive).
function(_runic_recipe_zstd)
    runic_fetch_archive(zstd FOLDER zstd-1.5.7
        URL https://codeload.github.com/facebook/zstd/tar.gz/refs/tags/v1.5.7
        SHA256 37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(zstd SOURCE_DIR source)
    set(files common/debug common/entropy_common common/error_private common/fse_decompress common/pool
        common/threading common/xxhash common/zstd_common compress/fse_compress compress/hist compress/huf_compress
        compress/zstd_compress compress/zstd_double_fast compress/zstd_fast compress/zstd_lazy compress/zstd_ldm
        compress/zstd_opt compress/zstd_preSplit compress/zstdmt_compress compress/zstd_compress_literals
        compress/zstd_compress_sequences compress/zstd_compress_superblock decompress/huf_decompress
        decompress/zstd_ddict decompress/zstd_decompress_block decompress/zstd_decompress)
    list(TRANSFORM files PREPEND "${source}/lib/")
    list(TRANSFORM files APPEND ".c")
    add_library(runic_zstd STATIC ${files})
    target_include_directories(runic_zstd SYSTEM PUBLIC "${source}/lib")
    target_include_directories(runic_zstd PRIVATE "${source}/lib/common")
    target_compile_definitions(runic_zstd PRIVATE ZSTD_DISABLE_ASM)
    set_target_properties(runic_zstd PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(zstd::zstd ALIAS runic_zstd)
endfunction()
runic_third_party_recipe(zstd TARGETS zstd::zstd FETCH _runic_recipe_zstd)

function(_runic_recipe_smolv)
    runic_fetch_archive(smolv FOLDER smol-v-9dd54c379ac29fa148cb1b829bb939ba7381d8f4
        URL https://codeload.github.com/aras-p/smol-v/tar.gz/9dd54c379ac29fa148cb1b829bb939ba7381d8f4
        SHA256 6a0e81cf028f90211fa29819a67ba3710397c652e039750b857d18130f3e05f4
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(smolv SOURCE_DIR source)
    add_library(runic_smolv STATIC "${source}/source/smolv.cpp")
    target_include_directories(runic_smolv SYSTEM PUBLIC "${source}/source")
    set_target_properties(runic_smolv PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(smolv::smolv ALIAS runic_smolv)
endfunction()
runic_third_party_recipe(smolv TARGETS smolv::smolv FETCH _runic_recipe_smolv PRESENTATION)

function(_runic_recipe_respv)
    runic_require_third_party(spirv_reflect)
    runic_fetch_archive(respv FOLDER re-spirv-29a77fca357567d00aa37b8ffde19c19cfe477c4
        URL https://codeload.github.com/renderbag/re-spirv/tar.gz/29a77fca357567d00aa37b8ffde19c19cfe477c4
        SHA256 a0bfeeb3b56c11b441e6345aaf9383494279e751bf8fa3377f78ee949f378679
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(respv SOURCE_DIR source)
    FetchContent_GetProperties(spirv_reflect SOURCE_DIR spirv_reflect_source)
    add_library(runic_respv STATIC "${source}/re-spirv.cpp")
    target_include_directories(runic_respv SYSTEM PUBLIC "${source}")
    target_include_directories(runic_respv SYSTEM PRIVATE "${spirv_reflect_source}/include")
    set_target_properties(runic_respv PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(respv::respv ALIAS runic_respv)
endfunction()
runic_third_party_recipe(respv TARGETS respv::respv FETCH _runic_recipe_respv PRESENTATION)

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

# ---- Inter 4.1 and JetBrains Mono 2.304 (both SIL OFL 1.1): the RunicEditor's text fonts (owner, 18 December 2026) ----
# Inter is the text font (Regular) with SemiBold for headings; JetBrains Mono is for logs, paths and numbers in columns.
# Like Lucide, each font file is compiled into a static library as a byte array, so the editor needs no file beside it.
function(_runic_embed_font file symbol label generated)
    if(NOT EXISTS "${generated}" OR "${file}" IS_NEWER_THAN "${generated}")
        file(READ "${file}" bytes HEX)
        string(LENGTH "${bytes}" digits)
        math(EXPR size "${digits} / 2")
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
        file(WRITE "${generated}"
            "// Generated from ${label} by cmake/Dependencies.cmake.\n"
            "#include <cstddef>\n"
            "extern const unsigned char ${symbol}[] = {${bytes}};\n"
            "extern const std::size_t ${symbol}Size = ${size};\n")
    endif()
endfunction()

function(_runic_recipe_inter)
    runic_fetch_archive(inter FOLDER inter-4.1
        URL https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip
        SHA256 9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e)
    FetchContent_GetProperties(inter SOURCE_DIR source)
    set(out "${CMAKE_BINARY_DIR}/generated/inter")
    _runic_embed_font("${source}/extras/ttf/Inter-Regular.ttf" kRunicInterRegularFont
        "Inter-Regular.ttf (Inter 4.1, OFL 1.1)" "${out}/InterRegular.cpp")
    _runic_embed_font("${source}/extras/ttf/Inter-SemiBold.ttf" kRunicInterSemiBoldFont
        "Inter-SemiBold.ttf (Inter 4.1, OFL 1.1)" "${out}/InterSemiBold.cpp")
    add_library(runic_inter STATIC "${out}/InterRegular.cpp" "${out}/InterSemiBold.cpp")
    set_target_properties(runic_inter PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(inter::font ALIAS runic_inter)
endfunction()
runic_third_party_recipe(inter TARGETS inter::font FETCH _runic_recipe_inter PRESENTATION DEVELOPMENT)

function(_runic_recipe_jetbrains_mono)
    runic_fetch_archive(jetbrains_mono FOLDER jetbrains-mono-2.304
        URL https://github.com/JetBrains/JetBrainsMono/releases/download/v2.304/JetBrainsMono-2.304.zip
        SHA256 6f6376c6ed2960ea8a963cd7387ec9d76e3f629125bc33d1fdcd7eb7012f7bbf)
    FetchContent_GetProperties(jetbrains_mono SOURCE_DIR source)
    set(generated "${CMAKE_BINARY_DIR}/generated/jetbrains_mono/JetBrainsMonoRegular.cpp")
    _runic_embed_font("${source}/fonts/ttf/JetBrainsMono-Regular.ttf" kRunicJetBrainsMonoFont
        "JetBrainsMono-Regular.ttf (JetBrains Mono 2.304, OFL 1.1)" "${generated}")
    add_library(runic_jetbrains_mono STATIC "${generated}")
    set_target_properties(runic_jetbrains_mono PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(jetbrains_mono::font ALIAS runic_jetbrains_mono)
endfunction()
runic_third_party_recipe(jetbrains_mono TARGETS jetbrains_mono::font FETCH _runic_recipe_jetbrains_mono
    PRESENTATION DEVELOPMENT)

# ---- The Runic Importer's libraries (private to Runic::Importer, IMP-1, slice 12) ----
# RunicDocs › World authoring and cooking (the Importer: fastgltf, meshoptimizer, Godot's Image code and GPU
# compressors) and Godot-derived code (the libraries Godot bundles come from their own releases, pinned here). Versions:
# the newest releases on 17 December 2026 (owner, 17 December 2026); ConvectionKernels has no releases and is pinned at
# the commit Godot 4.7.2 bundles, its newest. None is shipped: the Importer runs in the RunicEditor and runic-cook.

# simdjson 5.4.1 (Apache-2.0 or MIT) and simdutf 9.5.1 (Apache-2.0 or MIT): fastgltf's JSON parser and base64 decoder,
# each its release's single source file. fastgltf finds them by their targets, so it downloads nothing itself.
function(_runic_recipe_simdjson)
    runic_fetch_archive(simdjson FOLDER simdjson-5.4.1
        URL https://codeload.github.com/simdjson/simdjson/tar.gz/refs/tags/v5.4.1
        SHA256 69441a278d01f834d3af21b6298ed7943afebfd04053b3830d584b2c4149f646
        SOURCE_SUBDIR singleheader/runic-none) # a folder that does not exist: only the sources are fetched
    FetchContent_GetProperties(simdjson SOURCE_DIR source)
    add_library(runic_simdjson STATIC "${source}/singleheader/simdjson.cpp")
    target_include_directories(runic_simdjson SYSTEM PUBLIC "${source}/singleheader")
    target_compile_features(runic_simdjson PUBLIC cxx_std_20)
    set_target_properties(runic_simdjson PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(simdjson::simdjson ALIAS runic_simdjson)
endfunction()
runic_third_party_recipe(simdjson TARGETS simdjson::simdjson FETCH _runic_recipe_simdjson DEVELOPMENT)

function(_runic_recipe_simdutf)
    runic_fetch_archive(simdutf FOLDER simdutf-9.5.1
        URL https://github.com/simdutf/simdutf/releases/download/v9.5.1/singleheader.zip
        SHA256 883d5cf675d11b382df8c97e903391efac0f28cfb7d1b96a6fde72c454ef8908
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(simdutf SOURCE_DIR source)
    add_library(runic_simdutf STATIC "${source}/simdutf.cpp")
    target_include_directories(runic_simdutf SYSTEM PUBLIC "${source}")
    target_compile_features(runic_simdutf PUBLIC cxx_std_20)
    # Only base64, as fastgltf builds it when it downloads simdutf itself.
    target_compile_definitions(runic_simdutf PUBLIC SIMDUTF_FEATURE_BASE64=1 SIMDUTF_FEATURE_DETECT_ENCODING=0
        SIMDUTF_FEATURE_ASCII=0 SIMDUTF_FEATURE_LATIN1=0 SIMDUTF_FEATURE_UTF8=0 SIMDUTF_FEATURE_UTF16=0
        SIMDUTF_FEATURE_UTF32=0)
    set_target_properties(runic_simdutf PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(simdutf::simdutf ALIAS runic_simdutf)
endfunction()
runic_third_party_recipe(simdutf TARGETS simdutf::simdutf FETCH _runic_recipe_simdutf DEVELOPMENT)

# fastgltf 1.0.2 (MIT): glTF 2.0 and GLB, on simdjson and simdutf above.
function(_runic_recipe_fastgltf)
    runic_require_third_party(simdjson simdutf)
    set(FASTGLTF_DOWNLOAD_SIMDJSON OFF)
    set(FASTGLTF_DOWNLOAD_SIMDUTF OFF)
    set(FASTGLTF_ENABLE_INSTALL OFF)
    set(FASTGLTF_ENABLE_TESTS OFF)
    set(FASTGLTF_ENABLE_EXAMPLES OFF)
    set(FASTGLTF_ENABLE_DOCS OFF)
    runic_fetch_archive(fastgltf FOLDER fastgltf-1.0.2
        URL https://codeload.github.com/spnda/fastgltf/tar.gz/refs/tags/v1.0.2
        SHA256 a0c5eb24f39e1fc5f54f104ca30648856f8618a6d8eaf3fcc15f1c0ac65de073)
    set_target_properties(fastgltf PROPERTIES POSITION_INDEPENDENT_CODE ON)
endfunction()
runic_third_party_recipe(fastgltf TARGETS fastgltf::fastgltf FETCH _runic_recipe_fastgltf DEVELOPMENT)

# meshoptimizer 1.3 (MIT): vertex welding, cache order and simplification of imported meshes and collision.
function(_runic_recipe_meshoptimizer)
    runic_fetch_archive(meshoptimizer FOLDER meshoptimizer-1.3
        URL https://codeload.github.com/zeux/meshoptimizer/tar.gz/refs/tags/v1.3
        SHA256 ca4f47d451201593904b9e3067fa54b65db94bc34ab5173864950862b748a145
        SOURCE_SUBDIR src) # a folder without a CMakeLists.txt: only the sources are fetched
    FetchContent_GetProperties(meshoptimizer SOURCE_DIR source)
    file(GLOB sources CONFIGURE_DEPENDS "${source}/src/*.cpp")
    add_library(runic_meshoptimizer STATIC ${sources})
    target_include_directories(runic_meshoptimizer SYSTEM PUBLIC "${source}/src")
    set_target_properties(runic_meshoptimizer PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(meshoptimizer::meshoptimizer ALIAS runic_meshoptimizer)
endfunction()
runic_third_party_recipe(meshoptimizer TARGETS meshoptimizer::meshoptimizer FETCH _runic_recipe_meshoptimizer
    DEVELOPMENT)

# zlib 1.4 (zlib) and libpng 1.6.59 (libpng-2.0): PNG, as Godot's PNG driver reads it. libpng's prebuilt
# configuration; no SIMD filters (Godot's own build turns them off where it cannot pick them).
function(_runic_recipe_zlib)
    runic_fetch_archive(zlib FOLDER zlib-1.4
        URL https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.4
        SHA256 4331355048e286908260fdbeaa0b8cf75ceaf2907c75855a093a6487c7032aaa
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(zlib SOURCE_DIR source)
    set(files adler32 compress crc32 deflate infback inffast inflate inftrees trees uncompr zutil)
    list(TRANSFORM files PREPEND "${source}/")
    list(TRANSFORM files APPEND ".c")
    add_library(runic_zlib STATIC ${files})
    target_include_directories(runic_zlib SYSTEM PUBLIC "${source}")
    set_target_properties(runic_zlib PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(ZLIB::ZLIB ALIAS runic_zlib)
endfunction()
runic_third_party_recipe(zlib TARGETS ZLIB::ZLIB FETCH _runic_recipe_zlib DEVELOPMENT)

function(_runic_recipe_libpng)
    runic_require_third_party(zlib)
    runic_fetch_archive(libpng FOLDER libpng-1.6.59
        URL https://codeload.github.com/pnggroup/libpng/tar.gz/refs/tags/v1.6.59
        SHA256 2540302a1844ad2b2b501977abecfa850f265f97b78f065a712ab4074a89f5b5
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(libpng SOURCE_DIR source)
    set(config "${CMAKE_BINARY_DIR}/generated/libpng")
    configure_file("${source}/scripts/pnglibconf.h.prebuilt" "${config}/pnglibconf.h" COPYONLY)
    set(files png pngerror pngget pngmem pngpread pngread pngrio pngrtran pngrutil pngset pngtrans pngwio pngwrite
        pngwtran pngwutil)
    list(TRANSFORM files PREPEND "${source}/")
    list(TRANSFORM files APPEND ".c")
    add_library(runic_libpng STATIC ${files})
    target_include_directories(runic_libpng SYSTEM PUBLIC "${source}" "${config}")
    target_compile_definitions(runic_libpng PRIVATE PNG_ARM_NEON_OPT=0 PNG_INTEL_SSE_OPT=0 PNG_POWERPC_VSX_OPT=0
        PNG_MIPS_MSA_OPT=0 PNG_LOONGARCH_LSX_OPT=0 PNG_RISCV_RVV_OPT=0)
    target_link_libraries(runic_libpng PUBLIC ZLIB::ZLIB)
    set_target_properties(runic_libpng PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(PNG::PNG ALIAS runic_libpng)
endfunction()
runic_third_party_recipe(libpng TARGETS PNG::PNG FETCH _runic_recipe_libpng DEVELOPMENT)

# libjpeg-turbo 3.2.2 (IJG, BSD-3-Clause, zlib): JPEG through its TurboJPEG API, as Godot's JPEG loader reads it.
# Its CMake refuses add_subdirectory() and asks for ExternalProject_Add(): the pinned archive is fetched here and built
# by its own CMake at build time, static, SIMD off (no assembler needed); the TurboJPEG library is imported from it.
function(_runic_recipe_libjpeg_turbo)
    include(ExternalProject)
    # The install prefix below is given explicitly: take CMake's newer behaviour and keep the configure quiet.
    if(POLICY CMP0225)
        cmake_policy(SET CMP0225 NEW)
    endif()
    runic_fetch_archive(libjpeg_turbo FOLDER libjpeg-turbo-3.2.2
        URL https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/tar.gz/refs/tags/3.2.2
        SHA256 4472c52069c5e42ceb073ecf56cfb88c832227c7e04a6d2b53fe32cd47c7e4d9
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(libjpeg_turbo SOURCE_DIR source BINARY_DIR binary)
    set(build "${binary}/external-build")
    if(MSVC)
        set(library "${build}/turbojpeg-static.lib")
    else()
        set(library "${build}/libturbojpeg.a")
    endif()
    ExternalProject_Add(runic_libjpeg_turbo_build
        SOURCE_DIR "${source}"
        BINARY_DIR "${build}"
        CMAKE_ARGS
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5
            -DENABLE_SHARED=OFF
            -DENABLE_STATIC=ON
            -DWITH_SIMD=OFF
            -DWITH_TURBOJPEG=ON
            -DWITH_TOOLS=OFF
            -DWITH_TESTS=OFF
            -DWITH_FUZZ=OFF
        BUILD_COMMAND ${CMAKE_COMMAND} --build "${build}" --config Release --target turbojpeg-static
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS "${library}")
    add_library(runic_turbojpeg STATIC IMPORTED GLOBAL)
    set_target_properties(runic_turbojpeg PROPERTIES IMPORTED_LOCATION "${library}")
    file(MAKE_DIRECTORY "${build}")
    target_include_directories(runic_turbojpeg SYSTEM INTERFACE "${source}/src" "${build}")
    add_dependencies(runic_turbojpeg runic_libjpeg_turbo_build)
    add_library(libjpeg-turbo::turbojpeg ALIAS runic_turbojpeg)
endfunction()
runic_third_party_recipe(libjpeg_turbo TARGETS libjpeg-turbo::turbojpeg FETCH _runic_recipe_libjpeg_turbo DEVELOPMENT)

# The GPU-format compressors Godot's Image code calls (its modules etcpak, cvtt and astcenc), on the CPU: etcpak 2.1
# (BSD-3-Clause) for BC1, BC3, BC4, BC5 and ETC2; ConvectionKernels (MIT) for BC6H and BC7; astc-encoder 5.7.1
# (Apache-2.0) for ASTC. Godot's GPU path (betsy) needs a RenderingDevice, which the Importer may not link. etcpak and
# astc-encoder also decompress, which Godot does in every build (REN-6 checkpoint 1, step 5, D92): the Renderer links
# them too, so they are not development-only; ConvectionKernels stays with the Importer.
function(_runic_recipe_etcpak)
    runic_fetch_archive(etcpak FOLDER etcpak-2.1
        URL https://codeload.github.com/wolfpld/etcpak/tar.gz/refs/tags/2.1
        SHA256 7b076ca044318bafeefef28bf5653f2fe6a21cc63f68f628fc696964925f695e
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(etcpak SOURCE_DIR source)
    set(files bc7enc Dither ProcessDxtc ProcessRGB Tables) # ProcessDxtc calls bc7enc (its BC7 path, unused)
    list(TRANSFORM files PREPEND "${source}/")
    list(TRANSFORM files APPEND ".cpp")
    add_library(runic_etcpak STATIC ${files})
    target_include_directories(runic_etcpak SYSTEM PUBLIC "${source}")
    set_target_properties(runic_etcpak PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(etcpak::etcpak ALIAS runic_etcpak)
endfunction()
runic_third_party_recipe(etcpak TARGETS etcpak::etcpak FETCH _runic_recipe_etcpak)

# Godot's ETC1, ETC2 and EAC block decoders, which its etcpak module decompresses with: thirdparty/etcpak/DecodeRGB.cpp
# and .hpp of Godot 4.8-stable (6b1d992), "based on the code from the original repository" (BSD-3-Clause, etcpak's), not
# in etcpak's own release. They come as pinned files (runic_fetch_files, D94) and use etcpak's tables.
function(_runic_recipe_etcpak_decode)
    runic_require_third_party(etcpak)
    runic_fetch_files(etcpak_decode FOLDER godot-etcpak-decode-6b1d9928
        URL https://raw.githubusercontent.com/godotengine/godot/6b1d9928daae3867beddb1110a99468b4b09cf34/thirdparty/etcpak
        FILES DecodeRGB.cpp 206f9ed5fea3608ec57fa8ed6eba65789deb5fad1b49335566cee032de6c2d21
              DecodeRGB.hpp c74077b99755ad7742e83e0dcf5e7e7d75dfe14d4540ec4bea10a122417abfcf)
    add_library(runic_etcpak_decode STATIC "${etcpak_decode_SOURCE_DIR}/DecodeRGB.cpp")
    target_include_directories(runic_etcpak_decode SYSTEM PUBLIC "${etcpak_decode_SOURCE_DIR}")
    target_link_libraries(runic_etcpak_decode PRIVATE etcpak::etcpak)
    set_target_properties(runic_etcpak_decode PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(etcpak::decode ALIAS runic_etcpak_decode)
endfunction()
runic_third_party_recipe(etcpak_decode TARGETS etcpak::decode FETCH _runic_recipe_etcpak_decode PRESENTATION)

function(_runic_recipe_cvtt)
    runic_fetch_archive(cvtt FOLDER ConvectionKernels-350416daa4e98f1c17ffc273b134d0120a2ef230
        URL https://codeload.github.com/elasota/ConvectionKernels/tar.gz/350416daa4e98f1c17ffc273b134d0120a2ef230
        SHA256 955df000fff2480962509bfbea767bb1c53b5b29883aba94ad832ad42f075803
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(cvtt SOURCE_DIR source)
    set(files API ETC BC67 IndexSelector BC6H_IO S3TC BC7_PrioData SingleFile BCCommon Util)
    list(TRANSFORM files PREPEND "${source}/ConvectionKernels_")
    list(TRANSFORM files APPEND ".cpp")
    add_library(runic_cvtt STATIC ${files})
    target_include_directories(runic_cvtt SYSTEM PUBLIC "${source}")
    set_target_properties(runic_cvtt PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(cvtt::cvtt ALIAS runic_cvtt)
endfunction()
runic_third_party_recipe(cvtt TARGETS cvtt::cvtt FETCH _runic_recipe_cvtt DEVELOPMENT)

function(_runic_recipe_astcenc)
    runic_fetch_archive(astcenc FOLDER astc-encoder-5.7.1
        URL https://codeload.github.com/ARM-software/astc-encoder/tar.gz/refs/tags/5.7.1
        SHA256 37ff3928c4c156fb3ac0d1adb5df144ff9c5cdbc8a8e1ffeb20229cc7f35c767
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(astcenc SOURCE_DIR source)
    file(GLOB sources CONFIGURE_DEPENDS "${source}/Source/astcenc_*.cpp")
    add_library(runic_astcenc STATIC ${sources})
    target_include_directories(runic_astcenc SYSTEM PUBLIC "${source}/Source")
    set_target_properties(runic_astcenc PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(astcenc::astcenc ALIAS runic_astcenc)
endfunction()
runic_third_party_recipe(astcenc TARGETS astcenc::astcenc FETCH _runic_recipe_astcenc)

# bcdec (MIT or Unlicense), the BC1 to BC7 block decoder Godot's bcdec module decompresses with, at the commit Godot
# 4.8 takes (thirdparty/misc/bcdec.h: 80859ed, 2026, version 0.985). One header; the Renderer's ImageDecompressBcdec.cpp
# compiles its implementation, as Godot's module does (D92).
function(_runic_recipe_bcdec)
    runic_fetch_archive(bcdec FOLDER bcdec-80859ed3b7afb1c527a2a99d70c61457bea72d0c
        URL https://codeload.github.com/iOrange/bcdec/tar.gz/80859ed3b7afb1c527a2a99d70c61457bea72d0c
        SHA256 c54b589fd1db768994c8bb4bbe9dbd658fb9401ce56cb7a1c544cb1ca2c0a033
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(bcdec SOURCE_DIR source)
    add_library(runic_bcdec INTERFACE)
    target_include_directories(runic_bcdec SYSTEM INTERFACE "${source}")
    add_library(bcdec::bcdec ALIAS runic_bcdec)
endfunction()
runic_third_party_recipe(bcdec TARGETS bcdec::bcdec FETCH _runic_recipe_bcdec PRESENTATION)

# ---- Embree 4.4.0 (Apache-2.0): the occlusion culling's ray caster (private to Runic::Renderer) ----
# The version Godot 4.8's raycast module bundles (thirdparty/README.md: the tag v4.4.0, commit ff93817), built as
# modules/raycast/SCsub builds it: its 44 sources, the SSE2 kernels only (EMBREE_TARGET_SSE2, EMBREE_LOWEST_ISA) under
# Godot's x86-64 flags (SSE4.2 and POPCNT, no FMA contraction) rather than Runic's x86-64-v3, so its rays hit where
# Godot's do; Embree's own task scheduler (TASKING_INTERNAL); no asserts; optimized in every build of GCC and Clang
# (MSVC's debug checks forbid it there); C++17, warnings off and Godot's code-generation flags (Embree's gnu.cmake). Godot's configuration (its patch 0002) is written from
# Embree's own templates, as Embree's CMakeLists.txt writes them, into the build tree: third-party code is never
# edited. Godot's other patches are not needed: Runic builds with exceptions (0001), 0003 to 0005 are for the web and
# MinGW, and the two includes of 0006 are forced on the command line. Embree creates no thread: every scene commit
# joins on Core's pool (Renderer decision D159).
function(_runic_recipe_embree)
    runic_fetch_archive(embree FOLDER embree-4.4.0
        URL https://codeload.github.com/embree/embree/tar.gz/refs/tags/v4.4.0
        SHA256 acb517b0ea0f4b442235d5331b69f96192c28da6aca5d5dde0cbe40799638d5c
        SOURCE_SUBDIR runic-none)
    FetchContent_GetProperties(embree SOURCE_DIR source)
    set(files common/sys/sysinfo common/sys/alloc common/sys/estring common/sys/filename common/sys/library
        common/sys/thread common/sys/regression common/sys/mutex common/sys/condition common/sys/barrier
        common/math/constants common/simd/sse common/lexers/stringstream common/lexers/tokenstream
        common/tasking/taskschedulerinternal kernels/common/device kernels/common/stat kernels/common/acceln
        kernels/common/accelset kernels/common/state kernels/common/rtcore kernels/common/rtcore_builder
        kernels/common/scene kernels/common/scene_verify kernels/common/alloc kernels/common/geometry
        kernels/common/scene_triangle_mesh kernels/geometry/primitive4 kernels/builders/primrefgen kernels/bvh/bvh
        kernels/bvh/bvh_statistics kernels/bvh/bvh4_factory kernels/bvh/bvh8_factory kernels/bvh/bvh_collider
        kernels/bvh/bvh_rotate kernels/bvh/bvh_refit kernels/bvh/bvh_builder kernels/bvh/bvh_builder_morton
        kernels/bvh/bvh_builder_sah kernels/bvh/bvh_builder_sah_spatial kernels/bvh/bvh_builder_sah_mb
        kernels/bvh/bvh_builder_twolevel kernels/bvh/bvh_intersector1_bvh4 kernels/bvh/bvh_intersector_hybrid4_bvh4)
    list(TRANSFORM files PREPEND "${source}/")
    list(TRANSFORM files APPEND ".cpp")
    # Godot's configuration: triangles, ray packets and filter functions only, one instance level, a static library
    # without a namespace, the version from Embree's CMakeLists.txt and the commit as its hash.
    set(config "${CMAKE_BINARY_DIR}/embree-config")
    set(EMBREE_VERSION_MAJOR 4)
    set(EMBREE_VERSION_MINOR 4)
    set(EMBREE_VERSION_PATCH 0)
    set(EMBREE_VERSION_NUMBER 40400)
    set(EMBREE_VERSION_NOTE "")
    set(EMBREE_MAX_INSTANCE_LEVEL_COUNT 1)
    set(EMBREE_SYCL_GEOMETRY_CALLBACK OFF)
    set(EMBREE_MIN_WIDTH OFF)
    set(EMBREE_STATIC_LIB ON)
    set(EMBREE_FILTER_FUNCTION ON)
    set(EMBREE_GEOMETRY_TRIANGLE ON)
    set(EMBREE_RAY_PACKETS ON)
    set(EMBREE_CURVE_SELF_INTERSECTION_AVOIDANCE_FACTOR 2.0)
    set(EMBREE_DISC_POINT_SELF_INTERSECTION_AVOIDANCE ON)
    set(EMBREE_HASH ff9381774dc99fea81a932ad276677aad6a3d4dd)
    configure_file("${source}/kernels/rtcore_config.h.in" "${config}/include/embree4/rtcore_config.h")
    configure_file("${source}/kernels/config.h.in" "${config}/kernels/config.h")
    configure_file("${source}/kernels/hash.h.in" "${config}/kernels/hash.h")
    # Embree's headers include rtcore_config.h by name, and its kernels include ../config.h and ../hash.h from
    # kernels/common: the generated files are found through these folders.
    file(MAKE_DIRECTORY "${config}/kernels/common")
    add_library(runic_embree STATIC ${files})
    target_include_directories(runic_embree SYSTEM PUBLIC "${source}/include" "${config}/include/embree4")
    target_include_directories(runic_embree PRIVATE "${source}" "${config}/kernels/common")
    target_compile_definitions(runic_embree PRIVATE EMBREE_TARGET_SSE2 EMBREE_LOWEST_ISA TASKING_INTERNAL NDEBUG)
    set_target_properties(runic_embree PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON
        POSITION_INDEPENDENT_CODE ON)
    set(x86_64 FALSE)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|x64)$")
        set(x86_64 TRUE)
    endif()
    if(MSVC)
        # Godot's MSVC build: SSE4.2 (/d2archSSE42) and the defines GCC and Clang set for it; C4324 is Embree's
        # intentional padding.
        target_compile_options(runic_embree PRIVATE /w /wd4324)
        if(x86_64)
            target_compile_options(runic_embree PRIVATE /d2archSSE42)
            target_compile_definitions(runic_embree PRIVATE __SSE__ __SSE2__ __SSE3__ __SSSE3__ __SSE4_1__ __SSE4_2__)
        else()
            target_compile_definitions(runic_embree PRIVATE __SSE__ __SSE2__)
        endif()
        target_compile_options(runic_embree PRIVATE /FItype_traits /FIexception)
    else()
        if(x86_64)
            target_compile_options(runic_embree PRIVATE -msse4.2 -mpopcnt)
        else()
            # Embree's SSE2 kernels through sse2neon.
            target_compile_definitions(runic_embree PRIVATE __SSE__ __SSE2__)
            if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
                target_compile_options(runic_embree PRIVATE -flax-vector-conversions)
            endif()
        endif()
        target_compile_options(runic_embree PRIVATE -O3 -w -ffp-contract=off -fno-strict-overflow
            -fno-delete-null-pointer-checks -fwrapv -fsigned-char -fno-strict-aliasing -fno-tree-vectorize
            -fvisibility=hidden -fvisibility-inlines-hidden "SHELL:-include type_traits" "SHELL:-include exception")
    endif()
    if(WIN32)
        target_link_libraries(runic_embree PRIVATE psapi)
    endif()
    add_library(embree::embree ALIAS runic_embree)
endfunction()
runic_third_party_recipe(embree TARGETS embree::embree FETCH _runic_recipe_embree PRESENTATION)
