#pragma once

// Shaders compiled to SPIR-V at build time (REN-2). runic_renderer_bake_shader() (the Renderer's
// CMakeLists.txt) runs the bake tool on a GLSL file in Godot's format (#[vertex] and #[fragment],
// or #[compute], sections; #VERSION_DEFINES where a variant's defines go) and writes a header that
// defines one BakedShader with a variant per set of defines. The SPIR-V lives in the program's
// read-only data; nothing is compiled at run time.

#include "RenderDeviceTypes.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Renderer {

struct BakedStage {
    ShaderStage stage = ShaderStage::Vertex;
    std::span<const std::uint32_t> spirv;
};

// One variant: the defines it was compiled with, comma-separated ("" for none), and its stages.
struct BakedVariant {
    std::string_view defines;
    std::span<const BakedStage> stages;
};

// What RenderDevice::ShaderCreateFromSpirv takes: the stages' SPIR-V (copied out of the program's data) and a name.
struct BakedShaderSource {
    std::string name;
    std::vector<ShaderStageSpirvData> stages;
};

struct BakedShader {
    std::string_view name; // the NAME given to runic_renderer_bake_shader
    std::span<const BakedVariant> variants;

    // The variant compiled with these defines (comma-separated, in the order the bake listed them).
    const BakedVariant *Find(std::string_view defines) const;
    // The variant's stages as Godot's shader_create_from_spirv takes them, and the shader's name
    // ("<name>[<defines>]"); nothing when there is no such variant.
    std::optional<BakedShaderSource> Source(std::string_view defines = {}) const;
};

} // namespace Runic::Renderer
