#include "BakedShader.hpp"

#include <algorithm>
#include <format>

namespace Runic::Renderer {

namespace {
// A variant's shader is named "<name>[<defines>]" (the device's object name in debug tools).
constexpr std::string_view kVariantNameFormat = "{}[{}]";
} // namespace

const BakedVariant *BakedShader::Find(std::string_view defines) const {
    const auto found = std::ranges::find(variants, defines, &BakedVariant::defines);
    return found == variants.end() ? nullptr : &*found;
}

std::optional<BakedShaderSource> BakedShader::Source(std::string_view defines) const {
    const BakedVariant *variant = Find(defines);
    if (variant == nullptr) {
        return std::nullopt;
    }
    BakedShaderSource source;
    for (const BakedStage &stage : variant->stages) {
        ShaderStageSpirvData &data = source.stages.emplace_back();
        data.shaderStage = stage.stage;
        const auto *bytes = reinterpret_cast<const std::uint8_t *>(stage.spirv.data());
        data.spirv.assign(bytes, bytes + stage.spirv.size_bytes());
    }
    source.name = std::format(kVariantNameFormat, name, defines);
    return source;
}

} // namespace Runic::Renderer
