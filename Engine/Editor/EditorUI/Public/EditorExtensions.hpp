#pragma once

// Editor extensions (EDT-1, for GAME-1): code linked into the RunicEditor adds its own panels and menu items through
// the panel API. A game's Editor module registers itself once, at static initialization; the RunicEditor runs every
// registered extension when its shell is made. This is how a game's Editor module reaches the editor while it is
// linked into the RunicEditor built in the game's tree (owner, 17 December 2026); GMOD-1 (slice 29) replaces it with
// game modules the editor loads and reloads.
//
//   RUNIC_EDITOR_EXTENSION(kRunicGameEditor, "RunicGame", AddRunicGamePanels)
//
// A static library's registration survives linking only when the library is linked whole
// ($<LINK_LIBRARY:WHOLE_ARCHIVE,...>), since nothing else names its object file.

#include <span>
#include <string_view>

namespace Runic::EditorUI {

class EditorUILayer;

struct EditorExtension {
    std::string_view name;                       // for the log: "RunicGame"
    void (*add)(EditorUILayer &shell) = nullptr; // adds panels (shell.Panels()) and menu items
};

// Registers an extension; true, so a static can hold the result. Called before main, from any static initializer.
bool RegisterEditorExtension(EditorExtension extension);
// Every registered extension, in registration order.
std::span<const EditorExtension> EditorExtensions();
// Runs every registered extension on the shell, before it attaches. Returns how many ran.
std::size_t AddEditorExtensions(EditorUILayer &shell);

} // namespace Runic::EditorUI

#define RUNIC_EDITOR_EXTENSION(variable, name, add)                                                                    \
    [[maybe_unused]] static const bool variable = ::Runic::EditorUI::RegisterEditorExtension({name, add});
