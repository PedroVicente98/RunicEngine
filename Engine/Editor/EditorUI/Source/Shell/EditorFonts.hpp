#pragma once

// Where the shell's fonts sit in ImGui's font atlas (EDT-1): LoadFonts adds them in this order, so the widgets find
// the heading and monospace fonts without a global. Private to Runic::EditorUI.

namespace Runic::EditorUI::Detail {

inline constexpr int kTextFontIndex = 0;      // Inter Regular (or the theme's textFont), with Lucide's icons
inline constexpr int kHeadingFontIndex = 1;   // Inter SemiBold, with the icons
inline constexpr int kMonospaceFontIndex = 2; // JetBrains Mono Regular, with the icons

} // namespace Runic::EditorUI::Detail
