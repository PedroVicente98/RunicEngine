// IMP-1: the cache's files, read back as written and checked before they are trusted.

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "ImportedAssets.hpp"

using namespace Runic::Importer;
using Runic::Content::ContentId;
using Runic::Core::AssetId;
using Runic::Core::Image;
using Runic::Core::ImageFormat;
using Runic::Math::Vec2;
using Runic::Math::Vec3;

namespace {

ImportedAsset Asset() {
    ImportedAsset asset;
    asset.id = AssetId(42);
    asset.name = ContentId::Of("engine:test_region/test_region");
    asset.source = "Content/TestRegion/test_region.glb";
    ImportedMesh mesh;
    mesh.positions = {Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -1.0f)};
    mesh.normals = {Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)};
    mesh.uvs = {Vec2(0.0f), Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f)};
    mesh.indices = {0, 1, 2};
    asset.surfaces = {mesh};
    asset.surfaceNodes = {"Ground"};
    asset.collisionMeshes = {{"Ground", CollisionMeshKind::Triangles, mesh},
                             {"Pillar", CollisionMeshKind::Convex, mesh}};
    return asset;
}

} // namespace

TEST(ImportedAssets, AnAssetRoundTrips) {
    const std::vector<std::uint8_t> bytes = WriteImportedAsset(Asset(), 0x1234);
    EXPECT_EQ(PeekImportStamp(bytes).Value(), 0x1234u);
    const auto read = ReadImportedAsset(bytes);
    ASSERT_TRUE(read.HasValue()) << read.GetError().message;
    EXPECT_EQ(read.Value().id, AssetId(42));
    EXPECT_EQ(read.Value().name.Text(), "engine:test_region/test_region");
    EXPECT_EQ(read.Value().source, "Content/TestRegion/test_region.glb");
    ASSERT_EQ(read.Value().surfaces.size(), 1u);
    EXPECT_EQ(read.Value().surfaces[0].positions[1], Vec3(1.0f, 0.0f, 0.0f));
    EXPECT_EQ(read.Value().surfaces[0].uvs[2], Vec2(0.0f, 1.0f));
    EXPECT_EQ(read.Value().surfaceNodes[0], "Ground");
    ASSERT_EQ(read.Value().collisionMeshes.size(), 2u);
    EXPECT_EQ(read.Value().collisionMeshes[1].node, "Pillar");
    EXPECT_EQ(read.Value().collisionMeshes[1].kind, CollisionMeshKind::Convex);
    EXPECT_EQ(WriteImportedAsset(read.Value(), 0x1234), bytes);
}

TEST(ImportedAssets, ATextureRoundTrips) {
    ImportedTexture texture;
    texture.id = AssetId(7);
    texture.name = ContentId::Of("engine:test_region/leaf");
    texture.source = "Content/TestRegion/leaf.png";
    texture.srgb = false;
    texture.image = Image::Create(8, 4, true, ImageFormat::Rgba8).Value();
    const auto bytes = WriteImportedTexture(texture, 99);
    const auto read = ReadImportedTexture(bytes);
    ASSERT_TRUE(read.HasValue()) << read.GetError().message;
    EXPECT_FALSE(read.Value().srgb);
    EXPECT_EQ(read.Value().image.Width(), 8u);
    EXPECT_TRUE(read.Value().image.HasMipmaps());
    EXPECT_EQ(read.Value().image.Pixels().size(), texture.image.Pixels().size());
    EXPECT_FALSE(ReadImportedAsset(bytes).HasValue()); // a texture is no asset
}

TEST(ImportedAssets, AChangedByteFailsTheChecksum) {
    std::vector<std::uint8_t> bytes = WriteImportedAsset(Asset(), 1);
    bytes[bytes.size() - 5] ^= 0x40;
    const auto read = ReadImportedAsset(bytes);
    ASSERT_FALSE(read.HasValue());
    EXPECT_NE(read.GetError().message.find("checksum"), std::string::npos) << read.GetError().message;
    bytes.resize(10);
    EXPECT_FALSE(PeekImportStamp(bytes).HasValue());
}
