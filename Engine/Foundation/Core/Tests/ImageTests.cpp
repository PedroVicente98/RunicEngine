// IMP-1, IMP-3 (in Core since REN-6 checkpoint 1, step 5): Godot's Image code in Runic types — its format table,
// levels, conversions, mipmaps, detection, import fixes, resizing, filling, the 3D validation and the codec hooks, as
// of Godot 4.8. The compressors' tests are the Importer's (ImageCompressTests.cpp), the decompressors' the Renderer's.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "Image.hpp"

using namespace Runic::Core;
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

// A DXT1 image of that size whose blocks are all one colour (color0 pure red, every index 0), made from its bytes.
Image Dxt1Blocks(std::uint32_t width, std::uint32_t height, bool mipmaps = false) {
    std::vector<std::uint8_t> blocks(ImageDataSize(width, height, ImageFormat::Dxt1, mipmaps));
    for (std::size_t i = 0; i < blocks.size(); i += 8) {
        blocks[i + 0] = 0x00;
        blocks[i + 1] = 0xf8; // color0 = 0xf800, red
    }
    return Image::FromData(width, height, mipmaps, ImageFormat::Dxt1, std::move(blocks)).Value();
}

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
    Image compressed = Dxt1Blocks(16, 16);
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

TEST(Image, ACompressedImageRefusesWhatNeedsPixels) {
    Image image = Dxt1Blocks(16, 16);
    EXPECT_FALSE(image.Compress(ImageCodecs{}, CompressMode::Bptc).HasValue());
    EXPECT_FALSE(image.Convert(ImageFormat::Rgba8).HasValue());
    EXPECT_FALSE(image.GenerateMipmaps().HasValue());
}

TEST(Image, CompressAndDecompressGoThroughTheCodecs) {
    // Godot's hooks: an unset one is a codec the build lacks.
    Image image = Make(ImageFormat::Rgba8, [](auto x, auto y) { return Gradient(x, y); }, 8);
    EXPECT_FALSE(image.Compress(ImageCodecs{}, CompressMode::S3tc).HasValue());
    EXPECT_EQ(image.Format(), ImageFormat::Rgba8);
    static UsedChannels seen = UsedChannels::L;
    ImageCodecs codecs;
    codecs.compressBc = [](Image &target, UsedChannels channels) -> Result<void> {
        seen = channels;
        target.SetData(target.Width(), target.Height(), target.HasMipmaps(), ImageFormat::Dxt1,
                       std::vector<std::uint8_t>(
                           ImageDataSize(target.Width(), target.Height(), ImageFormat::Dxt1, target.HasMipmaps())));
        return {};
    };
    ASSERT_TRUE(image.Compress(codecs, CompressMode::S3tc).HasValue());
    EXPECT_EQ(seen, UsedChannels::Rgb);
    EXPECT_EQ(image.Format(), ImageFormat::Dxt1);

    // Decompress picks the hook of the format's family, and fails when the build lacks it.
    EXPECT_FALSE(image.Decompress(ImageCodecs{}).HasValue());
    static int calls = 0;
    codecs.decompressBc = [](Image &target) {
        ++calls;
        target.SetData(target.Width(), target.Height(), target.HasMipmaps(), ImageFormat::Rgba8,
                       std::vector<std::uint8_t>(
                           ImageDataSize(target.Width(), target.Height(), ImageFormat::Rgba8, target.HasMipmaps())));
    };
    codecs.decompressEtc2 = [](Image &) { calls += 100; };
    ASSERT_TRUE(image.Decompress(codecs).HasValue());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(image.Format(), ImageFormat::Rgba8);
    EXPECT_FALSE(image.Decompress(codecs).HasValue()); // not compressed: nothing decompresses RGBA8
}

TEST(Image, FillsEveryPixelOfEveryLevel) {
    Image image = Image::Create(5, 3, true, ImageFormat::Rgba8).Value();
    image.Fill(Vec4(1.0f, 0.5f, 0.0f, 1.0f));
    for (std::size_t i = 0; i < image.Pixels().size(); i += 4) {
        EXPECT_EQ(image.Pixels()[i + 0], 255);
        EXPECT_EQ(image.Pixels()[i + 1], 127); // Godot's _set_color_at_ofs truncates 127.5
        EXPECT_EQ(image.Pixels()[i + 2], 0);
        EXPECT_EQ(image.Pixels()[i + 3], 255);
    }
    Image half = Image::Create(3, 3, false, ImageFormat::Rgbh).Value();
    half.Fill(Vec4(0.25f, 2.0f, -1.0f, 1.0f));
    EXPECT_FLOAT_EQ(half.PixelAt(2, 2).x, 0.25f);
    EXPECT_FLOAT_EQ(half.PixelAt(1, 2).y, 2.0f);
    EXPECT_FLOAT_EQ(half.PixelAt(0, 1).z, -1.0f);
    Image compressed = Dxt1Blocks(4, 4);
    const std::vector<std::uint8_t> before(compressed.Pixels().begin(), compressed.Pixels().end());
    compressed.Fill(Vec4(1.0f, 1.0f, 1.0f, 1.0f)); // Godot refuses, and says so
    EXPECT_TRUE(std::equal(before.begin(), before.end(), compressed.Pixels().begin()));
    Image empty;
    empty.Fill(Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    EXPECT_TRUE(empty.IsEmpty());
}

TEST(Image, RedAndAlphaBecomeRedAndGreen) {
    Image image = Image::FromData(2, 1, false, ImageFormat::Rgba8, {10, 20, 30, 40, 50, 60, 70, 80}).Value();
    image.ConvertRaRgba8ToRg();
    const std::vector<std::uint8_t> expected = {10, 40, 0, 255, 50, 80, 0, 255};
    EXPECT_TRUE(std::equal(expected.begin(), expected.end(), image.Pixels().begin()));
    Image other = Image::Create(2, 2, false, ImageFormat::Rgb8).Value();
    other.ConvertRaRgba8ToRg(); // only RGBA8: Godot refuses the rest
    EXPECT_EQ(other.Format(), ImageFormat::Rgb8);
}

TEST(Image, Validates3dImagesAsGodot) {
    const auto slices = [](std::uint32_t side, std::size_t count, ImageFormat format = ImageFormat::Rgba8) {
        std::vector<Image> images;
        for (std::size_t i = 0; i < count; ++i) {
            images.push_back(Image::Create(side, side, false, format).Value());
        }
        return images;
    };
    // 4x4x2 without mipmaps: two slices; with mipmaps: 2 + 1 (2x2x1) + 1 (1x1x1).
    std::vector<Image> images = slices(4, 2);
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgba8, 4, 4, 2, false, images), Image3DValidateError::Ok);
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgba8, 4, 4, 2, true, images), Image3DValidateError::MissingImages);
    images.push_back(Image::Create(2, 2, false, ImageFormat::Rgba8).Value());
    images.push_back(Image::Create(1, 1, false, ImageFormat::Rgba8).Value());
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgba8, 4, 4, 2, true, images), Image3DValidateError::Ok);
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgba8, 4, 4, 2, false, images), Image3DValidateError::ExtraImages);
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgb8, 4, 4, 2, false, images),
              Image3DValidateError::ImageFormatMismatch);
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgba8, 8, 4, 2, false, images),
              Image3DValidateError::ImageSizeMismatch);
    std::vector<Image> withEmpty = slices(4, 1);
    withEmpty.emplace_back();
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgba8, 4, 4, 2, false, withEmpty), Image3DValidateError::ImageEmpty);
    std::vector<Image> withMipmaps = slices(4, 1);
    withMipmaps.push_back(Image::Create(4, 4, true, ImageFormat::Rgba8).Value());
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Rgba8, 4, 4, 2, false, withMipmaps),
              Image3DValidateError::ImageHasMipmaps);
    // Block-compressed levels below a block compare as whole blocks (Godot's "hacky solution").
    std::vector<Image> blocks = {Dxt1Blocks(8, 8), Dxt1Blocks(4, 4), Dxt1Blocks(4, 4), Dxt1Blocks(4, 4)};
    EXPECT_EQ(Image::Validate3dImage(ImageFormat::Dxt1, 8, 8, 1, true, blocks), Image3DValidateError::Ok);
    EXPECT_EQ(Image::Get3dImageValidationErrorText(Image3DValidateError::Ok), "Ok");
    EXPECT_EQ(Image::Get3dImageValidationErrorText(Image3DValidateError::ImageEmpty), "Empty Image found");
    EXPECT_EQ(Image::Get3dImageValidationErrorText(Image3DValidateError::MissingImages), "Missing Images");
    EXPECT_EQ(Image::Get3dImageValidationErrorText(Image3DValidateError::ExtraImages), "Too many Images");
    EXPECT_EQ(Image::Get3dImageValidationErrorText(Image3DValidateError::ImageSizeMismatch), "Image size mismatch");
    EXPECT_EQ(Image::Get3dImageValidationErrorText(Image3DValidateError::ImageFormatMismatch), "Image format mismatch");
    EXPECT_EQ(Image::Get3dImageValidationErrorText(Image3DValidateError::ImageHasMipmaps),
              "Image has included mipmaps");
}

TEST(Image, MipmapOffsetsShrinkToOnePixel) {
    // RGBA8 10x6: levels 10x6 (240 bytes), 5x3 (60), 2x1 (8), 1x1.
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    EXPECT_EQ(Image::GetImageMipmapOffset(10, 6, ImageFormat::Rgba8, 0), 0u);
    EXPECT_EQ(Image::GetImageMipmapOffset(10, 6, ImageFormat::Rgba8, 1), 240u);
    EXPECT_EQ(Image::GetImageMipmapOffsetAndDimensions(10, 6, ImageFormat::Rgba8, 2, w, h), 300u);
    EXPECT_EQ(w, 2u);
    EXPECT_EQ(h, 1u);
    EXPECT_EQ(Image::GetImageMipmapOffsetAndDimensions(10, 6, ImageFormat::Rgba8, 3, w, h), 308u);
    EXPECT_EQ(w, 1u);
    EXPECT_EQ(h, 1u);
    EXPECT_EQ(Image::GetImageMipmapOffsetAndDimensions(10, 6, ImageFormat::Rgba8, 0, w, h), 0u);
    EXPECT_EQ(w, 10u);
    EXPECT_EQ(h, 6u);
    // DXT1 8x8: whole blocks of 8 bytes; the 2x2 and 1x1 levels still take one block, their size stays 2 and 1.
    EXPECT_EQ(Image::GetImageMipmapOffsetAndDimensions(8, 8, ImageFormat::Dxt1, 2, w, h), 40u);
    EXPECT_EQ(w, 2u);
    EXPECT_EQ(Image::GetImageMipmapOffset(8, 8, ImageFormat::Dxt1, 3), 48u);
    EXPECT_EQ(Image::GetImageMipmapOffset(8, 8, ImageFormat::Dxt1, 3) + 8,
              ImageDataSize(8, 8, ImageFormat::Dxt1, true));
}

TEST(Image, RotatesAQuarterTurnAsGodot) {
    // abc      da
    // def  ->  eb    (Godot's example in rotate_90: clockwise, a 3x2 image becomes 2x3)
    //          fc
    const auto letter = [](std::uint32_t x, std::uint32_t y) { return Rgba{int(10 + y * 3 + x), 0, 0, 255}; };
    std::vector<std::uint8_t> pixels;
    for (std::uint32_t y = 0; y < 2; ++y) {
        for (std::uint32_t x = 0; x < 3; ++x) {
            const Rgba c = letter(x, y);
            pixels.insert(pixels.end(), {std::uint8_t(c.r), std::uint8_t(c.g), std::uint8_t(c.b), std::uint8_t(c.a)});
        }
    }
    Image image = Image::FromData(3, 2, false, ImageFormat::Rgba8, pixels).Value();
    Image counter = image;

    image.Rotate90(ClockDirection::Clockwise);
    ASSERT_EQ(image.Width(), 2u);
    ASSERT_EQ(image.Height(), 3u);
    // Row by row: d a / e b / f c, where a..f are 10..15.
    const int clockwise[3][2] = {{13, 10}, {14, 11}, {15, 12}};
    for (std::uint32_t y = 0; y < 3; ++y) {
        for (std::uint32_t x = 0; x < 2; ++x) {
            EXPECT_EQ(int(std::lround(image.PixelAt(x, y).r * 255.0f)), clockwise[y][x]) << x << "," << y;
        }
    }

    counter.Rotate90(ClockDirection::Counterclockwise);
    ASSERT_EQ(counter.Width(), 2u);
    ASSERT_EQ(counter.Height(), 3u);
    // c f / b e / a d
    const int counterclockwise[3][2] = {{12, 15}, {11, 14}, {10, 13}};
    for (std::uint32_t y = 0; y < 3; ++y) {
        for (std::uint32_t x = 0; x < 2; ++x) {
            EXPECT_EQ(int(std::lround(counter.PixelAt(x, y).r * 255.0f)), counterclockwise[y][x]) << x << "," << y;
        }
    }

    // Four quarter turns of a square image with mipmaps give it back, its levels made again.
    Image square = Make(ImageFormat::Rgba8, Gradient, 8);
    ASSERT_TRUE(square.GenerateMipmaps().HasValue());
    const Image original = square;
    for (int i = 0; i < 4; ++i) {
        square.Rotate90(ClockDirection::Clockwise);
        EXPECT_TRUE(square.HasMipmaps());
    }
    EXPECT_TRUE(std::ranges::equal(square.Pixels(), original.Pixels()));

    // One turn of a square moves (x, y) to (side - 1 - y, x).
    Image once = Make(ImageFormat::Rgba8, Gradient, 8);
    const Image before = once;
    once.Rotate90(ClockDirection::Clockwise);
    for (std::uint32_t y = 0; y < 8; ++y) {
        for (std::uint32_t x = 0; x < 8; ++x) {
            EXPECT_EQ(once.PixelAt(7 - y, x), before.PixelAt(x, y));
        }
    }

    // Refused on a compressed image, which keeps its size.
    Image compressed = Dxt1Blocks(8, 4);
    compressed.Rotate90(ClockDirection::Clockwise);
    EXPECT_EQ(compressed.Width(), 8u);
    EXPECT_EQ(compressed.Height(), 4u);
}
