#pragma once

// The panel API (EDT-1; RunicDocs › The editor: Shell and styling): a panel declares its ID, title, icon and menu
// entry, and draws its contents; the shell lays it out in the dock space, lists it in the Window menu, saves where it
// is docked and applies the theme around it. A panel draws with ImGui inside its Draw (the editor's modules link it);
// it never begins its own window and never styles itself.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Result.hpp"

namespace Runic::EditorUI {

// Where the default layout docks a panel (a user's saved layout wins).
enum class DockSlot : std::uint8_t { Center, Left, Right, Bottom };

struct PanelSpec {
    std::string id;    // "namespace:name": the Engine's panels are engine:, a game's game:
    std::string title; // what its tab shows
    char32_t icon = 0; // a codepoint of the icon font (EditorIcons.hpp); 0: none
    std::string menu;  // where the Window menu lists it, "Scene/Outliner"; empty: under its title
    bool openAtStart = true;
    DockSlot slot = DockSlot::Center;
};

class Panel {
  public:
    virtual ~Panel() = default;
    virtual const PanelSpec &Spec() const = 0;
    // Draws the contents, between the shell's ImGui::Begin and End of the panel's window.
    virtual void Draw() = 0;
    // Frees what the panel made with the shell's device (a scene, a render target), before the shell frees the device
    // when it detaches. The panel may draw again only after the shell attaches again.
    virtual void ReleaseDeviceResources() {}
};

// The panels of an editor, in the order they were added. The window title of a panel is its icon, its title and its
// ID after ImGui's "###", so a layout finds it again whatever its title shows.
class PanelRegistry {
  public:
    // Fails for an ID that is not "namespace:name" or is taken.
    Core::Result<void> Add(std::unique_ptr<Panel> panel);
    template <class T, class... Args> Core::Result<void> Emplace(Args &&...args) {
        return Add(std::make_unique<T>(std::forward<Args>(args)...));
    }
    std::size_t Count() const noexcept;
    Panel *Find(std::string_view id) const noexcept;
    Panel &At(std::size_t index) const noexcept;
    bool IsOpen(std::string_view id) const noexcept;
    void SetOpen(std::string_view id, bool open) noexcept;
    // The ImGui window name the shell gives the panel: "<icon> <title>###<id>".
    static std::string WindowName(const PanelSpec &spec);

  private:
    struct Entry {
        std::unique_ptr<Panel> panel;
        bool open = true;
    };
    std::vector<Entry> m_Panels;
};

} // namespace Runic::EditorUI
