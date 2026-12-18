// See LocalWorld.hpp.

#include "LocalWorld.hpp"

#include "DebugShapes.hpp"
#include "EditorIcons.hpp"
#include "EditorWidgets.hpp"
#include "Log.hpp"
#include "Math.hpp"
#include "PhysicsBridge.hpp"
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
namespace Physics = Runic::Physics;
namespace Simulation = Runic::Simulation;
namespace Spatial = Runic::Spatial;
namespace Client = Runic::Client;
namespace RenderData = Runic::RenderData;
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

// The built-in entities of a new scene: a ground, three crates, a beacon and three spinners, around the origin, each
// drawn as a debug shape.
struct Placed {
    std::string_view name;
    Runic::Core::WorldPosition position;
    float spin; // radians per second; 0: none
    RenderData::ShapeKind shape;
    float sizeX, sizeY, sizeZ;
    RenderData::PackedColor color;
};
constexpr std::array<Placed, 8> kEntities = {{
    {"ground", {0.0, -0.05, 0.0}, 0.0f, RenderData::ShapeKind::Box, 12.0f, 0.1f, 12.0f, RenderData::kDebugInactive},
    {"crate_a", {-3.0, 0.5, 2.0}, 0.0f, RenderData::ShapeKind::Box, 1.0f, 1.0f, 1.0f, RenderData::kDebugAuthoritative},
    {"crate_b", {-3.0, 0.5, -2.0}, 0.0f, RenderData::ShapeKind::Box, 1.0f, 1.0f, 1.0f, RenderData::kDebugAuthoritative},
    {"crate_c", {-4.5, 0.5, 0.0}, 0.0f, RenderData::ShapeKind::Box, 1.0f, 1.0f, 1.0f, RenderData::kDebugAuthoritative},
    {"beacon", {0.0, 3.0, 0.0}, 0.0f, RenderData::ShapeKind::Sphere, 1.0f, 1.0f, 1.0f, RenderData::kDebugBeneficial},
    {"spinner_slow", {3.0, 1.0, 2.0}, 0.5f, RenderData::ShapeKind::Box, 1.4f, 0.4f, 0.4f, RenderData::kDebugPredicted},
    {"spinner_medium",
     {3.0, 1.0, 0.0},
     1.0f,
     RenderData::ShapeKind::Box,
     1.4f,
     0.4f,
     0.4f,
     RenderData::kDebugPredicted},
    {"spinner_fast", {3.0, 1.0, -2.0}, 2.0f, RenderData::ShapeKind::Box, 1.4f, 0.4f, 0.4f, RenderData::kDebugPredicted},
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

constexpr std::string_view kShapeField = "shape";
constexpr std::string_view kSizeField = "size";
constexpr std::string_view kOffsetField = "offset";
constexpr std::string_view kColorField = "color";
constexpr std::string_view kIdField = "id";
constexpr std::size_t kVectorParts = 3;
constexpr std::array<std::string_view, RenderData::kShapeKindCount> kShapeNames = {"box", "sphere", "capsule",
                                                                                   "cylinder"};

SceneValue Vector(const Runic::Math::Vec3 &v) {
    return SceneValue::List({SceneValue::Float(v.x), SceneValue::Float(v.y), SceneValue::Float(v.z)});
}

SceneValue SaveShape(const Client::DebugShape &shape) {
    return SceneValue::Object()
        .Add(kShapeField, SceneValue::Text(std::string(kShapeNames[static_cast<std::size_t>(shape.shape)])))
        .Add(kSizeField, Vector(shape.size))
        .Add(kOffsetField, Vector(shape.offset))
        .Add(kColorField, SceneValue::Integer(shape.color));
}

Runic::Core::Result<Client::DebugShape> LoadShape(const SceneValue &value) {
    const auto name = value.TextField(kShapeField);
    const auto size = Numbers(value, kSizeField, kVectorParts);
    const auto offset = Numbers(value, kOffsetField, kVectorParts);
    const SceneValue *color = value.Field(kColorField);
    if (!name || !size || !offset) {
        return Runic::Core::Fail(!name   ? name.GetError().message
                                 : !size ? size.GetError().message
                                         : offset.GetError().message);
    }
    const auto kind = std::find(kShapeNames.begin(), kShapeNames.end(), name.Value());
    if (kind == kShapeNames.end()) {
        return Runic::Core::Fail(std::format("{}: \"{}\" is no shape", kShapeField, name.Value()));
    }
    const Runic::Core::Result<std::int64_t> packed =
        color != nullptr ? color->AsInteger() : Runic::Core::Result<std::int64_t>(Runic::Core::Fail("missing"));
    if (!packed) {
        return Runic::Core::Fail(std::format("{}: {}", kColorField, packed.GetError().message));
    }
    Client::DebugShape shape;
    shape.shape = static_cast<RenderData::ShapeKind>(kind - kShapeNames.begin());
    const std::vector<double> &s = size.Value();
    const std::vector<double> &o = offset.Value();
    shape.size = Runic::Math::Vec3(static_cast<float>(s[0]), static_cast<float>(s[1]), static_cast<float>(s[2]));
    shape.offset = Runic::Math::Vec3(static_cast<float>(o[0]), static_cast<float>(o[1]), static_cast<float>(o[2]));
    shape.color = static_cast<RenderData::PackedColor>(packed.Value());
    return shape;
}

SceneValue SaveIdentity(const Client::RenderIdentity &identity) {
    return SceneValue::Object().Add(kIdField, SceneValue::Integer(static_cast<std::int64_t>(identity.id.Value())));
}

Runic::Core::Result<Client::RenderIdentity> LoadIdentity(const SceneValue &value) {
    const SceneValue *id = value.Field(kIdField);
    const Runic::Core::Result<std::int64_t> number =
        id != nullptr ? id->AsInteger() : Runic::Core::Result<std::int64_t>(Runic::Core::Fail("missing"));
    if (!number) {
        return Runic::Core::Fail(std::format("{}: {}", kIdField, number.GetError().message));
    }
    return Client::RenderIdentity{Runic::Core::RenderInstanceId(static_cast<std::uint64_t>(number.Value()))};
}

Scene::SceneComponentCodecs EditorCodecs() {
    Scene::SceneComponentCodecs codecs;
    codecs.Add<Spatial::WorldTransform>(Spatial::kWorldTransformName, SaveTransform, LoadTransform);
    codecs.Add<EditorSpin>(kSpinName, SaveSpin, LoadSpin);
    codecs.Add<Client::DebugShape>(Client::kDebugShapeName, SaveShape, LoadShape);
    codecs.Add<Client::RenderIdentity>(Client::kRenderIdentityName, SaveIdentity, LoadIdentity);
    return codecs;
}

constexpr std::string_view kComponentNameEnd = ":"; // a scene problem names its component, then says what

// Slice 11: the physics bodies are made from the shapes when the world is made (AddCollision), so a scene never holds
// them, and the scene's "no codec saves it" for them is expected. Until Scene can be told which components are made at
// run time (an interface change reported for SCENE), the editor says so once in place of the warning.
bool IsMadeAtRunTime(std::string_view message) {
    return message.find(std::string(Simulation::kPhysicsBodyName) + std::string(kComponentNameEnd)) !=
           std::string_view::npos;
}

void LogProblems(const std::vector<Scene::SceneProblem> &problems) {
    for (const Scene::SceneProblem &problem : problems) {
        if (IsMadeAtRunTime(problem.message)) {
            RUNIC_LOG_INFO("RUNIC: editor: the physics bodies are not saved: they are made from the shapes");
            continue;
        }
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

namespace {

// Slice 11: physics in the local world. Each entity drawn as a debug shape gets a body of that shape at its place, so
// the collision the server view draws lines up with what the viewport shows. Shapes of the same kind and size share
// one registered shape. A debug shape's offset is not carried over (the built-in world has none).
constexpr std::string_view kCollisionShapeFormat = "engine:editor_{}_{:.3f}_{:.3f}_{:.3f}";
constexpr std::string_view kBoxShapeKind = "box";
constexpr std::string_view kSphereShapeKind = "sphere";
constexpr std::string_view kCapsuleShapeKind = "capsule";
constexpr float kHalfSize = 0.5f;
constexpr std::string_view kCollisionQueryName = "engine:editor_collision";

void AddCollision(Simulation::SimulationRuntime &runtime) {
    ECS::EntityWorld &world = runtime.Entities();
    Simulation::PhysicsBridge &bridge = runtime.EnablePhysics();
    Physics::PhysicsWorld &physics = bridge.World();
    std::vector<ECS::Entity> drawn;
    world.MakeQuery<Spatial::WorldTransform, Client::DebugShape>(kCollisionQueryName)
        .Each([&](ECS::Entity entity, const Spatial::WorldTransform &, const Client::DebugShape &) {
            drawn.push_back(entity);
        });
    std::uint32_t bodies = 0;
    for (const ECS::Entity entity : drawn) {
        const Client::DebugShape &shape = world.Get<Client::DebugShape>(entity);
        const Runic::Math::Vec3 half = shape.size * kHalfSize;
        std::string_view kind;
        Physics::ShapeDesc desc;
        switch (shape.shape) {
        case RenderData::ShapeKind::Box:
            kind = kBoxShapeKind;
            desc = Physics::BoxShape(half);
            break;
        case RenderData::ShapeKind::Sphere:
            kind = kSphereShapeKind;
            desc = Physics::SphereShape(half.x);
            break;
        case RenderData::ShapeKind::Capsule:
            kind = kCapsuleShapeKind;
            desc = Physics::CapsuleShape(half.y - half.x, half.x);
            break;
        case RenderData::ShapeKind::Cylinder:
            continue; // no cylinder shape in Physics yet
        }
        const std::string name = std::format(kCollisionShapeFormat, kind, shape.size.x, shape.size.y, shape.size.z);
        Physics::BodyDesc body;
        body.shape = physics.FindShape(name);
        if (!body.shape.IsValid()) {
            Runic::Core::Result<Physics::ShapeId> added = physics.AddShape(name, desc);
            if (!added) {
                RUNIC_LOG_WARNING("RUNIC: editor: no collision for {}: {}", name, added.GetError().message);
                continue;
            }
            body.shape = added.Value();
        }
        const bool spins = world.Has<EditorSpin>(entity);
        body.motion = spins ? Physics::MotionType::Kinematic : Physics::MotionType::Static;
        body.layer = physics.Layers().Find(spins ? Physics::kMovingLayerName : Physics::kStaticLayerName);
        bridge.AddBody(entity, body);
        ++bodies;
    }
    RUNIC_LOG_INFO("RUNIC: editor: the local world runs physics: {} bodies", bodies);
}

} // namespace

Runic::Core::Result<LocalWorld> MakeLocalWorld(const LocalWorldSpec &spec) {
    auto runtime = std::make_unique<Simulation::SimulationRuntime>(Simulation::SimulationSpec{});
    ECS::EntityWorld &world = runtime->Entities();
    Client::RegisterClientComponents(world); // Spatial's components and the debug shapes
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
            const std::uint64_t stableId = scene.nextStableId++;
            world.Set(entity, Scene::SceneEntity{stableId, std::string(placed.name)});
            // The render identity is the stable ID: the presenter keeps each shape by it.
            world.Set(entity, Client::RenderIdentity{Runic::Core::RenderInstanceId(stableId)});
            Client::DebugShape shape;
            shape.shape = placed.shape;
            shape.size = Runic::Math::Vec3(placed.sizeX, placed.sizeY, placed.sizeZ);
            shape.color = placed.color;
            world.Set(entity, shape);
            world.Set(entity, Spatial::WorldTransform{placed.position, Spatial::kNoRotation});
            if (placed.spin != kNoSpin) {
                world.Set(entity, EditorSpin{placed.spin, kNoSpin});
            }
        }
    }
    AddCollision(*runtime);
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
    Simulation::SimulationLayerSpec layer;
    layer.startPaused = !spec.play;
    made.simulation = std::make_unique<Simulation::SimulationLayer>(std::move(runtime), layer);
    if (!spec.play) {
        made.simulation->StepOnce(); // tick 0 sets the world up (its bodies); then it waits for Play
    }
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
    EditorUI::SelectableValue("Entity", std::to_string(selected.Raw()));
    std::string text;
    m_World.ForEachComponentOf(selected, [&](const ECS::ComponentInfo &info, const void *component) {
        const std::string header(info.name);
        if (ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
            if (!info.description.empty()) {
                ImGui::TextDisabled("%.*s", static_cast<int>(info.description.size()), info.description.data());
            }
            if (info.format != nullptr) {
                info.format(component, text);
                EditorUI::SelectableText(header, text); // values can be selected and copied
            } else {
                ImGui::TextDisabled("%zu bytes (fields come with their descriptions, ECS-3)", info.size);
            }
        }
    });
}

} // namespace RunicEditor
