// IMP-1: a project's sources into Build/Cache — the test region's glTF with its suffixes, images into GPU formats,
// the .runicmeta made once, and an import again with the same settings changing nothing.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Importer.hpp"
#include "Math.hpp"

using namespace Runic::Importer;
using Runic::Content::ContentId;
using Runic::Content::ContentNamespace;
using Runic::Core::AssetId;
using Runic::Core::ImageFormat;
using Runic::Math::Vec3;
namespace fs = std::filesystem;

namespace {

const fs::path kData = RUNIC_IMPORTER_TEST_DATA;

// A project in a temporary folder: Content/TestRegion holds the test data.
class ImporterProject : public ::testing::Test {
  protected:
    void SetUp() override {
        root = fs::temp_directory_path() /
               ("runic_importer_" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
        fs::remove_all(root);
        fs::create_directories(root / "Content/TestRegion");
        for (const char *file : {"test_region.glb", "rock_albedo.png", "leaf.png", "stone.jpg"}) {
            fs::copy_file(kData / file, root / "Content/TestRegion" / file);
        }
        spec.contentRoot = root;
        spec.cacheFolder = root / "Build/Cache";
        spec.contentNamespace = ContentNamespace::Engine;
        spec.newAssetId = [this] { return AssetId(++nextId); };
    }
    void TearDown() override { fs::remove_all(root); }

    const ImportedEntry &Entry(const ImportReport &report, const std::string &file) {
        const auto found = std::find_if(report.entries.begin(), report.entries.end(),
                                        [&](const ImportedEntry &e) { return e.source.filename() == file; });
        EXPECT_NE(found, report.entries.end()) << file;
        return *found;
    }

    ImportedAsset Region(const ImportReport &report) {
        const auto cache = ImportCache::Open(spec.cacheFolder);
        EXPECT_TRUE(cache.HasValue());
        const auto asset = cache.Value().LoadAsset(Entry(report, "test_region.glb").id);
        EXPECT_TRUE(asset.HasValue()) << asset.GetError().message;
        return asset.Value();
    }

    fs::path root;
    ImportSpec spec;
    std::uint64_t nextId = 0x100;
};

std::vector<std::uint8_t> Bytes(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string Text(const fs::path &file) {
    const std::vector<std::uint8_t> bytes = Bytes(file);
    return {bytes.begin(), bytes.end()};
}

// The face normal of a triangle by its winding.
Vec3 Winding(const ImportedMesh &mesh, std::size_t triangle) {
    const Vec3 a = mesh.positions[mesh.indices[triangle * 3]];
    const Vec3 b = mesh.positions[mesh.indices[triangle * 3 + 1]];
    const Vec3 c = mesh.positions[mesh.indices[triangle * 3 + 2]];
    return Runic::Math::Cross(b - a, c - a);
}

} // namespace

TEST(ImporterNames, ContentNamesComeFromPaths) {
    EXPECT_EQ(ContentNameFromPath("Content/TestRegion/Test Region.glb", ContentNamespace::Engine).Value().Text(),
              "engine:test_region/test_region");
    EXPECT_EQ(ContentNameFromPath("Content/Rocks/RockAlbedo.PNG", ContentNamespace::Game).Value().Text(),
              "game:rocks/rock_albedo");
    EXPECT_EQ(ContentNameFromPath("Assets/tree-01.glb", ContentNamespace::Game).Value().Text(), "game:assets/tree_01");
    EXPECT_FALSE(ContentNameFromPath("Content/.glb", ContentNamespace::Game).HasValue());
    EXPECT_TRUE(IsImportable("a/b.GLB"));
    EXPECT_TRUE(IsImportable("a/b.jpeg"));
    EXPECT_FALSE(IsImportable("a/b.glb.runicmeta"));
    EXPECT_FALSE(IsImportable("a/b.blend"));
}

TEST_F(ImporterProject, AFolderImportsThenImportsAgainAndChangesNothing) {
    const ImportReport first = ImportFolder(spec);
    EXPECT_TRUE(first.problems.size() == 1) << (first.problems.empty() ? "" : first.problems[0]); // the Guide's lines
    EXPECT_EQ(first.imported, 4u);
    EXPECT_EQ(first.failed, 0u);
    for (const ImportedEntry &entry : first.entries) {
        EXPECT_TRUE(entry.metaCreated);
        EXPECT_TRUE(fs::exists(root / (entry.source.string() + ".runicmeta")));
    }
    const auto cacheFiles = [this] {
        std::vector<std::pair<fs::path, std::vector<std::uint8_t>>> files;
        for (const auto &file : fs::directory_iterator(spec.cacheFolder)) {
            files.emplace_back(file.path(), Bytes(file.path()));
        }
        std::sort(files.begin(), files.end());
        return files;
    };
    const auto before = cacheFiles();
    EXPECT_EQ(before.size(), 4u);
    const auto writtenAt = fs::last_write_time(before.front().first);

    const ImportReport again = ImportFolder(spec);
    EXPECT_EQ(again.imported, 0u);
    EXPECT_EQ(again.unchanged, 4u);
    for (const ImportedEntry &entry : again.entries) {
        EXPECT_FALSE(entry.metaCreated);
        EXPECT_EQ(entry.id, Entry(first, entry.source.filename().string()).id); // the meta kept the ID
    }
    EXPECT_EQ(cacheFiles(), before);
    EXPECT_EQ(fs::last_write_time(before.front().first), writtenAt);
}

TEST_F(ImporterProject, AChangedSettingImportsOnlyThatAsset) {
    const ImportReport first = ImportFolder(spec);
    const fs::path meta = root / "Content/TestRegion/leaf.png.runicmeta";
    auto read = ReadRunicMeta(Text(meta));
    ASSERT_TRUE(read.HasValue());
    RunicMeta changed = read.Value();
    changed.texture.compression = TextureCompression::Lossless;
    std::ofstream(meta) << WriteRunicMeta(changed);
    const ImportReport again = ImportFolder(spec);
    EXPECT_EQ(again.imported, 1u);
    EXPECT_EQ(again.unchanged, 3u);
    EXPECT_EQ(Entry(again, "leaf.png").outcome, ImportOutcome::Imported);
    const auto cache = ImportCache::Open(spec.cacheFolder);
    const auto leaf = cache.Value().LoadTexture(Entry(first, "leaf.png").id);
    ASSERT_TRUE(leaf.HasValue());
    EXPECT_EQ(leaf.Value().image.Format(), ImageFormat::Rgba8);
}

TEST_F(ImporterProject, TheTestRegionImportsWithItsSuffixes) {
    const ImportReport report = ImportFolder(spec);
    const ImportedEntry &entry = Entry(report, "test_region.glb");
    EXPECT_EQ(entry.outcome, ImportOutcome::Imported);
    EXPECT_EQ(entry.name.Text(), "engine:test_region/test_region");
    const ImportedAsset asset = Region(report);
    EXPECT_EQ(asset.source, "Content/TestRegion/test_region.glb");
    // Visual: Ground, Ramp, Step, Ledge; Wall and Pillar are collision only; the Guide's lines are skipped.
    EXPECT_EQ(asset.surfaceNodes, (std::vector<std::string>{"Ground", "Ramp", "Step", "Ledge"}));
    ASSERT_EQ(asset.collisionMeshes.size(), 6u);
    const std::vector<std::pair<std::string, CollisionMeshKind>> expected = {
        {"Ground", CollisionMeshKind::Triangles}, {"Ramp", CollisionMeshKind::Triangles},
        {"Step", CollisionMeshKind::Triangles},   {"Wall", CollisionMeshKind::Triangles},
        {"Pillar", CollisionMeshKind::Convex},    {"Ledge", CollisionMeshKind::Triangles}};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(asset.collisionMeshes[i].node, expected[i].first);
        EXPECT_EQ(asset.collisionMeshes[i].kind, expected[i].second);
    }
    ASSERT_EQ(report.problems.size(), 1u);
    EXPECT_NE(report.problems[0].find("Guide"), std::string::npos) << report.problems[0];
    // A box keeps its 24 flat-shaded vertices after welding; its 36 indices.
    EXPECT_EQ(asset.surfaces[0].positions.size(), 24u);
    EXPECT_EQ(asset.surfaces[0].indices.size(), 36u);
    EXPECT_EQ(asset.surfaces[0].uvs.size(), 24u);
    // The Ramp sits where its node put it: from x 4 to 12, z -10 to -6.
    float minX = 1e9f, maxX = -1e9f;
    for (const Vec3 &p : asset.surfaces[1].positions) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
    }
    EXPECT_NEAR(minX, 4.0f, 1e-5f);
    EXPECT_NEAR(maxX, 12.0f, 1e-5f);
}

TEST_F(ImporterProject, AMirroredNodeTurnsItsWinding) {
    const ImportedAsset asset = Region(ImportFolder(spec));
    const ImportedMesh &ledge = asset.surfaces[3];
    // Mirrored on x: the box centred at x 12 is now at x -12.
    float sumX = 0.0f;
    for (const Vec3 &p : ledge.positions) {
        sumX += p.x;
    }
    EXPECT_NEAR(sumX / float(ledge.positions.size()), -12.0f, 1e-4f);
    // Every triangle still faces out: its winding agrees with its vertices' normals.
    for (std::size_t t = 0; t < ledge.indices.size() / 3; ++t) {
        EXPECT_GT(Runic::Math::Dot(Winding(ledge, t), ledge.normals[ledge.indices[t * 3]]), 0.0f) << t;
    }
}

TEST_F(ImporterProject, ThePresetDecidesTheCollisionOfNodesWithoutASuffix) {
    ImportFolder(spec);
    const fs::path meta = root / "Content/TestRegion/test_region.glb.runicmeta";
    RunicMeta changed = ReadRunicMeta(Text(meta)).Value();
    changed.mesh.collision = CollisionPreset::None;
    std::ofstream(meta) << WriteRunicMeta(changed);
    const ImportReport report = ImportFolder(spec);
    const ImportedAsset asset = Region(report);
    EXPECT_EQ(asset.collisionMeshes.size(), 4u); // Ramp, Step, Wall, Pillar: the suffixed nodes only
    changed.mesh.collision = CollisionPreset::SimplifiedMesh;
    std::ofstream(meta) << WriteRunicMeta(changed);
    const ImportedAsset simplified = Region(ImportFolder(spec));
    EXPECT_EQ(simplified.collisionMeshes.front().kind, CollisionMeshKind::Simplified);
}

TEST_F(ImporterProject, ImagesBecomeGpuTextures) {
    const ImportReport report = ImportFolder(spec);
    const auto cache = ImportCache::Open(spec.cacheFolder).Value();
    const ImportedTexture rock = cache.LoadTexture(Entry(report, "rock_albedo.png").id).Value();
    EXPECT_EQ(rock.image.Format(), ImageFormat::Dxt1); // opaque colour on desktop
    EXPECT_TRUE(rock.image.HasMipmaps());
    EXPECT_TRUE(rock.srgb);
    EXPECT_EQ(cache.LoadTexture(Entry(report, "leaf.png").id).Value().image.Format(), ImageFormat::Dxt5);
    EXPECT_EQ(cache.LoadTexture(Entry(report, "stone.jpg").id).Value().image.Format(), ImageFormat::Dxt1);
    // High quality on desktop is BC7; mobile is ETC2.
    const fs::path meta = root / "Content/TestRegion/rock_albedo.png.runicmeta";
    RunicMeta changed = ReadRunicMeta(Text(meta)).Value();
    changed.texture.highQuality = true;
    std::ofstream(meta) << WriteRunicMeta(changed);
    ImportFolder(spec);
    EXPECT_EQ(ImportCache::Open(spec.cacheFolder).Value().LoadTexture(changed.id).Value().image.Format(),
              ImageFormat::BptcRgba);
    changed.texture.highQuality = false;
    changed.texture.platform = TexturePlatform::Mobile;
    std::ofstream(meta) << WriteRunicMeta(changed);
    ImportFolder(spec);
    EXPECT_EQ(ImportCache::Open(spec.cacheFolder).Value().LoadTexture(changed.id).Value().image.Format(),
              ImageFormat::Etc2Rgb8);
}

TEST_F(ImporterProject, TheCacheFindsByIdAndName) {
    const ImportReport report = ImportFolder(spec);
    const auto cache = ImportCache::Open(spec.cacheFolder);
    ASSERT_TRUE(cache.HasValue());
    EXPECT_EQ(cache.Value().Entries().size(), 4u);
    EXPECT_TRUE(cache.Value().Problems().empty());
    const auto *byName = cache.Value().Find(ContentId::Of("engine:test_region/stone"));
    ASSERT_NE(byName, nullptr);
    EXPECT_EQ(byName->id, Entry(report, "stone.jpg").id);
    EXPECT_EQ(byName->kind, AssetSourceKind::Texture);
    EXPECT_NE(cache.Value().Find(Entry(report, "test_region.glb").id), nullptr);
    EXPECT_EQ(cache.Value().Find(AssetId(1)), nullptr);
    EXPECT_FALSE(cache.Value().LoadAsset(byName->id).HasValue()); // a texture is no mesh asset
}

TEST_F(ImporterProject, ABrokenSourceFailsAlone) {
    std::ofstream(root / "Content/TestRegion/broken.png") << "not a png";
    const ImportReport report = ImportFolder(spec);
    EXPECT_EQ(report.failed, 1u);
    EXPECT_EQ(report.imported, 4u);
    EXPECT_EQ(Entry(report, "broken.png").outcome, ImportOutcome::Failed);
    EXPECT_TRUE(std::any_of(report.problems.begin(), report.problems.end(),
                            [](const std::string &p) { return p.find("broken.png") != std::string::npos; }));
}
