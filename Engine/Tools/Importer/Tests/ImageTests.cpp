// IMP-1: Godot's Image code in Runic types — its format table, levels, conversions, mipmaps, detection, import fixes
// and compression to the GPU formats.

#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "Image.hpp"

using namespace Runic::Importer;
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

TEST(Image, TheFormatTableIsGodots) {
    EXPECT_EQ(kImageFormatCount, 47u);
    EXPECT_EQ(ImageFormatName(ImageFormat::Rgba8), "RGBA8");
    EXPECT_EQ(ImageFormatName(ImageFormat::Dxt5), "DXT5 RGBA8");
    EXPECT_EQ(ImageFormatName(ImageFormat::BptcRgba), "BPTC_RGBA");
    EXPECT_EQ(FormatPixelSize(ImageFormat::Rgb8), 3u);
    EXPECT_EQ(FormatPixelSize(ImageFormat::Rgbaf), 16u);
    EXPECT_EQ(FormatBlockSize(ImageFormat::Rgba8), 1u);
    EXPECT_EQ(FormatBlockSize(ImageFormat::Dxt1), 4u);
    EXPECT_EQ(FormatBlockSize(ImageFormat::Astc8x8), 8u);
    EXPECT_TRUE(IsFormatCompressed(ImageFormat::Etc2Rgb8));
    EXPECT_FALSE(IsFormatCompressed(ImageFormat::Rgbah));
    EXPECT_EQ(RequiredMipmaps(64, 64, ImageFormat::Rgba8), 6u);
    EXPECT_EQ(RequiredMipmaps(64, 16, ImageFormat::Rgba8), 6u);
    // Godot's sizes, levels under a block rounded up to it.
    EXPECT_EQ(ImageDataSize(64, 64, ImageFormat::Rgba8, false), 16384u);
    EXPECT_EQ(ImageDataSize(64, 64, ImageFormat::Rgba8, true), 21844u);
    EXPECT_EQ(ImageDataSize(64, 64, ImageFormat::Dxt1, false), 2048u);
    EXPECT_EQ(ImageDataSize(64, 64, ImageFormat::Dxt1, true), 2744u);
    EXPECT_EQ(ImageDataSize(64, 64, ImageFormat::BptcRgba, false), 4096u);
    EXPECT_EQ(ImageDataSize(64, 64, ImageFormat::Astc8x8, false), 1024u);
    EXPECT_EQ(ImageDataSize(30, 30, ImageFormat::Dxt5, false), 1024u); // 32x32 in blocks
}

TEST(Image, LevelsStartWhereTheLastEnds) {
    Image image = Image::Create(64, 32, true, ImageFormat::Rgba8).Value();
    EXPECT_EQ(image.MipmapCount(), 6u);
    EXPECT_EQ(image.Pixels().size(), ImageDataSize(64, 32, ImageFormat::Rgba8, true));
    const MipmapLevel first = image.Level(0);
    EXPECT_EQ(first.offset, 0u);
    EXPECT_EQ(first.width, 64u);
    EXPECT_EQ(first.height, 32u);
    const MipmapLevel second = image.Level(1);
    EXPECT_EQ(second.offset, 64u * 32u * 4u);
    EXPECT_EQ(second.width, 32u);
    EXPECT_EQ(second.height, 16u);
    const MipmapLevel last = image.Level(6);
    EXPECT_EQ(last.width, 1u);
    EXPECT_EQ(last.height, 1u);
    EXPECT_EQ(last.offset + last.size, image.Pixels().size());
}

TEST(Image, RejectsWrongSizesAndData) {
    EXPECT_FALSE(Image::Create(0, 4, false, ImageFormat::Rgba8).HasValue());
    EXPECT_FALSE(Image::Create(Image::kMaxSide + 1, 4, false, ImageFormat::Rgba8).HasValue());
    EXPECT_FALSE(Image::FromData(4, 4, false, ImageFormat::Rgba8, std::vector<std::uint8_t>(63)).HasValue());
    EXPECT_TRUE(Image::FromData(4, 4, false, ImageFormat::Rgba8, std::vector<std::uint8_t>(64)).HasValue());
}

TEST(Image, ConvertsBetweenUncompressedFormats) {
    Image image = Make(ImageFormat::Rgb8, [](auto x, auto y) { return Gradient(x, y); });
    EXPECT_EQ(image.Format(), ImageFormat::Rgb8);
    EXPECT_EQ(image.Pixels().size(), 64u * 64u * 3u);
    ASSERT_TRUE(image.Convert(ImageFormat::Rgba8).HasValue());
    const Vec4 pixel = image.PixelAt(10, 20);
    EXPECT_NEAR(pixel.x, 40.0f / 255.0f, 1e-6f);
    EXPECT_NEAR(pixel.y, 80.0f / 255.0f, 1e-6f);
    EXPECT_NEAR(pixel.w, 1.0f, 1e-6f); // alpha appears opaque
    ASSERT_TRUE(image.Convert(ImageFormat::Rgbaf).HasValue());
    EXPECT_NEAR(image.PixelAt(10, 20).z, 60.0f / 255.0f, 1e-6f);
}

TEST(Image, MipmapsAverageEachLevel) {
    Image image = Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{x % 2 == 0 ? 0 : 254, 100, 0, 255}; }, 4);
    ASSERT_TRUE(image.GenerateMipmaps().HasValue());
    EXPECT_TRUE(image.HasMipmaps());
    EXPECT_EQ(image.MipmapCount(), 2u);
    const MipmapLevel second = image.Level(1);
    EXPECT_EQ(second.width, 2u);
    // 0 and 254 average to 127; green stays.
    EXPECT_EQ(image.Pixels()[second.offset], 127);
    EXPECT_EQ(image.Pixels()[second.offset + 1], 100);
    image.ClearMipmaps();
    EXPECT_FALSE(image.HasMipmaps());
    EXPECT_EQ(image.Pixels().size(), 4u * 4u * 4u);
}

TEST(Image, DetectsAlphaAndChannels) {
    EXPECT_EQ(Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }).DetectAlpha(),
              Image::Alpha::None);
    EXPECT_EQ(Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{9, 9, 9, x < 32 ? 0 : 255}; }).DetectAlpha(),
              Image::Alpha::Bit);
    EXPECT_EQ(Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{9, 9, 9, int(x * 4)}; }).DetectAlpha(),
              Image::Alpha::Blend);
    EXPECT_EQ(
        Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{int(x), int(x), int(x), 255}; }).DetectUsedChannels(),
        UsedChannels::L);
    EXPECT_EQ(Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{int(x), 0, 0, 255}; }).DetectUsedChannels(),
              UsedChannels::R);
    EXPECT_EQ(
        Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{int(x), int(y), 0, 255}; }).DetectUsedChannels(),
        UsedChannels::Rg);
    EXPECT_EQ(Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }).DetectUsedChannels(),
              UsedChannels::Rgb);
    EXPECT_EQ(Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{int(x), int(y), 3, int(x * 4)}; })
                  .DetectUsedChannels(),
              UsedChannels::Rgba);
}

TEST(Image, AlphaEdgesTakeTheirNeighboursColour) {
    // Opaque red on the left half, transparent black on the right.
    Image image =
        Make(ImageFormat::Rgba8, [](auto x, auto) { return x < 32 ? Rgba{200, 0, 0, 255} : Rgba{0, 0, 0, 0}; });
    image.FixAlphaEdges();
    const Vec4 edge = image.PixelAt(33, 10);
    EXPECT_NEAR(edge.x, 200.0f / 255.0f, 1.0f / 255.0f); // the colour spreads
    EXPECT_NEAR(edge.w, 0.0f, 1e-6f);                    // the alpha stays
}

TEST(Image, SrgbAndLinearRoundTrip) {
    Image image = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    const Vec4 before = image.PixelAt(30, 30);
    image.SrgbToLinear();
    EXPECT_LT(image.PixelAt(30, 30).x, before.x); // linear values are darker in mid tones
    image.LinearToSrgb();
    EXPECT_NEAR(image.PixelAt(30, 30).x, before.x, 3.0f / 255.0f);
}

TEST(Image, CompressesToTheDesktopFormats) {
    Image opaque = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    ASSERT_TRUE(opaque.GenerateMipmaps().HasValue());
    Image dxt1 = opaque;
    ASSERT_TRUE(dxt1.Compress(CompressMode::S3tc, CompressSource::Srgb).HasValue());
    EXPECT_EQ(dxt1.Format(), ImageFormat::Dxt1);
    EXPECT_TRUE(dxt1.HasMipmaps());
    EXPECT_EQ(dxt1.Pixels().size(), ImageDataSize(64, 64, ImageFormat::Dxt1, true));

    Image blended = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{int(x), int(y), 5, int(x * 4)}; });
    ASSERT_TRUE(blended.Compress(CompressMode::S3tc).HasValue());
    EXPECT_EQ(blended.Format(), ImageFormat::Dxt5);
    EXPECT_EQ(blended.Pixels().size(), 4096u);

    Image red = Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{int(x * 4), 0, 0, 255}; });
    ASSERT_TRUE(red.Compress(CompressMode::S3tc).HasValue());
    EXPECT_EQ(red.Format(), ImageFormat::RgtcR);

    Image bc7 = opaque;
    ASSERT_TRUE(bc7.Compress(CompressMode::Bptc).HasValue());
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

TEST(Image, CompressesToTheMobileFormats) {
    Image opaque = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    Image etc2 = opaque;
    ASSERT_TRUE(etc2.Compress(CompressMode::Etc2).HasValue());
    EXPECT_EQ(etc2.Format(), ImageFormat::Etc2Rgb8);
    EXPECT_EQ(etc2.Pixels().size(), 2048u);
    Image astc = opaque;
    ASSERT_TRUE(astc.Compress(CompressMode::Astc, CompressSource::Generic, AstcFormat::Block4x4).HasValue());
    EXPECT_EQ(astc.Format(), ImageFormat::Astc4x4);
    EXPECT_EQ(astc.Pixels().size(), 4096u);
    Image astc8 = opaque;
    ASSERT_TRUE(astc8.Compress(CompressMode::Astc, CompressSource::Generic, AstcFormat::Block8x8).HasValue());
    EXPECT_EQ(astc8.Format(), ImageFormat::Astc8x8);
    EXPECT_EQ(astc8.Pixels().size(), 1024u);
}

TEST(Image, ANormalMapCompressesToTwoChannels) {
    Image normal = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{128 + int(x), 128 + int(y), 255, 255}; });
    ASSERT_TRUE(normal.Compress(CompressMode::S3tc, CompressSource::Normal).HasValue());
    EXPECT_EQ(normal.Format(), ImageFormat::RgtcRg);
    Image mobile = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{128 + int(x), 128 + int(y), 255, 255}; });
    ASSERT_TRUE(mobile.Compress(CompressMode::Etc2, CompressSource::Normal).HasValue());
    EXPECT_EQ(mobile.Format(), ImageFormat::Etc2Rg11);
}

TEST(Image, ACompressedImageIsNotCompressedAgain) {
    Image image = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    ASSERT_TRUE(image.Compress(CompressMode::S3tc).HasValue());
    EXPECT_FALSE(image.Compress(CompressMode::Bptc).HasValue());
    EXPECT_FALSE(image.Convert(ImageFormat::Rgba8).HasValue());
    EXPECT_FALSE(image.GenerateMipmaps().HasValue());
}
