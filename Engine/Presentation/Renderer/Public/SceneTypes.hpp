#pragma once

// The scene renderer's handles and descriptions (REN-3): what Godot's RenderingServer takes for its
// 3D storage (meshes, materials, textures, lights), instances, the environment and render targets,
// in Runic types. Contract: ARCHITECTURE.md.

#include "AABB.hpp"
#include "Color.hpp"
#include "Math.hpp"
#include "RenderDeviceTypes.hpp"
#include "WorldSpace.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Runic::Renderer {

// A size in pixels: an image's, a render target's (Godot's Size2i). The render device takes Godot's own sizes; the
// scene renderer's API keeps this one.
struct Extent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    friend constexpr bool operator==(Extent, Extent) = default;
};

// A scene object, valid until freed; 0 is none. Same rules as the device's handles.
template <class Tag> struct SceneHandle {
    std::uint64_t value = 0;

    constexpr explicit operator bool() const { return value != 0; }
    friend constexpr bool operator==(SceneHandle, SceneHandle) = default;
};

using MaterialShaderId = SceneHandle<struct MaterialShaderTag>;
using MaterialId = SceneHandle<struct MaterialTag>;
using Texture2DId = SceneHandle<struct Texture2DTag>;
using TextureLayeredId = SceneHandle<struct TextureLayeredTag>;
using Texture3DId = SceneHandle<struct Texture3DTag>;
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

// A file a material shader includes: its path (the one its diagnostics name, and the one an #include in it is relative
// to) and its code.
struct MaterialShaderInclude {
    std::string path;
    std::string code;
};

// Resolves a material shader's #include, as Godot's ResourceLoader loads the file: the file the directive names, or
// nothing when there is no such file. The path is as written in the directive, and includer is the path of the file
// that has the directive.
using MaterialShaderIncludeLoader =
    std::function<std::optional<MaterialShaderInclude>(std::string_view path, std::string_view includer)>;

// An 8-bit RGBA image, rows packed top to bottom (Godot's Image in FORMAT_RGBA8). A texture made
// from it has no mipmaps yet.
struct ImageData {
    Extent size;
    std::span<const std::byte> pixels; // size.width * size.height * 4 bytes
};

// What a layered texture's layers are (Godot's RenderingServer::TextureLayeredType): a 2D array's layers, a cube
// map's six faces (+X, -X, +Y, -Y, +Z, -Z), or the faces of an array of cube maps, six to a cube.
enum class TextureLayeredType : std::uint8_t { Array2D, Cubemap, CubemapArray };

// One surface of a mesh (Godot's surface arrays: ARRAY_VERTEX, ARRAY_NORMAL, ARRAY_TANGENT,
// ARRAY_TEX_UV, ARRAY_INDEX), triangles. Normals and tangents may be empty; uvs too. The storage
// packs them as Godot does (positions as floats, normals and tangents octahedral in 16 bits).
// Triangles are clockwise seen from the front (Godot's front face); a mesh in the other winding (glTF's, the cooked
// formats') reverses each triangle first.
struct MeshSurfaceData {
    std::span<const Math::Vec3> positions;
    std::span<const Math::Vec3> normals;
    std::span<const Math::Vec4> tangents; // xyz and the binormal's sign in w
    std::span<const Math::Vec2> uvs;
    std::span<const std::uint32_t> indices; // empty: the vertices in order
    MaterialId material;
    // Godot's ARRAY_COLOR and ARRAY_TEX_UV2 (after the material, so that the fields before keep their places): a color
    // and a second UV a vertex, or none.
    std::span<const Color> colors;
    std::span<const Math::Vec2> uv2s;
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
// The scene's space (REN-5): every frame is drawn in a space that starts at the camera's origin, a 64-bit place
// in the world. The camera's transform and the debug geometry are relative to it; an instance keeps its render
// cell and its transform inside the cell, and Render adds one offset per visible cell, worked out in 64 bits, so
// precision is full at any distance and nothing is ever rebased. An instance made with CreateInstance lies in cell
// (0, 0, 0): its transform is relative to the world's origin.
struct CameraSpec {
    Math::Mat4 transform{1.0f}; // camera to the scene's space
    float fovDegrees = 75.0f;   // vertical
    float zNear = 0.05f;
    float zFar = 4000.0f;
    Core::WorldPosition origin; // where the scene's space starts; the world's origin by default
};

// How the scene is drawn (REN-4): Godot's viewport debug draw modes, the basic ones. Unshaded draws
// every material's albedo with no light (an ambient light of 1); Wireframe draws every triangle's
// edges; Overdraw draws every surface additively with Godot's overdraw material over black, so the
// brighter a pixel the more surfaces cover it.
enum class ViewMode : std::uint8_t { Normal, Unshaded, Wireframe, Overdraw };

// The debug layers (REN-4; RunicDocs › Render data › Debug layers): one per kind of render data,
// each drawn simply and toggled on or off. Shapes: the debug geometry of SetDebugGeometry; Physics:
// the physics geometry of SetPhysicsGeometry (slice 11: collision as Physics draws it). Later rungs
// add theirs.
enum class DebugLayer : std::uint8_t { Shapes, Physics };
inline constexpr std::size_t kDebugLayerCount = 2;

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
    // Render cells given a camera-relative offset this frame (REN-5): one per cell that holds an instance within
    // the camera's reach; instances in cells out of reach are culled without one.
    std::uint32_t cellOffsets = 0;
};

// What PresentShapes did with a frame's shape instances (REN-5).
struct ShapePresentStats {
    // False when the list's revision was the one last applied: nothing was read or written.
    bool applied = false;
    // True when the whole list was compared by RenderInstanceId (a new layout, or a base this renderer did not
    // apply); false when only the list's changed indices were read.
    bool comparedAll = false;
    std::uint32_t created = 0; // instances made for shapes seen for the first time
    std::uint32_t updated = 0; // instances moved, resized, turned, recolored or given another kind
    std::uint32_t freed = 0;   // instances of shapes no longer in the list
};

} // namespace Runic::Renderer
