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

std::optional<ShaderSpec> BakedShader::Spec(std::string_view defines) const {
    const BakedVariant *variant = Find(defines);
    if (variant == nullptr) {
        return std::nullopt;
    }
    ShaderSpec spec;
    for (const BakedStage &stage : variant->stages) {
        spec.stages.push_back({stage.stage, stage.spirv});
    }
    spec.name = std::format(kVariantNameFormat, name, defines);
    return spec;
}

} // namespace Runic::Renderer
