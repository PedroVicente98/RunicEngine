// RunicServer --ecs-demo (EcsDemo.hpp): slice 7's runnable result, logged.

#include "EcsDemo.hpp"

#include "EntityStates.hpp"
#include "EntityWorld.hpp"
#include "EventBuffer.hpp"
#include "Log.hpp"
#include "Time.hpp"
#include "WorldComponents.hpp"
#include "WorldRegistry.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <vector>

namespace Runic::Programs {

namespace {

using ECS::Entity;
using ECS::StateCategory;
using ECS::StateDeclaration;
using ECS::StateId;

constexpr Core::WorldId kDemoWorld{1};
constexpr Core::WorldId kUnknownWorld{7};
constexpr std::string_view kDemoWorldName = "engine:demo_world";
constexpr std::string_view kQueryName = "engine:demo_positions";
constexpr std::string_view kFactBufferName = "engine:demo_facts";
constexpr std::string_view kOwner = "engine:ecs_demo";
// The demo's states, one of each category, and the two the benchmark flips.
constexpr std::string_view kStunnedState = "engine:demo_stunned";
constexpr std::string_view kMountedOnState = "engine:demo_mounted_on";
constexpr std::string_view kQuestSeenState = "engine:demo_quest_seen";
constexpr std::string_view kChargeState = "engine:demo_charge";
constexpr std::string_view kBelowZeroState = "engine:demo_below_zero";
constexpr std::string_view kBenchmarkHotState = "engine:demo_bench_hot";
constexpr std::string_view kBenchmarkContentState = "engine:demo_bench_content";
constexpr const char *kFirstConsumer = "first";
constexpr const char *kSecondConsumer = "second";

// Far from the origin on every axis, above and below the ground: the 64-bit positions the slice proves.
constexpr std::array<Core::WorldPosition, 3> kPositions = {
    Core::WorldPosition{0.0, 0.0, 0.0},
    Core::WorldPosition{1'000'000.37, -2'500.25, 4'000'000.01},
    Core::WorldPosition{-8'000'000.5, 12'000.0, 3.0},
};

// A neutral fact for the two consumers.
struct DemoFact {
    std::uint32_t value = 0;
};
constexpr std::uint32_t kFactValue = 42;

constexpr std::int64_t kDemoValue = 250;
constexpr std::uint32_t kBenchmarkEntities = 2'000;
constexpr std::uint32_t kBenchmarkRounds = 50;
constexpr double kNanosecondsPerMillisecond = 1'000'000.0;

// A Derived state's rule: the entity is below the world's zero height.
bool BelowZero(const ECS::EntityWorld &world, Entity entity, void *) {
    const auto *transform = world.TryGet<Spatial::WorldTransform>(entity);
    return transform != nullptr && transform->position.y < 0.0;
}

void ShowPositions(Simulation::SimulationRuntime &runtime, Spatial::WorldRegistry &registry) {
    ECS::EntityWorld &world = runtime.Entities();
    Spatial::RegisterWorldComponents(world);
    for (const Core::WorldPosition &position : kPositions) {
        world.Set(world.Create(), Spatial::WorldTransform{position, Spatial::kNoRotation});
    }
    const auto query = world.MakeQuery<const Spatial::WorldTransform>(kQueryName);
    RUNIC_LOG_INFO("RUNIC: ecs demo: {} entities with a world position", query.Count());
    query.Each([&registry](Entity, const Spatial::WorldTransform &transform) {
        const Core::WorldPosition &at = transform.position;
        const auto cell = registry.CellAt(kDemoWorld, at);
        if (cell) {
            RUNIC_LOG_INFO("RUNIC: ecs demo: entity at ({:.2f}, {:.2f}, {:.2f}) is in cell ({}, {}, {})", at.x, at.y,
                           at.z, cell.Value().cell.x, cell.Value().cell.y, cell.Value().cell.z);
        }
    });
    if (const auto rejected = registry.CellAt(kUnknownWorld, kPositions[0]); !rejected) {
        RUNIC_LOG_INFO("RUNIC: ecs demo: world {} rejected: {}", kUnknownWorld.Value(), rejected.GetError().message);
    }
}

void ShowOneFactTwoConsumers(Simulation::SimulationRuntime &runtime) {
    Events::EventBuffer<DemoFact> facts(runtime.EventHub(), kFactBufferName);
    Events::EventReader<DemoFact> first = facts.MakeReader();
    Events::EventReader<DemoFact> second = facts.MakeReader();
    facts.Emit(DemoFact{kFactValue});
    runtime.EventHub().Flush();
    for (const auto &[reader, name] : {std::pair{&first, kFirstConsumer}, std::pair{&second, kSecondConsumer}}) {
        for (const Events::Event<DemoFact> &event : reader->Take()) {
            RUNIC_LOG_INFO("RUNIC: ecs demo: the {} consumer read fact {} (simulation {}, sequence {})", name,
                           event.fact.value, event.id.simulation.Value(), event.id.sequence);
        }
    }
}

StateId Declare(ECS::EntityStates &states, std::string_view name, StateCategory category) {
    StateDeclaration declaration;
    declaration.name = name;
    declaration.description = name;
    declaration.category = category;
    declaration.owner = kOwner;
    if (category == StateCategory::Derived) {
        declaration.condition = &BelowZero;
    }
    return states.Declare(declaration);
}

void ShowStates(Simulation::SimulationRuntime &runtime) {
    ECS::EntityWorld &world = runtime.Entities();
    ECS::EntityStates &states = runtime.States();
    const StateId hot = Declare(states, kStunnedState, StateCategory::HotFlag);
    const StateId relation = Declare(states, kMountedOnState, StateCategory::Relation);
    const StateId content = Declare(states, kQuestSeenState, StateCategory::ContentFlag);
    const StateId value = Declare(states, kChargeState, StateCategory::Value);
    const StateId derived = Declare(states, kBelowZeroState, StateCategory::Derived);

    const Entity rider = world.Create();
    const Entity mount = world.Create();
    world.Set(rider, Spatial::WorldTransform{kPositions[1], Spatial::kNoRotation});
    states.Attach(rider);
    states.Attach(mount);
    states.Set(rider, hot);
    states.SetTarget(rider, relation, mount);
    states.Set(rider, content);
    states.SetValue(rider, value, kDemoValue);
    RUNIC_LOG_INFO("RUNIC: ecs demo: set: hot flag {}, relation {} (target is the mount: {}), content flag {}, value "
                   "{} = {}, derived {}",
                   states.Has(rider, hot), states.Has(rider, relation), states.TargetOf(rider, relation) == mount,
                   states.Has(rider, content), states.Has(rider, value), states.ValueOf(rider, value),
                   states.Has(rider, derived));
    for (const StateId state : {hot, relation, content, value}) {
        states.Clear(rider, state);
    }
    RUNIC_LOG_INFO("RUNIC: ecs demo: cleared: hot flag {}, relation {}, content flag {}, value {}",
                   states.Has(rider, hot), states.Has(rider, relation), states.Has(rider, content),
                   states.Has(rider, value));
}

// Nanoseconds per Set-then-Clear pair, over every entity and round.
template <class Flip> double TimePerOperation(const std::vector<Entity> &entities, Flip flip) {
    const Core::TimePoint start = Core::MonotonicNow();
    for (std::uint32_t round = 0; round < kBenchmarkRounds; ++round) {
        for (const Entity entity : entities) {
            flip(entity);
        }
    }
    const auto elapsed = std::chrono::duration<double, std::nano>(Core::MonotonicNow() - start).count();
    return elapsed / double(entities.size() * kBenchmarkRounds);
}

void ShowBenchmark(Simulation::SimulationRuntime &runtime) {
    ECS::EntityWorld &world = runtime.Entities();
    ECS::EntityStates &states = runtime.States();
    const StateId hot = Declare(states, kBenchmarkHotState, StateCategory::HotFlag);
    const StateId content = Declare(states, kBenchmarkContentState, StateCategory::ContentFlag);
    std::vector<Entity> entities(kBenchmarkEntities);
    for (Entity &entity : entities) {
        entity = world.Create();
        states.Attach(entity);
    }
    const double hotNs = TimePerOperation(entities, [&](Entity entity) {
        states.Set(entity, hot);
        states.Clear(entity, hot);
    });
    const double contentNs = TimePerOperation(entities, [&](Entity entity) {
        states.Set(entity, content);
        states.Clear(entity, content);
    });
    RUNIC_LOG_INFO("RUNIC: ecs demo: {} entities: hot flag set and clear {:.0f} ns ({:.3f} ms per tick), content "
                   "flag set and clear {:.0f} ns ({:.3f} ms per tick)",
                   kBenchmarkEntities, hotNs, hotNs * kBenchmarkEntities / kNanosecondsPerMillisecond, contentNs,
                   contentNs * kBenchmarkEntities / kNanosecondsPerMillisecond);
}

} // namespace

void RunEcsDemo(Simulation::SimulationRuntime &runtime) {
    Spatial::WorldRegistry registry;
    if (const auto registered = registry.Register(kDemoWorld, {kDemoWorldName, Spatial::CoordinateSpace{}});
        !registered) {
        RUNIC_LOG_ERROR("RUNIC: ecs demo: {}", registered.GetError().message);
        return;
    }
    ShowPositions(runtime, registry);
    ShowOneFactTwoConsumers(runtime);
    ShowStates(runtime);
    ShowBenchmark(runtime);
}

} // namespace Runic::Programs
