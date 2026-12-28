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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp, servers/rendering/rendering_server.cpp; rewritten in Runic types.
// Godot's MeshStorage for the scene renderer (REN-3), with the surface packing of
// RenderingServer::mesh_create_surface_data_from_arrays (uncompressed format): positions as three floats, the normal
// and tangent as octahedral 16-bit pairs in one RGBA16 attribute, uvs as two floats, indices in 16 bits when the
// vertices fit. A missing normal, uv or color array reads a constant (stride 0) as Godot's default vertex buffers do; a
// missing tangent is made from the normal as Godot makes it. Colors (REN-4, the debug layer's) are RGBA8 UNORM as Godot
// packs ARRAY_COLOR; a surface may draw lines and may have no index array. Skins, blend shapes, lods and uv2 arrive
// with what uses them.

#include "AABB.hpp"
#include "RenderDevice.hpp"
#include "SceneTypes.hpp"
#include "Storage/HandlePool.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace Runic::Renderer::Detail {

class MeshStorage {
  public:
    // The scene shader's vertex input locations (scene_forward_clustered.glsl).
    static constexpr std::uint32_t kVertexLocation = 0;
    static constexpr std::uint32_t kNormalTangentLocation = 1;
    static constexpr std::uint32_t kColorLocation = 3;
    static constexpr std::uint32_t kUvLocation = 4;
    static constexpr std::uint32_t kPositionStride = 3 * sizeof(float);
    static constexpr std::uint32_t kColorStride = 4 * sizeof(std::uint8_t);
    static constexpr std::uint32_t kUvStride = 2 * sizeof(float);

    struct Surface {
        BufferId positions;          // R32G32B32 floats
        BufferId normalTangents;     // R16G16B16A16 UNORM: the normal's octahedral xy, the tangent's
        BufferId uvs;                // R32G32 floats
        BufferId colors;             // R8G8B8A8 UNORM
        bool constantNormal = false; // one value for every vertex (stride 0)
        bool constantUv = false;
        bool constantColor = true; // the default white
        PrimitiveTopology primitive = PrimitiveTopology::Triangles;
        BufferId indices; // none: the vertices in order
        IndexArrayId indexArray; // the whole of indices (Godot's surface index_array)
        IndexFormat indexFormat = IndexFormat::Uint16;
        std::uint32_t indexCount = 0;
        std::uint32_t vertexCount = 0;
        Math::AABB aabb;
        MaterialId material;
    };
    struct Mesh {
        std::vector<Surface> surfaces;
        Math::AABB aabb;
    };

    explicit MeshStorage(RenderDevice &device);
    ~MeshStorage();
    MeshStorage(const MeshStorage &) = delete;
    MeshStorage &operator=(const MeshStorage &) = delete;

    // Fails (none) for a surface without positions, with arrays of other lengths, or with indices past
    // its vertices or not whole triangles.
    MeshId CreateMesh(std::span<const MeshSurfaceData> surfaces);
    const Mesh *GetMesh(MeshId id) const { return m_Meshes.Get(id.value); }
    void Free(MeshId id);

    // The vertex attributes a surface's four buffers give, at bindings 0 to 3 in this order (Godot's
    // _mesh_surface_generate_version_for_input_mask trims them to a shader's inputs).
    static std::vector<VertexAttribute> SurfaceAttributes(const Surface &surface);
    // The primitives a surface draws (Godot's render info counts them).
    static std::uint32_t PrimitiveCount(const Surface &surface);

    // Godot's default vertex buffers (stride 0): the +Z normal with its made tangent, the zero uv and
    // white. Surfaces made elsewhere (the debug layer's) read them; nothing frees them but the storage.
    struct DefaultStreams {
        BufferId normalTangent;
        BufferId uv;
        BufferId color;
    };
    const DefaultStreams &Defaults() const { return m_Defaults; }

  private:
    void FreeSurface(Surface &surface);
    BufferId CreateVertexBuffer(std::span<const std::uint8_t> bytes, const char *name);

    RenderDevice &m_Device;
    HandlePool<Mesh> m_Meshes;
    DefaultStreams m_Defaults;
};

} // namespace Runic::Renderer::Detail
