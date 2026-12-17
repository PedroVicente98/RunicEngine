// RunicClient's spatial scene (SpatialScene.hpp; slice 14, WORLD-2).

#include "SpatialScene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <random>
#include <string>
#include <vector>

#include "AuthoredVolumes.hpp"
#include "EntityWorld.hpp"
#include "Log.hpp"
#include "Math.hpp"
#include "RenderData/DebugDraw.hpp"
#include "SpatialDebug.hpp"
#include "SpatialIndex.hpp"
#include "Time.hpp"
#include "WorldComponents.hpp"
#include "WorldSpace.hpp"

namespace RunicClient {

namespace {

using Runic::Core::WorldPosition;
using Runic::Math::Vec3;
namespace Application = Runic::Application;
namespace Client = Runic::Client;
namespace Core = Runic::Core;
namespace ECS = Runic::ECS;
namespace Math = Runic::Math;
namespace RenderData = Runic::RenderData;
namespace Simulation = Runic::Simulation;
namespace Spatial = Runic::Spatial;

constexpr double kTwoPi = Math::kTwoPi;

// The scene, 6,400 km out (its ground at the origin's height).
const WorldPosition kCenter{4'000'000.0, 0.0, -5'000'000.0};

WorldPosition At(double x, double y, double z) { return {kCenter.x + x, kCenter.y + y, kCenter.z + z}; }

// The walkers: a 200 m box from the cave's floor to above the island.
constexpr std::uint32_t kWalkers = 150;
constexpr double kBoxHalfM = 100.0;
constexpr double kLowestM = -60.0;
constexpr double kHighestM = 110.0;
constexpr float kMaxGroundSpeedMps = 6.0f;
constexpr float kMaxClimbMps = 3.0f;
constexpr std::uint32_t kRandomSeed = 11;
constexpr std::string_view kWalkerName = "engine:demo_spatial_walker";
constexpr std::string_view kWalkersQueryName = "engine:demo_spatial_walkers";
constexpr std::string_view kMoveSystemName = "engine:demo_spatial_move";
constexpr std::string_view kMembershipSystemName = "engine:demo_spatial_membership";
constexpr std::string_view kQuerySystemName = "engine:demo_spatial_query";

struct Walker {
    Vec3 velocity{0.0f};
};

// The query sweeps a circle 50 m wide, rising from the cave to the island and back every 20 s,
// and changes shape every 2 s.
constexpr double kQueryCircleM = 50.0;
constexpr double kQueryLapS = 12.0;
constexpr double kQuerySweepS = 20.0;
constexpr double kQueryMiddleM = 25.0;
constexpr double kQuerySwingM = 65.0;
constexpr double kShapeEveryS = 2.0;
constexpr int kSphereTurn = 0;
constexpr int kBoxTurn = 1;
constexpr int kShapes = 3; // then the ellipsoid's turn
constexpr float kQueryRadiusM = 25.0f;
const Vec3 kQueryBoxHalfM(20.0f, 10.0f, 20.0f);
const Vec3 kQueryEllipsoidM(40.0f, 12.0f, 40.0f);

// The volumes.
constexpr std::string_view kCaveKindName = "engine:demo_cave";
constexpr std::string_view kAreaKindName = "engine:demo_rule_area";
constexpr std::string_view kIslandKindName = "engine:demo_island";
constexpr std::string_view kDeckKindName = "engine:demo_deck";
constexpr bool kNotSolid = false;
constexpr bool kFollowsEntity = true;
constexpr float kTunnelTurnRad = 0.44f; // 25° about the up axis
const Vec3 kTunnelHalfM(60.0f, 6.0f, 8.0f);
const Vec3 kTunnelAtM(-30.0f, -35.0f, 10.0f);
constexpr float kChamberRadiusM = 18.0f;
const Vec3 kChamberAtM(20.0f, -40.0f, -20.0f);
constexpr float kAreaRadiusM = 30.0f;
constexpr float kAreaHalfHeightM = 15.0f;
const Vec3 kAreaAtM(50.0f, 0.0f, 50.0f);
constexpr float kIslandRadiusM = 35.0f;
constexpr float kIslandHalfHeightM = 10.0f;
const Vec3 kIslandAtM(-50.0f, 90.0f, -50.0f);
const Vec3 kDeckHalfM(12.0f, 1.5f, 4.0f);
constexpr double kDeckCircleM = 70.0;
constexpr double kDeckLapS = 30.0;
constexpr double kDeckHeightM = 2.0;
constexpr double kHalf = 0.5;
constexpr float kNoTilt = 0.0f; // the x and z parts of a turn about the up axis

// The camera circles the scene once a minute from above.
constexpr double kCameraOrbitPeriodS = 60.0;
constexpr double kCameraOrbitRadiusM = 230.0;
constexpr double kCameraHeightM = 130.0;
constexpr double kViewRadiusM = 420.0; // from the camera: the whole scene
const Vec3 kLabelAbove(0.0f, 4.0f, 0.0f);

Math::Quat AboutUp(double radians) {
    return {static_cast<float>(std::cos(radians * kHalf)), kNoTilt, static_cast<float>(std::sin(radians * kHalf)),
            kNoTilt};
}

const char *ShapeName(Spatial::QueryShape shape) {
    switch (shape) {
    case Spatial::QueryShape::Box:
        return "box";
    case Spatial::QueryShape::Ellipsoid:
        return "ellipsoid";
    case Spatial::QueryShape::Sphere:
        break;
    }
    return "sphere";
}

} // namespace

struct SpatialSceneLayer::State {
    State(Simulation::SimulationRuntime &simulation, Client::ClientCamera &view) : runtime(simulation), camera(view) {}

    Simulation::SimulationRuntime &runtime;
    Client::ClientCamera &camera;
    Spatial::SpatialIndex index;
    Spatial::VolumeSet volumes;
    ECS::EntityQuery<Spatial::WorldTransform, Walker> walkers;
    std::vector<ECS::Entity> all;
    Spatial::VolumeId cave;
    Spatial::VolumeId deck;
    Spatial::SpatialQuery query = Spatial::SpatialQuery::Sphere(kCenter, kQueryRadiusM);
    std::vector<ECS::Entity> found;
    std::vector<ECS::Entity> sorted;
    std::vector<ECS::Entity> expected;
    std::vector<Spatial::VolumeId> at;
    std::uint64_t queries = 0;
    std::uint64_t foundTotal = 0;
    std::uint64_t differed = 0;
    std::uint64_t inCave = 0;

    void AddVolumes();
    void Move(const Simulation::TickContext &tick);
    void UpdateMembership(const Simulation::TickContext &tick);
    void RunQuery(const Simulation::TickContext &tick);
};

void SpatialSceneLayer::State::AddVolumes() {
    const Spatial::VolumeKindId caveKind = volumes.AddKind({kCaveKindName}).Value();
    const Spatial::VolumeKindId areaKind = volumes.AddKind({kAreaKindName}).Value();
    const Spatial::VolumeKindId islandKind = volumes.AddKind({kIslandKindName}).Value();
    const Spatial::VolumeKindId deckKind = volumes.AddKind({kDeckKindName, kNotSolid, kFollowsEntity}).Value();
    Spatial::VolumeDesc desc;
    desc.kind = caveKind;
    desc.origin = kCenter;
    desc.parts = {Spatial::BoxPart(kTunnelHalfM, kTunnelAtM, AboutUp(kTunnelTurnRad)),
                  Spatial::SpherePart(kChamberRadiusM, kChamberAtM)};
    cave = volumes.Add(desc).Value();
    desc.kind = areaKind;
    desc.parts = {Spatial::CylinderPart(kAreaRadiusM, kAreaHalfHeightM, kAreaAtM)};
    volumes.Add(desc).Value();
    desc.kind = islandKind;
    desc.parts = {Spatial::CylinderPart(kIslandRadiusM, kIslandHalfHeightM, kIslandAtM)};
    desc.indivisible = true;
    volumes.Add(desc).Value();
    desc.kind = deckKind;
    desc.origin = At(kDeckCircleM, kDeckHeightM, 0.0);
    desc.parts = {Spatial::BoxPart(kDeckHalfM)};
    desc.indivisible = false;
    deck = volumes.Add(desc).Value();
}

void SpatialSceneLayer::State::Move(const Simulation::TickContext &tick) {
    walkers.Each([&](ECS::Entity, Spatial::WorldTransform &transform, Walker &walker) {
        WorldPosition &p = transform.position;
        p = p + walker.velocity * tick.dt;
        if (std::abs(p.x - kCenter.x) > kBoxHalfM) {
            walker.velocity.x = -walker.velocity.x;
        }
        if (std::abs(p.z - kCenter.z) > kBoxHalfM) {
            walker.velocity.z = -walker.velocity.z;
        }
        if (p.y - kCenter.y < kLowestM || p.y - kCenter.y > kHighestM) {
            walker.velocity.y = -walker.velocity.y;
        }
    });
}

void SpatialSceneLayer::State::UpdateMembership(const Simulation::TickContext &tick) {
    // RunicDocs › Realtime 30 Hz phase: PostPhysics writes positions to spatial membership.
    walkers.Each([&](ECS::Entity entity, const Spatial::WorldTransform &transform, const Walker &) {
        index.Update(entity, {transform.position});
        at.clear();
        volumes.VolumesAt(transform.position, at);
        inCave += static_cast<std::uint64_t>(std::count(at.begin(), at.end(), cave));
    });
    // The ship's deck goes round the scene, turning as it goes.
    const double lap = kTwoPi * Core::ToSeconds(tick.time) / kDeckLapS;
    volumes.SetPose(deck, At(std::cos(lap) * kDeckCircleM, kDeckHeightM, std::sin(lap) * kDeckCircleM), AboutUp(-lap));
}

void SpatialSceneLayer::State::RunQuery(const Simulation::TickContext &tick) {
    const double seconds = Core::ToSeconds(tick.time);
    const double lap = kTwoPi * seconds / kQueryLapS;
    const double sweep = kTwoPi * seconds / kQuerySweepS;
    const WorldPosition center = At(std::cos(lap) * kQueryCircleM, kQueryMiddleM + std::sin(sweep) * kQuerySwingM,
                                    std::sin(lap) * kQueryCircleM);
    switch (static_cast<int>(seconds / kShapeEveryS) % kShapes) {
    case kSphereTurn:
        query = Spatial::SpatialQuery::Sphere(center, kQueryRadiusM);
        break;
    case kBoxTurn:
        query = Spatial::SpatialQuery::Box(center, kQueryBoxHalfM);
        break;
    default:
        query = Spatial::SpatialQuery::Ellipsoid(center, kQueryEllipsoidM);
        break;
    }
    found.clear();
    index.Query(query, found);
    // What testing every walker finds, to compare.
    expected.clear();
    for (const ECS::Entity walker : all) {
        if (query.Overlaps(index.BoundsOf(walker))) {
            expected.push_back(walker);
        }
    }
    sorted = found;
    std::sort(sorted.begin(), sorted.end());
    std::sort(expected.begin(), expected.end());
    if (sorted != expected) {
        ++differed;
    }
    ++queries;
    foundTotal += found.size();
}

namespace {

// Draws the volumes, the index and the query near the frame's origin.
class SpatialViewExtractor final : public Client::Extractor {
  public:
    SpatialViewExtractor(const Spatial::SpatialIndex &index, const Spatial::VolumeSet &volumes,
                         const Spatial::SpatialQuery &query, const std::vector<ECS::Entity> &found)
        : m_Index(index), m_Volumes(volumes), m_Query(query), m_Found(found) {
        m_Settings.radiusM = kViewRadiusM;
    }

    void Extract(const Client::ExtractionView &view, RenderData::RenderFrame &frame) override {
        Spatial::DrawVolumes(m_Volumes, view.origin, frame.debug, m_Settings);
        Spatial::DrawSpatialIndex(m_Index, view.origin, frame.debug, m_Settings);
        Spatial::DrawSpatialQuery(m_Index, m_Query, m_Found, view.origin, frame.debug);
        RenderData::DebugDraw overlay(frame.debug, RenderData::DebugBatch::Overlay);
        overlay.DrawText(Core::ToLocal(m_Query.center - view.origin) + kLabelAbove,
                         std::format("{}: {} found", ShapeName(m_Query.shape), m_Found.size()),
                         Spatial::kSpatialQueryColor);
    }

  private:
    const Spatial::SpatialIndex &m_Index;
    const Spatial::VolumeSet &m_Volumes;
    const Spatial::SpatialQuery &m_Query;
    const std::vector<ECS::Entity> &m_Found;
    Spatial::SpatialDebugSettings m_Settings;
};

} // namespace

SpatialSceneLayer::SpatialSceneLayer(Simulation::SimulationRuntime &runtime, Client::ClientCamera &camera)
    : Layer(std::string(kSpatialSceneLayerName)), m_State(std::make_unique<State>(runtime, camera)) {
    State &state = *m_State;
    ECS::EntityWorld &entities = runtime.Entities();
    entities.RegisterComponent<Walker>(kWalkerName);
    std::mt19937 random(kRandomSeed);
    std::uniform_real_distribution<double> across(-kBoxHalfM, kBoxHalfM);
    std::uniform_real_distribution<double> height(kLowestM, kHighestM);
    std::uniform_real_distribution<float> ground(-kMaxGroundSpeedMps, kMaxGroundSpeedMps);
    std::uniform_real_distribution<float> climb(-kMaxClimbMps, kMaxClimbMps);
    for (std::uint32_t i = 0; i < kWalkers; ++i) {
        const ECS::Entity walker = entities.Create();
        const WorldPosition at = At(across(random), height(random), across(random));
        entities.Set(walker, Spatial::WorldTransform{at});
        entities.Set(walker, Walker{Vec3(ground(random), climb(random), ground(random))});
        state.index.Insert(walker, {at});
        state.all.push_back(walker);
    }
    state.walkers = entities.MakeQuery<Spatial::WorldTransform, Walker>(kWalkersQueryName);
    state.AddVolumes();
    runtime.AddSystem({kMoveSystemName, Simulation::ScheduleSlot::Hz30Realtime,
                       [&state](const Simulation::TickContext &tick) { state.Move(tick); },
                       Simulation::RealtimePhase::Movement});
    runtime.AddSystem({kMembershipSystemName, Simulation::ScheduleSlot::Hz30Realtime,
                       [&state](const Simulation::TickContext &tick) { state.UpdateMembership(tick); },
                       Simulation::RealtimePhase::PostPhysics});
    runtime.AddSystem({kQuerySystemName, Simulation::ScheduleSlot::Hz30Realtime,
                       [&state](const Simulation::TickContext &tick) { state.RunQuery(tick); },
                       Simulation::RealtimePhase::Queries});
}

SpatialSceneLayer::~SpatialSceneLayer() = default;

void SpatialSceneLayer::RegisterExtractors(Client::ExtractorRegistry &registry) {
    registry.Emplace<SpatialViewExtractor>(kSpatialViewExtractorName, m_State->index, m_State->volumes, m_State->query,
                                           m_State->found);
}

void SpatialSceneLayer::OnUpdate(const Application::FrameTime &time) {
    const double orbit = kTwoPi * Core::ToSeconds(time.sinceStart) / kCameraOrbitPeriodS;
    const WorldPosition eye =
        At(std::cos(orbit) * kCameraOrbitRadiusM, kCameraHeightM, std::sin(orbit) * kCameraOrbitRadiusM);
    m_State->camera.LookAt(eye, kCenter);
}

void SpatialSceneLayer::OnDetach() {
    const State &state = *m_State;
    const Spatial::SpatialIndexStats index = state.index.Stats();
    const Spatial::VolumeSetStats volumes = state.volumes.Stats();
    RUNIC_LOG_INFO("RUNIC: spatial scene: {} walkers in {} cells of {} columns ({} cell changes), "
                   "{} queries matched testing every walker ({} found, {} differed), {} walker "
                   "positions inside the cave, volumes {} ({} rule areas, {} need a Physics body, "
                   "{} indivisible)",
                   index.members, index.cells, index.columns, index.cellChanges, state.queries, state.foundTotal,
                   state.differed, state.inCave, volumes.volumes, volumes.indexed, volumes.physics,
                   volumes.indivisible);
}

} // namespace RunicClient
