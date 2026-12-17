#pragma once

// The presenter's meshes (REN-5): a unit mesh per shape kind, a capsule's mesh per diameter and height, and the
// transform that places a shape instance inside its render cell. Runic's own code, not derived from Godot. Every
// triangle winds clockwise seen from outside: Godot's front faces.

#include <cstdint>
#include <vector>

#include "Math.hpp"
#include "RenderData/ShapeInstances.hpp"

namespace Runic::Renderer::Detail {

struct ShapeMeshArrays {
    std::vector<Math::Vec3> positions;
    std::vector<Math::Vec3> normals;
    std::vector<std::uint32_t> indices;
};

// The unit mesh of a kind, centered on its origin: a box of side 1, a sphere and a cylinder of diameter 1 (the
// cylinder 1 tall). A capsule has no unit mesh: CapsuleMesh.
ShapeMeshArrays UnitShapeMesh(::Runic::RenderData::ShapeKind kind);

// A capsule of this diameter and full height (never less than the diameter), centered on its origin, along y.
ShapeMeshArrays CapsuleMesh(float diameter, float height);

// Where a shape's mesh goes inside its cell: its offset, its rotation, its size as the unit mesh's scale; a capsule's
// mesh is made at its size, so only a depth other than its diameter scales it.
Math::Mat4 ShapeTransform(const ::Runic::RenderData::ShapeInstance &shape);

} // namespace Runic::Renderer::Detail
