// REN-6 checkpoint 1, step 5: Godot's image decompressors (its bcdec, etcpak and astcenc modules) through Core's
// Image::Decompress. The blocks are made by hand, each one colour, so the expected pixels are known: whole levels and
// levels that are not whole blocks (Godot's "safe" path), mipmaps, and the "RA as RG" swizzle.

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "Image.hpp"
#include "ImageCodecs/ImageDecompressors.hpp"

using namespace Runic::Core;
using Runic::Renderer::Detail::ImageDecompressors;

namespace {

using Pixel = std::array<std::uint8_t, 4>;

// A DXT1 (BC1) block of one RGB565 colour: color0 that colour, color1 black, every index 0.
std::array<std::uint8_t, 8> Bc1Block(std::uint16_t rgb565) {
    return {std::uint8_t(rgb565 & 0xff), std::uint8_t(rgb565 >> 8), 0, 0, 0, 0, 0, 0};
}

// An ETC1 block in individual mode of one 4-bit colour per channel (both halves the same, codeword 0, every index 0):
// each channel decodes to its colour widened to 8 bits, plus 2.
std::array<std::uint8_t, 8> Etc1Block(std::uint8_t r4, std::uint8_t g4, std::uint8_t b4) {
    return {std::uint8_t(r4 << 4 | r4), std::uint8_t(g4 << 4 | g4), std::uint8_t(b4 << 4 | b4), 0, 0, 0, 0, 0};
}

Pixel PixelOf(const Image &image, std::uint32_t x, std::uint32_t y) {
    const std::uint8_t *p = image.Pixels().data() + (std::size_t(y) * image.Width() + x) * 4;
    return {p[0], p[1], p[2], p[3]};
}

Image FromBlocks(std::uint32_t width, std::uint32_t height, bool mipmaps, ImageFormat format,
                 const std::vector<std::uint8_t> &blocks) {
    return Image::FromData(width, height, mipmaps, format, blocks).Value();
}

} // namespace

TEST(ImageDecompress, Bc1LevelsComeOutRgba8) {
    // 8x8 with mipmaps: four blocks, then one for each of the 4x4, 2x2 and 1x1 levels.
    std::vector<std::uint8_t> blocks;
    for (int i = 0; i < 7; ++i) {
        const auto block = Bc1Block(0xf800); // red
        blocks.insert(blocks.end(), block.begin(), block.end());
    }
    Image image = FromBlocks(8, 8, true, ImageFormat::Dxt1, blocks);
    ASSERT_TRUE(image.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(image.Format(), ImageFormat::Rgba8);
    EXPECT_TRUE(image.HasMipmaps());
    EXPECT_EQ(image.Pixels().size(), ImageDataSize(8, 8, ImageFormat::Rgba8, true));
    for (std::size_t i = 0; i < image.Pixels().size(); i += 4) {
        EXPECT_EQ((Pixel{image.Pixels()[i], image.Pixels()[i + 1], image.Pixels()[i + 2], image.Pixels()[i + 3]}),
                  (Pixel{255, 0, 0, 255}));
    }
}

TEST(ImageDecompress, ALevelThatIsNotWholeBlocksKeepsEachBlockInPlace) {
    // 6x6: blocks red, green (top), blue, white (bottom); the right and bottom ones are cut to 2 pixels.
    std::vector<std::uint8_t> blocks;
    for (std::uint16_t colour :
         {std::uint16_t(0xf800), std::uint16_t(0x07e0), std::uint16_t(0x001f), std::uint16_t(0xffff)}) {
        const auto block = Bc1Block(colour);
        blocks.insert(blocks.end(), block.begin(), block.end());
    }
    Image image = FromBlocks(6, 6, false, ImageFormat::Dxt1, blocks);
    ASSERT_TRUE(image.Decompress(ImageDecompressors()).HasValue());
    ASSERT_EQ(image.Pixels().size(), 6u * 6u * 4u);
    EXPECT_EQ(PixelOf(image, 3, 3), (Pixel{255, 0, 0, 255}));
    EXPECT_EQ(PixelOf(image, 5, 0), (Pixel{0, 255, 0, 255}));
    EXPECT_EQ(PixelOf(image, 0, 5), (Pixel{0, 0, 255, 255}));
    EXPECT_EQ(PixelOf(image, 5, 5), (Pixel{255, 255, 255, 255}));
    EXPECT_EQ(PixelOf(image, 4, 4), (Pixel{255, 255, 255, 255}));
}

TEST(ImageDecompress, RgtcComesOutAsItsChannels) {
    // BC4: red0 200, red1 0, every index 0.
    Image red = FromBlocks(4, 4, false, ImageFormat::RgtcR, {200, 0, 0, 0, 0, 0, 0, 0});
    ASSERT_TRUE(red.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(red.Format(), ImageFormat::R8);
    ASSERT_EQ(red.Pixels().size(), 16u);
    for (std::uint8_t value : red.Pixels()) {
        EXPECT_EQ(value, 200);
    }
    // BC5: red 40, green 90.
    Image rg = FromBlocks(4, 4, false, ImageFormat::RgtcRg, {40, 0, 0, 0, 0, 0, 0, 0, 90, 0, 0, 0, 0, 0, 0, 0});
    ASSERT_TRUE(rg.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(rg.Format(), ImageFormat::Rg8);
    ASSERT_EQ(rg.Pixels().size(), 32u);
    for (std::size_t i = 0; i < rg.Pixels().size(); i += 2) {
        EXPECT_EQ(rg.Pixels()[i], 40);
        EXPECT_EQ(rg.Pixels()[i + 1], 90);
    }
}

TEST(ImageDecompress, Dxt5RaAsRgSwizzlesAlphaIntoGreen) {
    // BC3: alpha0 77, every alpha index 0; colour red.
    std::vector<std::uint8_t> block = {77, 0, 0, 0, 0, 0, 0, 0};
    const auto colour = Bc1Block(0xf800);
    block.insert(block.end(), colour.begin(), colour.end());
    Image image = FromBlocks(4, 4, false, ImageFormat::Dxt5RaAsRg, block);
    ASSERT_TRUE(image.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(image.Format(), ImageFormat::Rgba8);
    EXPECT_EQ(PixelOf(image, 2, 1), (Pixel{255, 77, 0, 255}));
}

TEST(ImageDecompress, Bc7AndBc6hDecodeWithBcdec) {
    // BC7 mode 6, both endpoints red (7-bit 127, 0, 0, 127; the p-bit 1 adds 1 to every channel), every index 0.
    Image bc7 =
        FromBlocks(4, 4, false, ImageFormat::BptcRgba,
                   {0xc0, 0xff, 0x1f, 0x00, 0x00, 0x00, 0xfe, 0xff, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    ASSERT_TRUE(bc7.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(bc7.Format(), ImageFormat::Rgba8);
    EXPECT_EQ(PixelOf(bc7, 3, 3), (Pixel{255, 1, 1, 255}));
    // BC6H: an all-zero block is black, as RGB halves.
    Image bc6 = FromBlocks(4, 4, false, ImageFormat::BptcRgbfu, std::vector<std::uint8_t>(16));
    ASSERT_TRUE(bc6.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(bc6.Format(), ImageFormat::Rgbh);
    ASSERT_EQ(bc6.Pixels().size(), 16u * 6u);
    for (std::uint8_t value : bc6.Pixels()) {
        EXPECT_EQ(value, 0);
    }
}

TEST(ImageDecompress, EtcDecodesWithGodotsEtcpakBlocks) {
    Image etc = FromBlocks(4, 4, false, ImageFormat::Etc, [] {
        const auto block = Etc1Block(8, 0, 0);
        return std::vector<std::uint8_t>(block.begin(), block.end());
    }());
    ASSERT_TRUE(etc.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(etc.Format(), ImageFormat::Rgba8);
    for (std::uint32_t y = 0; y < 4; ++y) {
        for (std::uint32_t x = 0; x < 4; ++x) {
            EXPECT_EQ(PixelOf(etc, x, y), (Pixel{0x88 + 2, 2, 2, 255}));
        }
    }
    // 6x6 ETC2 RGB: four blocks of four colours, each kept in place.
    std::vector<std::uint8_t> blocks;
    for (std::uint8_t r : {std::uint8_t(1), std::uint8_t(5), std::uint8_t(9), std::uint8_t(13)}) {
        const auto block = Etc1Block(r, 0, 0);
        blocks.insert(blocks.end(), block.begin(), block.end());
    }
    Image etc2 = FromBlocks(6, 6, false, ImageFormat::Etc2Rgb8, blocks);
    ASSERT_TRUE(etc2.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(PixelOf(etc2, 0, 0)[0], 0x11 + 2);
    EXPECT_EQ(PixelOf(etc2, 5, 0)[0], 0x55 + 2);
    EXPECT_EQ(PixelOf(etc2, 0, 5)[0], 0x99 + 2);
    EXPECT_EQ(PixelOf(etc2, 5, 5)[0], 0xdd + 2);
}

TEST(ImageDecompress, EacComesOutRgba8) {
    // EAC R11: base 128, multiplier 1, table 0, every index 0; every pixel the same red, no green or blue.
    Image r11 = FromBlocks(4, 4, false, ImageFormat::Etc2R11, {128, 0x10, 0, 0, 0, 0, 0, 0});
    ASSERT_TRUE(r11.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(r11.Format(), ImageFormat::Rgba8);
    const Pixel first = PixelOf(r11, 0, 0);
    EXPECT_GT(first[0], 0);
    EXPECT_EQ(first[1], 0);
    EXPECT_EQ(first[2], 0);
    EXPECT_EQ(first[3], 255);
    EXPECT_EQ(PixelOf(r11, 3, 3), first);
}

TEST(ImageDecompress, AstcVoidExtentBlocksDecodeToTheirColour) {
    // An LDR void-extent block (constant colour, no extent): red 0xffff, green 0x8000, blue 0, alpha 0xffff.
    const std::vector<std::uint8_t> block = {0xfc, 0xfd, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                             0xff, 0xff, 0x00, 0x80, 0x00, 0x00, 0xff, 0xff};
    Image astc = FromBlocks(4, 4, false, ImageFormat::Astc4x4, block);
    ASSERT_TRUE(astc.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(astc.Format(), ImageFormat::Rgba8);
    const Pixel pixel = PixelOf(astc, 1, 2);
    EXPECT_EQ(pixel[0], 255);
    EXPECT_NEAR(pixel[1], 128, 1);
    EXPECT_EQ(pixel[2], 0);
    EXPECT_EQ(pixel[3], 255);
    // 8x8 blocks over a 6x6 image: one block, cut.
    Image large = FromBlocks(6, 6, false, ImageFormat::Astc8x8, block);
    ASSERT_TRUE(large.Decompress(ImageDecompressors()).HasValue());
    ASSERT_EQ(large.Pixels().size(), 6u * 6u * 4u);
    EXPECT_EQ(PixelOf(large, 5, 5)[0], 255);
    // HDR formats come out as RGBA halves.
    Image hdr = FromBlocks(4, 4, false, ImageFormat::Astc4x4Hdr, block);
    ASSERT_TRUE(hdr.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(hdr.Format(), ImageFormat::Rgbah);
    EXPECT_EQ(hdr.Pixels().size(), 4u * 4u * 8u);
}

TEST(ImageDecompress, AnUncompressedImageHasNoDecompressor) {
    Image image = Image::Create(4, 4, false, ImageFormat::Rgba8).Value();
    EXPECT_FALSE(image.Decompress(ImageDecompressors()).HasValue());
    EXPECT_EQ(image.Format(), ImageFormat::Rgba8);
}
