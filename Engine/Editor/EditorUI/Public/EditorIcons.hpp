#pragma once

// The editor's icon font (EDT-1): Lucide 1.94.0 (ISC), merged into the text font so a title or a menu entry writes
// an icon as a character. The codepoints below are the font's (its codepoints.json) for the icons the Engine's panels
// use; a panel may name any other codepoint of the font.

#include <string>

namespace Runic::EditorUI {

// An icon as text (its UTF-8), for a label: IconText(kIconSave) + " Save".
std::string IconText(char32_t icon);

inline constexpr char32_t kIconBox = 0xE061;
inline constexpr char32_t kIconCopy = 0xE09E;
inline constexpr char32_t kIconFile = 0xE0C0;
inline constexpr char32_t kIconFolder = 0xE0D7;
inline constexpr char32_t kIconFolderOpen = 0xE247;
inline constexpr char32_t kIconGlobe = 0xE0E8;
inline constexpr char32_t kIconInfo = 0xE0F9;
inline constexpr char32_t kIconLayers = 0xE529;
inline constexpr char32_t kIconLayoutDashboard = 0xE1C1;
inline constexpr char32_t kIconListTree = 0xE408;
inline constexpr char32_t kIconMaximize = 0xE112;
inline constexpr char32_t kIconMinimize = 0xE11A;
inline constexpr char32_t kIconMinus = 0xE11C;
inline constexpr char32_t kIconMonitor = 0xE11D;
inline constexpr char32_t kIconPause = 0xE12E;
inline constexpr char32_t kIconPlay = 0xE13C;
inline constexpr char32_t kIconSave = 0xE14D;
inline constexpr char32_t kIconServer = 0xE153;
inline constexpr char32_t kIconScrollText = 0xE45F;
inline constexpr char32_t kIconSettings = 0xE154;
inline constexpr char32_t kIconSlidersHorizontal = 0xE29A;
inline constexpr char32_t kIconSquare = 0xE167;
inline constexpr char32_t kIconStepForward = 0xE3EA;
inline constexpr char32_t kIconX = 0xE1B2;

// The private-use range the font's icons lie in, which the shell merges into the text font.
inline constexpr char32_t kIconFirst = 0xE000;
inline constexpr char32_t kIconLast = 0xF8FF;

} // namespace Runic::EditorUI
