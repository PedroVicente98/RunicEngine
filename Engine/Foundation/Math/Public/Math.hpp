#pragma once

// The Engine's math vocabulary (MATH-1): GLM's types and the functions the Engine uses, under
// Runic names, the approved public exception (ARCHITECTURE.md › Allowed dependencies). No other
// module defines math types or calls GLM directly. A place in the world is Core's WorldPosition
// (WorldSpace.hpp), not a vector here.
//
// Conventions, pinned by Tests/ConventionTests.cpp:
// - Matrices are column-major (GLM): m[c] is column c, m[3] of an affine Mat4 is the translation,
//   and a vector is transformed as m * v. Godot-derived code that stores rows converts through
//   Basis (Basis.hpp), whose storage is rows and says so.
// - Right-handed axes with +Y up; a camera looks along its local -Z.
// - Quat is (w, x, y, z) as GLM builds it: Quat(w, x, y, z).
//
// Runic::Math defines GLM_FORCE_EXPLICIT_CTOR for every target that links it, so a 64-bit vector
// becomes a 32-bit one only through an explicit conversion.
#if !defined(GLM_FORCE_EXPLICIT_CTOR)
#error "Math.hpp needs Runic::Math's public definition GLM_FORCE_EXPLICIT_CTOR: link Runic::Math"
#endif

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Runic::Math {

// ---- Types ----------------------------------------------------------------------------------
using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;
using Quat = glm::quat;
using Mat3 = glm::mat3;
using Mat4 = glm::mat4;

using IVec2 = glm::ivec2;
using IVec3 = glm::ivec3;
using IVec4 = glm::ivec4; // Godot's Vector4i (the Renderer's shader values, REN-6)

// 64-bit forms, for work that must keep world-scale precision (authored volumes, positions in a
// region); they never mix with the 32-bit forms implicitly.
using DVec3 = glm::dvec3;
using DQuat = glm::dquat;
using DMat3 = glm::dmat3;

// ---- Constants ------------------------------------------------------------------------------
inline constexpr float kPi = glm::pi<float>();
inline constexpr float kTwoPi = glm::two_pi<float>();
inline constexpr float kHalfPi = glm::half_pi<float>();
inline constexpr float kRadiansPerDegree = kPi / 180.0f;
// The tolerance of the approximate comparisons below and of the geometry (Godot's CMP_EPSILON).
inline constexpr float kEpsilon = 0.00001f;

inline constexpr Vec3 kZero3{0.0f, 0.0f, 0.0f};
inline constexpr Vec3 kUnitX{1.0f, 0.0f, 0.0f};
inline constexpr Vec3 kUnitY{0.0f, 1.0f, 0.0f};
inline constexpr Vec3 kUnitZ{0.0f, 0.0f, 1.0f};
inline constexpr Vec3 kUp = kUnitY;
inline constexpr Vec3 kForward{0.0f, 0.0f, -1.0f}; // a camera's and a model's local front

// ---- Functions (thin forwards to GLM; the vector and matrix forms of each) -------------------
template <typename T> constexpr auto Dot(const T &a, const T &b) { return glm::dot(a, b); }
template <typename T> constexpr T Cross(const T &a, const T &b) { return glm::cross(a, b); }
template <typename T> constexpr auto Length(const T &v) { return glm::length(v); }
template <typename T> constexpr auto LengthSquared(const T &v) { return glm::dot(v, v); }
template <typename T> constexpr auto Distance(const T &a, const T &b) { return glm::distance(a, b); }
template <typename T> constexpr T Normalize(const T &v) { return glm::normalize(v); }
template <typename T> constexpr T Min(const T &a, const T &b) { return glm::min(a, b); }
template <typename T> constexpr T Max(const T &a, const T &b) { return glm::max(a, b); }
template <typename T> constexpr T Abs(const T &v) { return glm::abs(v); }
template <typename T> constexpr T Clamp(const T &v, const T &lo, const T &hi) {
    return glm::clamp(v, lo, hi);
}
template <typename T, typename S> constexpr T Lerp(const T &a, const T &b, S t) {
    return glm::mix(a, b, t);
}
template <typename T> constexpr T Transpose(const T &m) { return glm::transpose(m); }
template <typename T> constexpr T Inverse(const T &m) { return glm::inverse(m); }

// Quaternions.
inline Quat IdentityQuat() { return glm::identity<Quat>(); }
template <typename Q> constexpr Q Conjugate(const Q &q) { return glm::conjugate(q); }
inline Quat AngleAxis(float radians, const Vec3 &axis) { return glm::angleAxis(radians, axis); }
// The rotation that turns kForward to direction (unit) with up as the vertical; direction and up
// must not be parallel.
inline Quat LookRotation(const Vec3 &direction, const Vec3 &up) {
    return glm::quatLookAt(direction, up);
}
inline Quat Slerp(const Quat &a, const Quat &b, float t) { return glm::slerp(a, b, t); }
// The rotation as a matrix (GLM's mat3_cast), in the precision of the quaternion.
inline Mat3 ToMat3(const Quat &q) { return glm::mat3_cast(q); }
inline DMat3 ToMat3(const DQuat &q) { return glm::mat3_cast(q); }

// Matrices.
inline Mat4 IdentityMat4() { return Mat4(1.0f); }
// The affine matrix of a translation, a rotation and a per-axis scale: T * R * S.
Mat4 ComposeTransform(const Vec3 &translation, const Quat &rotation, const Vec3 &scale);
inline Vec3 TransformPoint(const Mat4 &m, const Vec3 &p) { return Vec3(m * Vec4(p, 1.0f)); }
inline Vec3 TransformDirection(const Mat4 &m, const Vec3 &d) { return Vec3(m * Vec4(d, 0.0f)); }

} // namespace Runic::Math

// Approximate comparison (IsEqualApprox, IsZeroApprox): derived from Godot, so in its own file with
// Godot's header; included here so every user of Math.hpp has it.
#include "Approx.hpp"
