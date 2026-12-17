// See LocalWorld.hpp.

#include "LocalWorld.hpp"

#include "EditorIcons.hpp"
#include "Log.hpp"
#include "Math.hpp"
#include "SceneFile.hpp"
#include "SimulationRuntime.hpp"
#include "WorldComponents.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace RunicEditor {

namespace {

namespace ECS = Runic::ECS;
namespace EditorUI = Runic::EditorUI;
namespace Scene = Runic::Scene;
namespace Simulation = Runic::Simulation;
namespace Spatial = Runic::Spatial;
using Runic::Scene::SceneValue;

// The local world's own component, with its text for the Inspector and its codec for the scene.
struct EditorSpin {
    float radiansPerSecond = 0.0f;
    float angle = 0.0f;
};
constexpr std::string_view kSpinName = "engine:editor_spin";
constexpr std::string_view kSpinDescription = "Turns the entity about its up axis, at a rate";
constexpr std::string_view kSpinSystemName = "engine:editor_spin";
constexpr std::string_view kSpinQueryName = "engine:editor_spinning";

void FormatSpin(const void *component, std::string &out) {
    const auto &spin = *static_cast<const EditorSpin *>(component);
    out = std::format("{:.2f} rad/s, at {:.2f} rad", spin.radiansPerSecond, spin.angle);
}

// The built-in entities of a new scene: a ground, three crates, a beacon and three spinners, around the origin.
struct Placed {
    std::string_view name;
    Runic::Core::WorldPosition position;
    float spin; // radians per second; 0: none
};
constexpr std::array<Placed, 8> kEntities = {{
    {"ground", {0.0, 0.0, 0.0}, 0.0f},
    {"crate_a", {-3.0, 0.5, 2.0}, 0.0f},
    {"crate_b", {-3.0, 0.5, -2.0}, 0.0f},
    {"crate_c", {-4.5, 0.5, 0.0}, 0.0f},
    {"beacon", {0.0, 3.0, 0.0}, 0.0f},
    {"spinner_slow", {3.0, 1.0, 2.0}, 0.5f},
    {"spinner_medium", {3.0, 1.0, 0.0}, 1.0f},
    {"spinner_fast", {3.0, 1.0, -2.0}, 2.0f},
}};
constexpr float kNoSpin = 0.0f;
constexpr std::string_view kSceneKindKey = "kind";
constexpr std::string_view kLocalSceneKind = "\"test\"";

// ---- codecs: the scene's text of the components the editor's world holds (SCENE-1, until ECS-3) ----------------

constexpr std::string_view kPositionField = "position";
constexpr std::string_view kRotationField = "rotation";
constexpr std::string_view kAngleField = "angle";
constexpr std::string_view kRateField = "rate";
constexpr std::size_t kPositionParts = 3;
constexpr std::size_t kRotationParts = 4; // w, x, y, z

Runic::Core::Result<std::vector<double>> Numbers(const SceneValue &value, std::string_view field, std::size_t count) {
    const SceneValue *list = value.Field(field);
    if (list == nullptr || list->Items().size() != count) {
        return Runic::Core::Fail(std::format("{}: not a list of {} numbers", field, count));
    }
    std::vector<double> numbers;
    for (const SceneValue &item : list->Items()) {
        const Runic::Core::Result<double> number = item.AsNumber();
        if (!number) {
            return Runic::Core::Fail(std::format("{}: {}", field, number.GetError().message));
        }
        numbers.push_back(number.Value());
    }
    return numbers;
}

SceneValue SaveTransform(const Spatial::WorldTransform &transform) {
    const auto &q = transform.rotation;
    return SceneValue::Object()
        .Add(kPositionField,
             SceneValue::List({SceneValue::Number(transform.position.x), SceneValue::Number(transform.position.y),
                               SceneValue::Number(transform.position.z)}))
        .Add(kRotationField, SceneValue::List({SceneValue::Float(q.w), SceneValue::Float(q.x), SceneValue::Float(q.y),
                                               SceneValue::Float(q.z)}));
}

Runic::Core::Result<Spatial::WorldTransform> LoadTransform(const SceneValue &value) {
    const auto position = Numbers(value, kPositionField, kPositionParts);
    const auto rotation = Numbers(value, kRotationField, kRotationParts);
    if (!position || !rotation) {
        return Runic::Core::Fail(!position ? position.GetError().message : rotation.GetError().message);
    }
    const std::vector<double> &p = position.Value();
    const std::vector<double> &r = rotation.Value();
    Spatial::WorldTransform transform;
    transform.position = {p[0], p[1], p[2]};
    transform.rotation = Runic::Math::Quat(static_cast<float>(r[0]), static_cast<float>(r[1]), static_cast<float>(r[2]),
                                           static_cast<float>(r[3]));
    return transform;
}

SceneValue SaveSpin(const EditorSpin &spin) {
    return SceneValue::Object()
        .Add(kAngleField, SceneValue::Float(spin.angle))
        .Add(kRateField, SceneValue::Float(spin.radiansPerSecond));
}

Runic::Core::Result<EditorSpin> LoadSpin(const SceneValue &value) {
    const auto angle = value.NumberField(kAngleField);
    const auto rate = value.NumberField(kRateField);
    if (!angle || !rate) {
        return Runic::Core::Fail(!angle ? angle.GetError().message : rate.GetError().message);
    }
    return EditorSpin{static_cast<float>(rate.Value()), static_cast<float>(angle.Value())};
}

Scene::SceneComponentCodecs EditorCodecs() {
    Scene::SceneComponentCodecs codecs;
    codecs.Add<Spatial::WorldTransform>(Spatial::kWorldTransformName, SaveTransform, LoadTransform);
    codecs.Add<EditorSpin>(kSpinName, SaveSpin, LoadSpin);
    return codecs;
}

void LogProblems(const std::vector<Scene::SceneProblem> &problems) {
    for (const Scene::SceneProblem &problem : problems) {
        RUNIC_LOG_WARNING("RUNIC: scene: {}", problem.message);
    }
}

Runic::Core::Result<std::string> ReadFile(const std::filesystem::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return Runic::Core::Fail(std::format("{}: cannot be read", file.string()));
    }
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string OutlinerName(const ECS::EntityWorld &world, ECS::Entity entity) {
    if (const Scene::SceneEntity *scene = world.TryGet<Scene::SceneEntity>(entity)) {
        return scene->name;
    }
    return std::format("Entity {}", entity.Raw());
}

} // namespace

// ---- the scene -----------------------------------------------------------------------------------------------

LocalWorldScene::LocalWorldScene(ECS::EntityWorld &world, Scene::SceneDocument scene,
                                 std::optional<std::filesystem::path> path, bool saveAtExit)
    : Layer("LocalWorldScene"), m_World(world), m_Codecs(EditorCodecs()), m_Scene(std::move(scene)),
      m_Path(std::move(path)), m_SaveAtExit(saveAtExit) {}

void LocalWorldScene::SetDefaultPath(std::filesystem::path path) {
    if (!m_Path) {
        m_Path = std::move(path);
    }
}

Runic::Core::Result<void> LocalWorldScene::Save() {
    if (!m_Path) {
        return Runic::Core::Fail("no scene file: open a project or start the editor with --scene <file>");
    }
    Scene::CaptureResult captured = Scene::CaptureScene(m_World, m_Codecs, m_Sections, m_Scene);
    LogProblems(captured.problems);
    m_Scene = std::move(captured.document);
    std::error_code error;
    std::filesystem::create_directories(m_Path->parent_path(), error);
    std::ofstream out(*m_Path, std::ios::binary | std::ios::trunc);
    const std::string text = Scene::WriteScene(m_Scene);
    if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size()))) {
        return Runic::Core::Fail(std::format("{}: cannot be written", m_Path->string()));
    }
    RUNIC_LOG_INFO("RUNIC: editor: scene saved: {} ({} entities)", m_Path->string(), m_Scene.entities.size());
    return {};
}

void LocalWorldScene::OnDetach() {
    if (m_SaveAtExit) {
        if (Runic::Core::Result<void> saved = Save(); !saved) {
            RUNIC_LOG_ERROR("RUNIC: editor: {}", saved.GetError().message);
        }
    }
}

Runic::Core::Result<LocalWorld> MakeLocalWorld(const LocalWorldSpec &spec) {
    auto runtime = std::make_unique<Simulation::SimulationRuntime>(Simulation::SimulationSpec{});
    ECS::EntityWorld &world = runtime->Entities();
    Spatial::RegisterWorldComponents(world);
    Scene::RegisterSceneComponents(world);
    ECS::ComponentOptions spin;
    spin.description = kSpinDescription;
    spin.format = &FormatSpin;
    world.RegisterComponent<EditorSpin>(kSpinName, spin);

    Scene::SceneDocument scene;
    std::error_code error;
    if (spec.scene && std::filesystem::exists(*spec.scene, error)) {
        Runic::Core::Result<std::string> text = ReadFile(*spec.scene);
        if (!text) {
            return Runic::Core::Fail(text.GetError().message);
        }
        Runic::Core::Result<Scene::SceneRead> read = Scene::ParseScene(text.Value(), spec.scene->string());
        if (!read) {
            return Runic::Core::Fail(read.GetError().message);
        }
        scene = std::move(read).Value().document;
        const Scene::InstantiateResult made =
            Scene::InstantiateScene(scene, world, EditorCodecs(), Scene::SceneSectionRegistry{});
        LogProblems(read.Value().problems);
        LogProblems(made.problems);
        RUNIC_LOG_INFO("RUNIC: editor: scene {} opened: {} entities, {} problem(s)", spec.scene->string(),
                       made.entities.size(), read.Value().problems.size() + made.problems.size());
    } else {
        scene.header.push_back({std::string(kSceneKindKey), std::string(kLocalSceneKind)});
        for (const Placed &placed : kEntities) {
            const ECS::Entity entity = world.Create();
            world.Set(entity, Scene::SceneEntity{scene.nextStableId++, std::string(placed.name)});
            world.Set(entity, Spatial::WorldTransform{placed.position, Spatial::kNoRotation});
            if (placed.spin != kNoSpin) {
                world.Set(entity, EditorSpin{placed.spin, kNoSpin});
            }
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
    LocalWorld made;
    made.scene = std::make_unique<LocalWorldScene>(world, std::move(scene), spec.scene, spec.saveAtExit);
    made.simulation = std::make_unique<Simulation::SimulationLayer>(std::move(runtime));
    return made;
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
