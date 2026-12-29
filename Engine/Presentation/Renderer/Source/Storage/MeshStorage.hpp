#pragma once
/**************************************************************************/
/*  mesh_storage.h                                                        */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/mesh_storage.h; rewritten in Runic types.
// Godot's RendererRD::MeshStorage: meshes (surfaces packed as RenderingServer packs them: SurfaceArrays.hpp), the
// vertex formats and vertex arrays a surface gives each shader's inputs, multimeshes with their dirty regions, motion
// vector halves and indirect command buffers. A storage over the device it is given (no singletons, D109). Godot's
// Vector and LocalVector are std::vector, its memrealloc'd arrays std::vector, its Surface pointers std::unique_ptr,
// its HashSet std::unordered_set. The frame number Godot's rasterizer gives and the viewports' and compositor effects'
// motion vector counts come from sources the program sets (D115), at Godot's initial values until then. The mesh
// instances, the skeletons and the skeleton shader come with checkpoint 6 (D90), named in place below.
// Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Color.hpp"
#include "Device/ErrorChecks.hpp"
#include "Math.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "RidOwner.hpp"
#include "SpinLock.hpp"
#include "Storage/RendererMeshStorage.hpp"
#include "Storage/RendererUtilities.hpp"
#include "Storage/SurfaceArrays.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class RenderingDevice;

class MeshStorage : public RendererMeshStorage {
  public:
    enum DefaultRDBuffer {
        DEFAULT_RD_BUFFER_VERTEX,
        DEFAULT_RD_BUFFER_NORMAL,
        DEFAULT_RD_BUFFER_TANGENT,
        DEFAULT_RD_BUFFER_COLOR,
        DEFAULT_RD_BUFFER_TEX_UV,
        DEFAULT_RD_BUFFER_TEX_UV2,
        DEFAULT_RD_BUFFER_CUSTOM0,
        DEFAULT_RD_BUFFER_CUSTOM1,
        DEFAULT_RD_BUFFER_CUSTOM2,
        DEFAULT_RD_BUFFER_CUSTOM3,
        DEFAULT_RD_BUFFER_BONES,
        DEFAULT_RD_BUFFER_WEIGHTS,
        DEFAULT_RD_BUFFER_MAX,
    };

    enum IndirectMultiMesh : std::uint32_t { INDIRECT_MULTIMESH_COMMAND_STRIDE = 5 };

    // A multimesh's visible_instances when every instance draws.
    static constexpr int kAllInstancesVisible = -1;

  private:
    RenderingDevice &m_Device;

    BufferId m_DefaultRdStorageBuffer;

    /* Mesh */

    BufferId m_MeshDefaultRdBuffers[DEFAULT_RD_BUFFER_MAX];

    struct Mesh {
        struct Surface {
            RSE::PrimitiveType primitive = RSE::PRIMITIVE_POINTS;
            std::uint64_t format = 0;

            std::uint32_t vertexCount = 0;
            BufferId vertexBuffer;
            std::uint32_t vertexBufferSize = 0;

            BufferId attributeBuffer;
            std::uint32_t attributeBufferSize = 0;

            BufferId skinBuffer;
            std::uint32_t skinBufferSize = 0;

            // A different pipeline needs to be allocated
            // depending on the inputs available in the
            // material.
            // There are never that many geometry/material
            // combinations, so a simple array is the most
            // cache-efficient structure.

            struct Version {
                std::uint64_t inputMask = 0;
                std::uint32_t currentBuffer = 0;
                std::uint32_t previousBuffer = 0;
                bool inputMotionVectors = false;
                bool pointSizeEmulated = false;
                VertexFormatId vertexFormat = 0;
                VertexArrayId vertexArray;
            };

            Core::SpinLock versionLock;    // needed to access versions
            std::vector<Version> versions; // allocated on demand

            BufferId indexBuffer;
            std::uint32_t indexBufferSize = 0;
            IndexArrayId indexArray;
            std::uint32_t indexCount = 0;

            struct LOD {
                float edgeLength = 0.0f;
                std::uint32_t indexCount = 0;
                BufferId indexBuffer;
                std::uint32_t indexBufferSize = 0;
                IndexArrayId indexArray;
            };

            std::vector<LOD> lods;

            Math::AABB aabb;

            std::vector<Math::AABB> boneAabbs;

            // Transform used in runtime bone AABBs compute.
            // As bone AABBs are saved in Mesh space, but bones animation is in Skeleton space.
            Math::Mat4 meshToSkeletonXform{1.0f};

            Math::Vec4 uvScale{0.0f};

            BufferId blendShapeBuffer;
            std::uint32_t blendShapeBufferSize = 0;

            Core::Rid material;

            std::uint32_t renderIndex = 0;
            std::uint64_t renderPass = 0;

            std::uint32_t multimeshRenderIndex = 0;
            std::uint64_t multimeshRenderPass = 0;

            std::uint32_t particlesRenderIndex = 0;
            std::uint64_t particlesRenderPass = 0;

            // uniform_set (the skeleton shader's surface set, made for a surface used as storage): checkpoint 6.
        };

        std::uint32_t blendShapeCount = 0;
        RSE::BlendShapeMode blendShapeMode = RSE::BLEND_SHAPE_MODE_NORMALIZED;

        std::vector<std::unique_ptr<Surface>> surfaces;

        bool hasBoneWeights = false;

        Math::AABB aabb;
        Math::AABB customAabb;
        std::uint64_t skeletonAabbVersion = 0;
        Core::Rid skeletonAabbRid;

        std::vector<Core::Rid> materialCache;

        // instances (the mesh's MeshInstances): checkpoint 6.

        Core::Rid shadowMesh;
        std::unordered_set<Mesh *> shadowOwners;

        std::string path;

        Dependency dependency;
    };

    mutable Core::RidOwner<Mesh, true> m_MeshOwner;

    /* Mesh Instance API */

    // MeshInstance, _mesh_instance_clear, _mesh_instance_add_surface, _mesh_instance_add_surface_buffer,
    // _mesh_instance_remove_surface, the mesh instance owner and the dirty weight and array lists: checkpoint 6.

    VertexFormatId MeshSurfaceGenerateVertexFormat(std::uint64_t surfaceFormat, std::uint64_t inputMask,
                                                   bool instancedSurface, bool inputMotionVectors,
                                                   bool pointSizeEmulated, std::uint32_t &rPositionStride);
    // Godot's _mesh_surface_generate_version_for_input_mask; its mesh instance surface (mis) and buffers come with
    // checkpoint 6.
    void MeshSurfaceGenerateVersionForInputMask(Mesh::Surface::Version &v, Mesh::Surface *s, std::uint64_t inputMask,
                                                bool inputMotionVectors, bool pointSizeEmulated);
    void MeshSurfaceClear(Mesh *mesh, int surface);

    /* MultiMesh */

    // Godot's motion_vectors_last_change of -1: no change yet.
    static constexpr std::uint64_t kNeverChanged = UINT64_MAX;

    struct MultiMesh {
        Core::Rid mesh;
        int instances = 0;
        RSE::MultimeshTransformFormat xformFormat = RSE::MULTIMESH_TRANSFORM_3D;
        bool usesColors = false;
        bool usesCustomData = false;
        int visibleInstances = kAllInstancesVisible;
        Math::AABB aabb;
        Math::AABB customAabb;
        bool aabbDirty = false;
        bool bufferSet = false;
        bool indirect = false;
        bool motionVectorsEnabled = false;
        std::uint32_t motionVectorsCurrentOffset = 0;
        std::uint32_t motionVectorsPreviousOffset = 0;
        std::uint64_t motionVectorsLastChange = kNeverChanged;
        std::uint32_t strideCache = 0;
        std::uint32_t colorOffsetCache = 0;
        std::uint32_t customDataOffsetCache = 0;

        std::vector<float> dataCache; // used if individual setting is used
        std::unique_ptr<bool[]> dataCacheDirtyRegions;
        std::uint32_t dataCacheDirtyRegionCount = 0;
        std::unique_ptr<bool[]> previousDataCacheDirtyRegions;
        std::uint32_t previousDataCacheDirtyRegionCount = 0;

        BufferId buffer; // storage buffer
        UniformSetId uniformSet3d;
        UniformSetId uniformSet2d;
        BufferId commandBuffer; // used if indirect setting is used

        bool dirty = false;
        MultiMesh *dirtyList = nullptr;

        RendererMeshStorage::MultiMeshInterpolator interpolator;

        Dependency dependency;
    };

    mutable Core::RidOwner<MultiMesh, true> m_MultimeshOwner;

    MultiMesh *m_MultimeshDirtyList = nullptr;

    void MultimeshMakeLocal(MultiMesh *multimesh) const;
    void MultimeshEnableMotionVectors(MultiMesh *multimesh);
    void MultimeshUpdateMotionVectorsDataCache(MultiMesh *multimesh);
    bool MultimeshUsesMotionVectors(MultiMesh *multimesh);
    void MultimeshMarkDirty(MultiMesh *multimesh, int index, bool aabb);
    void MultimeshMarkAllDirty(MultiMesh *multimesh, bool data, bool aabb);
    void MultimeshReCreateAabb(MultiMesh *multimesh, const float *data, int instances);
    void MultimeshCreateIndirectCommandBuffer(MultiMesh *multimesh);

    /* Skeleton */

    // SkeletonShader, Skeleton, the skeleton owner, _skeleton_make_dirty and the skeleton dirty list: checkpoint 6.

    enum AttributeLocation {
        ATTRIBUTE_LOCATION_PREV_VERTEX = 12,
        ATTRIBUTE_LOCATION_PREV_NORMAL = 13,
        ATTRIBUTE_LOCATION_PREV_TANGENT = 14
    };

    // Godot's RSG::rasterizer->get_frame_number(), RSG::viewport->get_num_viewports_with_motion_vectors() and
    // RendererCompositorStorage::get_num_compositor_effects_with_motion_vectors() (D115).
    std::function<std::uint64_t()> m_FrameNumber;
    std::function<int()> m_NumViewportsWithMotionVectors;
    std::function<int()> m_NumCompositorEffectsWithMotionVectors;
    // Whether a viewport or a compositor effect uses motion vectors (the test Godot repeats in two functions).
    bool AnyMotionVectors() const;

  public:
    explicit MeshStorage(RenderingDevice &device);
    virtual ~MeshStorage();
    MeshStorage(const MeshStorage &) = delete;
    MeshStorage &operator=(const MeshStorage &) = delete;

    // Godot's RendererCompositorRD::frame starts at 1; its viewports and compositor effects with motion vectors at 0.
    static constexpr std::uint64_t kInitialFrameNumber = 1;
    void SetFrameNumberSource(std::function<std::uint64_t()> frameNumber) { m_FrameNumber = std::move(frameNumber); }
    void SetMotionVectorsSources(std::function<int()> numViewportsWithMotionVectors,
                                 std::function<int()> numCompositorEffectsWithMotionVectors) {
        m_NumViewportsWithMotionVectors = std::move(numViewportsWithMotionVectors);
        m_NumCompositorEffectsWithMotionVectors = std::move(numCompositorEffectsWithMotionVectors);
    }

    // Godot's RenderingServer::warn_on_surface_upgrade and surface_upgrade_callback, which mesh_add_surface's
    // fix_surface_compatibility reads (kept here: no globals).
    SurfaceUpgrade surfaceUpgrade;

    bool Free(Core::Rid rid);

    BufferId GetDefaultRdStorageBuffer() const { return m_DefaultRdStorageBuffer; }

    /* MESH API */

    bool OwnsMesh(Core::Rid rid) { return m_MeshOwner.Owns(rid); }

    Core::Rid MeshAllocate() override;
    void MeshInitialize(Core::Rid mesh) override;
    void MeshFree(Core::Rid rid) override;

    void MeshSetBlendShapeCount(Core::Rid mesh, int blendShapeCount) override;

    /// Return stride
    void MeshAddSurface(Core::Rid mesh, const SurfaceData &surface) override;

    int MeshGetBlendShapeCount(Core::Rid mesh) const override;

    void MeshSetBlendShapeMode(Core::Rid mesh, RSE::BlendShapeMode mode) override;
    RSE::BlendShapeMode MeshGetBlendShapeMode(Core::Rid mesh) const override;

    void MeshSurfaceUpdateVertexRegion(Core::Rid mesh, int surface, int offset,
                                       const std::vector<std::uint8_t> &data) override;
    void MeshSurfaceUpdateAttributeRegion(Core::Rid mesh, int surface, int offset,
                                          const std::vector<std::uint8_t> &data) override;
    void MeshSurfaceUpdateSkinRegion(Core::Rid mesh, int surface, int offset,
                                     const std::vector<std::uint8_t> &data) override;
    void MeshSurfaceUpdateIndexRegion(Core::Rid mesh, int surface, int offset,
                                      const std::vector<std::uint8_t> &data) override;

    void MeshSurfaceSetMaterial(Core::Rid mesh, int surface, Core::Rid material) override;
    Core::Rid MeshSurfaceGetMaterial(Core::Rid mesh, int surface) const override;

    SurfaceData MeshGetSurface(Core::Rid mesh, int surface) const override;

    BufferId MeshSurfaceGetVertexBufferRdRid(Core::Rid mesh, int surface) const override;
    BufferId MeshSurfaceGetAttributeBufferRdRid(Core::Rid mesh, int surface) const override;
    BufferId MeshSurfaceGetSkinBufferRdRid(Core::Rid mesh, int surface) const override;
    BufferId MeshSurfaceGetIndexBufferRdRid(Core::Rid mesh, int surface) const override;

    int MeshGetSurfaceCount(Core::Rid mesh) const override;

    void MeshSetCustomAabb(Core::Rid mesh, const Math::AABB &aabb) override;
    Math::AABB MeshGetCustomAabb(Core::Rid mesh) const override;

    Math::AABB MeshGetAabb(Core::Rid mesh, Core::Rid skeleton = Core::Rid()) override;
    void MeshSetShadowMesh(Core::Rid mesh, Core::Rid shadowMesh) override;

    void MeshSetPath(Core::Rid mesh, const std::string &path) override;
    std::string MeshGetPath(Core::Rid mesh) const override;

    void MeshClear(Core::Rid mesh) override;
    void MeshSurfaceRemove(Core::Rid mesh, int surface) override;

    void MeshDebugUsage(std::vector<MeshInfo> *info) override;

    bool MeshNeedsInstance(Core::Rid mesh, bool hasSkeleton) override;

    const Core::Rid *MeshGetSurfaceCountAndMaterials(Core::Rid mesh, std::uint32_t &rSurfaceCount) {
        Mesh *meshData = m_MeshOwner.GetOrNull(mesh);
        RUNIC_ERR_FAIL_NULL_V(meshData, nullptr);
        rSurfaceCount = std::uint32_t(meshData->surfaces.size());
        if (rSurfaceCount == 0) {
            return nullptr;
        }
        if (meshData->materialCache.empty()) {
            meshData->materialCache.resize(meshData->surfaces.size());
            for (std::uint32_t i = 0; i < rSurfaceCount; i++) {
                meshData->materialCache[i] = meshData->surfaces[i]->material;
            }
        }

        return meshData->materialCache.data();
    }

    void *MeshGetSurface(Core::Rid mesh, std::uint32_t surfaceIndex) {
        Mesh *meshData = m_MeshOwner.GetOrNull(mesh);
        RUNIC_ERR_FAIL_NULL_V(meshData, nullptr);
        RUNIC_ERR_FAIL_UNSIGNED_INDEX_V(surfaceIndex, meshData->surfaces.size(), nullptr);

        return meshData->surfaces[surfaceIndex].get();
    }

    Core::Rid MeshGetShadowMesh(Core::Rid mesh) {
        Mesh *meshData = m_MeshOwner.GetOrNull(mesh);
        RUNIC_ERR_FAIL_NULL_V(meshData, Core::Rid());

        return meshData->shadowMesh;
    }

    RSE::PrimitiveType MeshSurfaceGetPrimitive(void *surface) {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        return s->primitive;
    }

    std::uint32_t MeshSurfaceGetVertexCount(void *surface) {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        return s->vertexCount;
    }

    bool MeshSurfaceHasLod(void *surface) const {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        return !s->lods.empty();
    }

    std::uint32_t MeshSurfaceGetVerticesDrawnCount(void *surface) const {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        return s->indexCount ? s->indexCount : s->vertexCount;
    }

    Math::AABB MeshSurfaceGetAabb(void *surface) {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        return s->aabb;
    }

    std::uint64_t MeshSurfaceGetFormat(void *surface) {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        return s->format;
    }

    Math::Vec4 MeshSurfaceGetUvScale(void *surface) {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        return s->uvScale;
    }

    std::uint32_t MeshSurfaceGetLod(void *surface, float modelScale, float distanceThreshold, float meshLodThreshold,
                                    std::uint32_t &rIndexCount) const {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);

        std::int32_t currentLod = kNoLod;
        rIndexCount = s->indexCount;
        for (std::uint32_t i = 0; i < s->lods.size(); i++) {
            float screenSize = s->lods[i].edgeLength * modelScale / distanceThreshold;
            if (screenSize > meshLodThreshold) {
                break;
            }
            currentLod = std::int32_t(i);
        }
        if (currentLod == kNoLod) {
            return 0;
        } else {
            rIndexCount = s->lods[currentLod].indexCount;
            return std::uint32_t(currentLod) + 1;
        }
    }

    IndexArrayId MeshSurfaceGetIndexArray(void *surface, std::uint32_t lod) const {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);

        if (lod == 0) {
            return s->indexArray;
        } else {
            return s->lods[lod - 1].indexArray;
        }
    }

    void MeshSurfaceGetVertexArraysAndFormat(void *surface, std::uint64_t inputMask, bool inputMotionVectors,
                                             bool pointSizeEmulated, VertexArrayId &rVertexArrayRd,
                                             VertexFormatId &rVertexFormat) {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);

        s->versionLock.Lock();

        // there will never be more than, at much, 3 or 4 versions, so iterating is the fastest way

        for (std::uint32_t i = 0; i < s->versions.size(); i++) {
            if (s->versions[i].inputMask != inputMask || s->versions[i].inputMotionVectors != inputMotionVectors ||
                s->versions[i].pointSizeEmulated != pointSizeEmulated) {
                // Find the version that matches the inputs required.
                continue;
            }

            // we have this version, hooray
            rVertexFormat = s->versions[i].vertexFormat;
            rVertexArrayRd = s->versions[i].vertexArray;
            s->versionLock.Unlock();
            return;
        }

        const std::uint32_t version = std::uint32_t(s->versions.size());
        s->versions.resize(s->versions.size() + 1);

        MeshSurfaceGenerateVersionForInputMask(s->versions[version], s, inputMask, inputMotionVectors,
                                               pointSizeEmulated);

        rVertexFormat = s->versions[version].vertexFormat;
        rVertexArrayRd = s->versions[version].vertexArray;

        s->versionLock.Unlock();
    }

    // mesh_instance_surface_get_vertex_arrays_and_format: checkpoint 6.

    BufferId MeshGetDefaultRdBuffer(DefaultRDBuffer buffer) {
        RUNIC_ERR_FAIL_INDEX_V(buffer, DEFAULT_RD_BUFFER_MAX, BufferId());
        return m_MeshDefaultRdBuffers[buffer];
    }

    std::uint32_t MeshSurfaceGetRenderPassIndex(Core::Rid mesh, std::uint32_t surfaceIndex, std::uint64_t renderPass,
                                                std::uint32_t *rIndex) {
        Mesh *meshData = m_MeshOwner.GetOrNull(mesh);
        Mesh::Surface *s = meshData->surfaces[surfaceIndex].get();

        if (s->renderPass != renderPass) {
            (*rIndex)++;
            s->renderPass = renderPass;
            s->renderIndex = *rIndex;
        }

        return s->renderIndex;
    }

    std::uint32_t MeshSurfaceGetMultimeshRenderPassIndex(Core::Rid mesh, std::uint32_t surfaceIndex,
                                                         std::uint64_t renderPass, std::uint32_t *rIndex) {
        Mesh *meshData = m_MeshOwner.GetOrNull(mesh);
        Mesh::Surface *s = meshData->surfaces[surfaceIndex].get();

        if (s->multimeshRenderPass != renderPass) {
            (*rIndex)++;
            s->multimeshRenderPass = renderPass;
            s->multimeshRenderIndex = *rIndex;
        }

        return s->multimeshRenderIndex;
    }

    std::uint32_t MeshSurfaceGetParticlesRenderPassIndex(Core::Rid mesh, std::uint32_t surfaceIndex,
                                                         std::uint64_t renderPass, std::uint32_t *rIndex) {
        Mesh *meshData = m_MeshOwner.GetOrNull(mesh);
        Mesh::Surface *s = meshData->surfaces[surfaceIndex].get();

        if (s->particlesRenderPass != renderPass) {
            (*rIndex)++;
            s->particlesRenderPass = renderPass;
            s->particlesRenderIndex = *rIndex;
        }

        return s->particlesRenderIndex;
    }

    VertexFormatId MeshSurfaceGetVertexFormat(void *surface, std::uint64_t inputMask, bool instancedSurface,
                                              bool inputMotionVectors, bool pointSizeEmulated) {
        Mesh::Surface *s = reinterpret_cast<Mesh::Surface *>(surface);
        std::uint32_t positionStride = 0;
        return MeshSurfaceGenerateVertexFormat(s->format, inputMask, instancedSurface, inputMotionVectors,
                                               pointSizeEmulated, positionStride);
    }

    Dependency *MeshGetDependency(Core::Rid mesh) const;

    /* MESH INSTANCE API */

    // owns_mesh_instance, mesh_instance_create, mesh_instance_free, mesh_instance_set_skeleton,
    // mesh_instance_set_blend_shape_weight, mesh_instance_check_for_update, mesh_instance_set_canvas_item_transform
    // and update_mesh_instances: checkpoint 6.

    /* MULTIMESH API */

    bool OwnsMultimesh(Core::Rid rid) { return m_MultimeshOwner.Owns(rid); }

    Core::Rid MultimeshAllocateInternal() override;
    void MultimeshInitializeInternal(Core::Rid multimesh) override;
    void MultimeshFreeInternal(Core::Rid rid) override;

    void MultimeshAllocateDataInternal(Core::Rid multimesh, int instances,
                                       RSE::MultimeshTransformFormat transformFormat, bool useColors = false,
                                       bool useCustomData = false, bool useIndirect = false) override;
    int MultimeshGetInstanceCountInternal(Core::Rid multimesh) const override;

    void MultimeshSetMeshInternal(Core::Rid multimesh, Core::Rid mesh) override;
    void MultimeshInstanceSetTransformInternal(Core::Rid multimesh, int index, const Math::Mat4 &transform) override;
    void MultimeshInstanceSetTransform2dInternal(Core::Rid multimesh, int index, const Transform2D &transform) override;
    void MultimeshInstanceSetColorInternal(Core::Rid multimesh, int index, const Color &color) override;
    void MultimeshInstanceSetCustomDataInternal(Core::Rid multimesh, int index, const Color &color) override;

    Core::Rid MultimeshGetMeshInternal(Core::Rid multimesh) const override;

    Math::Mat4 MultimeshInstanceGetTransformInternal(Core::Rid multimesh, int index) const override;
    Transform2D MultimeshInstanceGetTransform2dInternal(Core::Rid multimesh, int index) const override;
    Color MultimeshInstanceGetColorInternal(Core::Rid multimesh, int index) const override;
    Color MultimeshInstanceGetCustomDataInternal(Core::Rid multimesh, int index) const override;

    void MultimeshSetBufferInternal(Core::Rid multimesh, const std::vector<float> &buffer) override;
    BufferId MultimeshGetCommandBufferRdRidInternal(Core::Rid multimesh) const override;
    BufferId MultimeshGetBufferRdRidInternal(Core::Rid multimesh) const override;
    std::vector<float> MultimeshGetBufferInternal(Core::Rid multimesh) const override;

    void MultimeshSetVisibleInstancesInternal(Core::Rid multimesh, int visible) override;
    int MultimeshGetVisibleInstancesInternal(Core::Rid multimesh) const override;

    void MultimeshSetCustomAabbInternal(Core::Rid multimesh, const Math::AABB &aabb) override;
    Math::AABB MultimeshGetCustomAabbInternal(Core::Rid multimesh) const override;

    Math::AABB MultimeshGetAabbInternal(Core::Rid multimesh) override;

    MultiMeshInterpolator *MultimeshGetInterpolator(Core::Rid multimesh) const override;

    void UpdateDirtyMultimeshes();
    void MultimeshGetMotionVectorsOffsets(Core::Rid multimesh, std::uint32_t &rCurrentOffset,
                                          std::uint32_t &rPrevOffset);
    bool MultimeshUsesMotionVectorsOffsets(Core::Rid multimesh);
    bool MultimeshUsesMotionVectors(Core::Rid multimesh);

    bool MultimeshUsesIndirect(Core::Rid multimesh) const {
        MultiMesh *multimeshData = m_MultimeshOwner.GetOrNull(multimesh);
        RUNIC_ERR_FAIL_NULL_V(multimeshData, false);
        return multimeshData->indirect;
    }

    RSE::MultimeshTransformFormat MultimeshGetTransformFormat(Core::Rid multimesh) const {
        MultiMesh *multimeshData = m_MultimeshOwner.GetOrNull(multimesh);
        RUNIC_ERR_FAIL_NULL_V(multimeshData, RSE::MULTIMESH_TRANSFORM_3D);
        return multimeshData->xformFormat;
    }

    bool MultimeshUsesColors(Core::Rid multimesh) const {
        MultiMesh *multimeshData = m_MultimeshOwner.GetOrNull(multimesh);
        RUNIC_ERR_FAIL_NULL_V(multimeshData, false);
        return multimeshData->usesColors;
    }

    bool MultimeshUsesCustomData(Core::Rid multimesh) const {
        MultiMesh *multimeshData = m_MultimeshOwner.GetOrNull(multimesh);
        RUNIC_ERR_FAIL_NULL_V(multimeshData, false);
        return multimeshData->usesCustomData;
    }

    std::uint32_t MultimeshGetInstancesToDraw(Core::Rid multimesh) const {
        MultiMesh *multimeshData = m_MultimeshOwner.GetOrNull(multimesh);
        RUNIC_ERR_FAIL_NULL_V(multimeshData, 0);
        if (multimeshData->visibleInstances >= 0) {
            return std::uint32_t(multimeshData->visibleInstances);
        }
        return std::uint32_t(multimeshData->instances);
    }

    UniformSetId MultimeshGet3dUniformSet(Core::Rid multimesh, ShaderId shader, std::uint32_t set) const;
    UniformSetId MultimeshGet2dUniformSet(Core::Rid multimesh, ShaderId shader, std::uint32_t set) const;

    Dependency *MultimeshGetDependency(Core::Rid multimesh) const;

    /* SKELETON API */

    // owns_skeleton, skeleton_allocate, skeleton_initialize, skeleton_free, skeleton_allocate_data,
    // skeleton_set_base_transform_2d, skeleton_get_bone_count, skeleton_bone_set_transform,
    // skeleton_bone_get_transform, skeleton_bone_set_transform_2d, skeleton_bone_get_transform_2d,
    // skeleton_update_dependency, _update_dirty_skeletons, skeleton_is_valid and skeleton_get_3d_uniform_set:
    // checkpoint 6.

  private:
    // The error checks' area (ErrorChecks.hpp), for the functions Godot writes in its header and in mesh_storage.cpp.
    static constexpr const char *kErrorArea = "mesh storage";
    // mesh_surface_get_lod's current_lod before a LOD is chosen.
    static constexpr std::int32_t kNoLod = -1;
};

} // namespace Runic::Renderer::Detail
