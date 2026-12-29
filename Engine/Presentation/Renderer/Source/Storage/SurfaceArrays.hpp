#pragma once
/**************************************************************************/
/*  rendering_server.cpp                                                  */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_server.cpp, servers/rendering/rendering_server_types.h; rewritten in Runic types.
// Godot's mesh arrays and its surface packing: the part of the RenderingServer (rendering_server.cpp) the mesh storage
// needs, as RunicDocs › Godot port map says of the server (the logic a technique needs comes with it), with
// rendering_server_types.h's SurfaceData and MeshInfo. Godot's Array of mesh arrays is SurfaceArrays: one array per
// RSE::ArrayType, each none (Godot's NIL) or one of the packed arrays Godot's mesh code takes, converted between them
// as Godot's Variant converts them (D113). Godot's Dictionary of LODs is SurfaceLods, a map from the distance to the
// indices, ordered as Godot sorts its keys. Godot's Transform3D is a Math::Mat4 (SceneMath's convention), its Vector4 a
// Math::Vec4, its Error a Core::Result with Godot's text. The RenderingServer functions that reach the storage
// (mesh_add_surface_from_arrays, mesh_surface_get_arrays, mesh_surface_get_lods, mesh_surface_get_blend_shape_arrays)
// take the storage (Godot's RSG::mesh_storage). Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Color.hpp"
#include "Math.hpp"
#include "RenderingServerEnums.hpp"
#include "Result.hpp"
#include "Rid.hpp"
#include "ShaderValue.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace Runic::Renderer::Detail {

class RendererMeshStorage;

// One of Godot's mesh arrays, as a Variant holds it: none (NIL), or one of the packed arrays a mesh array takes
// (PackedByteArray, PackedInt32Array, PackedFloat32Array, PackedFloat64Array, PackedVector2Array, PackedVector3Array,
// PackedColorArray).
using SurfaceArray =
    std::variant<std::monostate, std::vector<std::uint8_t>, std::vector<std::int32_t>, std::vector<float>,
                 std::vector<double>, std::vector<Math::Vec2>, std::vector<Math::Vec3>, std::vector<Color>>;
// Godot's Array of mesh arrays: one per RSE::ArrayType (ARRAY_MAX of them, as Godot requires).
using SurfaceArrays = std::array<SurfaceArray, RSE::ARRAY_MAX>;
// Godot's Dictionary of LODs: a distance (the LOD's edge length) to its indices, keys in Godot's sorted order.
using SurfaceLods = std::map<float, std::vector<std::int32_t>>;

// The Variant::Type of what a mesh array holds (NIL for none).
ShaderValue::Type GetArrayType(const SurfaceArray &array);

// Godot's RenderingServerTypes::SurfaceData: a surface as the mesh storage packs it.
struct SurfaceData {
    RSE::PrimitiveType primitive = RSE::PRIMITIVE_MAX;

    std::uint64_t format = RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION;
    std::vector<std::uint8_t> vertexData;    // Vertex, Normal, Tangent (change with skinning, blendshape).
    std::vector<std::uint8_t> attributeData; // Color, UV, UV2, Custom0-3.
    std::vector<std::uint8_t> skinData;      // Bone index, Bone weight.
    std::uint32_t vertexCount = 0;
    std::vector<std::uint8_t> indexData;
    std::uint32_t indexCount = 0;

    Math::AABB aabb;
    struct LOD {
        float edgeLength = 0.0f;
        std::vector<std::uint8_t> indexData;
    };
    std::vector<LOD> lods;
    std::vector<Math::AABB> boneAabbs;

    // Transforms used in runtime bone AABBs compute.
    // Since bone AABBs is saved in Mesh space, but bones is in Skeleton space.
    Math::Mat4 meshToSkeletonXform{1.0f};

    std::vector<std::uint8_t> blendShapeData;

    Math::Vec4 uvScale{0.0f};

    Core::Rid material;
};

// Godot's RenderingServerTypes::MeshInfo: a mesh's buffers, as mesh_debug_usage lists them.
struct MeshInfo {
    Core::Rid mesh;
    std::string path;
    std::uint32_t vertexBufferSize = 0;
    std::uint32_t attributeBufferSize = 0;
    std::uint32_t skinBufferSize = 0;
    std::uint32_t indexBufferSize = 0;
    std::uint32_t blendShapeBufferSize = 0;
    std::uint32_t lodIndexBuffersSize = 0;
    std::uint64_t vertexCount = 0;
};

// Godot's element sizes per mesh array, which the packing (mesh_surface_make_offsets_from_format) and the mesh storage
// (mesh_add_surface's check, _mesh_surface_generate_vertex_format) share.
namespace MeshFormat {
// A vertex count up to which indices are 16 bits.
inline constexpr int kIndex16VertexLimit = 1 << 16;
inline constexpr int kVertex2dFloats = 2;
inline constexpr int kVertex3dFloats = 3;
inline constexpr int kOctahedralSize = 4;   // a normal or a tangent: two 16-bit octahedral coordinates
inline constexpr int kColorSize = 4;        // RGBA8
inline constexpr int kCompressedUvSize = 4; // two 16-bit values
inline constexpr int kUvSize = 8;           // two floats
// Godot's fmtsize: each custom format's size in bytes.
inline constexpr std::uint32_t kCustomFormatSizes[RSE::ARRAY_CUSTOM_MAX] = {4, 4, 4, 8, 4, 8, 12, 16};
} // namespace MeshFormat

// Godot's SMALL_VEC2 and SMALL_VEC3: the size a surface's bounds keep at least.
inline const Math::Vec2 kSmallVec2{Math::kEpsilon, Math::kEpsilon};
inline const Math::Vec3 kSmallVec3{Math::kEpsilon, Math::kEpsilon, Math::kEpsilon};

// Godot's _surface_set_data: writes arrays into the vertex, attribute, skin and index arrays at the format's offsets
// and strides, with the surface's bounds, its bones' bounds and the uv scale of a compressed surface.
Core::Result<void> SurfaceSetData(const SurfaceArrays &arrays, std::uint64_t format, const std::uint32_t *offsets,
                                  std::uint32_t vertexStride, std::uint32_t normalStride, std::uint32_t attribStride,
                                  std::uint32_t skinStride, std::vector<std::uint8_t> &vertexArray,
                                  std::vector<std::uint8_t> &attribArray, std::vector<std::uint8_t> &skinArray,
                                  int vertexArrayLen, std::vector<std::uint8_t> &indexArray, int indexArrayLen,
                                  Math::AABB &aabb, std::vector<Math::AABB> &boneAabb, Math::Vec4 &uvScale);

// Godot's mesh_surface_get_format_*: where an array starts, and each buffer's stride, for a format.
std::uint32_t MeshSurfaceGetFormatOffset(std::uint64_t format, int vertexLen, int arrayIndex);
std::uint32_t MeshSurfaceGetFormatVertexStride(std::uint64_t format, int vertexLen);
std::uint32_t MeshSurfaceGetFormatNormalTangentStride(std::uint64_t format, int vertexLen);
std::uint32_t MeshSurfaceGetFormatAttributeStride(std::uint64_t format, int vertexLen);
std::uint32_t MeshSurfaceGetFormatSkinStride(std::uint64_t format, int vertexLen);
std::uint32_t MeshSurfaceGetFormatIndexStride(std::uint64_t format, int vertexLen);

// Godot's mesh_surface_make_offsets_from_format: offsets holds RSE::ARRAY_MAX values.
void MeshSurfaceMakeOffsetsFromFormat(std::uint64_t format, int vertexLen, int indexLen, std::uint32_t *offsets,
                                      std::uint32_t &vertexElementSize, std::uint32_t &normalElementSize,
                                      std::uint32_t &attribElementSize, std::uint32_t &skinElementSize);

// Godot's mesh_create_surface_data_from_arrays: arrays (and the blend shapes' and the LODs) packed into a surface of
// the current format version. compressFormat holds the flags and custom formats (Godot's p_compress_format).
Core::Result<void> MeshCreateSurfaceDataFromArrays(SurfaceData *surfaceData, RSE::PrimitiveType primitive,
                                                   const SurfaceArrays &arrays,
                                                   std::span<const SurfaceArrays> blendShapes = {},
                                                   const SurfaceLods &lods = {}, std::uint64_t compressFormat = 0);

// Godot's _get_array_from_surface and mesh_create_arrays_from_surface_data: a packed surface back into arrays.
SurfaceArrays GetArrayFromSurface(std::uint64_t format, std::span<const std::uint8_t> vertexData,
                                  std::span<const std::uint8_t> attribData, std::span<const std::uint8_t> skinData,
                                  int vertexLen, std::span<const std::uint8_t> indexData, int indexLen,
                                  const Math::AABB &aabb, const Math::Vec4 &uvScale);
SurfaceArrays MeshCreateArraysFromSurfaceData(const SurfaceData &data);

// The RenderingServer's functions that reach the storage (Godot's RSG::mesh_storage).
void MeshAddSurfaceFromArrays(RendererMeshStorage &storage, Core::Rid mesh, RSE::PrimitiveType primitive,
                              const SurfaceArrays &arrays, std::span<const SurfaceArrays> blendShapes = {},
                              const SurfaceLods &lods = {}, std::uint64_t compressFormat = 0);
SurfaceArrays MeshSurfaceGetArrays(RendererMeshStorage &storage, Core::Rid mesh, int surface);
SurfaceLods MeshSurfaceGetLods(RendererMeshStorage &storage, Core::Rid mesh, int surface);
std::vector<SurfaceArrays> MeshSurfaceGetBlendShapeArrays(RendererMeshStorage &storage, Core::Rid mesh, int surface);

// Godot's warn_on_surface_upgrade and surface_upgrade_callback (statics of the RenderingServer in editor builds, kept
// by the mesh storage here: no globals), and whether its once-only warning was given (Godot's WARN_PRINT_ONCE_ED keeps
// a static; its editor notification is the log's warning here, as every Godot warning is).
struct SurfaceUpgrade {
    bool warnOnSurfaceUpgrade = true;
    void (*surfaceUpgradeCallback)() = nullptr;
    bool warningShown = false;
};

// Godot's fix_surface_compatibility (kept while DISABLE_DEPRECATED is off, its default): a surface of format version 1
// (interleaved positions) moved to the current version.
void FixSurfaceCompatibility(SurfaceData &surface, const std::string &path, SurfaceUpgrade &upgrade);

} // namespace Runic::Renderer::Detail
