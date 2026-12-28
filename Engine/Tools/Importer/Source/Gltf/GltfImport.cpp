/**************************************************************************/
/*  resource_importer_scene.cpp                                           */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), editor/import/3d/resource_importer_scene.cpp; rewritten in
// Runic types. Unused-vertex removal: derived from modules/gltf/gltf_document.cpp (_parse_meshes). IMP-1: a glTF or GLB
// file into an asset — the default scene's nodes walked with their transforms through fastgltf, each triangle mesh put
// in the asset's space; collision welded and put in vertex-cache order by meshoptimizer. What is derived from Godot is
// the reading of node names: the characters its glTF import replaces in them (Node::validate_node_name), then _teststr
// and _fixstr and the suffixes its scene import tests, in its order. IMP-4: a visual node's surfaces as Godot's import
// hands them to ImporterMesh (unused vertices dropped, nothing welded, clockwise corners), then _generate_meshes'
// steps: generate_lods, create_shadow_mesh, optimize_indices; then back to counter-clockwise, the LODs as an ArrayMesh
// stores them.

#include "GltfImport.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <optional>
#include <utility>

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <meshoptimizer.h>

namespace Runic::Importer::Detail {

namespace {

constexpr std::size_t kTriangleCorners = 3;
constexpr char kSuffixAnywhere = '$';
constexpr std::array<char, 2> kSuffixSeparators = {'-', '_'};
// Godot's validate_node_name: these become '_'.
constexpr std::string_view kInvalidNodeCharacters = ".:@/\"%";
constexpr char kReplacement = '_';
// The last character _teststr strips besides digits and '_': anything up to a space.
constexpr unsigned char kLastBlank = 32;

constexpr std::string_view kColOnly = "colonly";
constexpr std::string_view kConvColOnly = "convcolonly";
constexpr std::string_view kCol = "col";
constexpr std::string_view kConvCol = "convcol";
constexpr std::string_view kRunicCol = "rcol"; // RunicDocs keeps -rcol as -col's alias

constexpr std::string_view kPosition = "POSITION";
constexpr std::string_view kNormal = "NORMAL";
constexpr std::string_view kTexcoord = "TEXCOORD_0";

std::string Lowercase(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return out;
}

bool TrailingNoise(char c) {
    const auto u = static_cast<unsigned char>(c);
    return std::isdigit(u) != 0 || u <= kLastBlank || c == '_';
}

// The name without trailing digits, blanks and '_' (Blender's .001, after '.' became '_').
std::string_view Trimmed(std::string_view name) {
    while (!name.empty() && TrailingNoise(name.back())) {
        name.remove_suffix(1);
    }
    return name;
}

// Godot's _teststr.
bool HasSuffix(std::string_view name, std::string_view suffix) {
    const std::string lower = Lowercase(Trimmed(name));
    if (lower.find(std::string(1, kSuffixAnywhere) + std::string(suffix)) != std::string::npos) {
        return true;
    }
    for (const char separator : kSuffixSeparators) {
        const std::string ending = std::string(1, separator) + std::string(suffix);
        if (lower.size() >= ending.size() && lower.compare(lower.size() - ending.size(), ending.size(), ending) == 0) {
            return true;
        }
    }
    return false;
}

// Godot's _fixstr, without the trailing digits it keeps: the name without its suffix.
std::string WithoutSuffix(std::string_view name, std::string_view suffix) {
    std::string trimmed(Trimmed(name));
    const std::string lower = Lowercase(trimmed);
    const std::string anywhere = std::string(1, kSuffixAnywhere) + std::string(suffix);
    if (const std::size_t at = lower.find(anywhere); at != std::string::npos) {
        trimmed.erase(at, anywhere.size());
        return std::string(Trimmed(trimmed));
    }
    trimmed.resize(trimmed.size() - suffix.size() - 1);
    return std::string(Trimmed(trimmed));
}

std::string ValidNodeName(std::string_view name) {
    std::string out(name);
    for (char &c : out) {
        if (kInvalidNodeCharacters.find(c) != std::string_view::npos) {
            c = kReplacement;
        }
    }
    return out;
}

Math::Mat4 ToMat4(const fastgltf::math::fmat4x4 &m) {
    Math::Mat4 out;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            out[column][row] = m.col(column)[row];
        }
    }
    return out;
}

// A primitive's triangles in the asset's space; nothing for a primitive without positions.
std::optional<ImportedMesh> PrimitiveMesh(const fastgltf::Asset &asset, const fastgltf::Primitive &primitive,
                                          const Math::Mat4 &transform) {
    const auto position = primitive.findAttribute(kPosition);
    if (position == primitive.attributes.end()) {
        return std::nullopt;
    }
    ImportedMesh mesh;
    const fastgltf::Accessor &positions = asset.accessors[position->accessorIndex];
    mesh.positions.resize(positions.count);
    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
        asset, positions, [&](fastgltf::math::fvec3 p, std::size_t i) {
            mesh.positions[i] = Math::TransformPoint(transform, Math::Vec3(p.x(), p.y(), p.z()));
        });
    if (const auto normal = primitive.findAttribute(kNormal); normal != primitive.attributes.end()) {
        const Math::Mat3 normalMatrix = Math::Transpose(Math::Inverse(Math::Mat3(transform)));
        // A transform that does not turn normals leaves them as the file has them, as Godot's import does.
        const bool turns = normalMatrix != Math::Mat3(1.0f);
        const fastgltf::Accessor &normals = asset.accessors[normal->accessorIndex];
        mesh.normals.resize(normals.count);
        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
            asset, normals, [&](fastgltf::math::fvec3 n, std::size_t i) {
                const Math::Vec3 read(n.x(), n.y(), n.z());
                if (!turns) {
                    mesh.normals[i] = read;
                    return;
                }
                const Math::Vec3 turned = normalMatrix * read;
                const float length = Math::Length(turned);
                mesh.normals[i] = length > 0.0f ? turned / length : turned;
            });
    }
    if (const auto texcoord = primitive.findAttribute(kTexcoord); texcoord != primitive.attributes.end()) {
        const fastgltf::Accessor &uvs = asset.accessors[texcoord->accessorIndex];
        mesh.uvs.resize(uvs.count);
        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
            asset, uvs, [&](fastgltf::math::fvec2 uv, std::size_t i) { mesh.uvs[i] = Math::Vec2(uv.x(), uv.y()); });
    }
    if (primitive.indicesAccessor) {
        const fastgltf::Accessor &indices = asset.accessors[*primitive.indicesAccessor];
        mesh.indices.resize(indices.count);
        fastgltf::copyFromAccessor<std::uint32_t>(asset, indices, mesh.indices.data());
    } else {
        mesh.indices.resize(mesh.positions.size());
        for (std::size_t i = 0; i < mesh.indices.size(); ++i) {
            mesh.indices[i] = std::uint32_t(i);
        }
    }
    mesh.indices.resize(mesh.indices.size() - mesh.indices.size() % kTriangleCorners);
    // A mirroring transform turns the triangles inside out: reverse each one.
    const Math::Vec3 x(transform[0]);
    const Math::Vec3 y(transform[1]);
    const Math::Vec3 z(transform[2]);
    if (Math::Dot(x, Math::Cross(y, z)) < 0.0f) { // the determinant of its 3x3 part
        for (std::size_t i = 0; i < mesh.indices.size(); i += kTriangleCorners) {
            std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
        }
    }
    return mesh;
}

// Welded (equal vertices merged) and in vertex-cache order, through meshoptimizer: collision only (IMP-1).
ImportedMesh Welded(ImportedMesh mesh) {
    std::vector<meshopt_Stream> streams = {{mesh.positions.data(), sizeof(Math::Vec3), sizeof(Math::Vec3)}};
    if (!mesh.normals.empty()) {
        streams.push_back({mesh.normals.data(), sizeof(Math::Vec3), sizeof(Math::Vec3)});
    }
    if (!mesh.uvs.empty()) {
        streams.push_back({mesh.uvs.data(), sizeof(Math::Vec2), sizeof(Math::Vec2)});
    }
    std::vector<unsigned int> remap(mesh.positions.size());
    const std::size_t vertices = meshopt_generateVertexRemapMulti(
        remap.data(), mesh.indices.data(), mesh.indices.size(), mesh.positions.size(), streams.data(), streams.size());
    ImportedMesh out;
    out.indices.resize(mesh.indices.size());
    meshopt_remapIndexBuffer(out.indices.data(), mesh.indices.data(), mesh.indices.size(), remap.data());
    const auto remapStream = [&](auto &source, auto &target) {
        if (source.empty()) {
            return;
        }
        target.resize(vertices);
        meshopt_remapVertexBuffer(target.data(), source.data(), source.size(), sizeof(source[0]), remap.data());
    };
    remapStream(mesh.positions, out.positions);
    remapStream(mesh.normals, out.normals);
    remapStream(mesh.uvs, out.uvs);
    meshopt_optimizeVertexCache(out.indices.data(), out.indices.data(), out.indices.size(), vertices);
    return out;
}

// Godot's glTF import: the vertices no index uses dropped, the rest in their order.
ImportedMesh WithoutUnusedVertices(ImportedMesh mesh) {
    constexpr std::uint32_t kUnused = ~std::uint32_t(0);
    std::vector<std::uint32_t> remap(mesh.positions.size(), kUnused);
    for (const std::uint32_t index : mesh.indices) {
        remap[index] = 0;
    }
    std::uint32_t kept = 0;
    for (std::uint32_t &slot : remap) {
        if (slot != kUnused) {
            slot = kept++;
        }
    }
    if (kept == mesh.positions.size()) {
        return mesh;
    }
    const auto compact = [&](auto &values) {
        if (values.empty()) {
            return;
        }
        for (std::size_t i = 0; i < remap.size(); ++i) {
            if (remap[i] != kUnused) {
                values[remap[i]] = values[i];
            }
        }
        values.resize(kept);
    };
    compact(mesh.positions);
    compact(mesh.normals);
    compact(mesh.uvs);
    for (std::uint32_t &index : mesh.indices) {
        index = remap[index];
    }
    return mesh;
}

// Each triangle's second and third corners swapped: between Runic's counter-clockwise triangles and the clockwise ones
// Godot's import works on.
std::vector<std::uint32_t> OtherCorners(std::vector<std::uint32_t> indices) {
    for (std::size_t i = 0; i + 2 < indices.size(); i += kTriangleCorners) {
        std::swap(indices[i + 1], indices[i + 2]);
    }
    return indices;
}

ImporterSurface GodotSurface(ImportedMesh mesh) {
    ImporterSurface surface;
    surface.arrays.positions = std::move(mesh.positions);
    surface.arrays.normals = std::move(mesh.normals);
    surface.arrays.uvs = std::move(mesh.uvs);
    surface.arrays.indices = OtherCorners(std::move(mesh.indices));
    return surface;
}

// A surface as the asset stores it: counter-clockwise, its LODs as Godot's ArrayMesh keeps them.
ImportedMesh StoredSurface(const ImporterSurface &surface) {
    ImportedMesh mesh;
    mesh.positions = surface.arrays.positions;
    mesh.normals = surface.arrays.normals;
    mesh.uvs = surface.arrays.uvs;
    mesh.indices = OtherCorners(surface.arrays.indices);
    for (MeshLod &lod : LodsAsStored(surface.lods, surface.arrays.indices.size())) {
        lod.indices = OtherCorners(std::move(lod.indices));
        mesh.lods.push_back(std::move(lod));
    }
    return mesh;
}

// One node's primitives as one mesh (for collision): positions and indices only.
void Append(ImportedMesh &into, const ImportedMesh &mesh) {
    const auto base = std::uint32_t(into.positions.size());
    into.positions.insert(into.positions.end(), mesh.positions.begin(), mesh.positions.end());
    for (const std::uint32_t index : mesh.indices) {
        into.indices.push_back(base + index);
    }
}

std::string_view PrimitiveTypeName(fastgltf::PrimitiveType type) {
    switch (type) {
    case fastgltf::PrimitiveType::Points:
        return "points";
    case fastgltf::PrimitiveType::Lines:
        return "lines";
    case fastgltf::PrimitiveType::LineLoop:
        return "a line loop";
    case fastgltf::PrimitiveType::LineStrip:
        return "a line strip";
    case fastgltf::PrimitiveType::TriangleStrip:
        return "a triangle strip";
    case fastgltf::PrimitiveType::TriangleFan:
        return "a triangle fan";
    default:
        return "triangles";
    }
}

CollisionMeshKind PresetKind(CollisionPreset preset) {
    switch (preset) {
    case CollisionPreset::ConvexHull:
        return CollisionMeshKind::Convex;
    case CollisionPreset::SimplifiedMesh:
        return CollisionMeshKind::Simplified;
    default:
        return CollisionMeshKind::Triangles;
    }
}

} // namespace

NodeRole RoleOf(std::string_view nodeName) {
    // Godot's order among the collision suffixes: -colonly and -convcolonly first, then -col and -convcol. Godot 4.8
    // tests -occ, -occonly and -navmesh before them (occluders and navigation meshes, not imported here); no name can
    // end in both, so the order among these stays.
    const std::string name = ValidNodeName(nodeName);
    NodeRole role;
    role.name = std::string(Trimmed(name));
    struct Rule {
        std::string_view suffix;
        bool visual;
        CollisionMeshKind kind;
    };
    constexpr bool kVisual = true;
    constexpr bool kCollisionOnly = false;
    constexpr std::array<Rule, 5> kRules = {{
        {kColOnly, kCollisionOnly, CollisionMeshKind::Triangles},
        {kConvColOnly, kCollisionOnly, CollisionMeshKind::Convex},
        {kCol, kVisual, CollisionMeshKind::Triangles},
        {kRunicCol, kVisual, CollisionMeshKind::Triangles},
        {kConvCol, kVisual, CollisionMeshKind::Convex},
    }};
    for (const Rule &rule : kRules) {
        if (HasSuffix(name, rule.suffix)) {
            role.name = WithoutSuffix(name, rule.suffix);
            role.visual = rule.visual;
            role.suffixed = true;
            role.kind = rule.kind;
            break;
        }
    }
    return role;
}

Core::Result<GltfContents> ImportGltf(const std::filesystem::path &file, std::string_view display,
                                      CollisionPreset preset) {
    const std::string where(display);
    auto data = fastgltf::GltfDataBuffer::FromPath(file);
    if (data.error() != fastgltf::Error::None) {
        return Core::Fail(where + ": " + std::string(fastgltf::getErrorMessage(data.error())));
    }
    fastgltf::Parser parser;
    auto loaded = parser.loadGltf(data.get(), file.parent_path(), fastgltf::Options::LoadExternalBuffers);
    if (loaded.error() != fastgltf::Error::None) {
        return Core::Fail(where + ": " + std::string(fastgltf::getErrorMessage(loaded.error())));
    }
    const fastgltf::Asset &asset = loaded.get();
    if (asset.scenes.empty()) {
        return Core::Fail(where + ": no scene");
    }
    const std::size_t scene = asset.defaultScene.value_or(0);
    GltfContents contents;
    fastgltf::iterateSceneNodes(
        asset, scene, fastgltf::math::fmat4x4(),
        [&](const fastgltf::Node &node, const fastgltf::math::fmat4x4 &matrix) {
            if (!node.meshIndex) {
                return;
            }
            const std::string nodeName(node.name);
            const NodeRole role = RoleOf(nodeName);
            const Math::Mat4 transform = ToMat4(matrix);
            ImportedMesh collision;
            ImporterMesh visual;
            for (const fastgltf::Primitive &primitive : asset.meshes[*node.meshIndex].primitives) {
                if (primitive.type != fastgltf::PrimitiveType::Triangles) {
                    contents.problems.push_back(where + ": node '" + nodeName +
                                                "': " + std::string(PrimitiveTypeName(primitive.type)) +
                                                ", not triangles: skipped");
                    continue;
                }
                std::optional<ImportedMesh> mesh = PrimitiveMesh(asset, primitive, transform);
                if (!mesh) {
                    contents.problems.push_back(where + ": node '" + nodeName +
                                                "': a primitive without positions: skipped");
                    continue;
                }
                Append(collision, Welded(*mesh));
                if (role.visual) {
                    visual.surfaces.push_back(GodotSurface(WithoutUnusedVertices(std::move(*mesh))));
                }
            }
            if (!visual.surfaces.empty()) {
                // _generate_meshes with the scene import's defaults: LODs and shadow meshes on, no skin pose.
                const auto problem = [&](const Core::Result<void> &step) {
                    if (!step) {
                        contents.problems.push_back(where + ": node '" + nodeName + "': " + step.GetError().message);
                    }
                };
                problem(visual.GenerateLods(kDefaultLodNormalMergeAngle));
                problem(visual.CreateShadowMesh());
                visual.OptimizeIndices();
                const ImporterMesh *shadow = visual.ShadowMesh();
                for (std::size_t i = 0; i < visual.surfaces.size(); ++i) {
                    contents.surfaces.push_back(StoredSurface(visual.surfaces[i]));
                    contents.surfaceNodes.push_back(role.name);
                    const bool hasShadow = shadow != nullptr && i < shadow->surfaces.size();
                    contents.shadowSurfaces.push_back(hasShadow ? StoredSurface(shadow->surfaces[i]) : ImportedMesh{});
                }
            }
            if (collision.indices.empty()) {
                return;
            }
            if (role.suffixed) {
                contents.collisionMeshes.push_back({role.name, role.kind, Welded(std::move(collision))});
            } else if (preset != CollisionPreset::None) {
                contents.collisionMeshes.push_back({role.name, PresetKind(preset), Welded(std::move(collision))});
            }
        });
    return contents;
}

} // namespace Runic::Importer::Detail
