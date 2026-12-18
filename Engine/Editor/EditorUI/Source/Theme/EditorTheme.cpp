// The editor's theme (EditorTheme.hpp): tokens, ImGui's two styles as the defaults, the theme file read with
// yyjson, and the theme written into ImGui's style (ThemeStyle.hpp).

#include "EditorTheme.hpp"

#include "Theme/ThemeStyle.hpp"

#include <yyjson.h>

#include <array>
#include <charconv>
#include <cstdio>
#include <format>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <vector>

namespace Runic::EditorUI {

namespace {

// Each token: its key in the file and the ImGui colors it sets.
struct TokenInfo {
    std::string_view key;
    std::initializer_list<ImGuiCol> colors;
};

// The dock space's host window takes WindowBackground in the shell; ImGui has no color of its own for it.
const std::array<TokenInfo, kThemeColorCount> kTokens = {{
    {"text", {ImGuiCol_Text}},
    {"text_disabled", {ImGuiCol_TextDisabled}},
    {"window_background", {}},
    {"panel_background", {ImGuiCol_WindowBg, ImGuiCol_ChildBg}},
    {"popup_background", {ImGuiCol_PopupBg}},
    {"border", {ImGuiCol_Border}},
    {"frame_background", {ImGuiCol_FrameBg}},
    {"frame_hovered", {ImGuiCol_FrameBgHovered}},
    {"frame_active", {ImGuiCol_FrameBgActive}},
    {"title_bar", {ImGuiCol_TitleBg, ImGuiCol_TitleBgCollapsed}},
    {"title_bar_active", {ImGuiCol_TitleBgActive}},
    {"menu_bar", {ImGuiCol_MenuBarBg}},
    {"button", {ImGuiCol_Button}},
    {"button_hovered", {ImGuiCol_ButtonHovered}},
    {"button_active", {ImGuiCol_ButtonActive}},
    {"header", {ImGuiCol_Header}},
    {"header_hovered", {ImGuiCol_HeaderHovered}},
    {"header_active", {ImGuiCol_HeaderActive}},
    {"tab", {ImGuiCol_Tab}},
    {"tab_hovered", {ImGuiCol_TabHovered}},
    {"tab_selected", {ImGuiCol_TabSelected}},
    {"tab_dimmed", {ImGuiCol_TabDimmed}},
    {"tab_dimmed_selected", {ImGuiCol_TabDimmedSelected}},
    {"separator", {ImGuiCol_Separator}},
    {"scrollbar_background", {ImGuiCol_ScrollbarBg}},
    {"scrollbar_grab", {ImGuiCol_ScrollbarGrab}},
    {"check_mark", {ImGuiCol_CheckMark}},
    {"slider_grab", {ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive}},
    {"text_selection", {ImGuiCol_TextSelectedBg}},
    {"docking_preview", {ImGuiCol_DockingPreview}},
    {"docking_empty", {ImGuiCol_DockingEmptyBg}},
    {"accent", {ImGuiCol_NavCursor}},
}};

constexpr std::size_t kRgbDigits = 6;
constexpr std::size_t kRgbaDigits = 8;
constexpr std::size_t kHexDigitsPerChannel = 2;
constexpr int kHexBase = 16;
constexpr float kChannelMax = 255.0f;
constexpr float kOpaque = 1.0f;
constexpr char kHexMark = '#';
constexpr std::size_t kPairLength = 2;

// Where a token's value is read from: the ImGui color it is named after.
ImGuiCol SourceColor(std::size_t token) {
    const TokenInfo &info = kTokens[token];
    return info.colors.size() > 0 ? *info.colors.begin() : ImGuiCol_WindowBg;
}

Theme FromStyle(std::string_view name, const ImGuiStyle &style) {
    Theme theme;
    theme.name = std::string(name);
    theme.base = std::string(name);
    for (std::size_t i = 0; i < kThemeColorCount; ++i) {
        const ImVec4 &c = style.Colors[SourceColor(i)];
        theme.colors[i] = Math::Vec4(c.x, c.y, c.z, c.w);
    }
    theme.windowRounding = style.WindowRounding;
    theme.frameRounding = style.FrameRounding;
    theme.tabRounding = style.TabRounding;
    theme.popupRounding = style.PopupRounding;
    theme.scrollbarRounding = style.ScrollbarRounding;
    theme.grabRounding = style.GrabRounding;
    theme.windowPadding = Math::Vec2(style.WindowPadding.x, style.WindowPadding.y);
    theme.framePadding = Math::Vec2(style.FramePadding.x, style.FramePadding.y);
    theme.itemSpacing = Math::Vec2(style.ItemSpacing.x, style.ItemSpacing.y);
    theme.indentSpacing = style.IndentSpacing;
    theme.scrollbarSize = style.ScrollbarSize;
    theme.windowBorder = style.WindowBorderSize;
    theme.frameBorder = style.FrameBorderSize;
    theme.popupBorder = style.PopupBorderSize;
    theme.tabBorder = style.TabBorderSize;
    return theme;
}

// ---- reading a theme file ----------------------------------------------------------------------------------------

struct Reader {
    Theme theme;
    std::string error;

    bool Fail(std::string message) {
        if (error.empty()) {
            error = std::move(message);
        }
        return false;
    }

    bool Number(yyjson_val *value, std::string_view path, float &out) {
        if (!yyjson_is_num(value)) {
            return Fail(std::format("{}: not a number", path));
        }
        const double number = yyjson_get_num(value);
        if (number < 0.0) {
            return Fail(std::format("{}: below zero", path));
        }
        out = static_cast<float>(number);
        return true;
    }

    bool Pair(yyjson_val *value, std::string_view path, Math::Vec2 &out) {
        if (!yyjson_is_arr(value) || yyjson_arr_size(value) != kPairLength ||
            !yyjson_is_num(yyjson_arr_get(value, 0)) || !yyjson_is_num(yyjson_arr_get(value, 1))) {
            return Fail(std::format("{}: not two numbers", path));
        }
        float x = 0.0f;
        float y = 0.0f;
        if (!Number(yyjson_arr_get(value, 0), path, x) || !Number(yyjson_arr_get(value, 1), path, y)) {
            return false;
        }
        out = Math::Vec2(x, y);
        return true;
    }

    bool Color(yyjson_val *value, std::string_view path, Math::Vec4 &out) {
        const char *text = yyjson_get_str(value);
        const std::string_view hex = text != nullptr ? std::string_view(text) : std::string_view();
        const auto bad = [&] {
            return Fail(text != nullptr ? std::format("{}: \"{}\" is not #RRGGBB or #RRGGBBAA", path, hex)
                                        : std::format("{}: not a string", path));
        };
        if (hex.empty() || hex.front() != kHexMark || (hex.size() - 1 != kRgbDigits && hex.size() - 1 != kRgbaDigits)) {
            return bad();
        }
        std::array<float, 4> channels{0.0f, 0.0f, 0.0f, kOpaque};
        for (std::size_t i = 0; i * kHexDigitsPerChannel < hex.size() - 1; ++i) {
            const char *first = hex.data() + 1 + i * kHexDigitsPerChannel;
            unsigned value8 = 0;
            const auto [end, code] = std::from_chars(first, first + kHexDigitsPerChannel, value8, kHexBase);
            if (code != std::errc() || end != first + kHexDigitsPerChannel) {
                return bad();
            }
            channels[i] = static_cast<float>(value8) / kChannelMax;
        }
        out = Math::Vec4(channels[0], channels[1], channels[2], channels[3]);
        return true;
    }

    // Visits an object's members; unknown keys fail.
    template <class Visit> bool Members(yyjson_val *object, std::string_view path, Visit visit) {
        if (!yyjson_is_obj(object)) {
            return Fail(std::format("{}: not an object", path));
        }
        yyjson_obj_iter it = yyjson_obj_iter_with(object);
        yyjson_val *key = nullptr;
        while ((key = yyjson_obj_iter_next(&it)) != nullptr) {
            const std::string_view name(yyjson_get_str(key), yyjson_get_len(key));
            if (!visit(name, yyjson_obj_iter_get_val(key))) {
                return false;
            }
        }
        return true;
    }

    bool Unknown(std::string_view path, std::string_view name) {
        return Fail(path.empty() ? std::format("{}: not a theme key", name)
                                 : std::format("{}.{}: not a theme key", path, name));
    }

    bool Section(std::string_view section, yyjson_val *value) {
        const std::string path(section);
        const auto at = [&](std::string_view name) { return std::format("{}.{}", section, name); };
        if (section == kThemeColorsKey) {
            return Members(value, path, [&](std::string_view name, yyjson_val *color) {
                for (std::size_t i = 0; i < kThemeColorCount; ++i) {
                    if (kTokens[i].key == name) {
                        return Color(color, at(name), theme.colors[i]);
                    }
                }
                return Fail(std::format("{}: not a color token", at(name)));
            });
        }
        if (section == kThemeRoundingKey) {
            return Members(value, path, [&](std::string_view name, yyjson_val *number) {
                float *target = name == "window"      ? &theme.windowRounding
                                : name == "frame"     ? &theme.frameRounding
                                : name == "tab"       ? &theme.tabRounding
                                : name == "popup"     ? &theme.popupRounding
                                : name == "scrollbar" ? &theme.scrollbarRounding
                                : name == "grab"      ? &theme.grabRounding
                                                      : nullptr;
                return target != nullptr ? Number(number, at(name), *target) : Unknown(path, name);
            });
        }
        if (section == kThemeSpacingKey) {
            return Members(value, path, [&](std::string_view name, yyjson_val *entry) {
                if (name == "window_padding") {
                    return Pair(entry, at(name), theme.windowPadding);
                }
                if (name == "frame_padding") {
                    return Pair(entry, at(name), theme.framePadding);
                }
                if (name == "item_spacing") {
                    return Pair(entry, at(name), theme.itemSpacing);
                }
                if (name == "indent") {
                    return Number(entry, at(name), theme.indentSpacing);
                }
                if (name == "scrollbar") {
                    return Number(entry, at(name), theme.scrollbarSize);
                }
                return Unknown(path, name);
            });
        }
        if (section == kThemeBordersKey) {
            return Members(value, path, [&](std::string_view name, yyjson_val *number) {
                float *target = name == "window"  ? &theme.windowBorder
                                : name == "frame" ? &theme.frameBorder
                                : name == "popup" ? &theme.popupBorder
                                : name == "tab"   ? &theme.tabBorder
                                                  : nullptr;
                return target != nullptr ? Number(number, at(name), *target) : Unknown(path, name);
            });
        }
        if (section == kThemeFontsKey) {
            return Members(value, path, [&](std::string_view name, yyjson_val *entry) {
                if (name == "text") {
                    if (!yyjson_is_str(entry)) {
                        return Fail(std::format("{}: not a string", at(name)));
                    }
                    theme.textFont = yyjson_get_str(entry);
                    return true;
                }
                if (name == "size") {
                    return Number(entry, at(name), theme.fontSizePx);
                }
                if (name == "icon_size") {
                    return Number(entry, at(name), theme.iconSizePx);
                }
                return Unknown(path, name);
            });
        }
        return Unknown({}, section);
    }
};

} // namespace

std::string_view ThemeColorKey(ThemeColor color) noexcept { return kTokens[static_cast<std::size_t>(color)].key; }

namespace {

// Bearded Theme Monokai Stone (MIT, github.com/BeardedBear/bearded-theme, src/variations/monokai.ts): the base
// #2A2D33, its darker shade, border and text shades as the theme's helper derives them, and the Monokai accents.
constexpr std::uint32_t kStoneBase = 0x2A2D33;        // panels, the editor's area
constexpr std::uint32_t kStoneBaseDark = 0x25282D;    // title bar, side bars, tabs behind
constexpr std::uint32_t kStoneBorder = 0x1C1E22;      // borders, separators, the dock space's empty floor
constexpr std::uint32_t kStoneInput = 0x212328;       // a field's background
constexpr std::uint32_t kStoneRaised = 0x363941;      // a hovered field, a button
constexpr std::uint32_t kStoneRaisedHover = 0x40444D; // a hovered button
constexpr std::uint32_t kStoneRaisedActive = 0x4A4F59;
constexpr std::uint32_t kStoneSelection = 0x3B4049; // a selected row
constexpr std::uint32_t kStoneSelectionHover = 0x444953;
constexpr std::uint32_t kStoneSelectionActive = 0x4E5460;
constexpr std::uint32_t kStoneText = 0xDEE0E4;
constexpr std::uint32_t kStoneTextDim = 0x7A808C;
constexpr std::uint32_t kStoneScrollGrab = 0x454A54;
constexpr std::uint32_t kMonokaiGreen = 0xA9DC76;
constexpr std::uint32_t kMonokaiYellow = 0xFFD866;
constexpr std::uint32_t kMonokaiRed = 0xFC6A67;
constexpr std::uint32_t kMonokaiBlue = 0x78DCE8;
constexpr std::uint32_t kMonokaiOrange = 0xFC9867;
constexpr std::uint32_t kMonokaiPurple = 0xAB9DF2;
constexpr float kStoneTextSelectionAlpha = 0.35f;
constexpr float kStoneDockPreviewAlpha = 0.45f;
constexpr int kRedShift = 16;
constexpr int kGreenShift = 8;
constexpr std::uint32_t kChannelMask = 0xFF;
// Stone's shapes: flat, slightly rounded fields, square panels, VS Code's spacing.
constexpr float kStoneFrameRounding = 3.0f;
constexpr float kStonePopupRounding = 4.0f;
constexpr float kStoneScrollbarRounding = 6.0f;
constexpr float kStoneGrabRounding = 3.0f;
constexpr float kStoneTabRounding = 0.0f;
constexpr float kStoneWindowRounding = 0.0f;
constexpr float kStoneWindowPaddingPx = 10.0f;
constexpr float kStoneFramePaddingXPx = 7.0f;
constexpr float kStoneFramePaddingYPx = 4.0f;
constexpr float kStoneItemSpacingXPx = 8.0f;
constexpr float kStoneItemSpacingYPx = 6.0f;
constexpr float kStoneScrollbarPx = 12.0f;
constexpr float kNoBorder = 0.0f;
constexpr float kThinBorder = 1.0f;

Math::Vec4 Rgb(std::uint32_t rgb, float alpha = kOpaque) {
    return Math::Vec4(static_cast<float>((rgb >> kRedShift) & kChannelMask) / kChannelMax,
                      static_cast<float>((rgb >> kGreenShift) & kChannelMask) / kChannelMax,
                      static_cast<float>(rgb & kChannelMask) / kChannelMax, alpha);
}

} // namespace

ThemeAccents MonokaiAccents() {
    return {Rgb(kMonokaiGreen), Rgb(kMonokaiYellow), Rgb(kMonokaiRed),
            Rgb(kMonokaiBlue),  Rgb(kMonokaiOrange), Rgb(kMonokaiPurple)};
}

Theme StoneTheme() {
    Theme theme = DarkTheme();
    theme.name = std::string(kThemeBaseStone);
    const auto set = [&theme](ThemeColor color, Math::Vec4 value) {
        theme.colors[static_cast<std::size_t>(color)] = value;
    };
    set(ThemeColor::Text, Rgb(kStoneText));
    set(ThemeColor::TextDisabled, Rgb(kStoneTextDim));
    set(ThemeColor::WindowBackground, Rgb(kStoneBaseDark));
    set(ThemeColor::PanelBackground, Rgb(kStoneBase));
    set(ThemeColor::PopupBackground, Rgb(kStoneBaseDark));
    set(ThemeColor::Border, Rgb(kStoneBorder));
    set(ThemeColor::FrameBackground, Rgb(kStoneInput));
    set(ThemeColor::FrameHovered, Rgb(kStoneRaised));
    set(ThemeColor::FrameActive, Rgb(kStoneRaisedHover));
    set(ThemeColor::TitleBar, Rgb(kStoneBaseDark));
    set(ThemeColor::TitleBarActive, Rgb(kStoneBaseDark));
    set(ThemeColor::MenuBar, Rgb(kStoneBaseDark));
    set(ThemeColor::Button, Rgb(kStoneRaised));
    set(ThemeColor::ButtonHovered, Rgb(kStoneRaisedHover));
    set(ThemeColor::ButtonActive, Rgb(kStoneRaisedActive));
    set(ThemeColor::Header, Rgb(kStoneSelection));
    set(ThemeColor::HeaderHovered, Rgb(kStoneSelectionHover));
    set(ThemeColor::HeaderActive, Rgb(kStoneSelectionActive));
    set(ThemeColor::Tab, Rgb(kStoneBaseDark));
    set(ThemeColor::TabHovered, Rgb(kStoneRaised));
    set(ThemeColor::TabSelected, Rgb(kStoneBase));
    set(ThemeColor::TabDimmed, Rgb(kStoneBaseDark));
    set(ThemeColor::TabDimmedSelected, Rgb(kStoneBase));
    set(ThemeColor::Separator, Rgb(kStoneBorder));
    set(ThemeColor::ScrollbarBackground, Rgb(kStoneBase));
    set(ThemeColor::ScrollbarGrab, Rgb(kStoneScrollGrab));
    set(ThemeColor::CheckMark, Rgb(kMonokaiGreen));
    set(ThemeColor::SliderGrab, Rgb(kMonokaiYellow));
    set(ThemeColor::TextSelection, Rgb(kMonokaiBlue, kStoneTextSelectionAlpha));
    set(ThemeColor::DockingPreview, Rgb(kMonokaiBlue, kStoneDockPreviewAlpha));
    set(ThemeColor::DockingEmpty, Rgb(kStoneBorder));
    set(ThemeColor::Accent, Rgb(kMonokaiBlue));
    theme.windowRounding = kStoneWindowRounding;
    theme.frameRounding = kStoneFrameRounding;
    theme.tabRounding = kStoneTabRounding;
    theme.popupRounding = kStonePopupRounding;
    theme.scrollbarRounding = kStoneScrollbarRounding;
    theme.grabRounding = kStoneGrabRounding;
    theme.windowPadding = Math::Vec2(kStoneWindowPaddingPx, kStoneWindowPaddingPx);
    theme.framePadding = Math::Vec2(kStoneFramePaddingXPx, kStoneFramePaddingYPx);
    theme.itemSpacing = Math::Vec2(kStoneItemSpacingXPx, kStoneItemSpacingYPx);
    theme.scrollbarSize = kStoneScrollbarPx;
    theme.windowBorder = kThinBorder;
    theme.frameBorder = kNoBorder;
    theme.popupBorder = kThinBorder;
    theme.tabBorder = kNoBorder;
    theme.fontSizePx = kStoneFontSizePx;
    theme.iconSizePx = kStoneFontSizePx;
    return theme;
}

Theme DarkTheme() {
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    return FromStyle(kThemeBaseDark, style);
}

Theme LightTheme() {
    ImGuiStyle style;
    ImGui::StyleColorsLight(&style);
    return FromStyle(kThemeBaseLight, style);
}

Core::Result<Theme> ParseTheme(std::string_view json) {
    yyjson_read_err error{};
    yyjson_doc *document =
        yyjson_read_opts(const_cast<char *>(json.data()), json.size(), YYJSON_READ_NOFLAG, nullptr, &error);
    if (document == nullptr) {
        return Core::Fail(std::format("the theme is not JSON: {} at byte {}", error.msg, error.pos));
    }
    yyjson_val *root = yyjson_doc_get_root(document);
    Reader reader;
    reader.theme = DarkTheme();
    if (!yyjson_is_obj(root)) {
        yyjson_doc_free(document);
        return Core::Fail("the theme is not a JSON object");
    }
    // The base first: the tokens the file lists are laid over it.
    if (yyjson_val *base = yyjson_obj_getn(root, kThemeBaseKey.data(), kThemeBaseKey.size())) {
        const char *name = yyjson_get_str(base);
        const std::string text = name != nullptr ? name : ""; // a copy: the document is freed below
        if (text == kThemeBaseLight) {
            reader.theme = LightTheme();
        } else if (text == kThemeBaseStone) {
            reader.theme = StoneTheme();
        } else if (text != kThemeBaseDark) {
            yyjson_doc_free(document);
            return Core::Fail(std::format("{}: \"{}\" is not stone, dark or light", kThemeBaseKey, text));
        }
    }
    reader.Members(root, {}, [&](std::string_view key, yyjson_val *value) {
        if (key == kThemeBaseKey) {
            return true;
        }
        if (key == kThemeNameKey) {
            if (!yyjson_is_str(value)) {
                return reader.Fail(std::format("{}: not a string", key));
            }
            reader.theme.name = yyjson_get_str(value);
            return true;
        }
        return reader.Section(key, value);
    });
    yyjson_doc_free(document);
    if (!reader.error.empty()) {
        return Core::Fail(std::move(reader.error));
    }
    return std::move(reader.theme);
}

Core::Result<Theme> LoadTheme(const std::filesystem::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return Core::Fail(std::format("{}: the theme file cannot be read", file.string()));
    }
    std::stringstream text;
    text << in.rdbuf();
    Core::Result<Theme> theme = ParseTheme(text.str());
    if (!theme) {
        return Core::Fail(std::format("{}: {}", file.string(), theme.GetError().message));
    }
    return theme;
}

namespace Detail {

ImVec4 ToImGui(const Math::Vec4 &color) { return {color.x, color.y, color.z, color.w}; }

void ApplyTheme(const Theme &theme, ImGuiStyle &style) {
    if (theme.base == kThemeBaseLight) {
        ImGui::StyleColorsLight(&style);
    } else {
        ImGui::StyleColorsDark(&style);
    }
    for (std::size_t i = 0; i < kThemeColorCount; ++i) {
        for (const ImGuiCol color : kTokens[i].colors) {
            style.Colors[color] = ToImGui(theme.colors[i]);
        }
    }
    style.WindowRounding = theme.windowRounding;
    style.FrameRounding = theme.frameRounding;
    style.TabRounding = theme.tabRounding;
    style.PopupRounding = theme.popupRounding;
    style.ScrollbarRounding = theme.scrollbarRounding;
    style.GrabRounding = theme.grabRounding;
    style.ChildRounding = theme.windowRounding;
    style.WindowPadding = ImVec2(theme.windowPadding.x, theme.windowPadding.y);
    style.FramePadding = ImVec2(theme.framePadding.x, theme.framePadding.y);
    style.ItemSpacing = ImVec2(theme.itemSpacing.x, theme.itemSpacing.y);
    style.IndentSpacing = theme.indentSpacing;
    style.ScrollbarSize = theme.scrollbarSize;
    style.WindowBorderSize = theme.windowBorder;
    style.ChildBorderSize = theme.windowBorder;
    style.FrameBorderSize = theme.frameBorder;
    style.PopupBorderSize = theme.popupBorder;
    style.TabBorderSize = theme.tabBorder;
    style.FontSizeBase = theme.fontSizePx;
}

} // namespace Detail

} // namespace Runic::EditorUI
