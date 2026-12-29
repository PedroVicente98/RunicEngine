/**************************************************************************/
/*  variant.cpp                                                           */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/variant/variant.cpp, core/variant/variant.h, core/math/projection.cpp; rewritten in Runic types.
// The typed shader value's types and Godot's conversions between them (ShaderValue.hpp).

#include "ShaderValue.hpp"

#include <iterator>
#include <type_traits>

namespace Runic::Renderer {

namespace {

// The type of each alternative the value holds, in the order of its std::variant.
constexpr ShaderValue::Type kTypeOfAlternative[] = {
    ShaderValue::NIL,
    ShaderValue::BOOL,
    ShaderValue::INT,
    ShaderValue::FLOAT,
    ShaderValue::VECTOR2,
    ShaderValue::VECTOR2I,
    ShaderValue::RECT2,
    ShaderValue::RECT2I,
    ShaderValue::VECTOR3,
    ShaderValue::VECTOR3I,
    ShaderValue::TRANSFORM2D,
    ShaderValue::VECTOR4,
    ShaderValue::VECTOR4I,
    ShaderValue::PLANE,
    ShaderValue::QUATERNION,
    ShaderValue::BASIS,
    ShaderValue::TRANSFORM3D,
    ShaderValue::PROJECTION,
    ShaderValue::COLOR,
    ShaderValue::RID,
    ShaderValue::ARRAY,
    ShaderValue::PACKED_BYTE_ARRAY,
    ShaderValue::PACKED_INT32_ARRAY,
    ShaderValue::PACKED_INT64_ARRAY,
    ShaderValue::PACKED_FLOAT32_ARRAY,
    ShaderValue::PACKED_FLOAT64_ARRAY,
    ShaderValue::PACKED_VECTOR2_ARRAY,
    ShaderValue::PACKED_VECTOR3_ARRAY,
    ShaderValue::PACKED_COLOR_ARRAY,
    ShaderValue::PACKED_VECTOR4_ARRAY,
};

// Godot's Plane(): a zero normal (Math::Plane's default normal points up).
const Math::Plane kZeroPlane{Math::Vec3(0.0f), 0.0f};

// Godot's Transform3D(Basis, Vector3()).
ShaderValue::Transform3D FromBasis(const Math::Basis &basis) { return {basis, Math::Vec3(0.0f)}; }

// Variant's TRANSFORM2D to Transform3D: the 2D axes in the basis's x and y, the origin's x and y.
ShaderValue::Transform3D FromTransform2D(const ShaderValue::Transform2D &t) {
    ShaderValue::Transform3D m;
    m.basis.rows[0][0] = t.columns[0][0];
    m.basis.rows[1][0] = t.columns[0][1];
    m.basis.rows[0][1] = t.columns[1][0];
    m.basis.rows[1][1] = t.columns[1][1];
    m.origin[0] = t.columns[2][0];
    m.origin[1] = t.columns[2][1];
    return m;
}

// Godot's Projection(const Transform3D &).
Math::Mat4 ProjectionFromTransform(const ShaderValue::Transform3D &tr) {
    Math::Mat4 m(1.0f);
    m[0][0] = tr.basis.rows[0][0];
    m[0][1] = tr.basis.rows[1][0];
    m[0][2] = tr.basis.rows[2][0];
    m[0][3] = 0.0f;
    m[1][0] = tr.basis.rows[0][1];
    m[1][1] = tr.basis.rows[1][1];
    m[1][2] = tr.basis.rows[2][1];
    m[1][3] = 0.0f;
    m[2][0] = tr.basis.rows[0][2];
    m[2][1] = tr.basis.rows[1][2];
    m[2][2] = tr.basis.rows[2][2];
    m[2][3] = 0.0f;
    m[3][0] = tr.origin.x;
    m[3][1] = tr.origin.y;
    m[3][2] = tr.origin.z;
    m[3][3] = 1.0f;
    return m;
}

// Godot's Projection::operator Transform3D.
ShaderValue::Transform3D TransformFromProjection(const Math::Mat4 &m) {
    ShaderValue::Transform3D tr;

    tr.basis.rows[0][0] = m[0][0];
    tr.basis.rows[1][0] = m[0][1];
    tr.basis.rows[2][0] = m[0][2];

    tr.basis.rows[0][1] = m[1][0];
    tr.basis.rows[1][1] = m[1][1];
    tr.basis.rows[2][1] = m[1][2];

    tr.basis.rows[0][2] = m[2][0];
    tr.basis.rows[1][2] = m[2][1];
    tr.basis.rows[2][2] = m[2][2];

    tr.origin.x = m[3][0];
    tr.origin.y = m[3][1];
    tr.origin.z = m[3][2];

    return tr;
}

} // namespace

ShaderValue::Transform3D ShaderValue::Transform3D::FromMat4(const Math::Mat4 &m) {
    Transform3D t;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            t.basis.rows[r][c] = m[c][r];
        }
    }
    t.origin = Math::Vec3(m[3]);
    return t;
}

Math::Mat4 ShaderValue::Transform3D::ToMat4() const { return ProjectionFromTransform(*this); }

ShaderValue::Type ShaderValue::GetType() const {
    static_assert(std::size(kTypeOfAlternative) == std::variant_size_v<decltype(m_Value)>,
                  "every alternative the value holds has its type");
    return kTypeOfAlternative[m_Value.index()];
}

std::string ShaderValue::GetTypeName(Type type) {
    switch (type) {
    case NIL: {
        return "Nil";
    }

    // Atomic types.
    case BOOL: {
        return "bool";
    }
    case INT: {
        return "int";
    }
    case FLOAT: {
        return "float";
    }
    case STRING: {
        return "String";
    }

    // Math types.
    case VECTOR2: {
        return "Vector2";
    }
    case VECTOR2I: {
        return "Vector2i";
    }
    case RECT2: {
        return "Rect2";
    }
    case RECT2I: {
        return "Rect2i";
    }
    case TRANSFORM2D: {
        return "Transform2D";
    }
    case VECTOR3: {
        return "Vector3";
    }
    case VECTOR3I: {
        return "Vector3i";
    }
    case VECTOR4: {
        return "Vector4";
    }
    case VECTOR4I: {
        return "Vector4i";
    }
    case PLANE: {
        return "Plane";
    }
    case AABB: {
        return "AABB";
    }
    case QUATERNION: {
        return "Quaternion";
    }
    case BASIS: {
        return "Basis";
    }
    case TRANSFORM3D: {
        return "Transform3D";
    }
    case PROJECTION: {
        return "Projection";
    }

    // Miscellaneous types.
    case COLOR: {
        return "Color";
    }
    case RID: {
        return "RID";
    }
    case OBJECT: {
        return "Object";
    }
    case CALLABLE: {
        return "Callable";
    }
    case SIGNAL: {
        return "Signal";
    }
    case STRING_NAME: {
        return "StringName";
    }
    case NODE_PATH: {
        return "NodePath";
    }
    case DICTIONARY: {
        return "Dictionary";
    }
    case ARRAY: {
        return "Array";
    }

    // Arrays.
    case PACKED_BYTE_ARRAY: {
        return "PackedByteArray";
    }
    case PACKED_INT32_ARRAY: {
        return "PackedInt32Array";
    }
    case PACKED_INT64_ARRAY: {
        return "PackedInt64Array";
    }
    case PACKED_FLOAT32_ARRAY: {
        return "PackedFloat32Array";
    }
    case PACKED_FLOAT64_ARRAY: {
        return "PackedFloat64Array";
    }
    case PACKED_STRING_ARRAY: {
        return "PackedStringArray";
    }
    case PACKED_VECTOR2_ARRAY: {
        return "PackedVector2Array";
    }
    case PACKED_VECTOR3_ARRAY: {
        return "PackedVector3Array";
    }
    case PACKED_COLOR_ARRAY: {
        return "PackedColorArray";
    }
    case PACKED_VECTOR4_ARRAY: {
        return "PackedVector4Array";
    }
    default: {
    }
    }

    return "";
}

ShaderValue ShaderValue::Construct(Type type) {
    switch (type) {
    case BOOL:
        return ShaderValue(false);
    case INT:
        return ShaderValue(std::int64_t(0));
    case FLOAT:
        return ShaderValue(0.0);
    case VECTOR2:
        return ShaderValue(Math::Vec2(0.0f));
    case VECTOR2I:
        return ShaderValue(Math::IVec2(0));
    case RECT2:
        return ShaderValue(Math::Rect());
    case RECT2I:
        return ShaderValue(Math::Rect2i());
    case VECTOR3:
        return ShaderValue(Math::Vec3(0.0f));
    case VECTOR3I:
        return ShaderValue(Math::IVec3(0));
    case TRANSFORM2D:
        return ShaderValue(Transform2D());
    case VECTOR4:
        return ShaderValue(Math::Vec4(0.0f));
    case VECTOR4I:
        return ShaderValue(Math::IVec4(0));
    case PLANE:
        return ShaderValue(kZeroPlane);
    case QUATERNION:
        return ShaderValue(Math::IdentityQuat());
    case BASIS:
        return ShaderValue(Math::Basis());
    case TRANSFORM3D:
        return ShaderValue(Transform3D());
    case PROJECTION:
        return ShaderValue(Math::IdentityMat4());
    case COLOR:
        return ShaderValue(Color());
    case RID:
        return ShaderValue(Core::Rid());
    case ARRAY:
        return ShaderValue(Array());
    case PACKED_BYTE_ARRAY:
        return ShaderValue(std::vector<std::uint8_t>());
    case PACKED_INT32_ARRAY:
        return ShaderValue(std::vector<std::int32_t>());
    case PACKED_INT64_ARRAY:
        return ShaderValue(std::vector<std::int64_t>());
    case PACKED_FLOAT32_ARRAY:
        return ShaderValue(std::vector<float>());
    case PACKED_FLOAT64_ARRAY:
        return ShaderValue(std::vector<double>());
    case PACKED_VECTOR2_ARRAY:
        return ShaderValue(std::vector<Math::Vec2>());
    case PACKED_VECTOR3_ARRAY:
        return ShaderValue(std::vector<Math::Vec3>());
    case PACKED_COLOR_ARRAY:
        return ShaderValue(std::vector<Color>());
    case PACKED_VECTOR4_ARRAY:
        return ShaderValue(std::vector<Math::Vec4>());
    default:
        return ShaderValue();
    }
}

bool ShaderValue::IsZero() const {
    switch (GetType()) {
    case NIL: {
        return true;
    }

    // Atomic types.
    case BOOL: {
        return !std::get<bool>(m_Value);
    }
    case INT: {
        return std::get<std::int64_t>(m_Value) == 0;
    }
    case FLOAT: {
        return std::get<double>(m_Value) == 0;
    }

    // Math types.
    case VECTOR2: {
        return std::get<Math::Vec2>(m_Value) == Math::Vec2(0.0f);
    }
    case VECTOR2I: {
        return std::get<Math::IVec2>(m_Value) == Math::IVec2(0);
    }
    case RECT2: {
        return std::get<Math::Rect>(m_Value) == Math::Rect();
    }
    case RECT2I: {
        return std::get<Math::Rect2i>(m_Value) == Math::Rect2i();
    }
    case TRANSFORM2D: {
        return std::get<Transform2D>(m_Value) == Transform2D();
    }
    case VECTOR3: {
        return std::get<Math::Vec3>(m_Value) == Math::Vec3(0.0f);
    }
    case VECTOR3I: {
        return std::get<Math::IVec3>(m_Value) == Math::IVec3(0);
    }
    case VECTOR4: {
        return std::get<Math::Vec4>(m_Value) == Math::Vec4(0.0f);
    }
    case VECTOR4I: {
        return std::get<Math::IVec4>(m_Value) == Math::IVec4(0);
    }
    case PLANE: {
        return std::get<Math::Plane>(m_Value) == kZeroPlane;
    }
    case QUATERNION: {
        return std::get<Math::Quat>(m_Value) == Math::IdentityQuat();
    }
    case BASIS: {
        return std::get<Math::Basis>(m_Value) == Math::Basis();
    }
    case TRANSFORM3D: {
        return std::get<Transform3D>(m_Value) == Transform3D();
    }
    case PROJECTION: {
        return std::get<Projection>(m_Value) == Projection();
    }

    // Miscellaneous types.
    case COLOR: {
        return std::get<Color>(m_Value) == Color();
    }
    case RID: {
        return std::get<Core::Rid>(m_Value) == Core::Rid();
    }
    case ARRAY: {
        return std::get<Array>(m_Value).empty();
    }

    // Arrays.
    case PACKED_BYTE_ARRAY: {
        return std::get<std::vector<std::uint8_t>>(m_Value).empty();
    }
    case PACKED_INT32_ARRAY: {
        return std::get<std::vector<std::int32_t>>(m_Value).empty();
    }
    case PACKED_INT64_ARRAY: {
        return std::get<std::vector<std::int64_t>>(m_Value).empty();
    }
    case PACKED_FLOAT32_ARRAY: {
        return std::get<std::vector<float>>(m_Value).empty();
    }
    case PACKED_FLOAT64_ARRAY: {
        return std::get<std::vector<double>>(m_Value).empty();
    }
    case PACKED_VECTOR2_ARRAY: {
        return std::get<std::vector<Math::Vec2>>(m_Value).empty();
    }
    case PACKED_VECTOR3_ARRAY: {
        return std::get<std::vector<Math::Vec3>>(m_Value).empty();
    }
    case PACKED_COLOR_ARRAY: {
        return std::get<std::vector<Color>>(m_Value).empty();
    }
    case PACKED_VECTOR4_ARRAY: {
        return std::get<std::vector<Math::Vec4>>(m_Value).empty();
    }
    default: {
    }
    }

    return false;
}

Math::Vec2 ShaderValue::ToVector2() const {
    switch (GetType()) {
    case VECTOR2:
        return std::get<Math::Vec2>(m_Value);
    case VECTOR2I:
        return Math::Vec2(std::get<Math::IVec2>(m_Value));
    case VECTOR3:
        return Math::Vec2(std::get<Math::Vec3>(m_Value));
    case VECTOR3I:
        return Math::Vec2(Math::IVec2(std::get<Math::IVec3>(m_Value)));
    case VECTOR4:
        return Math::Vec2(std::get<Math::Vec4>(m_Value));
    case VECTOR4I:
        return Math::Vec2(Math::IVec2(std::get<Math::IVec4>(m_Value)));
    default:
        return Math::Vec2(0.0f);
    }
}

// Godot goes through a Vector2 (float) for every type but VECTOR2I; a float becomes an int by truncation.
Math::IVec2 ShaderValue::ToVector2i() const {
    if (GetType() == VECTOR2I) {
        return std::get<Math::IVec2>(m_Value);
    }
    if (GetType() == VECTOR2 || GetType() == VECTOR3 || GetType() == VECTOR3I || GetType() == VECTOR4 ||
        GetType() == VECTOR4I) {
        return Math::IVec2(ToVector2());
    }
    return Math::IVec2(0);
}

Math::Rect ShaderValue::ToRect2() const {
    switch (GetType()) {
    case RECT2:
        return std::get<Math::Rect>(m_Value);
    case RECT2I: {
        const Math::Rect2i &r = std::get<Math::Rect2i>(m_Value);
        return Math::Rect{Math::Vec2(r.position), Math::Vec2(r.size)};
    }
    default:
        return Math::Rect();
    }
}

Math::Rect2i ShaderValue::ToRect2i() const {
    switch (GetType()) {
    case RECT2I:
        return std::get<Math::Rect2i>(m_Value);
    case RECT2: {
        const Math::Rect &r = std::get<Math::Rect>(m_Value);
        return Math::Rect2i{Math::IVec2(r.position), Math::IVec2(r.size)};
    }
    default:
        return Math::Rect2i();
    }
}

Math::Vec3 ShaderValue::ToVector3() const {
    switch (GetType()) {
    case VECTOR3:
        return std::get<Math::Vec3>(m_Value);
    case VECTOR3I:
        return Math::Vec3(std::get<Math::IVec3>(m_Value));
    case VECTOR2:
        return Math::Vec3(std::get<Math::Vec2>(m_Value), 0.0f);
    case VECTOR2I:
        return Math::Vec3(Math::Vec2(std::get<Math::IVec2>(m_Value)), 0.0f);
    case VECTOR4:
        return Math::Vec3(std::get<Math::Vec4>(m_Value));
    case VECTOR4I:
        return Math::Vec3(Math::IVec3(std::get<Math::IVec4>(m_Value)));
    default:
        return Math::Vec3(0.0f);
    }
}

Math::IVec3 ShaderValue::ToVector3i() const {
    switch (GetType()) {
    case VECTOR3I:
        return std::get<Math::IVec3>(m_Value);
    case VECTOR3:
        return Math::IVec3(std::get<Math::Vec3>(m_Value));
    case VECTOR2:
        return Math::IVec3(Math::IVec2(std::get<Math::Vec2>(m_Value)), 0);
    case VECTOR2I:
        return Math::IVec3(std::get<Math::IVec2>(m_Value), 0);
    case VECTOR4:
        return Math::IVec3(Math::Vec3(std::get<Math::Vec4>(m_Value)));
    case VECTOR4I:
        return Math::IVec3(std::get<Math::IVec4>(m_Value));
    default:
        return Math::IVec3(0);
    }
}

Math::Vec4 ShaderValue::ToVector4() const {
    switch (GetType()) {
    case VECTOR4:
        return std::get<Math::Vec4>(m_Value);
    case VECTOR4I:
        return Math::Vec4(std::get<Math::IVec4>(m_Value));
    case VECTOR2:
        return Math::Vec4(std::get<Math::Vec2>(m_Value), 0.0f, 0.0f);
    case VECTOR2I:
        return Math::Vec4(Math::Vec2(std::get<Math::IVec2>(m_Value)), 0.0f, 0.0f);
    case VECTOR3:
        return Math::Vec4(std::get<Math::Vec3>(m_Value), 0.0f);
    case VECTOR3I:
        return Math::Vec4(Math::Vec3(std::get<Math::IVec3>(m_Value)), 0.0f);
    default:
        return Math::Vec4(0.0f);
    }
}

Math::IVec4 ShaderValue::ToVector4i() const {
    switch (GetType()) {
    case VECTOR4I:
        return std::get<Math::IVec4>(m_Value);
    case VECTOR4:
        return Math::IVec4(std::get<Math::Vec4>(m_Value));
    case VECTOR2:
        return Math::IVec4(Math::IVec2(std::get<Math::Vec2>(m_Value)), 0, 0);
    case VECTOR2I:
        return Math::IVec4(std::get<Math::IVec2>(m_Value), 0, 0);
    case VECTOR3:
        return Math::IVec4(Math::IVec3(std::get<Math::Vec3>(m_Value)), 0);
    case VECTOR3I:
        return Math::IVec4(std::get<Math::IVec3>(m_Value), 0);
    default:
        return Math::IVec4(0);
    }
}

Math::Plane ShaderValue::ToPlane() const {
    if (GetType() == PLANE) {
        return std::get<Math::Plane>(m_Value);
    } else {
        return kZeroPlane;
    }
}

Math::Basis ShaderValue::ToBasis() const {
    switch (GetType()) {
    case BASIS:
        return std::get<Math::Basis>(m_Value);
    case QUATERNION:
        return Math::Basis::FromQuat(std::get<Math::Quat>(m_Value));
    case TRANSFORM3D: // unexposed in Variant::can_convert?
        return std::get<Transform3D>(m_Value).basis;
    default:
        return Math::Basis();
    }
}

ShaderValue::Transform3D ShaderValue::ToTransform3D() const {
    switch (GetType()) {
    case TRANSFORM3D:
        return std::get<Transform3D>(m_Value);
    case BASIS:
        return FromBasis(std::get<Math::Basis>(m_Value));
    case QUATERNION:
        return FromBasis(Math::Basis::FromQuat(std::get<Math::Quat>(m_Value)));
    case TRANSFORM2D:
        return FromTransform2D(std::get<Transform2D>(m_Value));
    case PROJECTION:
        return TransformFromProjection(std::get<Projection>(m_Value).matrix);
    default:
        return Transform3D();
    }
}

Math::Mat4 ShaderValue::ToProjection() const {
    switch (GetType()) {
    case TRANSFORM3D:
        return ProjectionFromTransform(std::get<Transform3D>(m_Value));
    case BASIS:
        return ProjectionFromTransform(FromBasis(std::get<Math::Basis>(m_Value)));
    case QUATERNION:
        return ProjectionFromTransform(FromBasis(Math::Basis::FromQuat(std::get<Math::Quat>(m_Value))));
    case TRANSFORM2D:
        return ProjectionFromTransform(FromTransform2D(std::get<Transform2D>(m_Value)));
    case PROJECTION:
        return std::get<Projection>(m_Value).matrix;
    default:
        return Math::IdentityMat4();
    }
}

ShaderValue::Transform2D ShaderValue::ToTransform2D() const {
    if (GetType() == TRANSFORM2D) {
        return std::get<Transform2D>(m_Value);
    } else if (GetType() == TRANSFORM3D) {
        const Transform3D &t = std::get<Transform3D>(m_Value);
        Transform2D m;
        m.columns[0][0] = t.basis.rows[0][0];
        m.columns[0][1] = t.basis.rows[1][0];
        m.columns[1][0] = t.basis.rows[0][1];
        m.columns[1][1] = t.basis.rows[1][1];
        m.columns[2][0] = t.origin[0];
        m.columns[2][1] = t.origin[1];
        return m;
    } else {
        return Transform2D();
    }
}

Color ShaderValue::ToColor() const {
    if (GetType() == COLOR) {
        return std::get<Color>(m_Value);
    } else if (GetType() == INT) {
        return Color::Hex(std::uint32_t(ToInt<int>()));
    } else {
        return Color();
    }
}

Core::Rid ShaderValue::ToRid() const {
    if (GetType() == RID) {
        return std::get<Core::Rid>(m_Value);
    } else {
        return Core::Rid();
    }
}

// Godot's _convert_array_from_variant: each element of whichever array is held, through a value of its type.
ShaderValue::Array ShaderValue::ToArray() const {
    if (GetType() == ARRAY) {
        return std::get<Array>(m_Value);
    }
    Array result;
    std::visit(
        [&result](const auto &held) {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<Held, std::vector<std::uint8_t>> ||
                          std::is_same_v<Held, std::vector<std::int32_t>> ||
                          std::is_same_v<Held, std::vector<std::int64_t>>) {
                for (const auto element : held) {
                    result.push_back(ShaderValue(std::int64_t(element)));
                }
            } else if constexpr (std::is_same_v<Held, std::vector<float>> ||
                                 std::is_same_v<Held, std::vector<double>>) {
                for (const auto element : held) {
                    result.push_back(ShaderValue(double(element)));
                }
            } else if constexpr (std::is_same_v<Held, std::vector<Math::Vec2>> ||
                                 std::is_same_v<Held, std::vector<Math::Vec3>> ||
                                 std::is_same_v<Held, std::vector<Color>> ||
                                 std::is_same_v<Held, std::vector<Math::Vec4>>) {
                for (const auto &element : held) {
                    result.push_back(ShaderValue(element));
                }
            }
        },
        m_Value);
    return result;
}

std::vector<std::int32_t> ShaderValue::ToPackedInt32Array() const {
    if (GetType() == PACKED_INT32_ARRAY) {
        return std::get<std::vector<std::int32_t>>(m_Value);
    }
    std::vector<std::int32_t> result;
    for (const ShaderValue &element : ToArray()) {
        result.push_back(element.ToInt<std::int32_t>());
    }
    return result;
}

std::vector<float> ShaderValue::ToPackedFloat32Array() const {
    if (GetType() == PACKED_FLOAT32_ARRAY) {
        return std::get<std::vector<float>>(m_Value);
    }
    std::vector<float> result;
    for (const ShaderValue &element : ToArray()) {
        result.push_back(element.ToFloat<float>());
    }
    return result;
}

} // namespace Runic::Renderer
