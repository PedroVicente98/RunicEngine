#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ContentId.hpp"
#include "CookedFormats.hpp"
#include "Math.hpp"
#include "PlainIds.hpp"
#include "WorldSpace.hpp"

// What the Cooker reads (COOK-1; RunicDocs › World authoring and cooking: "the Cooker reads geometry from the
// Importer's output instead of running a second importer"). ProjectInput.hpp fills it from a project: the assets the
// Importer left in Build/Cache (their surfaces and collision meshes) and the placements a .runicscene holds. The
// Cooker parses no glTF. Positions are metres, y up: assets in their own space, placements relative to the scene's
// origin, which is a world position in 64 bits.

namespace Runic::Cooker {

// What a collision mesh cooks into (RunicDocs › World authoring and cooking › How collision is marked: the mesh
// itself, a convex hull, a simplified mesh; "none" is an asset with no collision mesh).
enum class CollisionKind : std::uint8_t {
    Triangles,  // the mesh itself: rocks and buildings modelled to be walked on, and -col and -colonly nodes
    ConvexHull, // not cooked yet: Physics has no convex shape (a warning; the cook goes on without it)
    Simplified, // the mesh simplified by meshoptimizer, then cooked as triangles
};

// Triangles: three indices each, counter-clockwise seen from the outside; normals per vertex or
// none.
struct InputMesh {
    std::vector<Math::Vec3> positions;
    std::vector<Math::Vec3> normals;
    std::vector<std::uint32_t> indices;
};

// One collision mesh of an asset: the node it came from and what it cooks into.
struct InputCollisionMesh {
    std::string node;
    CollisionKind kind = CollisionKind::Triangles;
    InputMesh mesh; // in the asset's own space
};

// An asset as the Importer left it in Build/Cache (ProjectInput.hpp turns an ImportedAsset into one).
struct InputAsset {
    Core::AssetId id;                // from its .runicmeta
    Content::ContentId name;         // from its .runicmeta: engine:test_region/test_region
    std::string source;              // the source file: Content/TestRegion/test_region.glb
    std::vector<InputMesh> surfaces; // the visual mesh, in the asset's own space
    std::vector<InputCollisionMesh> collisionMeshes; // none: no collision
};

// An asset placed in the scene: the entity that places it, and its pose relative to the scene's origin. A negative
// scale mirrors it: it gets a collision of its own, its triangles turned so they still face out.
struct InputPlacement {
    std::string node; // the entity's name in the scene: test_rock_2
    Core::AssetId asset;
    Math::Vec3 position{0.0f};
    Math::Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Math::Vec3 scale{1.0f};
};

// A box, sphere or capsule placed on its own, relative to the scene's origin.
struct InputCollider {
    std::string node;
    Assets::CollisionShape shape; // its pose relative to the scene's origin; never a mesh
};

// One scene: it cooks into one cell around its origin (64 m cells are COOK-3's).
struct CookScene {
    Content::ContentId name; // engine:world/test_region
    std::string source;      // World/test_region.runicscene
    Core::WorldPosition origin;
    std::vector<InputAsset> assets;
    std::vector<InputPlacement> placements;
    std::vector<InputCollider> colliders;
};

} // namespace Runic::Cooker
