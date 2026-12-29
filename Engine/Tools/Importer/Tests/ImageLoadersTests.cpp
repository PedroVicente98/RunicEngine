// IMP-1: images from their files, as Godot's PNG driver and JPEG loader read them.

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "ImageLoaders.hpp"

using namespace Runic::Importer;
using Runic::Core::ImageFormat;

namespace {

const std::filesystem::path kData = RUNIC_IMPORTER_TEST_DATA;

std::vector<std::uint8_t> Bytes(const std::filesystem::path &file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

TEST(ImageLoaders, APngDecodesToItsPixels) {
    const auto image = LoadPng(Bytes(kData / "rock_albedo.png"));
    ASSERT_TRUE(image.HasValue()) << image.GetError().message;
    EXPECT_EQ(image.Value().Width(), 64u);
    EXPECT_EQ(image.Value().Format(), ImageFormat::Rgb8);
    // make_test_data.py: (60 + 2x, 50 + 2y, 40 + (x ^ y)).
    const auto pixel = image.Value().PixelAt(5, 7);
    EXPECT_NEAR(pixel.x * 255.0f, 70.0f, 0.01f);
    EXPECT_NEAR(pixel.y * 255.0f, 64.0f, 0.01f);
    EXPECT_NEAR(pixel.z * 255.0f, 42.0f, 0.01f);
}

TEST(ImageLoaders, APngKeepsItsAlpha) {
    const auto image = LoadImageFile(kData / "leaf.png");
    ASSERT_TRUE(image.HasValue()) << image.GetError().message;
    EXPECT_EQ(image.Value().Format(), ImageFormat::Rgba8);
    EXPECT_EQ(image.Value().PixelAt(0, 0).w, 0.0f);
    EXPECT_EQ(image.Value().PixelAt(32, 32).w, 1.0f);
}

TEST(ImageLoaders, AJpegDecodesToItsPixels) {
    const auto image = LoadImageFile(kData / "stone.jpg");
    ASSERT_TRUE(image.HasValue()) << image.GetError().message;
    EXPECT_EQ(image.Value().Width(), 64u);
    EXPECT_EQ(image.Value().Format(), ImageFormat::Rgb8);
    // (120 + (x / 8) * 10, 110, 100 + (y / 8) * 10), within JPEG's loss.
    const auto pixel = image.Value().PixelAt(20, 44);
    EXPECT_NEAR(pixel.x * 255.0f, 140.0f, 6.0f);
    EXPECT_NEAR(pixel.y * 255.0f, 110.0f, 6.0f);
    EXPECT_NEAR(pixel.z * 255.0f, 150.0f, 6.0f);
}

TEST(ImageLoaders, ABrokenFileIsAnError) {
    std::vector<std::uint8_t> broken = Bytes(kData / "rock_albedo.png");
    broken.resize(broken.size() / 2);
    EXPECT_FALSE(LoadPng(broken).HasValue());
    EXPECT_FALSE(LoadJpeg(broken).HasValue());
    EXPECT_FALSE(LoadPng({}).HasValue());
    EXPECT_FALSE(LoadImageFile(kData / "missing.png").HasValue());
    EXPECT_FALSE(LoadImageFile(kData / "make_test_data.py").HasValue());
}
