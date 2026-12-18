#pragma once

// The RunicEditor's local world (EDT-2, SCENE-1): a simulation in the editor process, opened from and saved to a
// .runicscene, and the first docks over it: the Outliner (its entities) and the Inspector (the selected entity's
// components, as the ECS describes them for tools). Field-by-field editing comes with component field descriptions
// (ECS-3) and the Inspector module.

#include "EditorPanel.hpp"
#include "Entity.hpp"
#include "EntityWorld.hpp"
#include "Layer.hpp"
#include "RenderData/RenderFrameExchange.hpp"
#include "Scene.hpp"
#include "SimulationLayer.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

namespace RunicEditor {

struct LocalWorldSpec {
    // The scene the world is opened from and saved to. When the file does not exist yet, the world starts with the
    // built-in entities and the first save writes it.
    std::optional<std::filesystem::path> scene;
    bool saveAtExit = false;
    // The world runs from the start; off, it waits for Play in the toolbar (the editor's default).
    bool play = false;
};

// Keeps the scene the world came from and saves the world back into it, and owns the frames the world's extraction
// publishes for the Viewport. It sits above the world's simulation layer and below the presentation and the shell, so
// it saves while the world still exists and its frames outlive their writer and reader.
class LocalWorldScene final : public Runic::Application::Layer {
  public:
    LocalWorldScene(Runic::ECS::EntityWorld &world, Runic::Scene::SceneDocument scene,
                    std::optional<std::filesystem::path> path, bool saveAtExit);
    // Writes the world into the scene file; fails when there is no file to write or it cannot be written.
    Runic::Core::Result<void> Save();
    // Where File › Save scene writes when no file was given: a project's world folder (EDT-2's project).
    void SetDefaultPath(std::filesystem::path path);
    void OnDetach() override;
    Runic::RenderData::RenderFrameExchange &Frames() noexcept { return m_Frames; }

  private:
    Runic::RenderData::RenderFrameExchange m_Frames;
    Runic::ECS::EntityWorld &m_World;
    Runic::Scene::SceneComponentCodecs m_Codecs;
    Runic::Scene::SceneSectionRegistry m_Sections;
    Runic::Scene::SceneDocument m_Scene;
    std::optional<std::filesystem::path> m_Path;
    bool m_SaveAtExit = false;
};

struct LocalWorld {
    std::unique_ptr<Runic::Simulation::SimulationLayer> simulation;
    std::unique_ptr<LocalWorldScene> scene;
};

// The world, its scene and the system that turns the spinners; nothing when the scene file cannot be read. Since slice
// 11 the world runs physics: each entity with a debug shape gets a body of the same shape and size at its place
// (kinematic when it spins, static otherwise), the collision the Physics Panel inspects.
Runic::Core::Result<LocalWorld> MakeLocalWorld(const LocalWorldSpec &spec);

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
