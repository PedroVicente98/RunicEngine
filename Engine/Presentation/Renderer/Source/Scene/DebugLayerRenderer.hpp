/**************************************************************************/
/*  material.cpp                                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/material.cpp; rewritten in Runic types.
// The scene renderer's debug layer (REN-4): Core's DebugGeometry drawn as Godot draws its editor gizmos. Each batch's
// lines and triangles are one surface each, with one vertex buffer per batch and primitive refilled every frame
// (positions and packed colors uploaded as Core wrote them); text becomes billboarded quads of an 8×8 bitmap font at
// a constant size on screen (font8x8 stands in for the MSDF labels until UI-2); a cached debug mesh is uploaded when
// the library's revision changes and drawn once per instance. The materials are the code StandardMaterial3D writes
// for a gizmo (unshaded, the sRGB vertex color as albedo, alpha blending, both faces), the overlay batch's without the
// depth test and with a higher render priority. Every element goes to the alpha pass.

#pragma once

#include "RenderData/DebugGeometry.hpp"
#include "RenderData/DebugMeshes.hpp"
#include "RenderDevice.hpp"
#include "Scene/SceneCull.hpp"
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

class DebugLayerRenderer {
  public:
    DebugLayerRenderer(RenderDevice &device, SceneShaderForwardClustered &sceneShader, MaterialStorage &materials,
                       TextureStorage &textures, MeshStorage &meshes);
    ~DebugLayerRenderer();
    DebugLayerRenderer(const DebugLayerRenderer &) = delete;
    DebugLayerRenderer &operator=(const DebugLayerRenderer &) = delete;

    // The materials and the font texture.
    Core::Result<void> Initialize();

    // Copies the geometry (and the library's meshes, when its revision changed) for the frames that
    // follow.
    void Set(const ::Runic::RenderData::DebugGeometry &geometry, const ::Runic::RenderData::DebugMeshLibrary *library);

    // Uploads this frame's streams and appends one alpha element per batch and primitive, per text
    // batch and per mesh instance's primitive; counts them into stats (debug and visible are the
    // caller's to add up).
    void AppendElements(const CameraSpec &camera, Extent target, std::vector<RenderSurface> &alpha, RenderStats &stats);

  private:
    struct Stream {
        std::vector<Math::Vec3> positions;
        std::vector<::Runic::RenderData::PackedColor> colors;
        std::vector<Math::Vec2> uvs; // text only
    };
    struct GpuStream {
        MeshStorage::Surface surface;
        std::uint64_t capacity = 0; // vertices the buffers hold
    };
    struct Text {
        Math::Vec3 position{0.0f};
        ::Runic::RenderData::PackedColor color = 0;
        ::Runic::RenderData::DebugBatch batch = ::Runic::RenderData::DebugBatch::WorldDepth;
        std::string text;
    };
    struct CachedMesh {
        std::uint64_t revision = 0;
        std::array<MeshStorage::Surface, ::Runic::RenderData::kDebugPrimitiveCount> surfaces{};
        std::array<bool, ::Runic::RenderData::kDebugPrimitiveCount> present{};
    };
    static constexpr std::size_t kBatchCount = ::Runic::RenderData::kDebugBatchCount;
    static constexpr std::size_t kPrimitiveCount = ::Runic::RenderData::kDebugPrimitiveCount;

    bool Upload(GpuStream &gpu, const Stream &stream, bool withUvs);
    void BuildText(const CameraSpec &camera, Extent target);
    void UpdateCachedMeshes();
    void FreeSurface(MeshStorage::Surface &surface);

    RenderDevice &m_Device;
    MaterialStorage &m_Materials;
    TextureStorage &m_Textures;
    MeshStorage &m_Meshes;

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

    // The material storage's shaders and materials (SceneShaderForwardClustered's data), freed with the layer.
    std::array<Core::Rid, kBatchCount> m_ShapeShaders{};
    std::array<Core::Rid, kBatchCount> m_TextShaders{};
    std::array<Core::Rid, kBatchCount> m_ShapeMaterials{};
    std::array<Core::Rid, kBatchCount> m_TextMaterials{};
    SceneShaderForwardClustered::MaterialData *MaterialDataOf(Core::Rid material) const;
    Core::Result<Core::Rid> CreateShader(const std::string &path, const std::string &code);
    Core::Rid CreateMaterial(Core::Rid shader);
    Texture2DId m_Font;
};

} // namespace Runic::Renderer::Detail
