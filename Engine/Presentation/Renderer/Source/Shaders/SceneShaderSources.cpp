#include "Shaders/SceneShaderSources.hpp"

#include "RendererSceneShaderSources.hpp"

#include <filesystem>
#include <string>

namespace Runic::Renderer::Detail {

std::optional<ShaderSource> LoadSceneShaderSource(std::string_view path, std::string_view includer) {
    const std::filesystem::path base = std::filesystem::path(includer).parent_path();
    const std::string wanted = (base / path).lexically_normal().generic_string();
    for (const auto &entry : kSceneShaderSources) {
        if (entry.path == wanted) {
            return ShaderSource{std::string(entry.path), std::string(entry.text)};
        }
    }
    return std::nullopt;
}

} // namespace Runic::Renderer::Detail
