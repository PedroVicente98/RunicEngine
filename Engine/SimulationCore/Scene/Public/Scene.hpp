#pragma once

// Scenes into an ECS world and back (SCENE-1; RunicDocs › Scenes, prefabs and the project file). Instantiation creates
// one entity per entity of the scene, gives it Scene's own component (its stable ID and name) and its components
// through their codecs, and hands every other section to its handler. Capture writes a world back: the entities that
// carry a SceneEntity, in stable-ID order, their components in name order, the sections as their handlers write them
// or as they were. An entity with no SceneEntity gets one (the next stable ID, a name from it), so it keeps its ID
// from then on.
//
// The completeness test: loading and saving returns the same file, and simulating from the copy gives the same result
// as simulating from the original. Scene instances with overrides, ServerOnly and ClientOnly tags, script parameters,
// versions with migrations and the streaming policy are part of SCENE-1's format, each wired when its consumer
// arrives.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Entity.hpp"
#include "EntityWorld.hpp"
#include "SceneCodecs.hpp"
#include "SceneFile.hpp"
#include "SceneSections.hpp"

namespace Runic::Scene {

inline constexpr std::string_view kSceneEntityName = "engine:scene_entity";
// The name a captured entity gets when it had none: "entity_<stable ID>".
inline constexpr std::string_view kUnnamedEntityPrefix = "entity_";

// What Scene keeps on every entity of a scene: the ID that survives saves, renames and regeneration, and the name.
struct SceneEntity {
    std::uint64_t stableId = 0;
    std::string name;
};

// Registers SceneEntity in a world (before instantiating into it).
void RegisterSceneComponents(ECS::EntityWorld &world);

struct InstantiateResult {
    std::vector<ECS::Entity> entities; // in the scene's order
    // A component with no codec or a value its codec refused (the entity is made without it), a section that fails
    // its handler, a section no handler reads (kept as it is).
    std::vector<SceneProblem> problems;
};

InstantiateResult InstantiateScene(const SceneDocument &scene, ECS::EntityWorld &world,
                                   const SceneComponentCodecs &codecs, const SceneSectionRegistry &sections);

struct CaptureResult {
    SceneDocument document;
    // A component the world has but no codec saves, named once per component.
    std::vector<SceneProblem> problems;
};

// Writes the world into a scene: base gives the header, next_id and the sections to keep (the scene the world was
// instantiated from, or an empty document for a new one).
CaptureResult CaptureScene(ECS::EntityWorld &world, const SceneComponentCodecs &codecs,
                           const SceneSectionRegistry &sections, const SceneDocument &base);

} // namespace Runic::Scene
