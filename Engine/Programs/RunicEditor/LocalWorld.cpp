// See LocalWorld.hpp.

#include "LocalWorld.hpp"

#include "EditorIcons.hpp"
#include "Log.hpp"
#include "Math.hpp"
#include "SimulationRuntime.hpp"
#include "WorldComponents.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace RunicEditor {

namespace {

namespace ECS = Runic::ECS;
namespace EditorUI = Runic::EditorUI;
namespace Simulation = Runic::Simulation;
namespace Spatial = Runic::Spatial;

// The local world's own components, with their text for the Inspector.
constexpr std::size_t kLabelBytes = 32;
struct EditorLabel {
    std::array<char, kLabelBytes> text{};
};
struct EditorSpin {
    float radiansPerSecond = 0.0f;
    float angle = 0.0f;
};
constexpr std::string_view kLabelName = "engine:editor_label";
constexpr std::string_view kLabelDescription = "The name the Outliner shows";
constexpr std::string_view kSpinName = "engine:editor_spin";
constexpr std::string_view kSpinDescription = "Turns the entity about its up axis, at a rate";
constexpr std::string_view kSpinSystemName = "engine:editor_spin";
constexpr std::string_view kSpinQueryName = "engine:editor_spinning";

void FormatLabel(const void *component, std::string &out) {
    out = static_cast<const EditorLabel *>(component)->text.data();
}

void FormatSpin(const void *component, std::string &out) {
    const auto &spin = *static_cast<const EditorSpin *>(component);
    out = std::format("{:.2f} rad/s, at {:.2f} rad", spin.radiansPerSecond, spin.angle);
}

EditorLabel Label(std::string_view text) {
    EditorLabel label;
    const std::size_t size = std::min(text.size(), kLabelBytes - 1);
    std::memcpy(label.text.data(), text.data(), size);
    return label;
}

// The entities: a ground, three crates, a beacon and three spinners, around the world's origin.
struct Placed {
    std::string_view name;
    Runic::Core::WorldPosition position;
    float spin; // radians per second; 0: none
};
constexpr std::array<Placed, 8> kEntities = {{
    {"Ground", {0.0, 0.0, 0.0}, 0.0f},
    {"Crate A", {-3.0, 0.5, 2.0}, 0.0f},
    {"Crate B", {-3.0, 0.5, -2.0}, 0.0f},
    {"Crate C", {-4.5, 0.5, 0.0}, 0.0f},
    {"Beacon", {0.0, 3.0, 0.0}, 0.0f},
    {"Spinner slow", {3.0, 1.0, 2.0}, 0.5f},
    {"Spinner medium", {3.0, 1.0, 0.0}, 1.0f},
    {"Spinner fast", {3.0, 1.0, -2.0}, 2.0f},
}};
constexpr float kNoSpin = 0.0f;

std::string OutlinerName(const ECS::EntityWorld &world, ECS::Entity entity) {
    if (world.Has<EditorLabel>(entity)) {
        return world.Get<EditorLabel>(entity).text.data();
    }
    return std::format("Entity {}", entity.Raw());
}

} // namespace

std::unique_ptr<Simulation::SimulationLayer> MakeLocalWorld() {
    auto runtime = std::make_unique<Simulation::SimulationRuntime>(Simulation::SimulationSpec{});
    ECS::EntityWorld &world = runtime->Entities();
    Spatial::RegisterWorldComponents(world);
    ECS::ComponentOptions label;
    label.description = kLabelDescription;
    label.format = &FormatLabel;
    world.RegisterComponent<EditorLabel>(kLabelName, label);
    ECS::ComponentOptions spin;
    spin.description = kSpinDescription;
    spin.format = &FormatSpin;
    world.RegisterComponent<EditorSpin>(kSpinName, spin);

    for (const Placed &placed : kEntities) {
        const ECS::Entity entity = world.Create();
        world.Set(entity, Label(placed.name));
        world.Set(entity, Spatial::WorldTransform{placed.position, Spatial::kNoRotation});
        if (placed.spin != kNoSpin) {
            world.Set(entity, EditorSpin{placed.spin, kNoSpin});
        }
    }
    // The Movement phase turns the spinners: the Inspector shows their angle change.
    const auto spinning = world.MakeQuery<Spatial::WorldTransform, EditorSpin>(kSpinQueryName);
    runtime->AddSystem({kSpinSystemName, Simulation::ScheduleSlot::Hz30Realtime,
                        [spinning](const Simulation::TickContext &context) {
                            spinning.Each([&](ECS::Entity, Spatial::WorldTransform &transform, EditorSpin &turning) {
                                turning.angle = std::fmod(turning.angle + turning.radiansPerSecond * context.dt,
                                                          static_cast<float>(Runic::Math::kTwoPi));
                                transform.rotation = Runic::Math::AngleAxis(turning.angle, Runic::Math::kUp);
                            });
                        },
                        Simulation::RealtimePhase::Movement});
    RUNIC_LOG_INFO("RUNIC: editor: local world with {} entities", world.EntityCount());
    return std::make_unique<Simulation::SimulationLayer>(std::move(runtime));
}

// ---- the Outliner ------------------------------------------------------------------------------------------------

OutlinerPanel::OutlinerPanel(const ECS::EntityWorld &world) : m_World(world) {
    m_Spec.id = "engine:outliner";
    m_Spec.title = "Outliner";
    m_Spec.icon = EditorUI::kIconListTree;
    m_Spec.menu = "World/Outliner";
    m_Spec.slot = EditorUI::DockSlot::Left;
}

void OutlinerPanel::Draw() {
    std::vector<ECS::Entity> entities;
    m_World.ForEachEntity([&](ECS::Entity entity) { entities.push_back(entity); });
    std::sort(entities.begin(), entities.end(),
              [](ECS::Entity a, ECS::Entity b) { return a.Raw() < b.Raw(); }); // a stable order
    ImGui::TextDisabled("Local world: %zu entities", entities.size());
    for (const ECS::Entity entity : entities) {
        const std::string label = EditorUI::IconText(EditorUI::kIconBox) + " " + OutlinerName(m_World, entity) + "##" +
                                  std::to_string(entity.Raw());
        if (ImGui::Selectable(label.c_str(), entity == m_Selected)) {
            m_Selected = entity;
        }
    }
    m_Listed = static_cast<std::uint32_t>(entities.size());
}

// ---- the Inspector -----------------------------------------------------------------------------------------------

InspectorPanel::InspectorPanel(const ECS::EntityWorld &world, const OutlinerPanel &outliner)
    : m_World(world), m_Outliner(outliner) {
    m_Spec.id = "engine:inspector";
    m_Spec.title = "Inspector";
    m_Spec.icon = EditorUI::kIconSlidersHorizontal;
    m_Spec.menu = "World/Inspector";
    m_Spec.slot = EditorUI::DockSlot::Right;
}

void InspectorPanel::Draw() {
    const ECS::Entity selected = m_Outliner.Selected();
    if (!m_World.IsAlive(selected)) {
        ImGui::TextDisabled("Select an entity in the Outliner.");
        return;
    }
    ImGui::Text("%s", OutlinerName(m_World, selected).c_str());
    ImGui::TextDisabled("Entity %llu", static_cast<unsigned long long>(selected.Raw()));
    std::string text;
    m_World.ForEachComponentOf(selected, [&](const ECS::ComponentInfo &info, const void *component) {
        const std::string header(info.name);
        if (ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
            if (!info.description.empty()) {
                ImGui::TextDisabled("%.*s", static_cast<int>(info.description.size()), info.description.data());
            }
            if (info.format != nullptr) {
                info.format(component, text);
                ImGui::TextUnformatted(text.c_str());
            } else {
                ImGui::TextDisabled("%zu bytes (fields come with their descriptions, ECS-3)", info.size);
            }
        }
    });
}

} // namespace RunicEditor
