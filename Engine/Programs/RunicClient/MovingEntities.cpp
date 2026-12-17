// RunicClient's moving entities (MovingEntities.hpp), from the preview branch's slice 5 with Runic::Renderer drawing.

#include "MovingEntities.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "CommandQueue.hpp"
#include "DebugShapes.hpp"
#include "EntityWorld.hpp"
#include "Log.hpp"
#include "Math.hpp"
#include "Time.hpp"
#include "WorldComponents.hpp"

namespace RunicClient {

namespace {

using Runic::Core::WorldPosition;
using Runic::Math::Vec3;
namespace ECS = Runic::ECS;
namespace RenderData = Runic::RenderData;
namespace Simulation = Runic::Simulation;
namespace Spatial = Runic::Spatial;

// The camera circles the plane once a minute, looking at its center from above.
constexpr double kCameraOrbitPeriodS = 60.0;
constexpr double kCameraOrbitRadiusM = 30.0;
constexpr double kCameraHeightM = 18.0;

// Sixteen walkers on a ring 14 m from the center, each patrolling a square 4 m on a side.
constexpr std::uint32_t kWalkers = 16;
constexpr double kRingRadiusM = 14.0;
constexpr double kPatrolHalfSideM = 2.0;
constexpr std::size_t kCorners = 4;
constexpr std::array<double, kCorners> kCornerX{-1.0, 1.0, 1.0, -1.0};
constexpr std::array<double, kCorners> kCornerZ{-1.0, -1.0, 1.0, 1.0};
// Speeds from 1.5 to 3 m/s, so the walkers drift apart.
constexpr float kSlowestSpeedMps = 1.5f;
constexpr float kSpeedStepMps = 0.1f;
// A walker within this distance of its corner has reached it.
constexpr double kArrivedM = 0.1;

// Four still crates at the plane's corners.
constexpr std::uint32_t kCrates = 4;
constexpr double kCrateDistanceM = 19.0;
const Vec3 kCrateSize(1.0f, 1.0f, 1.0f);
const Vec3 kCrateOffset(0.0f, 0.5f, 0.0f);

// The plane: a flat box 44 m on a side whose top is the ground.
const Vec3 kGroundSize(44.0f, 0.1f, 44.0f);
const Vec3 kGroundOffset(0.0f, -0.05f, 0.0f);

// A walker is a capsule the size of a person, standing on the plane.
const Vec3 kWalkerSize(0.8f, 1.8f, 0.8f);
const Vec3 kWalkerOffset(0.0f, 0.9f, 0.0f);

// Render IDs: walkers from 1, crates after them, then the ground.
constexpr std::uint64_t kFirstWalkerId = 1;
constexpr std::uint64_t kFirstCrateId = kFirstWalkerId + kWalkers;
constexpr std::uint64_t kGroundId = kFirstCrateId + kCrates;

constexpr std::string_view kVelocityName = "engine:demo_velocity";
constexpr std::string_view kSteerQueueName = "engine:demo_steer";
constexpr std::string_view kMovingQueryName = "engine:demo_moving";
constexpr const char *kDriverName = "engine:demo_driver";
constexpr const char *kSteeringName = "engine:demo_steering";
constexpr const char *kMovementName = "engine:demo_movement";

// How a walker moves: set only by Steer commands.
struct DemoVelocity {
    Vec3 value{0.0f};
};

// The one command: head that way at that speed.
struct Steer {
    ECS::Entity walker;
    Vec3 velocity{0.0f};
};

struct Patrol {
    ECS::Entity walker;
    WorldPosition center;
    std::size_t corner = 0;
    float speed = 0.0f;
};

WorldPosition CornerOf(const Patrol &patrol) {
    return {patrol.center.x + kCornerX[patrol.corner] * kPatrolHalfSideM, patrol.center.y,
            patrol.center.z + kCornerZ[patrol.corner] * kPatrolHalfSideM};
}

double FlatDistance(WorldPosition a, WorldPosition b) { return std::hypot(a.x - b.x, a.z - b.z); }

// Toward the patrol's corner at its speed, from where the walker is.
Steer SteerToCorner(const Patrol &patrol, WorldPosition from) {
    const WorldPosition corner = CornerOf(patrol);
    const double distance = FlatDistance(corner, from);
    const Vec3 direction(static_cast<float>((corner.x - from.x) / distance), 0.0f,
                         static_cast<float>((corner.z - from.z) / distance));
    return {patrol.walker, direction * patrol.speed};
}

} // namespace

struct MovingEntitiesLayer::State {
    State(Simulation::SimulationRuntime &simulation, Runic::Client::ClientCamera &view)
        : camera(view), steering(simulation, kSteerQueueName) {}

    Runic::Client::ClientCamera &camera;
    Simulation::CommandQueue<Steer> steering;
    std::vector<Patrol> patrols;
    double walkedM = 0.0;
};

MovingEntitiesLayer::MovingEntitiesLayer(Simulation::SimulationRuntime &runtime, Runic::Client::ClientCamera &camera)
    : Layer(std::string(kMovingEntitiesLayerName)), m_State(std::make_unique<State>(runtime, camera)) {
    State &state = *m_State;
    ECS::EntityWorld &world = runtime.Entities();
    Runic::Client::RegisterClientComponents(world);
    world.RegisterComponent<DemoVelocity>(kVelocityName);

    for (std::uint32_t i = 0; i < kWalkers; ++i) {
        const double angle = Runic::Math::kTwoPi * static_cast<double>(i) / kWalkers;
        Patrol patrol;
        patrol.center = {kMovingSceneCenter.x + kRingRadiusM * std::cos(angle), kMovingSceneCenter.y,
                         kMovingSceneCenter.z + kRingRadiusM * std::sin(angle)};
        patrol.speed = kSlowestSpeedMps + kSpeedStepMps * static_cast<float>(i);
        patrol.walker = world.Create();
        const WorldPosition start = CornerOf(patrol); // at its first corner, heading for the next
        patrol.corner = (patrol.corner + 1) % kCorners;
        world.Set(patrol.walker, Spatial::WorldTransform{start, Spatial::kNoRotation});
        world.Set(patrol.walker, DemoVelocity{});
        world.Set(patrol.walker, Runic::Client::DebugShape{RenderData::ShapeKind::Capsule, kWalkerSize, kWalkerOffset,
                                                           RenderData::kDebugPredicted});
        world.Set(patrol.walker, Runic::Client::RenderIdentity{Runic::Core::RenderInstanceId(kFirstWalkerId + i)});
        state.steering.Push(SteerToCorner(patrol, start)); // the first command: set off
        state.patrols.push_back(patrol);
    }
    for (std::uint32_t i = 0; i < kCrates; ++i) {
        const ECS::Entity crate = world.Create();
        const double x = (i % 2 == 0) ? kCrateDistanceM : -kCrateDistanceM;
        const double z = (i / 2 == 0) ? kCrateDistanceM : -kCrateDistanceM;
        world.Set(crate,
                  Spatial::WorldTransform{{kMovingSceneCenter.x + x, kMovingSceneCenter.y, kMovingSceneCenter.z + z},
                                          Spatial::kNoRotation});
        world.Set(crate, Runic::Client::DebugShape{RenderData::ShapeKind::Box, kCrateSize, kCrateOffset,
                                                   RenderData::kDebugPhysics});
        world.Set(crate, Runic::Client::RenderIdentity{Runic::Core::RenderInstanceId(kFirstCrateId + i)});
    }
    const ECS::Entity ground = world.Create();
    world.Set(ground, Spatial::WorldTransform{kMovingSceneCenter, Spatial::kNoRotation});
    world.Set(ground, Runic::Client::DebugShape{RenderData::ShapeKind::Box, kGroundSize, kGroundOffset,
                                                RenderData::kDebugInactive});
    world.Set(ground, Runic::Client::RenderIdentity{Runic::Core::RenderInstanceId(kGroundId)});

    // The driver, a 20 Hz producer: reads where each walker is and queues a command when it reaches its corner. It
    // never changes the world itself.
    State *demo = &state;
    ECS::EntityWorld *entities = &world;
    runtime.AddSystem(
        {kDriverName, Simulation::ScheduleSlot::Hz20Producers, [demo, entities](const Simulation::TickContext &) {
             for (Patrol &patrol : demo->patrols) {
                 const WorldPosition at = entities->Get<Spatial::WorldTransform>(patrol.walker).position;
                 if (FlatDistance(at, CornerOf(patrol)) < kArrivedM) {
                     patrol.corner = (patrol.corner + 1) % kCorners;
                     demo->steering.Push(SteerToCorner(patrol, at));
                 }
             }
         }});
    // The Commands phase: the only place a walker's velocity changes.
    runtime.AddSystem({kSteeringName, Simulation::ScheduleSlot::Hz30Realtime,
                       [demo, entities](const Simulation::TickContext &) {
                           demo->steering.Drain([entities](const Steer &steer) {
                               entities->Get<DemoVelocity>(steer.walker).value = steer.velocity;
                           });
                       },
                       Simulation::RealtimePhase::Commands});
    // The Movement phase: every walker moves by its velocity and faces where it goes.
    const auto moving = world.MakeQuery<Spatial::WorldTransform, const DemoVelocity>(kMovingQueryName);
    runtime.AddSystem({kMovementName, Simulation::ScheduleSlot::Hz30Realtime,
                       [demo, moving](const Simulation::TickContext &context) {
                           moving.Each(
                               [&](ECS::Entity, Spatial::WorldTransform &transform, const DemoVelocity &velocity) {
                                   const Vec3 step = velocity.value * context.dt;
                                   transform.position = transform.position + step;
                                   const float speed = Runic::Math::Length(velocity.value);
                                   if (speed > 0.0f) {
                                       // Facing -Z, turned to go where it goes.
                                       const float yaw = std::atan2(-velocity.value.x, -velocity.value.z);
                                       transform.rotation = Runic::Math::AngleAxis(yaw, Runic::Math::kUp);
                                   }
                                   demo->walkedM += static_cast<double>(Runic::Math::Length(step));
                               });
                       },
                       Simulation::RealtimePhase::Movement});
    RUNIC_LOG_INFO("RUNIC: moving entities: {} walkers and {} crates at ({:.0f}, {:.0f}, {:.0f})", kWalkers, kCrates,
                   kMovingSceneCenter.x, kMovingSceneCenter.y, kMovingSceneCenter.z);
}

MovingEntitiesLayer::~MovingEntitiesLayer() = default;

void MovingEntitiesLayer::OnUpdate(const Runic::Application::FrameTime &time) {
    const double orbit = Runic::Math::kTwoPi * Runic::Core::ToSeconds(time.sinceStart) / kCameraOrbitPeriodS;
    const WorldPosition eye{kMovingSceneCenter.x + std::cos(orbit) * kCameraOrbitRadiusM, kCameraHeightM,
                            kMovingSceneCenter.z + std::sin(orbit) * kCameraOrbitRadiusM};
    m_State->camera.LookAt(eye, kMovingSceneCenter);
}

void MovingEntitiesLayer::OnDetach() {
    const State &state = *m_State;
    RUNIC_LOG_INFO("RUNIC: moving entities: {} walkers steered by {} commands, {:.1f} m walked", state.patrols.size(),
                   state.steering.Describe().applied, state.walkedM);
}

} // namespace RunicClient
