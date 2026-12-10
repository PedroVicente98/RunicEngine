#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>

#include "Window.hpp"

// SDL3 events into AppEvents (WIN-1). Private to Runic::Window; the tests include it to feed it
// SDL events directly.

namespace Runic::Window::Detail {

// Posts the AppEvents one SDL event becomes, if any: input, text, gamepad buttons and axes, and the
// window events of `window` (events of other windows are ignored). Gamepads connecting and
// disconnecting are the window's own business (it opens them), so they are not translated here.
// Returns whether the event was translated.
bool TranslateEvent(const SDL_Event &event, SDL_WindowID window, EventSink &sink);

std::uint32_t TranslateModifiers(SDL_Keymod modifiers);
Application::GamepadKind TranslateGamepadKind(SDL_GamepadType type);

} // namespace Runic::Window::Detail
