// IMP-1, IMP-3: compression to the GPU formats through the Importer's compressors (Godot's etcpak, cvtt and astcenc
// modules), as of Godot 4.8. Godot's Image itself is Core's (Core's ImageTests.cpp).

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "Image.hpp"
#include "ImageCompressors.hpp"

using namespace Runic::Core;
using Runic::Importer::ImageCompressors;
using Runic::Math::Vec4;

namespace {

// A 64x64 image with every pixel from f(x, y) as RGBA 0..255.
template <class F> Image Make(ImageFormat format, F f, std::uint32_t side = 64) {
    std::vector<std::uint8_t> pixels;
    for (std::uint32_t y = 0; y < side; ++y) {
        for (std::uint32_t x = 0; x < side; ++x) {
            const auto [r, g, b, a] = f(x, y);
            pixels.insert(pixels.end(), {std::uint8_t(r), std::uint8_t(g), std::uint8_t(b), std::uint8_t(a)});
        }
    }
    Image image = Image::FromData(side, side, false, ImageFormat::Rgba8, std::move(pixels)).Value();
    if (format != ImageFormat::Rgba8) {
        EXPECT_TRUE(image.Convert(format).HasValue());
    }
    return image;
}

struct Rgba {
    int r, g, b, a;
};

Rgba Gradient(std::uint32_t x, std::uint32_t y) { return {int(x * 4), int(y * 4), int((x + y) * 2), 255}; }

} // namespace

TEST(ImageCompress, CompressesToTheDesktopFormats) {
    Image opaque = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    ASSERT_TRUE(opaque.GenerateMipmaps().HasValue());
    Image dxt1 = opaque;
    ASSERT_TRUE(dxt1.Compress(ImageCompressors(), CompressMode::S3tc, CompressSource::Srgb).HasValue());
    EXPECT_EQ(dxt1.Format(), ImageFormat::Dxt1);
    EXPECT_TRUE(dxt1.HasMipmaps());
    EXPECT_EQ(dxt1.Pixels().size(), ImageDataSize(64, 64, ImageFormat::Dxt1, true));

    Image blended = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{int(x), int(y), 5, int(x * 4)}; });
    ASSERT_TRUE(blended.Compress(ImageCompressors(), CompressMode::S3tc).HasValue());
    EXPECT_EQ(blended.Format(), ImageFormat::Dxt5);
    EXPECT_EQ(blended.Pixels().size(), 4096u);

    Image red = Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{int(x * 4), 0, 0, 255}; });
    ASSERT_TRUE(red.Compress(ImageCompressors(), CompressMode::S3tc).HasValue());
    EXPECT_EQ(red.Format(), ImageFormat::RgtcR);

    Image bc7 = opaque;
    ASSERT_TRUE(bc7.Compress(ImageCompressors(), CompressMode::Bptc).HasValue());
    EXPECT_EQ(bc7.Format(), ImageFormat::BptcRgba);
    EXPECT_EQ(bc7.Pixels().size(), ImageDataSize(64, 64, ImageFormat::BptcRgba, true));
    // Different pixels make different blocks.
    std::set<std::uint64_t> blocks;
    for (std::size_t i = 0; i + 8 <= 4096; i += 16) {
        std::uint64_t word = 0;
        for (std::size_t b = 0; b < 8; ++b) {
            word |= std::uint64_t(bc7.Pixels()[i + b]) << (b * 8);
        }
        blocks.insert(word);
    }
    EXPECT_GT(blocks.size(), 16u);
}

TEST(ImageCompress, CompressesToTheMobileFormats) {
    Image opaque = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    Image etc2 = opaque;
    ASSERT_TRUE(etc2.Compress(ImageCompressors(), CompressMode::Etc2).HasValue());
    EXPECT_EQ(etc2.Format(), ImageFormat::Etc2Rgb8);
    EXPECT_EQ(etc2.Pixels().size(), 2048u);
    Image astc = opaque;
    ASSERT_TRUE(
        astc.Compress(ImageCompressors(), CompressMode::Astc, CompressSource::Generic, CompressProfile::MaxQuality)
            .HasValue());
    EXPECT_EQ(astc.Format(), ImageFormat::Astc4x4);
    EXPECT_EQ(astc.Pixels().size(), 4096u);
    Image astc8 = opaque;
    ASSERT_TRUE(
        astc8.Compress(ImageCompressors(), CompressMode::Astc, CompressSource::Generic, CompressProfile::MaxCompression)
            .HasValue());
    EXPECT_EQ(astc8.Format(), ImageFormat::Astc8x8);
    EXPECT_EQ(astc8.Pixels().size(), 1024u);
    // 6x6 blocks: 64 is no multiple of 6, so the image grows to 66x66 first (Godot 4.8 resizes, nearest).
    Image astc6 = opaque;
    ASSERT_TRUE(
        astc6.Compress(ImageCompressors(), CompressMode::Astc, CompressSource::Generic, CompressProfile::Compressed)
            .HasValue());
    EXPECT_EQ(astc6.Format(), ImageFormat::Astc6x6);
    EXPECT_EQ(astc6.Width(), 66u);
    EXPECT_EQ(astc6.Pixels().size(), 1936u);
}

TEST(ImageCompress, TheAutomaticAstcProfileFollowsTheChannels) {
    // Godot 4.8's _pick_profile_from_channels: grey or red alone 8x8, two channels 6x6, colour 4x4.
    Image grey = Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{int(x * 4), int(x * 4), int(x * 4), 255}; });
    ASSERT_TRUE(grey.Compress(ImageCompressors(), CompressMode::Astc).HasValue());
    EXPECT_EQ(grey.Format(), ImageFormat::Astc8x8);
    Image twoChannels = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{int(x * 4), int(y * 4), 0, 255}; });
    ASSERT_TRUE(twoChannels.Compress(ImageCompressors(), CompressMode::Astc).HasValue());
    EXPECT_EQ(twoChannels.Format(), ImageFormat::Astc6x6);
    Image colour = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    ASSERT_TRUE(colour.Compress(ImageCompressors(), CompressMode::Astc).HasValue());
    EXPECT_EQ(colour.Format(), ImageFormat::Astc4x4);
}

TEST(ImageCompress, AnUnalignedImageGrowsToWholeBlocksBeforeCompression) {
    // Godot 4.8: etcpak and cvtt resize the first level up to 4x4 blocks (nearest) instead of keeping a side of 1 or 2.
    Image small = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }, 30);
    ASSERT_TRUE(small.Compress(ImageCompressors(), CompressMode::S3tc).HasValue());
    EXPECT_EQ(small.Width(), 32u);
    EXPECT_EQ(small.Height(), 32u);
    Image tiny = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }, 2);
    ASSERT_TRUE(tiny.Compress(ImageCompressors(), CompressMode::Bptc).HasValue());
    EXPECT_EQ(tiny.Width(), 4u);
    EXPECT_EQ(tiny.Pixels().size(), 16u);
}

TEST(ImageCompress, ANormalMapCompressesToTwoChannels) {
    Image normal = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{128 + int(x), 128 + int(y), 255, 255}; });
    ASSERT_TRUE(normal.Compress(ImageCompressors(), CompressMode::S3tc, CompressSource::Normal).HasValue());
    EXPECT_EQ(normal.Format(), ImageFormat::RgtcRg);
    Image mobile = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{128 + int(x), 128 + int(y), 255, 255}; });
    ASSERT_TRUE(mobile.Compress(ImageCompressors(), CompressMode::Etc2, CompressSource::Normal).HasValue());
    EXPECT_EQ(mobile.Format(), ImageFormat::Etc2Rg11);
}

TEST(ImageCompress, ACompressedImageIsNotCompressedAgain) {
    Image image = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    ASSERT_TRUE(image.Compress(ImageCompressors(), CompressMode::S3tc).HasValue());
    EXPECT_FALSE(image.Compress(ImageCompressors(), CompressMode::Bptc).HasValue());
    EXPECT_FALSE(image.Convert(ImageFormat::Rgba8).HasValue());
    EXPECT_FALSE(image.GenerateMipmaps().HasValue());
}
