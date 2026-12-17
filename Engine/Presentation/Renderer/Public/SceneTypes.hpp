#pragma once

// The scene renderer's handles and descriptions (REN-3): what Godot's RenderingServer takes for its
// 3D storage (meshes, materials, textures, lights), instances, the environment and render targets,
// in Runic types. Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Math.hpp"
#include "RenderDeviceTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <variant>

namespace Runic::Renderer {

// A scene object, valid until freed; 0 is none. Same rules as the device's handles.
template <class Tag> struct SceneHandle {
    std::uint64_t value = 0;

    constexpr explicit operator bool() const { return value != 0; }
    friend constexpr bool operator==(SceneHandle, SceneHandle) = default;
};

using MaterialShaderId = SceneHandle<struct MaterialShaderTag>;
using MaterialId = SceneHandle<struct MaterialTag>;
using Texture2DId = SceneHandle<struct Texture2DTag>;
using MeshId = SceneHandle<struct MeshTag>;
using InstanceId = SceneHandle<struct InstanceTag>;
using LightId = SceneHandle<struct LightTag>;
using RenderTargetId = SceneHandle<struct RenderTargetTag>;

// A material shader's text in Godot's shading language ("shader_type spatial; ..."), and the path
// its diagnostics name.
struct MaterialShaderSource {
    std::string path;
    std::string code;
};

// A material parameter (Godot's uniform values): the uniform's declared type decides which kind it
// takes; a texture uniform takes a Texture2DId (none: the uniform's hint default).
using ShaderValue = std::variant<bool, std::int32_t, std::uint32_t, float, Math::Vec2, Math::Vec3,
                                 Math::Vec4, Math::Mat4, Texture2DId>;

// An 8-bit RGBA image, rows packed top to bottom (Godot's Image in FORMAT_RGBA8). A texture made
// from it has no mipmaps yet.
struct ImageData {
    Extent size;
    std::span<const std::byte> pixels; // size.width * size.height * 4 bytes
};

// One surface of a mesh (Godot's surface arrays: ARRAY_VERTEX, ARRAY_NORMAL, ARRAY_TANGENT,
// ARRAY_TEX_UV, ARRAY_INDEX), triangles. Normals and tangents may be empty; uvs too. The storage
// packs them as Godot does (positions as floats, normals and tangents octahedral in 16 bits).
struct MeshSurfaceData {
    std::span<const Math::Vec3> positions;
    std::span<const Math::Vec3> normals;
    std::span<const Math::Vec4> tangents; // xyz and the binormal's sign in w
    std::span<const Math::Vec2> uvs;
    std::span<const std::uint32_t> indices; // empty: the vertices in order
    MaterialId material;
};

// How a directional light's shadow covers the view (Godot's DirectionalLight3D shadow modes). Stage
// A has the orthogonal mode; the parallel splits arrive with REN-6.
enum class DirectionalShadowMode : std::uint8_t { Orthogonal };

// A sun (Godot's DirectionalLight3D): it shines along its transform's -Z.
struct DirectionalLightSpec {
    Math::Vec3 color{1.0f, 1.0f, 1.0f};
    float energy = 1.0f;
    float specular = 0.5f;
    bool shadow = false;
    DirectionalShadowMode shadowMode = DirectionalShadowMode::Orthogonal;
    float shadowMaxDistance = 100.0f;
    float shadowBias = 0.1f;
    float shadowNormalBias = 2.0f;
    float shadowBlur = 1.0f;
};

enum class Tonemapper : std::uint8_t { Linear };

// The background and the global light (Godot's Environment with BG_COLOR and AMBIENT_SOURCE_COLOR).
// Sky, fog and the post effects arrive with REN-6.
struct EnvironmentSpec {
    Math::Vec3 backgroundColor{0.3f, 0.3f, 0.3f}; // sRGB, as Godot's Color
    Math::Vec3 ambientColor{0.0f, 0.0f, 0.0f};    // sRGB
    float ambientEnergy = 1.0f;
    Tonemapper tonemapper = Tonemapper::Linear;
    float exposure = 1.0f;
    float white = 1.0f;
};

// A perspective camera (Godot's Camera3D): it looks along its transform's -Z, Y up.
struct CameraSpec {
    Math::Mat4 transform{1.0f}; // camera to world
    float fovDegrees = 75.0f;   // vertical
    float zNear = 0.05f;
    float zFar = 4000.0f;
};

// How the scene is drawn (REN-4): Godot's viewport debug draw modes, the basic ones. Unshaded draws
// every material's albedo with no light (an ambient light of 1); Wireframe draws every triangle's
// edges; Overdraw draws every surface additively with Godot's overdraw material over black, so the
// brighter a pixel the more surfaces cover it.
enum class ViewMode : std::uint8_t { Normal, Unshaded, Wireframe, Overdraw };

// The debug layers (REN-4; RunicDocs › Render data › Debug layers): one per kind of render data,
// each drawn simply and toggled on or off. Stage A has the debug shapes; later rungs add theirs.
enum class DebugLayer : std::uint8_t { Shapes };
inline constexpr std::size_t kDebugLayerCount = 1;

// What one kind of pass drew (Godot's viewport render info): the objects in it, their primitives
// (triangles, lines) and the draw calls.
struct RenderInfo {
    std::uint32_t objects = 0;
    std::uint32_t primitives = 0;
    std::uint32_t drawCalls = 0;
};

// What the last Render drew.
struct RenderStats {
    std::uint32_t visibleInstances = 0; // instances inside the camera's frustum
    std::uint32_t culledInstances = 0;
    std::uint32_t shadowCasters = 0; // instances drawn into the directional shadow
    RenderInfo visible;              // the camera's passes: the scene and the debug layers
    RenderInfo shadow;               // the directional shadow's passes
    RenderInfo debug;                // the part of visible the debug layers drew
    std::uint32_t debugVertices = 0; // debug vertices drawn (lines, triangles, text quads, cached meshes)
};

} // namespace Runic::Renderer
