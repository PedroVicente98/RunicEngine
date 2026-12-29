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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_server.cpp; rewritten in Runic types.
#include "Storage/SurfaceArrays.hpp"

#include "Device/ErrorChecks.hpp"
#include "Scene/SceneMath.hpp"
#include "Storage/RendererMeshStorage.hpp"

#include "Log.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <numbers>
#include <type_traits>

namespace Runic::Renderer::Detail {

namespace {

constexpr const char *kErrorArea = "mesh arrays";

// The top of a 16-bit and an 8-bit normalized value.
constexpr float kUnorm16 = 65535.0f;
constexpr double kUnorm16Double = 65535.0;
constexpr std::uint16_t kUnorm16Top = 65535;
constexpr double kUnorm8 = 255.0;
using MeshFormat::kIndex16VertexLimit;
// A tangent's floats in its array: x, y, z and the binormal's sign.
constexpr int kTangentComponents = 4;
// Godot's element sizes per array (mesh_surface_make_offsets_from_format).
using MeshFormat::kColorSize;
using MeshFormat::kCompressedUvSize;
using MeshFormat::kCustomFormatSizes;
using MeshFormat::kOctahedralSize;
using MeshFormat::kUvSize;
using MeshFormat::kVertex2dFloats;
using MeshFormat::kVertex3dFloats;
constexpr int kCompressedVertexFloats = 2; // four 16-bit values (x, y, z and the tangent's angle)
constexpr int kCustomHalf4Size = 8;        // ARRAY_CUSTOM_RGBA_HALF
constexpr int kCustomPacked4Size = 4;      // ARRAY_CUSTOM_RGBA8_UNORM, _RGBA8_SNORM, _RG_HALF
// The bones and weights of a vertex: four, or eight with ARRAY_FLAG_USE_8_BONE_WEIGHTS.
constexpr std::uint32_t kBoneWeights4 = RSE::ARRAY_WEIGHTS_SIZE;
constexpr std::uint32_t kBoneWeights8 = RSE::ARRAY_WEIGHTS_SIZE * 2;
// A bone AABB of this size is unused (Godot's "negative means unused").
const Math::Vec3 kUnusedBoneSize{-1.0f, -1.0f, -1.0f};
// The angle a compressed tangent stores is clamped into these halves of 0..1 by the binormal's sign.
constexpr double kNegativeBinormalAngleMax = 0.49999;
constexpr double kPositiveBinormalAngleMin = 0.500008;
// Godot's Math::PI, a double: the angle arithmetic runs in double as Godot's does.
constexpr double kPiDouble = std::numbers::pi;
// The binormal's sign a made tangent takes.
constexpr float kPositiveBinormal = 1.0f;

std::uint32_t BoneCount(std::uint64_t format) {
    return (format & RSE::ARRAY_FLAG_USE_8_BONE_WEIGHTS) ? kBoneWeights8 : kBoneWeights4;
}

std::uint16_t ToUnorm16(float value) { return std::uint16_t(std::clamp(value * kUnorm16, 0.0f, kUnorm16)); }

// What Godot's Variant gives when a value of one packed array is read as an element of another (Variant's conversion
// operators, on Runic's typed shader value).
template <typename T> T ElementAs(const ShaderValue &value) {
    if constexpr (std::is_same_v<T, std::uint8_t> || std::is_same_v<T, std::int32_t>) {
        return value.ToInt<T>();
    } else if constexpr (std::is_same_v<T, float> || std::is_same_v<T, double>) {
        return value.ToFloat<T>();
    } else if constexpr (std::is_same_v<T, Math::Vec2>) {
        return value.ToVector2();
    } else if constexpr (std::is_same_v<T, Math::Vec3>) {
        return value.ToVector3();
    } else {
        static_assert(std::is_same_v<T, Color>);
        return value.ToColor();
    }
}

// Godot's assignment of a Variant to a Vector<T> (_convert_array_from_variant): the array itself when it holds T's,
// else its elements converted one by one (into converted); none gives an empty array.
template <typename T> const std::vector<T> &ArrayAs(const SurfaceArray &array, std::vector<T> &converted) {
    if (const auto *same = std::get_if<std::vector<T>>(&array)) {
        return *same;
    }
    converted.clear();
    std::visit(
        [&](const auto &held) {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (!std::is_same_v<Held, std::monostate>) {
                converted.reserve(held.size());
                for (const auto &element : held) {
                    converted.push_back(ElementAs<T>(ShaderValue(element)));
                }
            }
        },
        array);
    return converted;
}

// Godot's ptr() of an empty Vector is null; std::vector's data() may not be.
template <typename T> T *PointerOf(std::vector<T> &array) { return array.empty() ? nullptr : array.data(); }

void GetAxisAngleOfTangent(const Math::Vec3 &normalIn, const Math::Vec4 &tangentIn, float &angleOut, Math::Vec3 &axis) {
    const Math::Vec3 normal = Math::Normalize(normalIn);
    const Math::Vec3 tangent = Math::Normalize(Math::Vec3(tangentIn.x, tangentIn.y, tangentIn.z));
    const float d = tangentIn.w;
    const Math::Vec3 binormal = Math::Normalize(Math::Cross(normal, tangent));
    float angle;

    Math::Basis tbn = Math::Basis();
    tbn.rows[0] = tangent;
    tbn.rows[1] = binormal;
    tbn.rows[2] = normal;
    GetAxisAngle(tbn, axis, angle);
    angleOut = float(angle);

    if (d < 0.0) {
        angleOut = float(std::clamp((1.0 - angleOut / kPiDouble) * 0.5, 0.0, kNegativeBinormalAngleMax));
    } else {
        angleOut = float(std::clamp((angleOut / kPiDouble) * 0.5 + 0.5, kPositiveBinormalAngleMin, 1.0));
    }
}

// The inputs to this function should match the outputs of _get_axis_angle. I.e. p_axis is a normalized vector
// and p_angle includes the binormal direction.
void GetTbnFromAxisAngle(const Math::Vec3 &axis, float angleIn, Math::Vec3 &normal, Math::Vec4 &tangent) {
    const float binormalSign = angleIn > 0.5 ? 1.0 : -1.0;
    const float angle = float(std::abs(angleIn * 2.0 - 1.0) * kPiDouble);

    const Math::Basis tbn = BasisFromAxisAngle(axis, angle);
    const Math::Vec3 tan = tbn.rows[0];
    tangent = Math::Vec4(tan.x, tan.y, tan.z, binormalSign);
    normal = tbn.rows[2];
}

Math::AABB ComputeAabbFromPoints(const Math::Vec3 *data, int length) {
    if (length == 0) {
        return Math::AABB();
    }

    Math::Vec3 min = data[0];
    Math::Vec3 max = data[0];

    for (int i = 1; i < length; ++i) {
        min = Math::Min(min, data[i]);
        max = Math::Max(max, data[i]);
    }

    return Math::AABB{min, max - min};
}

// Godot's Rect2::expand_to, with its MATH_CHECKS test (in every build, D27).
void ExpandTo(Math::Rect &rect, const Math::Vec2 &vector) {
    if (rect.size.x < 0 || rect.size.y < 0) [[unlikely]] {
        RUNIC_ERR_PRINT(
            "Rect2 size is negative, this is not supported. Use Rect2.abs() to get a Rect2 with a positive size.");
    }
    Math::Vec2 begin = rect.position;
    Math::Vec2 end = rect.position + rect.size;

    if (vector.x < begin.x) {
        begin.x = vector.x;
    }
    if (vector.y < begin.y) {
        begin.y = vector.y;
    }

    if (vector.x > end.x) {
        end.x = vector.x;
    }
    if (vector.y > end.y) {
        end.y = vector.y;
    }

    rect.position = begin;
    rect.size = end - begin;
}

// Vector4::is_zero_approx.
bool IsZeroApprox(const Math::Vec4 &v) {
    return Math::IsZeroApprox(v.x) && Math::IsZeroApprox(v.y) && Math::IsZeroApprox(v.z) && Math::IsZeroApprox(v.w);
}

// The tangent Godot makes for a vertex without one: an arbitrary vector tangential to the normal. This assumes that
// the normal is never (0,0,0).
Math::Vec3 MadeTangent(const Math::Vec3 &normal) {
    return Math::Normalize(Math::Cross(Math::Vec3(normal.z, -normal.x, normal.y), Math::Normalize(normal)));
}

// A compressed vertex: its normal's axis (octahedral) at the normal's offset, its position (in the bounds) and its
// tangent's angle.
void StoreCompressedVertex(std::uint8_t *vw, const std::uint32_t *offsets, std::uint32_t vertexStride,
                           std::uint32_t normalStride, int i, const Math::Vec3 &position, const Math::AABB &aabb,
                           const Math::Vec3 &normal, const Math::Vec4 &tangent) {
    float angle = 0.0;
    Math::Vec3 axis;
    GetAxisAngleOfTangent(normal, tangent, angle, axis);

    // Store axis.
    {
        const Math::Vec2 res = OctahedronEncode(axis);
        const std::uint16_t vector[2] = {ToUnorm16(res.x), ToUnorm16(res.y)};

        std::memcpy(&vw[offsets[RSE::ARRAY_NORMAL] + i * normalStride], vector, sizeof(vector));
    }

    // Store vertex position + angle.
    {
        const Math::Vec3 pos = (position - aabb.position) / aabb.size;
        const std::uint16_t vector[4] = {ToUnorm16(pos.x), ToUnorm16(pos.y), ToUnorm16(pos.z), ToUnorm16(angle)};

        std::memcpy(&vw[offsets[RSE::ARRAY_VERTEX] + i * vertexStride], vector, sizeof(vector));
    }
}

// An uncompressed tangent: octahedral, the binormal's sign in y's half.
void StoreTangent(std::uint8_t *vw, const std::uint32_t *offsets, std::uint32_t normalStride, int i,
                  const Math::Vec3 &tangent, float sign) {
    const Math::Vec2 res = OctahedronTangentEncode(tangent, sign);
    std::uint16_t vector[2] = {ToUnorm16(res.x), ToUnorm16(res.y)};

    if (vector[0] == 0 && vector[1] == kUnorm16Top) {
        // (1, 1) and (0, 1) decode to the same value, but (0, 1) messes with our compression detection.
        // So we sanitize here.
        vector[0] = kUnorm16Top;
    }

    std::memcpy(&vw[offsets[RSE::ARRAY_TANGENT] + i * normalStride], vector, sizeof(vector));
}

// A uv, compressed (normalized into 0-1 by the surface's uv scale) or not.
void StoreUv(std::uint8_t *aw, std::uint32_t offset, std::uint32_t attribStride, int i, Math::Vec2 vec, bool compressed,
             const Math::Vec4 &uvScale, const Math::Vec2 &scale) {
    if (compressed) {
        if (!IsZeroApprox(uvScale)) {
            // Normalize into 0-1 from possible range -uv_scale - uv_scale.
            vec = vec / scale + Math::Vec2(0.5, 0.5);
        }

        const std::uint16_t uv[2] = {ToUnorm16(vec.x), ToUnorm16(vec.y)};
        std::memcpy(&aw[offset + i * attribStride], uv, sizeof(uv));
    } else {
        const float uv[2] = {float(vec.x), float(vec.y)};
        std::memcpy(&aw[offset + i * attribStride], uv, sizeof(uv));
    }
}

inline Core::Error ErrInvalidData() { return Core::Fail("Invalid data"); }

} // namespace

ShaderValue::Type GetArrayType(const SurfaceArray &array) {
    static constexpr ShaderValue::Type kTypes[] = {ShaderValue::NIL,
                                                   ShaderValue::PACKED_BYTE_ARRAY,
                                                   ShaderValue::PACKED_INT32_ARRAY,
                                                   ShaderValue::PACKED_FLOAT32_ARRAY,
                                                   ShaderValue::PACKED_FLOAT64_ARRAY,
                                                   ShaderValue::PACKED_VECTOR2_ARRAY,
                                                   ShaderValue::PACKED_VECTOR3_ARRAY,
                                                   ShaderValue::PACKED_COLOR_ARRAY};
    static_assert(std::size(kTypes) == std::variant_size_v<SurfaceArray>);
    return kTypes[array.index()];
}

Core::Result<void> SurfaceSetData(const SurfaceArrays &arrays, std::uint64_t format, const std::uint32_t *offsets,
                                  std::uint32_t vertexStride, std::uint32_t normalStride, std::uint32_t attribStride,
                                  std::uint32_t skinStride, std::vector<std::uint8_t> &vertexArray,
                                  std::vector<std::uint8_t> &attribArray, std::vector<std::uint8_t> &skinArray,
                                  int vertexArrayLen, std::vector<std::uint8_t> &indexArray, int indexArrayLen,
                                  Math::AABB &aabbOut, std::vector<Math::AABB> &boneAabb, Math::Vec4 &uvScale) {
    std::uint8_t *vw = PointerOf(vertexArray);
    std::uint8_t *aw = PointerOf(attribArray);
    std::uint8_t *sw = PointerOf(skinArray);

    std::uint8_t *iw = nullptr;
    if (indexArray.size()) {
        iw = indexArray.data();
    }

    int maxBone = 0;

    // Preprocess UVs if compression is enabled
    if (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES &&
        ((format & RSE::ARRAY_FORMAT_TEX_UV) || (format & RSE::ARRAY_FORMAT_TEX_UV2))) {
        // Godot reads the uvs through a pointer into a copy that ends with its block: an array that had to be
        // converted (Vector3 uvs) is read after it is freed. The copies live as long as the pointers (P60).
        std::vector<Math::Vec2> uvConverted;
        std::vector<Math::Vec2> uv2Converted;
        const Math::Vec2 *uvSrc = nullptr;
        if (format & RSE::ARRAY_FORMAT_TEX_UV) {
            uvSrc = ArrayAs(arrays[RSE::ARRAY_TEX_UV], uvConverted).data();
        }

        const Math::Vec2 *uv2Src = nullptr;
        if (format & RSE::ARRAY_FORMAT_TEX_UV2) {
            uv2Src = ArrayAs(arrays[RSE::ARRAY_TEX_UV2], uv2Converted).data();
        }

        Math::Vec2 maxVal = Math::Vec2(0.0, 0.0);
        Math::Vec2 minVal = Math::Vec2(0.0, 0.0);
        Math::Vec2 maxVal2 = Math::Vec2(0.0, 0.0);
        Math::Vec2 minVal2 = Math::Vec2(0.0, 0.0);

        for (int i = 0; i < vertexArrayLen; i++) {
            if (format & RSE::ARRAY_FORMAT_TEX_UV) {
                maxVal = Math::Max(maxVal, uvSrc[i]);
                minVal = Math::Min(minVal, uvSrc[i]);
            }
            if (format & RSE::ARRAY_FORMAT_TEX_UV2) {
                maxVal2 = Math::Max(maxVal2, uv2Src[i]);
                minVal2 = Math::Min(minVal2, uv2Src[i]);
            }
        }

        maxVal = Math::Max(Math::Abs(maxVal), Math::Abs(minVal));
        maxVal2 = Math::Max(Math::Abs(maxVal2), Math::Abs(minVal2));

        if (minVal.x >= 0.0 && minVal2.x >= 0.0 && maxVal.x <= 1.0 && maxVal2.x <= 1.0 && minVal.y >= 0.0 &&
            minVal2.y >= 0.0 && maxVal.y <= 1.0 && maxVal2.y <= 1.0) {
            // When all channels are in the 0-1 range, we will compress to 16-bit without scaling to
            // preserve the bits as best as possible.
            uvScale = Math::Vec4(0.0, 0.0, 0.0, 0.0);
        } else {
            uvScale = Math::Vec4(maxVal.x, maxVal.y, maxVal2.x, maxVal2.y) * Math::Vec4(2.0, 2.0, 2.0, 2.0);
        }
    }

    for (int ai = 0; ai < RSE::ARRAY_MAX; ai++) {
        if (!(format & (1ULL << ai))) { // No array
            continue;
        }

        switch (ai) {
        case RSE::ARRAY_VERTEX: {
            if (format & RSE::ARRAY_FLAG_USE_2D_VERTICES) {
                std::vector<Math::Vec2> converted;
                const std::vector<Math::Vec2> &array = ArrayAs(arrays[ai], converted);
                RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen, ErrInvalidParameter());

                const Math::Vec2 *src = array.data();

                // Setting vertices means regenerating the AABB.
                Math::Rect aabb;

                {
                    for (int i = 0; i < vertexArrayLen; i++) {
                        const float vector[2] = {float(src[i].x), float(src[i].y)};

                        std::memcpy(&vw[offsets[ai] + i * vertexStride], vector, sizeof(vector));

                        if (i == 0) {
                            aabb = Math::Rect{src[i], kSmallVec2}; // Must have a bit of size.
                        } else {
                            ExpandTo(aabb, src[i]);
                        }
                    }
                }

                aabbOut = Math::AABB{Math::Vec3(aabb.position.x, aabb.position.y, 0),
                                     Math::Vec3(aabb.size.x, aabb.size.y, 0)};

            } else {
                std::vector<Math::Vec3> converted;
                const std::vector<Math::Vec3> &array = ArrayAs(arrays[ai], converted);
                RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen, ErrInvalidParameter());

                const Math::Vec3 *src = array.data();

                aabbOut = ComputeAabbFromPoints(src, vertexArrayLen);
                aabbOut.size = Math::Max(aabbOut.size, kSmallVec3);

                if (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
                    if (!(format & RSE::ARRAY_FORMAT_NORMAL)) {
                        // Early out if we are only setting vertex positions.
                        for (int i = 0; i < vertexArrayLen; i++) {
                            const Math::Vec3 pos = (src[i] - aabbOut.position) / aabbOut.size;
                            const std::uint16_t vector[4] = {ToUnorm16(pos.x), ToUnorm16(pos.y), ToUnorm16(pos.z),
                                                             std::uint16_t(0)};

                            std::memcpy(&vw[offsets[ai] + i * vertexStride], vector, sizeof(vector));
                        }
                        continue;
                    }

                    // Validate normal and tangent arrays.
                    RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[RSE::ARRAY_NORMAL]) != ShaderValue::PACKED_VECTOR3_ARRAY,
                                          ErrInvalidParameter());

                    const std::vector<Math::Vec3> &normalArray =
                        std::get<std::vector<Math::Vec3>>(arrays[RSE::ARRAY_NORMAL]);
                    RUNIC_ERR_FAIL_COND_V(int(normalArray.size()) != vertexArrayLen, ErrInvalidParameter());
                    const Math::Vec3 *normalSrc = normalArray.data();

                    const ShaderValue::Type tangentType = GetArrayType(arrays[RSE::ARRAY_TANGENT]);
                    RUNIC_ERR_FAIL_COND_V(tangentType != ShaderValue::PACKED_FLOAT32_ARRAY &&
                                              tangentType != ShaderValue::PACKED_FLOAT64_ARRAY &&
                                              tangentType != ShaderValue::NIL,
                                          ErrInvalidParameter());

                    // We need a different version if using double precision tangents.
                    if (tangentType == ShaderValue::PACKED_FLOAT32_ARRAY) {
                        const std::vector<float> &tangentArray =
                            std::get<std::vector<float>>(arrays[RSE::ARRAY_TANGENT]);
                        RUNIC_ERR_FAIL_COND_V(int(tangentArray.size()) != vertexArrayLen * kTangentComponents,
                                              ErrInvalidParameter());
                        const float *tangentSrc = tangentArray.data();

                        // Set data for vertex, normal, and tangent.
                        for (int i = 0; i < vertexArrayLen; i++) {
                            const Math::Vec4 tangent = Math::Vec4(tangentSrc[i * 4 + 0], tangentSrc[i * 4 + 1],
                                                                  tangentSrc[i * 4 + 2], tangentSrc[i * 4 + 3]);
                            StoreCompressedVertex(vw, offsets, vertexStride, normalStride, i, src[i], aabbOut,
                                                  normalSrc[i], tangent);
                        }
                    } else if (tangentType == ShaderValue::PACKED_FLOAT64_ARRAY) {
                        const std::vector<double> &tangentArray =
                            std::get<std::vector<double>>(arrays[RSE::ARRAY_TANGENT]);
                        RUNIC_ERR_FAIL_COND_V(int(tangentArray.size()) != vertexArrayLen * kTangentComponents,
                                              ErrInvalidParameter());
                        const double *tangentSrc = tangentArray.data();

                        // Set data for vertex, normal, and tangent.
                        for (int i = 0; i < vertexArrayLen; i++) {
                            const Math::Vec4 tangent =
                                Math::Vec4(float(tangentSrc[i * 4 + 0]), float(tangentSrc[i * 4 + 1]),
                                           float(tangentSrc[i * 4 + 2]), float(tangentSrc[i * 4 + 3]));
                            StoreCompressedVertex(vw, offsets, vertexStride, normalStride, i, src[i], aabbOut,
                                                  normalSrc[i], tangent);
                        }
                    } else { // No tangent array.
                        // Set data for vertex, normal, and tangent.
                        for (int i = 0; i < vertexArrayLen; i++) {
                            // Generate an arbitrary vector that is tangential to normal.
                            // This assumes that the normal is never (0,0,0).
                            const Math::Vec3 tan = MadeTangent(normalSrc[i]);
                            const Math::Vec4 tangent = Math::Vec4(tan.x, tan.y, tan.z, kPositiveBinormal);
                            StoreCompressedVertex(vw, offsets, vertexStride, normalStride, i, src[i], aabbOut,
                                                  normalSrc[i], tangent);
                        }
                    }
                } else {
                    for (int i = 0; i < vertexArrayLen; i++) {
                        const float vector[3] = {float(src[i].x), float(src[i].y), float(src[i].z)};

                        std::memcpy(&vw[offsets[ai] + i * vertexStride], vector, sizeof(vector));
                    }
                }
            }

        } break;
        case RSE::ARRAY_NORMAL: {
            // If using compression we store normal while storing vertices.
            if (!(format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_VECTOR3_ARRAY,
                                      ErrInvalidParameter());

                const std::vector<Math::Vec3> &array = std::get<std::vector<Math::Vec3>>(arrays[ai]);
                RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen, ErrInvalidParameter());

                const Math::Vec3 *src = array.data();
                for (int i = 0; i < vertexArrayLen; i++) {
                    const Math::Vec2 res = OctahedronEncode(src[i]);
                    const std::uint16_t vector[2] = {ToUnorm16(res.x), ToUnorm16(res.y)};

                    std::memcpy(&vw[offsets[ai] + i * normalStride], vector, sizeof(vector));
                }
            }
        } break;

        case RSE::ARRAY_TANGENT: {
            // If using compression we store tangent while storing vertices.
            if (!(format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                const ShaderValue::Type type = GetArrayType(arrays[ai]);
                RUNIC_ERR_FAIL_COND_V(type != ShaderValue::PACKED_FLOAT32_ARRAY &&
                                          type != ShaderValue::PACKED_FLOAT64_ARRAY && type != ShaderValue::NIL,
                                      ErrInvalidParameter());

                if (type == ShaderValue::PACKED_FLOAT32_ARRAY) {
                    const std::vector<float> &array = std::get<std::vector<float>>(arrays[ai]);
                    RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen * kTangentComponents,
                                          ErrInvalidParameter());
                    const float *srcPtr = array.data();

                    for (int i = 0; i < vertexArrayLen; i++) {
                        const Math::Vec3 src(srcPtr[i * 4 + 0], srcPtr[i * 4 + 1], srcPtr[i * 4 + 2]);
                        StoreTangent(vw, offsets, normalStride, i, src, srcPtr[i * 4 + 3]);
                    }
                } else if (type == ShaderValue::PACKED_FLOAT64_ARRAY) {
                    const std::vector<double> &array = std::get<std::vector<double>>(arrays[ai]);
                    RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen * kTangentComponents,
                                          ErrInvalidParameter());
                    const double *srcPtr = array.data();

                    for (int i = 0; i < vertexArrayLen; i++) {
                        const Math::Vec3 src(static_cast<float>(srcPtr[i * 4 + 0]),
                                             static_cast<float>(srcPtr[i * 4 + 1]),
                                             static_cast<float>(srcPtr[i * 4 + 2]));
                        StoreTangent(vw, offsets, normalStride, i, src, float(srcPtr[i * 4 + 3]));
                    }
                } else { // No tangent array.
                    RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[RSE::ARRAY_NORMAL]) != ShaderValue::PACKED_VECTOR3_ARRAY,
                                          ErrInvalidParameter());

                    const std::vector<Math::Vec3> &normalArray =
                        std::get<std::vector<Math::Vec3>>(arrays[RSE::ARRAY_NORMAL]);
                    RUNIC_ERR_FAIL_COND_V(int(normalArray.size()) != vertexArrayLen, ErrInvalidParameter());
                    const Math::Vec3 *normalSrc = normalArray.data();
                    // Set data for tangent.
                    for (int i = 0; i < vertexArrayLen; i++) {
                        // Generate an arbitrary vector that is tangential to normal.
                        // This assumes that the normal is never (0,0,0).
                        const Math::Vec3 tan = MadeTangent(normalSrc[i]);
                        StoreTangent(vw, offsets, normalStride, i, tan, kPositiveBinormal);
                    }
                }
            }
        } break;
        case RSE::ARRAY_COLOR: {
            RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_COLOR_ARRAY, ErrInvalidParameter());

            const std::vector<Color> &array = std::get<std::vector<Color>>(arrays[ai]);

            RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen, ErrInvalidParameter());

            const Color *src = array.data();
            for (int i = 0; i < vertexArrayLen; i++) {
                const std::uint8_t color8[4] = {std::uint8_t(std::clamp(src[i].r * kUnorm8, 0.0, kUnorm8)),
                                                std::uint8_t(std::clamp(src[i].g * kUnorm8, 0.0, kUnorm8)),
                                                std::uint8_t(std::clamp(src[i].b * kUnorm8, 0.0, kUnorm8)),
                                                std::uint8_t(std::clamp(src[i].a * kUnorm8, 0.0, kUnorm8))};
                std::memcpy(&aw[offsets[ai] + i * attribStride], color8, sizeof(color8));
            }
        } break;
        case RSE::ARRAY_TEX_UV:
        case RSE::ARRAY_TEX_UV2: {
            RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_VECTOR3_ARRAY &&
                                      GetArrayType(arrays[ai]) != ShaderValue::PACKED_VECTOR2_ARRAY,
                                  ErrInvalidParameter());

            std::vector<Math::Vec2> converted;
            const std::vector<Math::Vec2> &array = ArrayAs(arrays[ai], converted);

            RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen, ErrInvalidParameter());

            const Math::Vec2 *src = array.data();
            // ARRAY_TEX_UV scales by the uv scale's x and y, ARRAY_TEX_UV2 by its z and w.
            const Math::Vec2 scale =
                ai == RSE::ARRAY_TEX_UV ? Math::Vec2(uvScale.x, uvScale.y) : Math::Vec2(uvScale.z, uvScale.w);
            const bool compressed = format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES;
            for (int i = 0; i < vertexArrayLen; i++) {
                StoreUv(aw, offsets[ai], attribStride, i, src[i], compressed, uvScale, scale);
            }
        } break;
        case RSE::ARRAY_CUSTOM0:
        case RSE::ARRAY_CUSTOM1:
        case RSE::ARRAY_CUSTOM2:
        case RSE::ARRAY_CUSTOM3: {
            const std::uint32_t type = (format >> (RSE::ARRAY_FORMAT_CUSTOM_BASE +
                                                   RSE::ARRAY_FORMAT_CUSTOM_BITS * (ai - RSE::ARRAY_CUSTOM0))) &
                                       RSE::ARRAY_FORMAT_CUSTOM_MASK;
            switch (type) {
            case RSE::ARRAY_CUSTOM_RGBA8_UNORM:
            case RSE::ARRAY_CUSTOM_RGBA8_SNORM:
            case RSE::ARRAY_CUSTOM_RG_HALF: {
                // Size 4
                RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_BYTE_ARRAY,
                                      ErrInvalidParameter());

                const std::vector<std::uint8_t> &array = std::get<std::vector<std::uint8_t>>(arrays[ai]);

                RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen * kCustomPacked4Size, ErrInvalidParameter());

                const std::uint8_t *src = array.data();

                for (int i = 0; i < vertexArrayLen; i++) {
                    std::memcpy(&aw[offsets[ai] + i * attribStride], &src[i * kCustomPacked4Size], kCustomPacked4Size);
                }
            } break;
            case RSE::ARRAY_CUSTOM_RGBA_HALF: {
                // Size 8
                RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_BYTE_ARRAY,
                                      ErrInvalidParameter());

                const std::vector<std::uint8_t> &array = std::get<std::vector<std::uint8_t>>(arrays[ai]);

                RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen * kCustomHalf4Size, ErrInvalidParameter());

                const std::uint8_t *src = array.data();

                for (int i = 0; i < vertexArrayLen; i++) {
                    std::memcpy(&aw[offsets[ai] + i * attribStride], &src[i * kCustomHalf4Size], kCustomHalf4Size);
                }
            } break;
            case RSE::ARRAY_CUSTOM_R_FLOAT:
            case RSE::ARRAY_CUSTOM_RG_FLOAT:
            case RSE::ARRAY_CUSTOM_RGB_FLOAT:
            case RSE::ARRAY_CUSTOM_RGBA_FLOAT: {
                // RF
                RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_FLOAT32_ARRAY,
                                      ErrInvalidParameter());

                const std::vector<float> &array = std::get<std::vector<float>>(arrays[ai]);
                const std::int32_t s = std::int32_t(type) - RSE::ARRAY_CUSTOM_R_FLOAT + 1;

                RUNIC_ERR_FAIL_COND_V(int(array.size()) != vertexArrayLen * s, ErrInvalidParameter());

                const float *src = array.data();

                for (int i = 0; i < vertexArrayLen; i++) {
                    std::memcpy(&aw[offsets[ai] + i * attribStride], &src[i * s], sizeof(float) * s);
                }
            } break;
            default: {
            }
            }

        } break;
        case RSE::ARRAY_WEIGHTS: {
            const ShaderValue::Type type = GetArrayType(arrays[ai]);
            RUNIC_ERR_FAIL_COND_V(type != ShaderValue::PACKED_FLOAT32_ARRAY &&
                                      type != ShaderValue::PACKED_FLOAT64_ARRAY,
                                  ErrInvalidParameter());
            const std::uint32_t boneCount = BoneCount(format);
            if (type == ShaderValue::PACKED_FLOAT32_ARRAY) {
                const std::vector<float> &array = std::get<std::vector<float>>(arrays[ai]);
                RUNIC_ERR_FAIL_COND_V(std::int32_t(array.size()) != std::int32_t(vertexArrayLen * boneCount),
                                      ErrInvalidParameter());
                const float *src = array.data();
                {
                    std::uint16_t data[kBoneWeights8];
                    for (int i = 0; i < vertexArrayLen; i++) {
                        for (std::uint32_t j = 0; j < boneCount; j++) {
                            data[j] = std::uint16_t(std::clamp(src[i * boneCount + j] * kUnorm16, 0.0f, kUnorm16));
                        }

                        std::memcpy(&sw[offsets[ai] + i * skinStride], data, sizeof(std::uint16_t) * boneCount);
                    }
                }
            } else { // PACKED_FLOAT64_ARRAY
                const std::vector<double> &array = std::get<std::vector<double>>(arrays[ai]);
                RUNIC_ERR_FAIL_COND_V(std::int32_t(array.size()) != std::int32_t(vertexArrayLen * boneCount),
                                      ErrInvalidParameter());
                const double *src = array.data();
                {
                    std::uint16_t data[kBoneWeights8];
                    for (int i = 0; i < vertexArrayLen; i++) {
                        for (std::uint32_t j = 0; j < boneCount; j++) {
                            data[j] =
                                std::uint16_t(std::clamp(src[i * boneCount + j] * kUnorm16Double, 0.0, kUnorm16Double));
                        }

                        std::memcpy(&sw[offsets[ai] + i * skinStride], data, sizeof(std::uint16_t) * boneCount);
                    }
                }
            }
        } break;
        case RSE::ARRAY_BONES: {
            RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_INT32_ARRAY &&
                                      GetArrayType(arrays[ai]) != ShaderValue::PACKED_FLOAT32_ARRAY,
                                  ErrInvalidParameter());

            std::vector<std::int32_t> converted;
            const std::vector<std::int32_t> &array = ArrayAs(arrays[ai], converted);

            const std::uint32_t boneCount = BoneCount(format);

            RUNIC_ERR_FAIL_COND_V(std::int32_t(array.size()) != std::int32_t(vertexArrayLen * boneCount),
                                  ErrInvalidParameter());

            const std::int32_t *src = array.data();

            std::uint16_t data[kBoneWeights8];

            for (int i = 0; i < vertexArrayLen; i++) {
                for (std::uint32_t j = 0; j < boneCount; j++) {
                    data[j] = std::uint16_t(src[i * boneCount + j]);
                    maxBone = std::max(int(data[j]), maxBone);
                }

                std::memcpy(&sw[offsets[ai] + i * skinStride], data, sizeof(std::uint16_t) * boneCount);
            }

        } break;

        case RSE::ARRAY_INDEX: {
            RUNIC_ERR_FAIL_NULL_V(iw, ErrInvalidData());
            RUNIC_ERR_FAIL_COND_V(indexArrayLen <= 0, ErrInvalidData());
            RUNIC_ERR_FAIL_COND_V(GetArrayType(arrays[ai]) != ShaderValue::PACKED_INT32_ARRAY, ErrInvalidParameter());

            const std::vector<std::int32_t> &indices = std::get<std::vector<std::int32_t>>(arrays[ai]);
            RUNIC_ERR_FAIL_COND_V(indices.empty(), ErrInvalidParameter());
            RUNIC_ERR_FAIL_COND_V(int(indices.size()) != indexArrayLen, ErrInvalidParameter());

            /* determine whether using 16 or 32 bits indices */

            const std::int32_t *src = indices.data();

            for (int i = 0; i < indexArrayLen; i++) {
                if (vertexArrayLen <= kIndex16VertexLimit && vertexArrayLen > 0) {
                    const std::uint16_t v = std::uint16_t(src[i]);

                    std::memcpy(&iw[i * sizeof(v)], &v, sizeof(v));
                } else {
                    const std::uint32_t v = std::uint32_t(src[i]);

                    std::memcpy(&iw[i * sizeof(v)], &v, sizeof(v));
                }
            }
        } break;
        default: {
            RUNIC_ERR_FAIL_V(ErrInvalidData());
        }
        }
    }

    if (format & RSE::ARRAY_FORMAT_BONES) {
        // Create AABBs for each detected bone.
        const int totalBones = maxBone + 1;

        const bool first = boneAabb.empty();

        boneAabb.resize(totalBones);

        const int weightCount = int(BoneCount(format));

        if (first) {
            for (int i = 0; i < totalBones; i++) {
                boneAabb[i].size = kUnusedBoneSize; // Negative means unused.
            }
        }

        std::vector<Math::Vec3> verticesConverted;
        std::vector<std::int32_t> bonesConverted;
        std::vector<float> weightsConverted;
        const std::vector<Math::Vec3> &vertices = ArrayAs(arrays[RSE::ARRAY_VERTEX], verticesConverted);
        const std::vector<std::int32_t> &bones = ArrayAs(arrays[RSE::ARRAY_BONES], bonesConverted);
        const std::vector<float> &weights = ArrayAs(arrays[RSE::ARRAY_WEIGHTS], weightsConverted);

        bool anyValid = false;

        if (vertices.size() && bones.size() == vertices.size() * weightCount && weights.size() == bones.size()) {
            const int vs = int(vertices.size());
            const Math::Vec3 *rv = vertices.data();
            const std::int32_t *rb = bones.data();
            const float *rw = weights.data();

            Math::AABB *bptr = boneAabb.data();

            for (int i = 0; i < vs; i++) {
                const Math::Vec3 v = rv[i];
                for (int j = 0; j < weightCount; j++) {
                    const int idx = rb[i * weightCount + j];
                    const float w = rw[i * weightCount + j];
                    if (w == 0) {
                        continue; // break;
                    }
                    RUNIC_ERR_FAIL_INDEX_V(idx, totalBones, ErrInvalidData());

                    if (bptr[idx].size.x < 0) {
                        // First
                        bptr[idx] = Math::AABB{v, kSmallVec3};
                        anyValid = true;
                    } else {
                        bptr[idx] = bptr[idx].Expanded(v);
                    }
                }
            }
        }

        if (!anyValid && first) {
            boneAabb.clear();
        }
    }
    return {};
}

std::uint32_t MeshSurfaceGetFormatOffset(std::uint64_t format, int vertexLen, int arrayIndex) {
    RUNIC_ERR_FAIL_INDEX_V(arrayIndex, RSE::ARRAY_MAX, 0);
    format = format & ~std::uint64_t(RSE::ARRAY_FORMAT_INDEX);
    std::uint32_t offsets[RSE::ARRAY_MAX];
    std::uint32_t vstr;
    std::uint32_t ntstr;
    std::uint32_t astr;
    std::uint32_t sstr;
    MeshSurfaceMakeOffsetsFromFormat(format, vertexLen, 0, offsets, vstr, ntstr, astr, sstr);
    return offsets[arrayIndex];
}

std::uint32_t MeshSurfaceGetFormatVertexStride(std::uint64_t format, int vertexLen) {
    format = format & ~std::uint64_t(RSE::ARRAY_FORMAT_INDEX);
    std::uint32_t offsets[RSE::ARRAY_MAX];
    std::uint32_t vstr;
    std::uint32_t ntstr;
    std::uint32_t astr;
    std::uint32_t sstr;
    MeshSurfaceMakeOffsetsFromFormat(format, vertexLen, 0, offsets, vstr, ntstr, astr, sstr);
    return vstr;
}

std::uint32_t MeshSurfaceGetFormatNormalTangentStride(std::uint64_t format, int vertexLen) {
    format = format & ~std::uint64_t(RSE::ARRAY_FORMAT_INDEX);
    std::uint32_t offsets[RSE::ARRAY_MAX];
    std::uint32_t vstr;
    std::uint32_t ntstr;
    std::uint32_t astr;
    std::uint32_t sstr;
    MeshSurfaceMakeOffsetsFromFormat(format, vertexLen, 0, offsets, vstr, ntstr, astr, sstr);
    return ntstr;
}

std::uint32_t MeshSurfaceGetFormatAttributeStride(std::uint64_t format, int vertexLen) {
    format = format & ~std::uint64_t(RSE::ARRAY_FORMAT_INDEX);
    std::uint32_t offsets[RSE::ARRAY_MAX];
    std::uint32_t vstr;
    std::uint32_t ntstr;
    std::uint32_t astr;
    std::uint32_t sstr;
    MeshSurfaceMakeOffsetsFromFormat(format, vertexLen, 0, offsets, vstr, ntstr, astr, sstr);
    return astr;
}

std::uint32_t MeshSurfaceGetFormatSkinStride(std::uint64_t format, int vertexLen) {
    format = format & ~std::uint64_t(RSE::ARRAY_FORMAT_INDEX);
    std::uint32_t offsets[RSE::ARRAY_MAX];
    std::uint32_t vstr;
    std::uint32_t ntstr;
    std::uint32_t astr;
    std::uint32_t sstr;
    MeshSurfaceMakeOffsetsFromFormat(format, vertexLen, 0, offsets, vstr, ntstr, astr, sstr);
    return sstr;
}

std::uint32_t MeshSurfaceGetFormatIndexStride(std::uint64_t format, int vertexLen) {
    if (!(format & RSE::ARRAY_FORMAT_INDEX)) {
        return 0;
    }

    // Determine whether using 16 or 32 bits indices.
    if (vertexLen <= kIndex16VertexLimit && vertexLen > 0) {
        return sizeof(std::uint16_t);
    } else {
        return sizeof(std::uint32_t);
    }
}

void MeshSurfaceMakeOffsetsFromFormat(std::uint64_t format, int vertexLen, int indexLen, std::uint32_t *offsets,
                                      std::uint32_t &vertexElementSize, std::uint32_t &normalElementSize,
                                      std::uint32_t &attribElementSize, std::uint32_t &skinElementSize) {
    vertexElementSize = 0;
    normalElementSize = 0;
    attribElementSize = 0;
    skinElementSize = 0;

    std::uint32_t *sizeAccum = nullptr;

    for (int i = 0; i < RSE::ARRAY_MAX; i++) {
        offsets[i] = 0; // Reset

        if (i == RSE::ARRAY_VERTEX) {
            sizeAccum = &vertexElementSize;
        } else if (i == RSE::ARRAY_NORMAL) {
            sizeAccum = &normalElementSize;
        } else if (i == RSE::ARRAY_COLOR) {
            sizeAccum = &attribElementSize;
        } else if (i == RSE::ARRAY_BONES) {
            sizeAccum = &skinElementSize;
        }

        if (!(format & (1ULL << i))) { // No array
            continue;
        }

        int elemSize = 0;

        switch (i) {
        case RSE::ARRAY_VERTEX: {
            if (format & RSE::ARRAY_FLAG_USE_2D_VERTICES) {
                elemSize = kVertex2dFloats;
            } else {
                elemSize = (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) ? kCompressedVertexFloats : kVertex3dFloats;
            }

            elemSize *= sizeof(float);
        } break;
        case RSE::ARRAY_NORMAL: {
            elemSize = kOctahedralSize;
        } break;
        case RSE::ARRAY_TANGENT: {
            elemSize = (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) ? 0 : kOctahedralSize;
        } break;
        case RSE::ARRAY_COLOR: {
            elemSize = kColorSize;
        } break;
        case RSE::ARRAY_TEX_UV: {
            elemSize = (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) ? kCompressedUvSize : kUvSize;
        } break;
        case RSE::ARRAY_TEX_UV2: {
            elemSize = (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) ? kCompressedUvSize : kUvSize;
        } break;
        case RSE::ARRAY_CUSTOM0:
        case RSE::ARRAY_CUSTOM1:
        case RSE::ARRAY_CUSTOM2:
        case RSE::ARRAY_CUSTOM3: {
            const std::uint64_t customFormat =
                (format >>
                 (RSE::ARRAY_FORMAT_CUSTOM_BASE + (RSE::ARRAY_FORMAT_CUSTOM_BITS * (i - RSE::ARRAY_CUSTOM0)))) &
                RSE::ARRAY_FORMAT_CUSTOM_MASK;
            // Godot's switch over the eight custom formats gives each its size.
            if (customFormat < RSE::ARRAY_CUSTOM_MAX) {
                elemSize = int(kCustomFormatSizes[customFormat]);
            }
        } break;
        case RSE::ARRAY_WEIGHTS: {
            const std::uint32_t boneCount = BoneCount(format);
            elemSize = sizeof(std::uint16_t) * boneCount;

        } break;
        case RSE::ARRAY_BONES: {
            const std::uint32_t boneCount = BoneCount(format);
            elemSize = sizeof(std::uint16_t) * boneCount;
        } break;
        case RSE::ARRAY_INDEX: {
            if (indexLen <= 0) {
                RUNIC_ERR_PRINT("index_array_len==NO_INDEX_ARRAY");
                break;
            }
            /* determine whether using 16 or 32 bits indices */
            if (vertexLen <= kIndex16VertexLimit && vertexLen > 0) {
                elemSize = sizeof(std::uint16_t);
            } else {
                elemSize = sizeof(std::uint32_t);
            }
            offsets[i] = elemSize;
            continue;
        }
        default: {
            RUNIC_ERR_FAIL();
        }
        }

        if (sizeAccum != nullptr) {
            offsets[i] = (*sizeAccum);
            if (i == RSE::ARRAY_NORMAL || i == RSE::ARRAY_TANGENT) {
                offsets[i] += vertexElementSize * vertexLen;
            }
            (*sizeAccum) += elemSize;
        } else {
            offsets[i] = 0;
        }
    }
}

Core::Result<void> MeshCreateSurfaceDataFromArrays(SurfaceData *surfaceDataOut, RSE::PrimitiveType primitive,
                                                   const SurfaceArrays &arrays,
                                                   std::span<const SurfaceArrays> blendShapes, const SurfaceLods &lods,
                                                   std::uint64_t compressFormat) {
    RUNIC_ERR_FAIL_INDEX_V(primitive, RSE::PRIMITIVE_MAX, ErrInvalidParameter());
    // Godot's check that the Array holds ARRAY_MAX arrays: SurfaceArrays always does.

    std::uint64_t format = 0;

    // Validation
    int indexArrayLen = 0;
    int arrayLen = 0;

    for (int i = 0; i < int(arrays.size()); i++) {
        if (GetArrayType(arrays[i]) == ShaderValue::NIL) {
            continue;
        }

        format |= (1ULL << i);

        if (i == RSE::ARRAY_VERTEX) {
            switch (GetArrayType(arrays[i])) {
            case ShaderValue::PACKED_VECTOR2_ARRAY: {
                arrayLen = int(std::get<std::vector<Math::Vec2>>(arrays[i]).size());
                format |= RSE::ARRAY_FLAG_USE_2D_VERTICES;
            } break;
            case ShaderValue::PACKED_VECTOR3_ARRAY: {
                RUNIC_ERR_FAIL_COND_V(compressFormat & RSE::ARRAY_FLAG_USE_2D_VERTICES, ErrInvalidParameter());
                arrayLen = int(std::get<std::vector<Math::Vec3>>(arrays[i]).size());
            } break;
            default: {
                RUNIC_ERR_FAIL_V_MSG(ErrInvalidData(),
                                     "Vertex array must be a PackedVector2Array or PackedVector3Array.");
            } break;
            }
            RUNIC_ERR_FAIL_COND_V(arrayLen == 0, ErrInvalidData());
        } else if (i == RSE::ARRAY_NORMAL) {
            if (GetArrayType(arrays[RSE::ARRAY_TANGENT]) == ShaderValue::NIL) {
                // We must use tangents if using normals.
                format |= (1ULL << RSE::ARRAY_TANGENT);
            }
        } else if (i == RSE::ARRAY_BONES) {
            switch (GetArrayType(arrays[i])) {
            case ShaderValue::PACKED_INT32_ARRAY: {
                std::vector<Math::Vec3> verticesConverted;
                const std::vector<Math::Vec3> &vertices = ArrayAs(arrays[RSE::ARRAY_VERTEX], verticesConverted);
                const std::vector<std::int32_t> &bones = std::get<std::vector<std::int32_t>>(arrays[i]);
                const std::int32_t bone8GroupCount = std::int32_t(bones.size()) / (RSE::ARRAY_WEIGHTS_SIZE * 2);
                const std::int32_t vertexCount = std::int32_t(vertices.size());
                if (vertexCount == bone8GroupCount) {
                    format |= RSE::ARRAY_FLAG_USE_8_BONE_WEIGHTS;
                }
            } break;
            default: {
                RUNIC_ERR_FAIL_V_MSG(ErrInvalidData(), "Bones array must be a PackedInt32Array.");
            } break;
            }
        } else if (i == RSE::ARRAY_INDEX) {
            std::vector<std::int32_t> converted;
            indexArrayLen = int(ArrayAs(arrays[i], converted).size());
        }
    }

    if (blendShapes.size()) {
        // Validate format for morphs.
        for (std::size_t i = 0; i < blendShapes.size(); i++) {
            std::uint32_t bsformat = 0;
            const SurfaceArrays &arr = blendShapes[i];
            for (int j = 0; j < int(arr.size()); j++) {
                if (GetArrayType(arr[j]) != ShaderValue::NIL) {
                    bsformat |= (1 << j);
                }
            }
            if (bsformat & RSE::ARRAY_FORMAT_NORMAL) {
                // We must use tangents if using normals.
                bsformat |= RSE::ARRAY_FORMAT_TANGENT;
            }

            RUNIC_ERR_FAIL_COND_V_MSG(bsformat != (format & RSE::ARRAY_FORMAT_BLEND_SHAPE_MASK), ErrInvalidParameter(),
                                      "Blend shape format must match the main array format for Vertex, Normal and "
                                      "Tangent arrays.");
        }
    }

    for (std::uint32_t i = 0; i < RSE::ARRAY_CUSTOM_COUNT; ++i) {
        // Include custom array format type.
        if (format & (1ULL << (RSE::ARRAY_CUSTOM0 + i))) {
            format |= (std::uint64_t(RSE::ARRAY_FORMAT_CUSTOM_MASK)
                       << (RSE::ARRAY_FORMAT_CUSTOM_BASE + i * RSE::ARRAY_FORMAT_CUSTOM_BITS)) &
                      compressFormat;
        }
    }

    std::uint32_t offsets[RSE::ARRAY_MAX];

    std::uint32_t vertexElementSize;
    std::uint32_t normalElementSize;
    std::uint32_t attribElementSize;
    std::uint32_t skinElementSize;

    const std::uint64_t mask = (1ULL << RSE::ARRAY_MAX) - 1ULL;
    format |= (~mask) & compressFormat; // Make the full format.

    // Force version to the current version as this function will always return a surface with the current version.
    format &= ~(std::uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
    format |= RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION &
              (std::uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);

    MeshSurfaceMakeOffsetsFromFormat(format, arrayLen, indexArrayLen, offsets, vertexElementSize, normalElementSize,
                                     attribElementSize, skinElementSize);

    if ((format & RSE::ARRAY_FORMAT_VERTEX) == 0 && !(format & RSE::ARRAY_FLAG_USES_EMPTY_VERTEX_ARRAY)) {
        RUNIC_ERR_PRINT("Mesh created without vertex array. This mesh will not be visible with the default shader. If "
                        "using an empty vertex array is intentional, create the mesh with the "
                        "RSE::ARRAY_FLAG_USES_EMPTY_VERTEX_ARRAY flag to silence this error.");
        // Set the flag here after warning to suppress errors down the pipeline.
        format |= RSE::ARRAY_FLAG_USES_EMPTY_VERTEX_ARRAY;
    }

    if ((format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) &&
        ((format & RSE::ARRAY_FORMAT_NORMAL) || (format & RSE::ARRAY_FORMAT_TANGENT))) {
        // If using normals or tangents, then we need all three.
        RUNIC_ERR_FAIL_COND_V_MSG(!(format & RSE::ARRAY_FORMAT_VERTEX), ErrInvalidParameter(),
                                  "Can't use compression flag 'RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES' while using "
                                  "normals or tangents without vertex array.");
        RUNIC_ERR_FAIL_COND_V_MSG(!(format & RSE::ARRAY_FORMAT_NORMAL), ErrInvalidParameter(),
                                  "Can't use compression flag 'RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES' while using "
                                  "tangents without normal array.");
    }

    const int vertexArraySize = int((vertexElementSize + normalElementSize) * arrayLen);
    const int attribArraySize = int(attribElementSize * arrayLen);
    const int skinArraySize = int(skinElementSize * arrayLen);
    const int indexArraySize = int(offsets[RSE::ARRAY_INDEX] * indexArrayLen);

    std::vector<std::uint8_t> vertexArray;
    vertexArray.resize(vertexArraySize);

    std::vector<std::uint8_t> attribArray;
    attribArray.resize(attribArraySize);

    std::vector<std::uint8_t> skinArray;
    skinArray.resize(skinArraySize);

    std::vector<std::uint8_t> indexArray;
    indexArray.resize(indexArraySize);

    Math::AABB aabb;
    std::vector<Math::AABB> boneAabb;

    Math::Vec4 uvScale = Math::Vec4(0.0, 0.0, 0.0, 0.0);

    const Core::Result<void> err = SurfaceSetData(
        arrays, format, offsets, vertexElementSize, normalElementSize, attribElementSize, skinElementSize, vertexArray,
        attribArray, skinArray, arrayLen, indexArray, indexArrayLen, aabb, boneAabb, uvScale);
    RUNIC_ERR_FAIL_COND_V_MSG(!err, ErrInvalidData(), "Invalid array format for surface.");

    std::vector<std::uint8_t> blendShapeData;

    if (blendShapes.size()) {
        const std::uint32_t bsFormat = std::uint32_t(format & RSE::ARRAY_FORMAT_BLEND_SHAPE_MASK);
        for (std::size_t i = 0; i < blendShapes.size(); i++) {
            std::vector<std::uint8_t> vertexArrayShape;
            vertexArrayShape.resize(vertexArraySize);
            std::vector<std::uint8_t> noindex;
            std::vector<std::uint8_t> noattrib;
            std::vector<std::uint8_t> noskin;

            Math::AABB laabb;
            Math::Vec4 boneUvScale; // Not used.
            const Core::Result<void> err2 =
                SurfaceSetData(blendShapes[i], bsFormat, offsets, vertexElementSize, normalElementSize, 0, 0,
                               vertexArrayShape, noattrib, noskin, arrayLen, noindex, 0, laabb, boneAabb, boneUvScale);
            aabb = aabb.Merged(laabb);
            RUNIC_ERR_FAIL_COND_V_MSG(!err2, ErrInvalidData(), "Invalid blend shape array format for surface.");

            blendShapeData.insert(blendShapeData.end(), vertexArrayShape.begin(), vertexArrayShape.end());
        }
    }
    std::vector<SurfaceData::LOD> surfaceLods;
    if (indexArrayLen) {
        // Godot sorts the dictionary's keys (otherwise lod levels may get skipped); the map keeps them sorted.
        for (const auto &[distance, indices] : lods) {
            RUNIC_ERR_CONTINUE(distance <= 0.0);
            RUNIC_ERR_CONTINUE(indices.empty());
            const std::uint32_t indexCount = std::uint32_t(indices.size());
            RUNIC_ERR_CONTINUE(indexCount >= std::uint32_t(indexArrayLen)); // Should be smaller..

            const std::int32_t *r = indices.data();

            std::vector<std::uint8_t> data;
            if (arrayLen <= kIndex16VertexLimit) {
                // 16 bits indices
                data.resize(indices.size() * sizeof(std::uint16_t));
                for (std::uint32_t i = 0; i < indexCount; i++) {
                    const std::uint16_t index = std::uint16_t(r[i]);
                    std::memcpy(&data[i * sizeof(index)], &index, sizeof(index));
                }
            } else {
                // 32 bits indices
                data.resize(indices.size() * sizeof(std::uint32_t));
                for (std::uint32_t i = 0; i < indexCount; i++) {
                    const std::uint32_t index = std::uint32_t(r[i]);
                    std::memcpy(&data[i * sizeof(index)], &index, sizeof(index));
                }
            }

            SurfaceData::LOD lod;
            lod.edgeLength = distance;
            lod.indexData = std::move(data);
            surfaceLods.push_back(std::move(lod));
        }
    }

    SurfaceData &surfaceData = *surfaceDataOut;
    surfaceData.format = format;
    surfaceData.primitive = primitive;
    surfaceData.aabb = aabb;
    surfaceData.vertexData = std::move(vertexArray);
    surfaceData.attributeData = std::move(attribArray);
    surfaceData.skinData = std::move(skinArray);
    surfaceData.vertexCount = std::uint32_t(arrayLen);
    surfaceData.indexData = std::move(indexArray);
    surfaceData.indexCount = std::uint32_t(indexArrayLen);
    surfaceData.blendShapeData = std::move(blendShapeData);
    surfaceData.boneAabbs = std::move(boneAabb);
    surfaceData.lods = std::move(surfaceLods);
    surfaceData.uvScale = uvScale;

    return {};
}

void MeshAddSurfaceFromArrays(RendererMeshStorage &storage, Core::Rid mesh, RSE::PrimitiveType primitive,
                              const SurfaceArrays &arrays, std::span<const SurfaceArrays> blendShapes,
                              const SurfaceLods &lods, std::uint64_t compressFormat) {
    SurfaceData sd;
    const Core::Result<void> err =
        MeshCreateSurfaceDataFromArrays(&sd, primitive, arrays, blendShapes, lods, compressFormat);
    if (!err) {
        return;
    }
    storage.MeshAddSurface(mesh, sd);
}

SurfaceArrays GetArrayFromSurface(std::uint64_t format, std::span<const std::uint8_t> vertexData,
                                  std::span<const std::uint8_t> attribData, std::span<const std::uint8_t> skinData,
                                  int vertexLen, std::span<const std::uint8_t> indexData, int indexLen,
                                  const Math::AABB &aabb, const Math::Vec4 &uvScale) {
    std::uint32_t offsets[RSE::ARRAY_MAX];

    std::uint32_t vertexElemSize;
    std::uint32_t normalElemSize;
    std::uint32_t attribElemSize;
    std::uint32_t skinElemSize;
    MeshSurfaceMakeOffsetsFromFormat(format, vertexLen, indexLen, offsets, vertexElemSize, normalElemSize,
                                     attribElemSize, skinElemSize);

    SurfaceArrays ret;

    const std::uint8_t *r = vertexData.data();
    const std::uint8_t *ar = attribData.data();
    const std::uint8_t *sr = skinData.data();

    // A 16-bit value of a packed array, and two of them as Godot reads a uint32_t.
    const auto read16 = [](const std::uint8_t *at, int k) {
        std::uint16_t v;
        std::memcpy(&v, at + k * sizeof(v), sizeof(v));
        return v;
    };
    const auto read32 = [](const std::uint8_t *at) {
        std::uint32_t v;
        std::memcpy(&v, at, sizeof(v));
        return v;
    };
    const auto readFloat = [](const std::uint8_t *at, int k) {
        float v;
        std::memcpy(&v, at + k * sizeof(v), sizeof(v));
        return v;
    };
    constexpr std::uint32_t kLow16 = 0xFFFF;
    constexpr std::uint32_t kHigh16Shift = 16;

    for (int i = 0; i < RSE::ARRAY_MAX; i++) {
        if (!(format & (1ULL << i))) {
            continue;
        }

        switch (i) {
        case RSE::ARRAY_VERTEX: {
            if (format & RSE::ARRAY_FLAG_USE_2D_VERTICES) {
                std::vector<Math::Vec2> arr2d;
                arr2d.resize(vertexLen);

                {
                    Math::Vec2 *w = PointerOf(arr2d);

                    for (int j = 0; j < vertexLen; j++) {
                        const std::uint8_t *v = &r[j * vertexElemSize + offsets[i]];
                        w[j] = Math::Vec2(readFloat(v, 0), readFloat(v, 1));
                    }
                }

                ret[i] = std::move(arr2d);
            } else {
                std::vector<Math::Vec3> arr3d;
                arr3d.resize(vertexLen);

                {
                    Math::Vec3 *w = PointerOf(arr3d);

                    if (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
                        // We only have vertices to read, so just read them and skip everything else.
                        if (!(format & RSE::ARRAY_FORMAT_NORMAL)) {
                            for (int j = 0; j < vertexLen; j++) {
                                const std::uint8_t *v = &r[j * vertexElemSize + offsets[i]];
                                const Math::Vec3 vec = Math::Vec3(float(read16(v, 0) / kUnorm16Double),
                                                                  float(read16(v, 1) / kUnorm16Double),
                                                                  float(read16(v, 2) / kUnorm16Double));
                                w[j] = (vec * aabb.size) + aabb.position;
                            }
                            ret[i] = std::move(arr3d);
                            continue;
                        }

                        std::vector<Math::Vec3> normals;
                        normals.resize(vertexLen);
                        Math::Vec3 *normalsw = PointerOf(normals);

                        std::vector<float> tangents;
                        tangents.resize(vertexLen * kTangentComponents);
                        float *tangentsw = PointerOf(tangents);

                        for (int j = 0; j < vertexLen; j++) {
                            const std::uint32_t n = read32(&r[j * normalElemSize + offsets[RSE::ARRAY_NORMAL]]);
                            const Math::Vec3 axis =
                                OctahedronDecode(Math::Vec2(float((n & kLow16) / kUnorm16Double),
                                                            float(((n >> kHigh16Shift) & kLow16) / kUnorm16Double)));

                            const std::uint8_t *v = &r[j * vertexElemSize + offsets[i]];
                            const Math::Vec3 vec =
                                Math::Vec3(float(read16(v, 0) / kUnorm16Double), float(read16(v, 1) / kUnorm16Double),
                                           float(read16(v, 2) / kUnorm16Double));
                            const float angle = float(read16(v, 3) / kUnorm16Double);
                            w[j] = (vec * aabb.size) + aabb.position;

                            Math::Vec3 normal;
                            Math::Vec4 tan;
                            GetTbnFromAxisAngle(axis, angle, normal, tan);

                            normalsw[j] = normal;
                            tangentsw[j * 4 + 0] = tan.x;
                            tangentsw[j * 4 + 1] = tan.y;
                            tangentsw[j * 4 + 2] = tan.z;
                            tangentsw[j * 4 + 3] = tan.w;
                        }
                        ret[RSE::ARRAY_NORMAL] = std::move(normals);
                        ret[RSE::ARRAY_TANGENT] = std::move(tangents);

                    } else {
                        for (int j = 0; j < vertexLen; j++) {
                            const std::uint8_t *v = &r[j * vertexElemSize + offsets[i]];
                            w[j] = Math::Vec3(readFloat(v, 0), readFloat(v, 1), readFloat(v, 2));
                        }
                    }
                }

                ret[i] = std::move(arr3d);
            }

        } break;
        case RSE::ARRAY_NORMAL: {
            if (!(format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                std::vector<Math::Vec3> arr;
                arr.resize(vertexLen);

                Math::Vec3 *w = PointerOf(arr);

                for (int j = 0; j < vertexLen; j++) {
                    const std::uint32_t v = read32(&r[j * normalElemSize + offsets[i]]);

                    w[j] = OctahedronDecode(Math::Vec2(float((v & kLow16) / kUnorm16Double),
                                                       float(((v >> kHigh16Shift) & kLow16) / kUnorm16Double)));
                }

                ret[i] = std::move(arr);
            }
        } break;

        case RSE::ARRAY_TANGENT: {
            if (!(format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES)) {
                std::vector<float> arr;
                arr.resize(vertexLen * kTangentComponents);

                float *w = PointerOf(arr);

                for (int j = 0; j < vertexLen; j++) {
                    const std::uint32_t v = read32(&r[j * normalElemSize + offsets[i]]);
                    float tangentSign;
                    const Math::Vec3 res =
                        OctahedronTangentDecode(Math::Vec2(float((v & kLow16) / kUnorm16Double),
                                                           float(((v >> kHigh16Shift) & kLow16) / kUnorm16Double)),
                                                &tangentSign);
                    w[j * 4 + 0] = res.x;
                    w[j * 4 + 1] = res.y;
                    w[j * 4 + 2] = res.z;
                    w[j * 4 + 3] = tangentSign;
                }

                ret[i] = std::move(arr);
            }
        } break;
        case RSE::ARRAY_COLOR: {
            std::vector<Color> arr;
            arr.resize(vertexLen);

            Color *w = PointerOf(arr);

            for (std::int32_t j = 0; j < vertexLen; j++) {
                const std::uint8_t *v = &ar[j * attribElemSize + offsets[i]];

                w[j] =
                    Color(float(v[0] / kUnorm8), float(v[1] / kUnorm8), float(v[2] / kUnorm8), float(v[3] / kUnorm8));
            }

            ret[i] = std::move(arr);
        } break;
        case RSE::ARRAY_TEX_UV:
        case RSE::ARRAY_TEX_UV2: {
            std::vector<Math::Vec2> arr;
            arr.resize(vertexLen);

            Math::Vec2 *w = PointerOf(arr);
            // ARRAY_TEX_UV scales by the uv scale's x and y, ARRAY_TEX_UV2 by its z and w.
            const Math::Vec2 scale =
                i == RSE::ARRAY_TEX_UV ? Math::Vec2(uvScale.x, uvScale.y) : Math::Vec2(uvScale.z, uvScale.w);
            if (format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES) {
                for (int j = 0; j < vertexLen; j++) {
                    const std::uint8_t *v = &ar[j * attribElemSize + offsets[i]];
                    Math::Vec2 vec =
                        Math::Vec2(float(read16(v, 0) / kUnorm16Double), float(read16(v, 1) / kUnorm16Double));
                    if (!IsZeroApprox(uvScale)) {
                        vec = (vec - Math::Vec2(0.5, 0.5)) * scale;
                    }

                    w[j] = vec;
                }
            } else {
                for (int j = 0; j < vertexLen; j++) {
                    const std::uint8_t *v = &ar[j * attribElemSize + offsets[i]];
                    w[j] = Math::Vec2(readFloat(v, 0), readFloat(v, 1));
                }
            }
            ret[i] = std::move(arr);
        } break;
        case RSE::ARRAY_CUSTOM0:
        case RSE::ARRAY_CUSTOM1:
        case RSE::ARRAY_CUSTOM2:
        case RSE::ARRAY_CUSTOM3: {
            const std::uint32_t type =
                (format >> (RSE::ARRAY_FORMAT_CUSTOM_BASE + RSE::ARRAY_FORMAT_CUSTOM_BITS * (i - RSE::ARRAY_CUSTOM0))) &
                RSE::ARRAY_FORMAT_CUSTOM_MASK;
            switch (type) {
            case RSE::ARRAY_CUSTOM_RGBA8_UNORM:
            case RSE::ARRAY_CUSTOM_RGBA8_SNORM:
            case RSE::ARRAY_CUSTOM_RG_HALF:
            case RSE::ARRAY_CUSTOM_RGBA_HALF: {
                // Size 4
                const int s = type == RSE::ARRAY_CUSTOM_RGBA_HALF ? kCustomHalf4Size : kCustomPacked4Size;
                std::vector<std::uint8_t> arr;
                arr.resize(vertexLen * s);

                std::uint8_t *w = PointerOf(arr);

                for (int j = 0; j < vertexLen; j++) {
                    const std::uint8_t *v = &ar[j * attribElemSize + offsets[i]];
                    std::memcpy(&w[j * s], v, s);
                }

                ret[i] = std::move(arr);

            } break;
            case RSE::ARRAY_CUSTOM_R_FLOAT:
            case RSE::ARRAY_CUSTOM_RG_FLOAT:
            case RSE::ARRAY_CUSTOM_RGB_FLOAT:
            case RSE::ARRAY_CUSTOM_RGBA_FLOAT: {
                const std::uint32_t s = type - RSE::ARRAY_CUSTOM_R_FLOAT + 1;

                std::vector<float> arr;
                arr.resize(s * vertexLen);

                float *w = PointerOf(arr);

                for (int j = 0; j < vertexLen; j++) {
                    const std::uint8_t *v = &ar[j * attribElemSize + offsets[i]];
                    std::memcpy(&w[j * s], v, s * sizeof(float));
                }
                ret[i] = std::move(arr);

            } break;
            default: {
            }
            }

        } break;
        case RSE::ARRAY_WEIGHTS: {
            const std::uint32_t boneCount = BoneCount(format);

            std::vector<float> arr;
            arr.resize(vertexLen * boneCount);
            {
                float *w = PointerOf(arr);

                for (int j = 0; j < vertexLen; j++) {
                    const std::uint8_t *v = &sr[j * skinElemSize + offsets[i]];
                    for (std::uint32_t k = 0; k < boneCount; k++) {
                        w[j * boneCount + k] = float(read16(v, int(k)) / kUnorm16Double);
                    }
                }
            }

            ret[i] = std::move(arr);

        } break;
        case RSE::ARRAY_BONES: {
            const std::uint32_t boneCount = BoneCount(format);

            std::vector<std::int32_t> arr;
            arr.resize(vertexLen * boneCount);

            std::int32_t *w = PointerOf(arr);

            for (int j = 0; j < vertexLen; j++) {
                const std::uint8_t *v = &sr[j * skinElemSize + offsets[i]];
                for (std::uint32_t k = 0; k < boneCount; k++) {
                    w[j * boneCount + k] = read16(v, int(k));
                }
            }

            ret[i] = std::move(arr);

        } break;
        case RSE::ARRAY_INDEX: {
            /* determine whether using 16 or 32 bits indices */

            const std::uint8_t *ir = indexData.data();

            std::vector<std::int32_t> arr;
            arr.resize(indexLen);
            if (vertexLen <= kIndex16VertexLimit && vertexLen > 0) {
                std::int32_t *w = PointerOf(arr);

                for (int j = 0; j < indexLen; j++) {
                    w[j] = read16(ir, j);
                }
            } else {
                std::int32_t *w = PointerOf(arr);

                for (int j = 0; j < indexLen; j++) {
                    w[j] = std::int32_t(read32(&ir[j * sizeof(std::uint32_t)]));
                }
            }
            ret[i] = std::move(arr);
        } break;
        default: {
            RUNIC_ERR_FAIL_V(ret);
        }
        }
    }

    return ret;
}

SurfaceArrays MeshSurfaceGetArrays(RendererMeshStorage &storage, Core::Rid mesh, int surface) {
    const SurfaceData sd = storage.MeshGetSurface(mesh, surface);
    return MeshCreateArraysFromSurfaceData(sd);
}

SurfaceLods MeshSurfaceGetLods(RendererMeshStorage &storage, Core::Rid mesh, int surface) {
    const SurfaceData sd = storage.MeshGetSurface(mesh, surface);
    RUNIC_ERR_FAIL_COND_V(sd.vertexCount == 0, SurfaceLods());

    SurfaceLods ret;

    for (std::size_t i = 0; i < sd.lods.size(); i++) {
        std::vector<std::int32_t> lods;
        if (sd.vertexCount <= std::uint32_t(kIndex16VertexLimit)) {
            const std::uint32_t lc = std::uint32_t(sd.lods[i].indexData.size() / sizeof(std::uint16_t));
            lods.resize(lc);
            for (std::uint32_t j = 0; j < lc; j++) {
                std::uint16_t index;
                std::memcpy(&index, &sd.lods[i].indexData[j * sizeof(index)], sizeof(index));
                lods[j] = index;
            }
        } else {
            const std::uint32_t lc = std::uint32_t(sd.lods[i].indexData.size() / sizeof(std::uint32_t));
            lods.resize(lc);
            for (std::uint32_t j = 0; j < lc; j++) {
                std::uint32_t index;
                std::memcpy(&index, &sd.lods[i].indexData[j * sizeof(index)], sizeof(index));
                lods[j] = std::int32_t(index);
            }
        }

        ret[sd.lods[i].edgeLength] = std::move(lods);
    }

    return ret;
}

std::vector<SurfaceArrays> MeshSurfaceGetBlendShapeArrays(RendererMeshStorage &storage, Core::Rid mesh, int surface) {
    const SurfaceData sd = storage.MeshGetSurface(mesh, surface);
    RUNIC_ERR_FAIL_COND_V(sd.vertexCount == 0, std::vector<SurfaceArrays>());

    const std::vector<std::uint8_t> &blendShapeData = sd.blendShapeData;

    if (blendShapeData.size() > 0) {
        std::uint32_t bsOffsets[RSE::ARRAY_MAX];
        const std::uint32_t bsFormat = std::uint32_t(sd.format & RSE::ARRAY_FORMAT_BLEND_SHAPE_MASK);
        std::uint32_t vertexElemSize;
        std::uint32_t normalElemSize;
        std::uint32_t attribElemSize;
        std::uint32_t skinElemSize;

        MeshSurfaceMakeOffsetsFromFormat(bsFormat, int(sd.vertexCount), 0, bsOffsets, vertexElemSize, normalElemSize,
                                         attribElemSize, skinElemSize);

        const int divisor = int((vertexElemSize + normalElemSize) * sd.vertexCount);
        RUNIC_ERR_FAIL_COND_V((blendShapeData.size() % divisor) != 0, std::vector<SurfaceArrays>());

        const std::uint32_t blendShapeCount = std::uint32_t(blendShapeData.size() / divisor);

        RUNIC_ERR_FAIL_COND_V(blendShapeCount != std::uint32_t(storage.MeshGetBlendShapeCount(mesh)),
                              std::vector<SurfaceArrays>());

        std::vector<SurfaceArrays> blendShapeArray;
        blendShapeArray.resize(storage.MeshGetBlendShapeCount(mesh));
        for (std::uint32_t i = 0; i < blendShapeCount; i++) {
            const std::span<const std::uint8_t> bsData(blendShapeData.data() + i * divisor, divisor);
            blendShapeArray[i] =
                GetArrayFromSurface(bsFormat, bsData, {}, {}, int(sd.vertexCount), {}, 0, sd.aabb, sd.uvScale);
        }

        return blendShapeArray;
    } else {
        return std::vector<SurfaceArrays>();
    }
}

SurfaceArrays MeshCreateArraysFromSurfaceData(const SurfaceData &data) {
    RUNIC_ERR_FAIL_COND_V(data.vertexData.empty() && (data.format & RSE::ARRAY_FORMAT_VERTEX), SurfaceArrays());
    const int vertexLen = int(data.vertexCount);

    const int indexLen = int(data.indexCount);

    const std::uint64_t format = data.format;

    return GetArrayFromSurface(format, data.vertexData, data.attributeData, data.skinData, vertexLen, data.indexData,
                               indexLen, data.aabb, data.uvScale);
}

namespace {

std::vector<std::uint8_t> ConvertSurfaceVersion1ToSurfaceVersion2(std::uint64_t format,
                                                                  const std::vector<std::uint8_t> &vertexData,
                                                                  std::uint32_t vertexCount, std::uint32_t oldStride,
                                                                  std::uint32_t vertexSize, std::uint32_t normalSize,
                                                                  std::uint32_t positionStride,
                                                                  std::uint32_t normalTangentStride) {
    std::vector<std::uint8_t> newVertexData;
    newVertexData.resize(vertexData.size());
    std::uint8_t *dstVertexPtr = PointerOf(newVertexData);

    const std::uint8_t *srcVertexPtr = vertexData.data();

    const std::uint32_t positionSize = positionStride * vertexCount;

    for (std::uint32_t j = 0; j < RSE::ARRAY_COLOR; j++) {
        if (!(format & (1ULL << j))) {
            continue;
        }
        switch (j) {
        case RSE::ARRAY_VERTEX: {
            const std::uint32_t floats =
                (format & RSE::ARRAY_FLAG_USE_2D_VERTICES) ? std::uint32_t(kVertex2dFloats) : kVertex3dFloats;
            for (std::uint32_t i = 0; i < vertexCount; i++) {
                std::memcpy(&dstVertexPtr[i * positionStride], &srcVertexPtr[i * oldStride], sizeof(float) * floats);
            }
        } break;
        case RSE::ARRAY_NORMAL: {
            for (std::uint32_t i = 0; i < vertexCount; i++) {
                std::memcpy(&dstVertexPtr[i * normalTangentStride + positionSize],
                            &srcVertexPtr[i * oldStride + vertexSize], kOctahedralSize);
            }
        } break;
        case RSE::ARRAY_TANGENT: {
            for (std::uint32_t i = 0; i < vertexCount; i++) {
                std::memcpy(&dstVertexPtr[i * normalTangentStride + positionSize + normalSize],
                            &srcVertexPtr[i * oldStride + vertexSize + normalSize], kOctahedralSize);
            }
        } break;
        }
    }
    return newVertexData;
}

} // namespace

void FixSurfaceCompatibility(SurfaceData &surface, const std::string &path, SurfaceUpgrade &upgrade) {
    const std::uint64_t surfaceVersion =
        surface.format & (std::uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
    RUNIC_ERR_FAIL_COND_MSG(
        surfaceVersion > RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION,
        std::format("Cannot convert surface with version provided ({}) to current version ({})",
                    (surfaceVersion >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT) & RSE::ARRAY_FLAG_FORMAT_VERSION_MASK,
                    (std::uint64_t(RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION) >> RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT) &
                        RSE::ARRAY_FLAG_FORMAT_VERSION_MASK));

#if RUNIC_DEVELOPMENT_BUILD
    // Editor callback to ask user about re-saving all meshes.
    if (upgrade.surfaceUpgradeCallback && upgrade.warnOnSurfaceUpgrade) {
        upgrade.surfaceUpgradeCallback();
    }

    if (upgrade.warnOnSurfaceUpgrade) {
        if (!upgrade.warningShown) [[unlikely]] {
            upgrade.warningShown = true;
            RUNIC_WARN_PRINT("At least one surface uses an old surface format and needs to be upgraded. The upgrade "
                             "happens automatically at load time every time until the mesh is saved again or "
                             "re-imported. Once saved (or re-imported), this mesh will be incompatible with earlier "
                             "versions of Godot.");
        }

        if (!path.empty()) {
            RUNIC_WARN_PRINT("A surface of " + path + " uses an old surface format and needs to be upgraded.");
        }
    }
#else
    (void)path;
    (void)upgrade;
#endif

    if (surfaceVersion == RSE::ARRAY_FLAG_FORMAT_VERSION_1) {
        // The only difference for now is that Version 1 uses interleaved vertex positions while version 2 does not.
        // I.e. PNTPNTPNT -> PPPNTNTNT.

        if (surface.vertexData.size() > 0 && surface.vertexCount > 0) {
            int vertexSize = 0;
            int normalSize = 0;
            int tangentSize = 0;
            if (surface.format & RSE::ARRAY_FORMAT_VERTEX) {
                if (surface.format & RSE::ARRAY_FLAG_USE_2D_VERTICES) {
                    vertexSize = sizeof(float) * kVertex2dFloats;
                } else {
                    vertexSize = sizeof(float) * kVertex3dFloats;
                }
            }
            if (surface.format & RSE::ARRAY_FORMAT_NORMAL) {
                normalSize += kOctahedralSize;
            }
            if (surface.format & RSE::ARRAY_FORMAT_TANGENT) {
                tangentSize = kOctahedralSize;
            }
            const int stride = int(surface.vertexData.size() / surface.vertexCount);
            const int positionStride = vertexSize;
            const int normalTangentStride = normalSize + tangentSize;

            surface.vertexData =
                ConvertSurfaceVersion1ToSurfaceVersion2(surface.format, surface.vertexData, surface.vertexCount, stride,
                                                        vertexSize, normalSize, positionStride, normalTangentStride);

            if (surface.blendShapeData.size() > 0) {
                // The size of one blend shape.
                const int divisor = int((vertexSize + normalSize + tangentSize) * surface.vertexCount);
                RUNIC_ERR_FAIL_COND((surface.blendShapeData.size() % divisor) != 0);

                const std::uint32_t blendShapeCount = std::uint32_t(surface.blendShapeData.size() / divisor);

                std::vector<std::uint8_t> newBlendShapeData;
                for (std::uint32_t i = 0; i < blendShapeCount; i++) {
                    const std::vector<std::uint8_t> bsData(surface.blendShapeData.begin() + i * divisor,
                                                           surface.blendShapeData.begin() + (i + 1) * divisor);
                    const std::vector<std::uint8_t> blendShape = ConvertSurfaceVersion1ToSurfaceVersion2(
                        surface.format, bsData, surface.vertexCount, stride, vertexSize, normalSize, positionStride,
                        normalTangentStride);
                    newBlendShapeData.insert(newBlendShapeData.end(), blendShape.begin(), blendShape.end());
                }

                RUNIC_ERR_FAIL_COND(surface.blendShapeData.size() != newBlendShapeData.size());

                surface.blendShapeData = std::move(newBlendShapeData);
            }
        }
    }
    surface.format &= ~(std::uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
    surface.format |= RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION &
                      (std::uint64_t(RSE::ARRAY_FLAG_FORMAT_VERSION_MASK) << RSE::ARRAY_FLAG_FORMAT_VERSION_SHIFT);
}

} // namespace Runic::Renderer::Detail
