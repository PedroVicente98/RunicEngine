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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp, servers/rendering/rendering_server.cpp; rewritten in Runic types.
#include "Storage/MeshStorage.hpp"

#include "Scene/SceneMath.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>

namespace Runic::Renderer::Detail {

namespace {

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kMeshPositionsName = "mesh positions";
constexpr const char *kMeshNormalsAndTangentsName = "mesh normals and tangents";
constexpr const char *kMeshUvsName = "mesh uvs";
constexpr const char *kMeshIndicesName = "mesh indices";
constexpr const char *kDefaultNormalName = "mesh default normal";
constexpr const char *kDefaultUvName = "mesh default uv";
constexpr const char *kDefaultColorName = "mesh default color";

constexpr std::uint32_t kNormalTangentStride = 4 * sizeof(std::uint16_t);
constexpr std::uint32_t kConstantStride = 0; // one value read by every vertex
constexpr std::uint32_t kPositionBinding = 0;
constexpr std::uint32_t kNormalTangentBinding = 1;
constexpr std::uint32_t kUvBinding = 2;
constexpr std::uint32_t kColorBinding = 3;
constexpr std::uint32_t kAttributeOffset = 0; // each attribute has a buffer of its own
constexpr std::uint32_t kFirstIndex = 0;
constexpr std::size_t kTriangleCorners = 3;
constexpr std::uint32_t kLineCorners = 2;
constexpr std::uint32_t kWhite = 0xFFFFFFFFu; // RGBA8, every channel at its top
constexpr float kUnorm16Max = 65535.0f;
constexpr std::uint16_t kUnorm16Top = 65535;
constexpr std::uint32_t kMaxUint16Vertices = std::numeric_limits<std::uint16_t>::max(); // 16-bit indices
constexpr float kPositiveBinormal = 1.0f;
const Math::Vec3 kDefaultNormal{0.0f, 0.0f, 1.0f};

std::uint16_t Unorm16(float value) {
    return static_cast<std::uint16_t>(std::clamp(value * kUnorm16Max, 0.0f, kUnorm16Max));
}


// The tangent Godot makes for a vertex without one: any vector at right angles to the normal.
Math::Vec4 MadeTangent(const Math::Vec3 &normal) {
    const Math::Vec3 tangent =
        Math::Normalize(Math::Cross(Math::Vec3(normal.z, -normal.x, normal.y), Math::Normalize(normal)));
    return {tangent, kPositiveBinormal};
}

// ARRAY_NORMAL and ARRAY_TANGENT of one vertex: octahedral, 16 bits a component.
std::array<std::uint16_t, 4> EncodeNormalTangent(const Math::Vec3 &normal, const Math::Vec4 &tangent) {
    const Math::Vec2 n = OctahedronEncode(normal);
    const Math::Vec2 t = OctahedronTangentEncode(Math::Vec3(tangent), tangent.w);
    std::uint16_t tx = Unorm16(t.x);
    const std::uint16_t ty = Unorm16(t.y);
    if (tx == 0 && ty == kUnorm16Top) {
        tx = kUnorm16Top; // (0, 1) decodes like (1, 1) but reads as the compressed format
    }
    return {Unorm16(n.x), Unorm16(n.y), tx, ty};
}

} // namespace

// A vertex buffer of values, named for debug tools.
BufferId MeshStorage::CreateVertexBuffer(std::span<const std::uint8_t> bytes, const char *name) {
    const BufferId buffer = m_Device.VertexBufferCreate(static_cast<std::uint32_t>(bytes.size()), bytes);
    if (buffer) {
        m_Device.SetResourceName(buffer, name);
    }
    return buffer;
}

MeshStorage::MeshStorage(RenderDevice &device) : m_Device(device) {
    const std::array<std::uint16_t, 4> normal = EncodeNormalTangent(kDefaultNormal, MadeTangent(kDefaultNormal));
    m_Defaults.normalTangent = CreateVertexBuffer(BytesOf(normal), kDefaultNormalName);
    const std::array<float, 2> uv{};
    m_Defaults.uv = CreateVertexBuffer(BytesOf(uv), kDefaultUvName);
    m_Defaults.color = CreateVertexBuffer(BytesOfValue(kWhite), kDefaultColorName);
}

MeshStorage::~MeshStorage() {
    m_Meshes.Drain([&](Mesh &mesh) {
        for (Surface &surface : mesh.surfaces) {
            FreeSurface(surface);
        }
    });
    for (const BufferId buffer : {m_Defaults.normalTangent, m_Defaults.uv, m_Defaults.color}) {
        if (buffer) {
            m_Device.FreeRid(buffer);
        }
    }
}

void MeshStorage::FreeSurface(Surface &surface) {
    // The index array goes with its index buffer (Godot frees a buffer's dependents).
    for (const BufferId buffer : {surface.positions, surface.normalTangents, surface.uvs, surface.indices}) {
        if (buffer) {
            m_Device.FreeRid(buffer);
        }
    }
    if (!surface.constantColor && surface.colors) {
        m_Device.FreeRid(surface.colors);
    }
}

MeshId MeshStorage::CreateMesh(std::span<const MeshSurfaceData> surfaces) {
    Mesh mesh;
    bool failed = surfaces.empty();
    for (const MeshSurfaceData &data : surfaces) {
        if (failed) {
            break;
        }
        const std::size_t count = data.positions.size();
        const bool arraysAgree = count > 0 && (data.normals.empty() || data.normals.size() == count) &&
                                 (data.tangents.empty() || data.tangents.size() == count) &&
                                 (data.uvs.empty() || data.uvs.size() == count);
        const bool indicesFit =
            std::all_of(data.indices.begin(), data.indices.end(), [&](std::uint32_t i) { return i < count; });
        const std::size_t cornerCount = data.indices.empty() ? count : data.indices.size();
        if (!arraysAgree || !indicesFit || cornerCount % kTriangleCorners != 0) {
            failed = true;
            break;
        }
        Surface surface;
        surface.material = data.material;

        // _surface_set_data, ARRAY_VERTEX: the positions as floats, and their bounds.
        std::vector<float> positions;
        Math::AABB aabb{data.positions[0], Math::Vec3(0.0f)};
        for (const Math::Vec3 &p : data.positions) {
            positions.insert(positions.end(), {p.x, p.y, p.z});
            aabb = aabb.Expanded(p);
        }
        surface.aabb = aabb;
        surface.positions = CreateVertexBuffer(BytesOf(positions), kMeshPositionsName);

        // ARRAY_NORMAL and ARRAY_TANGENT: octahedral, 16 bits a component.
        std::vector<std::uint16_t> normalTangents;
        surface.constantNormal = data.normals.empty();
        const std::size_t encoded = surface.constantNormal ? 1 : count;
        for (std::size_t i = 0; i < encoded; i++) {
            const Math::Vec3 normal = surface.constantNormal ? kDefaultNormal : data.normals[i];
            const Math::Vec4 tangent =
                data.tangents.empty() || surface.constantNormal ? MadeTangent(normal) : data.tangents[i];
            const std::array<std::uint16_t, 4> encodedVertex = EncodeNormalTangent(normal, tangent);
            normalTangents.insert(normalTangents.end(), encodedVertex.begin(), encodedVertex.end());
        }
        surface.normalTangents = CreateVertexBuffer(BytesOf(normalTangents), kMeshNormalsAndTangentsName);

        // ARRAY_TEX_UV.
        std::vector<float> uvs;
        surface.constantUv = data.uvs.empty();
        if (surface.constantUv) {
            uvs = {0.0f, 0.0f};
        }
        for (const Math::Vec2 &uv : data.uvs) {
            uvs.insert(uvs.end(), {uv.x, uv.y});
        }
        surface.uvs = CreateVertexBuffer(BytesOf(uvs), kMeshUvsName);

        // ARRAY_INDEX (the vertices in order when there is none).
        std::vector<std::uint32_t> indices(data.indices.begin(), data.indices.end());
        if (indices.empty()) {
            for (std::uint32_t i = 0; i < count; i++) {
                indices.push_back(i);
            }
        }
        surface.indexCount = static_cast<std::uint32_t>(indices.size());
        surface.vertexCount = static_cast<std::uint32_t>(count);
        surface.colors = m_Defaults.color;
        if (count <= kMaxUint16Vertices) {
            surface.indexFormat = IndexFormat::Uint16;
            const std::vector<std::uint16_t> narrow(indices.begin(), indices.end());
            surface.indices = m_Device.IndexBufferCreate(surface.indexCount, surface.indexFormat, BytesOf(narrow));
        } else {
            surface.indexFormat = IndexFormat::Uint32;
            surface.indices = m_Device.IndexBufferCreate(surface.indexCount, surface.indexFormat, BytesOf(indices));
        }
        if (surface.indices) {
            m_Device.SetResourceName(surface.indices, kMeshIndicesName);
            surface.indexArray = m_Device.IndexArrayCreate(surface.indices, kFirstIndex, surface.indexCount);
        }
        const bool created = surface.positions && surface.normalTangents && surface.uvs && surface.indexArray;
        mesh.surfaces.push_back(surface);
        if (!created) {
            failed = true;
            break;
        }
        mesh.aabb = mesh.surfaces.size() == 1 ? surface.aabb : mesh.aabb.Merged(surface.aabb);
    }
    if (failed) {
        for (Surface &surface : mesh.surfaces) {
            FreeSurface(surface);
        }
        return {};
    }
    return MeshId{m_Meshes.Insert(std::move(mesh))};
}

void MeshStorage::Free(MeshId id) {
    if (std::optional<Mesh> mesh = m_Meshes.Remove(id.value)) {
        for (Surface &surface : mesh->surfaces) {
            FreeSurface(surface);
        }
    }
}

std::vector<VertexAttribute> MeshStorage::SurfaceAttributes(const Surface &surface) {
    const auto attribute = [](std::uint32_t binding, std::uint32_t location, DataFormat format, std::uint32_t stride) {
        VertexAttribute a;
        a.binding = binding;
        a.location = location;
        a.offset = kAttributeOffset;
        a.format = format;
        a.stride = stride;
        return a;
    };
    return {
        attribute(kPositionBinding, kVertexLocation, DataFormat::R32G32B32Sfloat, kPositionStride),
        attribute(kNormalTangentBinding, kNormalTangentLocation, DataFormat::R16G16B16A16Unorm,
                  surface.constantNormal ? kConstantStride : kNormalTangentStride),
        attribute(kUvBinding, kUvLocation, DataFormat::R32G32Sfloat, surface.constantUv ? kConstantStride : kUvStride),
        attribute(kColorBinding, kColorLocation, DataFormat::R8G8B8A8Unorm,
                  surface.constantColor ? kConstantStride : kColorStride),
    };
}

std::uint32_t MeshStorage::PrimitiveCount(const Surface &surface) {
    const std::uint32_t corners = surface.indices ? surface.indexCount : surface.vertexCount;
    return surface.primitive == PrimitiveTopology::Lines ? corners / kLineCorners
                                                         : corners / std::uint32_t(kTriangleCorners);
}

} // namespace Runic::Renderer::Detail
