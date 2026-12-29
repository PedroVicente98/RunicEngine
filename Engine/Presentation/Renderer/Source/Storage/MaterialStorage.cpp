/**************************************************************************/
/*  material_storage.cpp                                                  */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/material_storage.cpp, servers/rendering/rendering_server.cpp; rewritten in Runic types.
#include "Storage/MaterialStorage.hpp"

#include "Device/ErrorChecks.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Storage/VariantConverters.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <iterator>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "material storage";

using SL = ShaderLanguage;
using Uniform = SL::ShaderNode::Uniform;

// std140: an array's elements are vec4-aligned (four 4-byte scalars, sixteen for a mat4), as are a mat2's and a
// mat3's columns; the components it leaves unused are zero.
constexpr int kStd140ArrayStride = 4;
constexpr int kStd140Mat4Stride = 16;
constexpr std::uint32_t kStd140ArrayAlignment = 16;
constexpr int kUnusedComponent = 0;
constexpr int kMat2Floats = 4;
constexpr int kMat2Std140Floats = 8;
constexpr int kMat3Floats = 9;
constexpr int kMat3Std140Floats = 12;
// A mat2 array's element the value does not give: the identity.
constexpr float kMat2Identity[kMat2Floats] = {1.0f, 0.0f, 0.0f, 1.0f};
// A bool in a buffer: GLSL's 32-bit true and false.
constexpr int kGlslTrue = 1;
constexpr int kGlslFalse = 0;
// A bvec's components as an int's flags (x, y, z, w).
constexpr std::uint32_t kBvecBit[] = {1, 2, 4, 8};

// _fill_std140_ubo_empty's sizes: each type's bytes (a mat2's and mat3's with their std140 padding).
constexpr std::size_t kScalarBytes = 4;
constexpr std::size_t kVec2Bytes = 8;
constexpr std::size_t kVec3Bytes = 12;
constexpr std::size_t kVec4Bytes = 16;
constexpr std::size_t kMat2Std140Bytes = 32;
constexpr std::size_t kMat3Std140Bytes = 48;
constexpr std::size_t kMat4Bytes = 64;
constexpr int kSingleItem = 1;
constexpr int kClearedByte = 0;

// The colors a source_color or color_conversion_disabled uniform without a value takes: black, with alpha as 1.0.
constexpr Color kOpaqueBlack{0.0f, 0.0f, 0.0f, 1.0f};

///////////////////////////////////////////////////////////////////////////
// UBI helper functions

void FillStd140VariantUboValue(SL::DataType type, int arraySize, const ShaderValue &value, std::uint8_t *data,
                               bool linearColor) {
    switch (type) {
    case SL::TYPE_BOOL: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            std::vector<std::int32_t> ba = value.ToPackedInt32Array();
            for (int i = 0; i < int(ba.size()); i++) {
                ba[i] = ba[i] ? kGlslTrue : kGlslFalse;
            }
            WriteArrayStd140<std::int32_t>(ba, gui, arraySize, kStd140ArrayStride);
        } else {
            const bool v = value.ToBool();
            gui[0] = v ? kGlslTrue : kGlslFalse;
        }
    } break;
    case SL::TYPE_BVEC2: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            std::vector<std::int32_t> ba = ConvertArrayStd140<Math::IVec2, std::int32_t>(value);
            for (int i = 0; i < int(ba.size()); i++) {
                ba[i] = ba[i] ? kGlslTrue : kGlslFalse;
            }
            WriteArrayStd140<Math::IVec2>(ba, gui, arraySize, kStd140ArrayStride);
        } else {
            const std::uint32_t v = value.ToInt<std::uint32_t>();
            gui[0] = v & kBvecBit[0] ? kGlslTrue : kGlslFalse;
            gui[1] = v & kBvecBit[1] ? kGlslTrue : kGlslFalse;
        }
    } break;
    case SL::TYPE_BVEC3: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            std::vector<std::int32_t> ba = ConvertArrayStd140<Math::IVec3, std::int32_t>(value);
            for (int i = 0; i < int(ba.size()); i++) {
                ba[i] = ba[i] ? kGlslTrue : kGlslFalse;
            }
            WriteArrayStd140<Math::IVec3>(ba, gui, arraySize, kStd140ArrayStride);
        } else {
            const std::uint32_t v = value.ToInt<std::uint32_t>();
            gui[0] = (v & kBvecBit[0]) ? kGlslTrue : kGlslFalse;
            gui[1] = (v & kBvecBit[1]) ? kGlslTrue : kGlslFalse;
            gui[2] = (v & kBvecBit[2]) ? kGlslTrue : kGlslFalse;
        }
    } break;
    case SL::TYPE_BVEC4: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            std::vector<std::int32_t> ba = ConvertArrayStd140<Math::IVec4, std::int32_t>(value);
            for (int i = 0; i < int(ba.size()); i++) {
                ba[i] = ba[i] ? kGlslTrue : kGlslFalse;
            }
            WriteArrayStd140<Math::IVec4>(ba, gui, arraySize, kStd140ArrayStride);
        } else {
            const std::uint32_t v = value.ToInt<std::uint32_t>();
            gui[0] = (v & kBvecBit[0]) ? kGlslTrue : kGlslFalse;
            gui[1] = (v & kBvecBit[1]) ? kGlslTrue : kGlslFalse;
            gui[2] = (v & kBvecBit[2]) ? kGlslTrue : kGlslFalse;
            gui[3] = (v & kBvecBit[3]) ? kGlslTrue : kGlslFalse;
        }
    } break;
    case SL::TYPE_INT: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = value.ToPackedInt32Array();
            WriteArrayStd140<std::int32_t>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const int v = value.ToInt<int>();
            gui[0] = v;
        }
    } break;
    case SL::TYPE_IVEC2: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = ConvertArrayStd140<Math::IVec2, std::int32_t>(value);
            WriteArrayStd140<Math::IVec2>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::IVec2 v = ConvertToVector<Math::IVec2>(value);
            gui[0] = v.x;
            gui[1] = v.y;
        }
    } break;
    case SL::TYPE_IVEC3: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = ConvertArrayStd140<Math::IVec3, std::int32_t>(value);
            WriteArrayStd140<Math::IVec3>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::IVec3 v = ConvertToVector<Math::IVec3>(value);
            gui[0] = v.x;
            gui[1] = v.y;
            gui[2] = v.z;
        }
    } break;
    case SL::TYPE_IVEC4: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = ConvertArrayStd140<Math::IVec4, std::int32_t>(value);
            WriteArrayStd140<Math::IVec4>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::IVec4 v = ConvertToVector<Math::IVec4>(value);
            gui[0] = v.x;
            gui[1] = v.y;
            gui[2] = v.z;
            gui[3] = v.w;
        }
    } break;
    case SL::TYPE_UINT: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = value.ToPackedInt32Array();
            WriteArrayStd140<std::uint32_t>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const int v = value.ToInt<int>();
            gui[0] = v;
        }
    } break;
    case SL::TYPE_UVEC2: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = ConvertArrayStd140<Math::IVec2, std::int32_t>(value);
            WriteArrayStd140<Math::IVec2>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::IVec2 v = ConvertToVector<Math::IVec2>(value);
            gui[0] = v.x;
            gui[1] = v.y;
        }
    } break;
    case SL::TYPE_UVEC3: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = ConvertArrayStd140<Math::IVec3, std::int32_t>(value);
            WriteArrayStd140<Math::IVec3>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::IVec3 v = ConvertToVector<Math::IVec3>(value);
            gui[0] = v.x;
            gui[1] = v.y;
            gui[2] = v.z;
        }
    } break;
    case SL::TYPE_UVEC4: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        if (arraySize > 0) {
            const std::vector<std::int32_t> iv = ConvertArrayStd140<Math::IVec4, std::int32_t>(value);
            WriteArrayStd140<Math::IVec4>(iv, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::IVec4 v = ConvertToVector<Math::IVec4>(value);
            gui[0] = v.x;
            gui[1] = v.y;
            gui[2] = v.z;
            gui[3] = v.w;
        }
    } break;
    case SL::TYPE_FLOAT: {
        float *gui = reinterpret_cast<float *>(data);
        if (arraySize > 0) {
            const std::vector<float> a = value.ToPackedFloat32Array();
            WriteArrayStd140<float>(a, gui, arraySize, kStd140ArrayStride);
        } else {
            const float v = value.ToFloat<float>();
            gui[0] = v;
        }
    } break;
    case SL::TYPE_VEC2: {
        float *gui = reinterpret_cast<float *>(data);
        if (arraySize > 0) {
            const std::vector<float> a = ConvertArrayStd140<Math::Vec2, float>(value);
            WriteArrayStd140<Math::Vec2>(a, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::Vec2 v = ConvertToVector<Math::Vec2>(value);
            gui[0] = v.x;
            gui[1] = v.y;
        }
    } break;
    case SL::TYPE_VEC3: {
        float *gui = reinterpret_cast<float *>(data);
        if (arraySize > 0) {
            const std::vector<float> a = ConvertArrayStd140<Math::Vec3, float>(value, linearColor);
            WriteArrayStd140<Math::Vec3>(a, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::Vec3 v = ConvertToVector<Math::Vec3>(value, linearColor);
            gui[0] = v.x;
            gui[1] = v.y;
            gui[2] = v.z;
        }
    } break;
    case SL::TYPE_VEC4: {
        float *gui = reinterpret_cast<float *>(data);
        if (arraySize > 0) {
            const std::vector<float> a = ConvertArrayStd140<Math::Vec4, float>(value, linearColor);
            WriteArrayStd140<Math::Vec4>(a, gui, arraySize, kStd140ArrayStride);
        } else {
            const Math::Vec4 v = ConvertToVector<Math::Vec4>(value, linearColor);
            gui[0] = v.x;
            gui[1] = v.y;
            gui[2] = v.z;
            gui[3] = v.w;
        }
    } break;
    case SL::TYPE_MAT2: {
        float *gui = reinterpret_cast<float *>(data);
        if (arraySize > 0) {
            const std::vector<float> a = value.ToPackedFloat32Array();
            const int s = int(a.size());

            for (int i = 0, j = 0; i < arraySize * kMat2Floats; i += kMat2Floats, j += kMat2Std140Floats) {
                if (i + 3 < s) {
                    gui[j] = a[i];
                    gui[j + 1] = a[i + 1];

                    gui[j + 4] = a[i + 2];
                    gui[j + 5] = a[i + 3];
                } else {
                    gui[j] = kMat2Identity[0];
                    gui[j + 1] = kMat2Identity[1];

                    gui[j + 4] = kMat2Identity[2];
                    gui[j + 5] = kMat2Identity[3];
                }
                gui[j + 2] = kUnusedComponent; // ignored
                gui[j + 3] = kUnusedComponent; // ignored
                gui[j + 6] = kUnusedComponent; // ignored
                gui[j + 7] = kUnusedComponent; // ignored
            }
        } else {
            const ShaderValue::Transform2D v = value.ToTransform2D();

            // in std140 members of mat2 are treated as vec4s
            gui[0] = v.columns[0][0];
            gui[1] = v.columns[0][1];
            gui[2] = kUnusedComponent; // ignored
            gui[3] = kUnusedComponent; // ignored

            gui[4] = v.columns[1][0];
            gui[5] = v.columns[1][1];
            gui[6] = kUnusedComponent; // ignored
            gui[7] = kUnusedComponent; // ignored
        }
    } break;
    case SL::TYPE_MAT3: {
        float *gui = reinterpret_cast<float *>(data);
        if (arraySize > 0) {
            const std::vector<float> a = ConvertArrayStd140<Math::Basis, float>(value);
            const Math::Basis defaultBasis;
            const int s = int(a.size());

            for (int i = 0, j = 0; i < arraySize * kMat3Floats; i += kMat3Floats, j += kMat3Std140Floats) {
                if (i + 8 < s) {
                    gui[j] = a[i];
                    gui[j + 1] = a[i + 1];
                    gui[j + 2] = a[i + 2];
                    gui[j + 3] = kUnusedComponent; // Ignored.

                    gui[j + 4] = a[i + 3];
                    gui[j + 5] = a[i + 4];
                    gui[j + 6] = a[i + 5];
                    gui[j + 7] = kUnusedComponent; // Ignored.

                    gui[j + 8] = a[i + 6];
                    gui[j + 9] = a[i + 7];
                    gui[j + 10] = a[i + 8];
                    gui[j + 11] = kUnusedComponent; // Ignored.
                } else {
                    ConvertItemStd140(defaultBasis, gui + j);
                }
            }
        } else {
            ConvertItemStd140<Math::Basis, float>(value.ToBasis(), gui);
        }
    } break;
    case SL::TYPE_MAT4: {
        float *gui = reinterpret_cast<float *>(data);
        if (arraySize > 0) {
            const std::vector<float> a = ConvertArrayStd140<Math::Mat4, float>(value);
            WriteArrayStd140<Math::Mat4>(a, gui, arraySize, kStd140Mat4Stride);
        } else {
            ConvertItemStd140<Math::Mat4, float>(value.ToProjection(), gui);
        }
    } break;
    default: {
    }
    }
}

void FillStd140UboValue(SL::DataType type, const std::vector<SL::Scalar> &value, std::uint8_t *data,
                        bool useLinearColor) {
    switch (type) {
    case SL::TYPE_BOOL: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        gui[0] = value[0].boolean ? kGlslTrue : kGlslFalse;
    } break;
    case SL::TYPE_BVEC2: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        gui[0] = value[0].boolean ? kGlslTrue : kGlslFalse;
        gui[1] = value[1].boolean ? kGlslTrue : kGlslFalse;

    } break;
    case SL::TYPE_BVEC3: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        gui[0] = value[0].boolean ? kGlslTrue : kGlslFalse;
        gui[1] = value[1].boolean ? kGlslTrue : kGlslFalse;
        gui[2] = value[2].boolean ? kGlslTrue : kGlslFalse;

    } break;
    case SL::TYPE_BVEC4: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        gui[0] = value[0].boolean ? kGlslTrue : kGlslFalse;
        gui[1] = value[1].boolean ? kGlslTrue : kGlslFalse;
        gui[2] = value[2].boolean ? kGlslTrue : kGlslFalse;
        gui[3] = value[3].boolean ? kGlslTrue : kGlslFalse;

    } break;
    case SL::TYPE_INT: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);
        gui[0] = value[0].sint;

    } break;
    case SL::TYPE_IVEC2: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);

        for (int i = 0; i < 2; i++) {
            gui[i] = value[i].sint;
        }

    } break;
    case SL::TYPE_IVEC3: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);

        for (int i = 0; i < 3; i++) {
            gui[i] = value[i].sint;
        }

    } break;
    case SL::TYPE_IVEC4: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);

        for (int i = 0; i < 4; i++) {
            gui[i] = value[i].sint;
        }

    } break;
    case SL::TYPE_UINT: {
        std::uint32_t *gui = reinterpret_cast<std::uint32_t *>(data);
        gui[0] = value[0].uint;

    } break;
    case SL::TYPE_UVEC2: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);

        for (int i = 0; i < 2; i++) {
            gui[i] = std::int32_t(value[i].uint);
        }
    } break;
    case SL::TYPE_UVEC3: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);

        for (int i = 0; i < 3; i++) {
            gui[i] = std::int32_t(value[i].uint);
        }

    } break;
    case SL::TYPE_UVEC4: {
        std::int32_t *gui = reinterpret_cast<std::int32_t *>(data);

        for (int i = 0; i < 4; i++) {
            gui[i] = std::int32_t(value[i].uint);
        }
    } break;
    case SL::TYPE_FLOAT: {
        float *gui = reinterpret_cast<float *>(data);
        gui[0] = value[0].real;

    } break;
    case SL::TYPE_VEC2: {
        float *gui = reinterpret_cast<float *>(data);

        for (int i = 0; i < 2; i++) {
            gui[i] = value[i].real;
        }

    } break;
    case SL::TYPE_VEC3: {
        Color c = Color(value[0].real, value[1].real, value[2].real);
        if (useLinearColor) {
            c = c.SrgbToLinear();
        }

        float *gui = reinterpret_cast<float *>(data);

        for (int i = 0; i < 3; i++) {
            gui[i] = c[i];
        }

    } break;
    case SL::TYPE_VEC4: {
        Color c = Color(value[0].real, value[1].real, value[2].real, value[3].real);
        if (useLinearColor) {
            c = c.SrgbToLinear();
        }

        float *gui = reinterpret_cast<float *>(data);

        for (int i = 0; i < 4; i++) {
            gui[i] = c[i];
        }
    } break;
    case SL::TYPE_MAT2: {
        float *gui = reinterpret_cast<float *>(data);

        // in std140 members of mat2 are treated as vec4s
        gui[0] = value[0].real;
        gui[1] = value[1].real;
        gui[2] = kUnusedComponent;
        gui[3] = kUnusedComponent;
        gui[4] = value[2].real;
        gui[5] = value[3].real;
        gui[6] = kUnusedComponent;
        gui[7] = kUnusedComponent;
    } break;
    case SL::TYPE_MAT3: {
        float *gui = reinterpret_cast<float *>(data);

        gui[0] = value[0].real;
        gui[1] = value[1].real;
        gui[2] = value[2].real;
        gui[3] = kUnusedComponent;
        gui[4] = value[3].real;
        gui[5] = value[4].real;
        gui[6] = value[5].real;
        gui[7] = kUnusedComponent;
        gui[8] = value[6].real;
        gui[9] = value[7].real;
        gui[10] = value[8].real;
        gui[11] = kUnusedComponent;
    } break;
    case SL::TYPE_MAT4: {
        float *gui = reinterpret_cast<float *>(data);

        for (int i = 0; i < 16; i++) {
            gui[i] = value[i].real;
        }
    } break;
    default: {
    }
    }
}

void FillStd140UboEmpty(SL::DataType type, int arraySize, std::uint8_t *data) {
    if (arraySize <= 0) {
        arraySize = kSingleItem;
    }

    switch (type) {
    case SL::TYPE_BOOL:
    case SL::TYPE_INT:
    case SL::TYPE_UINT:
    case SL::TYPE_FLOAT: {
        std::memset(data, kClearedByte, kScalarBytes * arraySize);
    } break;
    case SL::TYPE_BVEC2:
    case SL::TYPE_IVEC2:
    case SL::TYPE_UVEC2:
    case SL::TYPE_VEC2: {
        std::memset(data, kClearedByte, kVec2Bytes * arraySize);
    } break;
    case SL::TYPE_BVEC3:
    case SL::TYPE_IVEC3:
    case SL::TYPE_UVEC3:
    case SL::TYPE_VEC3: {
        std::memset(data, kClearedByte, kVec3Bytes * arraySize);
    } break;
    case SL::TYPE_BVEC4:
    case SL::TYPE_IVEC4:
    case SL::TYPE_UVEC4:
    case SL::TYPE_VEC4: {
        std::memset(data, kClearedByte, kVec4Bytes * arraySize);
    } break;
    case SL::TYPE_MAT2: {
        std::memset(data, kClearedByte, kMat2Std140Bytes * arraySize);
    } break;
    case SL::TYPE_MAT3: {
        std::memset(data, kClearedByte, kMat3Std140Bytes * arraySize);
    } break;
    case SL::TYPE_MAT4: {
        std::memset(data, kClearedByte, kMat4Bytes * arraySize);
    } break;

    default: {
    }
    }
}

// The material uniform set's bindings (update_parameters_uniform_set): the uniform buffer, then the textures.
constexpr std::uint32_t kMaterialUniformBufferBinding = 0;
constexpr std::uint32_t kMaterialFirstTextureBinding = 1;
constexpr std::uint32_t kSingleTexture = 1;

// The global buffer's slots a global shader parameter takes (16 bytes each): a color its sRGB and its linear value, a
// mat2 its two columns, a mat3 and a 2D transform three, a mat4 and a 3D transform four, anything else one.
constexpr std::int32_t kVectorElements = 1;
constexpr std::int32_t kColorOrMat2Elements = 2;
constexpr std::int32_t kMat3Elements = 3;
constexpr std::int32_t kMat4Elements = 4;
constexpr std::int32_t kNoBufferIndex = -1;
constexpr std::uint32_t kGlobalValueBytes = 16;
// _update_global_shader_uniforms uploads the whole buffer when a quarter of its regions or more are dirty.
constexpr std::uint32_t kWholeBufferRegionRatio = 4;
// A bool of the global buffer: its slot's float.
constexpr float kGlobalTrue = 1.0f;
constexpr float kGlobalFalse = 0.0f;

// The copy shaders' quad: two triangles of four corners.
constexpr std::uint16_t kQuadIndices[] = {0, 1, 2, 0, 2, 3};
constexpr std::uint32_t kQuadIndexCount = std::size(kQuadIndices);
constexpr std::uint32_t kFirstIndex = 0;

// A sampler without mipmaps reads its first level only.
constexpr float kNoMipmapLod = 0.0f;

// The texture blit's material: its uniform set's layout is read from its first variant's shader.
constexpr int kTexBlitFirstVariant = 0;

constexpr bool kUseLinearColor = true;
// A user's color that asks no conversion (hint_color_conversion_disabled), and a matrix's default: sent as given.
constexpr bool kNoColorConversion = false;
constexpr bool kNot3dMaterial = false;
// Not an array: the variant fill's array size for a single value.
constexpr int kNotArray = 0;

// What a material's queued update refreshes: its uniform buffer, its textures (Godot's p_uniform and p_texture).
constexpr bool kUniformsDirty = true;
constexpr bool kUniformsClean = false;
constexpr bool kTexturesDirty = true;
constexpr bool kTexturesClean = false;

// A material without a shader: its shader id.
constexpr std::uint32_t kNoShaderId = 0;

// An instance uniform's flags (PROPERTY_HINT_FLAGS) and the bvec they make.
constexpr int kBvec2Flags = 1;
constexpr int kBvec3Flags = 2;
constexpr int kBvec4Flags = 3;

} // namespace

///////////////////////////////////////////////////////////////////////////
// MaterialStorage::ShaderData

void MaterialStorage::ShaderData::SetPathHint(const std::string &hint) { path = hint; }

void MaterialStorage::ShaderData::SetDefaultTextureParameter(const std::string &name, Core::Rid texture, int index) {
    if (!texture.IsValid()) {
        if (defaultTextureParams.contains(name) && defaultTextureParams[name].contains(index)) {
            defaultTextureParams[name].erase(index);

            if (defaultTextureParams[name].empty()) {
                defaultTextureParams.erase(name);
            }
        }
    } else {
        if (!defaultTextureParams.contains(name)) {
            defaultTextureParams[name] = std::unordered_map<int, Core::Rid>();
        }
        defaultTextureParams[name][index] = texture;
    }
}

ShaderValue MaterialStorage::ShaderData::GetDefaultParameter(const std::string &parameter) const {
    if (uniforms.contains(parameter)) {
        const ShaderLanguage::ShaderNode::Uniform uniform = uniforms.at(parameter);
        const std::vector<ShaderLanguage::Scalar> defaultValue = uniform.defaultValue;
        if (defaultValue.empty()) {
            return ShaderLanguage::GetDefaultDatatypeValue(uniform.type, uniform.arraySize, uniform.hint);
        }
        return ShaderLanguage::ConstantValueToVariant(defaultValue, uniform.type, uniform.arraySize, uniform.hint);
    }
    return ShaderValue();
}

void MaterialStorage::ShaderData::GetShaderUniformList(std::vector<PropertyInfo> *paramList) const {
    std::vector<std::pair<std::string, int>> filteredUniforms;

    for (const auto &[name, uniform] : uniforms) {
        if (uniform.scope != ShaderLanguage::ShaderNode::Uniform::SCOPE_LOCAL) {
            continue;
        }
        filteredUniforms.push_back(std::pair<std::string, int>(name, uniform.propOrder));
    }
    const int uniformCount = int(filteredUniforms.size());
    std::sort(filteredUniforms.begin(), filteredUniforms.end(), ShaderLanguage::UniformOrderComparator());

    std::string lastGroup;
    for (int i = 0; i < uniformCount; i++) {
        const std::string &uniformName = filteredUniforms[i].first;
        const ShaderLanguage::ShaderNode::Uniform &uniform = uniforms.at(uniformName);

        const std::string group = uniform.group;
        if (group != lastGroup) {
            PropertyInfo pi;
            pi.usage = PROPERTY_USAGE_GROUP;
            pi.name = group;
            paramList->push_back(pi);

            lastGroup = group;
        }

        PropertyInfo pi = ShaderLanguage::UniformToPropertyInfo(uniform);
        pi.name = uniformName;
        paramList->push_back(pi);
    }
}

void MaterialStorage::ShaderData::GetInstanceParamList(
    std::vector<RendererMaterialStorage::InstanceShaderParam> *paramList) const {
    for (const auto &[name, uniform] : uniforms) {
        if (uniform.scope != ShaderLanguage::ShaderNode::Uniform::SCOPE_INSTANCE) {
            continue;
        }

        RendererMaterialStorage::InstanceShaderParam p;
        p.info = ShaderLanguage::UniformToPropertyInfo(uniform);
        p.info.name = name; // supply name
        p.index = uniform.instanceIndex;
        p.defaultValue =
            ShaderLanguage::ConstantValueToVariant(uniform.defaultValue, uniform.type, uniform.arraySize, uniform.hint);
        paramList->push_back(p);
    }
}

bool MaterialStorage::ShaderData::IsParameterTexture(const std::string &param) const {
    if (!uniforms.contains(param)) {
        return false;
    }

    return uniforms.at(param).IsTexture();
}

PipelineColorBlendState::Attachment MaterialStorage::ShaderData::BlendModeToBlendAttachment(BlendMode mode) {
    PipelineColorBlendState::Attachment attachment;

    switch (mode) {
    case BLEND_MODE_MIX: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::SrcAlpha;
        attachment.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
    } break;
    case BLEND_MODE_ADD: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::SrcAlpha;
        attachment.dstColorBlendFactor = BlendFactor::One;
        attachment.srcAlphaBlendFactor = BlendFactor::SrcAlpha;
        attachment.dstAlphaBlendFactor = BlendFactor::One;
    } break;
    case BLEND_MODE_SUB: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::ReverseSubtract;
        attachment.colorBlendOp = BlendOp::ReverseSubtract;
        attachment.srcColorBlendFactor = BlendFactor::SrcAlpha;
        attachment.dstColorBlendFactor = BlendFactor::One;
        attachment.srcAlphaBlendFactor = BlendFactor::SrcAlpha;
        attachment.dstAlphaBlendFactor = BlendFactor::One;
    } break;
    case BLEND_MODE_MUL: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::DstColor;
        attachment.dstColorBlendFactor = BlendFactor::Zero;
        attachment.srcAlphaBlendFactor = BlendFactor::DstAlpha;
        attachment.dstAlphaBlendFactor = BlendFactor::Zero;
    } break;
    case BLEND_MODE_ALPHA_TO_COVERAGE: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::SrcAlpha;
        attachment.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::Zero;
    } break;
    case BLEND_MODE_PREMULTIPLIED_ALPHA: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::One;
        attachment.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
    } break;
    case BLEND_MODE_DISABLED:
    default: {
        // Use default attachment values.
    } break;
    }

    return attachment;
}

bool MaterialStorage::ShaderData::BlendModeUsesBlendAlpha(BlendMode mode) {
    switch (mode) {
    case BLEND_MODE_MIX:
        return false;
    case BLEND_MODE_ADD:
        return true;
    case BLEND_MODE_SUB:
        return true;
    case BLEND_MODE_MUL:
        return true;
    case BLEND_MODE_ALPHA_TO_COVERAGE:
        return false;
    case BLEND_MODE_PREMULTIPLIED_ALPHA:
        return true;
    case BLEND_MODE_DISABLED:
    default:
        return false;
    }
}

///////////////////////////////////////////////////////////////////////////
// MaterialStorage::MaterialData

void MaterialStorage::MaterialData::UpdateUniformBuffer(const Uniforms &uniforms, const std::uint32_t *uniformOffsets,
                                                        const Parameters &parameters, std::uint8_t *buffer,
                                                        std::uint32_t bufferSize, bool useLinearColor) {
    MaterialStorage *materialStorage = storage;
    bool usesGlobalBuffer = false;

    for (const auto &[name, uniform] : uniforms) {
        if (uniform.IsTexture()) {
            continue; // texture, does not go here
        }

        if (uniform.scope == Uniform::SCOPE_INSTANCE) {
            continue; // instance uniforms don't appear in the buffer
        }

        if (uniform.hint == Uniform::HINT_SCREEN_TEXTURE || uniform.hint == Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE ||
            uniform.hint == Uniform::HINT_DEPTH_TEXTURE) {
            continue;
        }

        if (uniform.scope == Uniform::SCOPE_GLOBAL) {
            // this is a global variable, get the index to it
            const auto gv = materialStorage->m_GlobalShaderUniforms.variables.find(name);
            std::uint32_t index = 0;
            if (gv != materialStorage->m_GlobalShaderUniforms.variables.end()) {
                index = std::uint32_t(gv->second.bufferIndex);
            } else {
                RUNIC_WARN_PRINT(std::format("Shader uses global parameter '{}', but it was removed at some point. "
                                             "Material will not display correctly.",
                                             name));
            }

            const std::uint32_t offset = uniformOffsets[uniform.order];
            std::uint32_t *intptr = reinterpret_cast<std::uint32_t *>(&buffer[offset]);
            *intptr = index;
            usesGlobalBuffer = true;
            continue;
        }

        // regular uniform
        const std::uint32_t offset = uniformOffsets[uniform.order];
        // Godot's DEBUG_ENABLED check, in every build (D27).
        std::uint32_t size = 0U;
        // The following code enforces a 16-byte alignment of uniform arrays.
        if (uniform.arraySize > 0) {
            size = ShaderLanguage::GetDatatypeSize(uniform.type) * std::uint32_t(uniform.arraySize);
            const std::uint32_t m = (kStd140ArrayAlignment * std::uint32_t(uniform.arraySize));
            if ((size % m) != 0U) {
                size += m - (size % m);
            }
        } else {
            size = ShaderLanguage::GetDatatypeSize(uniform.type);
        }
        RUNIC_ERR_CONTINUE(offset + size > bufferSize);

        std::uint8_t *data = &buffer[offset];
        const auto v = parameters.find(name);

        if (v != parameters.end()) {
            // user provided
            if (uniform.hint == Uniform::HINT_COLOR_CONVERSION_DISABLED) {
                FillStd140VariantUboValue(uniform.type, uniform.arraySize, v->second, data, kNoColorConversion);
            } else {
                FillStd140VariantUboValue(uniform.type, uniform.arraySize, v->second, data, useLinearColor);
            }

        } else if (uniform.defaultValue.size()) {
            // default value
            FillStd140UboValue(uniform.type, uniform.defaultValue, data,
                               uniform.hint == Uniform::HINT_SOURCE_COLOR && useLinearColor);
            // value=E.value.default_value;
        } else {
            // zero because it was not provided
            if ((uniform.type == SL::TYPE_VEC3 || uniform.type == SL::TYPE_VEC4) &&
                uniform.hint == Uniform::HINT_SOURCE_COLOR) {
                // colors must be set as black, with alpha as 1.0
                FillStd140VariantUboValue(uniform.type, uniform.arraySize, kOpaqueBlack, data, useLinearColor);
            } else if ((uniform.type == SL::TYPE_VEC3 || uniform.type == SL::TYPE_VEC4) &&
                       uniform.hint == Uniform::HINT_COLOR_CONVERSION_DISABLED) {
                FillStd140VariantUboValue(uniform.type, uniform.arraySize, kOpaqueBlack, data, kNoColorConversion);
            } else if (uniform.type == SL::TYPE_MAT2) {
                // mat uniforms are identity matrix by default.
                FillStd140VariantUboValue(uniform.type, uniform.arraySize, ShaderValue::Transform2D(), data,
                                          kNoColorConversion);
            } else if (uniform.type == SL::TYPE_MAT3) {
                FillStd140VariantUboValue(uniform.type, uniform.arraySize, Math::Basis(), data, kNoColorConversion);
            } else if (uniform.type == SL::TYPE_MAT4) {
                FillStd140VariantUboValue(uniform.type, uniform.arraySize, Math::IdentityMat4(), data,
                                          kNoColorConversion);
            } else {
                // else just zero it out
                FillStd140UboEmpty(uniform.type, uniform.arraySize, data);
            }
        }
    }

    if (usesGlobalBuffer != globalBufferE.has_value()) {
        std::list<Core::Rid> &materialsUsingBuffer = materialStorage->m_GlobalShaderUniforms.materialsUsingBuffer;
        if (usesGlobalBuffer) {
            globalBufferE = materialsUsingBuffer.insert(materialsUsingBuffer.end(), self);
        } else {
            materialsUsingBuffer.erase(*globalBufferE);
            globalBufferE.reset();
        }
    }
}

MaterialStorage::MaterialData::~MaterialData() {
    MaterialStorage *materialStorage = storage;

    if (globalBufferE) {
        // unregister global buffers
        materialStorage->m_GlobalShaderUniforms.materialsUsingBuffer.erase(*globalBufferE);
    }

    if (globalTextureE) {
        // unregister global textures

        for (const auto &[name, pass] : usedGlobalTextures) {
            const auto v = materialStorage->m_GlobalShaderUniforms.variables.find(name);
            if (v != materialStorage->m_GlobalShaderUniforms.variables.end()) {
                v->second.textureMaterials.erase(self);
            }
        }
        // unregister material from those using global textures
        materialStorage->m_GlobalShaderUniforms.materialsUsingTexture.erase(*globalTextureE);
    }

    // Godot's texture streaming module (MODULE_TEXTURE_STREAMING_ENABLED) is told here that the material's feedback
    // reads no texture any more: the module comes with checkpoint 6, and materialFeedbackRid stays unset until then.

    for (int i = 0; i < kUniformBufferCount; i++) {
        if (uniformBuffer[i].IsValid()) {
            materialStorage->m_Device.FreeRid(uniformBuffer[i]);
        }
    }
}

void MaterialStorage::MaterialData::UpdateTextures(
    const Parameters &parameters, const DefaultTextureParams &defaultTextures,
    const std::vector<ShaderCompiler::GeneratedCode::Texture> &textureUniforms, Core::Rid *textures,
    bool useLinearColor, [[maybe_unused]] bool is3dMaterial) {
    MaterialStorage *materialStorage = storage;

#if RUNIC_DEVELOPMENT_BUILD
    TextureStorage::Texture *roughnessDetectTexture = nullptr;
    RSE::TextureDetectRoughnessChannel roughnessChannel = RSE::TEXTURE_DETECT_ROUGHNESS_R;
    TextureStorage::Texture *normalDetectTexture = nullptr;
#endif

    bool usesGlobalTextures = false;
    globalTexturesPass++;

    std::vector<Core::Rid> materialFeedbackTextures;
    for (int i = 0, k = 0; i < int(textureUniforms.size()); i++) {
        const std::string &uniformName = textureUniforms[i].name;
        const int uniformArraySize = textureUniforms[i].arraySize;

        std::vector<Core::Rid> textureList;

        if (textureUniforms[i].hint == Uniform::HINT_SCREEN_TEXTURE ||
            textureUniforms[i].hint == Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE ||
            textureUniforms[i].hint == Uniform::HINT_DEPTH_TEXTURE) {
            continue;
        }

        if (textureUniforms[i].global) {
            usesGlobalTextures = true;

            const auto v = materialStorage->m_GlobalShaderUniforms.variables.find(uniformName);
            if (v != materialStorage->m_GlobalShaderUniforms.variables.end()) {
                if (v->second.bufferIndex >= 0) {
                    RUNIC_WARN_PRINT(std::format("Shader uses global parameter texture '{}', but it changed type and "
                                                 "is no longer a texture!.",
                                                 uniformName));

                } else {
                    auto e = usedGlobalTextures.find(uniformName);
                    if (e == usedGlobalTextures.end()) {
                        e = usedGlobalTextures.insert({uniformName, globalTexturesPass}).first;
                        v->second.textureMaterials.insert(self);
                    } else {
                        e->second = globalTexturesPass;
                    }

                    const Core::Rid overrideRid = v->second.override.ToRid();
                    if (overrideRid.IsValid()) {
                        textureList.push_back(overrideRid);
                    } else {
                        const Core::Rid valueRid = v->second.value.ToRid();
                        if (valueRid.IsValid()) {
                            textureList.push_back(valueRid);
                        }
                    }
                }

            } else {
                RUNIC_WARN_PRINT(std::format("Shader uses global parameter texture '{}', but it was removed at some "
                                             "point. Material will not display correctly.",
                                             uniformName));
            }
        } else {
            const auto v = parameters.find(uniformName);
            if (v != parameters.end()) {
                if (v->second.IsArray()) {
                    const ShaderValue::Array array = v->second.ToArray();
                    if (uniformArraySize > 0) {
                        const int size = std::min(uniformArraySize, int(array.size()));
                        for (int j = 0; j < size; j++) {
                            textureList.push_back(array[j].ToRid());
                        }
                    } else {
                        if (array.size() > 0) {
                            textureList.push_back(array[0].ToRid());
                        }
                    }
                } else {
                    textureList.push_back(v->second.ToRid());
                }
            }

            if (uniformArraySize > 0) {
                if (int(textureList.size()) < uniformArraySize) {
                    const auto w = defaultTextures.find(uniformName);
                    for (int j = int(textureList.size()); j < uniformArraySize; j++) {
                        if (w != defaultTextures.end() && w->second.contains(j)) {
                            textureList.push_back(w->second.at(j));
                        } else {
                            textureList.push_back(Core::Rid());
                        }
                    }
                }
            } else if (textureList.empty()) {
                const auto w = defaultTextures.find(uniformName);
                if (w != defaultTextures.end() && w->second.contains(0)) {
                    textureList.push_back(w->second.at(0));
                }
            }
        }

        if (textureList.empty()) {
            // check default usage
            const Core::Rid rdTexture = GetDefaultTextureId(textureUniforms[i].type, textureUniforms[i].hint);

#if RUNIC_DEVELOPMENT_BUILD
            if (roughnessDetectTexture && normalDetectTexture && !normalDetectTexture->path.empty()) {
                roughnessDetectTexture->detectRoughnessCallback(roughnessDetectTexture->detectRoughnessCallbackUd,
                                                                normalDetectTexture->path, roughnessChannel);
            }
#endif
            if (uniformArraySize > 0) {
                for (int j = 0; j < uniformArraySize; j++) {
                    textures[k++] = rdTexture;
                }
            } else {
                textures[k++] = rdTexture;
            }
        } else {
            const bool srgb = useLinearColor && textureUniforms[i].useColor;
            Core::Rid rdDefault;

            for (int j = 0; j < int(textureList.size()); j++) {
                TextureStorage::Texture *tex = materialStorage->m_TextureStorage.GetTexture(textureList[j]);
                Core::Rid rdTexture;

                if (tex) {
                    rdTexture = (srgb && tex->rdTextureSrgb.IsValid()) ? tex->rdTextureSrgb : tex->rdTexture;

                    if (tex->streamingState.IsValid()) {
                        materialFeedbackTextures.push_back(tex->streamingState);
                    }
#if RUNIC_DEVELOPMENT_BUILD
                    if (tex->detect3dCallback && is3dMaterial) {
                        tex->detect3dCallback(tex->detect3dCallbackUd);
                    }
                    if (tex->detectNormalCallback && (textureUniforms[i].hint == Uniform::HINT_NORMAL ||
                                                      textureUniforms[i].hint == Uniform::HINT_ROUGHNESS_NORMAL)) {
                        if (textureUniforms[i].hint == Uniform::HINT_ROUGHNESS_NORMAL) {
                            normalDetectTexture = tex;
                        }
                        tex->detectNormalCallback(tex->detectNormalCallbackUd);
                    }
                    // Godot's condition holds for every hint (P51), so any texture with the callback is taken.
                    if (tex->detectRoughnessCallback && (textureUniforms[i].hint >= Uniform::HINT_ROUGHNESS_R ||
                                                         textureUniforms[i].hint <= Uniform::HINT_ROUGHNESS_GRAY)) {
                        // find the normal texture
                        roughnessDetectTexture = tex;
                        roughnessChannel =
                            RSE::TextureDetectRoughnessChannel(textureUniforms[i].hint - Uniform::HINT_ROUGHNESS_R);
                    }
#endif // RUNIC_DEVELOPMENT_BUILD
                    if (tex->renderTarget) {
                        tex->renderTarget->wasUsed = true;
                        renderTargetCache.push_back(tex->renderTarget);
                    }
                }
                if (rdTexture.IsNull()) {
                    if (rdDefault.IsNull()) {
                        rdDefault = GetDefaultTextureId(textureUniforms[i].type, textureUniforms[i].hint);
                    }
                    rdTexture = rdDefault;
                }

#if RUNIC_DEVELOPMENT_BUILD
                if (roughnessDetectTexture && normalDetectTexture && !normalDetectTexture->path.empty()) {
                    roughnessDetectTexture->detectRoughnessCallback(roughnessDetectTexture->detectRoughnessCallbackUd,
                                                                    normalDetectTexture->path, roughnessChannel);
                }
#endif
                textures[k++] = rdTexture;
            }
        }
    }

    // Godot's texture streaming module (MODULE_TEXTURE_STREAMING_ENABLED) is given here the streaming states of the
    // textures the material reads (materialFeedbackTextures), and names the material's feedback (materialFeedbackRid):
    // the module comes with checkpoint 6.
    static_cast<void>(materialFeedbackTextures);

    {
        // for textures no longer used, unregister them
        std::list<std::string> toDelete;
        for (auto &[name, pass] : usedGlobalTextures) {
            if (pass != globalTexturesPass) {
                toDelete.push_back(name);

                const auto v = materialStorage->m_GlobalShaderUniforms.variables.find(name);
                if (v != materialStorage->m_GlobalShaderUniforms.variables.end()) {
                    v->second.textureMaterials.erase(self);
                }
            }
        }

        while (!toDelete.empty()) {
            usedGlobalTextures.erase(toDelete.front());
            toDelete.pop_front();
        }
        // handle registering/unregistering global textures
        if (usesGlobalTextures != globalTextureE.has_value()) {
            std::list<Core::Rid> &materialsUsingTexture = materialStorage->m_GlobalShaderUniforms.materialsUsingTexture;
            if (usesGlobalTextures) {
                globalTextureE = materialsUsingTexture.insert(materialsUsingTexture.end(), self);
            } else {
                materialsUsingTexture.erase(*globalTextureE);
                globalTextureE.reset();
            }
        }
    }
}

Core::Rid MaterialStorage::MaterialData::GetDefaultTextureId(ShaderLanguage::DataType type,
                                                             ShaderLanguage::ShaderNode::Uniform::Hint hint) {
    TextureStorage *textureStorage = &storage->m_TextureStorage;
    Core::Rid rdTexture;
    switch (type) {
    case SL::TYPE_ISAMPLER2D:
    case SL::TYPE_USAMPLER2D:
    case SL::TYPE_SAMPLEREXT:
    case SL::TYPE_SAMPLER2D: {
        switch (hint) {
        case Uniform::HINT_DEFAULT_BLACK: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
        } break;
        case Uniform::HINT_DEFAULT_TRANSPARENT: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_TRANSPARENT);
        } break;
        case Uniform::HINT_ANISOTROPY: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_ANISO);
        } break;
        case Uniform::HINT_NORMAL: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
        } break;
        case Uniform::HINT_ROUGHNESS_NORMAL: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
        } break;
        default: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
        } break;
        }
    } break;

    case SL::TYPE_SAMPLERCUBE: {
        switch (hint) {
        case Uniform::HINT_DEFAULT_BLACK: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_BLACK);
        } break;
        case Uniform::HINT_DEFAULT_TRANSPARENT: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_TRANSPARENT);
        } break;
        default: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_WHITE);
        } break;
        }
    } break;
    case SL::TYPE_SAMPLERCUBEARRAY: {
        switch (hint) {
        case Uniform::HINT_DEFAULT_WHITE: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_WHITE);
        } break;
        case Uniform::HINT_DEFAULT_TRANSPARENT: {
            rdTexture =
                textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_TRANSPARENT);
        } break;
        default: { // previously this only had the black texture available. Keeping black as the default to minimize
                   // breaking anything.
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_BLACK);
        } break;
        }
    } break;

    case SL::TYPE_ISAMPLER3D:
    case SL::TYPE_USAMPLER3D:
    case SL::TYPE_SAMPLER3D: {
        switch (hint) {
        case Uniform::HINT_DEFAULT_BLACK: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_BLACK);
        } break;
        case Uniform::HINT_DEFAULT_TRANSPARENT: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_TRANSPARENT);
        } break;
        default: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
        } break;
        }
    } break;

    case SL::TYPE_ISAMPLER2DARRAY:
    case SL::TYPE_USAMPLER2DARRAY:
    case SL::TYPE_SAMPLER2DARRAY: {
        switch (hint) {
        case Uniform::HINT_DEFAULT_BLACK: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK);
        } break;
        case Uniform::HINT_DEFAULT_TRANSPARENT: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_TRANSPARENT);
        } break;
        default: {
            rdTexture = textureStorage->TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
        } break;
        }
    } break;

    default: {
    }
    }

    return rdTexture;
}

void MaterialStorage::MaterialData::FreeParametersUniformSet(UniformSetId uniformSetToFree) {
    RenderingDevice &device = storage->m_Device;
    if (uniformSetToFree.IsValid() && device.UniformSetIsValid(uniformSetToFree)) {
        device.UniformSetSetInvalidationCallback(uniformSetToFree, nullptr, nullptr);
        device.FreeRid(uniformSetToFree);
    }
}

bool MaterialStorage::MaterialData::UpdateParametersUniformSet(
    const Parameters &parameters, bool uniformDirty, bool texturesDirty, const Uniforms &uniforms,
    const std::uint32_t *uniformOffsets, const std::vector<ShaderCompiler::GeneratedCode::Texture> &textureUniforms,
    const DefaultTextureParams &defaultTextureParams, std::uint32_t uboSize, UniformSetId &uniformSet, ShaderId shader,
    std::uint32_t shaderUniformSet, bool useLinearColor, bool is3dMaterial) {
    RenderingDevice &device = storage->m_Device;
    std::vector<std::uint8_t> &ubo = uboData[useLinearColor];
    BufferId &buffer = uniformBuffer[useLinearColor];

    if (std::uint32_t(ubo.size()) != uboSize) {
        uniformDirty = true;
        if (buffer.IsValid()) {
            device.FreeRid(buffer);
            buffer = BufferId();
        }

        ubo.resize(uboSize);
        if (ubo.size()) {
            buffer = device.UniformBufferCreate(std::uint32_t(ubo.size()));
            std::memset(ubo.data(), kClearedByte, ubo.size()); // clear
        }

        // clear previous uniform set
        if (uniformSet.IsValid() && device.UniformSetIsValid(uniformSet)) {
            device.UniformSetSetInvalidationCallback(uniformSet, nullptr, nullptr);
            device.FreeRid(uniformSet);
            uniformSet = UniformSetId();
        }
    }

    // check whether buffer changed
    if (uniformDirty && ubo.size()) {
        UpdateUniformBuffer(uniforms, uniformOffsets, parameters, ubo.data(), std::uint32_t(ubo.size()),
                            useLinearColor);
        (void)device.BufferUpdate(buffer, kBufferStart, std::uint32_t(ubo.size()), ubo.data());
    }

    std::uint32_t texUniformCount = 0U;
    for (int i = 0; i < int(textureUniforms.size()); i++) {
        texUniformCount +=
            std::uint32_t(textureUniforms[i].arraySize > 0 ? textureUniforms[i].arraySize : int(kSingleTexture));
    }

    if (std::uint32_t(textureCache.size()) != texUniformCount || texturesDirty) {
        textureCache.resize(texUniformCount);
        renderTargetCache.clear();
        texturesDirty = true;

        // clear previous uniform set
        if (uniformSet.IsValid() && device.UniformSetIsValid(uniformSet)) {
            device.UniformSetSetInvalidationCallback(uniformSet, nullptr, nullptr);
            device.FreeRid(uniformSet);
            uniformSet = UniformSetId();
        }
    }

    if (texturesDirty && texUniformCount) {
        UpdateTextures(parameters, defaultTextureParams, textureUniforms, textureCache.data(), useLinearColor,
                       is3dMaterial);
    }

    if (uboSize == 0 && (textureUniforms.empty())) {
        // This material does not require an uniform set, so don't create it.
        return false;
    }

    if (!texturesDirty && uniformSet.IsValid() && device.UniformSetIsValid(uniformSet)) {
        // no reason to update uniform set, only UBO (or nothing) was needed to update
        return false;
    }

    std::vector<Runic::Renderer::Uniform> setUniforms;

    {
        if (uboSize) {
            Runic::Renderer::Uniform u;
            u.uniformType = UniformType::UniformBuffer;
            u.binding = kMaterialUniformBufferBinding;
            u.AppendId(buffer);
            setUniforms.push_back(u);
        }

        const Core::Rid *textures = textureCache.data();
        for (int i = 0, k = 0; i < int(textureUniforms.size()); i++) {
            const int arraySize = textureUniforms[i].arraySize;

            Runic::Renderer::Uniform u;
            u.uniformType = UniformType::Texture;
            u.binding = kMaterialFirstTextureBinding + std::uint32_t(k);
            if (arraySize > 0) {
                for (int j = 0; j < arraySize; j++) {
                    u.AppendId(textures[k++]);
                }
            } else {
                u.AppendId(textures[k++]);
            }
            setUniforms.push_back(u);
        }
    }

    uniformSet = device.UniformSetCreate(setUniforms, shader, shaderUniformSet);

    device.UniformSetSetInvalidationCallback(uniformSet, MaterialStorage::MaterialUniformSetErased, this);

    return true;
}

void MaterialStorage::MaterialData::SetAsUsed() {
    for (int i = 0; i < int(renderTargetCache.size()); i++) {
        renderTargetCache[i]->wasUsed = true;
    }
}

/* TextureBlit SHADER */

void MaterialStorage::TexBlitShaderData::SetCode(const std::string &inCode) {
    TextureStorage *textureStorageRef = &textureStorage;

    // Initialize and compile the shader.

    code = inCode;
    valid = false;
    uboSize = 0;
    uniforms.clear();

    if (code.empty()) {
        return; // Just invalid, but no error.
    }

    ShaderCompiler::GeneratedCode genCode;

    // Actual enum set further down after compilation.
    int blendModei = BLEND_MODE_DISABLED;

    ShaderCompiler::IdentifierActions actions;
    actions.entryPointStages["blit"] = ShaderCompiler::STAGE_FRAGMENT;

    actions.renderModeValues["blend_add"] = std::pair<int *, int>(&blendModei, BLEND_MODE_ADD);
    actions.renderModeValues["blend_mix"] = std::pair<int *, int>(&blendModei, BLEND_MODE_MIX);
    actions.renderModeValues["blend_sub"] = std::pair<int *, int>(&blendModei, BLEND_MODE_SUB);
    actions.renderModeValues["blend_mul"] = std::pair<int *, int>(&blendModei, BLEND_MODE_MUL);
    actions.renderModeValues["blend_disabled"] = std::pair<int *, int>(&blendModei, BLEND_MODE_DISABLED);
    actions.renderModeValues["blend_premul_alpha"] = std::pair<int *, int>(&blendModei, BLEND_MODE_PREMULTIPLIED_ALPHA);

    actions.uniforms = &uniforms;
    const ShaderStatus err =
        textureStorageRef->m_TexBlitShader.compiler.Compile(SHADER_TEXTURE_BLIT, code, &actions, path, genCode);
    RUNIC_ERR_FAIL_COND_MSG(err != ShaderStatus::Ok, "Shader compilation failed.");

    if (version.IsNull()) {
        version = textureStorageRef->m_TexBlitShader.shader->VersionCreate();
    }

    blendMode = BlendMode(blendModei);

#if 0
    RUNIC_LOG_INFO("RUNIC: material storage: **compiling shader:");
    RUNIC_LOG_INFO("RUNIC: material storage: **defines:\n");
    for (int i = 0; i < int(genCode.defines.size()); i++) {
        RUNIC_LOG_INFO(std::format("RUNIC: material storage: {}", genCode.defines[i]));
    }

    for (const auto &[stage, stageCode] : genCode.code) {
        RUNIC_LOG_INFO(std::format("RUNIC: material storage: \n**code {}:\n{}", stage, stageCode));
    }

    RUNIC_LOG_INFO(std::format("RUNIC: material storage: \n**uniforms:\n{}", genCode.uniforms));
    RUNIC_LOG_INFO(std::format("RUNIC: material storage: \n**vertex_globals:\n{}",
                               genCode.stageGlobals[ShaderCompiler::STAGE_VERTEX]));
    RUNIC_LOG_INFO(std::format("RUNIC: material storage: \n**fragment_globals:\n{}",
                               genCode.stageGlobals[ShaderCompiler::STAGE_FRAGMENT]));
#endif

    textureStorageRef->m_TexBlitShader.shader->VersionSetCode(
        version, genCode.code, genCode.uniforms, genCode.stageGlobals[ShaderCompiler::STAGE_VERTEX],
        genCode.stageGlobals[ShaderCompiler::STAGE_FRAGMENT], genCode.defines);
    RUNIC_ERR_FAIL_COND(!textureStorageRef->m_TexBlitShader.shader->VersionIsValid(version));

    uboSize = genCode.uniformTotalSize;
    uboOffsets = genCode.uniformOffsets;
    textureUniforms = genCode.textureUniforms;

    PipelineColorBlendState blendStateColorBlend;
    PipelineColorBlendState::Attachment attachment;

    // blend_mode_to_blend_attachment(blend_mode) does not work
    // Because we want BlendAdd and BlendSub to behave differently for Texture_Blit
    switch (blendMode) {
    case BLEND_MODE_MIX: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::SrcAlpha;
        attachment.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;

    } break;
    case BLEND_MODE_ADD: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::One;
        attachment.dstColorBlendFactor = BlendFactor::One;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::One;

    } break;
    case BLEND_MODE_SUB: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::ReverseSubtract;
        attachment.colorBlendOp = BlendOp::ReverseSubtract;
        attachment.srcColorBlendFactor = BlendFactor::One;
        attachment.dstColorBlendFactor = BlendFactor::One;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::One;

    } break;
    case BLEND_MODE_MUL: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::DstColor;
        attachment.dstColorBlendFactor = BlendFactor::Zero;
        attachment.srcAlphaBlendFactor = BlendFactor::DstAlpha;
        attachment.dstAlphaBlendFactor = BlendFactor::Zero;

    } break;
    case BLEND_MODE_PREMULTIPLIED_ALPHA: {
        attachment.enableBlend = true;
        attachment.alphaBlendOp = BlendOp::Add;
        attachment.colorBlendOp = BlendOp::Add;
        attachment.srcColorBlendFactor = BlendFactor::One;
        attachment.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
        attachment.srcAlphaBlendFactor = BlendFactor::One;
        attachment.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;

    } break;
    case BLEND_MODE_DISABLED:
    default: {
        // Use default attachment values.
    } break;
    }

    blendStateColorBlend.attachments = {attachment, attachment, attachment, attachment};

    // Update Pipelines
    for (int i = 0; i < kPipelineCount; i++) {
        const ShaderId shaderVariant = textureStorageRef->m_TexBlitShader.shader->VersionGetShader(version, i);
        pipelines[i].Setup(textureStorageRef->m_Device, shaderVariant, PrimitiveTopology::Triangles,
                           PipelineRasterizationState(), PipelineMultisampleState(), PipelineDepthStencilState(),
                           blendStateColorBlend, PipelineDynamicState::None);
    }

    valid = true;
}

bool MaterialStorage::TexBlitShaderData::IsAnimated() const { return false; }

bool MaterialStorage::TexBlitShaderData::CastsShadows() const { return false; }

ShaderNativeSourceCode MaterialStorage::TexBlitShaderData::GetNativeSourceCode() const {
    return textureStorage.m_TexBlitShader.shader->VersionGetNativeSourceCode(version);
}

std::pair<ShaderRd *, Core::Rid> MaterialStorage::TexBlitShaderData::GetNativeShaderAndVersion() const {
    return {textureStorage.m_TexBlitShader.shader.get(), version};
}

MaterialStorage::TexBlitShaderData::TexBlitShaderData(TextureStorage &inTextureStorage)
    : textureStorage(inTextureStorage) {
    valid = false;
}

MaterialStorage::TexBlitShaderData::~TexBlitShaderData() {
    if (version.IsValid()) {
        textureStorage.m_TexBlitShader.shader->VersionFree(version);
    }
}

MaterialStorage::ShaderData *MaterialStorage::CreateTexBlitShaderFunc() {
    MaterialStorage::TexBlitShaderData *shaderData = new MaterialStorage::TexBlitShaderData(m_TextureStorage);
    return shaderData;
}

bool MaterialStorage::TexBlitMaterialData::UpdateParameters(const Parameters &parameters, bool uniformDirty,
                                                            bool texturesDirty) {
    uniformSetUpdated = true;
    return UpdateParametersUniformSet(
        parameters, uniformDirty, texturesDirty, shaderData->uniforms, shaderData->uboOffsets.data(),
        shaderData->textureUniforms, shaderData->defaultTextureParams, shaderData->uboSize, uniformSet,
        storage->m_TextureStorage.m_TexBlitShader.shader->VersionGetShader(shaderData->version, kTexBlitFirstVariant),
        TextureStorage::kTexBlitMaterialSet, kUseLinearColor, kNot3dMaterial);
}

MaterialStorage::TexBlitMaterialData::~TexBlitMaterialData() { FreeParametersUniformSet(uniformSet); }

MaterialStorage::MaterialData *MaterialStorage::CreateTexBlitMaterialFunc(MaterialStorage::ShaderData *shader) {
    MaterialStorage::TexBlitMaterialData *materialData = new TexBlitMaterialData;
    materialData->shaderData = static_cast<TexBlitShaderData *>(shader);
    // update will happen later anyway so do nothing.
    return materialData;
}

///////////////////////////////////////////////////////////////////////////
// MaterialStorage::Samplers

namespace {

// samplers_inc.glsl's samplers, in the order of their bindings from the first one.
struct SamplerBinding {
    RSE::CanvasItemTextureFilter filter;
    RSE::CanvasItemTextureRepeat repeat;
};
constexpr SamplerBinding kSamplerBindings[] = {
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED},
    {RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED},
};

} // namespace

template void MaterialStorage::Samplers::AppendUniforms(std::vector<Runic::Renderer::Uniform> &uniforms,
                                                        int firstIndex) const;

template <typename Collection>
void MaterialStorage::Samplers::AppendUniforms(Collection &uniforms, int firstIndex) const {
    // Binding ids are aligned with samplers_inc.glsl.
    for (int n = 0; n < int(std::size(kSamplerBindings)); n++) {
        uniforms.push_back(Runic::Renderer::Uniform(UniformType::Sampler, std::uint32_t(firstIndex + n),
                                                    rids[kSamplerBindings[n].filter][kSamplerBindings[n].repeat]));
    }
}

bool MaterialStorage::Samplers::IsValid() const {
    return rids[RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST][RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED].IsValid();
}

bool MaterialStorage::Samplers::IsNull() const {
    return rids[RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST][RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED].IsNull();
}

///////////////////////////////////////////////////////////////////////////
// MaterialStorage

MaterialStorage::MaterialStorage(RenderingDevice &device, TextureStorage &textureStorage)
    : MaterialStorage(device, textureStorage, Settings()) {}

MaterialStorage::MaterialStorage(RenderingDevice &device, TextureStorage &textureStorage, const Settings &settings)
    : m_Device(device), m_TextureStorage(textureStorage), m_Settings(settings) {
    // default samplers
    m_DefaultSamplers = SamplersRdAllocate();

    // buffers
    { // create index array for copy shaders
        std::vector<std::uint8_t> pv;
        pv.resize(sizeof(kQuadIndices));
        {
            std::memcpy(pv.data(), kQuadIndices, sizeof(kQuadIndices));
        }
        m_QuadIndexBuffer = m_Device.IndexBufferCreate(kQuadIndexCount, IndexFormat::Uint16, pv);
        m_QuadIndexArray = m_Device.IndexArrayCreate(m_QuadIndexBuffer, kFirstIndex, kQuadIndexCount);
    }

    // Shaders
    for (int i = 0; i < SHADER_TYPE_MAX; i++) {
        m_ShaderDataRequestFunc[i] = nullptr;
    }

    static_assert(sizeof(GlobalShaderUniforms::Value) == kGlobalValueBytes);

    m_GlobalShaderUniforms.bufferSize =
        std::max(kMinGlobalShaderVariablesBufferSize, m_Settings.globalShaderVariablesBufferSize);
    m_GlobalShaderUniforms.bufferValues.assign(m_GlobalShaderUniforms.bufferSize, GlobalShaderUniforms::Value{});
    m_GlobalShaderUniforms.bufferUsage.assign(m_GlobalShaderUniforms.bufferSize, GlobalShaderUniforms::ValueUsage{});
    m_GlobalShaderUniforms.bufferDirtyRegions = std::make_unique<bool[]>(
        1 + (m_GlobalShaderUniforms.bufferSize / GlobalShaderUniforms::BUFFER_DIRTY_REGION_SIZE));
    m_GlobalShaderUniforms.buffer =
        m_Device.StorageBufferCreate(sizeof(GlobalShaderUniforms::Value) * m_GlobalShaderUniforms.bufferSize);
}

MaterialStorage::~MaterialStorage() {
    m_GlobalShaderUniforms.bufferValues.clear();
    m_GlobalShaderUniforms.bufferUsage.clear();
    m_GlobalShaderUniforms.bufferDirtyRegions.reset();

    m_Device.FreeRid(m_GlobalShaderUniforms.buffer);

    // buffers

    m_Device.FreeRid(m_QuadIndexBuffer); // array gets freed as dependency

    // def samplers
    SamplersRdFree(m_DefaultSamplers);
}

bool MaterialStorage::Free(Core::Rid rid) {
    if (OwnsShader(rid)) {
        ShaderFree(rid);
        return true;
    } else if (OwnsMaterial(rid)) {
        MaterialFree(rid);
        return true;
    }

    return false;
}

/* GLOBAL SHADER UNIFORM API */

std::int32_t MaterialStorage::GlobalShaderUniformAllocate(std::uint32_t elements) {
    std::int32_t idx = 0;
    while (idx + elements <= m_GlobalShaderUniforms.bufferSize) {
        if (m_GlobalShaderUniforms.bufferUsage[idx].elements == 0) {
            bool valid = true;
            for (std::uint32_t i = 1; i < elements; i++) {
                if (m_GlobalShaderUniforms.bufferUsage[idx + i].elements > 0) {
                    valid = false;
                    idx += i + m_GlobalShaderUniforms.bufferUsage[idx + i].elements;
                    break;
                }
            }

            if (!valid) {
                continue; // if not valid, idx is in new position
            }

            return idx;
        } else {
            idx += m_GlobalShaderUniforms.bufferUsage[idx].elements;
        }
    }

    return kNoBufferIndex;
}

namespace {

// Godot writes the global buffer's int and uint slots through ValueInt and ValueUInt casts of its float slots; the
// same bytes are copied here (the Renderer is not built without strict aliasing).
template <typename SlotValue, typename Value>
void StoreSlot(std::vector<Value> &values, std::int32_t index, const SlotValue &slot) {
    static_assert(sizeof(SlotValue) == sizeof(Value));
    std::memcpy(&values[index], &slot, sizeof(slot));
}

} // namespace

void MaterialStorage::GlobalShaderUniformStoreInBuffer(std::int32_t index, RSE::GlobalShaderParameterType type,
                                                       const ShaderValue &value) {
    using GSU = GlobalShaderUniforms;
    std::vector<GSU::Value> &bufferValues = m_GlobalShaderUniforms.bufferValues;
    switch (type) {
    case RSE::GLOBAL_VAR_TYPE_BOOL: {
        GSU::Value &bv = bufferValues[index];
        const bool b = value.ToBool();
        bv.x = b ? kGlobalTrue : kGlobalFalse;
        bv.y = kUnusedComponent;
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;

    } break;
    case RSE::GLOBAL_VAR_TYPE_BVEC2: {
        GSU::Value &bv = bufferValues[index];
        const std::uint32_t bvec = value.ToInt<std::uint32_t>();
        bv.x = (bvec & kBvecBit[0]) ? kGlobalTrue : kGlobalFalse;
        bv.y = (bvec & kBvecBit[1]) ? kGlobalTrue : kGlobalFalse;
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;
    } break;
    case RSE::GLOBAL_VAR_TYPE_BVEC3: {
        GSU::Value &bv = bufferValues[index];
        const std::uint32_t bvec = value.ToInt<std::uint32_t>();
        bv.x = (bvec & kBvecBit[0]) ? kGlobalTrue : kGlobalFalse;
        bv.y = (bvec & kBvecBit[1]) ? kGlobalTrue : kGlobalFalse;
        bv.z = (bvec & kBvecBit[2]) ? kGlobalTrue : kGlobalFalse;
        bv.w = kUnusedComponent;
    } break;
    case RSE::GLOBAL_VAR_TYPE_BVEC4: {
        GSU::Value &bv = bufferValues[index];
        const std::uint32_t bvec = value.ToInt<std::uint32_t>();
        bv.x = (bvec & kBvecBit[0]) ? kGlobalTrue : kGlobalFalse;
        bv.y = (bvec & kBvecBit[1]) ? kGlobalTrue : kGlobalFalse;
        bv.z = (bvec & kBvecBit[2]) ? kGlobalTrue : kGlobalFalse;
        bv.w = (bvec & kBvecBit[3]) ? kGlobalTrue : kGlobalFalse;
    } break;
    case RSE::GLOBAL_VAR_TYPE_INT: {
        GSU::ValueInt bv;
        const std::int32_t v = value.ToInt<std::int32_t>();
        bv.x = v;
        bv.y = kUnusedComponent;
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_IVEC2: {
        GSU::ValueInt bv;
        const Math::IVec2 v = ConvertToVector<Math::IVec2>(value);
        bv.x = v.x;
        bv.y = v.y;
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_IVEC3: {
        GSU::ValueInt bv;
        const Math::IVec3 v = ConvertToVector<Math::IVec3>(value);
        bv.x = v.x;
        bv.y = v.y;
        bv.z = v.z;
        bv.w = kUnusedComponent;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_IVEC4: {
        GSU::ValueInt bv;
        const Math::IVec4 v = ConvertToVector<Math::IVec4>(value);
        bv.x = v.x;
        bv.y = v.y;
        bv.z = v.z;
        bv.w = v.w;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_RECT2I: {
        GSU::ValueInt bv;
        const Math::Rect2i v = value.ToRect2i();
        bv.x = v.position.x;
        bv.y = v.position.y;
        bv.z = v.size.x;
        bv.w = v.size.y;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_UINT: {
        GSU::ValueUInt bv;
        const std::uint32_t v = value.ToInt<std::uint32_t>();
        bv.x = v;
        bv.y = kUnusedComponent;
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_UVEC2: {
        GSU::ValueUInt bv;
        const Math::IVec2 v = ConvertToVector<Math::IVec2>(value);
        bv.x = std::uint32_t(v.x);
        bv.y = std::uint32_t(v.y);
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_UVEC3: {
        GSU::ValueUInt bv;
        const Math::IVec3 v = ConvertToVector<Math::IVec3>(value);
        bv.x = std::uint32_t(v.x);
        bv.y = std::uint32_t(v.y);
        bv.z = std::uint32_t(v.z);
        bv.w = kUnusedComponent;
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_UVEC4: {
        GSU::ValueUInt bv;
        const Math::IVec4 v = ConvertToVector<Math::IVec4>(value);
        bv.x = std::uint32_t(v.x);
        bv.y = std::uint32_t(v.y);
        bv.z = std::uint32_t(v.z);
        bv.w = std::uint32_t(v.w);
        StoreSlot(bufferValues, index, bv);
    } break;
    case RSE::GLOBAL_VAR_TYPE_FLOAT: {
        GSU::Value &bv = bufferValues[index];
        const float v = value.ToFloat<float>();
        bv.x = v;
        bv.y = kUnusedComponent;
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;
    } break;
    case RSE::GLOBAL_VAR_TYPE_VEC2: {
        GSU::Value &bv = bufferValues[index];
        const Math::Vec2 v = ConvertToVector<Math::Vec2>(value);
        bv.x = v.x;
        bv.y = v.y;
        bv.z = kUnusedComponent;
        bv.w = kUnusedComponent;
    } break;
    case RSE::GLOBAL_VAR_TYPE_VEC3: {
        GSU::Value &bv = bufferValues[index];
        const Math::Vec3 v = ConvertToVector<Math::Vec3>(value);
        bv.x = v.x;
        bv.y = v.y;
        bv.z = v.z;
        bv.w = kUnusedComponent;
    } break;
    case RSE::GLOBAL_VAR_TYPE_VEC4: {
        GSU::Value &bv = bufferValues[index];
        const Math::Vec4 v = ConvertToVector<Math::Vec4>(value);
        bv.x = v.x;
        bv.y = v.y;
        bv.z = v.z;
        bv.w = v.w;
    } break;
    case RSE::GLOBAL_VAR_TYPE_COLOR: {
        GSU::Value &bv = bufferValues[index];
        Color v = value.ToColor();
        bv.x = v.r;
        bv.y = v.g;
        bv.z = v.b;
        bv.w = v.a;

        GSU::Value &bvLinear = bufferValues[index + 1];
        v = v.SrgbToLinear();
        bvLinear.x = v.r;
        bvLinear.y = v.g;
        bvLinear.z = v.b;
        bvLinear.w = v.a;
    } break;
    case RSE::GLOBAL_VAR_TYPE_RECT2: {
        GSU::Value &bv = bufferValues[index];
        const Math::Rect v = value.ToRect2();
        bv.x = v.position.x;
        bv.y = v.position.y;
        bv.z = v.size.x;
        bv.w = v.size.y;
    } break;
    case RSE::GLOBAL_VAR_TYPE_MAT2: {
        GSU::Value *bv = &bufferValues[index];
        std::vector<float> m2 = value.ToPackedFloat32Array();
        if (m2.size() < kMat2Floats) {
            m2.resize(kMat2Floats);
        }

        bv[0].x = m2[0];
        bv[0].y = m2[1];
        bv[0].z = kUnusedComponent;
        bv[0].w = kUnusedComponent;

        bv[1].x = m2[2];
        bv[1].y = m2[3];
        bv[1].z = kUnusedComponent;
        bv[1].w = kUnusedComponent;

    } break;
    case RSE::GLOBAL_VAR_TYPE_MAT3: {
        GSU::Value *bv = &bufferValues[index];
        const Math::Basis v = value.ToBasis();
        ConvertItemStd140<Math::Basis>(v, &bv->x);

    } break;
    case RSE::GLOBAL_VAR_TYPE_MAT4: {
        GSU::Value *bv = &bufferValues[index];
        const Math::Mat4 m = value.ToProjection();
        ConvertItemStd140<Math::Mat4>(m, &bv->x);

    } break;
    case RSE::GLOBAL_VAR_TYPE_TRANSFORM_2D: {
        GSU::Value *bv = &bufferValues[index];
        const ShaderValue::Transform2D v = value.ToTransform2D();
        ConvertItemStd140<ShaderValue::Transform2D>(v, &bv->x);

    } break;
    case RSE::GLOBAL_VAR_TYPE_TRANSFORM: {
        GSU::Value *bv = &bufferValues[index];
        const ShaderValue::Transform3D v = value.ToTransform3D();
        ConvertItemStd140<ShaderValue::Transform3D>(v, &bv->x);

    } break;
    default: {
        RUNIC_ERR_FAIL();
    }
    }
}

void MaterialStorage::GlobalShaderUniformMarkBufferDirty(std::int32_t index, std::int32_t elements) {
    std::int32_t prevChunk = kNoBufferIndex;

    for (std::int32_t i = 0; i < elements; i++) {
        const std::int32_t chunk = (index + i) / GlobalShaderUniforms::BUFFER_DIRTY_REGION_SIZE;
        if (chunk != prevChunk) {
            if (!m_GlobalShaderUniforms.bufferDirtyRegions[chunk]) {
                m_GlobalShaderUniforms.bufferDirtyRegions[chunk] = true;
                m_GlobalShaderUniforms.bufferDirtyRegionCount++;
            }
        }

        prevChunk = chunk;
    }
}

void MaterialStorage::GlobalShaderParameterAdd(const std::string &name, RSE::GlobalShaderParameterType type,
                                               const ShaderValue &value) {
    RUNIC_ERR_FAIL_COND(m_GlobalShaderUniforms.variables.contains(name));
    GlobalShaderUniforms::Variable gv;

    gv.type = type;
    gv.value = value;

    gv.bufferIndex = kNoBufferIndex;

    if (type >= RSE::GLOBAL_VAR_TYPE_SAMPLER2D) {
        // is texture
        m_GlobalShaderUniforms.mustUpdateTextureMaterials = true; // normally there are none
    } else {
        gv.bufferElements = kVectorElements;
        if (type == RSE::GLOBAL_VAR_TYPE_COLOR || type == RSE::GLOBAL_VAR_TYPE_MAT2) {
            // color needs to elements to store srgb and linear
            gv.bufferElements = kColorOrMat2Elements;
        }
        if (type == RSE::GLOBAL_VAR_TYPE_MAT3 || type == RSE::GLOBAL_VAR_TYPE_TRANSFORM_2D) {
            // color needs to elements to store srgb and linear
            gv.bufferElements = kMat3Elements;
        }
        if (type == RSE::GLOBAL_VAR_TYPE_MAT4 || type == RSE::GLOBAL_VAR_TYPE_TRANSFORM) {
            // color needs to elements to store srgb and linear
            gv.bufferElements = kMat4Elements;
        }

        // is vector, allocate in buffer and update index
        gv.bufferIndex = GlobalShaderUniformAllocate(std::uint32_t(gv.bufferElements));
        RUNIC_ERR_FAIL_COND_MSG(gv.bufferIndex < 0,
                                std::format("Failed allocating global variable '{}' out of buffer memory. Consider "
                                            "increasing it in the Project Settings.",
                                            name));
        m_GlobalShaderUniforms.bufferUsage[gv.bufferIndex].elements = std::uint32_t(gv.bufferElements);
        GlobalShaderUniformStoreInBuffer(gv.bufferIndex, gv.type, gv.value);
        GlobalShaderUniformMarkBufferDirty(gv.bufferIndex, gv.bufferElements);

        m_GlobalShaderUniforms.mustUpdateBufferMaterials = true; // normally there are none
    }

    m_GlobalShaderUniforms.variables[name] = gv;
}

void MaterialStorage::GlobalShaderParameterRemove(const std::string &name) {
    if (!m_GlobalShaderUniforms.variables.contains(name)) {
        return;
    }
    const GlobalShaderUniforms::Variable &gv = m_GlobalShaderUniforms.variables[name];

    if (gv.bufferIndex >= 0) {
        m_GlobalShaderUniforms.bufferUsage[gv.bufferIndex].elements = 0;
        m_GlobalShaderUniforms.mustUpdateBufferMaterials = true;
    } else {
        m_GlobalShaderUniforms.mustUpdateTextureMaterials = true;
    }

    m_GlobalShaderUniforms.variables.erase(name);
}

std::vector<std::string> MaterialStorage::GlobalShaderParameterGetList() const {
    if (!m_EditorHint) {
        RUNIC_ERR_FAIL_V_MSG(std::vector<std::string>(), "This function should never be used outside the editor, it "
                                                         "can severely damage performance.");
    }

    std::vector<std::string> names;
    for (const auto &[name, variable] : m_GlobalShaderUniforms.variables) {
        names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

void MaterialStorage::GlobalShaderParameterSet(const std::string &name, const ShaderValue &value) {
    RUNIC_ERR_FAIL_COND(!m_GlobalShaderUniforms.variables.contains(name));
    GlobalShaderUniforms::Variable &gv = m_GlobalShaderUniforms.variables[name];
    gv.value = value;
    if (gv.override.GetType() == ShaderValue::NIL) {
        if (gv.bufferIndex >= 0) {
            // buffer
            GlobalShaderUniformStoreInBuffer(gv.bufferIndex, gv.type, gv.value);
            GlobalShaderUniformMarkBufferDirty(gv.bufferIndex, gv.bufferElements);
        } else {
            // texture
            MaterialStorage *materialStorage = this;
            for (const Core::Rid &e : gv.textureMaterials) {
                Material *material = materialStorage->GetMaterial(e);
                RUNIC_ERR_CONTINUE(!material);
                materialStorage->MaterialQueueUpdate(material, kUniformsClean, kTexturesDirty);
            }
        }
    }
}

void MaterialStorage::GlobalShaderParameterSetOverride(const std::string &name, const ShaderValue &value) {
    if (!m_GlobalShaderUniforms.variables.contains(name)) {
        return; // variable may not exist
    }

    RUNIC_ERR_FAIL_COND(value.GetType() == ShaderValue::OBJECT);

    GlobalShaderUniforms::Variable &gv = m_GlobalShaderUniforms.variables[name];

    gv.override = value;

    if (gv.bufferIndex >= 0) {
        // buffer
        if (gv.override.GetType() == ShaderValue::NIL) {
            GlobalShaderUniformStoreInBuffer(gv.bufferIndex, gv.type, gv.value);
        } else {
            GlobalShaderUniformStoreInBuffer(gv.bufferIndex, gv.type, gv.override);
        }

        GlobalShaderUniformMarkBufferDirty(gv.bufferIndex, gv.bufferElements);
    } else {
        // texture
        MaterialStorage *materialStorage = this;
        for (const Core::Rid &e : gv.textureMaterials) {
            Material *material = materialStorage->GetMaterial(e);
            RUNIC_ERR_CONTINUE(!material);
            materialStorage->MaterialQueueUpdate(material, kUniformsClean, kTexturesDirty);
        }
    }
}

ShaderValue MaterialStorage::GlobalShaderParameterGet(const std::string &name) const {
    if (!m_EditorHint) {
        RUNIC_ERR_FAIL_V_MSG(ShaderValue(), "This function should never be used outside the editor, it can severely "
                                            "damage performance.");
    }

    if (!m_GlobalShaderUniforms.variables.contains(name)) {
        return ShaderValue();
    }

    return m_GlobalShaderUniforms.variables.at(name).value;
}

RSE::GlobalShaderParameterType MaterialStorage::GlobalShaderParameterGetTypeInternal(const std::string &name) const {
    if (!m_GlobalShaderUniforms.variables.contains(name)) {
        return RSE::GLOBAL_VAR_TYPE_MAX;
    }

    return m_GlobalShaderUniforms.variables.at(name).type;
}

RSE::GlobalShaderParameterType MaterialStorage::GlobalShaderParameterGetType(const std::string &name) const {
    if (!m_EditorHint) {
        RUNIC_ERR_FAIL_V_MSG(RSE::GLOBAL_VAR_TYPE_MAX, "This function should never be used outside the editor, it can "
                                                       "severely damage performance.");
    }

    return GlobalShaderParameterGetTypeInternal(name);
}

void MaterialStorage::GlobalShaderParametersLoadSettings(bool loadTextures) {
    for (const Settings::ShaderGlobal &e : m_Settings.shaderGlobals) {
        const std::string &name = e.name;
        const std::string &type = e.type;

        static const char *globalVarTypeNames[RSE::GLOBAL_VAR_TYPE_MAX] = {
            "bool",
            "bvec2",
            "bvec3",
            "bvec4",
            "int",
            "ivec2",
            "ivec3",
            "ivec4",
            "rect2i",
            "uint",
            "uvec2",
            "uvec3",
            "uvec4",
            "float",
            "vec2",
            "vec3",
            "vec4",
            "color",
            "rect2",
            "mat2",
            "mat3",
            "mat4",
            "transform_2d",
            "transform",
            "sampler2D",
            "sampler2DArray",
            "sampler3D",
            "samplerCube",
            "samplerExternalOES",
        };

        RSE::GlobalShaderParameterType gvtype = RSE::GLOBAL_VAR_TYPE_MAX;

        for (int i = 0; i < RSE::GLOBAL_VAR_TYPE_MAX; i++) {
            if (globalVarTypeNames[i] == type) {
                gvtype = RSE::GlobalShaderParameterType(i);
                break;
            }
        }

        RUNIC_ERR_CONTINUE(gvtype == RSE::GLOBAL_VAR_TYPE_MAX); // type invalid

        ShaderValue value = e.value;
        if (gvtype >= RSE::GLOBAL_VAR_TYPE_SAMPLER2D) {
            const std::string &path = e.path;
            // Don't load the textures, but still add the parameter so shaders compile correctly while loading.
            if (!loadTextures || path.empty()) {
                value = Core::Rid();
            } else {
                // Godot's ResourceLoader::load: a texture the program's loader does not give (or no loader) is none.
                const Core::Rid resource = m_Settings.loadTexture ? m_Settings.loadTexture(path) : Core::Rid();
                value = resource;
            }
        }

        if (m_GlobalShaderUniforms.variables.contains(name)) {
            // has it, update it
            GlobalShaderParameterSet(name, value);
        } else {
            GlobalShaderParameterAdd(name, gvtype, value);
        }
    }
}

void MaterialStorage::GlobalShaderParametersClear() {
    m_GlobalShaderUniforms.variables.clear(); // not right but for now enough
}

BufferId MaterialStorage::GlobalShaderUniformsGetStorageBuffer() const { return m_GlobalShaderUniforms.buffer; }

std::int32_t MaterialStorage::GlobalShaderParametersInstanceAllocate(Core::Rid instance) {
    RUNIC_ERR_FAIL_COND_V(m_GlobalShaderUniforms.instanceBufferPos.contains(instance), kNoBufferIndex);
    const std::int32_t pos = GlobalShaderUniformAllocate(ShaderLanguage::MAX_INSTANCE_UNIFORM_INDICES);
    m_GlobalShaderUniforms.instanceBufferPos[instance] = pos; // save anyway
    RUNIC_ERR_FAIL_COND_V_MSG(pos < 0, kNoBufferIndex,
                              "Too many instances using shader instance variables. Increase buffer size in Project "
                              "Settings.");
    m_GlobalShaderUniforms.bufferUsage[pos].elements = ShaderLanguage::MAX_INSTANCE_UNIFORM_INDICES;
    return pos;
}

void MaterialStorage::GlobalShaderParametersInstanceFree(Core::Rid instance) {
    RUNIC_ERR_FAIL_COND(!m_GlobalShaderUniforms.instanceBufferPos.contains(instance));
    const std::int32_t pos = m_GlobalShaderUniforms.instanceBufferPos[instance];
    if (pos >= 0) {
        m_GlobalShaderUniforms.bufferUsage[pos].elements = 0;
    }
    m_GlobalShaderUniforms.instanceBufferPos.erase(instance);
}

void MaterialStorage::GlobalShaderParametersInstanceUpdate(Core::Rid instance, int index, const ShaderValue &value,
                                                           int flagsCount) {
    if (!m_GlobalShaderUniforms.instanceBufferPos.contains(instance)) {
        return; // just not allocated, ignore
    }
    std::int32_t pos = m_GlobalShaderUniforms.instanceBufferPos[instance];

    if (pos < 0) {
        return; // again, not allocated, ignore
    }
    RUNIC_ERR_FAIL_INDEX(index, ShaderLanguage::MAX_INSTANCE_UNIFORM_INDICES);

    const ShaderValue::Type valueType = value.GetType();
    RUNIC_ERR_FAIL_COND_MSG(value.GetType() > ShaderValue::COLOR,
                            "Unsupported variant type for instance parameter: " +
                                ShaderValue::GetTypeName(valueType)); // anything greater not supported

    const ShaderLanguage::DataType datatypeFromValue[ShaderValue::COLOR + 1] = {
        ShaderLanguage::TYPE_MAX,   // nil
        ShaderLanguage::TYPE_BOOL,  // bool
        ShaderLanguage::TYPE_INT,   // int
        ShaderLanguage::TYPE_FLOAT, // float
        ShaderLanguage::TYPE_MAX,   // string
        ShaderLanguage::TYPE_VEC2,  // vec2
        ShaderLanguage::TYPE_IVEC2, // vec2i
        ShaderLanguage::TYPE_VEC4,  // rect2
        ShaderLanguage::TYPE_IVEC4, // rect2i
        ShaderLanguage::TYPE_VEC3,  // vec3
        ShaderLanguage::TYPE_IVEC3, // vec3i
        ShaderLanguage::TYPE_MAX,   // xform2d not supported here
        ShaderLanguage::TYPE_VEC4,  // vec4
        ShaderLanguage::TYPE_IVEC4, // vec4i
        ShaderLanguage::TYPE_VEC4,  // plane
        ShaderLanguage::TYPE_VEC4,  // quat
        ShaderLanguage::TYPE_MAX,   // aabb not supported here
        ShaderLanguage::TYPE_MAX,   // basis not supported here
        ShaderLanguage::TYPE_MAX,   // xform not supported here
        ShaderLanguage::TYPE_MAX,   // projection not supported here
        ShaderLanguage::TYPE_VEC4   // color
    };

    ShaderLanguage::DataType datatype = ShaderLanguage::TYPE_MAX;
    if (valueType == ShaderValue::INT && flagsCount > 0) {
        switch (flagsCount) {
        case kBvec2Flags:
            datatype = ShaderLanguage::TYPE_BVEC2;
            break;
        case kBvec3Flags:
            datatype = ShaderLanguage::TYPE_BVEC3;
            break;
        case kBvec4Flags:
            datatype = ShaderLanguage::TYPE_BVEC4;
            break;
        }
    } else {
        datatype = datatypeFromValue[valueType];
    }
    RUNIC_ERR_FAIL_COND_MSG(datatype == ShaderLanguage::TYPE_MAX,
                            "Unsupported variant type for instance parameter: " +
                                ShaderValue::GetTypeName(valueType)); // anything greater not supported

    pos += index;

    // Godot fills the slot through a byte pointer to its floats; the slot's bytes are filled in a copy and copied back
    // (the bytes the value does not write keep theirs, as in Godot).
    GlobalShaderUniforms::Value slot = m_GlobalShaderUniforms.bufferValues[pos];
    alignas(GlobalShaderUniforms::Value) std::uint8_t slotBytes[sizeof(GlobalShaderUniforms::Value)];
    std::memcpy(slotBytes, &slot, sizeof(slot));
    FillStd140VariantUboValue(datatype, kNotArray, value, slotBytes,
                              kUseLinearColor); // instances always use linear color in this renderer
    std::memcpy(&m_GlobalShaderUniforms.bufferValues[pos], slotBytes, sizeof(slotBytes));
    GlobalShaderUniformMarkBufferDirty(pos, kVectorElements);
}

void MaterialStorage::UpdateGlobalShaderUniforms() {
    MaterialStorage *materialStorage = this;
    if (m_GlobalShaderUniforms.bufferDirtyRegionCount > 0) {
        const std::uint32_t totalRegions =
            1 + (m_GlobalShaderUniforms.bufferSize / GlobalShaderUniforms::BUFFER_DIRTY_REGION_SIZE);
        if (totalRegions / m_GlobalShaderUniforms.bufferDirtyRegionCount <= kWholeBufferRegionRatio) {
            // 25% of regions dirty, just update all buffer
            (void)m_Device.BufferUpdate(m_GlobalShaderUniforms.buffer, kBufferStart,
                                        sizeof(GlobalShaderUniforms::Value) * m_GlobalShaderUniforms.bufferSize,
                                        m_GlobalShaderUniforms.bufferValues.data());
            std::memset(m_GlobalShaderUniforms.bufferDirtyRegions.get(), kClearedByte, sizeof(bool) * totalRegions);
        } else {
            const std::uint32_t regionByteSize =
                sizeof(GlobalShaderUniforms::Value) * GlobalShaderUniforms::BUFFER_DIRTY_REGION_SIZE;

            for (std::uint32_t i = 0; i < totalRegions; i++) {
                if (m_GlobalShaderUniforms.bufferDirtyRegions[i]) {
                    // Godot's: when the buffer's size is not a multiple of the region's, the last region runs past the
                    // buffer and the device refuses its update (P52, ported as is).
                    (void)m_Device.BufferUpdate(
                        m_GlobalShaderUniforms.buffer, i * regionByteSize, regionByteSize,
                        &m_GlobalShaderUniforms.bufferValues[i * GlobalShaderUniforms::BUFFER_DIRTY_REGION_SIZE]);
                    m_GlobalShaderUniforms.bufferDirtyRegions[i] = false;
                }
            }
        }

        m_GlobalShaderUniforms.bufferDirtyRegionCount = 0;
    }

    if (m_GlobalShaderUniforms.mustUpdateBufferMaterials) {
        // only happens in the case of a buffer variable added or removed,
        // so not often.
        for (const Core::Rid &e : m_GlobalShaderUniforms.materialsUsingBuffer) {
            Material *material = materialStorage->GetMaterial(e);
            RUNIC_ERR_CONTINUE(!material); // wtf

            materialStorage->MaterialQueueUpdate(material, kUniformsDirty, kTexturesClean);
        }

        m_GlobalShaderUniforms.mustUpdateBufferMaterials = false;
    }

    if (m_GlobalShaderUniforms.mustUpdateTextureMaterials) {
        // only happens in the case of a buffer variable added or removed,
        // so not often.
        for (const Core::Rid &e : m_GlobalShaderUniforms.materialsUsingTexture) {
            Material *material = materialStorage->GetMaterial(e);
            RUNIC_ERR_CONTINUE(!material); // wtf

            materialStorage->MaterialQueueUpdate(material, kUniformsClean, kTexturesDirty);
        }

        m_GlobalShaderUniforms.mustUpdateTextureMaterials = false;
    }
}

/* SHADER API */

Core::Rid MaterialStorage::ShaderAllocate() { return m_ShaderOwner.AllocateRid(); }

void MaterialStorage::ShaderInitialize(Core::Rid rid, bool embedded) {
    Shader shader;
    shader.mutex = new std::recursive_mutex;
    shader.data = nullptr;
    shader.type = SHADER_TYPE_MAX;
    shader.embedded = embedded;

    m_ShaderOwner.InitializeRid(rid, shader);

    if (embedded) {
        // Add to the global embedded set.
        std::lock_guard lock(m_EmbeddedSetMutex);
        m_EmbeddedSet.insert(rid);
    }
}

void MaterialStorage::ShaderFree(Core::Rid rid) {
    Shader *shader = m_ShaderOwner.GetOrNull(rid);
    RUNIC_ERR_FAIL_NULL(shader);

    {
        std::lock_guard lock(*shader->mutex);
        // make material unreference this
        while (shader->owners.size()) {
            MaterialSetShader((*shader->owners.begin())->self, Core::Rid());
        }

        // clear data if exists
        delete shader->data;
    }

    if (shader->embedded) {
        // Remove from the global embedded set.
        std::lock_guard lock(m_EmbeddedSetMutex);
        m_EmbeddedSet.erase(rid);
    }

    delete shader->mutex;
    m_ShaderOwner.Free(rid);
}

void MaterialStorage::ShaderSetCode(Core::Rid shaderRid, const std::string &code) {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL(shader);

    std::lock_guard lock(*shader->mutex);

    shader->code = code;

    const std::string modeString = ShaderLanguage::GetShaderType(code);

    ShaderType newType;
    if (modeString == "canvas_item") {
        newType = SHADER_TYPE_2D;
    } else if (modeString == "particles") {
        newType = SHADER_TYPE_PARTICLES;
    } else if (modeString == "spatial") {
        newType = SHADER_TYPE_3D;
    } else if (modeString == "sky") {
        newType = SHADER_TYPE_SKY;
    } else if (modeString == "fog") {
        newType = SHADER_TYPE_FOG;
    } else if (modeString == "texture_blit") {
        newType = SHADER_TYPE_TEXTURE_BLIT;
    } else {
        newType = SHADER_TYPE_MAX;
    }

    if (newType != shader->type) {
        if (shader->data) {
            delete shader->data;
            shader->data = nullptr;
        }

        for (Material *e : shader->owners) {
            Material *material = e;
            material->shaderType = newType;
            if (material->data) {
                delete material->data;
                material->data = nullptr;
            }
        }

        shader->type = newType;

        if (newType < SHADER_TYPE_MAX && m_ShaderDataRequestFunc[newType]) {
            shader->data = m_ShaderDataRequestFunc[newType]();
        } else {
            shader->type = SHADER_TYPE_MAX; // invalid
        }

        for (Material *e : shader->owners) {
            Material *material = e;
            if (shader->data) {
                material->data = MaterialGetDataRequestFunction(newType)(shader->data);
                material->data->self = material->self;
                material->data->storage = this;
                material->data->SetNextPass(material->nextPass);
                material->data->SetRenderPriority(material->priority);
            }
            material->shaderType = newType;
        }

        if (shader->data) {
            for (const auto &[name, textures] : shader->defaultTextureParameter) {
                for (const auto &[index, texture] : textures) {
                    shader->data->SetDefaultTextureParameter(name, texture, index);
                }
            }
        }
    }

    if (shader->data) {
        shader->data->SetPathHint(shader->pathHint);
        shader->data->SetCode(code);
    }

    for (Material *e : shader->owners) {
        Material *material = e;
        material->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
        MaterialQueueUpdate(material, kUniformsDirty, kTexturesDirty);
    }
}

void MaterialStorage::ShaderSetPathHint(Core::Rid shaderRid, const std::string &path) {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL(shader);

    shader->pathHint = path;
    if (shader->data) {
        shader->data->SetPathHint(path);
    }
}

std::string MaterialStorage::ShaderGetCode(Core::Rid shaderRid) const {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL_V(shader, std::string());
    return shader->code;
}

void MaterialStorage::GetShaderParameterList(Core::Rid shaderRid, std::vector<PropertyInfo> *paramList) const {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL(shader);
    if (shader->data) {
        return shader->data->GetShaderUniformList(paramList);
    }
}

void MaterialStorage::ShaderSetDefaultTextureParameter(Core::Rid shaderRid, const std::string &name, Core::Rid texture,
                                                       int index) {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL(shader);

    if (texture.IsValid() && m_TextureStorage.OwnsTexture(texture)) {
        if (!shader->defaultTextureParameter.contains(name)) {
            shader->defaultTextureParameter[name] = std::unordered_map<int, Core::Rid>();
        }
        shader->defaultTextureParameter[name][index] = texture;
    } else {
        if (shader->defaultTextureParameter.contains(name) && shader->defaultTextureParameter[name].contains(index)) {
            shader->defaultTextureParameter[name].erase(index);

            if (shader->defaultTextureParameter[name].empty()) {
                shader->defaultTextureParameter.erase(name);
            }
        }
    }
    if (shader->data) {
        shader->data->SetDefaultTextureParameter(name, texture, index);
    }
    {
        std::lock_guard lock(*shader->mutex);
        for (Material *e : shader->owners) {
            Material *material = e;
            MaterialQueueUpdate(material, kUniformsClean, kTexturesDirty);
        }
    }
}

Core::Rid MaterialStorage::ShaderGetDefaultTextureParameter(Core::Rid shaderRid, const std::string &name,
                                                            int index) const {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL_V(shader, Core::Rid());
    if (shader->defaultTextureParameter.contains(name) && shader->defaultTextureParameter[name].contains(index)) {
        return shader->defaultTextureParameter[name][index];
    }
    return Core::Rid();
}

ShaderValue MaterialStorage::ShaderGetParameterDefault(Core::Rid shaderRid, const std::string &param) const {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL_V(shader, ShaderValue());
    if (shader->data) {
        return shader->data->GetDefaultParameter(param);
    }
    return ShaderValue();
}

void MaterialStorage::ShaderSetDataRequestFunction(ShaderType shaderType, ShaderDataRequestFunction function) {
    RUNIC_ERR_FAIL_INDEX(shaderType, SHADER_TYPE_MAX);
    m_ShaderDataRequestFunc[shaderType] = function;
}

MaterialStorage::ShaderData *MaterialStorage::ShaderGetData(Core::Rid shaderRid) const {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL_V(shader, nullptr);
    return shader->data;
}

ShaderNativeSourceCode MaterialStorage::ShaderGetNativeSourceCode(Core::Rid shaderRid) const {
    Shader *shader = m_ShaderOwner.GetOrNull(shaderRid);
    RUNIC_ERR_FAIL_NULL_V(shader, ShaderNativeSourceCode());
    if (shader->data) {
        return shader->data->GetNativeSourceCode();
    }
    return ShaderNativeSourceCode();
}

void MaterialStorage::ShaderEmbeddedSetLock() { m_EmbeddedSetMutex.lock(); }

const std::unordered_set<Core::Rid> &MaterialStorage::ShaderEmbeddedSetGet() const { return m_EmbeddedSet; }

void MaterialStorage::ShaderEmbeddedSetUnlock() { m_EmbeddedSetMutex.unlock(); }

/* MATERIAL API */

void MaterialStorage::MaterialUniformSetErased(void *materialData) {
    MaterialData *data = static_cast<MaterialData *>(materialData);
    const Core::Rid rid = data->self;
    Material *material = data->storage->GetMaterial(rid);
    if (material) {
        if (material->data) {
            // Uniform set may be gone because a dependency was erased. This happens
            // if a texture is deleted, so re-create it.
            data->storage->MaterialQueueUpdate(material, kUniformsClean, kTexturesDirty);
        }
        material->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
    }
}

void MaterialStorage::MaterialQueueUpdate(Material *material, bool uniform, bool texture) {
    std::lock_guard lock(m_MaterialUpdateListMutex);
    material->uniformDirty = material->uniformDirty || uniform;
    material->textureDirty = material->textureDirty || texture;

    if (material->updateElement.InList()) {
        return;
    }

    m_MaterialUpdateList.Add(&material->updateElement);
}

void MaterialStorage::UpdateQueuedMaterials() {
    SelfList<Material>::List copy;
    {
        std::lock_guard lock(m_MaterialUpdateListMutex);
        while (SelfList<Material> *e = m_MaterialUpdateList.First()) {
            RUNIC_ASSERT(e == &e->Self()->updateElement);
            m_MaterialUpdateList.Remove(e);
            copy.Add(e);
        }
    }

    while (SelfList<Material> *e = copy.First()) {
        Material *material = e->Self();
        copy.Remove(e);

        bool uniformsChanged = false;
        if (material->data) {
            uniformsChanged =
                material->data->UpdateParameters(material->params, material->uniformDirty, material->textureDirty);
        }
        material->textureDirty = false;
        material->uniformDirty = false;

        if (uniformsChanged) {
            // some implementations such as 3D renderer cache the material uniform set, so update is required
            material->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
        }
    }
}

Core::Rid MaterialStorage::MaterialAllocate() { return m_MaterialOwner.AllocateRid(); }

void MaterialStorage::MaterialInitialize(Core::Rid rid) {
    m_MaterialOwner.InitializeRid(rid);
    Material *material = m_MaterialOwner.GetOrNull(rid);
    material->self = rid;
}

void MaterialStorage::MaterialFree(Core::Rid rid) {
    Material *material = m_MaterialOwner.GetOrNull(rid);
    RUNIC_ERR_FAIL_NULL(material);

    // Need to clear texture arrays to prevent spin locking of their RID's.
    // This happens when the app is being closed.
    for (auto &[name, value] : material->params) {
        if (value.GetType() == ShaderValue::ARRAY) {
            // Clear the array for this material only (the array may be shared).
            value = ShaderValue();
        }
    }

    MaterialSetShader(rid, Core::Rid()); // clean up shader
    material->dependency.DeletedNotify(rid);

    m_MaterialOwner.Free(rid);
}

void MaterialStorage::MaterialSetShader(Core::Rid materialRid, Core::Rid shaderRid) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL(material);

    if (material->data) {
        delete material->data;
        material->data = nullptr;
    }

    if (material->shader) {
        {
            std::lock_guard lock(*material->shader->mutex);
            material->shader->owners.erase(material);
        }
        material->shader = nullptr;
        material->shaderType = SHADER_TYPE_MAX;
    }

    if (shaderRid.IsNull()) {
        material->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
        material->shaderId = kNoShaderId;
        return;
    }

    Shader *shader = GetShader(shaderRid);
    RUNIC_ERR_FAIL_NULL(shader);

    std::lock_guard lock(*shader->mutex);
    material->shader = shader;
    material->shaderType = shader->type;
    material->shaderId = shaderRid.GetLocalIndex();
    shader->owners.insert(material);

    if (shader->type == SHADER_TYPE_MAX) {
        return;
    }

    RUNIC_ERR_FAIL_NULL(shader->data);

    material->data = m_MaterialDataRequestFunc[shader->type](shader->data);
    material->data->self = materialRid;
    material->data->storage = this;
    material->data->SetNextPass(material->nextPass);
    material->data->SetRenderPriority(material->priority);
    // updating happens later
    material->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
    MaterialQueueUpdate(material, kUniformsDirty, kTexturesDirty);
}

MaterialStorage::ShaderData *MaterialStorage::MaterialGetShaderData(Core::Rid materialRid) {
    const MaterialStorage::Material *material = GetMaterial(materialRid);
    if (material && material->shader && material->shader->data) {
        return material->shader->data;
    }

    return nullptr;
}

void MaterialStorage::MaterialSetParam(Core::Rid materialRid, const std::string &param, const ShaderValue &value) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL(material);

    if (value.GetType() == ShaderValue::NIL) {
        material->params.erase(param);
    } else {
        RUNIC_ERR_FAIL_COND(value.GetType() == ShaderValue::OBJECT); // object not allowed
        material->params[param] = value;
    }

    if (material->shader && material->shader->data) { // shader is valid
        const bool isTexture = material->shader->data->IsParameterTexture(param);
        MaterialQueueUpdate(material, !isTexture, isTexture);
    } else {
        MaterialQueueUpdate(material, kUniformsDirty, kTexturesDirty);
    }
}

ShaderValue MaterialStorage::MaterialGetParam(Core::Rid materialRid, const std::string &param) const {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL_V(material, ShaderValue());
    if (material->params.contains(param)) {
        return material->params[param];
    } else {
        return ShaderValue();
    }
}

void MaterialStorage::MaterialSetNextPass(Core::Rid materialRid, Core::Rid nextMaterial) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL(material);

    if (material->nextPass == nextMaterial) {
        return;
    }

    material->nextPass = nextMaterial;
    if (material->data) {
        material->data->SetNextPass(nextMaterial);
    }

    material->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
}

void MaterialStorage::MaterialSetRenderPriority(Core::Rid materialRid, int priority) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL(material);
    material->priority = priority;
    if (material->data) {
        material->data->SetRenderPriority(priority);
    }
    material->dependency.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
}

bool MaterialStorage::MaterialIsAnimated(Core::Rid materialRid) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL_V(material, false);
    if (material->shader && material->shader->data) {
        if (material->shader->data->IsAnimated()) {
            return true;
        } else if (material->nextPass.IsValid()) {
            return MaterialIsAnimated(material->nextPass);
        }
    }
    return false; // by default nothing is animated
}

bool MaterialStorage::MaterialCastsShadows(Core::Rid materialRid) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL_V(material, true);
    if (material->shader && material->shader->data) {
        if (material->shader->data->CastsShadows()) {
            return true;
        } else if (material->nextPass.IsValid()) {
            return MaterialCastsShadows(material->nextPass);
        }
    }
    // Godot's: a shader that casts no shadows and has no next pass falls through to here (P53, ported as is).
    return true; // by default everything casts shadows
}

RSE::CullMode MaterialStorage::MaterialGetCullMode(Core::Rid materialRid) const {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL_V(material, RSE::CULL_MODE_DISABLED);
    RUNIC_ERR_FAIL_NULL_V(material->shader, RSE::CULL_MODE_DISABLED);
    if (material->shader->type == ShaderType::SHADER_TYPE_3D && material->shader->data) {
        // Godot's FORWARD_RD_ENABLED part: the Renderer has the clustered forward renderer only (Godot's mobile one,
        // MOBILE_RD_ENABLED, is not ported).
        SceneShaderForwardClustered::ShaderData *sdClustered =
            dynamic_cast<SceneShaderForwardClustered::ShaderData *>(material->shader->data);
        if (sdClustered) {
            return RSE::CullMode(sdClustered->cullMode);
        }
    }
    return RSE::CULL_MODE_DISABLED;
}

void MaterialStorage::MaterialGetInstanceShaderParameters(Core::Rid materialRid,
                                                          std::vector<InstanceShaderParam> *parameters) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL(material);
    if (material->shader && material->shader->data) {
        material->shader->data->GetInstanceParamList(parameters);

        if (material->nextPass.IsValid()) {
            MaterialGetInstanceShaderParameters(material->nextPass, parameters);
        }
    }
}

void MaterialStorage::MaterialUpdateDependency(Core::Rid materialRid, DependencyTracker *instance) {
    Material *material = m_MaterialOwner.GetOrNull(materialRid);
    RUNIC_ERR_FAIL_NULL(material);
    instance->UpdateDependency(&material->dependency);
    if (material->nextPass.IsValid()) {
        MaterialUpdateDependency(material->nextPass, instance);
    }
}

MaterialStorage::Samplers
MaterialStorage::SamplersRdAllocate(float mipmapBias,
                                    RSE::ViewportAnisotropicFiltering anisotropicFilteringLevel) const {
    Samplers samplers;
    samplers.mipmapBias = mipmapBias;
    samplers.anisotropicFilteringLevel = int(anisotropicFilteringLevel);
    samplers.useNearestMipmapFilter = m_Settings.useNearestMipmapFilter;

    const SamplerFilter mipFilter = samplers.useNearestMipmapFilter ? SamplerFilter::Nearest : SamplerFilter::Linear;
    const float anisotropyMax = float(1 << samplers.anisotropicFilteringLevel);

    for (int i = RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST; i < RSE::CANVAS_ITEM_TEXTURE_FILTER_MAX; i++) {
        for (int j = RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED; j < RSE::CANVAS_ITEM_TEXTURE_REPEAT_MAX; j++) {
            SamplerState samplerState;
            switch (i) {
            case RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST: {
                samplerState.magFilter = SamplerFilter::Nearest;
                samplerState.minFilter = SamplerFilter::Nearest;
                samplerState.maxLod = kNoMipmapLod;
            } break;
            case RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR: {
                samplerState.magFilter = SamplerFilter::Linear;
                samplerState.minFilter = SamplerFilter::Linear;
                samplerState.maxLod = kNoMipmapLod;
            } break;
            case RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS: {
                samplerState.magFilter = SamplerFilter::Nearest;
                samplerState.minFilter = SamplerFilter::Nearest;
                samplerState.mipFilter = mipFilter;
                samplerState.lodBias = samplers.mipmapBias;
            } break;
            case RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS: {
                samplerState.magFilter = SamplerFilter::Linear;
                samplerState.minFilter = SamplerFilter::Linear;
                samplerState.mipFilter = mipFilter;
                samplerState.lodBias = samplers.mipmapBias;
            } break;
            case RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC: {
                samplerState.magFilter = SamplerFilter::Nearest;
                samplerState.minFilter = SamplerFilter::Nearest;
                samplerState.mipFilter = mipFilter;
                samplerState.lodBias = samplers.mipmapBias;
                samplerState.useAnisotropy = true;
                samplerState.anisotropyMax = anisotropyMax;
            } break;
            case RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC: {
                samplerState.magFilter = SamplerFilter::Linear;
                samplerState.minFilter = SamplerFilter::Linear;
                samplerState.mipFilter = mipFilter;
                samplerState.lodBias = samplers.mipmapBias;
                samplerState.useAnisotropy = true;
                samplerState.anisotropyMax = anisotropyMax;

            } break;
            default: {
            }
            }
            switch (j) {
            case RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED: {
                samplerState.repeatU = SamplerRepeat::ClampToEdge;
                samplerState.repeatV = SamplerRepeat::ClampToEdge;
                samplerState.repeatW = SamplerRepeat::ClampToEdge;

            } break;
            case RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED: {
                samplerState.repeatU = SamplerRepeat::Repeat;
                samplerState.repeatV = SamplerRepeat::Repeat;
                samplerState.repeatW = SamplerRepeat::Repeat;
            } break;
            case RSE::CANVAS_ITEM_TEXTURE_REPEAT_MIRROR: {
                samplerState.repeatU = SamplerRepeat::MirroredRepeat;
                samplerState.repeatV = SamplerRepeat::MirroredRepeat;
                samplerState.repeatW = SamplerRepeat::MirroredRepeat;
            } break;
            default: {
            }
            }

            samplers.rids[i][j] = m_Device.SamplerCreate(samplerState);
        }
    }

    return samplers;
}

void MaterialStorage::SamplersRdFree(Samplers &samplers) const {
    for (int i = RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST; i < RSE::CANVAS_ITEM_TEXTURE_FILTER_MAX; i++) {
        for (int j = RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED; j < RSE::CANVAS_ITEM_TEXTURE_REPEAT_MAX; j++) {
            if (samplers.rids[i][j].IsValid()) {
                m_Device.FreeRid(samplers.rids[i][j]);
                samplers.rids[i][j] = SamplerId();
            }
        }
    }
}

void MaterialStorage::MaterialSetDataRequestFunction(ShaderType shaderType,
                                                     MaterialStorage::MaterialDataRequestFunction function) {
    RUNIC_ERR_FAIL_INDEX(shaderType, SHADER_TYPE_MAX);
    m_MaterialDataRequestFunc[shaderType] = function;
}

MaterialStorage::MaterialDataRequestFunction MaterialStorage::MaterialGetDataRequestFunction(ShaderType shaderType) {
    RUNIC_ERR_FAIL_INDEX_V(shaderType, SHADER_TYPE_MAX, nullptr);
    return m_MaterialDataRequestFunc[shaderType];
}

// RenderingServer::global_shader_uniform_type_get_shader_datatype (rendering_server.cpp).
ShaderLanguage::DataType
MaterialStorage::GlobalShaderUniformTypeGetShaderDatatype(RSE::GlobalShaderParameterType type) {
    switch (type) {
    case RSE::GLOBAL_VAR_TYPE_BOOL:
        return ShaderLanguage::TYPE_BOOL;
    case RSE::GLOBAL_VAR_TYPE_BVEC2:
        return ShaderLanguage::TYPE_BVEC2;
    case RSE::GLOBAL_VAR_TYPE_BVEC3:
        return ShaderLanguage::TYPE_BVEC3;
    case RSE::GLOBAL_VAR_TYPE_BVEC4:
        return ShaderLanguage::TYPE_BVEC4;
    case RSE::GLOBAL_VAR_TYPE_INT:
        return ShaderLanguage::TYPE_INT;
    case RSE::GLOBAL_VAR_TYPE_IVEC2:
        return ShaderLanguage::TYPE_IVEC2;
    case RSE::GLOBAL_VAR_TYPE_IVEC3:
        return ShaderLanguage::TYPE_IVEC3;
    case RSE::GLOBAL_VAR_TYPE_IVEC4:
        return ShaderLanguage::TYPE_IVEC4;
    case RSE::GLOBAL_VAR_TYPE_RECT2I:
        return ShaderLanguage::TYPE_IVEC4;
    case RSE::GLOBAL_VAR_TYPE_UINT:
        return ShaderLanguage::TYPE_UINT;
    case RSE::GLOBAL_VAR_TYPE_UVEC2:
        return ShaderLanguage::TYPE_UVEC2;
    case RSE::GLOBAL_VAR_TYPE_UVEC3:
        return ShaderLanguage::TYPE_UVEC3;
    case RSE::GLOBAL_VAR_TYPE_UVEC4:
        return ShaderLanguage::TYPE_UVEC4;
    case RSE::GLOBAL_VAR_TYPE_FLOAT:
        return ShaderLanguage::TYPE_FLOAT;
    case RSE::GLOBAL_VAR_TYPE_VEC2:
        return ShaderLanguage::TYPE_VEC2;
    case RSE::GLOBAL_VAR_TYPE_VEC3:
        return ShaderLanguage::TYPE_VEC3;
    case RSE::GLOBAL_VAR_TYPE_VEC4:
        return ShaderLanguage::TYPE_VEC4;
    case RSE::GLOBAL_VAR_TYPE_COLOR:
        return ShaderLanguage::TYPE_VEC4;
    case RSE::GLOBAL_VAR_TYPE_RECT2:
        return ShaderLanguage::TYPE_VEC4;
    case RSE::GLOBAL_VAR_TYPE_MAT2:
        return ShaderLanguage::TYPE_MAT2;
    case RSE::GLOBAL_VAR_TYPE_MAT3:
        return ShaderLanguage::TYPE_MAT3;
    case RSE::GLOBAL_VAR_TYPE_MAT4:
        return ShaderLanguage::TYPE_MAT4;
    case RSE::GLOBAL_VAR_TYPE_TRANSFORM_2D:
        return ShaderLanguage::TYPE_MAT3;
    case RSE::GLOBAL_VAR_TYPE_TRANSFORM:
        return ShaderLanguage::TYPE_MAT4;
    case RSE::GLOBAL_VAR_TYPE_SAMPLER2D:
        return ShaderLanguage::TYPE_SAMPLER2D;
    case RSE::GLOBAL_VAR_TYPE_SAMPLER2DARRAY:
        return ShaderLanguage::TYPE_SAMPLER2DARRAY;
    case RSE::GLOBAL_VAR_TYPE_SAMPLER3D:
        return ShaderLanguage::TYPE_SAMPLER3D;
    case RSE::GLOBAL_VAR_TYPE_SAMPLERCUBE:
        return ShaderLanguage::TYPE_SAMPLERCUBE;
    case RSE::GLOBAL_VAR_TYPE_SAMPLEREXT:
        return ShaderLanguage::TYPE_SAMPLEREXT;
    default:
        return ShaderLanguage::TYPE_MAX; // Invalid or not found.
    }
}

} // namespace Runic::Renderer::Detail
