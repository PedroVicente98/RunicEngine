// A project's scenes and imported assets as the Cooker reads them (ProjectInput.hpp).

#include "ProjectInput.hpp"

#include <format>
#include <map>
#include <utility>

#include "SceneFile.hpp"
#include "SceneValue.hpp"
#include "WorldComponents.hpp"

namespace Runic::Cooker {

namespace {

constexpr std::string_view kPositionField = "position";
constexpr std::string_view kRotationField = "rotation";
constexpr std::size_t kVectorParts = 3;
constexpr std::size_t kQuaternionParts = 4;
constexpr float kUnitScale = 1.0f;

CollisionKind KindOf(Importer::CollisionMeshKind kind) {
    switch (kind) {
    case Importer::CollisionMeshKind::Convex:
        return CollisionKind::ConvexHull;
    case Importer::CollisionMeshKind::Simplified:
        return CollisionKind::Simplified;
    default:
        return CollisionKind::Triangles;
    }
}

InputMesh MeshFrom(const Importer::ImportedMesh &mesh) {
    InputMesh out;
    out.positions = mesh.positions;
    out.normals = mesh.normals;
    out.indices = mesh.indices;
    return out;
}

// A list of numbers, exactly count of them.
Core::Result<std::vector<double>> Numbers(const Scene::SceneValue *value, std::string_view field, std::size_t count) {
    if (value == nullptr) {
        return Core::Fail(std::format("{}: missing", field));
    }
    if (value->GetKind() != Scene::SceneValue::Kind::List || value->Items().size() != count) {
        return Core::Fail(std::format("{}: is not a list of {} numbers", field, count));
    }
    std::vector<double> numbers;
    for (const Scene::SceneValue &item : value->Items()) {
        auto number = item.AsNumber();
        if (!number) {
            return Core::Fail(std::format("{}: {}", field, number.GetError().message));
        }
        numbers.push_back(number.Value());
    }
    return numbers;
}

const Scene::SceneComponentRecord *Record(const Scene::SceneEntityRecord &entity, std::string_view component) {
    for (const Scene::SceneComponentRecord &record : entity.components) {
        if (record.component == component) {
            return &record;
        }
    }
    return nullptr;
}

} // namespace

InputAsset InputAssetFrom(const Importer::ImportedAsset &asset) {
    InputAsset input;
    input.id = asset.id;
    input.name = asset.name;
    input.source = asset.source;
    for (const Importer::ImportedMesh &surface : asset.surfaces) {
        input.surfaces.push_back(MeshFrom(surface));
    }
    for (const Importer::ImportedCollisionMesh &collision : asset.collisionMeshes) {
        input.collisionMeshes.push_back({collision.node, KindOf(collision.kind), MeshFrom(collision.mesh)});
    }
    return input;
}

Core::Result<CookScene> ReadCookScene(std::string_view text, std::string_view file, const Content::ContentId &name,
                                      const Importer::ImportCache &cache, std::vector<std::string> &problems) {
    auto read = Scene::ParseScene(text, file);
    if (!read) {
        return Core::Fail(read.GetError().message);
    }
    for (const Scene::SceneProblem &problem : read.Value().problems) {
        problems.push_back(problem.message);
    }
    const Scene::SceneDocument &document = read.Value().document;
    CookScene scene;
    scene.name = name;
    scene.source = std::string(file);
    if (const auto origin = document.Header(kSceneOriginKey)) {
        auto value = Scene::ParseValue(*origin);
        auto numbers = value ? Numbers(&value.Value(), kSceneOriginKey, kVectorParts)
                             : Core::Result<std::vector<double>>(Core::Fail(value.GetError().message));
        if (!numbers) {
            problems.push_back(std::format("{}: the header's {}", file, numbers.GetError().message));
        } else {
            scene.origin = {numbers.Value()[0], numbers.Value()[1], numbers.Value()[2]};
        }
    }
    std::map<Core::AssetId, bool> loaded;
    for (const Scene::SceneEntityRecord &entity : document.entities) {
        const Scene::SceneComponentRecord *mesh = Record(entity, kRenderMeshComponent);
        if (mesh == nullptr) {
            continue;
        }
        const auto problem = [&](const std::string &what) {
            problems.push_back(std::format("{}:{}: entity {} {}", file, mesh->line, entity.name, what));
        };
        auto meshName = mesh->value.TextField(kRenderMeshMeshField);
        if (!meshName) {
            problem(std::format("has a {} that names no asset: {}", kRenderMeshComponent, meshName.GetError().message));
            continue;
        }
        auto id = Content::ContentId::Parse(meshName.Value());
        const Importer::ImportCache::Entry *entry = id ? cache.Find(id.Value()) : nullptr;
        if (entry == nullptr || entry->kind != Importer::AssetSourceKind::Mesh) {
            problem(std::format("places {}, which is no imported mesh in the cache", meshName.Value()));
            continue;
        }
        InputPlacement placement;
        placement.node = entity.name;
        placement.asset = entry->id;
        if (const Scene::SceneValue *scale = mesh->value.Field(kRenderMeshScaleField)) {
            auto numbers = Numbers(scale, kRenderMeshScaleField, kVectorParts);
            if (!numbers) {
                problem(numbers.GetError().message);
                continue;
            }
            placement.scale = {float(numbers.Value()[0]), float(numbers.Value()[1]), float(numbers.Value()[2])};
        } else {
            placement.scale = Math::Vec3(kUnitScale);
        }
        const Scene::SceneComponentRecord *transform = Record(entity, Spatial::kWorldTransformName);
        if (transform == nullptr) {
            problem(std::format("has a {} and no {}", kRenderMeshComponent, Spatial::kWorldTransformName));
            continue;
        }
        auto position = Numbers(transform->value.Field(kPositionField), kPositionField, kVectorParts);
        auto rotation = Numbers(transform->value.Field(kRotationField), kRotationField, kQuaternionParts);
        if (!position || !rotation) {
            problem(!position ? position.GetError().message : rotation.GetError().message);
            continue;
        }
        const std::vector<double> &p = position.Value();
        const std::vector<double> &r = rotation.Value();
        placement.position =
            Math::Vec3(float(p[0] - scene.origin.x), float(p[1] - scene.origin.y), float(p[2] - scene.origin.z));
        placement.rotation = Math::Quat(float(r[0]), float(r[1]), float(r[2]), float(r[3]));
        if (!loaded.contains(entry->id)) {
            auto asset = cache.LoadAsset(entry->id);
            loaded[entry->id] = asset.HasValue();
            if (!asset) {
                problem(std::format("places {}, whose cache file cannot be read: {}", meshName.Value(),
                                    asset.GetError().message));
                continue;
            }
            scene.assets.push_back(InputAssetFrom(asset.Value()));
        }
        if (loaded.at(entry->id)) {
            scene.placements.push_back(std::move(placement));
        }
    }
    return scene;
}

} // namespace Runic::Cooker
