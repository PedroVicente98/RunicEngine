#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "ContentId.hpp"
#include "PlainIds.hpp"
#include "Result.hpp"

// The .runicmeta beside every imported source (IMP-1; RunicDocs › Scenes, prefabs and the project file: ".runicproject
// and .runicmeta"; World authoring and cooking: "in the asset's .runicmeta import settings, each mesh says which
// collision it generates"). It holds what must outlive the source's name and place: the AssetId, the content name and
// the import settings. JSON, written by the Importer and edited by hand or by the editor:
//
//   {
//     "runicmeta": 1,
//     "id": "00f3a91c2b7d4e10",
//     "name": "engine:test_region/test_region",
//     "kind": "mesh",
//     "mesh": {"collision": "visual_mesh"},
//     "texture": {"compression": "gpu", "platform": "desktop", "high_quality": false, "mipmaps": true,
//                 "normal_map": false, "fix_alpha_border": true}
//   }
//
// Every field but the version, the ID, the name and the kind may be left out: it takes its default. An unknown field
// or a wrong value is an error naming it.
namespace Runic::Importer {

inline constexpr std::string_view kRunicMetaExtension = ".runicmeta";
inline constexpr std::uint32_t kRunicMetaVersion = 1;

enum class AssetSourceKind : std::uint8_t { Mesh, Texture };

// The collision an asset without collision nodes gets (RunicDocs: the mesh itself, a convex hull, a simplified mesh
// or none).
enum class CollisionPreset : std::uint8_t { None, VisualMesh, ConvexHull, SimplifiedMesh };

enum class TextureCompression : std::uint8_t {
    Lossless,      // the decoded pixels, with their mipmaps
    GpuCompressed, // a GPU format (Godot's "VRAM Compressed")
};

// Which GPU formats: Desktop is S3TC and BPTC (Windows, Linux, macOS); Mobile is ETC2 and ASTC.
enum class TexturePlatform : std::uint8_t { Desktop, Mobile };

struct MeshImportSettings {
    CollisionPreset collision = CollisionPreset::VisualMesh;
};

struct TextureImportSettings {
    TextureCompression compression = TextureCompression::GpuCompressed;
    TexturePlatform platform = TexturePlatform::Desktop;
    bool highQuality = false; // BPTC on desktop, ASTC on mobile
    bool mipmaps = true;
    bool normalMap = false;
    bool fixAlphaBorder = true;
};

struct RunicMeta {
    Core::AssetId id;
    Content::ContentId name;
    AssetSourceKind kind = AssetSourceKind::Mesh;
    MeshImportSettings mesh;
    TextureImportSettings texture;
};

std::string_view AssetSourceKindName(AssetSourceKind kind) noexcept;
std::string_view CollisionPresetName(CollisionPreset preset) noexcept;

// The meta a text holds, or the first fault ("<file>: mesh.collision: 'hull' is not none, visual_mesh, convex_hull or
// simplified_mesh").
Core::Result<RunicMeta> ReadRunicMeta(std::string_view text, std::string_view file = {});
// The canonical text: every field, in the order above, two-space indents, a final newline. Reading it gives the meta.
std::string WriteRunicMeta(const RunicMeta &meta);

} // namespace Runic::Importer
