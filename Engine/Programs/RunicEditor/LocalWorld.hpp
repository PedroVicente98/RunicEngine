#pragma once

// The RunicEditor's local world (EDT-2): a simulation in the editor process, with a few entities to inspect, and the
// first docks over it: the Outliner (its entities) and the Inspector (the selected entity's components, as the ECS
// describes them for tools). Field-by-field editing comes with component field descriptions (ECS-3) and the
// Inspector module.

#include "EditorPanel.hpp"
#include "Entity.hpp"
#include "EntityWorld.hpp"
#include "SimulationLayer.hpp"

#include <cstdint>
#include <memory>

namespace RunicEditor {

// Makes the simulation layer with the local world's entities and the system that turns the spinners.
std::unique_ptr<Runic::Simulation::SimulationLayer> MakeLocalWorld();

class OutlinerPanel final : public Runic::EditorUI::Panel {
  public:
    explicit OutlinerPanel(const Runic::ECS::EntityWorld &world);
    const Runic::EditorUI::PanelSpec &Spec() const override { return m_Spec; }
    void Draw() override;
    std::uint32_t EntitiesListed() const noexcept { return m_Listed; }
    // The entity selected in the list, which the Inspector shows.
    Runic::ECS::Entity Selected() const noexcept { return m_Selected; }

  private:
    const Runic::ECS::EntityWorld &m_World;
    Runic::EditorUI::PanelSpec m_Spec;
    Runic::ECS::Entity m_Selected;
    std::uint32_t m_Listed = 0;
};

class InspectorPanel final : public Runic::EditorUI::Panel {
  public:
    InspectorPanel(const Runic::ECS::EntityWorld &world, const OutlinerPanel &outliner);
    const Runic::EditorUI::PanelSpec &Spec() const override { return m_Spec; }
    void Draw() override;

  private:
    const Runic::ECS::EntityWorld &m_World;
    const OutlinerPanel &m_Outliner;
    Runic::EditorUI::PanelSpec m_Spec;
};

} // namespace RunicEditor
