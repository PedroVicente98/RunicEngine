#pragma once

// IMP-1: a glTF or GLB file into an asset's surfaces and collision meshes (Source/Cache's Importer.cpp calls it).

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "ImportedAssets.hpp"
#include "Result.hpp"
#include "RunicMeta.hpp"

namespace Runic::Importer::Detail {

// What a node's name makes it (Godot's _teststr and _fixstr): visual, collision of a kind, or both.
struct NodeRole {
    std::string name;      // without its suffix and its trailing digits (Blender's .001)
    bool visual = true;    // drawn
    bool suffixed = false; // a collision suffix decides its collision; else the file's preset does
    CollisionMeshKind kind = CollisionMeshKind::Triangles;
};
NodeRole RoleOf(std::string_view nodeName);

struct GltfContents {
    std::vector<ImportedMesh> surfaces;
    std::vector<std::string> surfaceNodes;
    std::vector<ImportedMesh> shadowSurfaces; // one per surface; empty where a surface has none
    std::vector<ImportedCollisionMesh> collisionMeshes;
    std::vector<std::string> problems; // what was skipped, named by node
};

// The default scene's nodes in order, their geometry in the file's space; the preset for nodes without a suffix.
// display names the file in messages.
Core::Result<GltfContents> ImportGltf(const std::filesystem::path &file, std::string_view display,
                                      CollisionPreset preset);

} // namespace Runic::Importer::Detail
