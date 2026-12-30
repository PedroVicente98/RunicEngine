/**************************************************************************/
/*  node_3d_editor_gizmos.cpp                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), editor/scene/3d/node_3d_editor_gizmos.cpp (EditorNode3DGizmoPlugin::create_material), scene/resources/immediate_mesh.cpp; rewritten in Runic types.
// The scene renderer's debug layer (REN-4): Core's DebugGeometry drawn as Godot draws its editor gizmos. Each batch's
// lines and triangles are a mesh of the mesh storage with one surface, made each frame as Godot's ImmediateMesh makes
// its surface (positions as floats, Core's packed colors as RGBA8 attributes), rewritten in place while its vertex
// count stays (mesh_surface_update_vertex_region and its attribute twin); text becomes billboarded quads of an 8×8
// bitmap font at a constant size on screen (font8x8 stands in for the MSDF labels until UI-2); a cached debug mesh is
// a mesh with a surface per primitive, made when the library's revision changes and drawn once per instance. The
// materials are StandardMaterial3Ds made as EditorNode3DGizmoPlugin::create_material makes a gizmo's with vertex colors
// (unshaded, alpha blending, both faces, no fog, the sRGB vertex color as albedo), the text's with the font as its
// albedo texture (nearest, no repeat), the overlay batch's without the depth test and with a higher render priority.
// Each stream, text batch and mesh instance is drawn through a geometry instance of the forward renderer (made for its
// mesh, with the batch's material as its override, kept while its mesh stays), which the frame's render lists sort into
// the alpha pass (D129).

#pragma once

#include "RenderData/DebugGeometry.hpp"
#include "RenderData/DebugMeshes.hpp"
#include "RenderDevice.hpp"
#include "Scene/Material.hpp"
#include "Scene/RenderGeometryInstance.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "SceneTypes.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/TextureStorage.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

class RenderForwardClustered;

class DebugLayerRenderer {
  public:
    // The forward renderer makes the layer's geometry instances; its scene shader must exist (its request functions
    // make the debug materials' data in the storage). The materials are BaseMaterial3D's, of its shared state.
    DebugLayerRenderer(RenderForwardClustered &forward, MaterialStorage &materials, TextureStorage &textures,
                       MeshStorage &meshes, BaseMaterial3D::Shared &baseMaterials);
    ~DebugLayerRenderer();
    DebugLayerRenderer(const DebugLayerRenderer &) = delete;
    DebugLayerRenderer &operator=(const DebugLayerRenderer &) = delete;

    // The materials and the font texture.
    Core::Result<void> Initialize();

    // Copies the geometry (and the library's meshes, when its revision changed) for the frames that
    // follow.
    void Set(const ::Runic::RenderData::DebugGeometry &geometry, const ::Runic::RenderData::DebugMeshLibrary *library);

    // Uploads this frame's streams and appends a geometry instance per batch and primitive, per text batch and per
    // mesh instance to instances; counts their surfaces into stats' debug part (the forward renderer counts the
    // visible part).
    void AppendInstances(const CameraSpec &camera, Extent target, std::vector<RenderGeometryInstance *> &instances,
                         RenderStats &stats);

  private:
    struct Stream {
        std::vector<Math::Vec3> positions;
        std::vector<::Runic::RenderData::PackedColor> colors;
        std::vector<Math::Vec2> uvs; // text only
    };
    struct GpuStream {
        Core::Rid mesh;                // the mesh storage's, allocated on the stream's first frame
        std::uint32_t vertexCount = 0; // its surface's vertices (0: it has no surface)
        RenderGeometryInstance *geometry = nullptr; // made with the mesh, on its first frame drawn
        Math::AABB aabb;                            // the mesh's, as the geometry instance was last given it
    };
    struct Text {
        Math::Vec3 position{0.0f};
        ::Runic::RenderData::PackedColor color = 0;
        ::Runic::RenderData::DebugBatch batch = ::Runic::RenderData::DebugBatch::WorldDepth;
        std::string text;
    };
    struct CachedMesh {
        std::uint64_t revision = 0;
        Core::Rid mesh; // a surface per primitive the entry draws, lines first
        std::array<std::uint32_t, ::Runic::RenderData::kDebugPrimitiveCount> surfaceIndex{};
        std::array<bool, ::Runic::RenderData::kDebugPrimitiveCount> present{};
    };
    static constexpr std::size_t kBatchCount = ::Runic::RenderData::kDebugBatchCount;
    static constexpr std::size_t kPrimitiveCount = ::Runic::RenderData::kDebugPrimitiveCount;

    // A mesh instance's geometry instance, kept from frame to frame while the instance at its index draws the same
    // mesh.
    struct MeshInstanceGeometry {
        RenderGeometryInstance *geometry = nullptr;
        Core::Rid mesh;
        Core::Rid material;
        Math::Mat4 transform{1.0f};
    };

    bool Upload(GpuStream &gpu, const Stream &stream, bool withUvs, RSE::PrimitiveType primitive);
    // A stream's geometry instance, made on its first frame with the material as its override, placed at the origin
    // with the mesh's AABB.
    RenderGeometryInstance *StreamGeometry(GpuStream &gpu, Core::Rid material);
    void BuildText(const CameraSpec &camera, Extent target);
    void UpdateCachedMeshes();
    void FreeMesh(Core::Rid &mesh);
    void FreeGeometry(RenderGeometryInstance *&geometry);
    void FreeMeshInstanceGeometries();
    // Counts one surface the layer draws into stats' debug part: an object and a draw call, its primitives and
    // vertices.
    void CountSurface(Core::Rid mesh, std::uint32_t surface, RenderStats &stats) const;

    RenderForwardClustered &m_Forward;

    MaterialStorage &m_Materials;
    TextureStorage &m_Textures;
    MeshStorage &m_Meshes;
    BaseMaterial3D::Shared &m_BaseMaterials;

    // The copied geometry.
    std::array<std::array<Stream, kPrimitiveCount>, kBatchCount> m_Streams{};
    std::vector<Text> m_Texts;
    std::vector<::Runic::RenderData::DebugMeshInstance> m_MeshInstances;
    std::vector<::Runic::RenderData::DebugMeshLibrary::Entry> m_LibraryMeshes;
    std::uint64_t m_LibraryRevision = 0;
    bool m_LibraryChanged = false;

    // This frame's text quads and the GPU side.
    std::array<Stream, kBatchCount> m_TextStreams{};
    std::array<std::array<GpuStream, kPrimitiveCount>, kBatchCount> m_GpuStreams{};
    std::array<GpuStream, kBatchCount> m_GpuText{};
    std::map<Core::DebugMeshId, CachedMesh> m_CachedMeshes;
    std::vector<MeshInstanceGeometry> m_MeshInstanceGeometries; // by the mesh instance's index in the frame

    // The batches' materials, and their RIDs in the material storage (the geometry instances' overrides).
    std::array<std::unique_ptr<StandardMaterial3D>, kBatchCount> m_ShapeMaterialResources{};
    std::array<std::unique_ptr<StandardMaterial3D>, kBatchCount> m_TextMaterialResources{};
    std::array<Core::Rid, kBatchCount> m_ShapeMaterials{};
    std::array<Core::Rid, kBatchCount> m_TextMaterials{};
    std::unique_ptr<StandardMaterial3D> MakeGizmoMaterial(std::size_t batch);
    Core::Result<Core::Rid> MaterialRid(StandardMaterial3D &material);
    Texture2DId m_Font;
};

} // namespace Runic::Renderer::Detail
