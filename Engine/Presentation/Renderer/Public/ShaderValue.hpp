#pragma once
/**************************************************************************/
/*  variant.h                                                             */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/variant/variant.h, core/variant/variant.cpp, core/variant/variant_op.cpp, core/math/transform_2d.h, core/math/transform_3d.h; rewritten in Runic types.
// The typed shader value (RunicDocs › Godot-derived code: Godot's Variant becomes "a typed shader value for
// uniforms"): what a material parameter, a global shader parameter or an instance parameter holds. The types are
// Godot's Variant::Type, in Godot's order and with Godot's names (the instance parameters' table and the property
// lists index them); the value holds the ones a uniform takes, and Godot's conversions between them are the
// operators Godot's material storage and shading language call (bool, int and float as Godot's _to_int and _to_float,
// the vector, rect, matrix, color and RID conversions, the array conversions element by element). A string, an
// object, a dictionary, an AABB, a callable, a signal or a node path is never held: their types stay in the enum
// (Godot's shading language names OBJECT for a texture uniform, whose value is the texture's RID, as Godot's
// RenderingServer takes it). Godot's arrays are shared until written; these are values. Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Basis.hpp"
#include "Color.hpp"
#include "Math.hpp"
#include "Plane.hpp"
#include "Rect.hpp"
#include "Rect2i.hpp"
#include "Rid.hpp"
#include "SceneTypes.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace Runic::Renderer {

class ShaderValue {
  public:
    // Godot's Variant::Type.
    enum Type : std::uint8_t {
        NIL,

        // atomic types
        BOOL,
        INT,
        FLOAT,
        STRING,

        // math types
        VECTOR2,
        VECTOR2I,
        RECT2,
        RECT2I,
        VECTOR3,
        VECTOR3I,
        TRANSFORM2D,
        VECTOR4,
        VECTOR4I,
        PLANE,
        QUATERNION,
        AABB,
        BASIS,
        TRANSFORM3D,
        PROJECTION,

        // misc types
        COLOR,
        STRING_NAME,
        NODE_PATH,
        RID,
        OBJECT,
        CALLABLE,
        SIGNAL,
        DICTIONARY,
        ARRAY,

        // typed arrays
        PACKED_BYTE_ARRAY,
        PACKED_INT32_ARRAY,
        PACKED_INT64_ARRAY,
        PACKED_FLOAT32_ARRAY,
        PACKED_FLOAT64_ARRAY,
        PACKED_STRING_ARRAY,
        PACKED_VECTOR2_ARRAY,
        PACKED_VECTOR3_ARRAY,
        PACKED_COLOR_ARRAY,
        PACKED_VECTOR4_ARRAY,

        VARIANT_MAX
    };

    // Godot's Transform2D: the x and y axes, then the origin (columns[2]); the identity by default. Math has no 2D
    // transform yet (Math's ARCHITECTURE.md: it comes with the canvas); this one is the shader value's.
    struct Transform2D {
        std::array<Math::Vec2, 3> columns{Math::Vec2(1.0f, 0.0f), Math::Vec2(0.0f, 1.0f), Math::Vec2(0.0f, 0.0f)};

        Transform2D() = default;
        // Godot's Transform2D(xx, xy, yx, yy, ox, oy).
        Transform2D(float xx, float xy, float yx, float yy, float ox, float oy)
            : columns{Math::Vec2(xx, xy), Math::Vec2(yx, yy), Math::Vec2(ox, oy)} {}

        friend bool operator==(const Transform2D &, const Transform2D &) = default;
    };

    // Godot's Transform3D: a basis (its rows, as Godot keeps them) and an origin; the identity by default. The
    // Renderer's transforms are affine Math::Mat4s (SceneMath.hpp): FromMat4 and ToMat4 convert.
    struct Transform3D {
        Math::Basis basis;
        Math::Vec3 origin{0.0f};

        static Transform3D FromMat4(const Math::Mat4 &m);
        Math::Mat4 ToMat4() const;

        friend bool operator==(const Transform3D &, const Transform3D &) = default;
    };

    // Godot's Array of values.
    using Array = std::vector<ShaderValue>;

    // NIL.
    ShaderValue() = default;
    // A string is never held: without this, text would become a bool.
    ShaderValue(const char *) = delete;

    ShaderValue(bool value) : m_Value(value) {}
    // Godot's INT is 64-bit: every integer becomes one.
    ShaderValue(std::int32_t value) : m_Value(std::int64_t(value)) {}
    ShaderValue(std::uint32_t value) : m_Value(std::int64_t(value)) {}
    ShaderValue(std::int64_t value) : m_Value(value) {}
    // Godot's FLOAT is a double.
    ShaderValue(float value) : m_Value(double(value)) {}
    ShaderValue(double value) : m_Value(value) {}
    ShaderValue(const Math::Vec2 &value) : m_Value(value) {}
    ShaderValue(const Math::IVec2 &value) : m_Value(value) {}
    ShaderValue(const Math::Rect &value) : m_Value(value) {}
    ShaderValue(const Math::Rect2i &value) : m_Value(value) {}
    ShaderValue(const Math::Vec3 &value) : m_Value(value) {}
    ShaderValue(const Math::IVec3 &value) : m_Value(value) {}
    ShaderValue(const Transform2D &value) : m_Value(value) {}
    ShaderValue(const Math::Vec4 &value) : m_Value(value) {}
    ShaderValue(const Math::IVec4 &value) : m_Value(value) {}
    ShaderValue(const Math::Plane &value) : m_Value(value) {}
    ShaderValue(const Math::Quat &value) : m_Value(value) {}
    ShaderValue(const Math::Basis &value) : m_Value(value) {}
    ShaderValue(const Transform3D &value) : m_Value(value) {}
    // A Math::Mat4 is Godot's Projection (the same columns); a transform is a Transform3D.
    ShaderValue(const Math::Mat4 &value) : m_Value(Projection{value}) {}
    ShaderValue(const Color &value) : m_Value(value) {}
    ShaderValue(Core::Rid value) : m_Value(value) {}
    // A texture of the scene renderer, by its RID (Godot's RenderingServer takes a texture's RID).
    ShaderValue(Texture2DId value) : m_Value(Core::Rid::FromUint64(value.value)) {}
    ShaderValue(TextureLayeredId value) : m_Value(Core::Rid::FromUint64(value.value)) {}
    ShaderValue(Texture3DId value) : m_Value(Core::Rid::FromUint64(value.value)) {}
    ShaderValue(Array value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<std::uint8_t> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<std::int32_t> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<std::int64_t> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<float> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<double> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<Math::Vec2> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<Math::Vec3> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<Color> value) : m_Value(std::move(value)) {}
    ShaderValue(std::vector<Math::Vec4> value) : m_Value(std::move(value)) {}

    Type GetType() const;
    static std::string GetTypeName(Type type);

    // Variant::construct with no arguments: the type's default value (zero, empty, the identity, opaque black). A
    // type the value never holds gives NIL.
    static ShaderValue Construct(Type type);

    bool IsNum() const { return GetType() == INT || GetType() == FLOAT; }
    bool IsArray() const { return GetType() >= ARRAY; }
    bool IsZero() const;

    // The value as it is held, when it is of type T (bool, std::int64_t, double, the Math types, Transform2D,
    // Transform3D, Math::Mat4 for a projection, Color, Core::Rid, Array, the std::vectors of the packed arrays).
    template <typename T> const T *GetIf() const;

    // Godot's conversion operators.
    bool ToBool() const { return !IsZero(); } // booleanize
    template <typename T> T ToInt() const;    // _to_int
    template <typename T> T ToFloat() const;  // _to_float
    Math::Vec2 ToVector2() const;
    Math::IVec2 ToVector2i() const;
    Math::Rect ToRect2() const;
    Math::Rect2i ToRect2i() const;
    Math::Vec3 ToVector3() const;
    Math::IVec3 ToVector3i() const;
    Math::Vec4 ToVector4() const;
    Math::IVec4 ToVector4i() const;
    Math::Plane ToPlane() const;
    Math::Basis ToBasis() const;
    Transform3D ToTransform3D() const;
    Math::Mat4 ToProjection() const;
    Transform2D ToTransform2D() const;
    Color ToColor() const;
    Core::Rid ToRid() const;
    Array ToArray() const;
    std::vector<std::int32_t> ToPackedInt32Array() const;
    std::vector<float> ToPackedFloat32Array() const;

    friend bool operator==(const ShaderValue &, const ShaderValue &) = default;

  private:
    // Godot's Projection: its four columns, as a Math::Mat4 keeps them.
    struct Projection {
        Math::Mat4 matrix{1.0f};
        friend bool operator==(const Projection &, const Projection &) = default;
    };

    std::variant<std::monostate, bool, std::int64_t, double, Math::Vec2, Math::IVec2, Math::Rect, Math::Rect2i,
                 Math::Vec3, Math::IVec3, Transform2D, Math::Vec4, Math::IVec4, Math::Plane, Math::Quat, Math::Basis,
                 Transform3D, Projection, Color, Core::Rid, Array, std::vector<std::uint8_t>, std::vector<std::int32_t>,
                 std::vector<std::int64_t>, std::vector<float>, std::vector<double>, std::vector<Math::Vec2>,
                 std::vector<Math::Vec3>, std::vector<Color>, std::vector<Math::Vec4>>
        m_Value;
};

template <typename T> const T *ShaderValue::GetIf() const {
    if constexpr (std::is_same_v<T, Math::Mat4>) {
        const Projection *projection = std::get_if<Projection>(&m_Value);
        return projection ? &projection->matrix : nullptr;
    } else {
        return std::get_if<T>(&m_Value);
    }
}

template <typename T> T ShaderValue::ToInt() const {
    switch (GetType()) {
    case NIL:
        return 0;
    case BOOL:
        return std::get<bool>(m_Value) ? 1 : 0;
    case INT:
        return T(std::get<std::int64_t>(m_Value));
    case FLOAT:
        return T(std::get<double>(m_Value));
    default: {
        return 0;
    }
    }
}

template <typename T> T ShaderValue::ToFloat() const {
    switch (GetType()) {
    case NIL:
        return 0;
    case BOOL:
        return std::get<bool>(m_Value) ? 1 : 0;
    case INT:
        return T(std::get<std::int64_t>(m_Value));
    case FLOAT:
        return T(std::get<double>(m_Value));
    default: {
        return 0;
    }
    }
}

} // namespace Runic::Renderer
