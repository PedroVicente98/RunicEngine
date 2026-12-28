// IMP-1, IMP-3: Godot's Image code in Runic types — its format table, levels, conversions, mipmaps, detection, import
// fixes, resizing and compression to the GPU formats, as of Godot 4.8.

#include <gtest/gtest.h>

#include <cmath>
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
    EXPECT_EQ(kImageFormatCount, 49u);
    EXPECT_EQ(ImageFormatName(ImageFormat::Astc6x6), "ASTC_6x6");
    EXPECT_EQ(ImageFormatName(ImageFormat::Astc6x6Hdr), "ASTC_6x6_HDR");
    EXPECT_EQ(FormatBlockSize(ImageFormat::Astc6x6), 6u);
    EXPECT_TRUE(IsFormatCompressed(ImageFormat::Astc6x6Hdr));
    EXPECT_FALSE(IsFormatCompressed(ImageFormat::Rgba16i));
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
    EXPECT_EQ(ImageDataSize(64, 64, ImageFormat::Astc6x6, false), 1936u); // 11x11 blocks of 16 bytes
    EXPECT_EQ(FormatPixelsShifted(ImageFormat::Astc6x6, 36), 16u);
    EXPECT_EQ(FormatPixelsShifted(ImageFormat::Dxt1, 16), 8u);
    EXPECT_EQ(FormatPixelsShifted(ImageFormat::Rgba8, 16), 16u);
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
    ASSERT_TRUE(astc.Compress(CompressMode::Astc, CompressSource::Generic, CompressProfile::MaxQuality).HasValue());
    EXPECT_EQ(astc.Format(), ImageFormat::Astc4x4);
    EXPECT_EQ(astc.Pixels().size(), 4096u);
    Image astc8 = opaque;
    ASSERT_TRUE(
        astc8.Compress(CompressMode::Astc, CompressSource::Generic, CompressProfile::MaxCompression).HasValue());
    EXPECT_EQ(astc8.Format(), ImageFormat::Astc8x8);
    EXPECT_EQ(astc8.Pixels().size(), 1024u);
    // 6x6 blocks: 64 is no multiple of 6, so the image grows to 66x66 first (Godot 4.8 resizes, nearest).
    Image astc6 = opaque;
    ASSERT_TRUE(astc6.Compress(CompressMode::Astc, CompressSource::Generic, CompressProfile::Compressed).HasValue());
    EXPECT_EQ(astc6.Format(), ImageFormat::Astc6x6);
    EXPECT_EQ(astc6.Width(), 66u);
    EXPECT_EQ(astc6.Pixels().size(), 1936u);
}

TEST(Image, TheAutomaticAstcProfileFollowsTheChannels) {
    // Godot 4.8's _pick_profile_from_channels: grey or red alone 8x8, two channels 6x6, colour 4x4.
    Image grey = Make(ImageFormat::Rgba8, [](auto x, auto) { return Rgba{int(x * 4), int(x * 4), int(x * 4), 255}; });
    ASSERT_TRUE(grey.Compress(CompressMode::Astc).HasValue());
    EXPECT_EQ(grey.Format(), ImageFormat::Astc8x8);
    Image twoChannels = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Rgba{int(x * 4), int(y * 4), 0, 255}; });
    ASSERT_TRUE(twoChannels.Compress(CompressMode::Astc).HasValue());
    EXPECT_EQ(twoChannels.Format(), ImageFormat::Astc6x6);
    Image colour = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    ASSERT_TRUE(colour.Compress(CompressMode::Astc).HasValue());
    EXPECT_EQ(colour.Format(), ImageFormat::Astc4x4);
}

TEST(Image, AnUnalignedImageGrowsToWholeBlocksBeforeCompression) {
    // Godot 4.8: etcpak and cvtt resize the first level up to 4x4 blocks (nearest) instead of keeping a side of 1 or 2.
    Image small = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }, 30);
    ASSERT_TRUE(small.Compress(CompressMode::S3tc).HasValue());
    EXPECT_EQ(small.Width(), 32u);
    EXPECT_EQ(small.Height(), 32u);
    Image tiny = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }, 2);
    ASSERT_TRUE(tiny.Compress(CompressMode::Bptc).HasValue());
    EXPECT_EQ(tiny.Width(), 4u);
    EXPECT_EQ(tiny.Pixels().size(), 16u);
}

TEST(Image, ResizesAsGodotSamples) {
    Image row = Image::FromData(2, 1, false, ImageFormat::L8, {0, 255}).Value();
    Image nearest = row;
    ASSERT_TRUE(nearest.Resize(4, 1, Interpolation::Nearest).HasValue());
    EXPECT_EQ(std::vector<std::uint8_t>(nearest.Pixels().begin(), nearest.Pixels().end()),
              (std::vector<std::uint8_t>{0, 0, 255, 255}));
    // Godot's bilinear in 8-bit fixed point, from the pixel centres.
    Image bilinear = row;
    ASSERT_TRUE(bilinear.Resize(4, 1, Interpolation::Bilinear).HasValue());
    EXPECT_EQ(std::vector<std::uint8_t>(bilinear.Pixels().begin(), bilinear.Pixels().end()),
              (std::vector<std::uint8_t>{0, 63, 191, 255}));
    // A flat image stays flat whatever the filter.
    for (const Interpolation filter : {Interpolation::Cubic, Interpolation::Lanczos, Interpolation::Trilinear}) {
        Image flat = Make(ImageFormat::Rgba8, [](auto, auto) { return Rgba{40, 80, 120, 255}; }, 16);
        ASSERT_TRUE(flat.Resize(7, 9, filter).HasValue());
        EXPECT_EQ(flat.Width(), 7u);
        EXPECT_EQ(flat.Height(), 9u);
        for (std::uint32_t y = 0; y < 9; ++y) {
            for (std::uint32_t x = 0; x < 7; ++x) {
                EXPECT_NEAR(flat.PixelAt(x, y).y, 80.0f / 255.0f, 1.0f / 255.0f);
            }
        }
    }
}

TEST(Image, AResizeKeepsTheFormatAndRemakesTheMipmaps) {
    Image packed = Make(ImageFormat::Rgba4444, [](auto x, auto y) { return Gradient(x, y); }, 8);
    ASSERT_TRUE(packed.GenerateMipmaps().HasValue());
    ASSERT_TRUE(packed.Resize(16, 4, Interpolation::Bilinear).HasValue());
    EXPECT_EQ(packed.Format(), ImageFormat::Rgba4444);
    EXPECT_TRUE(packed.HasMipmaps());
    EXPECT_EQ(packed.Pixels().size(), ImageDataSize(16, 4, ImageFormat::Rgba4444, true));
    Image po2 = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }, 5);
    EXPECT_FALSE(po2.IsSizePo2());
    ASSERT_TRUE(po2.ResizeToPo2().HasValue());
    EXPECT_EQ(po2.Width(), 8u);
    EXPECT_TRUE(po2.IsSizePo2());
    Image compressed = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); });
    ASSERT_TRUE(compressed.Compress(CompressMode::S3tc).HasValue());
    EXPECT_FALSE(compressed.Resize(32, 32).HasValue());
}

TEST(Image, MipmapsCanKeepTheirAlphaTestCoverage) {
    // Scattered alpha, mostly under the threshold: averaging lowers the share of each level that passes it, and Godot
    // 4.8's preserve_alpha_test_coverage scales each level's alpha to bring the share back to the first level's.
    const auto scattered = [](auto x, auto y) {
        return Rgba{255, 255, 255, int((x * 37 + y * 91 + x * y * 13) % 200)};
    };
    const auto share = [](const Image &image, std::uint32_t index) {
        const MipmapLevel level = image.Level(index);
        int count = 0;
        for (std::size_t i = 0; i < std::size_t(level.width) * level.height; ++i) {
            count += image.Pixels()[level.offset + i * 4 + 3] > 127 ? 1 : 0;
        }
        return float(count) / float(level.width * level.height);
    };
    Image plain = Make(ImageFormat::Rgba8, scattered, 32);
    ASSERT_TRUE(plain.GenerateMipmaps().HasValue());
    Image kept = Make(ImageFormat::Rgba8, scattered, 32);
    constexpr bool kNoRenormalize = false;
    constexpr bool kPreserveCoverage = true;
    ASSERT_TRUE(kept.GenerateMipmaps(kNoRenormalize, kPreserveCoverage, 0.5f).HasValue());
    const float first = share(plain, 0);
    EXPECT_EQ(share(kept, 0), first); // the first level is never scaled
    for (std::uint32_t level = 1; level <= 2; ++level) {
        EXPECT_LT(std::abs(share(kept, level) - first), std::abs(share(plain, level) - first)) << "level " << level;
    }
}

TEST(Image, PackedFormatsRoundToTheNearestStep) {
    // Godot 4.8's _quantize_unorm_fast: 0.5 is 8 of 15 (it truncated to 7 before).
    Image packed = Image::Create(1, 1, false, ImageFormat::Rgba4444).Value();
    packed.SetPixel(0, 0, Vec4(0.5f, 0.5f, 0.5f, 0.5f));
    EXPECT_FLOAT_EQ(packed.PixelAt(0, 0).x, 8.0f / 15.0f);
    Image rgb565 = Image::Create(1, 1, false, ImageFormat::Rgb565).Value();
    rgb565.SetPixel(0, 0, Vec4(0.5f, 0.5f, 0.5f, 1.0f));
    EXPECT_FLOAT_EQ(rgb565.PixelAt(0, 0).x, 16.0f / 31.0f);
    EXPECT_FLOAT_EQ(rgb565.PixelAt(0, 0).y, 32.0f / 63.0f);
}

TEST(Image, HalfFloatImagesTakeTheSrgbCurve) {
    Image half = Image::Create(1, 1, false, ImageFormat::Rgbah).Value();
    half.SetPixel(0, 0, Vec4(0.5f, 0.02f, 1.0f, 0.5f));
    half.SrgbToLinear();
    EXPECT_NEAR(half.PixelAt(0, 0).x, 0.2140f, 0.001f);
    EXPECT_NEAR(half.PixelAt(0, 0).y, 0.02f / 12.92f, 0.0001f);
    EXPECT_NEAR(half.PixelAt(0, 0).z, 1.0f, 0.001f);
    EXPECT_FLOAT_EQ(half.PixelAt(0, 0).w, 0.5f); // alpha stays
    half.LinearToSrgb();
    EXPECT_NEAR(half.PixelAt(0, 0).x, 0.5f, 0.002f);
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
