#pragma once

// The scene shaders' files (Source/Shaders/Scene: Godot's renderer_rd/shaders folder, the files Runic uses), embedded
// at build time: scene_forward_clustered.glsl and its includes, which each spatial material compiles with, and
// tex_blit.glsl, the drawable textures' blit. Their paths are relative to that folder.

#include "Shaders/ShaderCommon.hpp"

#include <optional>
#include <string_view>

namespace Runic::Renderer::Detail {

// The embedded file at path, resolved beside its includer (none for a top-level file); none when it is not embedded.
// It is the include loader both shaders' builds read their includes through.
std::optional<ShaderSource> LoadSceneShaderSource(std::string_view path, std::string_view includer);

} // namespace Runic::Renderer::Detail
