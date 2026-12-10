// SDL3 events into AppEvents (EventTranslation.hpp).

#include "EventTranslation.hpp"

#include <optional>
#include <string_view>

namespace Runic::Window::Detail {

namespace {

using namespace Runic::Application;

// SDL's axis range: sticks from -32768 to 32767, triggers from 0 to 32767.
constexpr float kAxisScale = 32767.0f;
constexpr float kAxisMinimum = -1.0f;
// The window ID of input a window system reports without a window.
constexpr SDL_WindowID kNoWindowId = 0;

bool IsOwnWindow(SDL_WindowID eventWindow, SDL_WindowID window) {
    // Input without a window (a window system that reports none) belongs to the only window.
    return eventWindow == kNoWindowId || eventWindow == window;
}

std::optional<MouseButton> TranslateMouseButton(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return MouseButton::Left;
    case SDL_BUTTON_RIGHT:
        return MouseButton::Right;
    case SDL_BUTTON_MIDDLE:
        return MouseButton::Middle;
    case SDL_BUTTON_X1:
        return MouseButton::Back;
    case SDL_BUTTON_X2:
        return MouseButton::Forward;
    default:
        return std::nullopt;
    }
}

// Committed text longer than one event's buffer becomes several events, split between characters.
void PostText(const char *text, EventSink &sink) {
    std::string_view rest = text != nullptr ? std::string_view(text) : std::string_view();
    while (!rest.empty()) {
        TextInputEvent event;
        const std::size_t used = CopyTextPrefix(rest, event.text);
        if (used == 0) {
            return;
        }
        sink.Post(AppEvent{event});
        rest.remove_prefix(used);
    }
}

} // namespace

std::uint32_t TranslateModifiers(SDL_Keymod modifiers) {
    std::uint32_t result = kNoModifiers;
    if ((modifiers & SDL_KMOD_SHIFT) != 0) {
        result |= kModifierShift;
    }
    if ((modifiers & SDL_KMOD_CTRL) != 0) {
        result |= kModifierControl;
    }
    if ((modifiers & SDL_KMOD_ALT) != 0) {
        result |= kModifierAlt;
    }
    if ((modifiers & SDL_KMOD_GUI) != 0) {
        result |= kModifierMeta;
    }
    return result;
}

GamepadKind TranslateGamepadKind(SDL_GamepadType type) {
    switch (type) {
    case SDL_GAMEPAD_TYPE_STANDARD:
        return GamepadKind::Standard;
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE:
        return GamepadKind::Xbox;
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return GamepadKind::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return GamepadKind::NintendoSwitch;
    default:
        return GamepadKind::Unknown;
    }
}

bool TranslateEvent(const SDL_Event &event, SDL_WindowID window, EventSink &sink) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        if (!IsOwnWindow(event.key.windowID, window)) {
            return false;
        }
        KeyEvent key;
        key.key = event.key.key;
        key.scancode = static_cast<std::uint32_t>(event.key.scancode);
        key.modifiers = TranslateModifiers(event.key.mod);
        key.pressed = event.key.down;
        key.repeat = event.key.repeat;
        sink.Post(AppEvent{key});
        return true;
    }
    case SDL_EVENT_TEXT_INPUT:
        if (!IsOwnWindow(event.text.windowID, window)) {
            return false;
        }
        PostText(event.text.text, sink);
        return true;
    case SDL_EVENT_TEXT_EDITING: {
        if (!IsOwnWindow(event.edit.windowID, window)) {
            return false;
        }
        // A composition longer than one event is cut between characters: the UI shows its start.
        TextEditingEvent editing;
        if (event.edit.text != nullptr) {
            CopyTextPrefix(event.edit.text, editing.text);
        }
        editing.cursor = event.edit.start;
        editing.selectionLength = event.edit.length;
        sink.Post(AppEvent{editing});
        return true;
    }
    case SDL_EVENT_MOUSE_MOTION:
        if (!IsOwnWindow(event.motion.windowID, window)) {
            return false;
        }
        sink.Post(AppEvent{MouseMoveEvent{event.motion.x, event.motion.y, event.motion.xrel, event.motion.yrel}});
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (!IsOwnWindow(event.button.windowID, window)) {
            return false;
        }
        const std::optional<MouseButton> button = TranslateMouseButton(event.button.button);
        if (!button) {
            return false;
        }
        MouseButtonEvent mouse;
        mouse.button = *button;
        mouse.pressed = event.button.down;
        mouse.x = event.button.x;
        mouse.y = event.button.y;
        mouse.modifiers = TranslateModifiers(SDL_GetModState());
        sink.Post(AppEvent{mouse});
        return true;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        if (!IsOwnWindow(event.wheel.windowID, window)) {
            return false;
        }
        const bool flipped = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED;
        const float sign = flipped ? -1.0f : 1.0f;
        sink.Post(AppEvent{MouseWheelEvent{event.wheel.x * sign, event.wheel.y * sign, event.wheel.mouse_x,
                                           event.wheel.mouse_y}});
        return true;
    }
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        if (event.window.windowID != window) {
            return false;
        }
        sink.Post(AppEvent{WindowResizeEvent{static_cast<std::uint32_t>(event.window.data1),
                                             static_cast<std::uint32_t>(event.window.data2)}});
        return true;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (event.window.windowID != window) {
            return false;
        }
        sink.Post(AppEvent{WindowFocusEvent{event.type == SDL_EVENT_WINDOW_FOCUS_GAINED}});
        return true;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        if (event.window.windowID != window) {
            return false;
        }
        sink.Post(AppEvent{QuitRequestEvent{}});
        return true;
    case SDL_EVENT_QUIT:
        sink.Post(AppEvent{QuitRequestEvent{}});
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        GamepadButtonEvent button;
        button.device = event.gbutton.which;
        button.button = event.gbutton.button;
        button.pressed = event.gbutton.down;
        sink.Post(AppEvent{button});
        return true;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        GamepadAxisEvent axis;
        axis.device = event.gaxis.which;
        axis.axis = event.gaxis.axis;
        const float value = static_cast<float>(event.gaxis.value) / kAxisScale;
        axis.value = value < kAxisMinimum ? kAxisMinimum : value;
        sink.Post(AppEvent{axis});
        return true;
    }
    default:
        return false;
    }
}

} // namespace Runic::Window::Detail
