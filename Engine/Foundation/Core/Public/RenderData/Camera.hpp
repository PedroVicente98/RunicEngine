#pragma once

#include "Math.hpp"

// The camera a RenderFrame is seen through (slice 2 decision D3): its place relative to the frame's
// origin, the way it looks, and its projection. As in Godot, a camera looks down its local -Z axis
// with +Y up; the identity rotation looks along world -Z.

namespace Runic::RenderData {

// Godot's own camera defaults.
inline constexpr float kDefaultVerticalFovDegrees = 75.0f;
inline constexpr float kDefaultVerticalFovRadians = kDefaultVerticalFovDegrees * Math::kRadiansPerDegree;
inline constexpr float kDefaultNearPlaneM = 0.05f;
inline constexpr float kDefaultFarPlaneM = 4000.0f;

struct Camera {
    Math::Vec3 position{0.0f}; // metres, relative to the frame's origin
    Math::Quat rotation = Math::IdentityQuat();
    float verticalFovRadians = kDefaultVerticalFovRadians;
    float nearPlaneM = kDefaultNearPlaneM;
    float farPlaneM = kDefaultFarPlaneM;
};

// A camera at eye that looks at target, with up as its up direction. target must differ from eye,
// and up must not be parallel to the view.
inline Camera LookAt(Math::Vec3 eye, Math::Vec3 target, Math::Vec3 up) noexcept {
    Camera camera;
    camera.position = eye;
    camera.rotation = Math::LookRotation(Math::Normalize(target - eye), up);
    return camera;
}

} // namespace Runic::RenderData
