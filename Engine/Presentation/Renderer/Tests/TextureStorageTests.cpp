// REN-6 (checkpoint 1, step 5, parts 3 and 4): Godot's texture storage (storage_rd/texture_storage.cpp). Its default
// textures; 2D, layered and 3D textures from images and back, through Godot's table of image formats to device
// formats; updates, proxies, replacement, the placeholders, drawable textures, textures over the device's own, the
// debug usage, the atlases' texture lists and the canvas textures (part 3); the render targets, their color, MSAA,
// clear requests, overrides, back buffer, settings and texture (part 4).

#include "Device/RenderingDevice.hpp"
#include "GpuTestSupport.hpp"
#include "HalfFloat.hpp"
#include "Image.hpp"
#include "RenderDevice.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/TextureStorage.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

// An image of that size and format whose pixels hold steps of 1/8 (exact in every uncompressed format's precision
// that matters here: the test compares bytes).
Core::Image Steps(std::uint32_t width, std::uint32_t height, Core::ImageFormat format, int seed = 0) {
    Core::Image image = Core::Image::Create(width, height, false, format).Value();
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const int i = int(y * width + x) + seed;
            image.SetPixel(x, y,
                           Math::Vec4(float(i % 8) / 8.0f, float((i + 3) % 8) / 8.0f, float((i + 5) % 8) / 8.0f,
                                      float((i + 7) % 8) / 8.0f));
        }
    }
    return image;
}

bool SameImage(const Core::Image &a, const Core::Image &b) {
    return a.Width() == b.Width() && a.Height() == b.Height() && a.Format() == b.Format() &&
           a.HasMipmaps() == b.HasMipmaps() && std::ranges::equal(a.Pixels(), b.Pixels());
}

// A texture of the storage made from an image (Godot's RenderingServer texture_2d_create).
Core::Rid Create2d(TextureStorage &storage, const Core::Image &image) {
    const Core::Rid texture = storage.TextureAllocate();
    storage.Texture2dInitialize(texture, image);
    return texture;
}

} // namespace

TEST(TextureStorage, MakesGodotsDefaultTextures) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        for (int i = 0; i < TextureStorage::DEFAULT_RD_TEXTURE_MAX; ++i) {
            EXPECT_TRUE(storage.TextureRdGetDefault(TextureStorage::DefaultRDTexture(i)).IsValid()) << i;
        }
        // Godot makes them to be sampled and updated, not read back: their formats and shapes are what the shaders
        // see (their colours are drawn in the scene renderer's reference scenes).
        const auto format = [&](TextureStorage::DefaultRDTexture texture) {
            return device.TextureGetFormat(storage.TextureRdGetDefault(texture));
        };
        const TextureFormat white = format(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
        EXPECT_EQ(white.format, DataFormat::R8G8B8A8Unorm);
        EXPECT_EQ(white.width, 4u);
        EXPECT_EQ(white.textureType, TextureType::Texture2D);
        EXPECT_EQ(white.usageBits, TextureUsageBits(TextureUsage::Sampling | TextureUsage::CanUpdate));
        EXPECT_EQ(format(TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE).textureType, TextureType::Texture2DArray);
        EXPECT_EQ(format(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_BLACK).textureType, TextureType::TextureCube);
        EXPECT_EQ(format(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_BLACK).arrayLayers, 6u);
        EXPECT_EQ(format(TextureStorage::DEFAULT_RD_TEXTURE_DEPTH).format, DataFormat::D16Unorm);
        const TextureFormat cubemaps = format(TextureStorage::DEFAULT_RD_TEXTURE_CUBEMAP_ARRAY_WHITE);
        EXPECT_EQ(cubemaps.textureType, TextureType::TextureCubeArray);
        EXPECT_EQ(cubemaps.arrayLayers, 6u);
        const TextureFormat volume = format(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
        EXPECT_EQ(volume.textureType, TextureType::Texture3D);
        EXPECT_EQ(volume.depth, 4u);
        EXPECT_EQ(format(TextureStorage::DEFAULT_RD_TEXTURE_2D_UINT).format, DataFormat::R8G8B8A8Uint);
        // The atlases start with a 4 x 4 opaque black texture, the decal atlas's sRGB one the same.
        EXPECT_TRUE(storage.DecalAtlasGetTexture().IsValid());
        EXPECT_EQ(storage.DecalAtlasGetTextureSrgb(), storage.DecalAtlasGetTexture());
        EXPECT_TRUE(storage.AreaLightAtlasGetTexture().IsValid());
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, TwoDTexturesGiveTheirImageBack) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        // Every uncompressed format: those the device cannot sample (RGB8 always, the RGB float and 16-bit ones
        // where unsupported) are converted for it and back.
        const Core::ImageFormat formats[] = {
            Core::ImageFormat::L8,   Core::ImageFormat::La8,   Core::ImageFormat::R8,       Core::ImageFormat::Rg8,
            Core::ImageFormat::Rgb8, Core::ImageFormat::Rgba8, Core::ImageFormat::Rgba4444, Core::ImageFormat::Rf,
            Core::ImageFormat::Rgf,  Core::ImageFormat::Rgbf,  Core::ImageFormat::Rgbaf,    Core::ImageFormat::Rh,
            Core::ImageFormat::Rgh,  Core::ImageFormat::Rgbh,  Core::ImageFormat::Rgbah,    Core::ImageFormat::Rgbe9995,
            Core::ImageFormat::R16,  Core::ImageFormat::Rg16,  Core::ImageFormat::Rgb16,    Core::ImageFormat::Rgba16,
            Core::ImageFormat::R16i, Core::ImageFormat::Rg16i, Core::ImageFormat::Rgb16i,   Core::ImageFormat::Rgba16i,
        };
        for (const Core::ImageFormat format : formats) {
            const Core::Image image = Steps(4, 4, format);
            const Core::Rid texture = Create2d(storage, image);
            ASSERT_TRUE(storage.TextureGetRdTexture(texture).IsValid()) << Core::ImageFormatName(format);
            EXPECT_EQ(storage.TextureGetFormat(texture), format);
            EXPECT_EQ(storage.TextureGetType(texture), TextureStorage::TYPE_2D);
            EXPECT_EQ(storage.Texture2dGetSize(texture), Math::IVec2(4, 4));
            EXPECT_TRUE(SameImage(storage.Texture2dGet(texture), image)) << Core::ImageFormatName(format);
            storage.TextureFree(texture);
        }

        // RGBA8 has an sRGB view, which texture_get_rd_texture gives when asked; R8 has none and gives the texture.
        const Core::Rid color = Create2d(storage, Steps(8, 8, Core::ImageFormat::Rgba8));
        EXPECT_TRUE(storage.TextureGetRdTexture(color, true).IsValid());
        EXPECT_NE(storage.TextureGetRdTexture(color, true), storage.TextureGetRdTexture(color));
        EXPECT_NE(storage.TextureGetNativeHandle(color), 0u);
        const Core::Rid red = Create2d(storage, Steps(8, 8, Core::ImageFormat::R8));
        EXPECT_EQ(storage.TextureGetRdTexture(red, true), storage.TextureGetRdTexture(red));

        // Mipmaps go up with the image and come back.
        Core::Image mipmapped = Steps(8, 8, Core::ImageFormat::Rgba8);
        ASSERT_TRUE(mipmapped.GenerateMipmaps().HasValue());
        const Core::Rid levels = Create2d(storage, mipmapped);
        EXPECT_TRUE(SameImage(storage.Texture2dGet(levels), mipmapped));

        // texture_2d_update: the same size and format, else refused.
        const Core::Image next = Steps(8, 8, Core::ImageFormat::Rgba8, 5);
        storage.Texture2dUpdate(color, next);
        EXPECT_TRUE(SameImage(storage.Texture2dGet(color), next));
        storage.Texture2dUpdate(color, Steps(4, 4, Core::ImageFormat::Rgba8));
        storage.Texture2dUpdate(color, Steps(8, 8, Core::ImageFormat::Rgb8));
        EXPECT_TRUE(SameImage(storage.Texture2dGet(color), next));

        // An empty image (Godot's null Ref<Image>) makes no texture.
        const Core::Rid none = Create2d(storage, Core::Image());
        EXPECT_FALSE(storage.TextureGetRdTexture(none).IsValid());

        EXPECT_TRUE(storage.Free(color));
        EXPECT_TRUE(storage.Free(red));
        EXPECT_TRUE(storage.Free(levels));
        EXPECT_FALSE(storage.OwnsTexture(color));
        EXPECT_FALSE(storage.Free(color));
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, LayeredTexturesAndCubemaps) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        std::vector<Core::Image> layers;
        for (int i = 0; i < 3; ++i) {
            layers.push_back(Steps(4, 4, Core::ImageFormat::Rgba8, i * 11));
        }
        const Core::Rid array = storage.TextureAllocate();
        storage.Texture2dLayeredInitialize(array, layers, RSE::TEXTURE_LAYERED_2D_ARRAY);
        ASSERT_TRUE(storage.TextureGetRdTexture(array).IsValid());
        EXPECT_EQ(storage.TextureGetType(array), TextureStorage::TYPE_LAYERED);
        EXPECT_EQ(storage.TextureGetLayers(array), 3);
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(SameImage(storage.Texture2dLayerGet(array, i), layers[std::size_t(i)])) << i;
        }
        // A layer's update names its layer, which must exist.
        const Core::Image next = Steps(4, 4, Core::ImageFormat::Rgba8, 99);
        storage.Texture2dUpdate(array, next, 2);
        EXPECT_TRUE(SameImage(storage.Texture2dLayerGet(array, 2), next));
        storage.Texture2dUpdate(array, Steps(4, 4, Core::ImageFormat::Rgba8, 7), 3);
        EXPECT_TRUE(SameImage(storage.Texture2dLayerGet(array, 2), next));

        // A cubemap takes six layers, a cubemap array a multiple of six; layers must agree in size and format.
        std::vector<Core::Image> faces(6, Steps(4, 4, Core::ImageFormat::Rgba8));
        const Core::Rid cubemap = storage.TextureAllocate();
        storage.Texture2dLayeredInitialize(cubemap, faces, RSE::TEXTURE_LAYERED_CUBEMAP);
        EXPECT_TRUE(storage.TextureGetRdTexture(cubemap).IsValid());
        EXPECT_EQ(storage.TextureGetLayers(cubemap), 6);

        const Core::Rid fiveFaces = storage.TextureAllocate();
        storage.Texture2dLayeredInitialize(fiveFaces, std::span(faces).first(5), RSE::TEXTURE_LAYERED_CUBEMAP);
        EXPECT_FALSE(storage.TextureGetRdTexture(fiveFaces).IsValid());
        std::vector<Core::Image> mixed = {Steps(4, 4, Core::ImageFormat::Rgba8), Steps(8, 8, Core::ImageFormat::Rgba8)};
        const Core::Rid mixedSizes = storage.TextureAllocate();
        storage.Texture2dLayeredInitialize(mixedSizes, mixed, RSE::TEXTURE_LAYERED_2D_ARRAY);
        EXPECT_FALSE(storage.TextureGetRdTexture(mixedSizes).IsValid());

        storage.TextureFree(array);
        storage.TextureFree(cubemap);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, ThreeDTexturesKeepTheirSlices) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        std::vector<Core::Image> slices;
        for (int i = 0; i < 4; ++i) {
            slices.push_back(Steps(4, 4, Core::ImageFormat::Rgba8, i * 5));
        }
        const Core::Rid volume = storage.TextureAllocate();
        storage.Texture3dInitialize(volume, Core::ImageFormat::Rgba8, 4, 4, 4, false, slices);
        ASSERT_TRUE(storage.TextureGetRdTexture(volume).IsValid());
        EXPECT_EQ(storage.TextureGetType(volume), TextureStorage::TYPE_3D);
        std::vector<Core::Image> back = storage.Texture3dGet(volume);
        ASSERT_EQ(back.size(), slices.size());
        for (std::size_t i = 0; i < slices.size(); ++i) {
            EXPECT_TRUE(SameImage(back[i], slices[i])) << i;
        }

        // texture_3d_update converts to the validated format: RGB8 slices go up as RGBA8 and come back as RGB8.
        std::vector<Core::Image> rgb;
        for (int i = 0; i < 2; ++i) {
            rgb.push_back(Steps(2, 2, Core::ImageFormat::Rgb8, i));
        }
        const Core::Rid rgbVolume = storage.TextureAllocate();
        storage.Texture3dInitialize(rgbVolume, Core::ImageFormat::Rgb8, 2, 2, 2, false, rgb);
        std::vector<Core::Image> rgbNext = {Steps(2, 2, Core::ImageFormat::Rgb8, 6),
                                            Steps(2, 2, Core::ImageFormat::Rgb8, 7)};
        storage.Texture3dUpdate(rgbVolume, rgbNext);
        back = storage.Texture3dGet(rgbVolume);
        ASSERT_EQ(back.size(), 2u);
        EXPECT_TRUE(SameImage(back[0], rgbNext[0]));
        EXPECT_TRUE(SameImage(back[1], rgbNext[1]));

        // With mipmaps: the depth images of each level (2 of 2 x 2, then 1 of 1 x 1), the count made again.
        std::vector<Core::Image> levels = {Steps(2, 2, Core::ImageFormat::Rgba8, 1),
                                           Steps(2, 2, Core::ImageFormat::Rgba8, 2),
                                           Steps(1, 1, Core::ImageFormat::Rgba8, 3)};
        const Core::Rid mipmapped = storage.TextureAllocate();
        storage.Texture3dInitialize(mipmapped, Core::ImageFormat::Rgba8, 2, 2, 2, true, levels);
        ASSERT_TRUE(storage.TextureGetRdTexture(mipmapped).IsValid());
        EXPECT_EQ(test.device->GetRenderingDevice().TextureGetFormat(storage.TextureGetRdTexture(mipmapped)).mipmaps,
                  2u);
        back = storage.Texture3dGet(mipmapped);
        ASSERT_EQ(back.size(), 3u);
        EXPECT_TRUE(SameImage(back[2], levels[2]));

        // Images that do not make the volume are refused (Godot's validate_3d_image).
        const Core::Rid missing = storage.TextureAllocate();
        storage.Texture3dInitialize(missing, Core::ImageFormat::Rgba8, 4, 4, 4, false, std::span(slices).first(3));
        EXPECT_FALSE(storage.TextureGetRdTexture(missing).IsValid());

        storage.TextureFree(volume);
        storage.TextureFree(rgbVolume);
        storage.TextureFree(mipmapped);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, ProxiesFollowTheirTexture) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        const Core::Image first = Steps(4, 4, Core::ImageFormat::Rgba8, 1);
        const Core::Image second = Steps(4, 4, Core::ImageFormat::Rgba8, 2);
        const Core::Rid base = Create2d(storage, first);
        const Core::Rid other = Create2d(storage, second);

        const Core::Rid proxy = storage.TextureAllocate();
        storage.TextureProxyInitialize(proxy, base);
        ASSERT_TRUE(storage.TextureGetRdTexture(proxy).IsValid());
        EXPECT_NE(storage.TextureGetRdTexture(proxy), storage.TextureGetRdTexture(base)); // a shared view
        EXPECT_TRUE(SameImage(storage.Texture2dGet(proxy), first));
        EXPECT_EQ(storage.TextureSizeWithProxy(proxy), Math::Vec2(4.0f, 4.0f));

        storage.TextureProxyUpdate(proxy, other);
        EXPECT_TRUE(SameImage(storage.Texture2dGet(proxy), second));
        // A proxy cannot stand for a proxy.
        const Core::Rid proxyOfProxy = storage.TextureAllocate();
        storage.TextureProxyInitialize(proxyOfProxy, other);
        storage.TextureProxyUpdate(proxyOfProxy, proxy);
        EXPECT_TRUE(SameImage(storage.Texture2dGet(proxyOfProxy), second));

        // Freeing the texture leaves its proxies without one.
        storage.TextureFree(other);
        EXPECT_FALSE(storage.TextureGetRdTexture(proxy).IsValid());
        storage.TextureFree(proxy);
        storage.TextureFree(proxyOfProxy);
        storage.TextureFree(base);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, ReplacingATextureKeepsItsRid) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        const Core::Image small = Steps(4, 4, Core::ImageFormat::Rgba8, 1);
        const Core::Image large = Steps(8, 8, Core::ImageFormat::Rgba8, 2);
        const Core::Rid texture = Create2d(storage, small);
        const Core::Rid proxy = storage.TextureAllocate();
        storage.TextureProxyInitialize(proxy, texture);

        // texture_replace: the texture takes the other's data and size, its proxies follow, the other is freed.
        const Core::Rid by = Create2d(storage, large);
        storage.TextureReplace(texture, by);
        EXPECT_FALSE(storage.OwnsTexture(by));
        EXPECT_TRUE(SameImage(storage.Texture2dGet(texture), large));
        EXPECT_EQ(storage.Texture2dGetSize(texture), Math::IVec2(8, 8));
        EXPECT_TRUE(SameImage(storage.Texture2dGet(proxy), large));

        // texture_replace_compatible: the device texture of the other takes the old one's place.
        const Core::Image again = Steps(8, 8, Core::ImageFormat::Rgba8, 3);
        const Core::Rid compatible = Create2d(storage, again);
        const TextureId replacement = storage.TextureGetRdTexture(compatible);
        storage.TextureReplaceCompatible(texture, compatible);
        EXPECT_FALSE(storage.OwnsTexture(compatible));
        EXPECT_EQ(storage.TextureGetRdTexture(texture), replacement);
        EXPECT_TRUE(SameImage(storage.Texture2dGet(texture), again));

        // A proxy is not replaced.
        const Core::Rid stays = Create2d(storage, small);
        storage.TextureReplace(proxy, stays);
        EXPECT_TRUE(storage.OwnsTexture(stays));

        storage.TextureFree(stays);
        storage.TextureFree(proxy);
        storage.TextureFree(texture);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, PlaceholdersAreGodotsCheckerboard) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        const Math::Vec4 magenta(1, 0, 1, 1);
        const Math::Vec4 black(0, 0, 0, 1);

        const Core::Rid flat = storage.TextureAllocate();
        storage.Texture2dPlaceholderInitialize(flat);
        const Core::Image image = storage.Texture2dGet(flat);
        ASSERT_EQ(image.Width(), 4u);
        for (std::uint32_t y = 0; y < 4; ++y) {
            for (std::uint32_t x = 0; x < 4; ++x) {
                EXPECT_EQ(image.PixelAt(x, y), (x + y) % 2 == 0 ? magenta : black) << x << "," << y;
            }
        }

        const Core::Rid array = storage.TextureAllocate();
        storage.Texture2dLayeredPlaceholderInitialize(array, RSE::TEXTURE_LAYERED_2D_ARRAY);
        EXPECT_EQ(storage.TextureGetLayers(array), 1);
        const Core::Rid cubemap = storage.TextureAllocate();
        storage.Texture2dLayeredPlaceholderInitialize(cubemap, RSE::TEXTURE_LAYERED_CUBEMAP);
        EXPECT_EQ(storage.TextureGetLayers(cubemap), 6);

        // The 3D placeholder alternates the checkerboard and its quarter turn, which on four squares swaps them.
        const Core::Rid volume = storage.TextureAllocate();
        storage.Texture3dPlaceholderInitialize(volume);
        const std::vector<Core::Image> slices = storage.Texture3dGet(volume);
        ASSERT_EQ(slices.size(), 4u);
        EXPECT_EQ(slices[0].PixelAt(0, 0), magenta);
        EXPECT_EQ(slices[1].PixelAt(0, 0), black);
        EXPECT_EQ(slices[2].PixelAt(0, 0), magenta);
        EXPECT_EQ(slices[3].PixelAt(0, 0), black);

        storage.TextureFree(flat);
        storage.TextureFree(array);
        storage.TextureFree(cubemap);
        storage.TextureFree(volume);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, DrawableTexturesStartFilled) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        const Math::Vec4 red(1, 0, 0, 1);
        const Core::Rid drawable = storage.TextureAllocate();
        storage.TextureDrawableInitialize(drawable, 8, 4, RSE::TEXTURE_DRAWABLE_FORMAT_RGBA8, red, true);
        ASSERT_TRUE(storage.TextureGetRdTexture(drawable).IsValid());
        const Core::Image image = storage.Texture2dGet(drawable);
        EXPECT_EQ(image.Width(), 8u);
        EXPECT_EQ(image.Height(), 4u);
        EXPECT_TRUE(image.HasMipmaps());
        EXPECT_EQ(image.PixelAt(7, 3), red);
        // It can be drawn into (a color attachment and storage image) and copied from.
        const TextureFormat format =
            test.device->GetRenderingDevice().TextureGetFormat(storage.TextureGetRdTexture(drawable));
        EXPECT_NE(format.usageBits & TextureUsageBits(TextureUsage::ColorAttachment), 0u);
        EXPECT_NE(format.usageBits & TextureUsageBits(TextureUsage::Storage), 0u);

        const Core::Rid half = storage.TextureAllocate();
        storage.TextureDrawableInitialize(half, 4, 4, RSE::TEXTURE_DRAWABLE_FORMAT_RGBAH, Math::Vec4(0.5f), false);
        EXPECT_EQ(storage.Texture2dGet(half).PixelAt(0, 0), Math::Vec4(0.5f));

        // Godot's limits: 1 to 16383 pixels a side.
        const Core::Rid empty = storage.TextureAllocate();
        storage.TextureDrawableInitialize(empty, 0, 4, RSE::TEXTURE_DRAWABLE_FORMAT_RGBA8, red, false);
        EXPECT_FALSE(storage.TextureGetRdTexture(empty).IsValid());
        const Core::Rid huge = storage.TextureAllocate();
        storage.TextureDrawableInitialize(huge, 16384, 4, RSE::TEXTURE_DRAWABLE_FORMAT_RGBA8, red, false);
        EXPECT_FALSE(storage.TextureGetRdTexture(huge).IsValid());

        storage.TextureFree(drawable);
        storage.TextureFree(half);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, TexturesOverTheDevicesOwn) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        TextureFormat format;
        format.format = DataFormat::R8G8B8A8Unorm;
        format.width = 4;
        format.height = 4;
        format.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::ColorAttachment |
                                            TextureUsage::CanCopyFrom | TextureUsage::CanUpdate);
        // Godot's texture_rd_initialize makes an sRGB view of it, so its format must be mutable to begin with.
        format.shareableFormats = {DataFormat::R8G8B8A8Unorm, DataFormat::R8G8B8A8Srgb};
        const Core::Image pixels = Steps(4, 4, Core::ImageFormat::Rgba8, 4);
        const TextureId own = device.TextureCreate(
            format, TextureView(), {std::vector<std::uint8_t>(pixels.Pixels().begin(), pixels.Pixels().end())});
        ASSERT_TRUE(own.IsValid());

        // texture_rd_initialize: the format back from Godot's table, a shared view (and an sRGB one) over it.
        const Core::Rid texture = storage.TextureAllocate();
        storage.TextureRdInitialize(texture, own);
        ASSERT_TRUE(storage.TextureGetRdTexture(texture).IsValid());
        EXPECT_NE(storage.TextureGetRdTexture(texture), own);
        EXPECT_TRUE(storage.TextureGetRdTexture(texture, true).IsValid());
        EXPECT_EQ(storage.TextureGetFormat(texture), Core::ImageFormat::Rgba8);
        EXPECT_TRUE(SameImage(storage.Texture2dGet(texture), pixels));

        // Not over a shared texture, nor one that cannot be sampled.
        const Core::Rid overShared = storage.TextureAllocate();
        storage.TextureRdInitialize(overShared, storage.TextureGetRdTexture(texture));
        EXPECT_FALSE(storage.TextureGetRdTexture(overShared).IsValid());
        TextureFormat attachmentOnly = format;
        attachmentOnly.usageBits = TextureUsageBits(TextureUsage::ColorAttachment);
        attachmentOnly.shareableFormats.clear();
        const TextureId unsampled = device.TextureCreate(attachmentOnly, TextureView());
        const Core::Rid overUnsampled = storage.TextureAllocate();
        storage.TextureRdInitialize(overUnsampled, unsampled);
        EXPECT_FALSE(storage.TextureGetRdTexture(overUnsampled).IsValid());

        // texture_create_from_native_handle: a texture over a native image (here one of the storage's own). An image
        // whose format has an sRGB view is not wrapped here: Godot's Vulkan driver leaves the usage of an image it did
        // not make at zero, which the sRGB view hands to Vulkan (a Godot bug, kept and recorded). Godot also keeps only
        // the views it makes over the device texture it wraps the image in, and nothing frees that one (a Godot leak,
        // kept): the device frees it as it ends.
        const Core::Rid red = Create2d(storage, Steps(4, 4, Core::ImageFormat::R8));
        const std::uint64_t handle = storage.TextureGetNativeHandle(red);
        ASSERT_NE(handle, 0u);
        const Core::Rid native =
            storage.TextureCreateFromNativeHandle(RSE::TEXTURE_TYPE_2D, Core::ImageFormat::R8, handle, 4, 4, 1);
        ASSERT_TRUE(storage.TextureGetRdTexture(native).IsValid());
        // Godot's table reads a device's R8 texture as L8 (its red seen in every colour channel).
        EXPECT_EQ(storage.TextureGetFormat(native), Core::ImageFormat::L8);
        EXPECT_NE(storage.TextureGetNativeHandle(texture), 0u);

        storage.TextureFree(native);
        storage.TextureFree(red);
        storage.TextureFree(texture);
        device.FreeRid(unsampled);
        device.FreeRid(own);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, ReportsItsTexturesAndKeepsTheAtlasLists) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        const Core::Rid flat = Create2d(storage, Steps(8, 4, Core::ImageFormat::Rgba8));
        std::vector<Core::Image> layers(2, Steps(4, 4, Core::ImageFormat::Rgba8));
        const Core::Rid array = storage.TextureAllocate();
        storage.Texture2dLayeredInitialize(array, layers, RSE::TEXTURE_LAYERED_2D_ARRAY);

        storage.TextureSetPath(flat, "engine:test_texture");
        EXPECT_EQ(storage.TextureGetPath(flat), "engine:test_texture");
        storage.TextureSetSizeOverride(flat, 16, 2);
        EXPECT_EQ(storage.Texture2dGetSize(flat), Math::IVec2(16, 2));
        storage.TextureSetSizeOverride(array, 16, 2); // only a 2D texture's size is overridden
        EXPECT_EQ(storage.Texture2dGetSize(array), Math::IVec2(4, 4));

        std::vector<TextureInfo> info;
        storage.TextureDebugUsage(&info);
        ASSERT_EQ(info.size(), 2u);
        const auto flatInfo = std::ranges::find(info, std::string("engine:test_texture"), &TextureInfo::path);
        ASSERT_NE(flatInfo, info.end());
        EXPECT_EQ(flatInfo->width, 8u);
        EXPECT_EQ(flatInfo->depth, 0u);
        EXPECT_EQ(flatInfo->bytes, 8 * 4 * 4);
        EXPECT_EQ(flatInfo->type, RSE::TEXTURE_TYPE_2D);
        EXPECT_TRUE(flatInfo->texture.IsNull()); // Godot never sets it (a Godot bug, kept)
        const auto arrayInfo = std::ranges::find(info, RSE::TEXTURE_TYPE_LAYERED, &TextureInfo::type);
        ASSERT_NE(arrayInfo, info.end());
        EXPECT_EQ(arrayInfo->depth, 2u);
        EXPECT_EQ(arrayInfo->bytes, 4 * 4 * 4 * 2);

        // The atlases count their users; a texture freed leaves them.
        storage.TextureAddToDecalAtlas(flat);
        storage.TextureAddToDecalAtlas(flat, true);
        storage.TextureRemoveFromDecalAtlas(flat, true);
        storage.TextureRemoveFromDecalAtlas(flat);
        storage.TextureAddToAreaLightAtlas(array);
        storage.TextureAddToDecalAtlas(array);

        storage.Texture2dAttachStreamingState(flat, Core::Rid());
        EXPECT_TRUE(storage.Free(flat));
        EXPECT_TRUE(storage.Free(array)); // and leaves both atlases, or the storage would report it at exit
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, CanvasTexturesTellOfTheirChanges) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        struct Heard {
            int changed = 0;
            int deleted = 0;
        } heard;
        const Core::Rid canvas = storage.CanvasTextureAllocate();
        storage.CanvasTextureInitialize(canvas);
        EXPECT_TRUE(storage.OwnsCanvasTexture(canvas));
        storage.CanvasTextureSetInvalidationCallback(
            canvas,
            [](bool deleted, void *userdata) {
                Heard &h = *static_cast<Heard *>(userdata);
                (deleted ? h.deleted : h.changed)++;
            },
            &heard);
        const Core::Rid texture = Create2d(storage, Steps(4, 4, Core::ImageFormat::Rgba8));
        storage.CanvasTextureSetChannel(canvas, RSE::CANVAS_TEXTURE_CHANNEL_DIFFUSE, texture);
        storage.CanvasTextureSetChannel(canvas, RSE::CANVAS_TEXTURE_CHANNEL_NORMAL, texture);
        storage.CanvasTextureSetShadingParameters(canvas, Math::Vec4(1, 0, 0, 1), 0.5f);
        storage.CanvasTextureSetTextureFilter(canvas, RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST);
        storage.CanvasTextureSetTextureRepeat(canvas, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED);
        EXPECT_EQ(heard.changed, 2); // each channel set clears the cache
        EXPECT_TRUE(storage.Free(canvas));
        EXPECT_EQ(heard.deleted, 1);
        storage.TextureFree(texture);
    }
    ExpectValidationClean(*test.device);
}

#if RUNIC_DEVELOPMENT_BUILD
TEST(TextureStorage, TheEditorKeepsATexturesImageUntilItChanges) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        FramebufferCacheRd framebuffers(test.device->GetRenderingDevice());
        TextureStorage storage(test.device->GetRenderingDevice(), framebuffers);
        storage.SetEditorHint(true);
        const Core::Image first = Steps(4, 4, Core::ImageFormat::Rgba8, 1);
        const Core::Rid texture = Create2d(storage, first);
        EXPECT_TRUE(SameImage(storage.Texture2dGet(texture), first)); // read back, then kept
        EXPECT_TRUE(SameImage(storage.Texture2dGet(texture), first));
        const Core::Image second = Steps(4, 4, Core::ImageFormat::Rgba8, 2);
        storage.Texture2dUpdate(texture, second); // drops the kept image
        EXPECT_TRUE(SameImage(storage.Texture2dGet(texture), second));
        storage.TextureFree(texture);
    }
    ExpectValidationClean(*test.device);
}
#endif

// ---- REN-6 (checkpoint 1, step 5, part 4): Godot's render targets ------------------------------------------------

namespace {

TextureFormat FormatOf(RenderingDevice &device, TextureId texture) { return device.TextureGetFormat(texture); }

// The first texel of a layer read back, as bytes.
std::vector<std::uint8_t> FirstTexel(RenderingDevice &device, TextureId texture, std::size_t texelSize) {
    const std::vector<std::uint8_t> data = device.TextureGetData(texture, 0);
    return {data.begin(), data.begin() + std::ptrdiff_t(std::min(texelSize, data.size()))};
}

} // namespace

TEST(TextureStorage, RenderTargetsAreGodots) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);

        // render_target_create: a texture of the storage (a placeholder until it has a size), no color yet.
        const Core::Rid target = storage.RenderTargetCreate();
        ASSERT_TRUE(storage.OwnsRenderTarget(target));
        const Core::Rid texture = storage.RenderTargetGetTexture(target);
        ASSERT_TRUE(storage.OwnsTexture(texture));
        EXPECT_TRUE(storage.TextureGetRdTexture(texture).IsValid()); // the placeholder's
        EXPECT_FALSE(storage.RenderTargetGetRdTexture(target).IsValid());
        EXPECT_EQ(storage.RenderTargetGetSize(target), Math::IVec2(0, 0));

        // Sized: Godot's color, an RGBA8 texture with an sRGB view possible, sampled, drawn, read and stored to.
        storage.RenderTargetSetSize(target, 64, 32, 1);
        EXPECT_EQ(storage.RenderTargetGetSize(target), Math::IVec2(64, 32));
        const TextureId color = storage.RenderTargetGetRdTexture(target);
        ASSERT_TRUE(color.IsValid());
        TextureFormat format = FormatOf(device, color);
        EXPECT_EQ(format.format, DataFormat::R8G8B8A8Unorm);
        EXPECT_EQ(format.width, 64u);
        EXPECT_EQ(format.height, 32u);
        EXPECT_EQ(format.arrayLayers, 1u);
        EXPECT_EQ(format.textureType, Renderer::TextureType::Texture2D);
        EXPECT_EQ(format.samples, TextureSamples::Samples1);
        EXPECT_EQ(format.usageBits, TextureUsageBits(TextureUsage::Sampling | TextureUsage::ColorAttachment |
                                                     TextureUsage::CanCopyFrom | TextureUsage::Storage));
        EXPECT_EQ(format.shareableFormats,
                  (std::vector<DataFormat>{DataFormat::R8G8B8A8Unorm, DataFormat::R8G8B8A8Srgb}));
        EXPECT_FALSE(format.isResolveBuffer);
        EXPECT_EQ(storage.RenderTargetGetRdTextureSlice(target, 0), color); // one view: the color itself
        EXPECT_FALSE(storage.RenderTargetGetRdTextureMsaa(target).IsValid());

        // Its texture now shows the color through shared views, with the render target's size and image format.
        EXPECT_TRUE(device.TextureIsShared(storage.TextureGetRdTexture(texture)));
        EXPECT_TRUE(device.TextureIsShared(storage.TextureGetRdTexture(texture, true)));
        EXPECT_EQ(storage.TextureSizeWithProxy(texture), Math::Vec2(64.0f, 32.0f));
        EXPECT_EQ(storage.TextureGetFormat(texture), Core::ImageFormat::Rgb8); // opaque
        storage.RenderTargetSetTransparent(target, true);
        EXPECT_TRUE(storage.RenderTargetGetTransparent(target));
        EXPECT_EQ(storage.TextureGetFormat(texture), Core::ImageFormat::Rgba8);

        // HDR: half floats, with no sRGB format of their own.
        storage.RenderTargetSetUseHdr(target, true);
        EXPECT_TRUE(storage.RenderTargetIsUsingHdr(target));
        format = FormatOf(device, storage.RenderTargetGetRdTexture(target));
        EXPECT_EQ(format.format, DataFormat::R16G16B16A16Sfloat);
        EXPECT_EQ(storage.TextureGetFormat(texture), Core::ImageFormat::Rgbah);
        storage.RenderTargetSetTransparent(target, false);
        EXPECT_EQ(storage.TextureGetFormat(texture), Core::ImageFormat::Rgbh);
        storage.RenderTargetSetUseHdr(target, false);

        // Two views: an array of two layers, a slice per view.
        storage.RenderTargetSetSize(target, 16, 16, 2);
        const TextureId views = storage.RenderTargetGetRdTexture(target);
        format = FormatOf(device, views);
        EXPECT_EQ(format.textureType, Renderer::TextureType::Texture2DArray);
        EXPECT_EQ(format.arrayLayers, 2u);
        const TextureId first = storage.RenderTargetGetRdTextureSlice(target, 0);
        const TextureId second = storage.RenderTargetGetRdTextureSlice(target, 1);
        EXPECT_TRUE(first.IsValid());
        EXPECT_TRUE(second.IsValid());
        EXPECT_NE(first, second);
        EXPECT_EQ(storage.RenderTargetGetRdTextureSlice(target, 0), first); // made once
        EXPECT_FALSE(storage.RenderTargetGetRdTextureSlice(target, 2).IsValid());

        // No size: no color.
        storage.RenderTargetSetSize(target, 0, 0, 1);
        EXPECT_FALSE(storage.RenderTargetGetRdTexture(target).IsValid());

        // Its texture is the render target's to free: free() refuses it, and frees it with the render target.
        EXPECT_TRUE(storage.Free(texture));
        EXPECT_TRUE(storage.OwnsTexture(texture));
        EXPECT_TRUE(storage.Free(target));
        EXPECT_FALSE(storage.OwnsRenderTarget(target));
        EXPECT_FALSE(storage.OwnsTexture(texture));
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, RenderTargetsClearAsRequested) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        const Core::Rid target = storage.RenderTargetCreate();
        storage.RenderTargetSetSize(target, 8, 8, 1);

        // The framebuffer comes from the framebuffer cache: the same one each time.
        const FramebufferId framebuffer = storage.RenderTargetGetRdFramebuffer(target);
        ASSERT_TRUE(framebuffer.IsValid());
        EXPECT_EQ(storage.RenderTargetGetRdFramebuffer(target), framebuffer);

        // A request is kept until done; done, it clears the color with the color asked for.
        const Math::Vec4 clear(0.2f, 0.4f, 1.0f, 0.6f);
        EXPECT_FALSE(storage.RenderTargetIsClearRequested(target));
        storage.RenderTargetRequestClear(target, clear);
        EXPECT_TRUE(storage.RenderTargetIsClearRequested(target));
        EXPECT_EQ(storage.RenderTargetGetClearRequestColor(target), clear);
        storage.RenderTargetSetMsaaNeedsResolve(target, true);
        storage.RenderTargetDoClearRequest(target);
        EXPECT_FALSE(storage.RenderTargetIsClearRequested(target));
        EXPECT_FALSE(storage.RenderTargetGetMsaaNeedsResolve(target)); // the clear resolved it
        const std::vector<std::uint8_t> texel = FirstTexel(device, storage.RenderTargetGetRdTexture(target), 4);
        ASSERT_EQ(texel.size(), 4u);
        EXPECT_NEAR(texel[0], 51, 1);
        EXPECT_NEAR(texel[1], 102, 1);
        EXPECT_NEAR(texel[2], 255, 1);
        EXPECT_NEAR(texel[3], 153, 1);

        // Disabled, a request does nothing.
        storage.RenderTargetRequestClear(target, Math::Vec4(1.0f));
        storage.RenderTargetDisableClearRequest(target);
        storage.RenderTargetDoClearRequest(target);
        EXPECT_NEAR(FirstTexel(device, storage.RenderTargetGetRdTexture(target), 4)[0], 51, 1);

        // HDR: the color asked for is sRGB, the buffer linear (Color::srgb_to_linear, its alpha kept).
        storage.RenderTargetSetUseHdr(target, true);
        storage.RenderTargetRequestClear(target, Math::Vec4(0.5f, 0.5f, 0.0f, 0.5f));
        storage.RenderTargetDoClearRequest(target);
        const std::vector<std::uint8_t> half = FirstTexel(device, storage.RenderTargetGetRdTexture(target), 8);
        ASSERT_EQ(half.size(), 8u);
        std::uint16_t halves[4];
        std::memcpy(halves, half.data(), sizeof(halves));
        const float linear = std::pow((0.5f + 0.055f) / 1.055f, 2.4f);
        EXPECT_NEAR(Core::HalfToFloat(halves[0]), linear, 1e-3f);
        EXPECT_NEAR(Core::HalfToFloat(halves[1]), linear, 1e-3f);
        EXPECT_EQ(Core::HalfToFloat(halves[2]), 0.0f);
        EXPECT_EQ(Core::HalfToFloat(halves[3]), 0.5f);
        EXPECT_TRUE(storage.Free(target));
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, RenderTargetsTakeTheNearestMsaa) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        // RenderSceneBuffersRD's helpers, both ways.
        for (const RSE::ViewportMSAA msaa :
             {RSE::VIEWPORT_MSAA_DISABLED, RSE::VIEWPORT_MSAA_2X, RSE::VIEWPORT_MSAA_4X, RSE::VIEWPORT_MSAA_8X}) {
            EXPECT_EQ(RenderSceneBuffersRd::SamplesToMsaa(RenderSceneBuffersRd::MsaaToSamples(msaa)), msaa);
        }
        // What the device supports for the color, as a multisampled attachment.
        EXPECT_EQ(TextureStorage::RenderTargetGetNearestSupportedMsaa(device, RSE::VIEWPORT_MSAA_DISABLED, false),
                  RSE::VIEWPORT_MSAA_DISABLED);
        TextureFormat query;
        query.format = DataFormat::R8G8B8A8Unorm;
        query.usageBits = TextureUsageBits(TextureUsage::ColorAttachment);
        query.samples = TextureSamples::Samples4;
        const RSE::ViewportMSAA nearest =
            RenderSceneBuffersRd::SamplesToMsaa(device.TextureGetNearestSupportedSamples(query));
        EXPECT_EQ(TextureStorage::RenderTargetGetNearestSupportedMsaa(device, RSE::VIEWPORT_MSAA_4X, false), nearest);
        EXPECT_EQ(TextureStorage::RenderTargetGetColorUsageBits(true), TextureUsageBits(TextureUsage::ColorAttachment));
        EXPECT_EQ(TextureStorage::RenderTargetGetColorFormat(false, true), DataFormat::R8G8B8A8Srgb);
        EXPECT_EQ(TextureStorage::RenderTargetGetColorFormat(true, true), DataFormat::R16G16B16A16Sfloat);

        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        const Core::Rid target = storage.RenderTargetCreate();
        storage.RenderTargetSetSize(target, 16, 16, 1);
        storage.RenderTargetSetMsaa(target, RSE::VIEWPORT_MSAA_4X);
        EXPECT_EQ(storage.RenderTargetGetMsaa(target), nearest);
        if (nearest != RSE::VIEWPORT_MSAA_DISABLED) {
            // A discardable multisampled color, resolved into the color.
            const TextureId multisample = storage.RenderTargetGetRdTextureMsaa(target);
            ASSERT_TRUE(multisample.IsValid());
            const TextureFormat format = FormatOf(device, multisample);
            EXPECT_EQ(format.samples, RenderSceneBuffersRd::MsaaToSamples(nearest));
            EXPECT_EQ(format.usageBits, TextureUsageBits(TextureUsage::ColorAttachment));
            EXPECT_TRUE(format.isDiscardable);
            EXPECT_FALSE(format.isResolveBuffer);
            EXPECT_TRUE(FormatOf(device, storage.RenderTargetGetRdTexture(target)).isResolveBuffer);

            // The clear draws into the multisampled color; the pass resolves it.
            storage.RenderTargetRequestClear(target, Math::Vec4(0.2f, 0.4f, 1.0f, 0.6f));
            storage.RenderTargetDoClearRequest(target);
            const std::vector<std::uint8_t> texel = FirstTexel(device, storage.RenderTargetGetRdTexture(target), 4);
            ASSERT_EQ(texel.size(), 4u);
            EXPECT_NEAR(texel[0], 51, 1);
            EXPECT_NEAR(texel[3], 153, 1);

            // A resolve asked for runs once.
            storage.RenderTargetSetMsaaNeedsResolve(target, true);
            EXPECT_TRUE(storage.RenderTargetGetMsaaNeedsResolve(target));
            storage.RenderTargetDoMsaaResolve(target);
            EXPECT_FALSE(storage.RenderTargetGetMsaaNeedsResolve(target));
        }
        storage.RenderTargetSetMsaa(target, RSE::VIEWPORT_MSAA_DISABLED);
        EXPECT_FALSE(storage.RenderTargetGetRdTextureMsaa(target).IsValid());
        EXPECT_FALSE(FormatOf(device, storage.RenderTargetGetRdTexture(target)).isResolveBuffer);
        EXPECT_TRUE(storage.Free(target));
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, RenderTargetsKeepTheirOverridesAndSlices) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        // Textures of the caller (OpenXR's swapchain images, in Godot): two layers, one a view.
        TextureFormat layered;
        layered.format = DataFormat::R8G8B8A8Unorm;
        layered.width = 8;
        layered.height = 8;
        layered.arrayLayers = 2;
        layered.textureType = Renderer::TextureType::Texture2DArray;
        layered.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::ColorAttachment);
        const TextureId color = device.TextureCreate(layered, TextureView());
        const TextureId depth = device.TextureCreate(layered, TextureView());
        const TextureId velocity = device.TextureCreate(layered, TextureView());
        const TextureId velocityDepth = device.TextureCreate(layered, TextureView());
        ASSERT_TRUE(color.IsValid() && depth.IsValid() && velocity.IsValid() && velocityDepth.IsValid());

        const Core::Rid target = storage.RenderTargetCreate();
        storage.RenderTargetSetOverride(target, color, depth, velocity, velocityDepth);
        EXPECT_EQ(storage.RenderTargetGetOverrideColor(target), color);
        EXPECT_EQ(storage.RenderTargetGetOverrideDepth(target), depth);
        EXPECT_EQ(storage.RenderTargetGetOverrideVelocity(target), velocity);
        EXPECT_EQ(storage.RenderTargetGetOverrideVelocityDepth(target), velocityDepth);

        // Overridden, the render target makes no color of its own: its texture is the caller's.
        storage.RenderTargetSetSize(target, 8, 8, 1);
        EXPECT_EQ(storage.RenderTargetGetRdTexture(target), color);
        EXPECT_EQ(storage.RenderTargetGetOverrideDepthSlice(target, 0), depth); // one view: the texture itself
        EXPECT_EQ(storage.RenderTargetGetOverrideVelocitySlice(target, 0), velocity);

        // Two views: a slice per layer, made once (the cache of slices).
        storage.RenderTargetSetSize(target, 8, 8, 2);
        const TextureId depthSlice = storage.RenderTargetGetOverrideDepthSlice(target, 1);
        EXPECT_TRUE(depthSlice.IsValid());
        EXPECT_NE(depthSlice, depth);
        EXPECT_EQ(storage.RenderTargetGetOverrideDepthSlice(target, 1), depthSlice);
        EXPECT_NE(storage.RenderTargetGetOverrideDepthSlice(target, 0), depthSlice);
        const TextureId velocitySlice = storage.RenderTargetGetOverrideVelocitySlice(target, 1);
        EXPECT_TRUE(velocitySlice.IsValid());
        EXPECT_NE(velocitySlice, depthSlice);

        // No override: no slice, and the render target's own color again once it is updated.
        storage.RenderTargetSetOverride(target, TextureId(), TextureId(), TextureId(), TextureId());
        EXPECT_FALSE(storage.RenderTargetGetOverrideDepthSlice(target, 1).IsValid());
        storage.RenderTargetSetSize(target, 4, 4, 1);
        EXPECT_TRUE(storage.RenderTargetGetRdTexture(target).IsValid());
        EXPECT_NE(storage.RenderTargetGetRdTexture(target), color);

        EXPECT_TRUE(storage.Free(target));
        device.FreeRid(color);
        device.FreeRid(depth);
        device.FreeRid(velocity);
        device.FreeRid(velocityDepth);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, RenderTargetsMakeTheirBackBufferWhenAsked) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        const Core::Rid target = storage.RenderTargetCreate();
        storage.RenderTargetSetSize(target, 16, 8, 1);
        EXPECT_FALSE(storage.RenderTargetGetRdBackbuffer(target).IsValid());

        // Its framebuffer asked for, the back buffer is made: the color's format, with Godot's mipmaps.
        const FramebufferId framebuffer = storage.RenderTargetGetRdBackbufferFramebuffer(target);
        EXPECT_TRUE(framebuffer.IsValid());
        const TextureId backbuffer = storage.RenderTargetGetRdBackbuffer(target);
        ASSERT_TRUE(backbuffer.IsValid());
        const TextureFormat format = FormatOf(device, backbuffer);
        EXPECT_EQ(format.format, DataFormat::R8G8B8A8Unorm);
        EXPECT_EQ(format.width, 16u);
        EXPECT_EQ(format.height, 8u);
        EXPECT_EQ(format.mipmaps, Core::RequiredMipmaps(16, 8, Core::ImageFormat::Rgba8));
        EXPECT_EQ(format.usageBits, TextureUsageBits(TextureUsage::ColorAttachment | TextureUsage::Storage |
                                                     TextureUsage::Sampling | TextureUsage::CanCopyTo));
        EXPECT_EQ(storage.RenderTargetGetRdBackbufferFramebuffer(target), framebuffer); // made once

        // A new size frees it.
        storage.RenderTargetSetSize(target, 8, 8, 1);
        EXPECT_FALSE(storage.RenderTargetGetRdBackbuffer(target).IsValid());
        EXPECT_TRUE(storage.Free(target));
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, RenderTargetsKeepGodotsSettings) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        const Core::Rid target = storage.RenderTargetCreate();
        storage.RenderTargetSetSize(target, 100, 50, 1);

        // Godot's defaults.
        EXPECT_FALSE(storage.RenderTargetWasUsed(target));
        EXPECT_FALSE(storage.RenderTargetIsSubsampledEnabled(target));
        EXPECT_TRUE(storage.RenderTargetIsSubsampledAllowed(target));
        EXPECT_FALSE(storage.RenderTargetGetDirectToScreen(target));
        EXPECT_FALSE(storage.RenderTargetIsUsingDebanding(target));
        EXPECT_EQ(storage.RenderTargetGetVrsMode(target), RSE::VIEWPORT_VRS_DISABLED);
        EXPECT_EQ(storage.RenderTargetGetVrsUpdateMode(target), RSE::VIEWPORT_VRS_UPDATE_ONCE);
        EXPECT_FALSE(storage.RenderTargetGetVrsTexture(target).IsValid());
        EXPECT_EQ(storage.RenderTargetGetPosition(target), Math::IVec2(0, 0));
        EXPECT_EQ(storage.RenderTargetGetVelocityTargetSize(target), Math::IVec2(0, 0));
        EXPECT_FALSE(storage.RenderTargetGetFramebufferUniformSet(target).IsValid());
        EXPECT_FALSE(storage.RenderTargetGetBackbufferUniformSet(target).IsValid());

        // Kept as set.
        storage.RenderTargetSetRenderRegion(target, Math::Rect2i(1, 2, 30, 40));
        EXPECT_EQ(storage.RenderTargetGetRenderRegion(target), Math::Rect2i(1, 2, 30, 40));
        storage.RenderTargetSetSubsampledEnabled(target, true);
        EXPECT_TRUE(storage.RenderTargetIsSubsampledEnabled(target));
        storage.RenderTargetSetSubsampledAllowed(target, false);
        EXPECT_FALSE(storage.RenderTargetIsSubsampledAllowed(target));
        storage.RenderTargetSetDirectToScreen(target, true); // not for this renderer
        EXPECT_FALSE(storage.RenderTargetGetDirectToScreen(target));
        storage.RenderTargetSetUseDebanding(target, true);
        EXPECT_TRUE(storage.RenderTargetIsUsingDebanding(target));
        storage.RenderTargetSetVrsMode(target, RSE::VIEWPORT_VRS_TEXTURE);
        EXPECT_EQ(storage.RenderTargetGetVrsMode(target), RSE::VIEWPORT_VRS_TEXTURE);
        storage.RenderTargetSetVrsUpdateMode(target, RSE::VIEWPORT_VRS_UPDATE_ALWAYS);
        EXPECT_EQ(storage.RenderTargetGetVrsUpdateMode(target), RSE::VIEWPORT_VRS_UPDATE_ALWAYS);
        const Core::Rid vrs = storage.TextureAllocate();
        storage.Texture2dPlaceholderInitialize(vrs);
        storage.RenderTargetSetVrsTexture(target, vrs);
        EXPECT_EQ(storage.RenderTargetGetVrsTexture(target), vrs);
        storage.RenderTargetSetAsUnused(target);
        EXPECT_FALSE(storage.RenderTargetWasUsed(target));

        // The SDF's rect: the render target grown on each side by the oversize.
        EXPECT_EQ(storage.RenderTargetGetSdfRect(target), Math::Rect2i(-20, -10, 140, 70)); // 120 % by default
        storage.RenderTargetSetSdfSizeAndScale(target, RSE::VIEWPORT_SDF_OVERSIZE_100_PERCENT,
                                               RSE::VIEWPORT_SDF_SCALE_50_PERCENT);
        EXPECT_EQ(storage.RenderTargetGetSdfRect(target), Math::Rect2i(0, 0, 100, 50));
        storage.RenderTargetSetSdfSizeAndScale(target, RSE::VIEWPORT_SDF_OVERSIZE_150_PERCENT,
                                               RSE::VIEWPORT_SDF_SCALE_50_PERCENT);
        EXPECT_EQ(storage.RenderTargetGetSdfRect(target), Math::Rect2i(-50, -25, 200, 100));
        storage.RenderTargetSetSdfSizeAndScale(target, RSE::VIEWPORT_SDF_OVERSIZE_200_PERCENT,
                                               RSE::VIEWPORT_SDF_SCALE_25_PERCENT);
        EXPECT_EQ(storage.RenderTargetGetSdfRect(target), Math::Rect2i(-100, -50, 300, 150));
        EXPECT_FALSE(storage.RenderTargetIsSdfEnabled(target));
        storage.RenderTargetMarkSdfEnabled(target, true);
        EXPECT_TRUE(storage.RenderTargetIsSdfEnabled(target));

        // With no SDF made, the 2D uniform set gets a dummy texture, made once and freed with the SDF's settings.
        const TextureId dummy = storage.RenderTargetGetSdfTexture(target);
        ASSERT_TRUE(dummy.IsValid());
        EXPECT_EQ(FormatOf(device, dummy).format, DataFormat::R8G8B8A8Unorm);
        EXPECT_EQ(storage.RenderTargetGetSdfTexture(target), dummy);
        storage.RenderTargetSetSdfSizeAndScale(target, RSE::VIEWPORT_SDF_OVERSIZE_120_PERCENT,
                                               RSE::VIEWPORT_SDF_SCALE_50_PERCENT);
        EXPECT_FALSE(device.TextureIsValid(dummy));

        // A render target the storage does not own: Godot's defaults, with an error.
        EXPECT_EQ(storage.RenderTargetGetSize(Core::Rid()), Math::IVec2(0, 0));
        EXPECT_FALSE(storage.RenderTargetGetTexture(Core::Rid()).IsValid());

        EXPECT_TRUE(storage.Free(target));
        storage.TextureFree(vrs);
    }
    ExpectValidationClean(*test.device);
}

TEST(TextureStorage, RenderTargetTexturesKeepTheirProxies) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &device = test.device->GetRenderingDevice();
    {
        FramebufferCacheRd framebuffers(device);
        TextureStorage storage(device, framebuffers);
        const Core::Rid target = storage.RenderTargetCreate();
        storage.RenderTargetSetSize(target, 32, 16, 1);
        const Core::Rid texture = storage.RenderTargetGetTexture(target);
        const Core::Rid proxy = storage.TextureAllocate();
        storage.TextureProxyInitialize(proxy, texture);
        EXPECT_EQ(storage.TextureSizeWithProxy(proxy), Math::Vec2(32.0f, 16.0f));

        // _update_render_target updates the proxies of its texture.
        storage.RenderTargetSetSize(target, 8, 4, 1);
        EXPECT_EQ(storage.TextureSizeWithProxy(proxy), Math::Vec2(8.0f, 4.0f));
        EXPECT_TRUE(storage.TextureGetRdTexture(proxy).IsValid());

        storage.TextureFree(proxy);
        EXPECT_TRUE(storage.Free(target));
    }
    ExpectValidationClean(*test.device);
}
