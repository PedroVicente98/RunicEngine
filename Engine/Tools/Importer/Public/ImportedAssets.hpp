#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "ContentId.hpp"
#include "Image.hpp"
#include "ImporterMesh.hpp"
#include "Math.hpp"
#include "PlainIds.hpp"
#include "Result.hpp"
#include "RunicMeta.hpp"

// What the Importer writes into Build/Cache and the Cooker reads (IMP-1): an imported mesh asset with its collision
// sources, and an imported texture. Each file follows the Assets file rule (a header with a magic, a version, the
// payload's size and its 64-bit FNV-1a checksum; little-endian; checked before it is trusted) and carries the import's
// stamp, so an import can tell whether its source changed without reading the rest.
namespace Runic::Importer {

inline constexpr std::string_view kImportedAssetExtension = ".runicimport";
inline constexpr std::string_view kImportedTextureExtension = ".runictexture";

// Triangles: three indices each, counter-clockwise seen from the outside. Normals and uvs per vertex, or none. A visual
// surface has its levels of detail, finest first, as Godot 4.8's import makes them (IMP-4); collision has none.
struct ImportedMesh {
    std::vector<Math::Vec3> positions;
    std::vector<Math::Vec3> normals;
    std::vector<Math::Vec2> uvs;
    std::vector<std::uint32_t> indices;
    std::vector<MeshLod> lods;
};

enum class CollisionMeshKind : std::uint8_t {
    Triangles,  // -col, -colonly, or the preset VisualMesh: the triangles themselves
    Convex,     // -convcol, -convcolonly, or the preset ConvexHull: their convex hull
    Simplified, // the preset SimplifiedMesh: the Cooker simplifies them (meshoptimizer)
};

struct ImportedCollisionMesh {
    std::string node; // the glTF node it came from, without its suffix (Blender's .001 too)
    CollisionMeshKind kind = CollisionMeshKind::Triangles;
    ImportedMesh mesh;
};

// One imported glTF: its visual surfaces and its collision in the asset's own space (metres, y up), in the scene's
// node order. A visual node without a suffix gives collision by the file's preset; a suffixed node by its suffix.
struct ImportedAsset {
    Core::AssetId id;
    Content::ContentId name;
    std::string source; // the source's path in the project: Content/TestRegion/test_region.glb
    std::vector<ImportedMesh> surfaces;
    std::vector<std::string> surfaceNodes; // the node of each surface, without its suffix
    // Godot's shadow mesh, one per surface: its positions alone, equal ones welded, with its LODs (IMP-4); empty when
    // the asset has none.
    std::vector<ImportedMesh> shadowSurfaces;
    std::vector<ImportedCollisionMesh> collisionMeshes;
};

struct ImportedTexture {
    Core::AssetId id;
    Content::ContentId name;
    std::string source;
    bool srgb = true; // colour; false for a normal map and linear data
    Core::Image image;
};

std::vector<std::uint8_t> WriteImportedAsset(const ImportedAsset &asset, std::uint64_t stamp);
Core::Result<ImportedAsset> ReadImportedAsset(std::span<const std::uint8_t> bytes);
std::vector<std::uint8_t> WriteImportedTexture(const ImportedTexture &texture, std::uint64_t stamp);
Core::Result<ImportedTexture> ReadImportedTexture(std::span<const std::uint8_t> bytes);
// The stamp in a cache file's header, after checking the header; the payload is not read.
Core::Result<std::uint64_t> PeekImportStamp(std::span<const std::uint8_t> bytes);

} // namespace Runic::Importer
