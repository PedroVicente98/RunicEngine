#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

#include "EditorPanel.hpp"
#include "PhysicsInspector.hpp"
#include "WorldSpace.hpp"

// The Physics Panel (EDT-3; RunicDocs › Tools › Physics: bodies, properties, what the server sees): the EditorUI panel
// that draws a PhysicsInspector. It shows the physics world's counts, the switches of the "see what the server sees"
// layer (on, over the visuals), a "Pick a body in the viewport" button, the bodies near the editor's camera and the
// selected body's properties. The viewport that owns the camera reads the switches each frame, draws the layer
// (PhysicsInspector::DrawServerView) and, while a pick is asked, turns its next click into a ray
// (PhysicsInspector::Pick).

namespace Runic::Inspector {

inline constexpr std::string_view kPhysicsPanelId = "engine:physics";
inline constexpr std::string_view kPhysicsPanelTitle = "Physics";
inline constexpr std::string_view kPhysicsPanelMenu = "Inspect/Physics";

// Where the bodies listed are centred: the editor camera's place in the world.
using ViewCenter = std::function<Core::WorldPosition()>;

class PhysicsPanel final : public EditorUI::Panel {
  public:
    // inspector outlives the panel.
    PhysicsPanel(PhysicsInspector &inspector, ViewCenter center);

    const EditorUI::PanelSpec &Spec() const override { return m_Spec; }
    void Draw() override;

    // "See what the server sees": the layer is drawn while on (on at the start).
    bool ServerViewOn() const noexcept { return m_ServerViewOn; }
    void SetServerViewOn(bool on) noexcept { m_ServerViewOn = on; }
    const ServerViewSettings &ServerView() const noexcept { return m_ServerView; }
    ServerViewSettings &ServerView() noexcept { return m_ServerView; }

    // "Pick a body in the viewport": true from the button until the viewport's next click (FinishPick).
    bool IsPicking() const noexcept { return m_Picking; }
    void StartPick() noexcept { m_Picking = true; }
    // The viewport's click picked body (none: it met nothing): it becomes the selection, and the pick ends.
    void FinishPick(Physics::BodyHandle body) noexcept;

    // What the last Draw listed.
    std::size_t ListedBodies() const noexcept { return m_Listed; }

  private:
    PhysicsInspector &m_Inspector;
    ViewCenter m_Center;
    EditorUI::PanelSpec m_Spec;
    ServerViewSettings m_ServerView;
    bool m_ServerViewOn = true;
    bool m_Picking = false;
    std::size_t m_Listed = 0;
};

} // namespace Runic::Inspector
