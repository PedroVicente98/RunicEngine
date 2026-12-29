// REN-6 (checkpoint 1, step 5, part 6): Godot's mesh storage (storage_rd/mesh_storage.cpp, with
// storage/mesh_storage.cpp's multimesh physics interpolation), the RenderingServer's surface packing
// (rendering_server.cpp), the transform interpolator (core/math/transform_interpolator.cpp) and the RD utilities
// (storage_rd/utilities.cpp).

#include "Device/RenderingDevice.hpp"
#include "GpuTestSupport.hpp"
#include "Image.hpp"
#include "RenderDevice.hpp"
#include "Scene/TransformInterpolator.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/SurfaceArrays.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"
#include "Storage/Utilities.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

// What the mesh storage and the utilities are built over, as the renderer builds them.
struct Storages {
    explicit Storages(RenderDevice &device)
        : framebuffers(device.GetRenderingDevice()), uniformSets(device.GetRenderingDevice()),
          textures(device.GetRenderingDevice(), framebuffers), materials(device.GetRenderingDevice(), textures),
          meshes(device.GetRenderingDevice()), utilities(device.GetRenderingDevice(), textures, materials, meshes) {}
    FramebufferCacheRd framebuffers;
    UniformSetCacheRd uniformSets;
    TextureStorage textures;
    MaterialStorage materials;
    MeshStorage meshes;
    Utilities utilities;
};

Core::Rid NewMesh(MeshStorage &meshes) {
    const Core::Rid mesh = meshes.MeshAllocate();
    meshes.MeshInitialize(mesh);
    return mesh;
}

Core::Rid NewMultimesh(MeshStorage &meshes) {
    const Core::Rid multimesh = meshes.MultimeshAllocate();
    meshes.MultimeshInitialize(multimesh);
    return multimesh;
}

// A quad in the XY plane facing +Z: its corners, normals, tangents, uvs and colors, two clockwise triangles.
SurfaceArrays QuadArrays(const Math::Vec3 &offset = Math::Vec3(0.0f)) {
    SurfaceArrays arrays;
    arrays[RSE::ARRAY_VERTEX] = std::vector<Math::Vec3>{offset + Math::Vec3(0, 0, 0), offset + Math::Vec3(1, 0, 0),
                                                        offset + Math::Vec3(1, 1, 0), offset + Math::Vec3(0, 1, 0)};
    arrays[RSE::ARRAY_NORMAL] = std::vector<Math::Vec3>(4, Math::Vec3(0, 0, 1));
    arrays[RSE::ARRAY_TANGENT] = std::vector<float>{1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1};
    arrays[RSE::ARRAY_TEX_UV] = std::vector<Math::Vec2>{{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    arrays[RSE::ARRAY_COLOR] =
        std::vector<Color>{Color(1, 0, 0, 1), Color(0, 1, 0, 1), Color(0, 0, 1, 1), Color(1, 1, 1, 0.5f)};
    arrays[RSE::ARRAY_INDEX] = std::vector<std::int32_t>{0, 2, 1, 0, 3, 2};
    return arrays;
}

// Positions only, vertices in order (no index array).
SurfaceArrays PositionArrays(std::vector<Math::Vec3> positions) {
    SurfaceArrays arrays;
    arrays[RSE::ARRAY_VERTEX] = std::move(positions);
    return arrays;
}

// mesh_get_surface (the SurfaceData), through a const storage: Godot's surface pointer overload is the non-const one.
SurfaceData SurfaceOf(const MeshStorage &meshes, Core::Rid mesh, int surface) {
    return meshes.MeshGetSurface(mesh, surface);
}

// A mesh for multimeshes to draw: a multimesh without one prints Godot's "mesh is null" error when its bounds are
// recomputed.
Core::Rid QuadMesh(MeshStorage &meshes) {
    const Core::Rid mesh = NewMesh(meshes);
    MeshAddSurfaceFromArrays(meshes, mesh, RSE::PRIMITIVE_TRIANGLES, QuadArrays());
    return mesh;
}

template <class T> const std::vector<T> &ArrayOf(const SurfaceArrays &arrays, int type) {
    return std::get<std::vector<T>>(arrays[type]);
}

std::vector<float> Floats(RenderDevice &device, BufferId buffer) {
    const std::vector<std::uint8_t> bytes = device.GetRenderingDevice().BufferGetData(buffer);
    std::vector<float> floats(bytes.size() / sizeof(float));
    std::memcpy(floats.data(), bytes.data(), floats.size() * sizeof(float));
    return floats;
}

std::vector<std::uint32_t> Words(RenderDevice &device, BufferId buffer) {
    const std::vector<std::uint8_t> bytes = device.GetRenderingDevice().BufferGetData(buffer);
    std::vector<std::uint32_t> words(bytes.size() / sizeof(std::uint32_t));
    std::memcpy(words.data(), bytes.data(), words.size() * sizeof(std::uint32_t));
    return words;
}

Math::Mat4 Translation(const Math::Vec3 &t) {
    Math::Mat4 m(1.0f);
    m[3] = Math::Vec4(t, 1.0f);
    return m;
}

// The twelve floats Godot writes for a 3D instance: the basis's rows, each followed by the origin's component.
std::vector<float> RowsOf(const Math::Mat4 &m) {
    return {m[0][0], m[1][0], m[2][0], m[3][0], m[0][1], m[1][1], m[2][1], m[3][1], m[0][2], m[1][2], m[2][2], m[3][2]};
}

// What a dependency tracker heard.
struct Heard {
    std::vector<Dependency::DependencyChangedNotification> changes;
    std::vector<Core::Rid> deleted;
    bool HeardChange(Dependency::DependencyChangedNotification change) const {
        return std::find(changes.begin(), changes.end(), change) != changes.end();
    }
};

void OnChanged(Dependency::DependencyChangedNotification change, DependencyTracker *tracker) {
    static_cast<Heard *>(tracker->userdata)->changes.push_back(change);
}

void OnDeleted(const Core::Rid &rid, DependencyTracker *tracker) {
    static_cast<Heard *>(tracker->userdata)->deleted.push_back(rid);
}

} // namespace

// ---- surface packing --------------------------------------------------------------------------------------------

TEST(SurfaceArrays, CompressedAttributesComeBackWithinTheirPrecision) {
    // ARRAY_FLAG_COMPRESS_ATTRIBUTES: positions as 16-bit values within the bounds, the normal and tangent as an axis
    // and an angle, the uvs as 16-bit values within their scale.
    SurfaceArrays arrays = QuadArrays(Math::Vec3(2.0f, -3.0f, 0.5f));
    SurfaceData sd;
    ASSERT_TRUE(MeshCreateSurfaceDataFromArrays(&sd, RSE::PRIMITIVE_TRIANGLES, arrays, {}, {},
                                                RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES));
    EXPECT_NE(sd.format & RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES, 0u);
    // Four 16-bit values a vertex for the position with the tangent's angle, two more for the normal.
    EXPECT_EQ(sd.vertexData.size(), 4u * (8u + 4u));
    const SurfaceArrays back = MeshCreateArraysFromSurfaceData(sd);
    const auto &positions = ArrayOf<Math::Vec3>(arrays, RSE::ARRAY_VERTEX);
    const auto &backPositions = ArrayOf<Math::Vec3>(back, RSE::ARRAY_VERTEX);
    ASSERT_EQ(backPositions.size(), positions.size());
    for (std::size_t i = 0; i < positions.size(); i++) {
        EXPECT_NEAR(backPositions[i].x, positions[i].x, 1e-4f);
        EXPECT_NEAR(backPositions[i].y, positions[i].y, 1e-4f);
        EXPECT_NEAR(backPositions[i].z, positions[i].z, 1e-4f);
    }
    for (const Math::Vec3 &normal : ArrayOf<Math::Vec3>(back, RSE::ARRAY_NORMAL)) {
        EXPECT_NEAR(normal.z, 1.0f, 1e-3f);
    }
    const auto &tangents = ArrayOf<float>(back, RSE::ARRAY_TANGENT);
    ASSERT_EQ(tangents.size(), 16u);
    EXPECT_NEAR(tangents[0], 1.0f, 1e-3f);
    EXPECT_NEAR(tangents[3], 1.0f, 1e-3f); // the binormal's sign
    const auto &uvs = ArrayOf<Math::Vec2>(back, RSE::ARRAY_TEX_UV);
    EXPECT_NEAR(uvs[1].x, 1.0f, 1e-4f);
    EXPECT_NEAR(uvs[2].y, 0.0f, 1e-4f);
}

// P60: uvs given as Vector3 are converted, and the converted array lives while the compression reads it.
TEST(SurfaceArrays, Vector3UvsAreReadAsTheirXy) {
    SurfaceArrays arrays = QuadArrays();
    arrays[RSE::ARRAY_TEX_UV] = std::vector<Math::Vec3>{{0, 1, 9}, {1, 1, 9}, {1, 0, 9}, {0, 0, 9}};
    SurfaceData sd;
    ASSERT_TRUE(MeshCreateSurfaceDataFromArrays(&sd, RSE::PRIMITIVE_TRIANGLES, arrays, {}, {},
                                                RSE::ARRAY_FLAG_COMPRESS_ATTRIBUTES));
    const SurfaceArrays back = MeshCreateArraysFromSurfaceData(sd);
    const auto &uvs = ArrayOf<Math::Vec2>(back, RSE::ARRAY_TEX_UV);
    const std::vector<Math::Vec2> expected{{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    ASSERT_EQ(uvs.size(), expected.size());
    for (std::size_t i = 0; i < uvs.size(); i++) {
        EXPECT_NEAR(uvs[i].x, expected[i].x, 1e-4f);
        EXPECT_NEAR(uvs[i].y, expected[i].y, 1e-4f);
    }
}

TEST(SurfaceArrays, BonesWeightsAndCustomArraysComeBack) {
    SurfaceArrays arrays = PositionArrays({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
    arrays[RSE::ARRAY_BONES] = std::vector<std::int32_t>{0, 1, 0, 0, 1, 2, 0, 0, 2, 0, 0, 0};
    arrays[RSE::ARRAY_WEIGHTS] = std::vector<float>{0.75f, 0.25f, 0, 0, 0.5f, 0.5f, 0, 0, 1, 0, 0, 0};
    arrays[RSE::ARRAY_CUSTOM0] = std::vector<float>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const std::uint64_t customFormat = std::uint64_t(RSE::ARRAY_CUSTOM_RGBA_FLOAT) << RSE::ARRAY_FORMAT_CUSTOM0_SHIFT;
    SurfaceData sd;
    ASSERT_TRUE(MeshCreateSurfaceDataFromArrays(&sd, RSE::PRIMITIVE_TRIANGLES, arrays, {}, {}, customFormat));
    EXPECT_NE(sd.format & RSE::ARRAY_FORMAT_BONES, 0u);
    EXPECT_NE(sd.format & RSE::ARRAY_FORMAT_WEIGHTS, 0u);
    EXPECT_NE(sd.format & RSE::ARRAY_FORMAT_CUSTOM0, 0u);
    // Four 16-bit bones and four 16-bit weights a vertex.
    EXPECT_EQ(sd.skinData.size(), 3u * 16u);
    // Each bone that weighs on a vertex has its bounds: bone 2 holds vertices 1 and 2.
    ASSERT_GE(sd.boneAabbs.size(), 3u);
    EXPECT_NEAR(sd.boneAabbs[2].size.x, 1.0f, 1e-3f);
    const SurfaceArrays back = MeshCreateArraysFromSurfaceData(sd);
    EXPECT_EQ(ArrayOf<std::int32_t>(back, RSE::ARRAY_BONES), ArrayOf<std::int32_t>(arrays, RSE::ARRAY_BONES));
    const auto &weights = ArrayOf<float>(back, RSE::ARRAY_WEIGHTS);
    ASSERT_EQ(weights.size(), 12u);
    EXPECT_NEAR(weights[0], 0.75f, 1e-4f);
    EXPECT_NEAR(weights[5], 0.5f, 1e-4f);
    EXPECT_EQ(ArrayOf<float>(back, RSE::ARRAY_CUSTOM0), ArrayOf<float>(arrays, RSE::ARRAY_CUSTOM0));
}

// ---- meshes -----------------------------------------------------------------------------------------------------

TEST(MeshStorage, ArraysPackAsGodotAndComeBack) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = NewMesh(s.meshes);
        const SurfaceArrays quad = QuadArrays();
        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, quad);
        ASSERT_EQ(s.meshes.MeshGetSurfaceCount(mesh), 1);

        const SurfaceData sd = SurfaceOf(s.meshes, mesh, 0);
        const std::uint64_t arrays = RSE::ARRAY_FORMAT_VERTEX | RSE::ARRAY_FORMAT_NORMAL | RSE::ARRAY_FORMAT_TANGENT |
                                     RSE::ARRAY_FORMAT_COLOR | RSE::ARRAY_FORMAT_TEX_UV | RSE::ARRAY_FORMAT_INDEX;
        EXPECT_EQ(sd.format & ((1ULL << RSE::ARRAY_MAX) - 1), arrays);
        EXPECT_EQ(sd.primitive, RSE::PRIMITIVE_TRIANGLES);
        EXPECT_EQ(sd.vertexCount, 4u);
        EXPECT_EQ(sd.indexCount, 6u);
        EXPECT_EQ(sd.vertexData.size(), 4u * (12u + 8u));   // three floats, then the octahedral normal and tangent
        EXPECT_EQ(sd.attributeData.size(), 4u * (4u + 8u)); // RGBA8, then two floats
        EXPECT_EQ(sd.indexData.size(), 6u * 2u);            // four vertices: 16-bit indices

        const SurfaceArrays back = MeshSurfaceGetArrays(s.meshes, mesh, 0);
        EXPECT_EQ(ArrayOf<Math::Vec3>(back, RSE::ARRAY_VERTEX), ArrayOf<Math::Vec3>(quad, RSE::ARRAY_VERTEX));
        for (const Math::Vec3 &normal : ArrayOf<Math::Vec3>(back, RSE::ARRAY_NORMAL)) {
            EXPECT_NEAR(normal.z, 1.0f, 1e-4f);
        }
        const auto &tangents = ArrayOf<float>(back, RSE::ARRAY_TANGENT);
        ASSERT_EQ(tangents.size(), 16u);
        EXPECT_NEAR(tangents[0], 1.0f, 1e-4f);
        EXPECT_NEAR(tangents[3], 1.0f, 1e-4f);
        EXPECT_EQ(ArrayOf<Math::Vec2>(back, RSE::ARRAY_TEX_UV), ArrayOf<Math::Vec2>(quad, RSE::ARRAY_TEX_UV));
        const auto &colors = ArrayOf<Color>(back, RSE::ARRAY_COLOR);
        ASSERT_EQ(colors.size(), 4u);
        EXPECT_NEAR(colors[0].r, 1.0f, 1.0f / 255.0f);
        EXPECT_NEAR(colors[3].a, 0.5f, 1.0f / 255.0f);
        EXPECT_EQ(ArrayOf<std::int32_t>(back, RSE::ARRAY_INDEX), ArrayOf<std::int32_t>(quad, RSE::ARRAY_INDEX));

        // The bounds have a bit of size along the flat axis.
        const Math::AABB aabb = s.meshes.MeshGetAabb(mesh);
        EXPECT_EQ(aabb.position, Math::Vec3(0.0f));
        EXPECT_FLOAT_EQ(aabb.size.x, 1.0f);
        EXPECT_FLOAT_EQ(aabb.size.y, 1.0f);
        EXPECT_GT(aabb.size.z, 0.0f);
        s.meshes.MeshFree(mesh);
        EXPECT_FALSE(s.meshes.OwnsMesh(mesh));
    }
    ExpectValidationClean(*test.device);
}

TEST(MeshStorage, ANormalWithoutATangentIsPaddedOnTheDeviceAndTrimmedOnTheWayBack) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        // Arrays with a normal always gain a tangent (rendering_server.cpp: "We must use tangents if using normals").
        SurfaceArrays arrays = PositionArrays({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
        arrays[RSE::ARRAY_NORMAL] = std::vector<Math::Vec3>(3, Math::Vec3(0, 0, 1));
        SurfaceData fromArrays;
        ASSERT_TRUE(MeshCreateSurfaceDataFromArrays(&fromArrays, RSE::PRIMITIVE_TRIANGLES, arrays));
        EXPECT_NE(fromArrays.format & RSE::ARRAY_FORMAT_TANGENT, 0u);
        EXPECT_EQ(fromArrays.vertexData.size(), 3u * (12u + 4u + 4u));

        // A surface built without one, as ImmediateMesh builds its own: positions, then octahedral normals.
        SurfaceData sd;
        sd.primitive = RSE::PRIMITIVE_TRIANGLES;
        sd.format = RSE::ARRAY_FORMAT_VERTEX | RSE::ARRAY_FORMAT_NORMAL | RSE::ARRAY_FLAG_FORMAT_CURRENT_VERSION;
        sd.vertexCount = 3;
        const float positions[] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
        const std::uint16_t normals[] = {0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff}; // +Z
        sd.vertexData.resize(sizeof(positions) + sizeof(normals));
        std::memcpy(sd.vertexData.data(), positions, sizeof(positions));
        std::memcpy(sd.vertexData.data() + sizeof(positions), normals, sizeof(normals));
        sd.aabb = Math::AABB{Math::Vec3(0.0f), Math::Vec3(1, 1, 0)};
        const Core::Rid mesh = NewMesh(s.meshes);
        s.meshes.MeshAddSurface(mesh, sd);
        // The normal reads four components (the next vertex's normal in zw): the buffer carries one more.
        const std::vector<std::uint8_t> device =
            test.device->GetRenderingDevice().BufferGetData(s.meshes.MeshSurfaceGetVertexBufferRdRid(mesh, 0));
        EXPECT_EQ(device.size(), 3u * (12u + 4u) + 4u);
        EXPECT_EQ(SurfaceOf(s.meshes, mesh, 0).vertexData, sd.vertexData);

        // A vertex array that reads the normal fits in the padded buffer (the device refuses one reading past it).
        void *surface = s.meshes.MeshGetSurface(mesh, 0u);
        VertexArrayId vertexArray;
        VertexFormatId vertexFormat = kInvalidFormatId;
        const std::uint64_t mask = (1ULL << RSE::ARRAY_VERTEX) | (1ULL << RSE::ARRAY_NORMAL);
        s.meshes.MeshSurfaceGetVertexArraysAndFormat(surface, mask, false, false, vertexArray, vertexFormat);
        EXPECT_TRUE(vertexArray.IsValid());
        EXPECT_NE(vertexFormat, kInvalidFormatId);
        // No index array: the vertices are drawn in order.
        EXPECT_FALSE(s.meshes.MeshSurfaceGetIndexArray(surface, 0).IsValid());
        EXPECT_EQ(s.meshes.MeshSurfaceGetVerticesDrawnCount(surface), 3u);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

TEST(MeshStorage, AVersionIsMadePerInputMask) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = NewMesh(s.meshes);
        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, QuadArrays());
        void *surface = s.meshes.MeshGetSurface(mesh, 0u);
        const std::uint64_t positions = 1ULL << RSE::ARRAY_VERTEX;
        const std::uint64_t lit = positions | (1ULL << RSE::ARRAY_NORMAL) | (1ULL << RSE::ARRAY_COLOR) |
                                  (1ULL << RSE::ARRAY_TEX_UV) | (1ULL << RSE::ARRAY_TEX_UV2);
        VertexArrayId first, second, again, motion;
        VertexFormatId firstFormat = kInvalidFormatId, secondFormat = kInvalidFormatId, againFormat = kInvalidFormatId,
                       motionFormat = kInvalidFormatId;
        s.meshes.MeshSurfaceGetVertexArraysAndFormat(surface, positions, false, false, first, firstFormat);
        s.meshes.MeshSurfaceGetVertexArraysAndFormat(surface, lit, false, false, second, secondFormat);
        s.meshes.MeshSurfaceGetVertexArraysAndFormat(surface, positions, false, false, again, againFormat);
        s.meshes.MeshSurfaceGetVertexArraysAndFormat(surface, positions, true, false, motion, motionFormat);
        EXPECT_TRUE(first.IsValid());
        EXPECT_TRUE(second.IsValid());
        EXPECT_NE(first.GetRid(), second.GetRid());
        EXPECT_NE(firstFormat, secondFormat);
        EXPECT_EQ(again.GetRid(), first.GetRid()); // the version is kept
        EXPECT_EQ(againFormat, firstFormat);
        EXPECT_NE(motion.GetRid(), first.GetRid()); // motion vectors read the previous position too
        // The device keeps one vertex format per description.
        EXPECT_EQ(s.meshes.MeshSurfaceGetVertexFormat(surface, positions, false, false, false), firstFormat);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

TEST(MeshStorage, IndicesAre16BitUpTo65536Vertices) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid small = NewMesh(s.meshes);
        SurfaceArrays arrays = PositionArrays({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
        arrays[RSE::ARRAY_INDEX] = std::vector<std::int32_t>{0, 1, 2};
        MeshAddSurfaceFromArrays(s.meshes, small, RSE::PRIMITIVE_TRIANGLES, arrays);

        const Core::Rid large = NewMesh(s.meshes);
        std::vector<Math::Vec3> positions(65537, Math::Vec3(0.0f));
        positions[1] = Math::Vec3(1, 0, 0);
        positions[65536] = Math::Vec3(0, 1, 0);
        SurfaceArrays largeArrays = PositionArrays(std::move(positions));
        largeArrays[RSE::ARRAY_INDEX] = std::vector<std::int32_t>{0, 1, 65536};
        MeshAddSurfaceFromArrays(s.meshes, large, RSE::PRIMITIVE_TRIANGLES, largeArrays);

        std::vector<MeshInfo> info;
        s.meshes.MeshDebugUsage(&info);
        ASSERT_EQ(info.size(), 2u);
        for (const MeshInfo &mesh : info) {
            if (mesh.mesh == small) {
                EXPECT_EQ(mesh.indexBufferSize, 3u * 2u);
                EXPECT_EQ(mesh.vertexCount, 3u);
            } else {
                EXPECT_EQ(mesh.mesh, large);
                EXPECT_EQ(mesh.indexBufferSize, 3u * 4u);
                EXPECT_EQ(mesh.vertexBufferSize, 65537u * 12u);
            }
        }
        EXPECT_EQ(ArrayOf<std::int32_t>(MeshSurfaceGetArrays(s.meshes, large, 0), RSE::ARRAY_INDEX),
                  (std::vector<std::int32_t>{0, 1, 65536}));
        s.meshes.MeshFree(small);
        s.meshes.MeshFree(large);
    }
    ExpectValidationClean(*test.device);
}

TEST(MeshStorage, SurfacesKeepTheirMaterialsAndTheMeshItsBounds) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = NewMesh(s.meshes);
        Heard heard;
        DependencyTracker tracker;
        tracker.userdata = &heard;
        tracker.changedCallback = OnChanged;
        tracker.deletedCallback = OnDeleted;
        tracker.UpdateBegin();
        s.utilities.BaseUpdateDependency(mesh, &tracker);
        tracker.UpdateEnd();

        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, QuadArrays());
        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, QuadArrays(Math::Vec3(2, 0, 0)));
        EXPECT_TRUE(heard.HeardChange(Dependency::DEPENDENCY_CHANGED_MESH));
        ASSERT_EQ(s.meshes.MeshGetSurfaceCount(mesh), 2);
        EXPECT_FLOAT_EQ(s.meshes.MeshGetAabb(mesh).size.x, 3.0f); // the surfaces' bounds merged

        const Core::Rid material = s.materials.MaterialAllocate();
        s.materials.MaterialInitialize(material);
        std::uint32_t count = 0;
        const Core::Rid *materials = s.meshes.MeshGetSurfaceCountAndMaterials(mesh, count);
        ASSERT_EQ(count, 2u);
        EXPECT_FALSE(materials[1].IsValid());
        s.meshes.MeshSurfaceSetMaterial(mesh, 1, material);
        EXPECT_TRUE(heard.HeardChange(Dependency::DEPENDENCY_CHANGED_MATERIAL));
        EXPECT_EQ(s.meshes.MeshSurfaceGetMaterial(mesh, 1), material);
        materials = s.meshes.MeshGetSurfaceCountAndMaterials(mesh, count); // the cache was cleared
        EXPECT_EQ(materials[1], material);

        const Math::AABB custom{Math::Vec3(-5.0f), Math::Vec3(10.0f)};
        s.meshes.MeshSetCustomAabb(mesh, custom);
        EXPECT_TRUE(heard.HeardChange(Dependency::DEPENDENCY_CHANGED_AABB));
        EXPECT_EQ(s.meshes.MeshGetAabb(mesh), custom);
        EXPECT_EQ(s.meshes.MeshGetCustomAabb(mesh), custom);
        s.meshes.MeshSetCustomAabb(mesh, Math::AABB());

        s.meshes.MeshSurfaceRemove(mesh, 0);
        ASSERT_EQ(s.meshes.MeshGetSurfaceCount(mesh), 1);
        EXPECT_FLOAT_EQ(s.meshes.MeshGetAabb(mesh).position.x, 2.0f); // the bounds of what is left
        EXPECT_EQ(s.meshes.MeshSurfaceGetMaterial(mesh, 0), material);

        s.meshes.MeshSetPath(mesh, "engine:test_mesh");
        EXPECT_EQ(s.meshes.MeshGetPath(mesh), "engine:test_mesh");
        s.meshes.MeshClear(mesh);
        EXPECT_EQ(s.meshes.MeshGetSurfaceCount(mesh), 0);
        EXPECT_EQ(s.meshes.MeshGetAabb(mesh), Math::AABB());

        s.meshes.MeshFree(mesh);
        ASSERT_EQ(heard.deleted.size(), 1u);
        EXPECT_EQ(heard.deleted[0], mesh);
        s.materials.MaterialFree(material);
    }
    ExpectValidationClean(*test.device);
}

TEST(MeshStorage, ShadowMeshesBlendShapesAndLods) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = NewMesh(s.meshes);
        const Core::Rid shadow = NewMesh(s.meshes);
        s.meshes.MeshSetShadowMesh(mesh, mesh); // refused: a mesh is not its own shadow mesh
        EXPECT_FALSE(s.meshes.MeshGetShadowMesh(mesh).IsValid());
        s.meshes.MeshSetShadowMesh(mesh, shadow);
        EXPECT_EQ(s.meshes.MeshGetShadowMesh(mesh), shadow);
        // Godot drops the shadow mesh of its owners when it gains a surface.
        MeshAddSurfaceFromArrays(s.meshes, shadow, RSE::PRIMITIVE_TRIANGLES, QuadArrays());
        EXPECT_FALSE(s.meshes.MeshGetShadowMesh(mesh).IsValid());
        // P59: the owner is no longer the shadow mesh's, so it keeps a shadow mesh it takes later.
        const Core::Rid other = NewMesh(s.meshes);
        s.meshes.MeshSetShadowMesh(mesh, other);
        s.meshes.MeshClear(shadow);
        EXPECT_EQ(s.meshes.MeshGetShadowMesh(mesh), other);

        // A blend shape: its vertices as absolute values, in the base's format; its bounds join the surface's.
        s.meshes.MeshSetBlendShapeCount(mesh, 1);
        EXPECT_EQ(s.meshes.MeshGetBlendShapeCount(mesh), 1);
        SurfaceArrays base = PositionArrays({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}});
        const SurfaceArrays raised = PositionArrays({{0, 0, 2}, {1, 0, 2}, {0, 1, 2}});
        const SurfaceArrays shapes[] = {raised};
        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, base, shapes);
        ASSERT_EQ(s.meshes.MeshGetSurfaceCount(mesh), 1);
        EXPECT_TRUE(s.meshes.MeshNeedsInstance(mesh, false));
        EXPECT_NEAR(s.meshes.MeshGetAabb(mesh).size.z, 2.0f, 1e-3f);
        const std::vector<SurfaceArrays> blendShapes = MeshSurfaceGetBlendShapeArrays(s.meshes, mesh, 0);
        ASSERT_EQ(blendShapes.size(), 1u);
        EXPECT_EQ(ArrayOf<Math::Vec3>(blendShapes[0], RSE::ARRAY_VERTEX),
                  ArrayOf<Math::Vec3>(raised, RSE::ARRAY_VERTEX));
        s.meshes.MeshSetBlendShapeCount(mesh, 2); // refused: surfaces exist
        EXPECT_EQ(s.meshes.MeshGetBlendShapeCount(mesh), 1);
        s.meshes.MeshSetBlendShapeMode(mesh, RSE::BLEND_SHAPE_MODE_RELATIVE);
        EXPECT_EQ(s.meshes.MeshGetBlendShapeMode(mesh), RSE::BLEND_SHAPE_MODE_RELATIVE);
        EXPECT_FALSE(s.meshes.MeshNeedsInstance(shadow, true)); // no blend shapes, no bones

        // A LOD: its own indices and index array, chosen by its edge length on screen.
        const Core::Rid lodded = NewMesh(s.meshes);
        SurfaceLods lods;
        lods[0.5f] = {0, 2, 1};
        MeshAddSurfaceFromArrays(s.meshes, lodded, RSE::PRIMITIVE_TRIANGLES, QuadArrays(), {}, lods);
        void *surface = s.meshes.MeshGetSurface(lodded, 0u);
        EXPECT_TRUE(s.meshes.MeshSurfaceHasLod(surface));
        EXPECT_EQ(MeshSurfaceGetLods(s.meshes, lodded, 0), lods);
        std::uint32_t indices = 0;
        EXPECT_EQ(s.meshes.MeshSurfaceGetLod(surface, 1.0f, 100.0f, 1.0f, indices), 1u); // far: the LOD
        EXPECT_EQ(indices, 3u);
        EXPECT_EQ(s.meshes.MeshSurfaceGetLod(surface, 1.0f, 0.1f, 1.0f, indices), 0u); // near: the surface
        EXPECT_EQ(indices, 6u);
        EXPECT_TRUE(s.meshes.MeshSurfaceGetIndexArray(surface, 1).IsValid());
        EXPECT_NE(s.meshes.MeshSurfaceGetIndexArray(surface, 1).GetRid(),
                  s.meshes.MeshSurfaceGetIndexArray(surface, 0).GetRid());

        s.meshes.MeshFree(mesh); // before its old shadow mesh, which no longer holds it
        s.meshes.MeshFree(shadow);
        s.meshes.MeshFree(other);
        s.meshes.MeshFree(lodded);
    }
    ExpectValidationClean(*test.device);
}

// ---- multimeshes ------------------------------------------------------------------------------------------------

TEST(MultiMesh, InstancesWriteGodotsLayoutAndBounds) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = NewMesh(s.meshes);
        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, QuadArrays());
        const Core::Rid multimesh = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(multimesh, 2, RSE::MULTIMESH_TRANSFORM_3D);
        s.meshes.MultimeshSetMesh(multimesh, mesh);
        EXPECT_EQ(s.meshes.MultimeshGetInstanceCount(multimesh), 2);
        EXPECT_EQ(s.meshes.MultimeshGetMesh(multimesh), mesh);

        const Math::Mat4 first = Translation(Math::Vec3(10, 0, 0));
        Math::Mat4 second = Translation(Math::Vec3(0, 5, 0));
        second[0][0] = second[1][1] = second[2][2] = 2.0f;
        s.meshes.MultimeshInstanceSetTransform(multimesh, 0, first);
        s.meshes.MultimeshInstanceSetTransform(multimesh, 1, second);
        EXPECT_EQ(s.meshes.MultimeshInstanceGetTransform(multimesh, 1), second);

        // The bounds: the mesh's under each instance's transform, merged (the dirty multimeshes update first).
        const Math::AABB aabb = s.meshes.MultimeshGetAabb(multimesh);
        EXPECT_EQ(aabb.position, Math::Vec3(0.0f));
        EXPECT_FLOAT_EQ(aabb.size.x, 11.0f);
        EXPECT_FLOAT_EQ(aabb.size.y, 7.0f);

        const std::vector<float> device = Floats(*test.device, s.meshes.MultimeshGetBufferRdRid(multimesh));
        ASSERT_EQ(device.size(), 24u);
        EXPECT_EQ(std::vector<float>(device.begin(), device.begin() + 12), RowsOf(first));
        EXPECT_EQ(std::vector<float>(device.begin() + 12, device.end()), RowsOf(second));

        // A 2D multimesh: eight floats an instance, the basis's columns as rows with the origin.
        const Core::Rid flat = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(flat, 1, RSE::MULTIMESH_TRANSFORM_2D);
        s.meshes.MultimeshSetMesh(flat, mesh);
        MeshStorage::Transform2D t;
        t.columns[0] = Math::Vec2(0, 1);
        t.columns[1] = Math::Vec2(-1, 0);
        t.columns[2] = Math::Vec2(3, 4);
        s.meshes.MultimeshInstanceSetTransform2d(flat, 0, t);
        const MeshStorage::Transform2D back = s.meshes.MultimeshInstanceGetTransform2d(flat, 0);
        EXPECT_EQ(back.columns[0], t.columns[0]);
        EXPECT_EQ(back.columns[2], t.columns[2]);
        s.meshes.UpdateDirtyMultimeshes();
        EXPECT_EQ(Floats(*test.device, s.meshes.MultimeshGetBufferRdRid(flat)),
                  (std::vector<float>{0, -1, 0, 3, 1, 0, 0, 4}));

        s.meshes.MultimeshFree(multimesh);
        s.meshes.MultimeshFree(flat);
        EXPECT_FALSE(s.meshes.OwnsMultimesh(flat));
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

TEST(MultiMesh, ColorsCustomDataBuffersAndVisibleInstances) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = QuadMesh(s.meshes);
        const Core::Rid multimesh = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(multimesh, 3, RSE::MULTIMESH_TRANSFORM_3D, true, true);
        s.meshes.MultimeshSetMesh(multimesh, mesh);
        const Color color(0.25f, 0.5f, 0.75f, 1.0f);
        const Color custom(1.0f, 2.0f, 3.0f, 4.0f);
        s.meshes.MultimeshInstanceSetColor(multimesh, 1, color);
        s.meshes.MultimeshInstanceSetCustomData(multimesh, 2, custom);
        EXPECT_EQ(s.meshes.MultimeshInstanceGetColor(multimesh, 1), color);
        EXPECT_EQ(s.meshes.MultimeshInstanceGetCustomData(multimesh, 2), custom);
        // Twelve floats of transform, four of color, four of custom data an instance.
        const std::vector<float> buffer = s.meshes.MultimeshGetBuffer(multimesh);
        ASSERT_EQ(buffer.size(), 60u);
        EXPECT_EQ(buffer[20 + 12 + 1], 0.5f);
        EXPECT_EQ(buffer[40 + 16 + 3], 4.0f);
        s.meshes.UpdateDirtyMultimeshes();
        EXPECT_EQ(Floats(*test.device, s.meshes.MultimeshGetBufferRdRid(multimesh)), buffer);

        std::vector<float> replaced(60);
        for (std::size_t i = 0; i < replaced.size(); i++) {
            replaced[i] = float(i);
        }
        s.meshes.MultimeshSetBuffer(multimesh, replaced);
        EXPECT_EQ(s.meshes.MultimeshGetBuffer(multimesh), replaced);
        s.meshes.UpdateDirtyMultimeshes();
        EXPECT_EQ(Floats(*test.device, s.meshes.MultimeshGetBufferRdRid(multimesh)), replaced);
        s.meshes.MultimeshSetBuffer(multimesh, std::vector<float>(59)); // refused: not a whole buffer
        EXPECT_EQ(s.meshes.MultimeshGetBuffer(multimesh), replaced);

        EXPECT_EQ(s.meshes.MultimeshGetVisibleInstances(multimesh), -1); // all
        s.meshes.MultimeshSetVisibleInstances(multimesh, 2);
        EXPECT_EQ(s.meshes.MultimeshGetVisibleInstances(multimesh), 2);
        s.meshes.MultimeshSetVisibleInstances(multimesh, 4); // refused: more than there are
        EXPECT_EQ(s.meshes.MultimeshGetVisibleInstances(multimesh), 2);

        const Math::AABB box{Math::Vec3(-1.0f), Math::Vec3(2.0f)};
        s.meshes.MultimeshSetCustomAabb(multimesh, box);
        EXPECT_EQ(s.meshes.MultimeshGetAabb(multimesh), box);
        EXPECT_EQ(s.meshes.MultimeshGetCustomAabb(multimesh), box);
        s.meshes.MultimeshFree(multimesh);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

TEST(MultiMesh, AnIndirectMultimeshKeepsItsDrawCommand) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = NewMesh(s.meshes);
        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, QuadArrays());
        const Core::Rid multimesh = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(multimesh, 4, RSE::MULTIMESH_TRANSFORM_3D, false, false, true);
        EXPECT_FALSE(s.meshes.MultimeshGetCommandBufferRdRid(multimesh).IsValid()); // made with the mesh
        s.meshes.MultimeshSetMesh(multimesh, mesh);
        ASSERT_TRUE(s.meshes.MultimeshGetCommandBufferRdRid(multimesh).IsValid());
        EXPECT_TRUE(s.meshes.MultimeshUsesIndirect(multimesh));
        // Five words a surface: the indices it draws, the instances, then the offsets.
        EXPECT_EQ(Words(*test.device, s.meshes.MultimeshGetCommandBufferRdRid(multimesh)),
                  (std::vector<std::uint32_t>{6, 0, 0, 0, 0}));
        s.meshes.MultimeshSetVisibleInstances(multimesh, 3);
        EXPECT_EQ(Words(*test.device, s.meshes.MultimeshGetCommandBufferRdRid(multimesh)),
                  (std::vector<std::uint32_t>{6, 3, 0, 0, 0}));
        s.meshes.MultimeshFree(multimesh);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

TEST(MultiMesh, MotionVectorsDoubleTheBufferAndSwapItsHalves) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        std::uint64_t frame = MeshStorage::kInitialFrameNumber;
        s.meshes.SetFrameNumberSource([&] { return frame; });
        s.meshes.SetMotionVectorsSources([] { return 1; }, [] { return 0; }); // a viewport with motion vectors
        const Core::Rid mesh = QuadMesh(s.meshes);
        const Core::Rid multimesh = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(multimesh, 1, RSE::MULTIMESH_TRANSFORM_3D);
        s.meshes.MultimeshSetMesh(multimesh, mesh);
        const Math::Mat4 a = Translation(Math::Vec3(1, 0, 0));
        const Math::Mat4 b = Translation(Math::Vec3(2, 0, 0));

        s.meshes.MultimeshInstanceSetTransform(multimesh, 0, a);
        std::uint32_t current = 0, previous = 0;
        s.meshes.MultimeshGetMotionVectorsOffsets(multimesh, current, previous);
        EXPECT_EQ(current, 1u); // the second half holds this frame
        EXPECT_EQ(previous, 0u);
        EXPECT_TRUE(s.meshes.MultimeshUsesMotionVectorsOffsets(multimesh));
        s.meshes.UpdateDirtyMultimeshes();
        std::vector<float> device = Floats(*test.device, s.meshes.MultimeshGetBufferRdRid(multimesh));
        ASSERT_EQ(device.size(), 24u);
        EXPECT_EQ(std::vector<float>(device.begin() + 12, device.end()), RowsOf(a));

        frame++;
        s.meshes.MultimeshInstanceSetTransform(multimesh, 0, b);
        s.meshes.MultimeshGetMotionVectorsOffsets(multimesh, current, previous);
        EXPECT_EQ(current, 0u);
        EXPECT_EQ(previous, 1u);
        EXPECT_EQ(s.meshes.MultimeshInstanceGetTransform(multimesh, 0), b);
        s.meshes.UpdateDirtyMultimeshes();
        device = Floats(*test.device, s.meshes.MultimeshGetBufferRdRid(multimesh));
        EXPECT_EQ(std::vector<float>(device.begin(), device.begin() + 12), RowsOf(b));
        EXPECT_EQ(std::vector<float>(device.begin() + 12, device.end()), RowsOf(a));

        // Two frames without a change: the previous half is the current one.
        frame += 3;
        EXPECT_FALSE(s.meshes.MultimeshUsesMotionVectorsOffsets(multimesh));
        s.meshes.MultimeshGetMotionVectorsOffsets(multimesh, current, previous);
        EXPECT_EQ(previous, current);
        s.meshes.MultimeshFree(multimesh);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

TEST(MultiMesh, DirtyRegionsUploadOnlyWhatChanged) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        constexpr int kInstances = 5000; // ten regions of 512 instances
        const Core::Rid mesh = QuadMesh(s.meshes);
        const Core::Rid multimesh = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(multimesh, kInstances, RSE::MULTIMESH_TRANSFORM_3D);
        s.meshes.MultimeshSetMesh(multimesh, mesh);
        for (int i = 0; i < kInstances; i++) {
            s.meshes.MultimeshInstanceSetTransform(multimesh, i, Translation(Math::Vec3(float(i), 0, 0)));
        }
        s.meshes.UpdateDirtyMultimeshes(); // every region: the whole buffer
        s.meshes.MultimeshInstanceSetTransform(multimesh, 100, Translation(Math::Vec3(-1, 0, 0)));
        s.meshes.UpdateDirtyMultimeshes(); // one region, after ten: still the whole buffer

        // A mark in region 7 the storage does not know of: a region upload leaves it.
        const BufferId buffer = s.meshes.MultimeshGetBufferRdRid(multimesh);
        const std::uint32_t markOffset = 7 * 512 * 12 * sizeof(float);
        const float mark = -42.0f;
        ASSERT_TRUE(rd.BufferUpdate(buffer, markOffset, sizeof(mark), &mark));
        s.meshes.MultimeshInstanceSetTransform(multimesh, 2000, Translation(Math::Vec3(-2, 0, 0)));
        s.meshes.UpdateDirtyMultimeshes(); // regions 0 (changed last time) and 3

        const std::vector<float> device = Floats(*test.device, buffer);
        ASSERT_EQ(device.size(), std::size_t(kInstances) * 12);
        EXPECT_EQ(device[markOffset / sizeof(float)], mark);
        EXPECT_EQ(device[100 * 12 + 3], -1.0f);
        EXPECT_EQ(device[2000 * 12 + 3], -2.0f);
        EXPECT_EQ(device[4999 * 12 + 3], 4999.0f);
        s.meshes.MultimeshFree(multimesh);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

TEST(MultiMesh, PhysicsInterpolationBlendsTheLastTwoTicks) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        float fraction = 0.25f;
        s.meshes.SetInPhysicsFrameSource([] { return true; });
        s.meshes.SetPhysicsInterpolationFractionSource([&] { return fraction; });
        const Core::Rid mesh = QuadMesh(s.meshes);
        const Core::Rid fast = NewMultimesh(s.meshes);
        const Core::Rid high = NewMultimesh(s.meshes);
        for (const Core::Rid multimesh : {fast, high}) {
            s.meshes.MultimeshAllocateData(multimesh, 1, RSE::MULTIMESH_TRANSFORM_3D);
            s.meshes.MultimeshSetMesh(multimesh, mesh);
            s.meshes.MultimeshSetPhysicsInterpolated(multimesh, true);
        }
        s.meshes.MultimeshSetPhysicsInterpolationQuality(high, RSE::MULTIMESH_INTERP_QUALITY_HIGH);
        // A quarter turn about Y and a move along X, over one tick.
        Math::Mat4 turned = Translation(Math::Vec3(8, 0, 0));
        turned[0] = Math::Vec4(0, 0, -1, 0);
        turned[2] = Math::Vec4(1, 0, 0, 0);
        for (const Core::Rid multimesh : {fast, high}) {
            s.meshes.MultimeshInstanceSetTransform(multimesh, 0, Math::Mat4(1.0f));
        }
        s.meshes.UpdateInterpolationTick();
        for (const Core::Rid multimesh : {fast, high}) {
            s.meshes.MultimeshInstanceSetTransform(multimesh, 0, turned);
        }
        fraction = 0.5f;
        s.meshes.UpdateInterpolationFrame();
        const std::vector<float> lerped = s.meshes.MultimeshGetBuffer(fast);
        const std::vector<float> slerped = s.meshes.MultimeshGetBuffer(high);
        EXPECT_FLOAT_EQ(lerped[3], 4.0f); // the origin, halfway
        EXPECT_FLOAT_EQ(slerped[3], 4.0f);
        // The fast quality lerps the basis (its axes shrink); the high one turns it an eighth.
        EXPECT_FLOAT_EQ(lerped[0], 0.5f);
        EXPECT_NEAR(slerped[0], std::sqrt(0.5f), 1e-5f);
        EXPECT_NEAR(slerped[0] * slerped[0] + slerped[4] * slerped[4] + slerped[8] * slerped[8], 1.0f, 1e-5f);

        // A tick without a new transform: the multimesh leaves the interpolation with its latest transform.
        s.meshes.UpdateInterpolationTick();
        s.meshes.UpdateInterpolationTick();
        EXPECT_FLOAT_EQ(s.meshes.MultimeshGetBuffer(fast)[3], 8.0f);
        s.meshes.MultimeshFree(fast);
        s.meshes.MultimeshFree(high);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

// P57: Godot runs the high quality's 3D swizzle for a 2D multimesh too (twelve floats over an instance's eight); a 2D
// multimesh lerps at either quality.
TEST(MultiMesh, A2dMultimeshInterpolatesAtHighQuality) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        s.meshes.SetInPhysicsFrameSource([] { return true; });
        s.meshes.SetPhysicsInterpolationFractionSource([] { return 0.5f; });
        const Core::Rid mesh = QuadMesh(s.meshes);
        const Core::Rid multimesh = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(multimesh, 2, RSE::MULTIMESH_TRANSFORM_2D);
        s.meshes.MultimeshSetMesh(multimesh, mesh);
        s.meshes.MultimeshSetPhysicsInterpolated(multimesh, true);
        s.meshes.MultimeshSetPhysicsInterpolationQuality(multimesh, RSE::MULTIMESH_INTERP_QUALITY_HIGH);
        auto at = [](float x, float y) {
            MeshStorage::Transform2D t;
            t.columns[2] = Math::Vec2(x, y);
            return t;
        };
        s.meshes.MultimeshInstanceSetTransform2d(multimesh, 0, at(0, 0));
        s.meshes.MultimeshInstanceSetTransform2d(multimesh, 1, at(10, 10));
        s.meshes.UpdateInterpolationTick();
        s.meshes.MultimeshInstanceSetTransform2d(multimesh, 0, at(4, 2));
        s.meshes.MultimeshInstanceSetTransform2d(multimesh, 1, at(20, 30));
        s.meshes.UpdateInterpolationFrame();
        EXPECT_EQ(s.meshes.MultimeshGetBuffer(multimesh),
                  (std::vector<float>{1, 0, 0, 2, 0, 1, 0, 1, 1, 0, 0, 15, 0, 1, 0, 20}));
        s.meshes.MultimeshFree(multimesh);
        s.meshes.MeshFree(mesh);
    }
    ExpectValidationClean(*test.device);
}

// ---- the transform interpolator ---------------------------------------------------------------------------------

TEST(TransformInterpolator, FindsTheMethodAndInterpolates) {
    using Interpolator = TransformInterpolator;
    const Math::Basis identity;
    const Math::Basis quarter = Math::Basis::FromQuat(Math::AngleAxis(Math::kHalfPi, Math::kUnitY));
    const Math::Basis scaledQuarter =
        Math::Basis::FromQuatScale(Math::AngleAxis(Math::kHalfPi, Math::kUnitY), Math::Vec3(2.0f));
    Math::Basis sheared;
    sheared.rows[0][1] = 0.5f;
    EXPECT_EQ(Interpolator::FindMethod(identity, quarter), Interpolator::INTERP_SLERP);
    EXPECT_EQ(Interpolator::FindMethod(identity, identity), Interpolator::INTERP_LERP); // too close to slerp
    EXPECT_EQ(Interpolator::FindMethod(identity, scaledQuarter), Interpolator::INTERP_SCALED_SLERP);
    EXPECT_EQ(Interpolator::FindMethod(identity, sheared), Interpolator::INTERP_LERP);
    // Godot's _test_basis takes its needed-normalize flag by value: a scaled first basis does not reach the second
    // test, which then answers slerp (ported as is).
    EXPECT_EQ(Interpolator::FindMethod(scaledQuarter, identity), Interpolator::INTERP_SLERP);

    TransformInterpolator::Transform3D from;
    TransformInterpolator::Transform3D to;
    to.basis = quarter;
    to.origin = Math::Vec3(2, 0, 0);
    TransformInterpolator::Transform3D halfway;
    Interpolator::InterpolateTransform3d(from, to, halfway, 0.5f);
    EXPECT_FLOAT_EQ(halfway.origin.x, 1.0f);
    EXPECT_NEAR(halfway.basis.rows[0][0], std::sqrt(0.5f), 1e-5f);
    EXPECT_NEAR(halfway.basis.rows[0][2], std::sqrt(0.5f), 1e-5f);
    EXPECT_NEAR(halfway.basis.rows[1][1], 1.0f, 1e-5f);

    // A scaled slerp turns the axes and lerps their lengths.
    Interpolator::InterpolateBasisViaMethod(identity, scaledQuarter, halfway.basis, 0.5f,
                                            Interpolator::INTERP_SCALED_SLERP);
    EXPECT_NEAR(Math::Length(halfway.basis.Column(0)), 1.5f, 1e-4f);
    EXPECT_NEAR(halfway.basis.rows[0][0], 1.5f * std::sqrt(0.5f), 1e-4f);
    EXPECT_NE(Interpolator::ChecksumTransform3d(from), Interpolator::ChecksumTransform3d(to));
}

// ---- the utilities ----------------------------------------------------------------------------------------------

TEST(Utilities, BaseTypesDependenciesAndFrees) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid mesh = NewMesh(s.meshes);
        MeshAddSurfaceFromArrays(s.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, QuadArrays());
        const Core::Rid multimesh = NewMultimesh(s.meshes);
        s.meshes.MultimeshAllocateData(multimesh, 2, RSE::MULTIMESH_TRANSFORM_3D);
        s.meshes.MultimeshSetMesh(multimesh, mesh);
        EXPECT_EQ(s.utilities.GetBaseType(mesh), RSE::INSTANCE_MESH);
        EXPECT_EQ(s.utilities.GetBaseType(multimesh), RSE::INSTANCE_MULTIMESH);
        EXPECT_EQ(s.utilities.GetBaseType(Core::Rid()), RSE::INSTANCE_NONE);

        // An instance of the multimesh depends on it and on its mesh.
        Heard heard;
        DependencyTracker tracker;
        tracker.userdata = &heard;
        tracker.changedCallback = OnChanged;
        tracker.deletedCallback = OnDeleted;
        tracker.UpdateBegin();
        s.utilities.BaseUpdateDependency(multimesh, &tracker);
        tracker.UpdateEnd();
        s.meshes.MultimeshSetVisibleInstances(multimesh, 1);
        EXPECT_TRUE(heard.HeardChange(Dependency::DEPENDENCY_CHANGED_MULTIMESH_VISIBLE_INSTANCES));
        s.meshes.MeshSurfaceSetMaterial(mesh, 0, Core::Rid());
        EXPECT_TRUE(heard.HeardChange(Dependency::DEPENDENCY_CHANGED_MATERIAL));

        // Free asks each storage in Godot's order.
        Core::Image image = Core::Image::Create(4, 4, false, Core::ImageFormat::Rgba8).Value();
        const Core::Rid texture = s.textures.TextureAllocate();
        s.textures.Texture2dInitialize(texture, image);
        const Core::Rid material = s.materials.MaterialAllocate();
        s.materials.MaterialInitialize(material);
        EXPECT_TRUE(s.utilities.Free(material));
        EXPECT_TRUE(s.utilities.Free(texture));
        EXPECT_TRUE(s.utilities.Free(multimesh));
        EXPECT_TRUE(s.utilities.Free(mesh));
        EXPECT_FALSE(s.utilities.Free(mesh)); // gone
        EXPECT_EQ(heard.deleted.size(), 2u);  // the multimesh, then its mesh
        EXPECT_EQ(s.utilities.GetBaseType(mesh), RSE::INSTANCE_NONE);
    }
    ExpectValidationClean(*test.device);
}

TEST(Utilities, VisibilityNotifiersCallNowOrThroughTheSink) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        int entered = 0;
        int exited = 0;
        const Core::Rid notifier = s.utilities.VisibilityNotifierAllocate();
        s.utilities.VisibilityNotifierInitialize(notifier);
        EXPECT_EQ(s.utilities.GetBaseType(notifier), RSE::INSTANCE_VISIBLITY_NOTIFIER);
        const Math::AABB box{Math::Vec3(1.0f), Math::Vec3(3.0f)};
        s.utilities.VisibilityNotifierSetAabb(notifier, box);
        EXPECT_EQ(s.utilities.VisibilityNotifierGetAabb(notifier), box);
        s.utilities.VisibilityNotifierSetCallbacks(notifier, [&] { entered++; }, [&] { exited++; });

        s.utilities.VisibilityNotifierCall(notifier, true, false);
        EXPECT_EQ(entered, 1);
        s.utilities.VisibilityNotifierCall(notifier, false, true); // deferred, without a sink: at once
        EXPECT_EQ(exited, 1);
        std::vector<std::function<void()>> queued;
        s.utilities.SetCallDeferredSink([&](std::function<void()> call) { queued.push_back(std::move(call)); });
        s.utilities.VisibilityNotifierCall(notifier, true, true);
        EXPECT_EQ(entered, 1);
        ASSERT_EQ(queued.size(), 1u);
        queued[0]();
        EXPECT_EQ(entered, 2);

        EXPECT_TRUE(s.utilities.Free(notifier));
        EXPECT_EQ(s.utilities.GetBaseType(notifier), RSE::INSTANCE_NONE);
    }
    ExpectValidationClean(*test.device);
}

TEST(Utilities, ReportTheDevicesFeaturesMemoryAndLimits) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const std::pair<const char *, DataFormat> features[] = {
            {"rgtc", DataFormat::Bc5UnormBlock},     {"s3tc", DataFormat::Bc1RgbUnormBlock},
            {"bptc", DataFormat::Bc7UnormBlock},     {"etc2", DataFormat::Etc2R8G8B8UnormBlock},
            {"astc", DataFormat::Astc4x4UnormBlock}, {"astc_hdr", DataFormat::Astc4x4SfloatBlock},
        };
        for (const auto &[feature, format] : features) {
            EXPECT_EQ(s.utilities.HasOsFeature(feature),
                      rd.TextureIsFormatSupportedForUsage(format, TextureUsage::Sampling))
                << feature;
        }
        EXPECT_FALSE(s.utilities.HasOsFeature("engine:test_feature"));

        EXPECT_EQ(s.utilities.GetRenderingInfo(RSE::RENDERING_INFO_VIDEO_MEM_USED), 0u); // before the first update
        s.utilities.UpdateMemoryInfo();
        EXPECT_GT(s.utilities.GetRenderingInfo(RSE::RENDERING_INFO_TEXTURE_MEM_USED), 0u);
        EXPECT_GT(s.utilities.GetRenderingInfo(RSE::RENDERING_INFO_BUFFER_MEM_USED), 0u);
        EXPECT_GE(s.utilities.GetRenderingInfo(RSE::RENDERING_INFO_VIDEO_MEM_USED),
                  s.utilities.GetRenderingInfo(RSE::RENDERING_INFO_TEXTURE_MEM_USED));
        EXPECT_EQ(s.utilities.GetRenderingInfo(RSE::RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME), 0u); // the viewport's

        EXPECT_FALSE(s.utilities.GetVideoAdapterName().empty());
        EXPECT_FALSE(s.utilities.GetVideoAdapterVendor().empty());
        EXPECT_FALSE(s.utilities.GetVideoAdapterApiVersion().empty());
        EXPECT_EQ(s.utilities.GetVideoAdapterType(), rd.GetDeviceType());
        EXPECT_GT(s.utilities.GetMaximumViewportSize().x, 0);
        EXPECT_GT(s.utilities.GetMaximumViewportSize().y, 0);
        EXPECT_GT(s.utilities.GetMaximumShaderVaryings(), 0u);
        EXPECT_GE(s.utilities.GetMaximumUniformBufferSize(), 16384u); // Vulkan's least maxUniformBufferRange
    }
    ExpectValidationClean(*test.device);
}

TEST(Utilities, TimestampsAreTheDevices) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        // A frame's timestamps are read back when the device comes back to its frame.
        for (int frame = 0; frame < 4; frame++) {
            s.utilities.CaptureTimestampsBegin();
            s.utilities.CaptureTimestamp("engine:test_mark");
            SubmitAndSync(*test.device);
        }
        ASSERT_EQ(s.utilities.GetCapturedTimestampsCount(), 2u);
        EXPECT_EQ(s.utilities.GetCapturedTimestampName(0), "Frame Begin");
        EXPECT_EQ(s.utilities.GetCapturedTimestampName(1), "engine:test_mark");
        EXPECT_LE(s.utilities.GetCapturedTimestampCpuTime(0), s.utilities.GetCapturedTimestampCpuTime(1));
        EXPECT_LE(s.utilities.GetCapturedTimestampGpuTime(0), s.utilities.GetCapturedTimestampGpuTime(1));
    }
    ExpectValidationClean(*test.device);
}
