/**************************************************************************/
/*  importer_mesh.cpp                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/3d/importer_mesh.cpp; rewritten in
// Runic types. LodsAsStored: derived from servers/rendering/rendering_server.cpp
// (mesh_create_surface_data_from_arrays).

// Godot's generate_lods, create_shadow_mesh and optimize_indices, one to one: the same merges, the same calls into
// meshoptimizer (SurfaceTool's function pointers are meshoptimizer's functions, as modules/meshoptimizer sets them),
// the same float arithmetic. The rest of importer_mesh.cpp, and why it is not here, is in ARCHITECTURE.md ›
// ImporterMesh.
#include "ImporterMesh.hpp"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>

#include <meshoptimizer.h>

namespace Runic::Importer {

namespace {

// Godot's CMP_EPSILON and CMP_EPSILON2 are doubles; where Godot compares a float with them, so does this file.
constexpr double kCmpEpsilon = 0.00001;
constexpr double kCmpEpsilon2 = kCmpEpsilon * kCmpEpsilon;
// Godot's (float)Math::PI / 180.0f in deg_to_rad.
constexpr float kDegreesToRadians = float(3.14159265358979323846) / 180.0f;

// generate_lods' constants.
constexpr std::size_t kAttributeCount = 6; // 3 for normal + 3 for color (if present)
constexpr float kAttributeWeight = 1.0f;   // normals always, colours when present
constexpr float kMaxMeshError = 1.0f;      // We only need LODs that can be selected by error threshold.
constexpr unsigned kMinTargetIndices = 12; // min_target_indices
constexpr unsigned kTargetDivisor = 2;     // each level asks for half the triangles
constexpr float kErrorGrowth = 1.5f;       // the cumulative error grows by at least this each level
constexpr float kUselessReduction = 0.75f; // a level keeping this share of the indices or more ends the levels
constexpr unsigned kFourBoneWeights = 4;
constexpr unsigned kEightBoneWeights = 8;
constexpr unsigned kTriangleCorners = 3;

// Godot's Vector3 arithmetic, in its order (no fused multiply-add: the module builds this file without contraction).
float Dot(const Math::Vec3 &a, const Math::Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Math::Vec3 Cross(const Math::Vec3 &a, const Math::Vec3 &b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// Vector3::normalized: zero for a vector that is not finite or has no length; else each component over the length.
Math::Vec3 Normalized(Math::Vec3 v) {
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) {
        return Math::Vec3(0.0f);
    }
    float l = Dot(v, v);
    if (l == 0.0f) {
        return Math::Vec3(0.0f);
    }
    l = std::sqrt(l);
    v.x /= l;
    v.y /= l;
    v.z /= l;
    return v;
}

float DistanceSquared(const Math::Vec2 &a, const Math::Vec2 &b) {
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    return x * x + y * y;
}

// Color::is_equal_approx: each component, alpha included.
bool ColorsClose(const Math::Vec4 &a, const Math::Vec4 &b) {
    return Math::IsEqualApprox(a.x, b.x) && Math::IsEqualApprox(a.y, b.y) && Math::IsEqualApprox(a.z, b.z) &&
           Math::IsEqualApprox(a.w, b.w);
}

// Transform3D::xform.
Math::Vec3 Xform(const BoneTransform &t, const Math::Vec3 &v) {
    return {Dot(t.basis.rows[0], v) + t.origin.x, Dot(t.basis.rows[1], v) + t.origin.y,
            Dot(t.basis.rows[2], v) + t.origin.z};
}

// HashMap<Vector3, ...>: keys equal when every component is (NaN equal to NaN); a zero of either sign and every NaN
// hash alike, as Godot's hash_murmur3_one_real makes them.
struct Vec3Hash {
    static std::uint32_t Bits(float f) {
        if (f == 0.0f) {
            f = 0.0f;
        } else if (std::isnan(f)) {
            f = std::numeric_limits<float>::quiet_NaN();
        }
        return std::bit_cast<std::uint32_t>(f);
    }
    std::size_t operator()(const Math::Vec3 &v) const {
        std::size_t h = Bits(v.x);
        h = h * 31 + Bits(v.y);
        h = h * 31 + Bits(v.z);
        return h;
    }
};

struct Vec3Equal {
    static bool Same(float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }
    bool operator()(const Math::Vec3 &a, const Math::Vec3 &b) const {
        return Same(a.x, b.x) && Same(a.y, b.y) && Same(a.z, b.z);
    }
};

template <typename Value> using Vec3Map = std::unordered_map<Math::Vec3, Value, Vec3Hash, Vec3Equal>;

// A Dictionary of LODs keyed by distance, as create_shadow_mesh builds one and add_surface reads it back: insertion
// order, a repeated distance keeping its place and taking the later list, and an empty list skipped.
std::vector<MeshLod> DictionaryLods(std::vector<MeshLod> lods) {
    std::vector<MeshLod> out;
    for (MeshLod &lod : lods) {
        const auto same = std::find_if(out.begin(), out.end(), [&](const MeshLod &kept) {
            return kept.distance == lod.distance || (std::isnan(kept.distance) && std::isnan(lod.distance));
        });
        if (same != out.end()) {
            same->indices = std::move(lod.indices);
        } else {
            out.push_back(std::move(lod));
        }
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const MeshLod &lod) { return lod.indices.empty(); }),
              out.end());
    return out;
}

// _remap_array: an array of whole elements per vertex, remapped in place and cut to the new vertex count; left as it
// is when its size is not a multiple of the vertex count.
template <typename T>
void RemapArray(std::vector<T> &array, const std::vector<unsigned int> &remap, std::size_t newVertexCount) {
    if (array.empty() || array.size() % remap.size() != 0) {
        return;
    }
    const std::size_t elements = array.size() / remap.size();
    meshopt_remapVertexBuffer(array.data(), array.data(), remap.size(), sizeof(T) * elements, remap.data());
    array.resize(newVertexCount * elements);
}

// _remap_arrays: every array but the indices.
void RemapArrays(MeshSurfaceArrays &arrays, const std::vector<unsigned int> &remap, std::size_t newVertexCount) {
    RemapArray(arrays.positions, remap, newVertexCount);
    RemapArray(arrays.normals, remap, newVertexCount);
    RemapArray(arrays.tangents, remap, newVertexCount);
    RemapArray(arrays.colors, remap, newVertexCount);
    RemapArray(arrays.uvs, remap, newVertexCount);
    RemapArray(arrays.uv2s, remap, newVertexCount);
    RemapArray(arrays.bones, remap, newVertexCount);
    RemapArray(arrays.weights, remap, newVertexCount);
}

} // namespace

void ImporterMesh::OptimizeIndices() {
    for (ImporterSurface &surface : surfaces) {
        std::vector<std::uint32_t> &indices = surface.arrays.indices;
        const std::size_t indexCount = indices.size();
        const std::size_t vertexCount = surface.arrays.positions.size();
        if (indexCount == 0) {
            continue;
        }

        // Optimize indices for vertex cache to establish final triangle order.
        meshopt_optimizeVertexCache(indices.data(), indices.data(), indexCount, vertexCount);
        for (MeshLod &lod : surface.lods) {
            meshopt_optimizeVertexCache(lod.indices.data(), lod.indices.data(), lod.indices.size(), vertexCount);
        }

        // Concatenate indices for all LODs in the order of coarse->fine; this establishes the effective order of
        // vertices, and is important to optimize for vertex fetch (all GPUs) and shading (Mali GPUs).
        std::vector<std::uint32_t> mergedIndices;
        for (std::size_t j = surface.lods.size(); j-- > 0;) {
            mergedIndices.insert(mergedIndices.end(), surface.lods[j].indices.begin(), surface.lods[j].indices.end());
        }
        mergedIndices.insert(mergedIndices.end(), indices.begin(), indices.end());

        // Generate remap array that establishes optimal vertex order according to the order of indices above.
        std::vector<unsigned int> remap(vertexCount);
        const std::size_t newVertexCount =
            meshopt_optimizeVertexFetchRemap(remap.data(), mergedIndices.data(), mergedIndices.size(), vertexCount);

        // We need to remap all vertex and index arrays in lockstep according to the remap.
        meshopt_remapIndexBuffer(indices.data(), indices.data(), indexCount, remap.data());
        for (MeshLod &lod : surface.lods) {
            meshopt_remapIndexBuffer(lod.indices.data(), lod.indices.data(), lod.indices.size(), remap.data());
        }
        RemapArrays(surface.arrays, remap, newVertexCount);
        for (MeshSurfaceArrays &shape : surface.blendShapes) {
            RemapArrays(shape, remap, newVertexCount);
        }
    }
    if (shadowMesh_) {
        shadowMesh_->OptimizeIndices();
    }
}

Core::Result<void> ImporterMesh::GenerateLods(float normalMergeAngle, std::span<const BoneTransform> boneTransforms) {
    for (ImporterSurface &surface : surfaces) {
        surface.lods.clear();
        const MeshSurfaceArrays &arrays = surface.arrays;
        std::vector<Math::Vec3> vertices = arrays.positions;
        const std::vector<std::uint32_t> &indices = arrays.indices;
        std::vector<Math::Vec3> normals = arrays.normals;
        const std::size_t indexCount = indices.size();
        const std::size_t vertexCount = vertices.size();

        if (indexCount == 0) {
            continue; // no lods if no indices
        }
        if (indexCount % kTriangleCorners != 0) {
            return Core::Fail("ImporterMesh::generate_lods: Indexed triangle meshes MUST have an index array with a "
                              "size that is a multiple of 3, but got " +
                              std::to_string(indexCount) + " indices. Cannot generate LODs for this invalid mesh.");
        }

        if (normals.empty()) {
            normals.resize(indexCount);
            for (std::size_t j = 0; j < indexCount; j += kTriangleCorners) {
                const Math::Vec3 &v0 = vertices[indices[j + 0]];
                const Math::Vec3 &v1 = vertices[indices[j + 1]];
                const Math::Vec3 &v2 = vertices[indices[j + 2]];
                const Math::Vec3 n = Normalized(Cross(v0 - v2, v0 - v1));
                normals[j + 0] = n;
                normals[j + 1] = n;
                normals[j + 2] = n;
            }
        }
        // Godot reads these normals per vertex though it made them per index: past the indices it reads past its
        // array; here that is an error.
        if (normals.size() < vertexCount) {
            return Core::Fail("ImporterMesh::generate_lods: fewer normals than vertices");
        }

        const bool deformable = !arrays.bones.empty() || !blendShapes.empty();

        if (!arrays.bones.empty() && !arrays.weights.empty() && !boneTransforms.empty()) {
            // Apply bone transforms to regular surface.
            const unsigned boneWeightLength = surface.eightBoneWeights ? kEightBoneWeights : kFourBoneWeights;
            for (std::size_t j = 0; j < vertexCount; j++) {
                Math::Vec3 transformed(0.0f);
                for (unsigned w = 0; w < boneWeightLength; w++) {
                    const std::int32_t bone = arrays.bones[j * boneWeightLength + w];
                    const float weight = arrays.weights[j * boneWeightLength + w];
                    if (weight < FLT_EPSILON) {
                        continue;
                    }
                    if (bone < 0 || std::size_t(bone) >= boneTransforms.size()) {
                        return Core::Fail("ImporterMesh::generate_lods: bone " + std::to_string(bone) +
                                          " is outside the " + std::to_string(boneTransforms.size()) +
                                          " bone transforms");
                    }
                    transformed += Xform(boneTransforms[std::size_t(bone)], arrays.positions[j]) * weight;
                }
                vertices[j] = transformed;
            }
        }

        const float normalMergeThreshold = std::cos(normalMergeAngle * kDegreesToRadians);

        Vec3Map<std::vector<std::pair<std::uint32_t, std::uint32_t>>> uniqueVertices;
        std::vector<std::uint32_t> vertexRemap;
        std::vector<std::uint32_t> vertexInverseRemap;
        std::vector<Math::Vec3> mergedVertices;
        std::vector<Math::Vec3> mergedNormals;
        std::vector<int> mergedNormalsCounts;
        const bool hasUvs = !arrays.uvs.empty();
        const bool hasUv2s = !arrays.uv2s.empty();
        const bool hasTangents = !arrays.tangents.empty();
        const bool hasColors = !arrays.colors.empty();

        for (std::uint32_t j = 0; j < vertexCount; j++) {
            const Math::Vec3 &v = vertices[j];
            const Math::Vec3 &n = normals[j];

            const auto found = uniqueVertices.find(v);
            if (found != uniqueVertices.end()) {
                const std::vector<std::pair<std::uint32_t, std::uint32_t>> &closeVerts = found->second;

                bool merged = false;
                for (const auto &[first, second] : closeVerts) {
                    const bool uvsClose =
                        !hasUvs || double(DistanceSquared(arrays.uvs[j], arrays.uvs[second])) < kCmpEpsilon2;
                    const bool uv2sClose =
                        !hasUv2s || double(DistanceSquared(arrays.uv2s[j], arrays.uv2s[second])) < kCmpEpsilon2;
                    const bool tangentAligned =
                        !hasTangents || (arrays.tangents[j].w < 0) == (arrays.tangents[second].w < 0);
                    const bool normalsClose = Dot(normals[second], n) > normalMergeThreshold;
                    const bool colorClose = !hasColors || ColorsClose(arrays.colors[j], arrays.colors[second]);
                    if (uvsClose && uv2sClose && normalsClose && tangentAligned && colorClose) {
                        vertexRemap.push_back(first);
                        mergedNormals[first] += normals[second];
                        mergedNormalsCounts[first]++;
                        merged = true;
                        break;
                    }
                }

                if (!merged) {
                    const auto count = std::uint32_t(mergedVertices.size());
                    uniqueVertices[v].emplace_back(count, j);
                    vertexInverseRemap.push_back(j);
                    mergedVertices.push_back(v);
                    vertexRemap.push_back(count);
                    mergedNormals.push_back(normals[j]);
                    mergedNormalsCounts.push_back(1);
                }
            } else {
                const auto count = std::uint32_t(mergedVertices.size());
                uniqueVertices[v].emplace_back(count, j);
                vertexInverseRemap.push_back(j);
                mergedVertices.push_back(v);
                vertexRemap.push_back(count);
                mergedNormals.push_back(normals[j]);
                mergedNormalsCounts.push_back(1);
            }
        }

        std::vector<std::uint32_t> mergedIndices(indexCount);
        for (std::size_t j = 0; j < indexCount; j++) {
            mergedIndices[j] = vertexRemap[indices[j]];
        }

        const std::size_t mergedVertexCount = mergedVertices.size();
        for (std::size_t j = 0; j < mergedVertexCount; j++) {
            const auto count = float(mergedNormalsCounts[j]);
            mergedNormals[j].x /= count;
            mergedNormals[j].y /= count;
            mergedNormals[j].z /= count;
        }

        const float scale =
            meshopt_simplifyScale(&mergedVertices[0].x, mergedVertexCount, sizeof(float) * kTriangleCorners);

        float attributeWeights[kAttributeCount] = {};
        // Give some weight to normal preservation
        attributeWeights[0] = attributeWeights[1] = attributeWeights[2] = kAttributeWeight;
        // Give some weight to colors but only if present to avoid redundant computations during simplification
        if (hasColors) {
            attributeWeights[3] = attributeWeights[4] = attributeWeights[5] = kAttributeWeight;
        }

        std::vector<float> mergedAttributes(mergedVertexCount * kAttributeCount, 0.0f);
        for (std::size_t j = 0; j < mergedVertexCount; ++j) {
            mergedAttributes[j * kAttributeCount + 0] = mergedNormals[j].x;
            mergedAttributes[j * kAttributeCount + 1] = mergedNormals[j].y;
            mergedAttributes[j * kAttributeCount + 2] = mergedNormals[j].z;
            if (hasColors) {
                const std::uint32_t rj = vertexInverseRemap[j];
                mergedAttributes[j * kAttributeCount + 3] = arrays.colors[rj].x;
                mergedAttributes[j * kAttributeCount + 4] = arrays.colors[rj].y;
                mergedAttributes[j * kAttributeCount + 5] = arrays.colors[rj].z;
            }
        }

        std::vector<std::uint32_t> currentIndices(mergedIndices);
        float currentError = 0.0f;
        bool allowPrune = true;

        while (currentIndices.size() > kMinTargetIndices * 2) {
            const std::size_t currentIndexCount = currentIndices.size();
            const std::size_t targetIndexCount = std::max<std::size_t>(
                ((currentIndexCount / kTriangleCorners) / kTargetDivisor) * kTriangleCorners, kMinTargetIndices);

            std::vector<std::uint32_t> newIndices(currentIndexCount);

            unsigned options = meshopt_SimplifySparse; // Does not change appearance, but speeds up later iterations.
            // Lock geometric boundary in case the mesh is composed of multiple material subsets.
            options |= meshopt_SimplifyLockBorder;
            if (allowPrune) {
                // Remove small disconnected components.
                options |= meshopt_SimplifyPrune;
            }
            if (deformable) {
                // Improves appearance of deformable objects after deformation by using more regular tessellation.
                options |= meshopt_SimplifyRegularize;
            }

            float stepError = 0.0f;
            const std::size_t newIndexCount = meshopt_simplifyWithAttributes(
                newIndices.data(), currentIndices.data(), currentIndexCount, &mergedVertices[0].x, mergedVertexCount,
                sizeof(float) * kTriangleCorners, mergedAttributes.data(), sizeof(float) * kAttributeCount,
                attributeWeights, kAttributeCount, nullptr, targetIndexCount, kMaxMeshError, options, &stepError);

            if (newIndexCount == 0 && allowPrune) {
                // If the best result the simplifier could arrive at with pruning enabled is 0 triangles, there might
                // still be an opportunity to reduce the number of triangles further *without* completely decimating
                // the mesh: retry without pruning for one more, slightly lower, level.
                allowPrune = false;
                continue;
            }

            // Accumulate error over iterations: on coarse LODs the step error may shrink, so the error grows by a
            // factor each level, monotonic and strictly increasing, which limits the switching (pop) distance.
            currentError = std::max(currentError * kErrorGrowth, stepError);

            newIndices.resize(newIndexCount);
            currentIndices = newIndices;

            if (newIndexCount == 0 || float(newIndexCount) >= float(currentIndexCount) * kUselessReduction) {
                break;
            }
            if (currentError > kMaxMeshError) {
                break;
            }

            // Remap the LOD indices back to the original vertex array.
            for (std::uint32_t &index : newIndices) {
                index = vertexInverseRemap[index];
            }

            MeshLod lod;
            lod.distance = float(std::max(double(currentError * scale), kCmpEpsilon2));
            lod.indices = std::move(newIndices);
            surface.lods.push_back(std::move(lod));
        }

        // Godot's sort is an insertion sort up to 16 levels, so stable as this one; LOD distances only tie at zero
        // error.
        std::stable_sort(surface.lods.begin(), surface.lods.end(),
                         [](const MeshLod &l, const MeshLod &r) { return l.distance < r.distance; });
    }
    return {};
}

Core::Result<void> ImporterMesh::CreateShadowMesh() {
    shadowMesh_.reset();

    // no shadow mesh for blendshapes
    if (!blendShapes.empty()) {
        return {};
    }
    // no shadow mesh for skeletons
    for (const ImporterSurface &surface : surfaces) {
        if (!surface.arrays.bones.empty() || !surface.arrays.weights.empty()) {
            return {};
        }
    }

    shadowMesh_ = std::make_unique<ImporterMesh>();

    for (const ImporterSurface &surface : surfaces) {
        std::vector<std::uint32_t> vertexRemap;
        std::vector<Math::Vec3> newVertices;
        const std::vector<Math::Vec3> &vertices = surface.arrays.positions;
        const std::size_t vertexCount = vertices.size();
        {
            Vec3Map<std::uint32_t> uniqueVertices;
            for (const Math::Vec3 &v : vertices) {
                const auto found = uniqueVertices.find(v);
                if (found != uniqueVertices.end()) {
                    vertexRemap.push_back(found->second);
                } else {
                    const auto count = std::uint32_t(uniqueVertices.size());
                    uniqueVertices[v] = count;
                    vertexRemap.push_back(count);
                    newVertices.push_back(v);
                }
            }
        }

        ImporterSurface shadow;
        shadow.arrays.positions = std::move(newVertices);
        shadow.name = surface.name;
        shadow.eightBoneWeights = surface.eightBoneWeights;

        const auto remapped = [&](const std::vector<std::uint32_t> &source,
                                  std::vector<std::uint32_t> &target) -> Core::Result<void> {
            target.resize(source.size());
            for (std::size_t k = 0; k < source.size(); k++) {
                if (source[k] >= vertexCount) {
                    return Core::Fail("ImporterMesh::create_shadow_mesh: index " + std::to_string(source[k]) +
                                      " is past the " + std::to_string(vertexCount) + " vertices");
                }
                target[k] = vertexRemap[source[k]];
            }
            return {};
        };
        if (!surface.arrays.indices.empty()) {
            if (auto done = remapped(surface.arrays.indices, shadow.arrays.indices); !done) {
                return done;
            }
            // Make sure the same LODs as the full version are used.
            // This makes it more coherent between rendered model and its shadows.
            std::vector<MeshLod> lods;
            for (const MeshLod &lod : surface.lods) {
                MeshLod remappedLod;
                remappedLod.distance = lod.distance;
                if (auto done = remapped(lod.indices, remappedLod.indices); !done) {
                    return done;
                }
                lods.push_back(std::move(remappedLod));
            }
            shadow.lods = DictionaryLods(std::move(lods));
        }
        shadowMesh_->surfaces.push_back(std::move(shadow));
    }
    return {};
}

std::vector<MeshLod> LodsAsStored(std::span<const MeshLod> lods, std::size_t indexCount) {
    // The Dictionary keyed by distance: a repeated key takes the later list; the keys sorted.
    std::map<float, const MeshLod *> byDistance;
    for (const MeshLod &lod : lods) {
        if (!std::isnan(lod.distance)) {
            byDistance[lod.distance] = &lod;
        }
    }
    std::vector<MeshLod> stored;
    for (const auto &[distance, lod] : byDistance) {
        if (distance <= 0.0f || lod->indices.empty() || lod->indices.size() >= indexCount) {
            continue;
        }
        stored.push_back(*lod);
    }
    return stored;
}

} // namespace Runic::Importer
