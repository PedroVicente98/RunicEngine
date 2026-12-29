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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/mesh_storage.cpp, core/error/error_macros.cpp; rewritten in Runic types.
#include "Storage/RendererMeshStorage.hpp"

#include "Device/ErrorChecks.hpp"
#include "Scene/SceneMath.hpp"
#include "Scene/TransformInterpolator.hpp"

#include "Assert.hpp"
#include "Log.hpp"
#include "Time.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <utility>

namespace Runic::Renderer::Detail {

namespace {

constexpr const char *kErrorArea = "mesh storage";

// MultimeshPhysicsInterpolationQuality's values Godot accepts: fast (lerp) and high (the transform interpolator).
constexpr int kQualityFast = RSE::MULTIMESH_INTERP_QUALITY_FAST;
constexpr int kQualityHigh = RSE::MULTIMESH_INTERP_QUALITY_HIGH;
constexpr std::int64_t kMillisecondsPerSecond = 1000;

std::int64_t TicksMsec() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Core::MonotonicNow().time_since_epoch()).count();
}

// LocalVector::erase: the first occurrence, the rest keeping their order.
bool Erase(std::vector<Core::Rid> &list, const Core::Rid &value) {
    const auto found = std::find(list.begin(), list.end(), value);
    if (found != list.end()) {
        list.erase(found);
        return true;
    }
    return false;
}

// LocalVector::erase_multiple_unordered: every occurrence, each replaced by the last element.
std::uint32_t EraseMultipleUnordered(std::vector<Core::Rid> &list, const Core::Rid &value) {
    std::size_t from = 0;
    std::uint32_t occurrences = 0;
    while (true) {
        const auto found = std::find(list.begin() + std::ptrdiff_t(from), list.end(), value);
        if (found == list.end()) {
            break;
        }
        const std::size_t idx = std::size_t(found - list.begin());
        // remove_at_unordered.
        if (list.size() - 1 > idx) {
            list[idx] = std::move(list.back());
        }
        list.pop_back();
        from = idx;
        occurrences++;
    }
    return occurrences;
}

} // namespace

RendererMeshStorage::RendererMeshStorage()
    : m_InPhysicsFrame([] { return false; }), m_PhysicsInterpolationFraction([] { return 0.0f; }),
      m_StartTicksMsec(TicksMsec()) {}

void RendererMeshStorage::PhysicsInterpolationWarning(const char *function, std::string_view warnString) {
    // Godot compiles this body in editor development builds only; its callers here are (RUNIC_DEVELOPMENT_BUILD).
    std::uint32_t timeNow = UINT32_MAX;

    if (m_PhysicsInterpolationWarnCount) {
        m_PhysicsInterpolationWarnCount--;
    }

    if (!m_PhysicsInterpolationWarnCount) {
        timeNow = std::uint32_t((TicksMsec() - m_StartTicksMsec) / kMillisecondsPerSecond);
    }

    if ((m_PhysicsInterpolationWarnCount == 0) && (timeNow >= m_PhysicsInterpolationWarnTimeout)) {
        m_PhysicsInterpolationWarnCount = kPhysicsInterpolationWarnMax;
        m_PhysicsInterpolationWarnTimeout = timeNow + kPhysicsInterpolationWarnTimeoutSeconds;

        if (m_PhysicsInterpolationWarningsEnabled) {
            // UINT64_MAX means unused (no object).
            RUNIC_LOG_WARNING("RUNIC: {}: [Physics interpolation] {} (possibly benign). (at {})", kErrorArea,
                              warnString, function);
        }
    }
}

Core::Rid RendererMeshStorage::MultimeshAllocate() { return MultimeshAllocateInternal(); }

void RendererMeshStorage::MultimeshInitialize(Core::Rid rid) { MultimeshInitializeInternal(rid); }

void RendererMeshStorage::MultimeshFree(Core::Rid rid) { MultimeshFreeInternal(rid); }

void RendererMeshStorage::MultimeshAllocateData(Core::Rid multimesh, int instances,
                                                RSE::MultimeshTransformFormat transformFormat, bool useColors,
                                                bool useCustomData, bool useIndirect) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi) {
        mmi->transformFormat = transformFormat;
        mmi->useColors = useColors;
        mmi->useCustomData = useCustomData;
        mmi->numInstances = instances;

        mmi->vfSizeXform =
            transformFormat == RSE::MULTIMESH_TRANSFORM_2D ? kMultimeshTransform2dFloats : kMultimeshTransform3dFloats;
        mmi->vfSizeColor = useColors ? kMultimeshColorFloats : 0;
        mmi->vfSizeData = useCustomData ? kMultimeshCustomDataFloats : 0;

        mmi->stride = mmi->vfSizeXform + mmi->vfSizeColor + mmi->vfSizeData;

        const int sizeInFloats = instances * mmi->stride;
        // Vector::resize_initialized: the floats kept, the new ones zero.
        mmi->dataCurr.resize(sizeInFloats);
        mmi->dataPrev.resize(sizeInFloats);
        mmi->dataInterpolated.resize(sizeInFloats);
    }

    MultimeshAllocateDataInternal(multimesh, instances, transformFormat, useColors, useCustomData, useIndirect);
}

int RendererMeshStorage::MultimeshGetInstanceCount(Core::Rid multimesh) const {
    return MultimeshGetInstanceCountInternal(multimesh);
}

void RendererMeshStorage::MultimeshSetMesh(Core::Rid multimesh, Core::Rid mesh) {
    MultimeshSetMeshInternal(multimesh, mesh);
}

void RendererMeshStorage::MultimeshInstanceSetTransform(Core::Rid multimesh, int index, const Math::Mat4 &transform) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi && mmi->interpolated) {
        RUNIC_ERR_FAIL_COND(index >= mmi->numInstances);
        RUNIC_ERR_FAIL_COND(mmi->vfSizeXform != kMultimeshTransform3dFloats);

        const int start = index * mmi->stride;
        float *ptr = mmi->dataCurr.data();
        ptr += start;

        const ShaderValue::Transform3D t = ShaderValue::Transform3D::FromMat4(transform);
        ptr[0] = t.basis.rows[0][0];
        ptr[1] = t.basis.rows[0][1];
        ptr[2] = t.basis.rows[0][2];
        ptr[3] = t.origin.x;
        ptr[4] = t.basis.rows[1][0];
        ptr[5] = t.basis.rows[1][1];
        ptr[6] = t.basis.rows[1][2];
        ptr[7] = t.origin.y;
        ptr[8] = t.basis.rows[2][0];
        ptr[9] = t.basis.rows[2][1];
        ptr[10] = t.basis.rows[2][2];
        ptr[11] = t.origin.z;

        MultimeshAddToInterpolationLists(multimesh, *mmi);

#if RUNIC_DEVELOPMENT_BUILD
        if (!m_InPhysicsFrame()) {
            PhysicsInterpolationWarning(
                __func__,
                "MultiMesh interpolation is being triggered from outside physics process, this might lead to issues");
        }
#endif

        return;
    }

    MultimeshInstanceSetTransformInternal(multimesh, index, transform);
}

void RendererMeshStorage::MultimeshInstanceSetTransform2d(Core::Rid multimesh, int index,
                                                          const Transform2D &transform) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi && mmi->interpolated) {
        RUNIC_ERR_FAIL_COND(index >= mmi->numInstances);
        RUNIC_ERR_FAIL_COND(mmi->vfSizeXform != kMultimeshTransform2dFloats);

        const int start = index * mmi->stride;
        float *ptr = mmi->dataCurr.data();
        ptr += start;

        const Transform2D &t = transform;

        ptr[0] = t.columns[0][0];
        ptr[1] = t.columns[1][0];
        ptr[2] = 0;
        ptr[3] = t.columns[2][0];
        ptr[4] = t.columns[0][1];
        ptr[5] = t.columns[1][1];
        ptr[6] = 0;
        ptr[7] = t.columns[2][1];

        MultimeshAddToInterpolationLists(multimesh, *mmi);

#if RUNIC_DEVELOPMENT_BUILD
        if (!m_InPhysicsFrame()) {
            PhysicsInterpolationWarning(
                __func__,
                "MultiMesh interpolation is being triggered from outside physics process, this might lead to issues");
        }
#endif

        return;
    }

    MultimeshInstanceSetTransform2dInternal(multimesh, index, transform);
}

void RendererMeshStorage::MultimeshInstanceSetColor(Core::Rid multimesh, int index, const Color &color) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi && mmi->interpolated) {
        RUNIC_ERR_FAIL_COND(index >= mmi->numInstances);
        RUNIC_ERR_FAIL_COND(mmi->vfSizeColor == 0);

        const int start = (index * mmi->stride) + mmi->vfSizeXform;
        float *ptr = mmi->dataCurr.data();
        ptr += start;

        if (mmi->vfSizeColor == kMultimeshColorFloats) {
            for (int n = 0; n < kMultimeshColorFloats; n++) {
                ptr[n] = color[n];
            }
        } else {
            // DEV_ENABLED, in every build (D27).
            // The options are currently 4 or zero, but just in case this changes in future...
            RUNIC_ERR_FAIL_COND(mmi->vfSizeColor != 0);
        }
        MultimeshAddToInterpolationLists(multimesh, *mmi);
        return;
    }

    MultimeshInstanceSetColorInternal(multimesh, index, color);
}

void RendererMeshStorage::MultimeshInstanceSetCustomData(Core::Rid multimesh, int index, const Color &color) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi && mmi->interpolated) {
        RUNIC_ERR_FAIL_COND(index >= mmi->numInstances);
        RUNIC_ERR_FAIL_COND(mmi->vfSizeData == 0);

        const int start = (index * mmi->stride) + mmi->vfSizeXform + mmi->vfSizeColor;
        float *ptr = mmi->dataCurr.data();
        ptr += start;

        if (mmi->vfSizeData == kMultimeshCustomDataFloats) {
            for (int n = 0; n < kMultimeshCustomDataFloats; n++) {
                ptr[n] = color[n];
            }
        } else {
            // DEV_ENABLED, in every build (D27).
            // The options are currently 4 or zero, but just in case this changes in future...
            RUNIC_ERR_FAIL_COND(mmi->vfSizeData != 0);
        }
        MultimeshAddToInterpolationLists(multimesh, *mmi);
        return;
    }

    MultimeshInstanceSetCustomDataInternal(multimesh, index, color);
}

void RendererMeshStorage::MultimeshSetCustomAabb(Core::Rid multimesh, const Math::AABB &aabb) {
    MultimeshSetCustomAabbInternal(multimesh, aabb);
}

Math::AABB RendererMeshStorage::MultimeshGetCustomAabb(Core::Rid multimesh) const {
    return MultimeshGetCustomAabbInternal(multimesh);
}

Core::Rid RendererMeshStorage::MultimeshGetMesh(Core::Rid multimesh) const {
    return MultimeshGetMeshInternal(multimesh);
}

Math::Mat4 RendererMeshStorage::MultimeshInstanceGetTransform(Core::Rid multimesh, int index) const {
    return MultimeshInstanceGetTransformInternal(multimesh, index);
}

RendererMeshStorage::Transform2D RendererMeshStorage::MultimeshInstanceGetTransform2d(Core::Rid multimesh,
                                                                                      int index) const {
    return MultimeshInstanceGetTransform2dInternal(multimesh, index);
}

Color RendererMeshStorage::MultimeshInstanceGetColor(Core::Rid multimesh, int index) const {
    return MultimeshInstanceGetColorInternal(multimesh, index);
}

Color RendererMeshStorage::MultimeshInstanceGetCustomData(Core::Rid multimesh, int index) const {
    return MultimeshInstanceGetCustomDataInternal(multimesh, index);
}

void RendererMeshStorage::MultimeshSetBuffer(Core::Rid multimesh, const std::vector<float> &buffer) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi && mmi->interpolated) {
        RUNIC_ERR_FAIL_COND_MSG(
            buffer.size() != mmi->dataCurr.size(),
            std::format("Buffer should have {} elements, got {} instead.", mmi->dataCurr.size(), buffer.size()));

        mmi->dataCurr = buffer;
        MultimeshAddToInterpolationLists(multimesh, *mmi);

#if RUNIC_DEVELOPMENT_BUILD
        if (!m_InPhysicsFrame()) {
            PhysicsInterpolationWarning(
                __func__,
                "MultiMesh interpolation is being triggered from outside physics process, this might lead to issues");
        }
#endif

        return;
    }

    MultimeshSetBufferInternal(multimesh, buffer);
}

BufferId RendererMeshStorage::MultimeshGetCommandBufferRdRid(Core::Rid multimesh) const {
    return MultimeshGetCommandBufferRdRidInternal(multimesh);
}

BufferId RendererMeshStorage::MultimeshGetBufferRdRid(Core::Rid multimesh) const {
    return MultimeshGetBufferRdRidInternal(multimesh);
}

std::vector<float> RendererMeshStorage::MultimeshGetBuffer(Core::Rid multimesh) const {
    return MultimeshGetBufferInternal(multimesh);
}

void RendererMeshStorage::MultimeshSetBufferInterpolated(Core::Rid multimesh, const std::vector<float> &buffer,
                                                         const std::vector<float> &bufferPrev) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi) {
        RUNIC_ERR_FAIL_COND_MSG(buffer.size() != mmi->dataCurr.size(),
                                std::format("Buffer for current frame should have {} elements, got {} instead.",
                                            mmi->dataCurr.size(), buffer.size()));
        RUNIC_ERR_FAIL_COND_MSG(bufferPrev.size() != mmi->dataPrev.size(),
                                std::format("Buffer for previous frame should have {} elements, got {} instead.",
                                            mmi->dataPrev.size(), bufferPrev.size()));

        // We are assuming that mmi->interpolated is the case. (Can possibly assert this?)
        // Even if this flag hasn't been set - just calling this function suggests interpolation is desired.
        mmi->dataPrev = bufferPrev;
        mmi->dataCurr = buffer;
        MultimeshAddToInterpolationLists(multimesh, *mmi);

#if RUNIC_DEVELOPMENT_BUILD
        if (!m_InPhysicsFrame()) {
            PhysicsInterpolationWarning(
                __func__,
                "MultiMesh interpolation is being triggered from outside physics process, this might lead to issues");
        }
#endif
    }
}

void RendererMeshStorage::MultimeshSetPhysicsInterpolated(Core::Rid multimesh, bool interpolated) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi) {
        if (interpolated == mmi->interpolated) {
            return;
        }

        mmi->interpolated = interpolated;

        // If we are turning on physics interpolation, as a convenience,
        // we want to get the current buffer data from the backend,
        // and reset all the instances.
        if (interpolated) {
            mmi->dataCurr = MultimeshGetBufferInternal(multimesh);
            mmi->dataPrev = mmi->dataCurr;
            mmi->dataInterpolated = mmi->dataCurr;
        }
    }
}

void RendererMeshStorage::MultimeshSetPhysicsInterpolationQuality(Core::Rid multimesh,
                                                                  RSE::MultimeshPhysicsInterpolationQuality quality) {
    RUNIC_ERR_FAIL_COND((quality < kQualityFast) || (quality > kQualityHigh));
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi) {
        mmi->quality = int(quality);
    }
}

void RendererMeshStorage::MultimeshInstanceResetPhysicsInterpolation(Core::Rid multimesh, int index) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi) {
        RUNIC_ERR_FAIL_INDEX(index, mmi->numInstances);

        float *w = mmi->dataPrev.data();
        const float *r = mmi->dataCurr.data();
        const int start = index * mmi->stride;

        for (int n = 0; n < mmi->stride; n++) {
            w[start + n] = r[start + n];
        }
    }
}

void RendererMeshStorage::MultimeshInstancesResetPhysicsInterpolation(Core::Rid multimesh) {
    MultiMeshInterpolator *mmi = MultimeshGetInterpolator(multimesh);
    if (mmi && mmi->dataCurr.size()) {
        // We don't want to invoke COW here, so copy the data directly.
        RUNIC_ERR_FAIL_COND(mmi->dataPrev.size() != mmi->dataCurr.size());
        float *w = mmi->dataPrev.data();
        const float *r = mmi->dataCurr.data();
        std::memcpy(w, r, sizeof(float) * mmi->dataCurr.size());
    }
}

void RendererMeshStorage::MultimeshSetVisibleInstances(Core::Rid multimesh, int visible) {
    return MultimeshSetVisibleInstancesInternal(multimesh, visible);
}

int RendererMeshStorage::MultimeshGetVisibleInstances(Core::Rid multimesh) const {
    return MultimeshGetVisibleInstancesInternal(multimesh);
}

Math::AABB RendererMeshStorage::MultimeshGetAabb(Core::Rid multimesh) { return MultimeshGetAabbInternal(multimesh); }

void RendererMeshStorage::MultimeshAddToInterpolationLists(Core::Rid multimesh, MultiMeshInterpolator &mmi) {
    if (!mmi.onInterpolateUpdateList) {
        mmi.onInterpolateUpdateList = true;
        interpolationData.multimeshInterpolateUpdateList.push_back(multimesh);
    }

    if (!mmi.onTransformUpdateList) {
        mmi.onTransformUpdateList = true;
        interpolationData.multimeshTransformUpdateListCurr->push_back(multimesh);
    }
}

void RendererMeshStorage::InterpolationData::NotifyFreeMultimesh(Core::Rid rid) {
    // If the instance was on any of the lists, remove.
    EraseMultipleUnordered(multimeshInterpolateUpdateList, rid);
    EraseMultipleUnordered(multimeshTransformUpdateLists[0], rid);
    EraseMultipleUnordered(multimeshTransformUpdateLists[1], rid);
}

void RendererMeshStorage::UpdateInterpolationTick(bool process) {
    // Detect any that were on the previous transform list that are no longer active,
    // we should remove them from the interpolate list.

    for (unsigned int n = 0; n < interpolationData.multimeshTransformUpdateListPrev->size(); n++) {
        const Core::Rid &rid = (*interpolationData.multimeshTransformUpdateListPrev)[n];

        bool active = true;

        // No longer active? (Either the instance deleted or no longer being transformed.)

        MultiMeshInterpolator *mmi = MultimeshGetInterpolator(rid);
        if (mmi && !mmi->onTransformUpdateList) {
            active = false;
            mmi->onInterpolateUpdateList = false;

            // Make sure the most recent transform is set...
            mmi->dataInterpolated = mmi->dataCurr; // TODO: Copy data rather than use Packed = function?

            // ... and that both prev and current are the same, just in case of any interpolations.
            mmi->dataPrev = mmi->dataCurr;

            // Update the actual stable buffer to the backend.
            MultimeshSetBufferInternal(rid, mmi->dataInterpolated);
        }

        if (!mmi) {
            active = false;
        }

        if (!active) {
            Erase(interpolationData.multimeshInterpolateUpdateList, rid);
        }
    }

    if (process) {
        for (unsigned int i = 0; i < interpolationData.multimeshTransformUpdateListCurr->size(); i++) {
            const Core::Rid &rid = (*interpolationData.multimeshTransformUpdateListCurr)[i];

            MultiMeshInterpolator *mmi = MultimeshGetInterpolator(rid);
            if (mmi) {
                // Reset for next tick.
                mmi->onTransformUpdateList = false;
                mmi->dataPrev = mmi->dataCurr;
            }
        }
    }

    // If any have left the transform list, remove from the interpolate list.

    // We maintain a mirror list for the transform updates, so we can detect when an instance
    // is no longer being transformed, and remove it from the interpolate list.
    std::swap(interpolationData.multimeshTransformUpdateListCurr, interpolationData.multimeshTransformUpdateListPrev);

    // Prepare for the next iteration.
    interpolationData.multimeshTransformUpdateListCurr->clear();
}

void RendererMeshStorage::UpdateInterpolationFrame(bool process) {
    if (process) {
        // Only need 32 bits for interpolation, don't use real_t.
        const float f = m_PhysicsInterpolationFraction();

        for (unsigned int c = 0; c < interpolationData.multimeshInterpolateUpdateList.size(); c++) {
            const Core::Rid &rid = interpolationData.multimeshInterpolateUpdateList[c];

            // We could use the TransformInterpolator here to slerp transforms, but that might be too expensive,
            // so just using a Basis lerp for now.
            MultiMeshInterpolator *mmi = MultimeshGetInterpolator(rid);
            if (mmi) {
                // Make sure arrays are the correct size.
                RUNIC_ASSERT(mmi->dataPrev.size() == mmi->dataCurr.size());

                if (mmi->dataInterpolated.size() < mmi->dataCurr.size()) {
                    mmi->dataInterpolated.resize(mmi->dataCurr.size());
                }
                RUNIC_ASSERT(mmi->dataInterpolated.size() >= mmi->dataCurr.size());

                RUNIC_ASSERT((mmi->dataCurr.size() % mmi->stride) == 0);
                const int num = int(mmi->dataCurr.size()) / mmi->stride;

                const float *pfPrev = mmi->dataPrev.data();
                const float *pfCurr = mmi->dataCurr.data();
                float *pfInt = mmi->dataInterpolated.data();

                // Godot runs the high quality's 3D swizzle for a 2D multimesh too, reading and writing four floats past
                // an instance's eight (past the buffer for the last one): a 2D multimesh lerps here (P57).
                const bool useLerp = mmi->quality == 0 || mmi->vfSizeXform != kMultimeshTransform3dFloats;

                // Temporary transform (needed for swizzling).
                TransformInterpolator::Transform3D tp, tc, tr; // (transform prev, curr and result)

                // Test for cache friendliness versus doing branchless.
                for (int n = 0; n < num; n++) {
                    // Transform.
                    if (useLerp) {
                        for (int i = 0; i < mmi->vfSizeXform; i++) {
                            pfInt[i] = Lerp(pfPrev[i], pfCurr[i], f);
                        }
                    } else {
                        // Silly swizzling, this will slow things down.
                        // No idea why it is using this format...
                        // ... maybe due to the shader.
                        tp.basis.rows[0][0] = pfPrev[0];
                        tp.basis.rows[0][1] = pfPrev[1];
                        tp.basis.rows[0][2] = pfPrev[2];
                        tp.basis.rows[1][0] = pfPrev[4];
                        tp.basis.rows[1][1] = pfPrev[5];
                        tp.basis.rows[1][2] = pfPrev[6];
                        tp.basis.rows[2][0] = pfPrev[8];
                        tp.basis.rows[2][1] = pfPrev[9];
                        tp.basis.rows[2][2] = pfPrev[10];
                        tp.origin.x = pfPrev[3];
                        tp.origin.y = pfPrev[7];
                        tp.origin.z = pfPrev[11];

                        tc.basis.rows[0][0] = pfCurr[0];
                        tc.basis.rows[0][1] = pfCurr[1];
                        tc.basis.rows[0][2] = pfCurr[2];
                        tc.basis.rows[1][0] = pfCurr[4];
                        tc.basis.rows[1][1] = pfCurr[5];
                        tc.basis.rows[1][2] = pfCurr[6];
                        tc.basis.rows[2][0] = pfCurr[8];
                        tc.basis.rows[2][1] = pfCurr[9];
                        tc.basis.rows[2][2] = pfCurr[10];
                        tc.origin.x = pfCurr[3];
                        tc.origin.y = pfCurr[7];
                        tc.origin.z = pfCurr[11];

                        TransformInterpolator::InterpolateTransform3d(tp, tc, tr, f);

                        pfInt[0] = tr.basis.rows[0][0];
                        pfInt[1] = tr.basis.rows[0][1];
                        pfInt[2] = tr.basis.rows[0][2];
                        pfInt[4] = tr.basis.rows[1][0];
                        pfInt[5] = tr.basis.rows[1][1];
                        pfInt[6] = tr.basis.rows[1][2];
                        pfInt[8] = tr.basis.rows[2][0];
                        pfInt[9] = tr.basis.rows[2][1];
                        pfInt[10] = tr.basis.rows[2][2];
                        pfInt[3] = tr.origin.x;
                        pfInt[7] = tr.origin.y;
                        pfInt[11] = tr.origin.z;
                    }

                    pfPrev += mmi->vfSizeXform;
                    pfCurr += mmi->vfSizeXform;
                    pfInt += mmi->vfSizeXform;

                    // Color.
                    if (mmi->vfSizeColor == kMultimeshColorFloats) {
                        for (int i = 0; i < kMultimeshColorFloats; i++) {
                            pfInt[i] = Lerp(pfPrev[i], pfCurr[i], f);
                        }

                        pfPrev += kMultimeshColorFloats;
                        pfCurr += kMultimeshColorFloats;
                        pfInt += kMultimeshColorFloats;
                    }

                    // Custom data.
                    if (mmi->vfSizeData == kMultimeshCustomDataFloats) {
                        for (int i = 0; i < kMultimeshCustomDataFloats; i++) {
                            pfInt[i] = Lerp(pfPrev[i], pfCurr[i], f);
                        }

                        pfPrev += kMultimeshCustomDataFloats;
                        pfCurr += kMultimeshCustomDataFloats;
                        pfInt += kMultimeshCustomDataFloats;
                    }
                }

                MultimeshSetBufferInternal(rid, mmi->dataInterpolated);

                // TODO: Make sure AABBs are constantly up to date through the interpolation?
                // NYI.
            }
        }
    }
}

} // namespace Runic::Renderer::Detail
