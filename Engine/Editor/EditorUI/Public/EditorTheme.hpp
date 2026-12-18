#pragma once

// The editor's theme (EDT-1; RunicDocs › Standalone runtime and editor › The editor: Shell and styling, Theme): the
// tokens every panel is drawn with (colors, rounding, spacing, borders, fonts and sizes), read from a JSON theme file.
// The shell applies the theme in the code every panel shares, so no panel styles itself. Three built-in themes: Stone
// (the default since 18 December 2026, the colors of Bearded Theme Monokai Stone, the owner's VS Code theme), ImGui's
// dark style and a light one; a theme file names the one it starts from and changes only the tokens it lists.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "Math.hpp"
#include "Result.hpp"

namespace Runic::EditorUI {

// The color tokens, each named in the theme file by its key (ThemeColorKey).
enum class ThemeColor : std::uint8_t {
    Text,
    TextDisabled,
    WindowBackground,
    PanelBackground, // a docked panel's and a child area's background
    PopupBackground,
    Border,
    FrameBackground,
    FrameHovered,
    FrameActive,
    TitleBar,
    TitleBarActive,
    MenuBar,
    Button,
    ButtonHovered,
    ButtonActive,
    Header,
    HeaderHovered,
    HeaderActive,
    Tab,
    TabHovered,
    TabSelected,
    TabDimmed,
    TabDimmedSelected,
    Separator,
    ScrollbarBackground,
    ScrollbarGrab,
    CheckMark,
    SliderGrab,
    TextSelection,
    DockingPreview,
    DockingEmpty,
    Accent, // the editor's own accents: the selection in a list, the focused viewport's frame
};
inline constexpr std::size_t kThemeColorCount = 32;

// The token's key in a theme file's "colors" object: "text", "window_background"...
std::string_view ThemeColorKey(ThemeColor color) noexcept;

// The styles a theme starts from. Stone is drawn over ImGui's dark style.
inline constexpr std::string_view kThemeBaseDark = "dark";
inline constexpr std::string_view kThemeBaseLight = "light";
inline constexpr std::string_view kThemeBaseStone = "stone";

// The default text size in pixels, ImGui's own font's.
inline constexpr float kDefaultFontSizePx = 13.0f;
// Stone's text size: the editor's default theme reads at VS Code's size.
inline constexpr float kStoneFontSizePx = 15.0f;

struct Theme {
    std::string name;                                  // "dark", "light", or the file's
    std::string base = std::string(kThemeBaseDark);    // ImGui's style under the tokens: its other colors
    std::array<Math::Vec4, kThemeColorCount> colors{}; // RGBA from 0 to 1, as ImGui takes them, by ThemeColor
    // Rounding, in pixels.
    float windowRounding = 0.0f;
    float frameRounding = 0.0f;
    float tabRounding = 0.0f;
    float popupRounding = 0.0f;
    float scrollbarRounding = 0.0f;
    float grabRounding = 0.0f;
    // Spacing, in pixels.
    Math::Vec2 windowPadding{8.0f, 8.0f};
    Math::Vec2 framePadding{4.0f, 3.0f};
    Math::Vec2 itemSpacing{8.0f, 4.0f};
    float indentSpacing = 21.0f;
    float scrollbarSize = 14.0f;
    // Borders, in pixels (0 or 1 in ImGui's renderer).
    float windowBorder = 1.0f;
    float frameBorder = 0.0f;
    float popupBorder = 1.0f;
    float tabBorder = 0.0f;
    // Fonts: a TTF or OTF file for the text (empty: ImGui's own font) and the sizes.
    std::string textFont;
    float fontSizePx = kDefaultFontSizePx;
    float iconSizePx = kDefaultFontSizePx;
};

// Stone (Bearded Theme Monokai Stone's colors, flat and rounded like VS Code), ImGui's dark style as tokens, and a
// light one.
Theme StoneTheme();
Theme DarkTheme();
Theme LightTheme();

// The accent colors Stone shares with the Monokai palette, for what a panel marks on its own (a state, a warning).
struct ThemeAccents {
    Math::Vec4 green;  // success, the editor's mark
    Math::Vec4 yellow; // warnings
    Math::Vec4 red;    // errors, the close button
    Math::Vec4 blue;   // information, the focus
    Math::Vec4 orange;
    Math::Vec4 purple;
};
ThemeAccents MonokaiAccents();

// The theme file's keys.
inline constexpr std::string_view kThemeBaseKey = "base"; // "stone", "dark" or "light": the theme it starts from
inline constexpr std::string_view kThemeNameKey = "name";
inline constexpr std::string_view kThemeColorsKey = "colors"; // token key → "#RRGGBB" or "#RRGGBBAA"
inline constexpr std::string_view kThemeRoundingKey = "rounding";
inline constexpr std::string_view kThemeSpacingKey = "spacing";
inline constexpr std::string_view kThemeBordersKey = "borders";
inline constexpr std::string_view kThemeFontsKey = "fonts";

// Reads a theme file's text. Fails with "<key>: <what is wrong>" for anything it cannot read: text that is not JSON,
// an unknown key, a color that is not #RRGGBB or #RRGGBBAA, a size below zero.
Core::Result<Theme> ParseTheme(std::string_view json);
Core::Result<Theme> LoadTheme(const std::filesystem::path &file);

} // namespace Runic::EditorUI
