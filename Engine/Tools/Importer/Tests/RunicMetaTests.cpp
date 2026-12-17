// IMP-1: the .runicmeta beside every imported source.

#include <gtest/gtest.h>

#include <string>

#include "RunicMeta.hpp"

using namespace Runic::Importer;
using Runic::Content::ContentId;
using Runic::Core::AssetId;

TEST(RunicMeta, RoundTripsThroughItsCanonicalText) {
    RunicMeta meta;
    meta.id = AssetId(0x00f3a91c2b7d4e10ull);
    meta.name = ContentId::Of("engine:test_region/leaf");
    meta.kind = AssetSourceKind::Texture;
    meta.mesh.collision = CollisionPreset::SimplifiedMesh;
    meta.texture.platform = TexturePlatform::Mobile;
    meta.texture.highQuality = true;
    meta.texture.normalMap = true;
    const std::string text = WriteRunicMeta(meta);
    EXPECT_NE(text.find("\"id\": \"00f3a91c2b7d4e10\""), std::string::npos) << text;
    EXPECT_NE(text.find("\"collision\": \"simplified_mesh\""), std::string::npos) << text;
    EXPECT_EQ(text.back(), '\n');
    const auto read = ReadRunicMeta(text, "leaf.png.runicmeta");
    ASSERT_TRUE(read.HasValue()) << read.GetError().message;
    EXPECT_EQ(read.Value().id, meta.id);
    EXPECT_EQ(read.Value().name, meta.name);
    EXPECT_EQ(read.Value().kind, AssetSourceKind::Texture);
    EXPECT_EQ(read.Value().mesh.collision, CollisionPreset::SimplifiedMesh);
    EXPECT_EQ(read.Value().texture.platform, TexturePlatform::Mobile);
    EXPECT_TRUE(read.Value().texture.highQuality);
    EXPECT_TRUE(read.Value().texture.normalMap);
    EXPECT_EQ(WriteRunicMeta(read.Value()), text);
}

TEST(RunicMeta, LeftOutFieldsTakeTheirDefaults) {
    const auto read =
        ReadRunicMeta(R"({"runicmeta": 1, "id": "0000000000000007", "name": "engine:a/b", "kind": "mesh"})");
    ASSERT_TRUE(read.HasValue()) << read.GetError().message;
    EXPECT_EQ(read.Value().mesh.collision, CollisionPreset::VisualMesh);
    EXPECT_EQ(read.Value().texture.compression, TextureCompression::GpuCompressed);
    EXPECT_EQ(read.Value().texture.platform, TexturePlatform::Desktop);
    EXPECT_TRUE(read.Value().texture.mipmaps);
    EXPECT_TRUE(read.Value().texture.fixAlphaBorder);
}

TEST(RunicMeta, AWrongFieldIsAnErrorNamingIt) {
    const auto wrongValue = ReadRunicMeta(
        R"({"runicmeta": 1, "id": "0000000000000007", "name": "engine:a/b", "kind": "mesh", "mesh": {"collision": "hull"}})",
        "rock.glb.runicmeta");
    ASSERT_FALSE(wrongValue.HasValue());
    EXPECT_NE(wrongValue.GetError().message.find("rock.glb.runicmeta"), std::string::npos);
    EXPECT_NE(wrongValue.GetError().message.find("mesh.collision"), std::string::npos);
    EXPECT_NE(wrongValue.GetError().message.find("'hull'"), std::string::npos);
    const auto unknown = ReadRunicMeta(
        R"({"runicmeta": 1, "id": "0000000000000007", "name": "engine:a/b", "kind": "mesh", "colour": 3})");
    ASSERT_FALSE(unknown.HasValue());
    EXPECT_NE(unknown.GetError().message.find("colour"), std::string::npos);
    EXPECT_FALSE(ReadRunicMeta(R"({"runicmeta": 2, "id": "0000000000000007", "name": "engine:a/b", "kind": "mesh"})")
                     .HasValue());
    EXPECT_FALSE(ReadRunicMeta(R"({"runicmeta": 1, "id": "xyz", "name": "engine:a/b", "kind": "mesh"})").HasValue());
    EXPECT_FALSE(
        ReadRunicMeta(R"({"runicmeta": 1, "id": "0000000000000007", "name": "Rock", "kind": "mesh"})").HasValue());
    EXPECT_FALSE(ReadRunicMeta("not json").HasValue());
}
