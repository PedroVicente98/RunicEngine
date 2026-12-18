#pragma once

// Slice 12 (COOK-1, IMP-1): a folder runic-cook wrote, as RunicClient draws and walks it. Every cell's placements
// become meshes drawn through Runic::Renderer in their render cells (DebugSceneLayer) and static bodies of their
// cooked collision (WalkSceneLayer); the cells' colliders become bodies too. Until WORLD-3 and COOK-3 (slice 45) turn
// cells into entities, the program reads them itself, as RunicServer's --cooked does.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Math.hpp"
#include "PhysicsShapes.hpp"
#include "Result.hpp"
#include "WorldSpace.hpp"

namespace RunicClient {

struct CookedWorld {
    // A cooked mesh in the renderer's winding (clockwise seen from the front: each cooked triangle reversed).
    struct Mesh {
        std::string name;
        std::vector<Runic::Math::Vec3> positions;
        std::vector<Runic::Math::Vec3> normals;
        std::vector<std::uint32_t> indices;
    };
    // A placement of a mesh: where, turned and scaled (a negative scale mirrors).
    struct Placed {
        std::size_t mesh = 0;
        Runic::Core::WorldPosition position;
        Runic::Math::Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        Runic::Math::Vec3 scale{1.0f};
    };
    // A static body: a shape of a placement's cooked collision, or a collider.
    struct Body {
        std::string shapeName; // shared by every body of the same shape
        Runic::Physics::ShapeDesc shape;
        Runic::Core::WorldPosition position;
        Runic::Math::Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    };

    std::string folder;
    std::string firstCell;             // its content name
    Runic::Core::WorldPosition origin; // the first cell's: the spawn point is relative to it
    std::uint32_t cells = 0;
    std::vector<Mesh> meshes;
    std::vector<Placed> placed;
    std::vector<Body> bodies;
};

// Every cell of the folder's catalog, with the meshes and collisions their placements name. Fails for a folder that
// is no cook, holds no cell, or names a file it lacks.
Runic::Core::Result<CookedWorld> LoadCookedWorld(const std::filesystem::path &folder);

// "x,y,z" as three floats (--cooked-spawn), or nothing.
std::optional<Runic::Math::Vec3> ParseVector(std::string_view text);

} // namespace RunicClient
