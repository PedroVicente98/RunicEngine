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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/mesh_storage.h; rewritten in Runic types.
// Godot's RendererMeshStorage, the interface the mesh storage implements (MeshStorage.hpp), with the multimesh
// interpolation every backend shares (RendererMeshStorage.cpp): the public multimesh functions keep an interpolated
// multimesh's data on the CPU and hand the backend (the *Internal functions, Godot's _multimesh_*) the interpolated
// buffer each frame. Godot's Transform3D is a Math::Mat4 (SceneMath's convention), its Transform2D
// ShaderValue::Transform2D, its Vector<float> a std::vector<float>, its LocalVector<RID> a std::vector<Core::Rid> with
// LocalVector's erase semantics. The engine state Godot's Engine singleton gives (whether the physics frame is running
// and the physics interpolation fraction) comes from sources the program sets (D115), at Godot's initial values until
// then. The mesh instance and skeleton APIs come with the skeletons, checkpoint 6 (D90), named in place below.
// Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Color.hpp"
#include "Math.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "ShaderValue.hpp"
#include "Storage/RendererUtilities.hpp"
#include "Storage/SurfaceArrays.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Renderer::Detail {

class RendererMeshStorage {
  public:
    using Transform2D = ShaderValue::Transform2D;

    virtual ~RendererMeshStorage() {}

    /* MESH API */

    virtual Core::Rid MeshAllocate() = 0;
    virtual void MeshInitialize(Core::Rid rid) = 0;
    virtual void MeshFree(Core::Rid rid) = 0;

    virtual void MeshSetBlendShapeCount(Core::Rid mesh, int blendShapeCount) = 0;

    /// Returns stride
    virtual void MeshAddSurface(Core::Rid mesh, const SurfaceData &surface) = 0;

    virtual int MeshGetBlendShapeCount(Core::Rid mesh) const = 0;

    virtual void MeshSetBlendShapeMode(Core::Rid mesh, RSE::BlendShapeMode mode) = 0;
    virtual RSE::BlendShapeMode MeshGetBlendShapeMode(Core::Rid mesh) const = 0;

    virtual void MeshSurfaceUpdateVertexRegion(Core::Rid mesh, int surface, int offset,
                                               const std::vector<std::uint8_t> &data) = 0;
    virtual void MeshSurfaceUpdateAttributeRegion(Core::Rid mesh, int surface, int offset,
                                                  const std::vector<std::uint8_t> &data) = 0;
    virtual void MeshSurfaceUpdateSkinRegion(Core::Rid mesh, int surface, int offset,
                                             const std::vector<std::uint8_t> &data) = 0;
    virtual void MeshSurfaceUpdateIndexRegion(Core::Rid mesh, int surface, int offset,
                                              const std::vector<std::uint8_t> &data) = 0;

    virtual void MeshSurfaceSetMaterial(Core::Rid mesh, int surface, Core::Rid material) = 0;
    virtual Core::Rid MeshSurfaceGetMaterial(Core::Rid mesh, int surface) const = 0;

    virtual SurfaceData MeshGetSurface(Core::Rid mesh, int surface) const = 0;

    virtual BufferId MeshSurfaceGetVertexBufferRdRid(Core::Rid mesh, int surface) const = 0;
    virtual BufferId MeshSurfaceGetAttributeBufferRdRid(Core::Rid mesh, int surface) const = 0;
    virtual BufferId MeshSurfaceGetSkinBufferRdRid(Core::Rid mesh, int surface) const = 0;
    virtual BufferId MeshSurfaceGetIndexBufferRdRid(Core::Rid mesh, int surface) const = 0;

    virtual int MeshGetSurfaceCount(Core::Rid mesh) const = 0;

    virtual void MeshSetCustomAabb(Core::Rid mesh, const Math::AABB &aabb) = 0;
    virtual Math::AABB MeshGetCustomAabb(Core::Rid mesh) const = 0;
    virtual Math::AABB MeshGetAabb(Core::Rid mesh, Core::Rid skeleton = Core::Rid()) = 0;

    virtual void MeshSetPath(Core::Rid mesh, const std::string &path) = 0;
    virtual std::string MeshGetPath(Core::Rid mesh) const = 0;

    virtual void MeshSetShadowMesh(Core::Rid mesh, Core::Rid shadowMesh) = 0;

    virtual void MeshSurfaceRemove(Core::Rid mesh, int surface) = 0;
    virtual void MeshClear(Core::Rid mesh) = 0;

    virtual void MeshDebugUsage(std::vector<MeshInfo> *info) = 0;

    virtual bool MeshNeedsInstance(Core::Rid mesh, bool hasSkeleton) = 0;

    /* MESH INSTANCE */

    // mesh_instance_create, mesh_instance_free, mesh_instance_set_skeleton, mesh_instance_set_blend_shape_weight,
    // mesh_instance_check_for_update, mesh_instance_set_canvas_item_transform and update_mesh_instances: with the
    // skeletons, checkpoint 6 (D90).

    /* MULTIMESH API */

    // A multimesh instance's floats: a 2D transform (two rows of four), a 3D transform (three rows of four), its color
    // and its custom data (four each).
    static constexpr int kMultimeshTransform2dFloats = 8;
    static constexpr int kMultimeshTransform3dFloats = 12;
    static constexpr int kMultimeshColorFloats = 4;
    static constexpr int kMultimeshCustomDataFloats = 4;

    struct MultiMeshInterpolator {
        RSE::MultimeshTransformFormat transformFormat = RSE::MULTIMESH_TRANSFORM_3D;
        bool useColors = false;
        bool useCustomData = false;

        // The stride of the buffer in floats.
        int stride = 0;

        // Vertex format sizes in floats.
        int vfSizeXform = 0;
        int vfSizeColor = 0;
        int vfSizeData = 0;

        // Set by allocate, can be used to prevent indexing out of range.
        int numInstances = 0;

        // Quality determines whether to use lerp or slerp etc.
        int quality = 0;
        bool interpolated = false;
        bool onInterpolateUpdateList = false;
        bool onTransformUpdateList = false;

        std::vector<float> dataPrev;
        std::vector<float> dataCurr;
        std::vector<float> dataInterpolated;
    };

    virtual Core::Rid MultimeshAllocate();
    virtual void MultimeshInitialize(Core::Rid rid);
    virtual void MultimeshFree(Core::Rid rid);

    virtual void MultimeshAllocateData(Core::Rid multimesh, int instances,
                                       RSE::MultimeshTransformFormat transformFormat, bool useColors = false,
                                       bool useCustomData = false, bool useIndirect = false);

    virtual int MultimeshGetInstanceCount(Core::Rid multimesh) const;

    virtual void MultimeshSetMesh(Core::Rid multimesh, Core::Rid mesh);
    virtual void MultimeshInstanceSetTransform(Core::Rid multimesh, int index, const Math::Mat4 &transform);
    virtual void MultimeshInstanceSetTransform2d(Core::Rid multimesh, int index, const Transform2D &transform);
    virtual void MultimeshInstanceSetColor(Core::Rid multimesh, int index, const Color &color);
    virtual void MultimeshInstanceSetCustomData(Core::Rid multimesh, int index, const Color &color);

    virtual void MultimeshSetCustomAabb(Core::Rid multimesh, const Math::AABB &aabb);
    virtual Math::AABB MultimeshGetCustomAabb(Core::Rid multimesh) const;

    virtual Core::Rid MultimeshGetMesh(Core::Rid multimesh) const;

    virtual Math::Mat4 MultimeshInstanceGetTransform(Core::Rid multimesh, int index) const;
    virtual Transform2D MultimeshInstanceGetTransform2d(Core::Rid multimesh, int index) const;
    virtual Color MultimeshInstanceGetColor(Core::Rid multimesh, int index) const;
    virtual Color MultimeshInstanceGetCustomData(Core::Rid multimesh, int index) const;

    virtual void MultimeshSetBuffer(Core::Rid multimesh, const std::vector<float> &buffer);
    virtual BufferId MultimeshGetCommandBufferRdRid(Core::Rid multimesh) const;
    virtual BufferId MultimeshGetBufferRdRid(Core::Rid multimesh) const;
    virtual std::vector<float> MultimeshGetBuffer(Core::Rid multimesh) const;

    virtual void MultimeshSetBufferInterpolated(Core::Rid multimesh, const std::vector<float> &buffer,
                                                const std::vector<float> &bufferPrev);
    virtual void MultimeshSetPhysicsInterpolated(Core::Rid multimesh, bool interpolated);
    virtual void MultimeshSetPhysicsInterpolationQuality(Core::Rid multimesh,
                                                         RSE::MultimeshPhysicsInterpolationQuality quality);
    virtual void MultimeshInstanceResetPhysicsInterpolation(Core::Rid multimesh, int index);
    virtual void MultimeshInstancesResetPhysicsInterpolation(Core::Rid multimesh);

    virtual void MultimeshSetVisibleInstances(Core::Rid multimesh, int visible);
    virtual int MultimeshGetVisibleInstances(Core::Rid multimesh) const;

    virtual Math::AABB MultimeshGetAabb(Core::Rid multimesh);

    virtual Core::Rid MultimeshAllocateInternal() = 0;
    virtual void MultimeshInitializeInternal(Core::Rid rid) = 0;
    virtual void MultimeshFreeInternal(Core::Rid rid) = 0;

    virtual void MultimeshAllocateDataInternal(Core::Rid multimesh, int instances,
                                               RSE::MultimeshTransformFormat transformFormat, bool useColors = false,
                                               bool useCustomData = false, bool useIndirect = false) = 0;

    virtual int MultimeshGetInstanceCountInternal(Core::Rid multimesh) const = 0;

    virtual void MultimeshSetMeshInternal(Core::Rid multimesh, Core::Rid mesh) = 0;
    virtual void MultimeshInstanceSetTransformInternal(Core::Rid multimesh, int index, const Math::Mat4 &transform) = 0;
    virtual void MultimeshInstanceSetTransform2dInternal(Core::Rid multimesh, int index,
                                                         const Transform2D &transform) = 0;
    virtual void MultimeshInstanceSetColorInternal(Core::Rid multimesh, int index, const Color &color) = 0;
    virtual void MultimeshInstanceSetCustomDataInternal(Core::Rid multimesh, int index, const Color &color) = 0;

    virtual void MultimeshSetCustomAabbInternal(Core::Rid multimesh, const Math::AABB &aabb) = 0;
    virtual Math::AABB MultimeshGetCustomAabbInternal(Core::Rid multimesh) const = 0;

    virtual Core::Rid MultimeshGetMeshInternal(Core::Rid multimesh) const = 0;

    virtual Math::Mat4 MultimeshInstanceGetTransformInternal(Core::Rid multimesh, int index) const = 0;
    virtual Transform2D MultimeshInstanceGetTransform2dInternal(Core::Rid multimesh, int index) const = 0;
    virtual Color MultimeshInstanceGetColorInternal(Core::Rid multimesh, int index) const = 0;
    virtual Color MultimeshInstanceGetCustomDataInternal(Core::Rid multimesh, int index) const = 0;

    virtual void MultimeshSetBufferInternal(Core::Rid multimesh, const std::vector<float> &buffer) = 0;
    virtual BufferId MultimeshGetCommandBufferRdRidInternal(Core::Rid multimesh) const = 0;
    virtual BufferId MultimeshGetBufferRdRidInternal(Core::Rid multimesh) const = 0;
    virtual std::vector<float> MultimeshGetBufferInternal(Core::Rid multimesh) const = 0;

    virtual void MultimeshSetVisibleInstancesInternal(Core::Rid multimesh, int visible) = 0;
    virtual int MultimeshGetVisibleInstancesInternal(Core::Rid multimesh) const = 0;

    virtual Math::AABB MultimeshGetAabbInternal(Core::Rid multimesh) = 0;

    // Multimesh is responsible for allocating / destroying a MultiMeshInterpolator object.
    // This allows shared functionality for interpolation across backends.
    virtual MultiMeshInterpolator *MultimeshGetInterpolator(Core::Rid multimesh) const = 0;

  private:
    void MultimeshAddToInterpolationLists(Core::Rid multimesh, MultiMeshInterpolator &mmi);

  public:
    /* SKELETON API */

    // skeleton_allocate, skeleton_initialize, skeleton_free, skeleton_allocate_data, skeleton_get_bone_count,
    // skeleton_bone_set_transform, skeleton_bone_get_transform, skeleton_bone_set_transform_2d,
    // skeleton_bone_get_transform_2d, skeleton_set_base_transform_2d and skeleton_update_dependency: with the
    // skeletons, checkpoint 6 (D90).

    /* INTERPOLATION */

    struct InterpolationData {
        void NotifyFreeMultimesh(Core::Rid rid);
        std::vector<Core::Rid> multimeshInterpolateUpdateList;
        std::vector<Core::Rid> multimeshTransformUpdateLists[2];
        std::vector<Core::Rid> *multimeshTransformUpdateListCurr = &multimeshTransformUpdateLists[0];
        std::vector<Core::Rid> *multimeshTransformUpdateListPrev = &multimeshTransformUpdateLists[1];
    } interpolationData;

    void UpdateInterpolationTick(bool process = true);
    void UpdateInterpolationFrame(bool process = true);

    // Godot's Engine::is_in_physics_frame and Engine::get_physics_interpolation_fraction, from the program (D115).
    void SetInPhysicsFrameSource(std::function<bool()> inPhysicsFrame) { m_InPhysicsFrame = std::move(inPhysicsFrame); }
    void SetPhysicsInterpolationFractionSource(std::function<float()> fraction) {
        m_PhysicsInterpolationFraction = std::move(fraction);
    }
    // The project setting debug/settings/physics_interpolation/enable_warnings, as the program gives it (D58).
    void SetPhysicsInterpolationWarningsEnabled(bool enabled) { m_PhysicsInterpolationWarningsEnabled = enabled; }

  protected:
    RendererMeshStorage();
    RendererMeshStorage(const RendererMeshStorage &) = delete;
    RendererMeshStorage &operator=(const RendererMeshStorage &) = delete;

  private:
    // Godot's PHYSICS_INTERPOLATION_WARNING without an object (error_macros.cpp's _physics_interpolation_warning): in
    // development builds, one warning per kPhysicsInterpolationWarnMax calls and at most one per
    // kPhysicsInterpolationWarnTimeoutSeconds, as Godot's statics count them (members here).
    void PhysicsInterpolationWarning(const char *function, std::string_view warnString);

    static constexpr std::uint32_t kPhysicsInterpolationWarnMax = 2048;
    static constexpr std::uint32_t kPhysicsInterpolationWarnTimeoutSeconds = 15;

    std::function<bool()> m_InPhysicsFrame;
    std::function<float()> m_PhysicsInterpolationFraction;
    bool m_PhysicsInterpolationWarningsEnabled = true;
    std::uint32_t m_PhysicsInterpolationWarnCount = kPhysicsInterpolationWarnMax;
    std::uint32_t m_PhysicsInterpolationWarnTimeout = kPhysicsInterpolationWarnTimeoutSeconds;
    // Godot's OS::get_ticks_msec counts from the engine's start: here from the storage's.
    std::int64_t m_StartTicksMsec = 0;
};

} // namespace Runic::Renderer::Detail
