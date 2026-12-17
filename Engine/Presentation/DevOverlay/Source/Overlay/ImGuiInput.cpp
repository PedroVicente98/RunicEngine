// See ImGuiInput.hpp.

#include "Overlay/ImGuiInput.hpp"

#include <imgui.h>

#include <array>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace Runic::DevOverlay::Detail {

namespace {

using namespace Runic::Application;

// The USB HID usages (keyboard page) of the keys ImGui knows: ranges, then single keys.
constexpr std::uint32_t kUsageA = 4; // A to Z: 4 to 29
constexpr std::uint32_t kUsageZ = 29;
constexpr std::uint32_t kUsage1 = 30; // 1 to 9: 30 to 38, then 0
constexpr std::uint32_t kUsage9 = 38;
constexpr std::uint32_t kUsage0 = 39;
constexpr std::uint32_t kUsageF1 = 58; // F1 to F12: 58 to 69
constexpr std::uint32_t kUsageF12 = 69;
constexpr std::uint32_t kUsageKeypad1 = 89; // keypad 1 to 9: 89 to 97, then 0
constexpr std::uint32_t kUsageKeypad9 = 97;
constexpr std::uint32_t kUsageKeypad0 = 98;
constexpr std::uint32_t kUsageEnter = 40;
constexpr std::uint32_t kUsageEscape = 41;
constexpr std::uint32_t kUsageBackspace = 42;
constexpr std::uint32_t kUsageTab = 43;
constexpr std::uint32_t kUsageSpace = 44;
constexpr std::uint32_t kUsageMinus = 45;
constexpr std::uint32_t kUsageEqual = 46;
constexpr std::uint32_t kUsageLeftBracket = 47;
constexpr std::uint32_t kUsageRightBracket = 48;
constexpr std::uint32_t kUsageBackslash = 49;
constexpr std::uint32_t kUsageSemicolon = 51;
constexpr std::uint32_t kUsageApostrophe = 52;
constexpr std::uint32_t kUsageGrave = 53;
constexpr std::uint32_t kUsageComma = 54;
constexpr std::uint32_t kUsagePeriod = 55;
constexpr std::uint32_t kUsageSlash = 56;
constexpr std::uint32_t kUsageCapsLock = 57;
constexpr std::uint32_t kUsagePrintScreen = 70;
constexpr std::uint32_t kUsageScrollLock = 71;
constexpr std::uint32_t kUsagePause = 72;
constexpr std::uint32_t kUsageInsert = 73;
constexpr std::uint32_t kUsageHome = 74;
constexpr std::uint32_t kUsagePageUp = 75;
constexpr std::uint32_t kUsageDelete = 76;
constexpr std::uint32_t kUsageEnd = 77;
constexpr std::uint32_t kUsagePageDown = 78;
constexpr std::uint32_t kUsageRight = 79;
constexpr std::uint32_t kUsageLeft = 80;
constexpr std::uint32_t kUsageDown = 81;
constexpr std::uint32_t kUsageUp = 82;
constexpr std::uint32_t kUsageNumLock = 83;
constexpr std::uint32_t kUsageKeypadDivide = 84;
constexpr std::uint32_t kUsageKeypadMultiply = 85;
constexpr std::uint32_t kUsageKeypadMinus = 86;
constexpr std::uint32_t kUsageKeypadPlus = 87;
constexpr std::uint32_t kUsageKeypadEnter = 88;
constexpr std::uint32_t kUsageKeypadPeriod = 99;
constexpr std::uint32_t kUsageMenu = 101;
constexpr std::uint32_t kUsageLeftControl = 224;
constexpr std::uint32_t kUsageLeftShift = 225;
constexpr std::uint32_t kUsageLeftAlt = 226;
constexpr std::uint32_t kUsageLeftGui = 227;
constexpr std::uint32_t kUsageRightControl = 228;
constexpr std::uint32_t kUsageRightShift = 229;
constexpr std::uint32_t kUsageRightAlt = 230;
constexpr std::uint32_t kUsageRightGui = 231;

constexpr std::array<std::pair<std::uint32_t, ImGuiKey>, 48> kSingleKeys = {{
    {kUsage0, ImGuiKey_0},
    {kUsageKeypad0, ImGuiKey_Keypad0},
    {kUsageEnter, ImGuiKey_Enter},
    {kUsageEscape, ImGuiKey_Escape},
    {kUsageBackspace, ImGuiKey_Backspace},
    {kUsageTab, ImGuiKey_Tab},
    {kUsageSpace, ImGuiKey_Space},
    {kUsageMinus, ImGuiKey_Minus},
    {kUsageEqual, ImGuiKey_Equal},
    {kUsageLeftBracket, ImGuiKey_LeftBracket},
    {kUsageRightBracket, ImGuiKey_RightBracket},
    {kUsageBackslash, ImGuiKey_Backslash},
    {kUsageSemicolon, ImGuiKey_Semicolon},
    {kUsageApostrophe, ImGuiKey_Apostrophe},
    {kUsageGrave, ImGuiKey_GraveAccent},
    {kUsageComma, ImGuiKey_Comma},
    {kUsagePeriod, ImGuiKey_Period},
    {kUsageSlash, ImGuiKey_Slash},
    {kUsageCapsLock, ImGuiKey_CapsLock},
    {kUsagePrintScreen, ImGuiKey_PrintScreen},
    {kUsageScrollLock, ImGuiKey_ScrollLock},
    {kUsagePause, ImGuiKey_Pause},
    {kUsageInsert, ImGuiKey_Insert},
    {kUsageHome, ImGuiKey_Home},
    {kUsagePageUp, ImGuiKey_PageUp},
    {kUsageDelete, ImGuiKey_Delete},
    {kUsageEnd, ImGuiKey_End},
    {kUsagePageDown, ImGuiKey_PageDown},
    {kUsageRight, ImGuiKey_RightArrow},
    {kUsageLeft, ImGuiKey_LeftArrow},
    {kUsageDown, ImGuiKey_DownArrow},
    {kUsageUp, ImGuiKey_UpArrow},
    {kUsageNumLock, ImGuiKey_NumLock},
    {kUsageKeypadDivide, ImGuiKey_KeypadDivide},
    {kUsageKeypadMultiply, ImGuiKey_KeypadMultiply},
    {kUsageKeypadMinus, ImGuiKey_KeypadSubtract},
    {kUsageKeypadPlus, ImGuiKey_KeypadAdd},
    {kUsageKeypadEnter, ImGuiKey_KeypadEnter},
    {kUsageKeypadPeriod, ImGuiKey_KeypadDecimal},
    {kUsageMenu, ImGuiKey_Menu},
    {kUsageLeftControl, ImGuiKey_LeftCtrl},
    {kUsageLeftShift, ImGuiKey_LeftShift},
    {kUsageLeftAlt, ImGuiKey_LeftAlt},
    {kUsageLeftGui, ImGuiKey_LeftSuper},
    {kUsageRightControl, ImGuiKey_RightCtrl},
    {kUsageRightShift, ImGuiKey_RightShift},
    {kUsageRightAlt, ImGuiKey_RightAlt},
    {kUsageRightGui, ImGuiKey_RightSuper},
}};

ImGuiKey KeyOf(std::uint32_t usage) {
    if (usage >= kUsageA && usage <= kUsageZ) {
        return ImGuiKey(ImGuiKey_A + int(usage - kUsageA));
    }
    if (usage >= kUsage1 && usage <= kUsage9) {
        return ImGuiKey(ImGuiKey_1 + int(usage - kUsage1));
    }
    if (usage >= kUsageF1 && usage <= kUsageF12) {
        return ImGuiKey(ImGuiKey_F1 + int(usage - kUsageF1));
    }
    if (usage >= kUsageKeypad1 && usage <= kUsageKeypad9) {
        return ImGuiKey(ImGuiKey_Keypad1 + int(usage - kUsageKeypad1));
    }
    for (const auto &[single, key] : kSingleKeys) {
        if (single == usage) {
            return key;
        }
    }
    return ImGuiKey_None;
}

int ButtonOf(MouseButton button) {
    // ImGui's mouse buttons: 0 left, 1 right, 2 middle, 3 and 4 the extra ones.
    return static_cast<int>(button);
}

void FeedModifiers(ImGuiIO &io, std::uint32_t modifiers) {
    io.AddKeyEvent(ImGuiMod_Ctrl, (modifiers & kModifierControl) != 0);
    io.AddKeyEvent(ImGuiMod_Shift, (modifiers & kModifierShift) != 0);
    io.AddKeyEvent(ImGuiMod_Alt, (modifiers & kModifierAlt) != 0);
    io.AddKeyEvent(ImGuiMod_Super, (modifiers & kModifierMeta) != 0);
}

} // namespace

bool FeedEvent(ImGuiIO &io, const AppEvent &event) {
    return std::visit(
        [&](const auto &e) -> bool {
            using E = std::decay_t<decltype(e)>;
            if constexpr (std::is_same_v<E, KeyEvent>) {
                FeedModifiers(io, e.modifiers);
                if (const ImGuiKey key = KeyOf(e.scancode); key != ImGuiKey_None) {
                    io.AddKeyEvent(key, e.pressed);
                }
                return io.WantCaptureKeyboard;
            } else if constexpr (std::is_same_v<E, TextInputEvent>) {
                const std::string text(e.text.View());
                io.AddInputCharactersUTF8(text.c_str());
                return io.WantTextInput;
            } else if constexpr (std::is_same_v<E, MouseMoveEvent>) {
                io.AddMousePosEvent(e.x, e.y);
                return io.WantCaptureMouse;
            } else if constexpr (std::is_same_v<E, MouseButtonEvent>) {
                FeedModifiers(io, e.modifiers);
                io.AddMousePosEvent(e.x, e.y);
                io.AddMouseButtonEvent(ButtonOf(e.button), e.pressed);
                return io.WantCaptureMouse;
            } else if constexpr (std::is_same_v<E, MouseWheelEvent>) {
                io.AddMouseWheelEvent(e.deltaX, e.deltaY);
                return io.WantCaptureMouse;
            } else if constexpr (std::is_same_v<E, WindowFocusEvent>) {
                io.AddFocusEvent(e.focused);
                return false;
            } else {
                return false;
            }
        },
        event.data);
}

} // namespace Runic::DevOverlay::Detail
