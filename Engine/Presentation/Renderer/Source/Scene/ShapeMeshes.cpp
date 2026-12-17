// The presenter's meshes (ShapeMeshes.hpp).

#include "Scene/ShapeMeshes.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace Runic::Renderer::Detail {

namespace {

constexpr float kHalf = 0.5f;         // a unit mesh's half extent and radius
constexpr float kUnitDiameter = 1.0f; // a unit capsule's diameter and height
constexpr float kNormalLength = 1.0f; // a normal's
constexpr float kFacingUp = 1.0f;     // a disc's normal, along y
constexpr float kFacingDown = -1.0f;
constexpr float kNoDepthScale = 1.0f;        // a capsule whose depth is its diameter
constexpr std::uint32_t kRoundSegments = 24; // around a sphere, a cylinder and a capsule
constexpr std::uint32_t kSphereRings = 12;   // from pole to pole
constexpr std::uint32_t kCapRings = 6;       // from a capsule's pole to its equator
constexpr std::size_t kBoxFaces = 6;
constexpr std::size_t kFaceCorners = 4;
constexpr float kHalfTurn = Math::kTwoPi * 0.5f;
constexpr float kQuarterTurn = kHalfTurn * 0.5f;

// Builds a mesh and winds every triangle as Godot's front faces: clockwise seen from where its normals point.
class Builder {
  public:
    std::uint32_t Vertex(Math::Vec3 position, Math::Vec3 normal) {
        m_Mesh.positions.push_back(position);
        m_Mesh.normals.push_back(normal);
        return static_cast<std::uint32_t>(m_Mesh.positions.size() - 1);
    }

    void Triangle(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const Math::Vec3 &pa = m_Mesh.positions[a];
        const Math::Vec3 facing =
            Math::Cross(m_Mesh.positions[b] - pa, m_Mesh.positions[c] - pa); // counterclockwise's normal
        const Math::Vec3 outward = m_Mesh.normals[a] + m_Mesh.normals[b] + m_Mesh.normals[c];
        if (Math::Dot(facing, outward) > 0.0f) {
            std::swap(b, c);
        }
        m_Mesh.indices.insert(m_Mesh.indices.end(), {a, b, c});
    }

    void Quad(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
        Triangle(a, b, c);
        Triangle(a, c, d);
    }

    ShapeMeshArrays Take() { return std::move(m_Mesh); }

  private:
    ShapeMeshArrays m_Mesh;
};

Math::Vec3 Around(float angle, float radius, float y) {
    return {std::cos(angle) * radius, y, std::sin(angle) * radius};
}

void AddBox(Builder &mesh) {
    struct Face {
        Math::Vec3 normal;
        Math::Vec3 u;
        Math::Vec3 v;
    };
    constexpr std::array<Face, kBoxFaces> kFaces = {{
        {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},
        {{0, 0, -1}, {1, 0, 0}, {0, 1, 0}},
    }};
    constexpr std::array<std::array<float, 2>, kFaceCorners> kCorners = {{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
    for (const Face &face : kFaces) {
        std::array<std::uint32_t, kFaceCorners> corner{};
        for (std::size_t i = 0; i < kFaceCorners; ++i) {
            const Math::Vec3 at = (face.normal + face.u * kCorners[i][0] + face.v * kCorners[i][1]) * kHalf;
            corner[i] = mesh.Vertex(at, face.normal);
        }
        mesh.Quad(corner[0], corner[1], corner[2], corner[3]);
    }
}

// Rings of latitude from angle `from` to `to` (0 is the south pole, a half turn the north) on a sphere of radius,
// its center lifted by lift; joined to each other.
void AddSphereBand(Builder &mesh, float radius, float lift, float from, float to, std::uint32_t rings) {
    std::vector<std::uint32_t> previous;
    for (std::uint32_t ring = 0; ring <= rings; ++ring) {
        const float latitude = from + (to - from) * static_cast<float>(ring) / static_cast<float>(rings);
        const float y = -std::cos(latitude);
        const float across = std::sin(latitude);
        std::vector<std::uint32_t> current;
        for (std::uint32_t i = 0; i <= kRoundSegments; ++i) {
            const float angle = Math::kTwoPi * static_cast<float>(i) / static_cast<float>(kRoundSegments);
            const Math::Vec3 normal = Around(angle, across, y);
            current.push_back(mesh.Vertex(normal * radius + Math::Vec3(0.0f, lift, 0.0f), normal));
        }
        if (!previous.empty()) {
            for (std::uint32_t i = 0; i < kRoundSegments; ++i) {
                // At a pole two corners meet: one of the quad's triangles is empty, which draws nothing.
                mesh.Quad(previous[i], previous[i + 1], current[i + 1], current[i]);
            }
        }
        previous = std::move(current);
    }
}

// The side of a cylinder of radius from bottom to top, its normals straight out.
void AddTube(Builder &mesh, float radius, float bottom, float top) {
    std::vector<std::uint32_t> low;
    std::vector<std::uint32_t> high;
    for (std::uint32_t i = 0; i <= kRoundSegments; ++i) {
        const float angle = Math::kTwoPi * static_cast<float>(i) / static_cast<float>(kRoundSegments);
        const Math::Vec3 normal = Around(angle, kNormalLength, 0.0f);
        low.push_back(mesh.Vertex(Around(angle, radius, bottom), normal));
        high.push_back(mesh.Vertex(Around(angle, radius, top), normal));
    }
    for (std::uint32_t i = 0; i < kRoundSegments; ++i) {
        mesh.Quad(low[i], low[i + 1], high[i + 1], high[i]);
    }
}

// A flat disc at height y facing up or down.
void AddDisc(Builder &mesh, float radius, float y, float facing) {
    const Math::Vec3 normal(0.0f, facing, 0.0f);
    const std::uint32_t center = mesh.Vertex(Math::Vec3(0.0f, y, 0.0f), normal);
    std::vector<std::uint32_t> rim;
    for (std::uint32_t i = 0; i <= kRoundSegments; ++i) {
        const float angle = Math::kTwoPi * static_cast<float>(i) / static_cast<float>(kRoundSegments);
        rim.push_back(mesh.Vertex(Around(angle, radius, y), normal));
    }
    for (std::uint32_t i = 0; i < kRoundSegments; ++i) {
        mesh.Triangle(center, rim[i], rim[i + 1]);
    }
}

} // namespace

ShapeMeshArrays UnitShapeMesh(::Runic::RenderData::ShapeKind kind) {
    Builder mesh;
    switch (kind) {
    case ::Runic::RenderData::ShapeKind::Box:
        AddBox(mesh);
        break;
    case ::Runic::RenderData::ShapeKind::Sphere:
        AddSphereBand(mesh, kHalf, 0.0f, 0.0f, kHalfTurn, kSphereRings);
        break;
    case ::Runic::RenderData::ShapeKind::Cylinder:
        AddTube(mesh, kHalf, -kHalf, kHalf);
        AddDisc(mesh, kHalf, kHalf, kFacingUp);
        AddDisc(mesh, kHalf, -kHalf, kFacingDown);
        break;
    case ::Runic::RenderData::ShapeKind::Capsule:
        return CapsuleMesh(kUnitDiameter, kUnitDiameter);
    }
    return mesh.Take();
}

ShapeMeshArrays CapsuleMesh(float diameter, float height) {
    const float radius = diameter * kHalf;
    const float halfStraight = std::max(height * kHalf - radius, 0.0f); // the straight part's half length
    Builder mesh;
    AddSphereBand(mesh, radius, -halfStraight, 0.0f, kQuarterTurn, kCapRings);
    AddTube(mesh, radius, -halfStraight, halfStraight);
    AddSphereBand(mesh, radius, halfStraight, kQuarterTurn, kHalfTurn, kCapRings);
    return mesh.Take();
}

Math::Mat4 ShapeTransform(const ::Runic::RenderData::ShapeInstance &shape) {
    Math::Vec3 scale = shape.size;
    if (shape.shape == ::Runic::RenderData::ShapeKind::Capsule) {
        const float depth = shape.size.x > 0.0f ? shape.size.z / shape.size.x : kNoDepthScale;
        scale = Math::Vec3(kNoDepthScale, kNoDepthScale, depth); // made at its diameter and height
    }
    return Math::ComposeTransform(shape.position, shape.rotation, scale);
}

} // namespace Runic::Renderer::Detail
