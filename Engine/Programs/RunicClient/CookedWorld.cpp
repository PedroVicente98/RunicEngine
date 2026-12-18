// RunicClient's cooked world (CookedWorld.hpp).
#include "CookedWorld.hpp"

#include <charconv>
#include <format>
#include <map>
#include <string_view>
#include <utility>

#include "AssetCache.hpp"

namespace RunicClient {
namespace {

namespace Assets = Runic::Assets;
namespace Core = Runic::Core;
namespace Physics = Runic::Physics;

constexpr std::string_view kShapeFormat = "engine:cooked_shape_{}_{}";
constexpr std::string_view kColliderShapeFormat = "engine:cooked_collider_{}";
constexpr std::size_t kTriangleCorners = 3;
constexpr std::size_t kVectorParts = 3;
constexpr char kVectorSeparator = ',';

Physics::ShapeDesc ShapeOf(const Assets::CollisionShape &shape, const Assets::CookedCollision *of) {
    switch (shape.kind) {
    case Assets::CollisionShapeKind::Sphere:
        return Physics::SphereShape(shape.radius);
    case Assets::CollisionShapeKind::Capsule:
        return Physics::CapsuleShape(shape.halfHeight, shape.radius);
    case Assets::CollisionShapeKind::Mesh:
        return Physics::MeshShape(of->meshes[shape.mesh].positions, of->meshes[shape.mesh].indices);
    case Assets::CollisionShapeKind::Box:
        break;
    }
    return Physics::BoxShape(shape.halfExtents);
}

} // namespace

Core::Result<CookedWorld> LoadCookedWorld(const std::filesystem::path &folder) {
    Assets::AssetCache cache(folder);
    if (auto opened = cache.Open(); !opened) {
        return opened.GetError();
    }
    CookedWorld world;
    world.folder = folder.generic_string();
    std::map<Core::AssetId, std::size_t> meshIndex; // each mesh loaded once
    for (const Assets::AssetEntry &entry : cache.Catalog().Entries()) {
        if (entry.kind != Assets::AssetKind::Cell) {
            continue;
        }
        auto cell = cache.LoadCell(entry.id);
        if (!cell) {
            return cell.GetError();
        }
        if (world.cells++ == 0) {
            world.origin = cell.Value()->origin;
            world.firstCell = std::string(entry.name.Text());
        }
        const Core::WorldPosition origin = cell.Value()->origin;
        for (const Assets::CellPlacement &placement : cell.Value()->placements) {
            auto [found, added] = meshIndex.try_emplace(placement.mesh, world.meshes.size());
            if (added) {
                auto mesh = cache.LoadMesh(placement.mesh);
                if (!mesh) {
                    return mesh.GetError();
                }
                CookedWorld::Mesh drawn;
                const Assets::AssetEntry *named = cache.Catalog().Find(placement.mesh);
                drawn.name = named != nullptr ? std::string(named->name.Text()) : Assets::AssetIdText(placement.mesh);
                drawn.positions = mesh.Value()->positions;
                drawn.normals = mesh.Value()->normals;
                drawn.indices = mesh.Value()->indices;
                for (std::size_t i = 0; i + kTriangleCorners <= drawn.indices.size(); i += kTriangleCorners) {
                    std::swap(drawn.indices[i + 1], drawn.indices[i + 2]); // counter-clockwise to clockwise
                }
                world.meshes.push_back(std::move(drawn));
            }
            world.placed.push_back({found->second, origin + placement.position, placement.rotation, placement.scale});

            if (!placement.collision.IsValid()) {
                continue;
            }
            auto collision = cache.LoadCollision(placement.collision);
            if (!collision) {
                return collision.GetError();
            }
            const Assets::CookedCollision &shapes = collision.Value().Get();
            for (std::size_t i = 0; i < shapes.shapes.size(); ++i) {
                const Assets::CollisionShape &shape = shapes.shapes[i];
                world.bodies.push_back({std::format(kShapeFormat, Assets::AssetIdText(placement.collision), i),
                                        ShapeOf(shape, &shapes),
                                        origin + (placement.position + placement.rotation * shape.position),
                                        placement.rotation * shape.rotation});
            }
        }
        for (const Assets::CellCollider &collider : cell.Value()->colliders) {
            world.bodies.push_back({std::format(kColliderShapeFormat, Assets::AssetIdText(Core::AssetId(collider.id))),
                                    ShapeOf(collider.shape, nullptr), origin + collider.shape.position,
                                    collider.shape.rotation});
        }
    }
    if (world.cells == 0) {
        return Core::Fail(std::format("{} holds no cell", world.folder));
    }
    return world;
}

std::optional<Runic::Math::Vec3> ParseVector(std::string_view text) {
    float parts[kVectorParts] = {};
    std::size_t start = 0;
    for (std::size_t i = 0; i < kVectorParts; ++i) {
        const std::size_t end = i + 1 == kVectorParts ? text.size() : text.find(kVectorSeparator, start);
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        const auto [at, error] = std::from_chars(text.data() + start, text.data() + end, parts[i]);
        if (error != std::errc() || at != text.data() + end) {
            return std::nullopt;
        }
        start = end + 1;
    }
    return Runic::Math::Vec3(parts[0], parts[1], parts[2]);
}

} // namespace RunicClient
