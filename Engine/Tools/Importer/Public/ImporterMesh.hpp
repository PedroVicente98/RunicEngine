#pragma once
/**************************************************************************/
/*  importer_mesh.h                                                       */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/3d/importer_mesh.h; rewritten in Runic types.
// LodsAsStored: derived from servers/rendering/rendering_server.cpp (mesh_create_surface_data_from_arrays).

// ImporterMesh (IMP-4): the mesh an import works on before it is stored, and the three steps Godot's scene import runs
// on it, in this order: GenerateLods, CreateShadowMesh, OptimizeIndices. Its surfaces hold Godot's surface arrays as
// Runic vectors; what ImporterMesh does with the rest of Godot's API (materials, the ArrayMesh, collision, navigation,
// lightmaps, merging) is in ARCHITECTURE.md › ImporterMesh.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Basis.hpp"
#include "Math.hpp"
#include "Result.hpp"

namespace Runic::Importer {

// One level of detail: a coarser index list over its surface's own vertices. distance is Godot's LOD::distance, the
// simplifier's error times the mesh's scale: the size, in the mesh's units, of the detail the level gives up (the
// RenderingServer stores it as edge_length). A surface keeps its levels finest first.
struct MeshLod {
    float distance = 0.0f;
    std::vector<std::uint32_t> indices;
};

// Godot's surface arrays (Mesh::ARRAY_*), each per vertex or empty: positions, normals, tangents (x, y, z and the
// binormal's sign in w), colours, uvs, uv2s, bones and weights (four per vertex, or eight with eightBoneWeights), and
// three indices per triangle.
struct MeshSurfaceArrays {
    std::vector<Math::Vec3> positions;
    std::vector<Math::Vec3> normals;
    std::vector<Math::Vec4> tangents;
    std::vector<Math::Vec4> colors;
    std::vector<Math::Vec2> uvs;
    std::vector<Math::Vec2> uv2s;
    std::vector<std::int32_t> bones;
    std::vector<float> weights;
    std::vector<std::uint32_t> indices;
};

// One surface: triangles (the Importer takes no other primitive), its blend shapes' arrays (one per name in the
// mesh's blendShapes, positions at least), its levels of detail and its name.
struct ImporterSurface {
    MeshSurfaceArrays arrays;
    std::vector<MeshSurfaceArrays> blendShapes;
    std::vector<MeshLod> lods;
    std::string name;
    bool eightBoneWeights = false; // Godot's Mesh::ARRAY_FLAG_USE_8_BONE_WEIGHTS
};

// A bone's pose: the rows of its basis and its origin, as Godot's Transform3D.
struct BoneTransform {
    Math::Basis basis;
    Math::Vec3 origin{0.0f};
};

// Godot's default normal merge angle for LODs, in degrees (the scene import's lods/normal_merge_angle).
inline constexpr float kDefaultLodNormalMergeAngle = 20.0f;

class ImporterMesh {
  public:
    std::vector<ImporterSurface> surfaces;
    std::vector<std::string> blendShapes;

    // Godot's generate_lods: per triangle surface, vertices merged by position, normal angle, uvs, tangent sign and
    // colour, then halved by meshoptimizer's simplifier again and again while the result stays useful; skinned
    // vertices are posed by boneTransforms first. Replaces each surface's LODs. Fails, as Godot's does, on a surface
    // whose index count is not a multiple of three or a bone outside boneTransforms, leaving the surfaces before it
    // done.
    Core::Result<void> GenerateLods(float normalMergeAngle = kDefaultLodNormalMergeAngle,
                                    std::span<const BoneTransform> boneTransforms = {});
    // Godot's create_shadow_mesh: per surface, positions alone, equal positions welded, with the same LODs; none for a
    // mesh with blend shapes, bones or weights. Fails on an index past the vertices, leaving the shadow mesh partly
    // made.
    Core::Result<void> CreateShadowMesh();
    // Godot's optimize_indices: per triangle surface, the indices and every LOD in vertex-cache order, then the
    // vertices in the order the LODs (coarsest first) and the indices first use them, unused ones dropped; blend shapes
    // follow, and the shadow mesh is optimized too.
    void OptimizeIndices();

    const ImporterMesh *ShadowMesh() const { return shadowMesh_.get(); }

  private:
    std::unique_ptr<ImporterMesh> shadowMesh_;
};

// A surface's LODs as Godot keeps them once the mesh is stored (ArrayMesh::add_surface_from_arrays, through a
// Dictionary keyed by distance into the RenderingServer): sorted by distance, a repeated distance keeping its last
// list, and a level skipped when its distance is not above zero, it is empty or it is not smaller than the surface's
// indexCount.
std::vector<MeshLod> LodsAsStored(std::span<const MeshLod> lods, std::size_t indexCount);

} // namespace Runic::Importer
