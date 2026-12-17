#pragma once

// AppEvents into ImGui's input queue (DEV-1), as ImGui's SDL3 platform backend feeds it, from the Engine's events
// instead of SDL's: keys by scancode (the USB HID usage, so the layout does not move them), modifiers, mouse, wheel,
// text and focus. Not derived: the key table is the USB HID usage table's.

#include "AppEvent.hpp"

struct ImGuiIO;

namespace Runic::DevOverlay::Detail {

// Feeds the event to io. Returns whether ImGui wants that kind of input this frame (the event then
// stops at the overlay).
bool FeedEvent(ImGuiIO &io, const Application::AppEvent &event);

} // namespace Runic::DevOverlay::Detail
