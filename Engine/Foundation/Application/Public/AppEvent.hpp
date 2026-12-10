#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>

// Application events (RunicDocs › Repositories, build targets and processes › Three event
// families): the input, text and window events the window layer (Runic::Window, on SDL3) posts at
// the start of each frame, and a quit request. They are plain values, text included (stored
// inline), so posting and dispatching one never allocates.

namespace Runic::Application {

// Modifier keys held during an input event, as bits of KeyEvent::modifiers and
// MouseButtonEvent::modifiers.
inline constexpr std::uint32_t kNoModifiers = 0;
inline constexpr std::uint32_t kModifierShift = 1u << 0;
inline constexpr std::uint32_t kModifierControl = 1u << 1;
inline constexpr std::uint32_t kModifierAlt = 1u << 2;
inline constexpr std::uint32_t kModifierMeta = 1u << 3;

// The key code and scancode of no key (SDL's SDLK_UNKNOWN and SDL_SCANCODE_UNKNOWN).
inline constexpr std::uint32_t kNoKey = 0;
inline constexpr std::uint32_t kNoScancode = 0;

// UTF-8 text stored inside an event. Text longer than kTextEventBytes arrives as several events,
// split between characters.
inline constexpr std::size_t kTextEventBytes = 64;

struct EventText {
    std::array<char, kTextEventBytes> bytes{};
    std::uint8_t size = 0;

    std::string_view View() const noexcept { return {bytes.data(), size}; }
};

// Each event type below names its kind in kName, for logs (AppEventName).

// A key press or release. scancode is the physical key (SDL's scancode: the USB usage, named after
// the US layout); key is what that key types in the current layout (SDL's keycode), for showing it.
struct KeyEvent {
    static constexpr const char *kName = "Key";
    std::uint32_t key = kNoKey;
    std::uint32_t modifiers = kNoModifiers;
    bool pressed = false;
    bool repeat = false;
    std::uint32_t scancode = kNoScancode;
};

enum class MouseButton : std::uint8_t { Left, Right, Middle, Back, Forward };

// A mouse button went down or up at a position in window pixels.
struct MouseButtonEvent {
    static constexpr const char *kName = "MouseButton";
    MouseButton button = MouseButton::Left;
    bool pressed = false;
    float x = 0.0f;
    float y = 0.0f;
    std::uint32_t modifiers = kNoModifiers;
};

struct MouseMoveEvent {
    static constexpr const char *kName = "MouseMove";
    float x = 0.0f;
    float y = 0.0f;
    float deltaX = 0.0f;
    float deltaY = 0.0f;
};

// A wheel or trackpad scroll; a positive deltaY scrolls up.
struct MouseWheelEvent {
    static constexpr const char *kName = "MouseWheel";
    float deltaX = 0.0f;
    float deltaY = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
};

// The window's drawable size in pixels (what a swapchain is created with).
struct WindowResizeEvent {
    static constexpr const char *kName = "WindowResize";
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct WindowFocusEvent {
    static constexpr const char *kName = "WindowFocus";
    bool focused = false;
};

// The window was asked to close. When no layer handles it, the host stops with kCleanExit.
// Text committed while text input is on: typed characters, or what an input method committed.
struct TextInputEvent {
    static constexpr const char *kName = "TextInput";
    EventText text;
};

// An input method's composition while text input is on (Chinese: the pinyin being composed): the
// text not committed yet, and the selected range inside it in characters. An empty text ends the
// composition.
struct TextEditingEvent {
    static constexpr const char *kName = "TextEditing";
    EventText text;
    std::int32_t cursor = 0;
    std::int32_t selectionLength = 0;
};

// Gamepads: the device is the window system's instance ID, stable while the pad stays connected.
enum class GamepadKind : std::uint8_t { Unknown, Standard, Xbox, PlayStation, NintendoSwitch };

struct GamepadDeviceEvent {
    static constexpr const char *kName = "GamepadDevice";
    std::uint32_t device = 0;
    bool connected = false;
    GamepadKind kind = GamepadKind::Unknown;
};

struct GamepadButtonEvent {
    static constexpr const char *kName = "GamepadButton";
    std::uint32_t device = 0;
    std::uint8_t button = 0; // SDL's gamepad button (the positions of an Xbox pad)
    bool pressed = false;
};

struct GamepadAxisEvent {
    static constexpr const char *kName = "GamepadAxis";
    std::uint32_t device = 0;
    std::uint8_t axis = 0; // SDL's gamepad axis
    float value = 0.0f;    // -1 to 1 for the sticks, 0 to 1 for the triggers
};

struct QuitRequestEvent {
    static constexpr const char *kName = "QuitRequest";
};

using AppEventData =
    std::variant<KeyEvent, MouseButtonEvent, MouseMoveEvent, MouseWheelEvent, WindowResizeEvent, WindowFocusEvent,
                 TextInputEvent, TextEditingEvent, GamepadDeviceEvent, GamepadButtonEvent, GamepadAxisEvent,
                 QuitRequestEvent>;

// One event, dispatched top-down until a layer marks it handled.
struct AppEvent {
    AppEventData data;
    bool handled = false;

    template <class T> bool Is() const noexcept { return std::holds_alternative<T>(data); }
    template <class T> const T *As() const noexcept { return std::get_if<T>(&data); }
};

// The event's kind, for logs: the kName of the type it holds ("Key", "MouseButton", ...).
const char *AppEventName(const AppEvent &event) noexcept;

// Copies into out the longest start of text that fits in kTextEventBytes and ends between two UTF-8
// characters; returns the bytes copied, so a caller loops until the text is used up.
std::size_t CopyTextPrefix(std::string_view text, EventText &out) noexcept;

} // namespace Runic::Application
