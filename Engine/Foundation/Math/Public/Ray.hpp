#pragma once

#include "AABB.hpp"
#include "Math.hpp"
#include "Plane.hpp"

#include <optional>

namespace Runic::Math {

// A half-line: an origin and a unit direction. Distances along it are in the units of the space.
struct Ray {
    Vec3 origin{0.0f};
    Vec3 direction = kForward;

    static Ray Through(const Vec3 &from, const Vec3 &to) { return {from, Normalize(to - from)}; }
    Vec3 PointAt(float distance) const { return origin + direction * distance; }

    std::optional<RayHit> Intersect(const AABB &box) const { return box.IntersectRay(origin, direction); }
    std::optional<RayHit> Intersect(const Plane &plane) const {
        return plane.IntersectRay(origin, direction);
    }

    friend bool operator==(const Ray &, const Ray &) = default;
};

} // namespace Runic::Math
