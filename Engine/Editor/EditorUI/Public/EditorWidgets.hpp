#pragma once

// Text a user can select and copy (EDT-1, the owner's usability rules of 18 December 2026): what an editor shows as
// information (a log, a value, a path, an ID) is selected with the mouse and copied with Ctrl+C or the right-click
// menu, as in the editors on the market; labels of buttons, menus and tabs are not. A panel draws such text through
// these calls, inside its Draw, so every panel gets the same behavior. No ImGui type appears here.

#include <string_view>

namespace Runic::EditorUI {

// One line that reads as plain text and can be selected and copied. The id is unique in the panel.
void SelectableText(std::string_view id, std::string_view text);

// "label  value" on one line: the label as plain text, the value selectable.
void SelectableValue(std::string_view label, std::string_view value);

// Many lines (a log, a message) in a scrolling area that can be selected and copied across lines. heightPx 0 takes
// all the room left in the panel. With followEnd, the area keeps its end in view as lines are added.
void SelectableTextBlock(std::string_view id, std::string_view text, float heightPx, bool followEnd);

// Puts the text on the system's clipboard (the "Copy" buttons).
void CopyToClipboard(std::string_view text);

// Fits the next window to the window it is drawn in when its content would spill out: a panel or an overlay window
// that grows with its content never draws past the OS window's edges. Called before ImGui's Begin of that window.
void KeepNextWindowInside();

} // namespace Runic::EditorUI
