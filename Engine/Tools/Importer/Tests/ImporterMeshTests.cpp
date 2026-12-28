// ImporterMesh (IMP-4) against Godot 4.8: the LODs generate_lods gives fixed meshes (Tests/References/Lods), and what
// Godot's scene import makes of a glb, LODs and shadow mesh included (Tests/References/LodPipeline), first from
// Godot's own ImporterMesh input and then through Runic's glTF import. Both references say how they were made.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "Importer.hpp"
#include "ImporterMesh.hpp"
#include "Math.hpp"

using namespace Runic::Importer;
using Runic::Content::ContentNamespace;
using Runic::Core::AssetId;
using Runic::Math::Vec2;
using Runic::Math::Vec3;
using Runic::Math::Vec4;
namespace fs = std::filesystem;

namespace {

const fs::path kReferences = RUNIC_IMPORTER_TEST_REFERENCES;

std::vector<std::uint8_t> Bytes(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// One case of a reference file: its name and its blobs by tag.
struct Case {
    std::string name;
    std::map<std::string, std::vector<std::uint8_t>> blobs;

    bool Has(const std::string &tag) const { return blobs.count(tag) != 0; }

    template <typename T> std::vector<T> Array(const std::string &tag) const {
        const auto found = blobs.find(tag);
        if (found == blobs.end()) {
            return {};
        }
        EXPECT_EQ(found->second.size() % sizeof(T), 0u) << name << " " << tag;
        std::vector<T> values(found->second.size() / sizeof(T));
        std::memcpy(values.data(), found->second.data(), values.size() * sizeof(T));
        return values;
    }

    std::int32_t Int(const std::string &tag) const {
        const std::vector<std::int32_t> values = Array<std::int32_t>(tag);
        EXPECT_EQ(values.size(), 1u) << name << " " << tag;
        return values.empty() ? 0 : values[0];
    }
};

// The layout make_lods.gd and dump_import.gd write: a magic, a version, a case count, then per case a name and its
// blobs until "end".
std::vector<Case> ReadReference(const fs::path &file, const char (&magic)[5]) {
    const std::vector<std::uint8_t> bytes = Bytes(file);
    std::size_t at = 0;
    const auto u32 = [&] {
        std::uint32_t value = 0;
        EXPECT_LE(at + sizeof(value), bytes.size());
        std::memcpy(&value, bytes.data() + at, sizeof(value));
        at += sizeof(value);
        return value;
    };
    const auto text = [&] {
        const std::uint32_t length = u32();
        std::string value(reinterpret_cast<const char *>(bytes.data() + at), length);
        at += length;
        return value;
    };
    std::vector<Case> cases;
    if (bytes.size() < 12 || std::memcmp(bytes.data(), magic, 4) != 0) {
        ADD_FAILURE() << file << " is not a reference file";
        return cases;
    }
    at = 4;
    EXPECT_EQ(u32(), 1u) << file;
    const std::uint32_t count = u32();
    for (std::uint32_t i = 0; i < count && at < bytes.size(); ++i) {
        Case c;
        c.name = text();
        for (std::string tag = text(); tag != "end"; tag = text()) {
            const std::uint32_t length = u32();
            c.blobs[tag].assign(bytes.begin() + std::ptrdiff_t(at), bytes.begin() + std::ptrdiff_t(at + length));
            at += length;
        }
        cases.push_back(std::move(c));
    }
    EXPECT_EQ(at, bytes.size()) << file;
    return cases;
}

std::vector<std::uint32_t> Indices(const Case &c, const std::string &tag) {
    const std::vector<std::int32_t> values = c.Array<std::int32_t>(tag);
    return {values.begin(), values.end()};
}

// Godot's arrays for a surface, under a tag prefix.
MeshSurfaceArrays Arrays(const Case &c, const std::string &prefix) {
    MeshSurfaceArrays arrays;
    arrays.positions = c.Array<Vec3>(prefix + "positions");
    arrays.normals = c.Array<Vec3>(prefix + "normals");
    arrays.tangents = c.Array<Vec4>(prefix + "tangents");
    arrays.colors = c.Array<Vec4>(prefix + "colors");
    arrays.uvs = c.Array<Vec2>(prefix + "uvs");
    arrays.uv2s = c.Array<Vec2>(prefix + "uv2s");
    arrays.bones = c.Array<std::int32_t>(prefix + "bones");
    arrays.weights = c.Array<float>(prefix + "weights");
    arrays.indices = Indices(c, prefix + "indices");
    return arrays;
}

// Godot's LODs under a tag prefix: the distance bit for bit, the indices exactly.
void ExpectLods(const Case &c, const std::string &prefix, const std::vector<MeshLod> &lods) {
    const std::int32_t count = c.Int(prefix + "lod_count");
    ASSERT_EQ(lods.size(), std::size_t(count)) << c.name << " " << prefix;
    for (std::int32_t i = 0; i < count; ++i) {
        const std::string lod = prefix + "lod" + std::to_string(i) + "_";
        const std::vector<float> distance = c.Array<float>(lod + "distance");
        ASSERT_EQ(distance.size(), 1u);
        EXPECT_EQ(std::memcmp(&lods[std::size_t(i)].distance, distance.data(), sizeof(float)), 0)
            << c.name << " " << lod << ": " << lods[std::size_t(i)].distance << " against Godot's " << distance[0];
        EXPECT_EQ(lods[std::size_t(i)].indices, Indices(c, lod + "indices")) << c.name << " " << lod;
    }
}

// Godot's final normals went through the RenderingServer's storage, 16 bits per axis-and-angle coordinate (with the
// tangent it adds), so they are compared within that storage's error: measured at 1.1e-4 for the wobbly sphere.
constexpr float kStoredNormalTolerance = 1.0f / 4096.0f;

// The normals the steps carried: each one exactly an input normal of a vertex with the same position and uv, and
// within the storage's error of Godot's stored one.
void ExpectNormals(const Case &c, const std::vector<Vec3> &positions, const std::vector<Vec2> &uvs,
                   const std::vector<Vec3> &normals) {
    const std::vector<Vec3> inPositions = c.Array<Vec3>("s0_in_positions");
    const std::vector<Vec2> inUvs = c.Array<Vec2>("s0_in_uvs");
    const std::vector<Vec3> inNormals = c.Array<Vec3>("s0_in_normals");
    const std::vector<Vec3> stored = c.Array<Vec3>("s0_out_normals");
    ASSERT_EQ(normals.size(), stored.size()) << c.name;
    ASSERT_EQ(normals.size(), positions.size()) << c.name;
    for (std::size_t i = 0; i < normals.size(); ++i) {
        bool carried = false;
        for (std::size_t j = 0; j < inPositions.size() && !carried; ++j) {
            carried = inPositions[j] == positions[i] && inUvs[j] == uvs[i] && inNormals[j] == normals[i];
        }
        EXPECT_TRUE(carried) << c.name << " vertex " << i;
        for (int k = 0; k < 3; ++k) {
            EXPECT_NEAR(normals[i][k], stored[i][k], kStoredNormalTolerance) << c.name << " vertex " << i;
        }
    }
}

// The same triangles with the other winding: Godot's corner order (a, c, b) against Runic's (a, b, c).
std::vector<std::uint32_t> OtherWinding(std::vector<std::uint32_t> indices) {
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        std::swap(indices[i + 1], indices[i + 2]);
    }
    return indices;
}

} // namespace

// Every case of make_lods.gd: plain, coloured, without normals, mirrored tangents, hard edges at two merge angles,
// small islands, a blend shape, and skinning with four and eight weights, posed and not.
TEST(ImporterMeshLods, GenerateLodsGivesGodotsLevelsBitForBit) {
    const std::vector<Case> cases = ReadReference(kReferences / "Lods/lods.bin", "RLOD");
    ASSERT_EQ(cases.size(), 11u);
    for (const Case &c : cases) {
        ImporterMesh mesh;
        ImporterSurface surface;
        surface.arrays = Arrays(c, "");
        surface.eightBoneWeights = c.Int("eight_weights") != 0;
        for (std::int32_t i = 0; i < c.Int("blend_shapes"); ++i) {
            mesh.blendShapes.push_back("shape");
            MeshSurfaceArrays shape;
            shape.positions = surface.arrays.positions;
            surface.blendShapes.push_back(std::move(shape));
        }
        mesh.surfaces.push_back(std::move(surface));
        std::vector<BoneTransform> pose;
        const std::vector<float> transforms = c.Array<float>("bone_transforms");
        for (std::size_t i = 0; i + 12 <= transforms.size(); i += 12) {
            BoneTransform bone;
            for (int row = 0; row < 3; ++row) {
                bone.basis.rows[std::size_t(row)] =
                    Vec3(transforms[i + row * 3], transforms[i + row * 3 + 1], transforms[i + row * 3 + 2]);
            }
            bone.origin = Vec3(transforms[i + 9], transforms[i + 10], transforms[i + 11]);
            pose.push_back(bone);
        }
        const auto generated = mesh.GenerateLods(c.Array<float>("merge_angle").at(0), pose);
        ASSERT_TRUE(generated.HasValue()) << c.name << ": " << generated.GetError().message;
        ExpectLods(c, "", mesh.surfaces[0].lods);
    }
}

TEST(ImporterMeshLods, AnIndexCountNotInTrianglesFailsAsGodotDoes) {
    ImporterMesh mesh;
    ImporterSurface surface;
    surface.arrays.positions = {Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)};
    surface.arrays.indices = {0, 1, 2, 0};
    mesh.surfaces.push_back(surface);
    EXPECT_FALSE(mesh.GenerateLods().HasValue());
}

TEST(ImporterMeshLods, NoShadowMeshForBlendShapesOrSkins) {
    ImporterMesh mesh;
    ImporterSurface surface;
    surface.arrays.positions = {Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)};
    surface.arrays.indices = {0, 1, 2};
    surface.arrays.bones = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    mesh.surfaces.push_back(surface);
    ASSERT_TRUE(mesh.CreateShadowMesh().HasValue());
    EXPECT_EQ(mesh.ShadowMesh(), nullptr);
}

TEST(ImporterMeshLods, StoredLodsAreSortedUniqueAndSmaller) {
    const std::vector<MeshLod> lods = {
        {0.5f, {0, 1, 2}},  {0.0f, {0, 1, 2}}, {0.5f, {0, 2, 3}},
        {0.25f, {0, 1, 2}}, {0.75f, {}},       {1.0f, {0, 1, 2, 0, 2, 3}},
    };
    const std::vector<MeshLod> stored = LodsAsStored(lods, 6);
    ASSERT_EQ(stored.size(), 2u);
    EXPECT_EQ(stored[0].distance, 0.25f);
    EXPECT_EQ(stored[1].distance, 0.5f);
    EXPECT_EQ(stored[1].indices, (std::vector<std::uint32_t>{0, 2, 3})); // the last list of a repeated distance
}

// Godot's ImporterMesh input for each mesh of lod_pipeline.glb, through generate_lods, create_shadow_mesh and
// optimize_indices, gives the imported ArrayMesh exactly: vertices, indices, LODs, shadow mesh.
TEST(ImporterMeshPipeline, TheThreeStepsGiveGodotsImportedMesh) {
    const std::vector<Case> cases = ReadReference(kReferences / "LodPipeline/lod_pipeline.bin", "RLPI");
    ASSERT_EQ(cases.size(), 2u);
    for (const Case &c : cases) {
        ASSERT_EQ(c.Int("surfaces"), 1) << c.name;
        ImporterMesh mesh;
        ImporterSurface surface;
        surface.arrays = Arrays(c, "s0_in_");
        mesh.surfaces.push_back(std::move(surface));
        ASSERT_TRUE(mesh.GenerateLods().HasValue());
        ASSERT_TRUE(mesh.CreateShadowMesh().HasValue());
        mesh.OptimizeIndices();

        const MeshSurfaceArrays &out = mesh.surfaces[0].arrays;
        EXPECT_EQ(out.positions, c.Array<Vec3>("s0_out_positions")) << c.name;
        ExpectNormals(c, out.positions, out.uvs, out.normals);
        EXPECT_EQ(out.uvs, c.Array<Vec2>("s0_out_uvs")) << c.name;
        EXPECT_EQ(out.indices, Indices(c, "s0_out_indices")) << c.name;
        ExpectLods(c, "s0_out_", LodsAsStored(mesh.surfaces[0].lods, out.indices.size()));

        ASSERT_EQ(c.Int("s0_shadow"), 1) << c.name;
        ASSERT_NE(mesh.ShadowMesh(), nullptr);
        const ImporterSurface &shadow = mesh.ShadowMesh()->surfaces.at(0);
        EXPECT_EQ(shadow.arrays.positions, c.Array<Vec3>("s0_shadow_positions")) << c.name;
        EXPECT_EQ(shadow.arrays.indices, Indices(c, "s0_shadow_indices")) << c.name;
        ExpectLods(c, "s0_shadow_", LodsAsStored(shadow.lods, shadow.arrays.indices.size()));
    }
}

// Runic's import of the same glb, in a project and back from the cache: the surfaces, LODs and shadow surfaces are
// Godot's, with Runic's counter-clockwise winding.
TEST(ImporterMeshPipeline, AnImportedGlbGetsGodotsLodsAndShadowMesh) {
    const fs::path root = fs::temp_directory_path() / "runic_importer_lod_pipeline";
    fs::remove_all(root);
    fs::create_directories(root / "Content/Lods");
    fs::copy_file(kReferences / "LodPipeline/lod_pipeline.glb", root / "Content/Lods/lod_pipeline.glb");
    ImportSpec spec;
    spec.contentRoot = root;
    spec.cacheFolder = root / "Build/Cache";
    spec.contentNamespace = ContentNamespace::Engine;
    std::uint64_t nextId = 0x100;
    spec.newAssetId = [&] { return AssetId(++nextId); };
    const ImportReport report = ImportFolder(spec);
    ASSERT_EQ(report.failed, 0u) << (report.problems.empty() ? std::string() : report.problems[0]);
    ASSERT_EQ(report.entries.size(), 1u);
    const auto cache = ImportCache::Open(spec.cacheFolder);
    ASSERT_TRUE(cache.HasValue());
    const auto asset = cache.Value().LoadAsset(report.entries[0].id);
    ASSERT_TRUE(asset.HasValue()) << asset.GetError().message;
    fs::remove_all(root);

    const std::vector<Case> cases = ReadReference(kReferences / "LodPipeline/lod_pipeline.bin", "RLPI");
    ASSERT_EQ(asset.Value().surfaces.size(), cases.size());
    ASSERT_EQ(asset.Value().shadowSurfaces.size(), cases.size());
    for (const Case &c : cases) {
        const auto node = std::find(asset.Value().surfaceNodes.begin(), asset.Value().surfaceNodes.end(), c.name);
        ASSERT_NE(node, asset.Value().surfaceNodes.end()) << c.name;
        const std::size_t at = std::size_t(node - asset.Value().surfaceNodes.begin());
        const ImportedMesh &surface = asset.Value().surfaces[at];
        EXPECT_EQ(surface.positions, c.Array<Vec3>("s0_out_positions")) << c.name;
        ExpectNormals(c, surface.positions, surface.uvs, surface.normals);
        EXPECT_EQ(surface.uvs, c.Array<Vec2>("s0_out_uvs")) << c.name;
        EXPECT_EQ(surface.indices, OtherWinding(Indices(c, "s0_out_indices"))) << c.name;
        ASSERT_EQ(surface.lods.size(), std::size_t(c.Int("s0_out_lod_count"))) << c.name;
        for (std::size_t i = 0; i < surface.lods.size(); ++i) {
            const std::string lod = "s0_out_lod" + std::to_string(i) + "_";
            EXPECT_EQ(surface.lods[i].distance, c.Array<float>(lod + "distance").at(0)) << c.name << " " << lod;
            EXPECT_EQ(surface.lods[i].indices, OtherWinding(Indices(c, lod + "indices"))) << c.name << " " << lod;
        }
        const ImportedMesh &shadow = asset.Value().shadowSurfaces[at];
        EXPECT_EQ(shadow.positions, c.Array<Vec3>("s0_shadow_positions")) << c.name;
        EXPECT_EQ(shadow.indices, OtherWinding(Indices(c, "s0_shadow_indices"))) << c.name;
        EXPECT_TRUE(shadow.normals.empty());
        ASSERT_EQ(shadow.lods.size(), std::size_t(c.Int("s0_shadow_lod_count"))) << c.name;
    }
}
