#pragma once
/**************************************************************************/
/*  variant_converters.h                                                  */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/variant_converters.h; rewritten in Runic types.
// Godot's std140 converters: a shader value written as a uniform buffer's floats or ints (a vector's components, a
// Basis's columns padded to four, a Transform2D's and a Transform3D's columns, a Projection's), the compatibility
// conversions to a vector (a quaternion, plane, rect or color as four numbers, an array's first numbers) and an array
// of values flattened to numbers. Godot's AXIS_COUNT is a GLM vector's length(); its Vector<P> a std::vector<P>.
// Contract: ARCHITECTURE.md.

#include "Assert.hpp"
#include "Math.hpp"
#include "ShaderValue.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <type_traits>
#include <vector>

namespace Runic::Renderer::Detail {

template <typename T> struct VariantConverterStd140 {
    // Generic base template for all Vector2/3/4(i) classes.
    static constexpr int Elements = T::length();

    template <typename P> static void Convert(const T &v, P *write, bool /*compact*/) {
        for (int i = 0; i < Elements; i++) {
            write[i] = v[i];
        }
    }
};

template <> struct VariantConverterStd140<float> {
    static constexpr int Elements = 1;

    template <typename P> static void Convert(float v, P *write, bool /*compact*/) { write[0] = v; }
};

template <> struct VariantConverterStd140<std::int32_t> {
    static constexpr int Elements = 1;

    template <typename P> static void Convert(std::int32_t v, P *write, bool /*compact*/) { write[0] = v; }
};

template <> struct VariantConverterStd140<std::uint32_t> {
    static constexpr int Elements = 1;

    template <typename P> static void Convert(std::uint32_t v, P *write, bool /*compact*/) { write[0] = v; }
};

template <> struct VariantConverterStd140<Math::Basis> {
    static constexpr int Elements = 9;

    template <typename P> static void Convert(const Math::Basis &v, P *write, bool compact) {
        // Basis can have compact 9 floats or std140 layout 12 floats.
        int i = 0;

        write[i++] = v.rows[0][0];
        write[i++] = v.rows[1][0];
        write[i++] = v.rows[2][0];
        if (!compact) {
            write[i++] = 0;
        }

        write[i++] = v.rows[0][1];
        write[i++] = v.rows[1][1];
        write[i++] = v.rows[2][1];
        if (!compact) {
            write[i++] = 0;
        }

        write[i++] = v.rows[0][2];
        write[i++] = v.rows[1][2];
        write[i++] = v.rows[2][2];
        if (!compact) {
            write[i++] = 0;
        }
    }
};

template <> struct VariantConverterStd140<ShaderValue::Transform2D> {
    static constexpr int Elements = 12;

    template <typename P> static void Convert(const ShaderValue::Transform2D &v, P *write, bool /*compact*/) {
        write[0] = v.columns[0][0];
        write[1] = v.columns[0][1];
        write[2] = 0;
        write[3] = 0;

        write[4] = v.columns[1][0];
        write[5] = v.columns[1][1];
        write[6] = 0;
        write[7] = 0;

        write[8] = v.columns[2][0];
        write[9] = v.columns[2][1];
        write[10] = 1;
        write[11] = 0;
    }
};

template <> struct VariantConverterStd140<ShaderValue::Transform3D> {
    static constexpr int Elements = 16;

    template <typename P> static void Convert(const ShaderValue::Transform3D &v, P *write, bool /*compact*/) {
        write[0] = v.basis.rows[0][0];
        write[1] = v.basis.rows[1][0];
        write[2] = v.basis.rows[2][0];
        write[3] = 0;

        write[4] = v.basis.rows[0][1];
        write[5] = v.basis.rows[1][1];
        write[6] = v.basis.rows[2][1];
        write[7] = 0;

        write[8] = v.basis.rows[0][2];
        write[9] = v.basis.rows[1][2];
        write[10] = v.basis.rows[2][2];
        write[11] = 0;

        write[12] = v.origin.x;
        write[13] = v.origin.y;
        write[14] = v.origin.z;
        write[15] = 1;
    }
};

// Godot's Projection: a Math::Mat4 (the same columns).
template <> struct VariantConverterStd140<Math::Mat4> {
    static constexpr int Elements = 16;

    template <typename P> static void Convert(const Math::Mat4 &v, P *write, bool /*compact*/) {
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 4; j++) {
                write[i * 4 + j] = v[i][j];
            }
        }
    }
};

// Godot's is_vector_type_v (a type with an AXIS_COUNT): the vectors, not the matrices GLM also gives a length().
template <typename T> inline constexpr bool kIsVectorType = false;
template <> inline constexpr bool kIsVectorType<Math::Vec2> = true;
template <> inline constexpr bool kIsVectorType<Math::Vec3> = true;
template <> inline constexpr bool kIsVectorType<Math::Vec4> = true;
template <> inline constexpr bool kIsVectorType<Math::IVec2> = true;
template <> inline constexpr bool kIsVectorType<Math::IVec3> = true;
template <> inline constexpr bool kIsVectorType<Math::IVec4> = true;

template <typename T, typename P> T ConstructVector(const std::initializer_list<P> &values) {
    T vector(typename T::value_type(0));
    int index = 0;
    for (P v : values) {
        vector[index++] = typename T::value_type(v);
        if (index >= T::length()) {
            break;
        }
    }
    return vector;
}

// A shader value as one of the types the converters write (Godot's Variant conversion operators).
template <typename T> T ShaderValueAs(const ShaderValue &value) {
    if constexpr (std::is_same_v<T, Math::Vec2>) {
        return value.ToVector2();
    } else if constexpr (std::is_same_v<T, Math::IVec2>) {
        return value.ToVector2i();
    } else if constexpr (std::is_same_v<T, Math::Vec3>) {
        return value.ToVector3();
    } else if constexpr (std::is_same_v<T, Math::IVec3>) {
        return value.ToVector3i();
    } else if constexpr (std::is_same_v<T, Math::Vec4>) {
        return value.ToVector4();
    } else if constexpr (std::is_same_v<T, Math::IVec4>) {
        return value.ToVector4i();
    } else if constexpr (std::is_same_v<T, Math::Basis>) {
        return value.ToBasis();
    } else if constexpr (std::is_same_v<T, Math::Mat4>) {
        return value.ToProjection();
    } else if constexpr (std::is_same_v<T, ShaderValue::Transform2D>) {
        return value.ToTransform2D();
    } else if constexpr (std::is_same_v<T, ShaderValue::Transform3D>) {
        return value.ToTransform3D();
    } else if constexpr (std::is_floating_point_v<T>) {
        return value.ToFloat<T>();
    } else {
        static_assert(std::is_integral_v<T>, "a type the converters write");
        return value.ToInt<T>();
    }
}

// A shader value as a packed array of P (Godot's Variant to Vector<float> and Vector<int32_t>).
template <typename P> std::vector<P> ShaderValuePacked(const ShaderValue &value) {
    if constexpr (std::is_same_v<P, float>) {
        return value.ToPackedFloat32Array();
    } else {
        static_assert(std::is_same_v<P, std::int32_t>, "Godot converts arrays to floats or 32-bit ints");
        return value.ToPackedInt32Array();
    }
}

// Compatibility converter, tries to convert certain Variant types into a Vector2/3/4(i).

template <typename T> T ConvertToVector(const ShaderValue &variant, bool linearColor = false) {
    const ShaderValue::Type type = variant.GetType();

    if (type == ShaderValue::QUATERNION) {
        const Math::Quat quat = *variant.GetIf<Math::Quat>();
        return ConstructVector<T>({quat.x, quat.y, quat.z, quat.w});
    } else if (type == ShaderValue::PLANE) {
        const Math::Plane p = variant.ToPlane();
        return ConstructVector<T>({p.normal.x, p.normal.y, p.normal.z, p.d});
    } else if (type == ShaderValue::RECT2 || type == ShaderValue::RECT2I) {
        const Math::Rect r = variant.ToRect2();
        return ConstructVector<T>({r.position.x, r.position.y, r.size.x, r.size.y});
    } else if (type == ShaderValue::COLOR) {
        Color c = variant.ToColor();
        if (linearColor) {
            c = c.SrgbToLinear();
        }
        return ConstructVector<T>({c.r, c.g, c.b, c.a});
    } else if (variant.IsArray()) {
        const ShaderValue::Array array = variant.ToArray();
        const int size = std::min(int(array.size()), int(T::length()));
        T vector(typename T::value_type(0));
        for (int i = 0; i < size; i++) {
            vector[i] = ShaderValueAs<typename T::value_type>(array[i]);
        }
        return vector;
    }

    return ShaderValueAs<T>(variant); // Default Variant conversion, covers all Vector2/3/4(i) types.
}

inline bool IsNumberArray(const ShaderValue::Array &array) {
    const int size = int(array.size());
    for (int i = 0; i < size; i++) {
        if (!array[i].IsNum()) {
            return false;
        }
    }
    return true;
}

inline bool IsConvertibleArray(ShaderValue::Type type) {
    return type == ShaderValue::ARRAY || type == ShaderValue::PACKED_VECTOR2_ARRAY ||
           type == ShaderValue::PACKED_VECTOR3_ARRAY || type == ShaderValue::PACKED_COLOR_ARRAY ||
           type == ShaderValue::PACKED_VECTOR4_ARRAY;
}

template <typename T, typename P> void ConvertItemStd140(const T &item, P *write, bool compact = false) {
    VariantConverterStd140<T>::template Convert<P>(item, write, compact);
}

template <typename T, typename P>
std::vector<P> ConvertArrayStd140(const ShaderValue &variant, [[maybe_unused]] bool linearColor = false) {
    if (IsConvertibleArray(variant.GetType())) {
        // Slow path, convert Variant arrays and some packed arrays manually into primitive types.
        const ShaderValue::Array array = variant.ToArray();
        if (IsNumberArray(array)) {
            // Already flattened and converted (or empty) array, usually coming from saved resources.
            return ShaderValuePacked<P>(variant);
        }

        const int items = int(array.size());
        constexpr int elements = VariantConverterStd140<T>::Elements;

        std::vector<P> result(std::size_t(items) * elements);
        P *write = result.data();

        for (int i = 0; i < items; i++) {
            const ShaderValue &item = array[i];
            P *offset = write + (i * elements);

            if constexpr (kIsVectorType<T>) {
                const T vec = ConvertToVector<T>(item, linearColor);
                ConvertItemStd140<T, P>(vec, offset, true);
            } else {
                ConvertItemStd140<T, P>(ShaderValueAs<T>(item), offset, true);
            }
        }
        return result;

    } else if (variant.IsArray()) {
        // Fast path, return the packed array directly.
        return ShaderValuePacked<P>(variant);
    }

    // Not an array type. Usually happens with uninitialized null shader resource parameters.
    // Just return an empty array, uniforms will be default initialized later.

    return std::vector<P>();
}

// What Godot's T{} is: zero, the identity for a matrix.
template <typename T> T DefaultValueOf() {
    if constexpr (kIsVectorType<T>) {
        return T(typename T::value_type(0));
    } else if constexpr (std::is_same_v<T, Math::Mat4>) {
        return Math::IdentityMat4();
    } else {
        return T{};
    }
}

template <typename T, typename From, typename To>
void WriteArrayStd140(const std::vector<From> &values, To *write, int arraySize, int stride) {
    constexpr int elements = VariantConverterStd140<T>::Elements;
    const int srcCount = int(values.size());
    const int dstCount = elements * arraySize;
    const int strideCount = stride * arraySize;
    const From *read = values.data();
    const T defaultValue = DefaultValueOf<T>();

    std::memset(write, 0, sizeof(To) * strideCount);

    for (int i = 0, j = 0; i < dstCount; i += elements, j += stride) {
        if (i + elements - 1 < srcCount) {
            // Only copy full items with all elements, no partial or missing data.
            for (int e = 0; e < elements; e++) {
                RUNIC_ASSERT(j + e < strideCount && i + e < srcCount);
                write[j + e] = To(read[i + e]);
            }
        } else {
            // If not enough source data was passed in, write default values.
            ConvertItemStd140(defaultValue, write + j);
        }
    }
}

} // namespace Runic::Renderer::Detail
