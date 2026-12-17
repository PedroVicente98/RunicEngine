#pragma once

// How a theme becomes ImGui's style (EDT-1): each token's ImGui colors, and the whole style written in one place, so
// every panel takes it and none styles itself.

#include <imgui.h>

#include "EditorTheme.hpp"

namespace Runic::EditorUI::Detail {

// Writes the theme into style: the base's colors, then every token over them, then the sizes.
void ApplyTheme(const Theme &theme, ImGuiStyle &style);

ImVec4 ToImGui(const Math::Vec4 &color);

} // namespace Runic::EditorUI::Detail
