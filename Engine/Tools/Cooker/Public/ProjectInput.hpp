#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "ContentId.hpp"
#include "CookInput.hpp"
#include "ImportedAssets.hpp"
#include "Importer.hpp"
#include "Result.hpp"

// A project's scenes and imported assets as the Cooker reads them (COOK-1): the assets the Importer left in
// Build/Cache, and the placements of a .runicscene.
//
// A placement is an entity with the record that names an imported asset and, beside it, its world transform:
//
//   rock_1 {
//     engine.world_transform: {position: [12, 0, -4], rotation: [1, 0, 0, 0]}
//     engine.render_mesh: {mesh: "engine:test_region/test_region", scale: [-1, 1, 1]}
//   }
//
// The rotation is w, x, y, z, as the RunicEditor saves it. The scale is left out for 1, 1, 1; a negative one mirrors.
// The scene's header may give its 64-bit origin (origin = [x, y, z]); positions are relative to it. engine.render_mesh
// is the record slice 12 decided (awaiting the owner): CORE-4's RenderMesh component is slice 29's.
namespace Runic::Cooker {

inline constexpr std::string_view kRenderMeshComponent = "engine:render_mesh";
inline constexpr std::string_view kRenderMeshMeshField = "mesh";
inline constexpr std::string_view kRenderMeshScaleField = "scale";
inline constexpr std::string_view kSceneOriginKey = "origin";

// An imported asset as the Cooker reads it: its surfaces, and its collision meshes with what each cooks into.
InputAsset InputAssetFrom(const Importer::ImportedAsset &asset);

// A scene's text into a CookScene named name, with every asset its placements name loaded from the cache. Fails when
// the text is no scene; a placement that cannot be read (an unknown asset, a malformed record) is a problem, named by
// the scene file and the entity, and is left out.
Core::Result<CookScene> ReadCookScene(std::string_view text, std::string_view file, const Content::ContentId &name,
                                      const Importer::ImportCache &cache, std::vector<std::string> &problems);

} // namespace Runic::Cooker
