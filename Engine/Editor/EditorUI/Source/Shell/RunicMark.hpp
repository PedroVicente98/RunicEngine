#pragma once

// The editor's mark until the Engine has a designed one (the owner, 18 December 2026: "a green R"): a green rounded
// square with a dark R, drawn from a 5 × 7 letter so no image file is needed. The OS window's icon is this image; the
// title bar draws the same mark with ImGui.

#include "Window.hpp"

#include <array>
#include <cstdint>

namespace Runic::EditorUI::Detail {

inline constexpr std::uint32_t kMarkIconPx = 64;
// The letter R, five columns by seven rows, '#' marked.
inline constexpr std::array<const char *, 7> kMarkLetter = {
    "####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#",
};
inline constexpr std::uint32_t kMarkLetterColumns = 5;
inline constexpr std::uint32_t kMarkLetterRows = 7;

// The icon's pixels (made once, kept for the program's life).
Window::IconImage RunicMarkIcon();

} // namespace Runic::EditorUI::Detail
