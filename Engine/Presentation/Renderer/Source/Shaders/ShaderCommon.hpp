#pragma once

// What the shader code shares (REN-2): the shader modes, the status the parser and compiler return
// (Godot's Error, reduced to the codes they use), a diagnostic with its file and line, the loader
// that resolves an #include, and the macros that stand for Godot's ERR_FAIL_* (log the broken
// condition, then return).

#include "Log.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace Runic::Renderer::Detail {

// What a shader written in Godot's shading language is for (Godot's RenderingServer::ShaderMode;
// its enumerators keep Godot's names, as the rest of the shader language does).
enum ShaderMode : std::uint8_t {
    SHADER_SPATIAL,
    SHADER_CANVAS_ITEM,
    SHADER_PARTICLES,
    SHADER_SKY,
    SHADER_FOG,
    SHADER_TEXTURE_BLIT,
    SHADER_MAX,
};

// What Godot asks its RenderingServer, OS and Engine singletons, answered for Runic: one Vulkan
// renderer, the clustered forward one Godot calls Forward+ (CURRENT_RENDERER is 2, Godot's
// RENDERER_FORWARD_PLUS), no low-end path and no XR yet.
inline constexpr bool kLowEndRenderer = false;
inline constexpr bool kXrEnabled = false;
// The varyings a shader may declare (Godot asks its rendering utilities for the device limit).
inline constexpr std::uint32_t kMaxShaderVaryings = 31;
inline constexpr const char *kCompatibilityRendererDefine = "0";
inline constexpr const char *kMobileRendererDefine = "1";
inline constexpr const char *kForwardPlusRendererDefine = "2";
inline constexpr const char *kCurrentRendererDefine = kForwardPlusRendererDefine;

// Godot's Error, the codes the shader code returns.
enum class ShaderStatus : std::uint8_t {
    Ok,
    Failed,
    ParseError,
    Bug,
    InvalidParameter,
    CantOpen,
    Unavailable,
};

// A compiler's complaint: where (file and 1-based line; file is empty for the code given directly)
// and what.
struct ShaderDiagnostic {
    std::string file;
    std::int32_t line = 0;
    std::string message;
    friend bool operator==(const ShaderDiagnostic &, const ShaderDiagnostic &) = default;
};

// A file of shader code: its path (the one diagnostics name, and the one an #include in it is
// relative to) and its text.
struct ShaderSource {
    std::string path;
    std::string code;
};

// Resolves an #include: the file the directive names, or nothing when there is no such file. The
// path is as written in the directive, and includer is the path of the file that has the directive
// (empty for the code given directly). The loader decides what a path means (Godot asks its
// ResourceLoader).
using ShaderIncludeLoader =
    std::function<std::optional<ShaderSource>(std::string_view path, std::string_view includer)>;

// The most nested #include levels (Godot's limit).
inline constexpr int kMaxIncludeDepth = 25;

// A 64-bit FNV-1a hash of text, which the preprocessor uses to find an include cycle (Godot's
// String::hash64).
std::uint64_t Hash64(std::string_view text);

} // namespace Runic::Renderer::Detail

// Godot's ERR_FAIL_* family: a condition that should never hold is logged with where it was found,
// and the function returns. They report bugs, never a user's shader errors.
#define RUNIC_SHADER_REPORT_BUG(what)                                                              \
    RUNIC_LOG_ERROR("RUNIC: shaders: {} ({}:{})", what, __FILE__, __LINE__)
#define RUNIC_SHADER_FAIL_COND(cond)                                                               \
    do {                                                                                           \
        if (cond) {                                                                                \
            RUNIC_SHADER_REPORT_BUG("condition \"" #cond "\" is true");                            \
            return;                                                                                \
        }                                                                                          \
    } while (false)
#define RUNIC_SHADER_FAIL_COND_V(cond, value)                                                      \
    do {                                                                                           \
        if (cond) {                                                                                \
            RUNIC_SHADER_REPORT_BUG("condition \"" #cond "\" is true");                            \
            return value;                                                                          \
        }                                                                                          \
    } while (false)
#define RUNIC_SHADER_FAIL_NULL(pointer) RUNIC_SHADER_FAIL_COND((pointer) == nullptr)
#define RUNIC_SHADER_FAIL_NULL_V(pointer, value)                                                   \
    RUNIC_SHADER_FAIL_COND_V((pointer) == nullptr, value)
#define RUNIC_SHADER_INDEX_OUTSIDE(index, size)                                                    \
    (static_cast<std::int64_t>(index) < 0 ||                                                       \
     static_cast<std::int64_t>(index) >= static_cast<std::int64_t>(size))
#define RUNIC_SHADER_FAIL_INDEX(index, size)                                                       \
    RUNIC_SHADER_FAIL_COND(RUNIC_SHADER_INDEX_OUTSIDE(index, size))
#define RUNIC_SHADER_FAIL_INDEX_V(index, size, value)                                              \
    RUNIC_SHADER_FAIL_COND_V(RUNIC_SHADER_INDEX_OUTSIDE(index, size), value)
#define RUNIC_SHADER_FAIL_V(value)                                                                 \
    do {                                                                                           \
        RUNIC_SHADER_REPORT_BUG("unreachable");                                                    \
        return value;                                                                              \
    } while (false)
#define RUNIC_SHADER_FAIL_V_MSG(value, message)                                                    \
    do {                                                                                           \
        RUNIC_SHADER_REPORT_BUG(message);                                                          \
        return value;                                                                              \
    } while (false)
#define RUNIC_SHADER_CONTINUE(cond)                                                                \
    if (cond) {                                                                                    \
        RUNIC_SHADER_REPORT_BUG("condition \"" #cond "\" is true");                                \
        continue;                                                                                  \
    }
#define RUNIC_SHADER_PRINT_ERROR(message) RUNIC_SHADER_REPORT_BUG(message)
