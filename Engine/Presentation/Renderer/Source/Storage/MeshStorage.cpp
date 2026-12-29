/**************************************************************************/
/*  mesh_storage.cpp                                                      */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp; rewritten in Runic types.
#include "Storage/MeshStorage.hpp"

#include "Device/RenderingDevice.hpp"
#include "Scene/SceneMath.hpp"

#include "Assert.hpp"
#include "Log.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <span>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

using MeshFormat::kColorSize;
using MeshFormat::kCompressedUvSize;
using MeshFormat::kCustomFormatSizes;
using MeshFormat::kIndex16VertexLimit;
using MeshFormat::kOctahedralSize;
using MeshFormat::kUvSize;
using MeshFormat::kVertex2dFloats;
using MeshFormat::kVertex3dFloats;

// The default vertex buffers' one value each (a surface without the array reads it at stride 0).
constexpr float kDefaultVertex[] = {0.0f, 0.0f, 0.0f};
constexpr float kDefaultNormal[] = {1.0f, 0.0f, 0.0f};
constexpr float kDefaultTangent[] = {1.0f, 0.0f, 0.0f, 0.0f};
constexpr float kDefaultColor[] = {1.0f, 1.0f, 1.0f, 1.0f};
constexpr float kDefaultUv[] = {0.0f, 0.0f};
constexpr float kDefaultCustom[] = {0.0f, 0.0f, 0.0f, 0.0f};
constexpr std::uint32_t kDefaultBones[] = {0, 0, 0, 0};
constexpr float kDefaultWeights[] = {0.0f, 0.0f, 0.0f, 0.0f};
// The default storage buffer: four 32-bit words.
constexpr std::uint32_t kDefaultStorageBufferWords = 4;

// A vertex's skin values: four bone indices and four weights, or eight of each with ARRAY_FLAG_USE_8_BONE_WEIGHTS.
constexpr std::uint32_t kSkinValues4 = RSE::ARRAY_WEIGHTS_SIZE * 2;
constexpr std::uint32_t kSkinValues8 = kSkinValues4 * 2;
// A compressed vertex: four 16-bit values; an uncompressed normal with its tangent: four 16-bit values; bones and
// weights: four 16-bit values each.
constexpr std::uint32_t kCompressedVertexSize = sizeof(std::uint16_t) * 4;
constexpr std::uint32_t kNormalTangentSize = sizeof(std::uint16_t) * 4;
constexpr std::uint32_t kBonesSize = sizeof(std::int16_t) * 4;
constexpr std::uint32_t kWeightsSize = sizeof(std::int16_t) * 4;
// _mesh_surface_generate_vertex_format's stride before the final pass: 0 for a default buffer, 1 for one to set.
constexpr std::uint32_t kDefaultBufferStride = 0;
constexpr std::uint32_t kStrideToSet = 1;
// Godot's fmtrd: each custom format's vertex format.
constexpr DataFormat kCustomFormatsRd[RSE::ARRAY_CUSTOM_MAX] = {
    DataFormat::R8G8B8A8Unorm, DataFormat::R8G8B8A8Snorm, DataFormat::R16G16Sfloat,    DataFormat::R16G16B16A16Sfloat,
    DataFormat::R32Sfloat,     DataFormat::R32G32Sfloat,  DataFormat::R32G32B32Sfloat, DataFormat::R32G32B32A32Sfloat};
// Godot's fmt_shift: where each custom array's format sits in a surface's format.
constexpr std::uint32_t kCustomFormatShifts[RSE::ARRAY_CUSTOM_COUNT] = {
    RSE::ARRAY_FORMAT_CUSTOM0_SHIFT, RSE::ARRAY_FORMAT_CUSTOM1_SHIFT, RSE::ARRAY_FORMAT_CUSTOM2_SHIFT,
    RSE::ARRAY_FORMAT_CUSTOM3_SHIFT};
// mesh_set_blend_shape_mode's check: Godot's two blend shape modes.
constexpr int kBlendShapeModeCount = 2;
// The skeleton shader's surface uniform set, made for a surface used as storage, comes with checkpoint 6.
// Index buffers: no primitive restart, the whole buffer.
constexpr bool kNoRestartIndices = false;
constexpr std::uint32_t kIndexArrayStart = 0;
// A multimesh's instances are counted in regions of this many, each marked dirty on its own
// (MULTIMESH_DIRTY_REGION_SIZE).
constexpr std::uint32_t kMultimeshDirtyRegionSize = 512;
// _update_dirty_multimeshes uploads the whole buffer past this many dirty regions.
constexpr std::uint32_t kMultimeshMaxDirtyRegionUploads = 32;
// _multimesh_uses_motion_vectors: the frames a change keeps the motion vectors' previous half in use.
constexpr std::uint64_t kMotionVectorFrames = 2;
// The multimesh's storage buffer in its uniform sets.
constexpr std::uint32_t kMultimeshBufferBinding = 0;
// multimesh_free leaves the data with no instances.
constexpr int kNoInstances = 0;

// Godot's Math::division_round_up for unsigned values.
constexpr std::uint32_t DivisionRoundUp(std::uint32_t num, std::uint32_t den) { return (num + den - 1) / den; }

template <typename T, std::size_t N> std::span<const std::uint8_t> BytesOf(const T (&values)[N]) {
    return {reinterpret_cast<const std::uint8_t *>(values), sizeof(values)};
}

} // namespace

MeshStorage::MeshStorage(RenderingDevice &device)
    : m_Device(device), m_FrameNumber([] { return kInitialFrameNumber; }),
      m_NumViewportsWithMotionVectors([] { return 0; }), m_NumCompositorEffectsWithMotionVectors([] { return 0; }) {
    m_DefaultRdStorageBuffer = m_Device.StorageBufferCreate(sizeof(std::uint32_t) * kDefaultStorageBufferWords);

    // default rd buffers
    {
        m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_VERTEX] =
            m_Device.VertexBufferCreate(sizeof(kDefaultVertex), BytesOf(kDefaultVertex));

        { // normal
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_NORMAL] =
                m_Device.VertexBufferCreate(sizeof(kDefaultNormal), BytesOf(kDefaultNormal));
        }

        { // tangent
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_TANGENT] =
                m_Device.VertexBufferCreate(sizeof(kDefaultTangent), BytesOf(kDefaultTangent));
        }

        { // color
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_COLOR] =
                m_Device.VertexBufferCreate(sizeof(kDefaultColor), BytesOf(kDefaultColor));
        }

        { // tex uv 1
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_TEX_UV] =
                m_Device.VertexBufferCreate(sizeof(kDefaultUv), BytesOf(kDefaultUv));
        }
        { // tex uv 2
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_TEX_UV2] =
                m_Device.VertexBufferCreate(sizeof(kDefaultUv), BytesOf(kDefaultUv));
        }

        for (int i = 0; i < RSE::ARRAY_CUSTOM_COUNT; i++) {
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_CUSTOM0 + i] =
                m_Device.VertexBufferCreate(sizeof(kDefaultCustom), BytesOf(kDefaultCustom));
        }

        { // bones
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_BONES] =
                m_Device.VertexBufferCreate(sizeof(kDefaultBones), BytesOf(kDefaultBones));
        }

        { // weights
            m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_WEIGHTS] =
                m_Device.VertexBufferCreate(sizeof(kDefaultWeights), BytesOf(kDefaultWeights));
        }
    }

    // The skeleton shader (its two modes, its compute pipelines and its default skeleton uniform set): checkpoint 6.
}

MeshStorage::~MeshStorage() {
    // def buffers
    for (int i = 0; i < DEFAULT_RD_BUFFER_MAX; i++) {
        m_Device.FreeRid(m_MeshDefaultRdBuffers[i]);
    }

    // The skeleton shader's version: checkpoint 6.

    m_Device.FreeRid(m_DefaultRdStorageBuffer);
}

bool MeshStorage::AnyMotionVectors() const {
    return (m_NumViewportsWithMotionVectors() > 0) || (m_NumCompositorEffectsWithMotionVectors() > 0);
}

bool MeshStorage::Free(Core::Rid rid) {
    if (OwnsMesh(rid)) {
        MeshFree(rid);
        return true;
    } else if (OwnsMultimesh(rid)) {
        MultimeshFree(rid);
        return true;
    }
    // The mesh instances and the skeletons: checkpoint 6.

    return false;
}

/* MESH API */

Core::Rid MeshStorage::MeshAllocate() { return m_MeshOwner.AllocateRid(); }

void MeshStorage::MeshInitialize(Core::Rid rid) { m_MeshOwner.InitializeRid(rid); }

void MeshStorage::MeshFree(Core::Rid rid) {
    MeshClear(rid);
    MeshSetShadowMesh(rid, Core::Rid());
    Mesh *mesh = m_MeshOwner.GetOrNull(rid);
    RUNIC_ERR_FAIL_NULL(mesh);

    mesh->dependency.DeletedNotify(rid);
    // The error for a mesh freed with active instances: with the mesh instances, checkpoint 6.
    if (mesh->shadowOwners.size()) {
        for (Mesh *E : mesh->shadowOwners) {
            Mesh *shadowOwner = E;
            shadowOwner->shadowMesh = Core::Rid();
            shadowOwner->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);
        }
    }
    m_MeshOwner.Free(rid);
}

void MeshStorage::MeshSetBlendShapeCount(Core::Rid meshRid, int blendShapeCount) {
    RUNIC_ERR_FAIL_COND(blendShapeCount < 0);

    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);

    RUNIC_ERR_FAIL_COND(mesh->surfaces.size() > 0); // surfaces already exist

    mesh->blendShapeCount = std::uint32_t(blendShapeCount);
}

/// Returns stride
void MeshStorage::MeshAddSurface(Core::Rid meshRid, const SurfaceData &surface) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);

    RUNIC_ERR_FAIL_COND(mesh->surfaces.size() == std::size_t(RSE::MAX_MESH_SURFACES));

    // DEBUG_ENABLED, in every build (D27).
    // do a validation, to catch errors first
    {
        std::uint32_t stride = 0;
        std::uint32_t attribStride = 0;
        std::uint32_t skinStride = 0;

        for (int i = 0; i < RSE::ARRAY_WEIGHTS; i++) {
            if ((surface.format & (1ULL << i))) {
                switch (i) {
                case RSE::ARRAY_VERTEX: {
                    if ((surface.format & RSE::ARRAY_FLAG_USE_2D_VERTICES) ||
                        (surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                        stride += sizeof(float) * kVertex2dFloats;
                    } else {
                        stride += sizeof(float) * kVertex3dFloats;
                    }

                } break;
                case RSE::ARRAY_NORMAL: {
                    stride += kOctahedralSize;

                } break;
                case RSE::ARRAY_TANGENT: {
                    if (!(surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                        stride += kOctahedralSize;
                    }
                } break;
                case RSE::ARRAY_COLOR: {
                    attribStride += kColorSize;
                } break;
                case RSE::ARRAY_TEX_UV: {
                    if (surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
                        attribStride += kCompressedUvSize;
                    } else {
                        attribStride += kUvSize;
                    }

                } break;
                case RSE::ARRAY_TEX_UV2: {
                    if (surface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
                        attribStride += kCompressedUvSize;
                    } else {
                        attribStride += kUvSize;
                    }

                } break;
                case RSE::ARRAY_CUSTOM0:
                case RSE::ARRAY_CUSTOM1:
                case RSE::ARRAY_CUSTOM2:
                case RSE::ARRAY_CUSTOM3: {
                    int idx = i - RSE::ARRAY_CUSTOM0;
                    std::uint32_t fmt = (surface.format >> kCustomFormatShifts[idx]) & RSE::ARRAY_FORMAT_CUSTOM_MASK;
                    attribStride += kCustomFormatSizes[fmt];

                } break;
                case RSE::ARRAY_WEIGHTS:
                case RSE::ARRAY_BONES: {
                    // uses a separate array
                    bool use8 = surface.format & RSE::ARRAY_FLAG_USE_8_BONE_WEIGHTS;
                    skinStride += sizeof(std::int16_t) * (use8 ? kSkinValues8 : kSkinValues4);
                } break;
                }
            }
        }

        int expectedSize = int(stride * surface.vertexCount);
        RUNIC_ERR_FAIL_COND_MSG(expectedSize != int(surface.vertexData.size()),
                                "Size of vertex data provided (" + std::to_string(surface.vertexData.size()) +
                                    ") does not match expected (" + std::to_string(expectedSize) + ")");

        int bsExpectedSize = expectedSize * int(mesh->blendShapeCount);

        RUNIC_ERR_FAIL_COND_MSG(bsExpectedSize != int(surface.blendShapeData.size()),
                                "Size of blend shape data provided (" + std::to_string(surface.blendShapeData.size()) +
                                    ") does not match expected (" + std::to_string(bsExpectedSize) + ")");

        int expectedAttribSize = int(attribStride * surface.vertexCount);
        RUNIC_ERR_FAIL_COND_MSG(expectedAttribSize != int(surface.attributeData.size()),
                                "Size of attribute data provided (" + std::to_string(surface.attributeData.size()) +
                                    ") does not match expected (" + std::to_string(expectedAttribSize) + ")");

        if ((surface.format & RSE::ARRAY_FORMAT_WEIGHTS) && (surface.format & RSE::ARRAY_FORMAT_BONES)) {
            expectedSize = int(skinStride * surface.vertexCount);
            RUNIC_ERR_FAIL_COND_MSG(expectedSize != int(surface.skinData.size()),
                                    "Size of skin data provided (" + std::to_string(surface.skinData.size()) +
                                        ") does not match expected (" + std::to_string(expectedSize) + ")");
        }
    }

    std::uint64_t surfaceVersion =
        surface.format & (std::uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
    SurfaceData newSurface = surface;
    // DISABLE_DEPRECATED is off (Godot's default): an older surface is upgraded.

    if (surfaceVersion != std::uint64_t(RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION)) {
        FixSurfaceCompatibility(newSurface, std::string(), surfaceUpgrade);
        surfaceVersion = newSurface.format &
                         (std::uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
        RUNIC_ERR_FAIL_COND_MSG(
            surfaceVersion != RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION,
            std::format(
                "Surface version provided ({}) does not match current version ({}).",
                (surfaceVersion >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT) & RSE::ARRAY_FLAG_FORMAT_VERSION_MASK,
                (std::uint64_t(RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION) >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT) &
                    RSE::ARRAY_FLAG_FORMAT_VERSION_MASK));
    }

    // Godot's new surface leaks when the check below refuses it; this one is freed (P61).
    std::unique_ptr<Mesh::Surface> s = std::make_unique<Mesh::Surface>();

    s->format = newSurface.format;
    s->primitive = newSurface.primitive;

    const bool useAsStorage = (newSurface.skinData.size() || mesh->blendShapeCount > 0);
    const bool requestedStorageBuffer = (newSurface.format & RSE::ARRAY_FLAG_USE_STORAGE_BUFFER);
    const BufferCreationBits asStorageFlag =
        (useAsStorage || requestedStorageBuffer) ? BufferCreationBits::AsStorage : BufferCreationBits::None;
    const BufferCreationBits requestedStorageFlag =
        requestedStorageBuffer ? BufferCreationBits::AsStorage : BufferCreationBits::None;

    if (newSurface.vertexData.size()) {
        // If we have an uncompressed surface that contains normals, but not tangents, we need to differentiate the
        // array from a compressed array in the shader. To do so, we allow the normal to read 4 components out of the
        // buffer But only give it 2 components per normal. So essentially, each vertex reads the next normal in
        // normal.zw. This allows us to avoid adding a shader permutation, and avoid passing dummy tangents. Since the
        // stride is kept small this should still be a net win for bandwidth. If we do this, then the last normal will
        // read past the end of the array. So we need to pad the array with dummy data.
        if (!(newSurface.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) &&
            (newSurface.format & RSE::ARRAY_FORMAT_NORMAL) && !(newSurface.format & RSE::ARRAY_FORMAT_TANGENT)) {
            // Unfortunately, we need to copy the buffer, which is fine as doing a resize triggers a CoW anyway.
            std::vector<std::uint8_t> newVertexData(newSurface.vertexData.size() + kOctahedralSize);
            std::memcpy(newVertexData.data(), newSurface.vertexData.data(), newSurface.vertexData.size());
            s->vertexBuffer =
                m_Device.VertexBufferCreate(std::uint32_t(newVertexData.size()), newVertexData, asStorageFlag);
            s->vertexBufferSize = std::uint32_t(newVertexData.size());
        } else {
            s->vertexBuffer = m_Device.VertexBufferCreate(std::uint32_t(newSurface.vertexData.size()),
                                                          newSurface.vertexData, asStorageFlag);
            s->vertexBufferSize = std::uint32_t(newSurface.vertexData.size());
        }
    }

    if (newSurface.attributeData.size()) {
        s->attributeBuffer = m_Device.VertexBufferCreate(std::uint32_t(newSurface.attributeData.size()),
                                                         newSurface.attributeData, requestedStorageFlag);
        s->attributeBufferSize = std::uint32_t(newSurface.attributeData.size());
    }
    if (newSurface.skinData.size()) {
        s->skinBuffer =
            m_Device.VertexBufferCreate(std::uint32_t(newSurface.skinData.size()), newSurface.skinData, asStorageFlag);
        s->skinBufferSize = std::uint32_t(newSurface.skinData.size());
    }

    s->vertexCount = newSurface.vertexCount;

    if (newSurface.format & RSE::ARRAY_FORMAT_BONES) {
        mesh->hasBoneWeights = true;
    }

    if (newSurface.indexCount) {
        bool isIndex16 = newSurface.vertexCount <= std::uint32_t(kIndex16VertexLimit) && newSurface.vertexCount > 0;

        s->indexBuffer =
            m_Device.IndexBufferCreate(newSurface.indexCount, isIndex16 ? IndexFormat::Uint16 : IndexFormat::Uint32,
                                       newSurface.indexData, kNoRestartIndices, requestedStorageFlag);
        s->indexBufferSize = std::uint32_t(newSurface.indexData.size());
        s->indexCount = newSurface.indexCount;
        s->indexArray = m_Device.IndexArrayCreate(s->indexBuffer, kIndexArrayStart, s->indexCount);
        if (newSurface.lods.size()) {
            s->lods.resize(newSurface.lods.size());

            for (std::size_t i = 0; i < newSurface.lods.size(); i++) {
                std::uint32_t indices = std::uint32_t(newSurface.lods[i].indexData.size() /
                                                      (isIndex16 ? sizeof(std::uint16_t) : sizeof(std::uint32_t)));
                s->lods[i].indexBuffer = m_Device.IndexBufferCreate(
                    indices, isIndex16 ? IndexFormat::Uint16 : IndexFormat::Uint32, newSurface.lods[i].indexData);
                s->lods[i].indexBufferSize = std::uint32_t(newSurface.lods[i].indexData.size());
                s->lods[i].indexArray = m_Device.IndexArrayCreate(s->lods[i].indexBuffer, kIndexArrayStart, indices);
                s->lods[i].edgeLength = newSurface.lods[i].edgeLength;
                s->lods[i].indexCount = indices;
            }
        }
    }

    RUNIC_ERR_FAIL_COND_MSG(!newSurface.indexCount && !newSurface.vertexCount,
                            "Meshes must contain a vertex array, an index array, or both");

    s->aabb = newSurface.aabb;
    s->boneAabbs = newSurface.boneAabbs; // only really useful for returning them.
    s->meshToSkeletonXform = surface.meshToSkeletonXform;

    s->uvScale = newSurface.uvScale;

    if (mesh->blendShapeCount > 0) {
        s->blendShapeBuffer =
            m_Device.StorageBufferCreate(std::uint32_t(newSurface.blendShapeData.size()), newSurface.blendShapeData);
        s->blendShapeBufferSize = std::uint32_t(newSurface.blendShapeData.size());
    }

    // A surface used as storage gets its uniform set for the skeleton shader (its vertex, skin and blend shape buffers,
    // or the default storage buffer): checkpoint 6.

    if (mesh->surfaces.size() == 0) {
        mesh->aabb = newSurface.aabb;
    } else {
        mesh->aabb = mesh->aabb.Merged(newSurface.aabb);
    }
    mesh->skeletonAabbVersion = 0;

    s->material = newSurface.material;

    mesh->surfaces.push_back(std::move(s));

    // Each of the mesh's instances gets the surface (_mesh_instance_add_surface): checkpoint 6.

    mesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);

    for (Mesh *E : mesh->shadowOwners) {
        Mesh *shadowOwner = E;
        shadowOwner->shadowMesh = Core::Rid();
        shadowOwner->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);
    }
    // Godot keeps the owners in the set after resetting their shadow mesh: an owner freed later stays in it and this
    // mesh's next change writes through its pointer, and one that took another shadow mesh loses it here. They are no
    // longer this mesh's owners (P59).
    mesh->shadowOwners.clear();

    mesh->materialCache.clear();
}

void MeshStorage::MeshSurfaceClear(Mesh *mesh, int surface) {
    Mesh::Surface &s = *mesh->surfaces[surface];

    if (s.vertexBuffer.IsValid()) {
        m_Device.FreeRid(s.vertexBuffer); // Clears arrays as dependency automatically, including all versions.
    }
    if (s.attributeBuffer.IsValid()) {
        m_Device.FreeRid(s.attributeBuffer);
    }
    if (s.skinBuffer.IsValid()) {
        m_Device.FreeRid(s.skinBuffer);
    }
    s.versions.clear();

    if (s.indexBuffer.IsValid()) {
        m_Device.FreeRid(s.indexBuffer);
    }

    if (s.lods.size()) {
        for (std::uint32_t j = 0; j < s.lods.size(); j++) {
            m_Device.FreeRid(s.lods[j].indexBuffer);
        }
        s.lods.clear();
    }

    if (s.blendShapeBuffer.IsValid()) {
        m_Device.FreeRid(s.blendShapeBuffer);
    }

    mesh->surfaces[surface].reset();
}

int MeshStorage::MeshGetBlendShapeCount(Core::Rid meshRid) const {
    const Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, -1);
    return int(mesh->blendShapeCount);
}

void MeshStorage::MeshSetBlendShapeMode(Core::Rid meshRid, RSE::BlendShapeMode mode) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    RUNIC_ERR_FAIL_INDEX(int(mode), kBlendShapeModeCount);

    mesh->blendShapeMode = mode;
}

RSE::BlendShapeMode MeshStorage::MeshGetBlendShapeMode(Core::Rid meshRid) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, RSE::BLEND_SHAPE_MODE_NORMALIZED);
    return mesh->blendShapeMode;
}

void MeshStorage::MeshSurfaceUpdateVertexRegion(Core::Rid meshRid, int surface, int offset,
                                                const std::vector<std::uint8_t> &data) {
    RUNIC_ERR_FAIL_COND(data.empty());
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX(std::uint32_t(surface), mesh->surfaces.size());
    RUNIC_ERR_FAIL_COND(mesh->surfaces[surface]->vertexBuffer.IsNull());

    std::uint64_t dataSize = data.size();
    const std::uint8_t *r = data.data();

    (void)m_Device.BufferUpdate(mesh->surfaces[surface]->vertexBuffer, std::uint32_t(offset), std::uint32_t(dataSize),
                                r);
}

void MeshStorage::MeshSurfaceUpdateAttributeRegion(Core::Rid meshRid, int surface, int offset,
                                                   const std::vector<std::uint8_t> &data) {
    RUNIC_ERR_FAIL_COND(data.empty());
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX(std::uint32_t(surface), mesh->surfaces.size());
    RUNIC_ERR_FAIL_COND(mesh->surfaces[surface]->attributeBuffer.IsNull());

    std::uint64_t dataSize = data.size();
    const std::uint8_t *r = data.data();

    (void)m_Device.BufferUpdate(mesh->surfaces[surface]->attributeBuffer, std::uint32_t(offset),
                                std::uint32_t(dataSize), r);
}

void MeshStorage::MeshSurfaceUpdateSkinRegion(Core::Rid meshRid, int surface, int offset,
                                              const std::vector<std::uint8_t> &data) {
    RUNIC_ERR_FAIL_COND(data.empty());
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX(std::uint32_t(surface), mesh->surfaces.size());
    RUNIC_ERR_FAIL_COND(mesh->surfaces[surface]->skinBuffer.IsNull());

    std::uint64_t dataSize = data.size();
    const std::uint8_t *r = data.data();

    (void)m_Device.BufferUpdate(mesh->surfaces[surface]->skinBuffer, std::uint32_t(offset), std::uint32_t(dataSize), r);
}

void MeshStorage::MeshSurfaceUpdateIndexRegion(Core::Rid meshRid, int surface, int offset,
                                               const std::vector<std::uint8_t> &data) {
    RUNIC_ERR_FAIL_COND(data.empty());
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX(std::uint32_t(surface), mesh->surfaces.size());
    RUNIC_ERR_FAIL_COND(mesh->surfaces[surface]->indexBuffer.IsNull());

    std::uint64_t dataSize = data.size();
    const std::uint8_t *r = data.data();

    (void)m_Device.BufferUpdate(mesh->surfaces[surface]->indexBuffer, std::uint32_t(offset), std::uint32_t(dataSize),
                                r);
}

BufferId MeshStorage::MeshSurfaceGetVertexBufferRdRid(Core::Rid meshRid, int surface) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, BufferId());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(std::uint32_t(surface), mesh->surfaces.size(), BufferId());
    return mesh->surfaces[surface]->vertexBuffer;
}

BufferId MeshStorage::MeshSurfaceGetAttributeBufferRdRid(Core::Rid meshRid, int surface) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, BufferId());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(std::uint32_t(surface), mesh->surfaces.size(), BufferId());
    return mesh->surfaces[surface]->attributeBuffer;
}

BufferId MeshStorage::MeshSurfaceGetSkinBufferRdRid(Core::Rid meshRid, int surface) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, BufferId());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(std::uint32_t(surface), mesh->surfaces.size(), BufferId());
    return mesh->surfaces[surface]->skinBuffer;
}

BufferId MeshStorage::MeshSurfaceGetIndexBufferRdRid(Core::Rid meshRid, int surface) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, BufferId());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(std::uint32_t(surface), mesh->surfaces.size(), BufferId());
    return mesh->surfaces[surface]->indexBuffer;
}

void MeshStorage::MeshSurfaceSetMaterial(Core::Rid meshRid, int surface, Core::Rid material) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX(std::uint32_t(surface), mesh->surfaces.size());
    mesh->surfaces[surface]->material = material;

    mesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
    mesh->materialCache.clear();
}

Core::Rid MeshStorage::MeshSurfaceGetMaterial(Core::Rid meshRid, int surface) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, Core::Rid());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(std::uint32_t(surface), mesh->surfaces.size(), Core::Rid());

    return mesh->surfaces[surface]->material;
}

SurfaceData MeshStorage::MeshGetSurface(Core::Rid meshRid, int surface) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, SurfaceData());
    RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(std::uint32_t(surface), mesh->surfaces.size(), SurfaceData());

    Mesh::Surface &s = *mesh->surfaces[surface];

    SurfaceData sd;
    sd.format = s.format;
    if (s.vertexBuffer.IsValid()) {
        sd.vertexData = m_Device.BufferGetData(s.vertexBuffer);
        // When using an uncompressed buffer with normals, but without tangents, we have to trim the padding.
        if (!(s.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) && (s.format & RSE::ARRAY_FORMAT_NORMAL) &&
            !(s.format & RSE::ARRAY_FORMAT_TANGENT)) {
            sd.vertexData.resize(sd.vertexData.size() - kOctahedralSize);
        }
    }
    if (s.attributeBuffer.IsValid()) {
        sd.attributeData = m_Device.BufferGetData(s.attributeBuffer);
    }
    if (s.skinBuffer.IsValid()) {
        sd.skinData = m_Device.BufferGetData(s.skinBuffer);
    }
    sd.vertexCount = s.vertexCount;
    sd.indexCount = s.indexCount;
    sd.primitive = s.primitive;

    if (sd.indexCount) {
        sd.indexData = m_Device.BufferGetData(s.indexBuffer);
    }
    sd.aabb = s.aabb;
    sd.uvScale = s.uvScale;
    for (std::uint32_t i = 0; i < s.lods.size(); i++) {
        SurfaceData::LOD lod;
        lod.edgeLength = s.lods[i].edgeLength;
        lod.indexData = m_Device.BufferGetData(s.lods[i].indexBuffer);
        sd.lods.push_back(lod);
    }

    sd.boneAabbs = s.boneAabbs;
    sd.meshToSkeletonXform = s.meshToSkeletonXform;

    if (s.blendShapeBuffer.IsValid()) {
        sd.blendShapeData = m_Device.BufferGetData(s.blendShapeBuffer);
    }

    return sd;
}

int MeshStorage::MeshGetSurfaceCount(Core::Rid meshRid) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, 0);
    return int(mesh->surfaces.size());
}

void MeshStorage::MeshSetCustomAabb(Core::Rid meshRid, const Math::AABB &aabb) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    mesh->customAabb = aabb;

    mesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
}

Math::AABB MeshStorage::MeshGetCustomAabb(Core::Rid meshRid) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, Math::AABB());
    return mesh->customAabb;
}

Math::AABB MeshStorage::MeshGetAabb(Core::Rid meshRid, Core::Rid /*skeleton*/) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, Math::AABB());

    if (mesh->customAabb != Math::AABB()) {
        return mesh->customAabb;
    }

    // The skeleton's bounds (each surface's bone AABBs under the skeleton's bones, cached by the skeleton's version)
    // come with the skeletons, checkpoint 6; until then no skeleton exists, and Godot returns the mesh's.
    return mesh->aabb;
}

void MeshStorage::MeshSetPath(Core::Rid meshRid, const std::string &path) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);

    mesh->path = path;
}

std::string MeshStorage::MeshGetPath(Core::Rid meshRid) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, std::string());

    return mesh->path;
}

void MeshStorage::MeshSetShadowMesh(Core::Rid meshRid, Core::Rid shadowMeshRid) {
    RUNIC_ERR_FAIL_COND_MSG(meshRid == shadowMeshRid, "Cannot set a mesh as its own shadow mesh.");
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);

    Mesh *shadowMesh = m_MeshOwner.GetOrNull(mesh->shadowMesh);
    if (shadowMesh) {
        shadowMesh->shadowOwners.erase(mesh);
    }
    mesh->shadowMesh = shadowMeshRid;

    shadowMesh = m_MeshOwner.GetOrNull(mesh->shadowMesh);

    if (shadowMesh) {
        shadowMesh->shadowOwners.insert(mesh);
    }

    mesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::MeshClear(Core::Rid meshRid) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);

    // Clear instance data before mesh data: the mesh instances come with checkpoint 6.

    for (std::uint32_t i = 0; i < mesh->surfaces.size(); i++) {
        MeshSurfaceClear(mesh, int(i));
    }

    mesh->surfaces.clear();
    mesh->materialCache.clear();
    mesh->hasBoneWeights = false;
    mesh->aabb = Math::AABB();
    mesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);

    for (Mesh *E : mesh->shadowOwners) {
        Mesh *shadowOwner = E;
        shadowOwner->shadowMesh = Core::Rid();
        shadowOwner->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);
    }
    // Godot keeps the owners in the set after resetting their shadow mesh: an owner freed later stays in it and this
    // mesh's next change writes through its pointer, and one that took another shadow mesh loses it here. They are no
    // longer this mesh's owners (P59).
    mesh->shadowOwners.clear();
}

void MeshStorage::MeshSurfaceRemove(Core::Rid meshRid, int surface) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL(mesh);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX(std::uint32_t(surface), mesh->surfaces.size());

    // Clear instance data before mesh data: the mesh instances come with checkpoint 6.

    MeshSurfaceClear(mesh, surface);

    mesh->surfaces.erase(mesh->surfaces.begin() + surface);

    mesh->materialCache.clear();

    mesh->skeletonAabbVersion = 0;

    if (mesh->hasBoneWeights) {
        mesh->hasBoneWeights = false;
        for (std::uint32_t i = 0; i < mesh->surfaces.size(); i++) {
            if (mesh->surfaces[i]->format & RSE::ARRAY_FORMAT_BONES) {
                mesh->hasBoneWeights = true;
                break;
            }
        }
    }

    if (mesh->surfaces.size() == 0) {
        mesh->aabb = Math::AABB();
    } else {
        mesh->aabb = mesh->surfaces[0]->aabb;
        for (std::uint32_t i = 1; i < mesh->surfaces.size(); i++) {
            mesh->aabb = mesh->aabb.Merged(mesh->surfaces[i]->aabb);
        }
    }

    mesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);

    for (Mesh *E : mesh->shadowOwners) {
        Mesh *shadowOwner = E;
        shadowOwner->shadowMesh = Core::Rid();
        shadowOwner->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);
    }
    // Godot keeps the owners in the set after resetting their shadow mesh: an owner freed later stays in it and this
    // mesh's next change writes through its pointer, and one that took another shadow mesh loses it here. They are no
    // longer this mesh's owners (P59).
    mesh->shadowOwners.clear();
}

void MeshStorage::MeshDebugUsage(std::vector<MeshInfo> *rInfo) {
    for (const Core::Rid &meshRid : m_MeshOwner.GetOwnedList()) {
        Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
        if (!mesh) {
            continue;
        }
        MeshInfo meshInfo;
        meshInfo.mesh = meshRid;
        meshInfo.path = mesh->path;

        for (std::uint32_t surfaceIndex = 0; surfaceIndex < mesh->surfaces.size(); surfaceIndex++) {
            Mesh::Surface *surface = mesh->surfaces[surfaceIndex].get();

            meshInfo.vertexBufferSize += surface->vertexBufferSize;
            meshInfo.attributeBufferSize += surface->attributeBufferSize;
            meshInfo.skinBufferSize += surface->skinBufferSize;
            meshInfo.indexBufferSize += surface->indexBufferSize;
            meshInfo.blendShapeBufferSize += surface->blendShapeBufferSize;
            meshInfo.vertexCount += surface->vertexCount;

            for (std::uint32_t lodIndex = 0; lodIndex < surface->lods.size(); lodIndex++) {
                meshInfo.lodIndexBuffersSize += surface->lods[lodIndex].indexBufferSize;
            }
        }

        rInfo->push_back(meshInfo);
    }
}

bool MeshStorage::MeshNeedsInstance(Core::Rid meshRid, bool hasSkeleton) {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, false);

    return mesh->blendShapeCount > 0 || (mesh->hasBoneWeights && hasSkeleton);
}

Dependency *MeshStorage::MeshGetDependency(Core::Rid meshRid) const {
    Mesh *mesh = m_MeshOwner.GetOrNull(meshRid);
    RUNIC_ERR_FAIL_NULL_V(mesh, nullptr);

    return &mesh->dependency;
}

/* MESH INSTANCE */

// mesh_instance_create, mesh_instance_free, mesh_instance_set_skeleton, mesh_instance_set_blend_shape_weight,
// _mesh_instance_clear, _mesh_instance_add_surface, _mesh_instance_add_surface_buffer, _mesh_instance_remove_surface,
// mesh_instance_check_for_update, mesh_instance_set_canvas_item_transform and update_mesh_instances: checkpoint 6.

VertexFormatId MeshStorage::MeshSurfaceGenerateVertexFormat(std::uint64_t surfaceFormat, std::uint64_t inputMask,
                                                            bool instancedSurface, bool inputMotionVectors,
                                                            bool pointSizeEmulated, std::uint32_t &rPositionStride) {
    std::vector<VertexAttribute> attributes;
    std::uint32_t normalTangentStride = 0;
    std::uint32_t attributeStride = 0;
    std::uint32_t skinStride = 0;

    rPositionStride = 0;

    for (int i = 0; i < RSE::ARRAY_INDEX; i++) {
        VertexAttribute vd;
        vd.location = std::uint32_t(i);

        if (!(surfaceFormat & (1ULL << i))) {
            vd.stride = kDefaultBufferStride;
            switch (i) {
            case RSE::ARRAY_VERTEX:
            case RSE::ARRAY_NORMAL:
                vd.format = DataFormat::R32G32B32Sfloat;
                break;
            case RSE::ARRAY_TEX_UV:
            case RSE::ARRAY_TEX_UV2:
                vd.format = DataFormat::R32G32Sfloat;
                break;
            case RSE::ARRAY_BONES:
                vd.format = DataFormat::R32G32B32A32Uint;
                break;
            case RSE::ARRAY_TANGENT:
            case RSE::ARRAY_COLOR:
            case RSE::ARRAY_CUSTOM0:
            case RSE::ARRAY_CUSTOM1:
            case RSE::ARRAY_CUSTOM2:
            case RSE::ARRAY_CUSTOM3:
            case RSE::ARRAY_WEIGHTS:
                vd.format = DataFormat::R32G32B32A32Sfloat;
                break;
            default:
                RUNIC_ASSERT(false && "Unknown vertex format element.");
                break;
            }
        } else {
            // Mark that it needs a stride set (default uses 0).
            vd.stride = kStrideToSet;

            switch (i) {
            case RSE::ARRAY_VERTEX: {
                vd.offset = rPositionStride;

                if (surfaceFormat & RSE::ARRAY_FLAG_USE_2D_VERTICES) {
                    vd.format = DataFormat::R32G32Sfloat;
                    rPositionStride = sizeof(float) * kVertex2dFloats;
                } else {
                    if (!instancedSurface && (surfaceFormat & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                        vd.format = DataFormat::R16G16B16A16Unorm;
                        rPositionStride = kCompressedVertexSize;
                    } else {
                        vd.format = DataFormat::R32G32B32Sfloat;
                        rPositionStride = sizeof(float) * kVertex3dFloats;
                    }
                }

            } break;
            case RSE::ARRAY_NORMAL: {
                vd.offset = 0;

                if (!instancedSurface && (surfaceFormat & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                    vd.format = DataFormat::R16G16Unorm;
                    normalTangentStride += kOctahedralSize;
                } else {
                    vd.format = DataFormat::R16G16B16A16Unorm;
                    // A small trick here: if we are uncompressed and we have normals, but no tangents. We need
                    // the shader to think there are 4 components to "axis_tangent_attrib". So we give a size of 4,
                    // but a stride based on only having 2 elements.
                    if (!(surfaceFormat & RSE::ARRAY_FORMAT_TANGENT)) {
                        normalTangentStride += kOctahedralSize;
                    } else {
                        normalTangentStride += kNormalTangentSize;
                    }
                }
            } break;
            case RSE::ARRAY_TANGENT: {
                vd.stride = kDefaultBufferStride;
                vd.format = DataFormat::R32G32B32A32Sfloat;
            } break;
            case RSE::ARRAY_COLOR: {
                vd.offset = attributeStride;

                vd.format = DataFormat::R8G8B8A8Unorm;
                attributeStride += kColorSize;
            } break;
            case RSE::ARRAY_TEX_UV: {
                vd.offset = attributeStride;
                if (surfaceFormat & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
                    vd.format = DataFormat::R16G16Unorm;
                    attributeStride += kCompressedUvSize;
                } else {
                    vd.format = DataFormat::R32G32Sfloat;
                    attributeStride += kUvSize;
                }

            } break;
            case RSE::ARRAY_TEX_UV2: {
                vd.offset = attributeStride;
                if (surfaceFormat & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
                    vd.format = DataFormat::R16G16Unorm;
                    attributeStride += kCompressedUvSize;
                } else {
                    vd.format = DataFormat::R32G32Sfloat;
                    attributeStride += kUvSize;
                }
            } break;
            case RSE::ARRAY_CUSTOM0:
            case RSE::ARRAY_CUSTOM1:
            case RSE::ARRAY_CUSTOM2:
            case RSE::ARRAY_CUSTOM3: {
                vd.offset = attributeStride;

                int idx = i - RSE::ARRAY_CUSTOM0;
                std::uint32_t fmt = (surfaceFormat >> kCustomFormatShifts[idx]) & RSE::ARRAY_FORMAT_CUSTOM_MASK;
                vd.format = kCustomFormatsRd[fmt];
                attributeStride += kCustomFormatSizes[fmt];
            } break;
            case RSE::ARRAY_BONES: {
                vd.offset = skinStride;

                vd.format = DataFormat::R16G16B16A16Uint;
                skinStride += kBonesSize;
            } break;
            case RSE::ARRAY_WEIGHTS: {
                vd.offset = skinStride;

                vd.format = DataFormat::R16G16B16A16Unorm;
                skinStride += kWeightsSize;
            } break;
            }

            if (pointSizeEmulated) {
                vd.frequency = VertexFrequency::Instance;
            }
        }

        if (!(inputMask & (1ULL << i))) {
            continue; // Shader does not need this, skip it (but computing stride was important anyway)
        }

        attributes.push_back(vd);

        if (inputMotionVectors) {
            // Since the previous vertex, normal and tangent can't be part of the vertex format but they are required
            // when motion vectors are enabled, we opt to push a copy of the vertex attribute with a different location.
            switch (i) {
            case RSE::ARRAY_VERTEX: {
                vd.location = ATTRIBUTE_LOCATION_PREV_VERTEX;
            } break;
            case RSE::ARRAY_NORMAL: {
                vd.location = ATTRIBUTE_LOCATION_PREV_NORMAL;
            } break;
            case RSE::ARRAY_TANGENT: {
                vd.location = ATTRIBUTE_LOCATION_PREV_TANGENT;
            } break;
            }

            if (int(vd.location) != i) {
                attributes.push_back(vd);
            }
        }
    }

    // Update final stride.
    for (std::size_t i = 0; i < attributes.size(); i++) {
        if (attributes[i].stride == kDefaultBufferStride) {
            // Default location.
            continue;
        }

        int loc = int(attributes[i].location);
        if (loc == RSE::ARRAY_VERTEX || loc == ATTRIBUTE_LOCATION_PREV_VERTEX) {
            attributes[i].stride = rPositionStride;
        } else if ((loc < RSE::ARRAY_COLOR) ||
                   ((loc >= ATTRIBUTE_LOCATION_PREV_NORMAL) && (loc <= ATTRIBUTE_LOCATION_PREV_TANGENT))) {
            attributes[i].stride = normalTangentStride;
        } else if (loc < RSE::ARRAY_BONES) {
            attributes[i].stride = attributeStride;
        } else {
            attributes[i].stride = skinStride;
        }
    }

    return m_Device.VertexFormatCreate(attributes);
}

void MeshStorage::MeshSurfaceGenerateVersionForInputMask(Mesh::Surface::Version &v, Mesh::Surface *s,
                                                         std::uint64_t inputMask, bool inputMotionVectors,
                                                         bool pointSizeEmulated) {
    // Godot's mis (a mesh instance's surface) and its current and previous buffers: checkpoint 6; without one, the
    // surface's own buffers and buffer index 0.
    constexpr std::uint32_t kCurrentBuffer = 0;
    constexpr std::uint32_t kPreviousBuffer = 0;
    constexpr bool kInstancedSurface = false;
    // An emulated point size draws each point as an instance of a quad: the array has no vertices.
    constexpr std::uint32_t kNoVertices = 0;
    std::uint32_t positionStride = 0;
    v.vertexFormat = MeshSurfaceGenerateVertexFormat(s->format, inputMask, kInstancedSurface, inputMotionVectors,
                                                     pointSizeEmulated, positionStride);

    std::vector<BufferId> buffers;
    std::vector<std::uint64_t> offsets;
    BufferId buffer;
    std::uint64_t offset = 0;
    for (int i = 0; i < RSE::ARRAY_INDEX; i++) {
        offset = 0;

        if (!(s->format & (1ULL << i))) {
            // Not supplied by surface, use default buffers.
            buffer = m_MeshDefaultRdBuffers[i];
        } else {
            // Supplied by surface, use buffer.
            switch (i) {
            case RSE::ARRAY_VERTEX:
            case RSE::ARRAY_NORMAL:
                offset = i == RSE::ARRAY_NORMAL ? std::uint64_t(positionStride) * s->vertexCount : 0;
                buffer = s->vertexBuffer;
                break;
            case RSE::ARRAY_TANGENT:
                buffer = m_MeshDefaultRdBuffers[i];
                break;
            case RSE::ARRAY_COLOR:
            case RSE::ARRAY_TEX_UV:
            case RSE::ARRAY_TEX_UV2:
            case RSE::ARRAY_CUSTOM0:
            case RSE::ARRAY_CUSTOM1:
            case RSE::ARRAY_CUSTOM2:
            case RSE::ARRAY_CUSTOM3:
                buffer = s->attributeBuffer;
                break;
            case RSE::ARRAY_BONES:
            case RSE::ARRAY_WEIGHTS:
                buffer = s->skinBuffer;
                break;
            }
        }

        if (!(inputMask & (1ULL << i))) {
            continue; // Shader does not need this, skip it (but computing stride was important anyway)
        }

        buffers.push_back(buffer);
        offsets.push_back(offset);

        if (inputMotionVectors) {
            // Push the buffer for motion vector inputs.
            if (i == RSE::ARRAY_VERTEX || i == RSE::ARRAY_NORMAL || i == RSE::ARRAY_TANGENT) {
                // A mesh instance's previous buffer: checkpoint 6.
                buffers.push_back(buffer);

                offsets.push_back(offset);
            }
        }
    }

    v.inputMask = inputMask;
    v.currentBuffer = kCurrentBuffer;
    v.previousBuffer = kPreviousBuffer;
    v.inputMotionVectors = inputMotionVectors;
    v.pointSizeEmulated = pointSizeEmulated;
    v.vertexArray =
        m_Device.VertexArrayCreate(pointSizeEmulated ? kNoVertices : s->vertexCount, v.vertexFormat, buffers, offsets);
}

////////////////// MULTIMESH

Core::Rid MeshStorage::MultimeshAllocateInternal() { return m_MultimeshOwner.AllocateRid(); }
void MeshStorage::MultimeshInitializeInternal(Core::Rid rid) { m_MultimeshOwner.InitializeRid(rid); }

void MeshStorage::MultimeshFreeInternal(Core::Rid rid) {
    // Remove from interpolator.
    interpolationData.NotifyFreeMultimesh(rid);
    UpdateDirtyMultimeshes();
    MultimeshAllocateData(rid, kNoInstances, RSE::MULTIMESH_TRANSFORM_2D);
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(rid);
    multimesh->dependency.DeletedNotify(rid);
    m_MultimeshOwner.Free(rid);
}

void MeshStorage::MultimeshAllocateDataInternal(Core::Rid multimeshRid, int instances,
                                                RSE::MultimeshTransformFormat transformFormat, bool useColors,
                                                bool useCustomData, bool useIndirect) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);

    if (multimesh->instances == instances && multimesh->xformFormat == transformFormat &&
        multimesh->usesColors == useColors && multimesh->usesCustomData == useCustomData &&
        multimesh->indirect == useIndirect) {
        return;
    }

    if (multimesh->buffer.IsValid()) {
        m_Device.FreeRid(multimesh->buffer);
        multimesh->buffer = BufferId();
        multimesh->uniformSet2d = UniformSetId(); // cleared by dependency
        multimesh->uniformSet3d = UniformSetId(); // cleared by dependency
    }

    if (multimesh->commandBuffer.IsValid()) {
        m_Device.FreeRid(multimesh->commandBuffer);
        multimesh->commandBuffer = BufferId();
    }

    if (multimesh->dataCacheDirtyRegions) {
        multimesh->dataCacheDirtyRegions.reset();
        multimesh->dataCacheDirtyRegionCount = 0;
    }

    if (multimesh->previousDataCacheDirtyRegions) {
        multimesh->previousDataCacheDirtyRegions.reset();
        multimesh->previousDataCacheDirtyRegionCount = 0;
    }

    multimesh->instances = instances;
    multimesh->xformFormat = transformFormat;
    multimesh->usesColors = useColors;
    multimesh->colorOffsetCache =
        transformFormat == RSE::MULTIMESH_TRANSFORM_2D ? kMultimeshTransform2dFloats : kMultimeshTransform3dFloats;
    multimesh->usesCustomData = useCustomData;
    multimesh->customDataOffsetCache = multimesh->colorOffsetCache + (useColors ? kMultimeshColorFloats : 0);
    multimesh->strideCache = multimesh->customDataOffsetCache + (useCustomData ? kMultimeshCustomDataFloats : 0);
    multimesh->bufferSet = false;

    multimesh->indirect = useIndirect;

    if (useIndirect && multimesh->mesh.IsValid()) {
        MultimeshCreateIndirectCommandBuffer(multimesh);
    }

    multimesh->dataCache = std::vector<float>();
    multimesh->aabb = Math::AABB();
    multimesh->aabbDirty = false;
    multimesh->visibleInstances = std::min(multimesh->visibleInstances, multimesh->instances);
    multimesh->motionVectorsCurrentOffset = 0;
    multimesh->motionVectorsPreviousOffset = 0;
    multimesh->motionVectorsLastChange = kNeverChanged;
    multimesh->motionVectorsEnabled = false;

    if (multimesh->instances) {
        std::uint32_t bufferSize = std::uint32_t(multimesh->instances) * multimesh->strideCache * sizeof(float);
        std::vector<std::uint8_t> zeros(bufferSize);
        multimesh->buffer = m_Device.StorageBufferCreate(bufferSize, zeros);
    }

    multimesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MULTIMESH);
}

void MeshStorage::MultimeshEnableMotionVectors(MultiMesh *multimesh) {
    if (multimesh->motionVectorsEnabled) {
        return;
    }

    multimesh->motionVectorsEnabled = true;

    multimesh->motionVectorsCurrentOffset = 0;
    multimesh->motionVectorsPreviousOffset = 0;
    multimesh->motionVectorsLastChange = kNeverChanged;

    if (!multimesh->dataCache.empty()) {
        const std::vector<float> copy = multimesh->dataCache;
        multimesh->dataCache.insert(multimesh->dataCache.end(), copy.begin(), copy.end());
    }

    std::uint32_t bufferSize = std::uint32_t(multimesh->instances) * multimesh->strideCache * sizeof(float);
    std::uint32_t newBufferSize = bufferSize * 2;
    BufferId newBuffer = m_Device.StorageBufferCreate(newBufferSize);

    if (multimesh->bufferSet && multimesh->dataCache.empty()) {
        // If the buffer was set but there's no data cached in the CPU, we copy the buffer directly on the GPU.
        (void)m_Device.BufferCopy(multimesh->buffer, newBuffer, kBufferStart, kBufferStart, bufferSize);
        (void)m_Device.BufferCopy(multimesh->buffer, newBuffer, kBufferStart, bufferSize, bufferSize);
    } else if (!multimesh->dataCache.empty()) {
        // Simply upload the data cached in the CPU, which should already be doubled in size.
        RUNIC_ERR_FAIL_COND(multimesh->dataCache.size() * sizeof(float) != std::size_t(newBufferSize));
        (void)m_Device.BufferUpdate(newBuffer, kBufferStart, newBufferSize, multimesh->dataCache.data());
    }

    if (multimesh->buffer.IsValid()) {
        m_Device.FreeRid(multimesh->buffer);
    }

    multimesh->buffer = newBuffer;
    multimesh->uniformSet3d = UniformSetId(); // Cleared by dependency.

    // Invalidate any references to the buffer that was released and the uniform set that was pointing to it.
    multimesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MULTIMESH);
}

void MeshStorage::MultimeshGetMotionVectorsOffsets(Core::Rid multimeshRid, std::uint32_t &rCurrentOffset,
                                                   std::uint32_t &rPrevOffset) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    rCurrentOffset = multimesh->motionVectorsCurrentOffset;
    if (!MultimeshUsesMotionVectors(multimesh)) {
        multimesh->motionVectorsPreviousOffset = multimesh->motionVectorsCurrentOffset;
    }
    rPrevOffset = multimesh->motionVectorsPreviousOffset;
}

bool MeshStorage::MultimeshUsesMotionVectorsOffsets(Core::Rid multimeshRid) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, false);
    return MultimeshUsesMotionVectors(multimesh);
}

int MeshStorage::MultimeshGetInstanceCountInternal(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, 0);
    return multimesh->instances;
}

void MeshStorage::MultimeshSetMeshInternal(Core::Rid multimeshRid, Core::Rid mesh) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    if (multimesh->mesh == mesh) {
        return;
    }
    multimesh->mesh = mesh;

    if (multimesh->indirect) {
        RUNIC_ERR_FAIL_COND(mesh.IsNull());
        if (multimesh->commandBuffer.IsValid()) {
            m_Device.FreeRid(multimesh->commandBuffer);
            multimesh->commandBuffer = BufferId();
        }
        MultimeshCreateIndirectCommandBuffer(multimesh);
    }

    if (multimesh->instances == 0) {
        return;
    }

    if (multimesh->dataCache.size()) {
        // we have a data cache, just mark it dirt
        MultimeshMarkAllDirty(multimesh, false, true);
    } else if (multimesh->instances) {
        // need to re-create AABB unfortunately, calling this has a penalty
        if (multimesh->bufferSet) {
            std::vector<std::uint8_t> buffer = m_Device.BufferGetData(multimesh->buffer);
            const std::uint8_t *r =
                buffer.data() + multimesh->motionVectorsCurrentOffset * multimesh->strideCache * sizeof(float);
            const float *data = reinterpret_cast<const float *>(r);
            MultimeshReCreateAabb(multimesh, data, multimesh->instances);
        }
    }

    multimesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);
}

void MeshStorage::MultimeshMakeLocal(MultiMesh *multimesh) const {
    if (multimesh->dataCache.size() > 0) {
        return; // already local
    }

    // this means that the user wants to load/save individual elements,
    // for this, the data must reside on CPU, so just copy it there.
    std::uint32_t bufferSize = std::uint32_t(multimesh->instances) * multimesh->strideCache;
    if (multimesh->motionVectorsEnabled) {
        bufferSize *= 2;
    }
    multimesh->dataCache.resize(bufferSize);
    {
        float *w = multimesh->dataCache.data();

        if (multimesh->bufferSet) {
            std::vector<std::uint8_t> buffer = m_Device.BufferGetData(multimesh->buffer);
            {
                const std::uint8_t *r = buffer.data();
                std::memcpy(w, r, buffer.size());
            }
        } else {
            std::memset(w, 0, bufferSize * sizeof(float));
        }
    }
    std::uint32_t dataCacheDirtyRegionCount =
        DivisionRoundUp(std::uint32_t(multimesh->instances), kMultimeshDirtyRegionSize);
    multimesh->dataCacheDirtyRegions = std::make_unique<bool[]>(dataCacheDirtyRegionCount);
    std::memset(multimesh->dataCacheDirtyRegions.get(), 0, dataCacheDirtyRegionCount * sizeof(bool));
    multimesh->dataCacheDirtyRegionCount = 0;

    multimesh->previousDataCacheDirtyRegions = std::make_unique<bool[]>(dataCacheDirtyRegionCount);
    std::memset(multimesh->previousDataCacheDirtyRegions.get(), 0, dataCacheDirtyRegionCount * sizeof(bool));
    multimesh->previousDataCacheDirtyRegionCount = 0;
}

void MeshStorage::MultimeshUpdateMotionVectorsDataCache(MultiMesh *multimesh) {
    RUNIC_ERR_FAIL_COND(multimesh->dataCache.empty());

    if (!multimesh->motionVectorsEnabled) {
        return;
    }

    std::uint32_t frame = std::uint32_t(m_FrameNumber());
    if (multimesh->motionVectorsLastChange != frame) {
        multimesh->motionVectorsPreviousOffset = multimesh->motionVectorsCurrentOffset;
        multimesh->motionVectorsCurrentOffset =
            std::uint32_t(multimesh->instances) - multimesh->motionVectorsCurrentOffset;
        multimesh->motionVectorsLastChange = frame;

        if (multimesh->previousDataCacheDirtyRegionCount > 0) {
            std::uint8_t *data = reinterpret_cast<std::uint8_t *>(multimesh->dataCache.data());
            std::uint32_t currentOfs = multimesh->motionVectorsCurrentOffset * multimesh->strideCache * sizeof(float);
            std::uint32_t previousOfs = multimesh->motionVectorsPreviousOffset * multimesh->strideCache * sizeof(float);
            std::uint32_t visibleInstances = multimesh->visibleInstances >= 0
                                                 ? std::uint32_t(multimesh->visibleInstances)
                                                 : std::uint32_t(multimesh->instances);
            std::uint32_t visibleRegionCount =
                visibleInstances == 0 ? 0 : DivisionRoundUp(visibleInstances, kMultimeshDirtyRegionSize);
            std::uint32_t regionSize = multimesh->strideCache * kMultimeshDirtyRegionSize * sizeof(float);
            std::uint32_t size =
                multimesh->strideCache * std::uint32_t(multimesh->instances) * std::uint32_t(sizeof(float));
            for (std::uint32_t i = 0; i < visibleRegionCount; i++) {
                if (multimesh->previousDataCacheDirtyRegions[i]) {
                    std::uint32_t offset = i * regionSize;
                    std::memcpy(data + currentOfs + offset, data + previousOfs + offset,
                                std::min(regionSize, size - offset));
                }
            }
        }
    }
}

bool MeshStorage::MultimeshUsesMotionVectors(MultiMesh *multimesh) {
    return (m_FrameNumber() - multimesh->motionVectorsLastChange) < kMotionVectorFrames;
}

void MeshStorage::MultimeshMarkDirty(MultiMesh *multimesh, int index, bool aabb) {
    std::uint32_t regionIndex = std::uint32_t(index) / kMultimeshDirtyRegionSize;
    // DEBUG_ENABLED, in every build (D27).
    std::uint32_t dataCacheDirtyRegionCount =
        DivisionRoundUp(std::uint32_t(multimesh->instances), kMultimeshDirtyRegionSize);
    RUNIC_ERR_FAIL_UNSIGNED_INDEX(regionIndex, dataCacheDirtyRegionCount); // bug
    if (!multimesh->dataCacheDirtyRegions[regionIndex]) {
        multimesh->dataCacheDirtyRegions[regionIndex] = true;
        multimesh->dataCacheDirtyRegionCount++;
    }

    if (aabb) {
        multimesh->aabbDirty = true;
    }

    if (!multimesh->dirty) {
        multimesh->dirtyList = m_MultimeshDirtyList;
        m_MultimeshDirtyList = multimesh;
        multimesh->dirty = true;
    }
}

void MeshStorage::MultimeshMarkAllDirty(MultiMesh *multimesh, bool data, bool aabb) {
    if (data) {
        std::uint32_t dataCacheDirtyRegionCount =
            DivisionRoundUp(std::uint32_t(multimesh->instances), kMultimeshDirtyRegionSize);

        for (std::uint32_t i = 0; i < dataCacheDirtyRegionCount; i++) {
            if (!multimesh->dataCacheDirtyRegions[i]) {
                multimesh->dataCacheDirtyRegions[i] = true;
                multimesh->dataCacheDirtyRegionCount++;
            }
        }
    }

    if (aabb) {
        multimesh->aabbDirty = true;
    }

    if (!multimesh->dirty) {
        multimesh->dirtyList = m_MultimeshDirtyList;
        m_MultimeshDirtyList = multimesh;
        multimesh->dirty = true;
    }
}

void MeshStorage::MultimeshReCreateAabb(MultiMesh *multimesh, const float *pData, int instances) {
    RUNIC_ERR_FAIL_COND(multimesh->mesh.IsNull());
    if (multimesh->customAabb != Math::AABB()) {
        return;
    }
    Math::AABB aabb;
    Math::AABB meshAabb = MeshGetAabb(multimesh->mesh);
    for (int i = 0; i < instances; i++) {
        const float *data = pData + multimesh->strideCache * i;
        Math::Basis basis;
        Math::Vec3 origin(0.0f);

        if (multimesh->xformFormat == RSE::MULTIMESH_TRANSFORM_3D) {
            basis.rows[0][0] = data[0];
            basis.rows[0][1] = data[1];
            basis.rows[0][2] = data[2];
            origin.x = data[3];
            basis.rows[1][0] = data[4];
            basis.rows[1][1] = data[5];
            basis.rows[1][2] = data[6];
            origin.y = data[7];
            basis.rows[2][0] = data[8];
            basis.rows[2][1] = data[9];
            basis.rows[2][2] = data[10];
            origin.z = data[11];

        } else {
            basis.rows[0][0] = data[0];
            basis.rows[0][1] = data[1];
            origin.x = data[3];

            basis.rows[1][0] = data[4];
            basis.rows[1][1] = data[5];
            origin.y = data[7];
        }

        if (i == 0) {
            aabb = XformAabb(basis, origin, meshAabb);
        } else {
            aabb = aabb.Merged(XformAabb(basis, origin, meshAabb));
        }
    }

    multimesh->aabb = aabb;
}

void MeshStorage::MultimeshCreateIndirectCommandBuffer(MultiMesh *multimesh) {
    RUNIC_ERR_FAIL_COND(!multimesh->indirect);
    RUNIC_ERR_FAIL_COND(multimesh->commandBuffer.IsValid());
    Mesh *mesh = m_MeshOwner.GetOrNull(multimesh->mesh);
    RUNIC_ERR_FAIL_NULL(mesh);
    if (mesh->surfaces.size() == 0) {
        return;
    }
    std::vector<std::uint8_t> newVector(sizeof(std::uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE *
                                        mesh->surfaces.size());

    for (std::uint32_t i = 0; i < mesh->surfaces.size(); i++) {
        std::uint32_t count = MeshSurfaceGetVerticesDrawnCount(mesh->surfaces[i].get());
        newVector[i * sizeof(std::uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE] = static_cast<std::uint8_t>(count);
        newVector[i * sizeof(std::uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE + 1] =
            static_cast<std::uint8_t>(count >> 8);
        newVector[i * sizeof(std::uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE + 2] =
            static_cast<std::uint8_t>(count >> 16);
        newVector[i * sizeof(std::uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE + 3] =
            static_cast<std::uint8_t>(count >> 24);
    }

    BufferId newBuffer = m_Device.StorageBufferCreate(
        std::uint32_t(sizeof(std::uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE * mesh->surfaces.size()), newVector,
        StorageBufferUsage::DispatchIndirect);
    multimesh->commandBuffer = newBuffer;
}

void MeshStorage::MultimeshInstanceSetTransformInternal(Core::Rid multimeshRid, int index,
                                                        const Math::Mat4 &transform) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    RUNIC_ERR_FAIL_INDEX(index, multimesh->instances);
    RUNIC_ERR_FAIL_COND(multimesh->xformFormat != RSE::MULTIMESH_TRANSFORM_3D);

    MultimeshMakeLocal(multimesh);

    bool usesMotionVectors = AnyMotionVectors();
    if (usesMotionVectors) {
        MultimeshEnableMotionVectors(multimesh);
    }

    MultimeshUpdateMotionVectorsDataCache(multimesh);

    {
        float *w = multimesh->dataCache.data();

        float *dataptr = w + (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache;

        const ShaderValue::Transform3D t = ShaderValue::Transform3D::FromMat4(transform);
        dataptr[0] = t.basis.rows[0][0];
        dataptr[1] = t.basis.rows[0][1];
        dataptr[2] = t.basis.rows[0][2];
        dataptr[3] = t.origin.x;
        dataptr[4] = t.basis.rows[1][0];
        dataptr[5] = t.basis.rows[1][1];
        dataptr[6] = t.basis.rows[1][2];
        dataptr[7] = t.origin.y;
        dataptr[8] = t.basis.rows[2][0];
        dataptr[9] = t.basis.rows[2][1];
        dataptr[10] = t.basis.rows[2][2];
        dataptr[11] = t.origin.z;
    }

    MultimeshMarkDirty(multimesh, index, true);
}

void MeshStorage::MultimeshInstanceSetTransform2dInternal(Core::Rid multimeshRid, int index,
                                                          const Transform2D &transform) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    RUNIC_ERR_FAIL_INDEX(index, multimesh->instances);
    RUNIC_ERR_FAIL_COND(multimesh->xformFormat != RSE::MULTIMESH_TRANSFORM_2D);

    MultimeshMakeLocal(multimesh);
    MultimeshUpdateMotionVectorsDataCache(multimesh);

    {
        float *w = multimesh->dataCache.data();

        float *dataptr = w + (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache;

        dataptr[0] = transform.columns[0][0];
        dataptr[1] = transform.columns[1][0];
        dataptr[2] = 0;
        dataptr[3] = transform.columns[2][0];
        dataptr[4] = transform.columns[0][1];
        dataptr[5] = transform.columns[1][1];
        dataptr[6] = 0;
        dataptr[7] = transform.columns[2][1];
    }

    MultimeshMarkDirty(multimesh, index, true);
}

void MeshStorage::MultimeshInstanceSetColorInternal(Core::Rid multimeshRid, int index, const Color &color) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    RUNIC_ERR_FAIL_INDEX(index, multimesh->instances);
    RUNIC_ERR_FAIL_COND(!multimesh->usesColors);

    MultimeshMakeLocal(multimesh);
    MultimeshUpdateMotionVectorsDataCache(multimesh);

    {
        float *w = multimesh->dataCache.data();

        float *dataptr = w + (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache +
                         multimesh->colorOffsetCache;

        dataptr[0] = color.r;
        dataptr[1] = color.g;
        dataptr[2] = color.b;
        dataptr[3] = color.a;
    }

    MultimeshMarkDirty(multimesh, index, false);
}

void MeshStorage::MultimeshInstanceSetCustomDataInternal(Core::Rid multimeshRid, int index, const Color &color) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    RUNIC_ERR_FAIL_INDEX(index, multimesh->instances);
    RUNIC_ERR_FAIL_COND(!multimesh->usesCustomData);

    MultimeshMakeLocal(multimesh);
    MultimeshUpdateMotionVectorsDataCache(multimesh);

    {
        float *w = multimesh->dataCache.data();

        float *dataptr = w + (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache +
                         multimesh->customDataOffsetCache;

        dataptr[0] = color.r;
        dataptr[1] = color.g;
        dataptr[2] = color.b;
        dataptr[3] = color.a;
    }

    MultimeshMarkDirty(multimesh, index, false);
}

Core::Rid MeshStorage::MultimeshGetMeshInternal(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, Core::Rid());

    return multimesh->mesh;
}

Dependency *MeshStorage::MultimeshGetDependency(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, nullptr);

    return &multimesh->dependency;
}

Math::Mat4 MeshStorage::MultimeshInstanceGetTransformInternal(Core::Rid multimeshRid, int index) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, Math::Mat4(1.0f));
    RUNIC_ERR_FAIL_INDEX_V(index, multimesh->instances, Math::Mat4(1.0f));
    RUNIC_ERR_FAIL_COND_V(multimesh->xformFormat != RSE::MULTIMESH_TRANSFORM_3D, Math::Mat4(1.0f));

    MultimeshMakeLocal(multimesh);

    ShaderValue::Transform3D t;
    {
        const float *r = multimesh->dataCache.data();

        const float *dataptr =
            r + (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache;

        t.basis.rows[0][0] = dataptr[0];
        t.basis.rows[0][1] = dataptr[1];
        t.basis.rows[0][2] = dataptr[2];
        t.origin.x = dataptr[3];
        t.basis.rows[1][0] = dataptr[4];
        t.basis.rows[1][1] = dataptr[5];
        t.basis.rows[1][2] = dataptr[6];
        t.origin.y = dataptr[7];
        t.basis.rows[2][0] = dataptr[8];
        t.basis.rows[2][1] = dataptr[9];
        t.basis.rows[2][2] = dataptr[10];
        t.origin.z = dataptr[11];
    }

    return t.ToMat4();
}

MeshStorage::Transform2D MeshStorage::MultimeshInstanceGetTransform2dInternal(Core::Rid multimeshRid, int index) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, Transform2D());
    RUNIC_ERR_FAIL_INDEX_V(index, multimesh->instances, Transform2D());
    RUNIC_ERR_FAIL_COND_V(multimesh->xformFormat != RSE::MULTIMESH_TRANSFORM_2D, Transform2D());

    MultimeshMakeLocal(multimesh);

    Transform2D t;
    {
        const float *r = multimesh->dataCache.data();

        const float *dataptr =
            r + (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache;

        t.columns[0][0] = dataptr[0];
        t.columns[1][0] = dataptr[1];
        t.columns[2][0] = dataptr[3];
        t.columns[0][1] = dataptr[4];
        t.columns[1][1] = dataptr[5];
        t.columns[2][1] = dataptr[7];
    }

    return t;
}

Color MeshStorage::MultimeshInstanceGetColorInternal(Core::Rid multimeshRid, int index) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, Color());
    RUNIC_ERR_FAIL_INDEX_V(index, multimesh->instances, Color());
    RUNIC_ERR_FAIL_COND_V(!multimesh->usesColors, Color());

    MultimeshMakeLocal(multimesh);

    Color c;
    {
        const float *r = multimesh->dataCache.data();

        const float *dataptr = r +
                               (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache +
                               multimesh->colorOffsetCache;

        c.r = dataptr[0];
        c.g = dataptr[1];
        c.b = dataptr[2];
        c.a = dataptr[3];
    }

    return c;
}

Color MeshStorage::MultimeshInstanceGetCustomDataInternal(Core::Rid multimeshRid, int index) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, Color());
    RUNIC_ERR_FAIL_INDEX_V(index, multimesh->instances, Color());
    RUNIC_ERR_FAIL_COND_V(!multimesh->usesCustomData, Color());

    MultimeshMakeLocal(multimesh);

    Color c;
    {
        const float *r = multimesh->dataCache.data();

        const float *dataptr = r +
                               (multimesh->motionVectorsCurrentOffset + std::uint32_t(index)) * multimesh->strideCache +
                               multimesh->customDataOffsetCache;

        c.r = dataptr[0];
        c.g = dataptr[1];
        c.b = dataptr[2];
        c.a = dataptr[3];
    }

    return c;
}

void MeshStorage::MultimeshSetBufferInternal(Core::Rid multimeshRid, const std::vector<float> &buffer) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    RUNIC_ERR_FAIL_COND(buffer.size() != std::size_t(multimesh->instances * int(multimesh->strideCache)));

    bool usedMotionVectors = multimesh->motionVectorsEnabled;
    bool usesMotionVectors = AnyMotionVectors();
    if (usesMotionVectors) {
        MultimeshEnableMotionVectors(multimesh);
    }

    if (multimesh->motionVectorsEnabled) {
        std::uint32_t frame = std::uint32_t(m_FrameNumber());

        if (multimesh->motionVectorsLastChange != frame) {
            multimesh->motionVectorsPreviousOffset = multimesh->motionVectorsCurrentOffset;
            multimesh->motionVectorsCurrentOffset =
                std::uint32_t(multimesh->instances) - multimesh->motionVectorsCurrentOffset;
            multimesh->motionVectorsLastChange = frame;
        }
    }

    {
        const float *r = buffer.data();
        (void)m_Device.BufferUpdate(multimesh->buffer,
                                    multimesh->motionVectorsCurrentOffset * multimesh->strideCache * sizeof(float),
                                    std::uint32_t(buffer.size() * sizeof(float)), r);
        if (multimesh->motionVectorsEnabled && !usedMotionVectors) {
            // Motion vectors were just enabled, and the other half of the buffer will be empty.
            // Need to ensure that both halves are filled for correct operation.
            (void)m_Device.BufferUpdate(multimesh->buffer,
                                        multimesh->motionVectorsPreviousOffset * multimesh->strideCache * sizeof(float),
                                        std::uint32_t(buffer.size() * sizeof(float)), r);
        }
        multimesh->bufferSet = true;
    }

    if (multimesh->dataCache.size()) {
        float *cacheData = multimesh->dataCache.data();
        std::memcpy(cacheData + (multimesh->motionVectorsCurrentOffset * multimesh->strideCache), buffer.data(),
                    buffer.size() * sizeof(float));
        MultimeshMarkAllDirty(multimesh, true, true); // update AABB
    } else if (multimesh->mesh.IsValid()) {
        // if we have a mesh set, we need to re-generate the AABB from the new data
        const float *data = buffer.data();

        if (multimesh->customAabb == Math::AABB()) {
            MultimeshReCreateAabb(multimesh, data, multimesh->instances);
            multimesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
        }
    }
}

BufferId MeshStorage::MultimeshGetCommandBufferRdRidInternal(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, BufferId());
    return multimesh->commandBuffer;
}

BufferId MeshStorage::MultimeshGetBufferRdRidInternal(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, BufferId());
    return multimesh->buffer;
}

std::vector<float> MeshStorage::MultimeshGetBufferInternal(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, std::vector<float>());
    if (multimesh->buffer.IsNull()) {
        return std::vector<float>();
    } else {
        std::vector<float> ret;
        ret.resize(std::size_t(multimesh->instances) * multimesh->strideCache);
        float *w = ret.data();

        if (multimesh->dataCache.size()) {
            const std::uint8_t *r = reinterpret_cast<const std::uint8_t *>(multimesh->dataCache.data()) +
                                    multimesh->motionVectorsCurrentOffset * multimesh->strideCache * sizeof(float);
            std::memcpy(w, r, ret.size() * sizeof(float));
        } else {
            std::vector<std::uint8_t> buffer = m_Device.BufferGetData(multimesh->buffer);
            const std::uint8_t *r =
                buffer.data() + multimesh->motionVectorsCurrentOffset * multimesh->strideCache * sizeof(float);
            std::memcpy(w, r, ret.size() * sizeof(float));
        }
        return ret;
    }
}

void MeshStorage::MultimeshSetVisibleInstancesInternal(Core::Rid multimeshRid, int visible) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    RUNIC_ERR_FAIL_COND(visible < kAllInstancesVisible || visible > multimesh->instances);
    if (multimesh->visibleInstances == visible) {
        return;
    }

    if (multimesh->dataCache.size()) {
        // There is a data cache, but we may need to update some sections.
        MultimeshMarkAllDirty(multimesh, false, true);
        int start = multimesh->visibleInstances >= 0 ? multimesh->visibleInstances : multimesh->instances;
        for (int i = start; i < visible; i++) {
            MultimeshMarkDirty(multimesh, i, true);
        }
    }

    multimesh->visibleInstances = visible;

    if (multimesh->indirect) { // we have to update the command buffer for the instance counts, in each stride this will
                               // be the second integer.
        Mesh *mesh = m_MeshOwner.GetOrNull(multimesh->mesh);
        if (mesh != nullptr) {
            for (std::uint32_t i = 0; i < mesh->surfaces.size(); i++) {
                (void)m_Device.BufferUpdate(multimesh->commandBuffer,
                                            (i * sizeof(std::uint32_t) * INDIRECT_MULTIMESH_COMMAND_STRIDE) +
                                                sizeof(std::uint32_t),
                                            sizeof(std::uint32_t), &visible);
            }
        }
    }

    multimesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES);
}

int MeshStorage::MultimeshGetVisibleInstancesInternal(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, 0);
    return multimesh->visibleInstances;
}

void MeshStorage::MultimeshSetCustomAabbInternal(Core::Rid multimeshRid, const Math::AABB &aabb) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL(multimesh);
    multimesh->customAabb = aabb;
    multimesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
}

Math::AABB MeshStorage::MultimeshGetCustomAabbInternal(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, Math::AABB());
    return multimesh->customAabb;
}

Math::AABB MeshStorage::MultimeshGetAabbInternal(Core::Rid multimeshRid) {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V(multimesh, Math::AABB());
    if (multimesh->customAabb != Math::AABB()) {
        return multimesh->customAabb;
    }

    if (multimesh->aabbDirty) {
        UpdateDirtyMultimeshes();
    }
    return multimesh->aabb;
}

MeshStorage::MultiMeshInterpolator *MeshStorage::MultimeshGetInterpolator(Core::Rid multimeshRid) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    RUNIC_ERR_FAIL_NULL_V_MSG(multimesh, nullptr, "Multimesh not found: " + std::to_string(multimeshRid.GetId()));

    return &multimesh->interpolator;
}

UniformSetId MeshStorage::MultimeshGet3dUniformSet(Core::Rid multimeshRid, ShaderId shader, std::uint32_t set) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    if (multimesh == nullptr) {
        return UniformSetId();
    }
    if (!multimesh->uniformSet3d.IsValid()) {
        if (!multimesh->buffer.IsValid()) {
            return UniformSetId();
        }
        std::vector<Runic::Renderer::Uniform> uniforms;
        Runic::Renderer::Uniform u;
        u.uniformType = UniformType::StorageBuffer;
        u.binding = kMultimeshBufferBinding;
        u.AppendId(multimesh->buffer);
        uniforms.push_back(u);
        multimesh->uniformSet3d = m_Device.UniformSetCreate(uniforms, shader, set);
    }

    return multimesh->uniformSet3d;
}

UniformSetId MeshStorage::MultimeshGet2dUniformSet(Core::Rid multimeshRid, ShaderId shader, std::uint32_t set) const {
    MultiMesh *multimesh = m_MultimeshOwner.GetOrNull(multimeshRid);
    if (multimesh == nullptr) {
        return UniformSetId();
    }
    if (!multimesh->uniformSet2d.IsValid()) {
        if (!multimesh->buffer.IsValid()) {
            return UniformSetId();
        }
        std::vector<Runic::Renderer::Uniform> uniforms;
        Runic::Renderer::Uniform u;
        u.uniformType = UniformType::StorageBuffer;
        u.binding = kMultimeshBufferBinding;
        u.AppendId(multimesh->buffer);
        uniforms.push_back(u);
        multimesh->uniformSet2d = m_Device.UniformSetCreate(uniforms, shader, set);
    }

    return multimesh->uniformSet2d;
}

void MeshStorage::UpdateDirtyMultimeshes() {
    while (m_MultimeshDirtyList) {
        MultiMesh *multimesh = m_MultimeshDirtyList;

        if (multimesh->dataCache.size()) { // may have been cleared, so only process if it exists

            std::uint32_t visibleInstances = multimesh->visibleInstances >= 0
                                                 ? std::uint32_t(multimesh->visibleInstances)
                                                 : std::uint32_t(multimesh->instances);
            std::uint32_t bufferOffset = multimesh->motionVectorsCurrentOffset * multimesh->strideCache;
            const float *data = multimesh->dataCache.data() + bufferOffset;

            std::uint32_t totalDirtyRegions =
                multimesh->dataCacheDirtyRegionCount + multimesh->previousDataCacheDirtyRegionCount;
            if (totalDirtyRegions != 0) {
                std::uint32_t dataCacheDirtyRegionCount =
                    DivisionRoundUp(std::uint32_t(multimesh->instances), kMultimeshDirtyRegionSize);
                std::uint32_t visibleRegionCount =
                    visibleInstances == 0 ? 0 : DivisionRoundUp(visibleInstances, kMultimeshDirtyRegionSize);

                std::uint32_t regionSize = multimesh->strideCache * kMultimeshDirtyRegionSize * sizeof(float);
                if (totalDirtyRegions > kMultimeshMaxDirtyRegionUploads || totalDirtyRegions > visibleRegionCount / 2) {
                    // if there too many dirty regions, or represent the majority of regions, just copy all, else
                    // transfer cost piles up too much
                    (void)m_Device.BufferUpdate(multimesh->buffer, bufferOffset * sizeof(float),
                                                std::min(visibleRegionCount * regionSize,
                                                         std::uint32_t(multimesh->instances) * multimesh->strideCache *
                                                             std::uint32_t(sizeof(float))),
                                                data);
                } else {
                    // not that many regions? update them all
                    for (std::uint32_t i = 0; i < visibleRegionCount; i++) {
                        if (multimesh->dataCacheDirtyRegions[i] || multimesh->previousDataCacheDirtyRegions[i]) {
                            std::uint32_t offset = i * regionSize;
                            std::uint32_t size = multimesh->strideCache * std::uint32_t(multimesh->instances) *
                                                 std::uint32_t(sizeof(float));
                            std::uint32_t regionStartIndex = multimesh->strideCache * kMultimeshDirtyRegionSize * i;
                            (void)m_Device.BufferUpdate(multimesh->buffer, bufferOffset * sizeof(float) + offset,
                                                        std::min(regionSize, size - offset), &data[regionStartIndex]);
                        }
                    }
                }

                std::memcpy(multimesh->previousDataCacheDirtyRegions.get(), multimesh->dataCacheDirtyRegions.get(),
                            dataCacheDirtyRegionCount * sizeof(bool));
                std::memset(multimesh->dataCacheDirtyRegions.get(), 0, dataCacheDirtyRegionCount * sizeof(bool));

                multimesh->previousDataCacheDirtyRegionCount = multimesh->dataCacheDirtyRegionCount;
                multimesh->dataCacheDirtyRegionCount = 0;
            }

            if (multimesh->aabbDirty) {
                // aabb is dirty..
                multimesh->aabbDirty = false;
                if (multimesh->customAabb == Math::AABB()) {
                    MultimeshReCreateAabb(multimesh, data, int(visibleInstances));
                    multimesh->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
                }
            }
        }

        m_MultimeshDirtyList = multimesh->dirtyList;

        multimesh->dirtyList = nullptr;
        multimesh->dirty = false;
    }

    m_MultimeshDirtyList = nullptr;
}

/* SKELETON API */

// skeleton_allocate, skeleton_initialize, skeleton_free, _skeleton_make_dirty, skeleton_allocate_data,
// skeleton_set_base_transform_2d, skeleton_get_bone_count, skeleton_bone_set_transform, skeleton_bone_get_transform,
// skeleton_bone_set_transform_2d, skeleton_bone_get_transform_2d, _update_dirty_skeletons and
// skeleton_update_dependency: checkpoint 6.

} // namespace Runic::Renderer::Detail
